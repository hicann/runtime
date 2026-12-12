/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <set>
#include <cctype>
#include <cstring>
#include <algorithm>
#include "log/adx_log.h"
#include "path.h"
#include "dump_manager.h"
#include "dump_config_converter.h"
#include "sys_utils.h"
#include "dump_args.h"
#include "dump_args_callback.h"
#include "dump_file.h"
#include "pcie_through_detector.h"
#include "exception_info_common.h"
#include "kernel_symbol_locator.h"
#include "kernel_info_collector.h"
#include "kernel_source_symbolizer.h"
#include "exception_dumper.h"
#include "adump_cc_mode.h"

namespace Adx {
namespace {
constexpr char DEFAULT_DUMP_PATH[] = "./";
constexpr char EXTRA_DUMP_PATH[] = "/extra-info/data-dump/";
constexpr size_t MAX_DUMP_OP_NUM = (2048U * 2048U) / 20U;

static bool IsSafeKernelDisplayName(const char* name)
{
    for (size_t i = 0; i < MAX_KERNELNAME_LEN && name[i] != '\0'; ++i) {
        char c = name[i];
        if (c == '/' || c == '\\' || c < 0x20 || c == 0x7F) {
            return false;
        }
    }
    return std::string(name).find("..") == std::string::npos;
}

bool ValidateKernelName(const ExceptionDumpInfo& info)
{
    if (strnlen(info.kernelName, MAX_KERNELNAME_LEN) == MAX_KERNELNAME_LEN ||
        strnlen(info.kernelDisplayName, MAX_KERNELNAME_LEN) == MAX_KERNELNAME_LEN) {
        return false;
    }

    if (!IsSafeKernelDisplayName(info.kernelName) || !IsSafeKernelDisplayName(info.kernelDisplayName)) {
        return false;
    }
    return true;
}

bool IsValidExceptionDumpMode(ExceptionDumpMode dumpMode)
{
    return dumpMode == ExceptionDumpMode::DUMP_MODE_NONE || dumpMode == ExceptionDumpMode::DUMP_MODE_OVERWRITE ||
           dumpMode == ExceptionDumpMode::DUMP_MODE_ADDITIONAL;
}
} // namespace

namespace {
// 进程级静态缓冲：位于 BSS 段（demand paging，未写入的页不占物理内存），随进程生命周期由 OS 统一回收。
// 不做堆分配即无释放窗口，规避收尾阶段 delete 与其他线程无锁访问构成的 UAF。
uint64_t g_dynamicChunkStorage[DYNAMIC_RING_CHUNK_SIZE + DFX_MAX_TENSOR_NUM + RESERVE_SPACE] = {0};
uint64_t g_staticChunkStorage[STATIC_RING_CHUNK_SIZE + DFX_MAX_TENSOR_NUM + RESERVE_SPACE] = {0};
} // namespace

// 指针编译期绑定静态存储，运行期零写入（消除指针本身的 data race 窗口）。
// 使能标志承接导出接口的未使能守卫（adump_api.cpp 的 nullptr 检查改为此标志）。
uint64_t* g_dynamicChunk = g_dynamicChunkStorage;
uint64_t* g_staticChunk = g_staticChunkStorage;
std::atomic<bool> g_argsExceptionMemInited{false};

ExceptionDumper::~ExceptionDumper()
{
    KernelSymbolLocator::ClearCache();
    destructionFlag_ = true;
}

bool ExceptionDumper::InitArgsExceptionMemory() const
{
    // 首次使能时置位原子标志（release 序与导出接口的 acquire 读配对，保证静态缓冲初始化可见）。
    g_argsExceptionMemInited.store(true, std::memory_order_release);
    return true;
}

bool ExceptionDumper::IsRepeatEnableException(DumpType type, const DumpConfig& dumpConfig)
{
    if (type == DumpType::ARGS_EXCEPTION || type == DumpType::EXCEPTION || type == DumpType::AIC_ERR_DETAIL_DUMP) {
        std::string dumpStatus = dumpConfig.dumpStatus;
        std::transform(dumpStatus.begin(), dumpStatus.end(), dumpStatus.begin(), ::tolower);
        if (dumpStatus != "on") {
            return false;
        }
        return IsEnabledExceptionDump();
    }
    return false;
}

bool ExceptionDumper::IsEnabledExceptionDump() const
{
    return coredumpStatus_ || exceptionStatus_ || argsExceptionStatus_;
}

int32_t ExceptionDumper::ExceptionDumperInit(DumpType dumpType, const DumpConfig& dumpConfig)
{
    bool status = false;
    if (!setting_.InitDumpStatus(dumpConfig.dumpStatus, status)) {
        IDE_LOGE(
            "The value of dumpStatus: %s is invalid, valid values are on/off/ON/OFF.", dumpConfig.dumpStatus.c_str());
        return ADUMP_FAILED;
    }

    // status = false means turn off, flag = false means not start, print warning when not start but want to turn off
    if (dumpType == DumpType::EXCEPTION) {
        IDE_CTRL_VALUE_WARN(status || exceptionStatus_, return ADUMP_SUCCESS, "dump type %d not start.", dumpType);
        exceptionStatus_ = status;
    } else if (dumpType == DumpType::ARGS_EXCEPTION) {
        IDE_CTRL_VALUE_WARN(status || argsExceptionStatus_, return ADUMP_SUCCESS, "dump type %d not start.", dumpType);
        IDE_CTRL_VALUE_FAILED(InitArgsExceptionMemory(), return ADUMP_FAILED, "Init args exception memory failed.");
        if (status && !argsExceptionStatus_) {
            IDE_CTRL_VALUE_WARN(
                LoadTensorPluginLib() == ADUMP_SUCCESS, return ADUMP_FAILED, "Load tensor custom plugin failed.");
        }
        argsExceptionStatus_ = status;
    } else {
        // detail exception dump can not off
        if (status == false) {
            static bool havePrint = false;
            if (!havePrint) {
                IDE_RUN_LOGI("Can not turn off detail exception dump.");
                havePrint = true;
            }
            IDE_LOGW("Can not turn off detail exception dump.");
            return ADUMP_SUCCESS;
        }
        IDE_CTRL_VALUE_FAILED(InitArgsExceptionMemory(), return ADUMP_FAILED, "Init args exception memory failed.");
        coredumpStatus_ = true;
    }

    SetDumpPath(dumpConfig.dumpPath);
    return ADUMP_SUCCESS;
}

std::string ExceptionDumper::GetDumpSceneName() const
{
    if (coredumpStatus_) {
        return ADUMP_DUMP_EXCEPTION_AIC_ERR_DETAIL;
    } else if (exceptionStatus_) {
        return ADUMP_DUMP_EXCEPTION_AIC_ERR_NORM;
    } else if (argsExceptionStatus_) {
        return ADUMP_DUMP_EXCEPTION_AIC_ERR_BRIEF;
    } else {
        return "unknown";
    }
}

int32_t ExceptionDumper::DumpException(const rtExceptionInfo& exception)
{
    IDE_CTRL_VALUE_WARN(!destructionFlag_, return ADUMP_FAILED, "ExceptionDumper has been destructed.");
    if (IsCcDumpRestricted(static_cast<int32_t>(exception.deviceid))) {
        return ADUMP_SUCCESS;
    }
    IDE_CTRL_VALUE_WARN(
        ExceptionInfoCommon::IsSupportExceptionDump(exception), return ADUMP_FAILED,
        "Exception dump is not supported for this exception.");
    // 异常现场逐核 errReg 全链只取一次：根因检测与 dump 路径（回调链/符号化/dump_core）
    // 共用同一份。此处在 L0 快照恢复的必经段，重复取数会把 rt 调用成本叠加到恢复
    // 时长上。取数失败：检测整体放弃（不提示），下游按 coreNum=0 兜底。
    ExceptionRegInfo exceptionRegInfo{};
    (void)ExceptionInfoCommon::GetExceptionRegInfo(exception, exceptionRegInfo);
    // 预检拷回的 args 在本次异常处理期间保存在这里，交给后面的落盘路径复用（见 DetectPcieThroughBeforeGate）
    DumpArgs preloadedArgs;
    // pcie through 根因检测：门控之前执行——未开 dump 也要给用户根因提示；
    // 不依赖 dumpPath_/开关状态等任何 dump 配置（轻量路径纪律）。内部失败静默不提示。
    DetectPcieThroughBeforeGate(exception, exceptionRegInfo, preloadedArgs);
    IDE_CTRL_VALUE_WARN(IsEnabledExceptionDump(), return ADUMP_FAILED, "Not enable exception dump.");
    std::string dumpPath = CreateDeviceDumpPath(exception.deviceid);
    if (dumpPath.empty()) {
        return ADUMP_FAILED;
    }

    const std::string dumpScene = GetDumpSceneName();
    const std::string exceptionType = ExceptionInfoCommon::GetExceptionTaskTypeName(exception);
    const std::string kernelName = ExceptionInfoCommon::GetExceptionKernelName(exception);
    IDE_LOGE(
        "[Dump][Exception] Begin to dump exception. dumpScene=%s, deviceId=%u, streamId=%u, taskId=%u, "
        "exceptionType=%d(%s), kernelName=%s.",
        dumpScene.c_str(), exception.deviceid, exception.streamid, exception.taskid,
        static_cast<int32_t>(exception.expandInfo.type), exceptionType.c_str(), kernelName.c_str());

    if (coredumpStatus_) {
        return DumpDetailException(exception, dumpPath, exceptionRegInfo);
    } else if (exceptionStatus_) {
        return DumpNormalException(exception, dumpPath, exceptionRegInfo);
    } else {
        return DumpArgsException(exception, dumpPath, exceptionRegInfo);
    }
}

void ExceptionDumper::DetectPcieThroughBeforeGate(
    const rtExceptionInfo& exception, ExceptionRegInfo& regInfo, DumpArgs& preloadedArgs)
{
    try {
        // 逐核 errReg 由 DumpException 入口统一获取后引用传入（全链单次取数）；
        // 取数失败/为空时检测整体静默放弃（不提示）。
        if (regInfo.errRegInfo == nullptr || regInfo.coreNum == 0U) {
            return;
        }
        // 步骤 2 tensor 地址来源，按异常 dump 等级选择数据源（三档等级机制不同，）：
        // ① L0(ARGS_EXCEPTION)/Npu Coredump(AIC_ERR_DETAIL_DUMP)——初始化时已建 args 异常内存，
        //    从异常现场 args+dfx 解析（DfxArgsParser），与该等级自身的 dump 路径同源
        //   （DumpArgsExceptionDefault 同款 LoadArgsExceptionInfo）。解析失败/为空不报错，
        //    落到 ② 回退。
        // ② L1(EXCEPTION)——不建 args 内存，本路无数据；以及 ① 解析为空时：
        //    反查算子登记簿（aging/resident，由 AdumpAddExceptionOperatorInfo 填充）。
        // ③ 两者皆空（未开任何 dump/登记簿未填充，如 SOC 形态空实现）——维持跳过不提示。
        std::string opName;
        std::vector<const void*> tensorAddrs;
        std::vector<uint64_t> tensorSizes;
        if (argsExceptionStatus_ || coredumpStatus_) {
            // 同一异常的落盘路径还要用这份 args：加载成功后经 regInfo 交给它复用，不再做第二次拷贝
            // （异常处理线程执行，与 L0 dump 同线程同上下文；本对象是 DumpException 的栈对象）。
            if (preloadedArgs.LoadArgsExceptionInfo(exception) == ADUMP_SUCCESS) {
                regInfo.preloadedArgs = &preloadedArgs;
                const auto collectTensor = [&tensorAddrs, &tensorSizes](const void* addr, uint64_t bytes) {
                    tensorAddrs.push_back(addr);
                    tensorSizes.push_back(bytes);
                };
                for (const auto& tensor : preloadedArgs.DumpArgsGetTensorBuffer()) {
                    collectTensor(tensor.addr, tensor.GetTotalByteSize());
                }
                for (const auto& ws : preloadedArgs.DumpArgsGetWorkSpace()) {
                    collectTensor(ws.addr, ws.bytes);
                }
                opName = ExceptionInfoCommon::GetExceptionKernelName(exception);
            } else {
                IDE_LOGI("Pcie through detect: args info unavailable, fall back to operator registry.");
            }
        }
        if (tensorAddrs.empty()) {
            DumpOperator excOp;
            if (FindExceptionOperator(exception, excOp)) {
                const auto collectTensor = [&tensorAddrs, &tensorSizes](const std::vector<DumpTensor>& tensors) {
                    for (const auto& tensor : tensors) {
                        tensorAddrs.push_back(tensor.GetAddress());
                        tensorSizes.push_back(static_cast<uint64_t>(tensor.GetSize()));
                    }
                };
                collectTensor(excOp.GetInputTensors());
                collectTensor(excOp.GetOutputTensors());
                for (const auto& ws : excOp.GetWorkspaces()) {
                    tensorAddrs.push_back(ws.addr);
                    tensorSizes.push_back(ws.bytes);
                }
                opName = excOp.GetOpName();
            } else {
                IDE_LOGI("Pcie through detect: Not find dump operator, skip.");
            }
        }
        (void)PcieThroughDetector::DetectAndReport(
            exception, regInfo.errRegInfo, regInfo.coreNum, tensorAddrs.data(), tensorSizes.data(),
            static_cast<uint32_t>(tensorAddrs.size()), opName.c_str());
    } catch (...) {
        // 检测绝不拖垮异常处理：一切内部异常静默放弃。
    }
}

void ExceptionDumper::SetDumpPath(const std::string& dumpPath)
{
    dumpPath_ = dumpPath.empty() ? DEFAULT_DUMP_PATH : dumpPath;
    IDE_LOGI("Update exception dump path: %s", dumpPath_.c_str());
}

void ExceptionDumper::AddDumpOperator(const OperatorInfo& opInfo)
{
    OperatorInfoV2 dumpOperator = {};
    DumpManager::Instance().ConvertOperatorInfo(opInfo, dumpOperator);
    AddDumpOperatorV2(dumpOperator);
}

void ExceptionDumper::AddDumpOperatorV2(const OperatorInfoV2& opInfo)
{
    const std::lock_guard<std::mutex> lock(mutex_);
    if (opInfo.agingFlag) {
        agingOperators_.emplace_back(opInfo);
        if (agingOperators_.size() > MAX_DUMP_OP_NUM) {
            agingOperators_.pop_front();
        }
    } else {
        uint32_t maxStreamCount = 0;
        uint32_t maxTaskCount = 0;
        rtGetMaxStreamAndTask(0, &maxStreamCount, &maxTaskCount);
        auto& taskDeque = residentOperators_[opInfo.deviceId][opInfo.streamId];
        taskDeque.emplace_back(opInfo);
        if (taskDeque.size() > maxTaskCount) {
            taskDeque.pop_front();
        }
    }
    IDE_LOGI("Dump operator size, aging: %zu, resident: %zu", agingOperators_.size(), residentOperators_.size());
}

int32_t ExceptionDumper::DelDumpOperator(uint32_t deviceId, uint32_t streamId)
{
    const std::lock_guard<std::mutex> lock(mutex_);
    auto it = residentOperators_.find(deviceId);
    if (it != residentOperators_.end()) {
        it->second.erase(streamId);
        if (it->second.empty()) {
            residentOperators_.erase(deviceId);
        }
    }
    return ADUMP_SUCCESS;
}

std::string ExceptionDumper::CreateDumpPath(Path& dumpPath) const
{
    IDE_CTRL_VALUE_FAILED(dumpPath.CreateDirectory(true), return "", "Create path[%s] failed", dumpPath.GetCString());
    IDE_CTRL_VALUE_FAILED(
        dumpPath.RealPath(), return "", "Get RealPath of [%s] failed, strerror=%s", dumpPath.GetCString(),
        strerror(errno));
    return dumpPath.GetString();
}

std::string ExceptionDumper::CreateDeviceDumpPath(uint32_t deviceId) const
{
    // Create device dump path when exception call-backed
    std::string dumpPath = dumpPath_.empty() ? DEFAULT_DUMP_PATH : dumpPath_;
    Path deviceDumpPath(dumpPath);
    deviceDumpPath.Append(EXTRA_DUMP_PATH).Append(std::to_string(deviceId));
    return CreateDumpPath(deviceDumpPath);
}

int32_t ExceptionDumper::GetExceptionDumpPath(std::string& path)
{
    int32_t deviceId = 0;
    const rtError_t rtRet = rtGetDevice(&deviceId);
    IDE_CTRL_VALUE_FAILED(
        rtRet == RT_ERROR_NONE, return ADUMP_FAILED,
        "rtGetDevice failed when get the exception root dump path, ret=%d.", static_cast<int32_t>(rtRet));

    path = CreateDeviceDumpPath(static_cast<uint32_t>(deviceId));
    IDE_CTRL_VALUE_FAILED(!path.empty(), return ADUMP_FAILED, "exception dump root path is not ready.");
    return ADUMP_SUCCESS;
}

int32_t ExceptionDumper::SaveExceptionInfo(
    const std::string& fileName, const std::string& userTag, const std::vector<TensorInfo>& tensors)
{
    std::string rootPath;
    IDE_CTRL_VALUE_FAILED(
        GetExceptionDumpPath(rootPath) == ADUMP_SUCCESS, return ADUMP_FAILED,
        "[SaveExceptionInfo] get exception dump root path failed.");

    std::string realFilePath;
    IDE_CTRL_VALUE_FAILED(
        Path::BuildFullPathUnderRoot(rootPath, fileName, realFilePath), return ADUMP_FAILED,
        "[SaveExceptionInfo] build full file path failed.");

    realFilePath += ".custom." + SysUtils::GetCurrentTimeWithMillisecond();

    int32_t devId = 0;
    const rtError_t rtRet = rtGetDevice(&devId);
    IDE_CTRL_VALUE_FAILED(
        rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "[SaveExceptionInfo] rtGetDevice failed, ret=%d.",
        static_cast<int32_t>(rtRet));

    DumpFile dumpFile(static_cast<uint32_t>(devId), realFilePath);
    dumpFile.SetHeader(Path(realFilePath).GetFileName());
    if (!userTag.empty()) {
        dumpFile.SetOpAttr("user_tag", userTag);
    }

    std::vector<std::string> record;
    dumpFile.SetTensors(tensors, record);

    IDE_CTRL_VALUE_FAILED(
        dumpFile.Dump(record) == ADUMP_SUCCESS, return ADUMP_FAILED,
        "[SaveExceptionInfo] dump exception info to file failed, file: %s", realFilePath.c_str());

    (void)mmChmod(realFilePath.c_str(), M_IRUSR);
    IDE_LOGE("[Dump][Exception] dump custom exception to file, file: %s", realFilePath.c_str());
    return ADUMP_SUCCESS;
}

std::string ExceptionDumper::CreateExtraDumpPath()
{
    // Create extra dump path for tensor custom dump data
    std::string dumpPath = dumpPath_.empty() ? DEFAULT_DUMP_PATH : dumpPath_;
    Path extraDumpPath(dumpPath);
    extraDumpPath.Append(EXTRA_DUMP_PATH);
    extraDumpPath_ = CreateDumpPath(extraDumpPath);
    return extraDumpPath_;
}

const char* ExceptionDumper::GetExtraDumpCPath() const
{
    return extraDumpPath_.empty() ? nullptr : extraDumpPath_.c_str();
}

bool ExceptionDumper::FindExceptionOperator(const rtExceptionInfo& exception, DumpOperator& excOp)
{
    OpIdentity excOpIdentiy(exception.deviceid, exception.taskid, exception.streamid);
    if (exception.expandInfo.type == RT_EXCEPTION_FFTS_PLUS) {
        uint32_t contextId = static_cast<uint32_t>(exception.expandInfo.u.fftsPlusInfo.contextId);
        uint32_t threadId = static_cast<uint32_t>(exception.expandInfo.u.fftsPlusInfo.threadId);
        IDE_LOGI("ffts+ op context id: %u, thread id: %u.", contextId, threadId);
        excOpIdentiy.contextId = contextId;
    }

    const std::lock_guard<std::mutex> lock(mutex_);
    IDE_LOGI(
        "Dump op size, aging:%zu, resident:%zu, target: %s", agingOperators_.size(), residentOperators_.size(),
        excOpIdentiy.GetString().c_str());
    for (const auto& op : agingOperators_) {
        if (op.IsBelongTo(excOpIdentiy)) {
            IDE_LOGI("Find exception op in aging list: %s", excOpIdentiy.GetString().c_str());
            excOp = op;
            return true;
        }
    }

    if (residentOperators_.find(excOpIdentiy.deviceId) != residentOperators_.end()) {
        auto& streamMap = residentOperators_[excOpIdentiy.deviceId];
        if (streamMap.find(excOpIdentiy.streamId) != streamMap.end()) {
            auto& taskDeque = streamMap[excOpIdentiy.streamId];
            for (const auto& op : taskDeque) {
                if (op.IsBelongTo(excOpIdentiy)) {
                    IDE_LOGI("Find exception op in resident list: %s", excOpIdentiy.GetString().c_str());
                    excOp = op;
                    return true;
                }
            }
        }
    }

    IDE_LOGW("Not find dump operator, target: %s", excOpIdentiy.GetString().c_str());
    return false;
}

std::string ExceptionDumper::DumpHostKernelBinBeforeSymbolize(
    const rtExceptionInfo& exception, const std::string& dumpPath) const
{
    rtExceptionArgsInfo_t exceptionArgsInfo{};
    int32_t ret = ExceptionInfoCommon::GetExceptionInfo(exception, exceptionArgsInfo);
    IDE_CTRL_VALUE_WARN(
        ret == ADUMP_SUCCESS, return "", "Get exception args info failed, skip early dump host kernel bin.");

    KernelInfoCollector collector;
    collector.LoadKernelInfo(exceptionArgsInfo);
    ret = collector.LoadKernelBinBuffer();
    IDE_CTRL_VALUE_WARN(
        ret == ADUMP_SUCCESS, return "", "Load kernel bin buffer failed, skip early dump host kernel bin.");

    // 提前无条件同步落 _host.o（只依赖 kernel bin buffer，不依赖 ELF 符号解析），
    // 保证符号表损坏等场景下 _host.o 仍能落盘供事后分析；DumpHostKernelBin 幂等，
    // 后续 symbolize/慢搜索路径复用已落盘文件不会重复写。
    // 回传真实落盘路径（超长名为哈希路径）供符号化消费；前置跳过/失败为空串，由调用方回退推导。
    std::string hostOPath;
    (void)collector.DumpHostKernelBin(dumpPath, hostOPath);
    return hostOPath;
}

int32_t ExceptionDumper::DumpNormalException(
    const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo)
{
    return DumpExceptionWithCallbacks(exception, dumpPath, regInfo, &ExceptionDumper::DumpNormalExceptionDefault);
}

int32_t ExceptionDumper::DumpNormalExceptionDefault(
    const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo)
{
    IDE_CTRL_VALUE_WARN(
        ExceptionInfoCommon::IsSupportDefaultExceptionDump(exception), return ADUMP_FAILED,
        "Exception does not support default dump.");
    // 先无条件提前落 _host.o，再符号化（symbolize 复用已落盘文件，不重复落盘）；
    // 传递真实落盘路径（超长名为哈希路径），符号化不再按算子名推导。
    const std::string hostOPath = DumpHostKernelBinBeforeSymbolize(exception, dumpPath);
    KernelSymbolLocator::DumpErrorSymbols(exception, regInfo, dumpPath, hostOPath);
    DumpOperator excOp;
    bool find = FindExceptionOperator(exception, excOp);
    if (!find) {
        return ADUMP_SUCCESS;
    }

    rtExceptionArgsInfo_t exceptionArgsInfo{};
    if (ExceptionInfoCommon::GetExceptionInfo(exception, exceptionArgsInfo) != ADUMP_SUCCESS) {
        IDE_LOGW("Get exception args info failed.");
        return ADUMP_FAILED;
    }
    (void)excOp.RefreshAddrs(exceptionArgsInfo);
    (void)excOp.LogExceptionInfo(exceptionArgsInfo);
    (void)excOp.CopyOpKernelFile();

    const int32_t ret = excOp.DumpException(exception.deviceid, dumpPath);
    if (ret != ADUMP_SUCCESS) {
        return ADUMP_FAILED;
    }
    return ADUMP_SUCCESS;
}

int32_t ExceptionDumper::DumpArgsExceptionDefault(
    const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo)
{
    IDE_CTRL_VALUE_WARN(
        ExceptionInfoCommon::IsSupportDefaultExceptionDump(exception), return ADUMP_FAILED,
        "Exception does not support default dump.");
    // 先无条件提前落 _host.o，再符号化（symbolize 复用已落盘文件，不重复落盘）；
    // 传递真实落盘路径（超长名为哈希路径），符号化不再按算子名推导。
    const std::string hostOPath = DumpHostKernelBinBeforeSymbolize(exception, dumpPath);
    KernelSymbolLocator::DumpErrorSymbols(exception, regInfo, dumpPath, hostOPath);
    // 入口已拷回的 args 直接复用（同一异常现场，解析结果一致）；没有时才自行加载。
    DumpArgs loadedArgs;
    DumpArgs& args = (regInfo.preloadedArgs != nullptr) ? *regInfo.preloadedArgs : loadedArgs;
    if ((regInfo.preloadedArgs == nullptr) && (args.LoadArgsExceptionInfo(exception) != ADUMP_SUCCESS)) {
        return ADUMP_FAILED;
    }

    if (args.DumpArgsExceptionInfo(exception.deviceid, dumpPath) != ADUMP_SUCCESS) {
        return ADUMP_FAILED;
    }
    return ADUMP_SUCCESS;
}

int32_t ExceptionDumper::DumpExceptionWithCallbacks(
    const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo,
    int32_t (ExceptionDumper::*defaultDump)(const rtExceptionInfo&, const std::string&, const ExceptionRegInfo&))
{
    ExceptionDumpMode dumpMode = ExceptionDumpMode::DUMP_MODE_NONE;
    std::vector<ExceptionDumpInfo> dumpInfos;
    int32_t invokeRet = InvokeCallbacks(exception, regInfo, dumpInfos, dumpMode);
    if (invokeRet != ADUMP_SUCCESS) {
        return invokeRet;
    }
    if (dumpMode == ExceptionDumpMode::DUMP_MODE_OVERWRITE) {
        if (dumpInfos.empty()) {
            IDE_LOGE("OVERWRITE mode with empty callback data after validation, reject.");
            return ADUMP_FAILED;
        }
        IDE_LOGI("DumpMode of callbacks is OVERWRITE, skip default dump, dump callback data only.");
        DumpCallbackData(exception, dumpInfos, dumpPath, regInfo);
        return ADUMP_SUCCESS;
    }

    if (dumpMode == ExceptionDumpMode::DUMP_MODE_ADDITIONAL && !dumpInfos.empty()) {
        IDE_LOGI("DumpMode of callbacks is ADDITIONAL, dump callback data and default.");
        DumpCallbackData(exception, dumpInfos, dumpPath, regInfo);
    }

    return (this->*defaultDump)(exception, dumpPath, regInfo);
}

int32_t ExceptionDumper::DumpArgsExceptionInner(
    const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo)
{
    return DumpExceptionWithCallbacks(exception, dumpPath, regInfo, &ExceptionDumper::DumpArgsExceptionDefault);
}

int32_t ExceptionDumper::InvokeCallbacks(
    const rtExceptionInfo& exception, const ExceptionRegInfo& regInfo, std::vector<ExceptionDumpInfo>& dumpInfos,
    ExceptionDumpMode& dumpMode)
{
    dumpMode = ExceptionDumpMode::DUMP_MODE_NONE;
    dumpInfos.clear();

    std::lock_guard<std::recursive_mutex> lock(callbackMutex_);
    if (callbacks_.empty()) {
        IDE_LOGI("No exception callbacks registered.");
        return ADUMP_SUCCESS;
    }

    uint32_t maxDumpSize = regInfo.coreNum == 0 ? 1 : regInfo.coreNum;
    IDE_LOGI("Exception callbacks size=%zu, maxDumpSize=%u.", callbacks_.size(), maxDumpSize);

    for (auto& callback : callbacks_) {
        std::vector<ExceptionDumpInfo> cbDumpInfos(maxDumpSize);

        uint32_t cbDumpRealSize = 0;
        ExceptionDumpMode cbDumpMode = ExceptionDumpMode::DUMP_MODE_NONE;

        uint32_t ret = callback(
            reinterpret_cast<void*>(const_cast<rtExceptionInfo*>(&exception)), cbDumpInfos.data(), maxDumpSize,
            &cbDumpRealSize, &cbDumpMode);
        if (ret != ADUMP_SUCCESS) {
            IDE_LOGW("Callback execute failed. ret=%u", ret);
            continue;
        }
        if (!IsValidExceptionDumpMode(cbDumpMode)) {
            IDE_LOGW(
                "Callback dumpMode invalid. dumpMode=%u, valid modes: "
                "DUMP_MODE_NONE(%d)/DUMP_MODE_OVERWRITE(%d)/DUMP_MODE_ADDITIONAL(%d).",
                static_cast<uint32_t>(cbDumpMode), static_cast<int32_t>(ExceptionDumpMode::DUMP_MODE_NONE),
                static_cast<int32_t>(ExceptionDumpMode::DUMP_MODE_OVERWRITE),
                static_cast<int32_t>(ExceptionDumpMode::DUMP_MODE_ADDITIONAL));
            continue;
        }
        if (cbDumpRealSize == 0 || cbDumpRealSize > maxDumpSize) {
            IDE_LOGW("Callback dumpRealSize invalid. maxDumpSize=%u, dumpRealSize=%u", maxDumpSize, cbDumpRealSize);
            continue;
        }

        IDE_LOGI("Callback dumpRealSize=%u, dumpMode=%d.", cbDumpRealSize, cbDumpMode);
        for (uint32_t i = 0; i < cbDumpRealSize; ++i) {
            if (!ValidateKernelName(cbDumpInfos[i])) {
                IDE_LOGW("Invalid kernelName/kernelDisplayName in callback data, skip. index=%u", i);
                continue;
            }
            dumpInfos.push_back(cbDumpInfos[i]);
        }

        // 多回调聚合时取优先级最高者：ADDITIONAL > OVERWRITE > NONE
        if (static_cast<uint32_t>(cbDumpMode) > static_cast<uint32_t>(dumpMode)) {
            dumpMode = cbDumpMode;
        }
    }

    IDE_LOGI("Callback final dumpMode=%d, dumpInfo total size=%zu.", dumpMode, dumpInfos.size());
    return ADUMP_SUCCESS;
}

void ExceptionDumper::DumpCallbackData(
    const rtExceptionInfo& exception, const std::vector<ExceptionDumpInfo>& dumpInfos, const std::string& dumpPath,
    const ExceptionRegInfo& regInfo)
{
    // 收集每个回调 info(单核) 的定位结果，循环结束后按 (.o, 偏移) 聚类打印。
    std::vector<ErrorLocation> allLocations;
    for (const auto& info : dumpInfos) {
        IDE_LOGE(
            "[Dump][Exception] Begin to dump callback exception. coreType=%u, coreId=%u, "
            "argAddr=%p, argSize=%u, binHandle=%p, extraTensorNum=%u, kernelName=%s.",
            info.coreType, info.coreId, info.argAddr, info.argSize, info.bin, info.extraTensorNum, info.kernelName);
        IDE_LOGE("[Dump][Exception] Callback exception. kernelDisplayName=%s.", info.kernelDisplayName);
        DumpArgsCallback argsCallback(exception, info, dumpPath, regInfo);
        int32_t ret = argsCallback.DumpDfxArgs();
        if (ret != ADUMP_SUCCESS) {
            IDE_LOGW("Dump callback args failed.");
        }

        ret = argsCallback.DumpExtraTensors();
        if (ret != ADUMP_SUCCESS) {
            IDE_LOGW("Dump callback extra tensor failed.");
        }

        ret = argsCallback.Dump();
        if (ret != ADUMP_SUCCESS) {
            IDE_LOGW("Dump callback data to file failed.");
        }

        // 先落 _host.o(同步)，DumpKernelErrorSymbols 内定位偏移后对其逐偏移 symbolize。
        ret = argsCallback.DumpKernelBin();
        if (ret != ADUMP_SUCCESS) {
            IDE_LOGW("Dump callback kernel bin failed.");
        }

        ErrorLocation location;
        ret = argsCallback.DumpKernelErrorSymbols(location);
        if (ret != ADUMP_SUCCESS) {
            IDE_LOGW("Dump callback kernel error symbols failed.");
        } else {
            allLocations.push_back(location);
        }

        IDE_LOGI("Dump callback data finished, kernelName=%s.", info.kernelName);
    }
    // 各 core 的源码解析已在 DumpKernelErrorSymbols → 逐偏移 symbolize 内完成并回填，
    // 此处只在工具可用时统一打印聚类汇总（工具不可用时汇总无源码信息、无增量价值）。
    if (KernelSourceSymbolizer::IsAvailable()) {
        KernelSymbolLocator::PrintClassificationSummary(allLocations);
    }
    KernelSymbolLocator::ClearCache();
    IDE_LOGI("Dump all callback data success.");
}

void ExceptionDumper::ExceptionModeDowngrade() { coredumpEnableComplete_ = false; }

void ExceptionDumper::Exit() const
{
    IDE_LOGE("The process exits.");
    AdxLogFlush();
#ifndef __ADUMP_LLT
    _exit(EXIT_FAILURE);
#endif
}

#ifdef __ADUMP_LLT
void ExceptionDumper::Reset()
{
    const std::lock_guard<std::mutex> lock(mutex_);
    agingOperators_.clear();
    residentOperators_.clear();
    exceptionStatus_ = false;
    argsExceptionStatus_ = false;
    coredumpStatus_ = false;
    coredumpEnableComplete_ = true;
}
#endif

int32_t ExceptionDumper::RegisterExceptionDumpCallback(ExceptionDumpCallback callback)
{
    if (callback == nullptr) {
        IDE_LOGE("Register callback is nullptr.");
        return ADUMP_INPUT_FAILED;
    }

    const std::lock_guard<std::recursive_mutex> lock(callbackMutex_);
    for (auto& cb : callbacks_) {
        if (cb == callback) {
            IDE_LOGW("Callback already registered.");
            return ADUMP_SUCCESS;
        }
    }
    callbacks_.push_back(callback);
    IDE_LOGI("Callback registered, total=%zu.", callbacks_.size());
    return ADUMP_SUCCESS;
}

int32_t ExceptionDumper::UnregisterExceptionDumpCallback(ExceptionDumpCallback callback)
{
    if (callback == nullptr) {
        IDE_LOGE("Unregister callback is nullptr.");
        return ADUMP_INPUT_FAILED;
    }

    const std::lock_guard<std::recursive_mutex> lock(callbackMutex_);
    for (auto it = callbacks_.begin(); it != callbacks_.end(); ++it) {
        if (*it == callback) {
            callbacks_.erase(it);
            IDE_LOGI("Callback unregistered, total=%zu.", callbacks_.size());
            return ADUMP_SUCCESS;
        }
    }
    IDE_LOGW("Callback not found.");
    return ADUMP_SUCCESS;
}

} // namespace Adx
