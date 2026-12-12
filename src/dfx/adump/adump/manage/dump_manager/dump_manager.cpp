/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "dump_manager.h"
#include <atomic>
#include <system_error>
#include <thread>
#include <cctype>
#include <new>
#include <cinttypes>
#include <map>
#include <algorithm>
#include <cerrno>
#include <sstream>
#include "str_utils.h"
#include "lib_path.h"
#include "file_utils.h"
#include "adump_platform_manager.h"
#include "log/adx_log.h"
#include "runtime/context.h"
#include "runtime/config.h"
#include "runtime/stream.h"
#include "rts/rts_snapshot.h"
#include "rts/rts_stream.h"
#include "error_codes/rt_error_codes.h"
#include "adump_dsmi.h"
#include "common_utils.h"
#include "exception_info_common.h"
#include "dump_config_converter.h"
#include "adump_api.h"
#include "adump_error_manager.h"
#include "operator_dumper.h"
#include "kernel_dfx_dumper.h"
#include "adx_dump_record.h"
#include "common/file.h"
#include "common/path.h"
#include "sys_utils.h"
#include "dump_file.h"
#include "adx_datadump_server.h"
#include "adump_cc_mode.h"
#include "dump_op_cache.h"
#include "dump_memory.h"
#include "dump_param_pool.h"
// rtModelDestroyRegisterCallback/rtCallback_t 声明在 runtime 内部头（src/inc，
// rt_inner_mem.h 同款先例——pkg_inc 公开面无此 API）。
#include "rt_inner_model.h"
// 上头两个回调注册 API 补 weak 重复声明（较新，滞后 runtime 可能无符号）：符号缺失时
// 解析为 nullptr 而非链接期失败，调用前判空落到“注册失败仅告警”降级路径。
extern "C" __attribute__((weak)) rtError_t rtModelDestroyRegisterCallback(
    rtModel_t const mdl, rtCallback_t fn, void* ptr);
extern "C" __attribute__((weak)) rtError_t rtRegStreamStateCallback(
    const char_t* regName, rtStreamStateCallback callback);

namespace Adx {
constexpr char EXCEPTION_CB_MODULE[] = "AdumpException";
constexpr char COREDUMP_CB_MODULE[] = "AdumpCoredump";
// 回收：流状态回调注册名
constexpr char STREAM_STATE_CB_MODULE[] = "adump";

std::vector<std::shared_ptr<OperatorPreliminary>> DumpManager::operatorMap_;

static void ExceptionCallback(rtExceptionInfo* const exception)
{
    IDE_RUN_LOGI("An exception callback message is received.");
    if (exception != nullptr) {
        (void)DumpManager::Instance().DumpExceptionInfo(*exception);
        AdxLogFlush();
    }
}

static void NotifyCoredumpCallback(uint32_t devId, bool isOpen)
{
    static std::map<uint32_t, uint32_t> setDeviceRecord;
    static std::mutex coredumpMtx;
    std::lock_guard<std::mutex> lk(coredumpMtx);
    auto it = setDeviceRecord.find(devId);
    if (!isOpen) {
        if (it != setDeviceRecord.end()) {
            it->second--;
            if (it->second == 0) {
                setDeviceRecord.erase(it);
                IDE_LOGI("Device %u has been removed from the effective list.", devId);
            }
        }
        return;
    }
    if (it != setDeviceRecord.end()) {
        it->second++;
        return;
    }
    rtError_t ret = rtDebugSetDumpMode(RT_DEBUG_DUMP_ON_EXCEPTION);
    if (ret != RT_ERROR_NONE) {
        IDE_RUN_LOGI("detail exception dump mode not support, switch to lite exception dump, ret:%d", ret);
        DumpManager::Instance().ExceptionModeDowngrade();
    }
    IDE_LOGI("Device %u has been added to the effective list.", devId);
    setDeviceRecord[devId] = 1;
}

static uint32_t DumpSnapShotLockPreCallback(int32_t deviceId, void* args)
{
    UNUSED(deviceId);
    UNUSED(args);
    return DumpManager::Instance().StopDataDumpServer() ? 0U : 1U;
}

// 回收：流状态回调（rtStreamStateCallback：stm + isCreate）。
// 只处理 isCreate=false（流销毁前，RT_STREAM_STATE_DESTROY_PRE 时机）——按流删 登记条目 + 还 参数池格子。
// 轻量纪律：不碰任何 dump 状态（回调来时 dump 可能已关，删空表是无害幂等）；
// streamId 经 rtsStreamGetId 反查（回调只给句柄不给 id）；deviceId 用 rtGetDevice 当前值
// （登记缓存 删除按 (deviceId, streamId) 匹配，回调线程与下发线程同 context 时设备一致）。
static void DumpStreamStateCallback(rtStream_t stm, const bool isCreate)
{
    if (isCreate || (stm == nullptr)) {
        return; // 创建通知不消费；登记缓存 是下发时登记，不靠创建事件
    }
    int32_t streamId = 0;
    rtError_t streamRet = rtsStreamGetId(stm, &streamId);
    if (streamRet != RT_ERROR_NONE) {
        IDE_LOGW("Dump stream state callback: get stream id failed, ret: %d, skip recycle.", streamRet);
        return;
    }
    int32_t deviceId = 0;
    rtError_t devRet = rtGetDevice(&deviceId);
    if (devRet != RT_ERROR_NONE) {
        // 查不到当前设备号就不能猜：按 0 兜底会误删设备 0 上同 streamId 的在途条目
        // （非 0 卡上的流销毁时必然走到这里）。跳过回收，条目留给容量兜底淘汰。
        IDE_LOGW(
            "Dump stream state callback: get device id failed, ret: %d, skip recycle of stream %d.", devRet, streamId);
        return;
    }
    DumpOpCache::Instance().RemoveByStream(static_cast<uint32_t>(deviceId), static_cast<uint32_t>(streamId));
    IDE_LOGI("Dump stream state callback: recycled entries of stream %d on device %d.", streamId, deviceId);
}

// capture 条目的图销毁回调（rtCallback_t）。fnData 指向注册时堆分配的
// ModelTagRecord{deviceId, modelTag}：deviceId 取登记时的当前设备（RemoveByModel
// 按三元匹配，写死 0 会让非 0 卡上的条目永远匹配不上）；modelTag 是 model 句柄值。
// 图销毁按记录定点删本图条目后释放记录（回调一次性）。
struct ModelTagRecord {
    uint32_t deviceId;
    uintptr_t modelTag;
};
// 已注册图销毁回调的 model 句柄集合：runtime 对同 (model, fn) 重复注册直接拒
// 绝（EE1017），每算子注册一次——幂等由本集合保证；回调内擦除防句柄复用误判。
static std::mutex g_modelCbMtx;
static std::set<rtModel_t> g_modelCbRegistered;

// 失败路径统一回滚占位：分配失败与 runtime 注册失败共用，保证"集合含该 model"
// 等价于"回调已注册成功"，失败后同 model 下次可重试。
static void RollbackModelCbPlaceholder(rtModel_t model)
{
    const std::lock_guard<std::mutex> lk(g_modelCbMtx);
    g_modelCbRegistered.erase(model);
}

static void DumpModelDestroyCallback(void* fnData)
{
    const ModelTagRecord* rec = static_cast<const ModelTagRecord*>(fnData);
    DumpOpCache::Instance().RemoveByModel(rec->deviceId, rec->modelTag);
    {
        const std::lock_guard<std::mutex> lk(g_modelCbMtx);
        g_modelCbRegistered.erase(reinterpret_cast<rtModel_t>(rec->modelTag));
    }
    delete rec;
    IDE_LOGI("Dump model destroy callback: recycled capture entries by model tag.");
}

DumpManager& DumpManager::Instance()
{
    static DumpManager instance;
    return instance;
}

DumpManager::DumpManager()
{
    try {
        // 1. 通过环境变量使能Exception Dump
        EnableExceptionDumpWithEnv();
        // 2. 通过环境变量使能Kernel Dfx Dump
        KernelDfxDumper::Instance();
    } catch (...) {
        IDE_LOGW("Enable dump function with env variable failed!");
    }
}

bool DumpManager::StartDataDumpServer()
{
    // 注册快照回调：快照备份前关闭Data Dump Server
    RegisterSnapShotCallback();
#if !defined(ADUMP_SOC_HOST) || ADUMP_SOC_HOST == 1
    // EP 主机路径（decouple/A5）：无条件调用，幂等由 AdxDataDumpServerInit 自带的
    // HasStartedServer 早退保证。dumpNum 不可作启动条件——device 库（libadump.so 内
    // 同名单例）HandShake 路径会先行 Init 抬号，若以之为门则接收线程永不创建，
    // 主机侧无 HDC 接收者。
    // RC/SOC 形态（couple，ADUMP_SOC_HOST=0）：本分支整体编译期裁掉，恒 return true
    // ——server 不启动、device 侧本地落盘，语义由编译定义与 stub 源双保证。
    return AdxDataDumpServerInit() == ADUMP_SUCCESS;
#endif
    return true;
}

bool DumpManager::StopDataDumpServer()
{
#if !defined(ADUMP_SOC_HOST) || ADUMP_SOC_HOST == 1
    int32_t dumpNum = AdxDumpRecord::Instance().GetDumpInitNum();
    while (dumpNum > 0) {
        IDE_CTRL_VALUE_FAILED(
            AdxDataDumpServerUnInit() == ADUMP_SUCCESS, return false, "Stop data dump server failed!");
        dumpNum = AdxDumpRecord::Instance().GetDumpInitNum();
    }
#endif
    return true;
}

void DumpManager::RegisterSnapShotCallback()
{
    if (!snapCbkRegistered_) {
        rtError_t ret = rtSnapShotCallbackRegister(RT_SNAPSHOT_LOCK_PRE, DumpSnapShotLockPreCallback, nullptr);
        if (ret == ACL_ERROR_RT_FEATURE_NOT_SUPPORT) {
            IDE_LOGI("RTS does not support snapshot feature. ret=%d", ret);
            return;
        }
        IDE_CTRL_VALUE_WARN(
            ret == ACL_SUCCESS, return, "Register DumpSnapShotLockPreCallback to RTS failed. ret=%d", ret);
        snapCbkRegistered_ = true;
        IDE_LOGI("Register DumpSnapShotLockPreCallback success.");
    }
}

// 回收：流状态回调注册。注册时机=SetDumpConfig 开 dump（与 Data Dump Server 同点位），
// 注册一次进程级生效（streamStateCbkRegistered_ 幂等）；runtime 无注销接口（api_c.cc 无
// UnregStreamStateCallback），关 dump 后回调残留是既定行为——回调本体只做 删除登记条目（空表无害）。
bool DumpManager::RegisterStreamStateCallback()
{
    if (streamStateCbkRegistered_) {
        return true;
    }
    // 弱符号未绑定（滞后 runtime 无此 API）：无流回调登记缓存的实时回收，靠容量兜底淘汰追踪——
    // 与注册失败仅告警同口径（回调缺失不影响 dump 主功能）。
    if (rtRegStreamStateCallback == nullptr) {
        // 一次性告警：本函数每次开 dump 都会调用，滞后 runtime 下永久命中。
        static std::atomic<bool> s_streamCbUnavailableWarned{false};
        if (!s_streamCbUnavailableWarned.exchange(true)) {
            IDE_LOGW("rtRegStreamStateCallback unavailable (older runtime), stream state recycle falls back to "
                     "capacity eviction.");
        }
        return false;
    }
    rtError_t ret = rtRegStreamStateCallback(STREAM_STATE_CB_MODULE, &DumpStreamStateCallback);
    IDE_CTRL_VALUE_WARN(ret == RT_ERROR_NONE, return false, "Register stream state callback failed. ret=%d", ret);
    streamStateCbkRegistered_ = true;
    IDE_LOGI("Register stream state callback success (module: %s).", STREAM_STATE_CB_MODULE);
    return true;
}

// 回收：capture 图销毁回调登记——DumpManager::DumpOperatorWithCapture 入口对当次 capture 的 model
// 调用（重复注册被 runtime 拒绝 EE1017，幂等由本侧 g_modelCbRegistered 按 model 句柄去重；
// 图销毁回调内擦除，句柄复用不误判）。
// 声明在 rt_inner_model.h（runtime 内部头，非 pkg_inc 公开面）——include 路径已含 src/inc。
bool DumpManager::RegisterModelDestroyCallback(rtModel_t model)
{
    if (model == nullptr) {
        return false;
    }
    // 弱符号未绑定：判空前置免去每 capture 算子一次无意义分配；告警一次性收敛防噪声。
    if (rtModelDestroyRegisterCallback == nullptr) {
        static std::atomic<bool> s_modelCbUnavailableWarned{false};
        if (!s_modelCbUnavailableWarned.exchange(true)) {
            IDE_LOGW("rtModelDestroyRegisterCallback unavailable (older runtime), capture entries rely on capacity "
                     "eviction.");
        }
        return false;
    }
    // 记录分配先于占位插入：保证"集合含该 model"等价于"回调已注册成功"——
    // 分配失败不回滚会让同 model 后续注册被静默吞掉（失去定点回收）。
    // deviceId 随记录一起入 fnData（回调线程不持有注册时的 context，rtGetDevice 查不到原设备）
    int32_t deviceId = 0;
    if (rtGetDevice(&deviceId) != RT_ERROR_NONE) {
        IDE_LOGW("Register model destroy callback: get device failed, use 0. ret is ignored.");
    }
    auto* rec = new (std::nothrow) ModelTagRecord{static_cast<uint32_t>(deviceId), reinterpret_cast<uintptr_t>(model)};
    if (rec == nullptr) {
        IDE_LOGW("alloc model tag record failed.");
        return false;
    }
    // 幂等去重前置：runtime 对同一 (model, fn) 重复注册直接拒绝（EE1017）。
    // 每个 capture 算子都会调本函数一次，不去重则同图逐算子刷三行 ERROR。
    {
        const std::lock_guard<std::mutex> lk(g_modelCbMtx);
        if (!g_modelCbRegistered.insert(model).second) {
            delete rec; // 已注册：静默成功（幂等），多余记录回收
            return true;
        }
    }
    rtError_t ret = rtModelDestroyRegisterCallback(model, &DumpModelDestroyCallback, rec);
    if (ret != RT_ERROR_NONE) {
        RollbackModelCbPlaceholder(model); // 回滚本次占位，下次重试
        delete rec;                        // 注册失败无回调，先回收记录防泄漏
        IDE_LOGW("Register model destroy callback failed. ret=%d", ret);
        return false;
    }
    return true;
}

void DumpManager::EnableExceptionDumpWithEnv()
{
    DumpConfig config;
    DumpType dumpType;
    if (DumpConfigConverter::EnableExceptionDumpWithEnv(config, dumpType)) {
        if (SetDumpConfig(dumpType, config) != ADUMP_SUCCESS) {
            IDE_LOGW("Enable exception dump failed. dumpType: %d", dumpType);
        } else {
            isEnvExceptionDump_ = true;
        }
    }
}

bool DumpManager::AdjustOpExecuteTimeOut()
{
    if (opTimeoutModified_) {
        IDE_LOGI("Op execute timeout has been adjusted for data dump, skip.");
        return true;
    }
    uint32_t curTimeout = 0U;
    rtError_t ret = rtGetOpExecuteTimeoutV2(&curTimeout);
    IDE_CTRL_VALUE_FAILED(
        ret == RT_ERROR_NONE, return false, "Get op execute timeout failed, skip adjust for data dump. ret=%d", ret);
    if (curTimeout >= OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS) {
        IDE_LOGI(
            "Current op execute timeout %ums is no less than %ums, no need to adjust for data dump.", curTimeout,
            OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS);
        return true;
    }
    ret = rtSetOpExecuteTimeOutWithMs(OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS);
    IDE_CTRL_VALUE_FAILED(
        ret == RT_ERROR_NONE, return false, "Set op execute timeout to %ums failed for data dump. ret=%d",
        OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS, ret);
    originOpExecuteTimeOut_ = curTimeout;
    opTimeoutModified_ = true;
    IDE_LOGI(
        "Adjust op execute timeout from %ums to %ums for data dump.", curTimeout, OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS);
    return true;
}

bool DumpManager::RestoreOpExecuteTimeOut()
{
    if (!opTimeoutModified_) {
        return true;
    }
    rtError_t ret = rtSetOpExecuteTimeOutWithMs(originOpExecuteTimeOut_);
    // 恢复失败时保持 opTimeoutModified_=true，以便下次关闭 data dump 时重试恢复
    IDE_CTRL_VALUE_FAILED(
        ret == RT_ERROR_NONE, return false, "Restore op execute timeout to %ums failed. ret=%d",
        originOpExecuteTimeOut_, ret);
    IDE_LOGI("Restore op execute timeout to %ums after data dump disabled.", originOpExecuteTimeOut_);
    opTimeoutModified_ = false;
    originOpExecuteTimeOut_ = 0U;
    return true;
}

void DumpManager::KFCResourceInit()
{
#if !defined(ADUMP_SOC_HOST) || ADUMP_SOC_HOST == 1
    if (isKFCInit_) {
        IDE_LOGD("KFC (Kernel Fusion Custom) resources have been initialized on all devices.");
        return;
    }
    std::vector<uint32_t> devList = AdumpDsmi::DrvGetDeviceList();

    for (uint32_t& deviceId : devList) {
        IDE_LOGI("Start to initialize KFC (Kernel Fusion Custom) resources on device %u.", deviceId);
        SharedPtr<OperatorPreliminary> opIniter = MakeSharedInstance<OperatorPreliminary>(GetDumpSetting(), deviceId);
        IDE_CTRL_VALUE_FAILED_NODO(
            opIniter != nullptr && opIniter->OperatorInit() == ADUMP_SUCCESS, return,
            "Failed to execute the resource initialization task on device %u.", deviceId);
        DumpManager::operatorMap_.emplace_back(std::move(opIniter));
        IDE_LOGI("KFC (Kernel Fusion Custom) executed on the device %u successfully.", deviceId);
    }
#endif
    isKFCInit_ = true;
}

int32_t DumpManager::ExceptionConfig(DumpType dumpType, const DumpConfig& dumpConfig)
{
    if (exceptionDumper_.IsRepeatEnableException(dumpType, dumpConfig)) {
        IDE_LOGW(
            "Exception dump has been enabled, not support enable exception dump[%s] again",
            DumpConfigConverter::DumpTypeToStr(dumpType).c_str());
        return ADUMP_SUCCESS;
    }

    if (dumpType == DumpType::AIC_ERR_DETAIL_DUMP && !CheckCoredumpSupportedPlatform()) {
        IDE_LOGE("Current platform does not support coredump mode.");
        return ADUMP_FAILED;
    }

    IDE_RUN_LOGI(
        "Set %s[%d] dump setting, status: %s, dump switch: %llu", DumpConfigConverter::DumpTypeToStr(dumpType).c_str(),
        dumpType, dumpConfig.dumpStatus.c_str(), dumpConfig.dumpSwitch);
    if (exceptionDumper_.ExceptionDumperInit(dumpType, dumpConfig) != ADUMP_SUCCESS) {
        IDE_LOGW("Failed to initialize the exception dump.");
        return ADUMP_SUCCESS;
    }
    dumpSetting_.InitDumpSwitch(dumpConfig.dumpSwitch & DUMP_SWITCH_MASK);
    IDE_CTRL_VALUE_WARN(
        RegsiterExceptionCallback(), return ADUMP_SUCCESS,
        "Failed to register the args exception dump callback function.");
    if (exceptionDumper_.GetCoredumpStatus()) { // 如果启动了coredump模式
        IDE_CTRL_VALUE_FAILED(
            rtRegDeviceStateCallbackEx(COREDUMP_CB_MODULE, &NotifyCoredumpCallback, DEV_CB_POS_BACK) == RT_ERROR_NONE,
            return ADUMP_FAILED, "Failed to register the coredump callback function to rtSetDevice.");
    }
    return ADUMP_SUCCESS;
}

int32_t DumpManager::SetDumpConfig(DumpType dumpType, const DumpConfig& dumpConfig)
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    if (dumpType == DumpType::EXCEPTION || dumpType == DumpType::ARGS_EXCEPTION ||
        dumpType == DumpType::AIC_ERR_DETAIL_DUMP) {
        return ExceptionConfig(dumpType, dumpConfig);
    }
    auto ret = dumpSetting_.Init(dumpType, dumpConfig);
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }
    // dump_mode 紧随 Init 发布（先于所有可失败早退）：发布太晚时早退路径会让 mode
    // 保持 0，接收侧按 0 位 fail-open。Init 后即就位。
    DumpOpCache::SetConfiguredDumpMode(dumpSetting_.GetDumpMode());

    // 启动Data Dump Server
    if (dumpConfig.dumpStatus != ADUMP_DUMP_STATUS_SWITCH_OFF) {
        // 会话代号不在此递增：重复 aclmdlSetDump 是支持的场景（换 tensor/stats/overflow），
        // 递增会让本会话已登记、尚待回传的条目判 MISS。
        IDE_CTRL_VALUE_FAILED(
            StartDataDumpServer(), return ADUMP_FAILED, "Start data dump server failed! dumpType=%s[%d]",
            DumpConfigConverter::DumpTypeToStr(dumpType).c_str(), dumpType);
        // 回收：流状态回调注册（失败仅告警不阻断 dump——回调缺失退化为 登记缓存 表容量兜底，
        // 不改变 dump 主功能；与快照回调同容错口径）
        (void)RegisterStreamStateCallback();
        // 后续失败不恢复超时时间，不影响功能。
        IDE_CTRL_VALUE_FAILED(AdjustOpExecuteTimeOut(), return ADUMP_FAILED, "Adjust op execute timeout failed.");
    }

    if (CheckBinValidation() && (isKFCInit_ == false)) {
        auto kfcBind = std::bind(&DumpManager::KFCResourceInit, this);
        std::thread kfcThread(kfcBind);
        kfcThread.join();
        if (!isKFCInit_) {
            IDE_LOGE("SetDumpConfig failed due to KFC (Kernel Fusion Custom) resource initialization error.");
            DumpManager::operatorMap_.clear();
            return ADUMP_FAILED;
        }
    }

    // 不在此写设备开关：配置链的线程可能没有 context（早于 aclrtSetDevice 或晚于 aclrtResetDevice），
    // H2D 写报 107002 会让 finalize 失败、下一轮 init 连锁报错。只置脏，由持有 context 的下发路径
    // 在下次下发前刷新——重复 aclmdlSetDump 换 tensor/stats/overflow 也靠这条生效。
    OperatorDumper::MarkDevMemSwitchDirty();

    IDE_RUN_LOGI(
        "Set %s[%d] dump setting, status: %s, mode: %s, data: %s, dump switch: %llu, path:%s, dump stats:%s.",
        DumpConfigConverter::DumpTypeToStr(dumpType).c_str(), dumpType, dumpConfig.dumpStatus.c_str(),
        dumpConfig.dumpMode.c_str(), dumpConfig.dumpData.c_str(), dumpConfig.dumpSwitch, dumpConfig.dumpPath.c_str(),
        StrUtils::ToString(dumpConfig.dumpStatsItem).c_str());
    // 把用户配置的落盘目录发布到 impl 层缓存，供新链路（adx_dump_receive）拼落盘文件名——
    // 其所在目标不含本目录 include 路径，不能直接 include dump_manager.h。
    // 须发布 InitDumpPath 初始化后的值而非原始配置：初始化会给路径追加时间戳目录，
    // 老链路 FillDumpPath 同样取 setting_.GetDumpPath()——发布原始值会让新老链路落盘
    // 根目录分裂。dump 关闭时 InitDumpPath 未运行，回退原始值。
    const std::string initializedDumpPath = dumpSetting_.GetDumpPath();
    DumpOpCache::SetConfiguredDumpPath(initializedDumpPath.empty() ? dumpConfig.dumpPath : initializedDumpPath);
    // user 线程有 context：提前保存并拉起 D2H 拷贝 worker。整网（aclmdlExecute/GE）
    // 路径不经过 OperatorDumper::Launch()，若不在此预拉起，回传只能退化为回调线程内
    // 直拷——回调线程无 context，拷贝失败落零填充占位。
    DumpMemory::SaveCurrentContext();
    return ADUMP_SUCCESS;
}

int32_t DumpManager::SetDumpConfig(const char* dumpConfigData, size_t dumpConfigSize, const char* dumpConfigPath)
{
    std::lock_guard<std::mutex> lk(resourceMtx2_);
    if ((dumpConfigData == nullptr) || (dumpConfigSize == 0U) || (dumpConfigPath == nullptr)) {
        IDE_LOGE("Set dump config failed. Config data is null or empty.");
        return ADUMP_FAILED;
    }
    DumpConfig dumpConfig;
    DumpDfxConfig dumpDfxConfig;
    DumpType dumpType;
    bool needDump = true;
    DumpConfigConverter converter{dumpConfigData, dumpConfigSize, dumpConfigPath};
    int32_t ret = converter.Convert(dumpType, dumpConfig, needDump, dumpDfxConfig);
    if (ret != ADUMP_SUCCESS) {
        IDE_LOGE("Parse dump config from memory[%s] failed.", dumpConfigData);
        return ADUMP_INPUT_FAILED;
    }

    // 开启KernelDataDump
    ret = KernelDfxDumper::Instance().EnableDfxDumper(dumpDfxConfig);
    IDE_CTRL_VALUE_FAILED(ret == ADUMP_SUCCESS, return ret, "Enable kernel dfx dump failed.");

    if (!needDump) {
        return ADUMP_SUCCESS;
    }

    // 已开启exception dump：不支持重复使能，不更新配置缓存，不重复回调注册模块组件
    if (exceptionDumper_.IsRepeatEnableException(dumpType, dumpConfig)) {
        IDE_LOGW(
            "Exception dump has been enabled, not support enable exception dump[%s] again",
            DumpConfigConverter::DumpTypeToStr(dumpType).c_str());
        return ADUMP_SUCCESS;
    }

    (void)dumpConfigInfo_.assign(dumpConfigData, dumpConfigSize);
    IDE_LOGI("Dump config info set: addr=%p, size=%zu", dumpConfigInfo_.data(), dumpConfigInfo_.size());
    ret = SetDumpConfig(dumpType, dumpConfig);
    // 同步触发callback事件
    for (auto& item : enableCallbackFunc_) {
        IDE_LOGI("SetDumpConfig HandleDumpEvent start for module [%zu]", item.first);
        HandleDumpEvent(item.first, DumpEnableAction::ENABLE);
    }
    IDE_CTRL_VALUE_FAILED(ret == ADUMP_SUCCESS, return ret, "Set dump config failed.");
    (void)openedDump_.insert(dumpType);
    return ADUMP_SUCCESS;
}

int32_t DumpManager::UnSetDumpConfig()
{
    std::lock_guard<std::mutex> lk(resourceMtx2_);
    DumpConfig config;
    config.dumpStatus = ADUMP_DUMP_STATUS_SWITCH_OFF;
    config.dumpSwitch = 0;
    for (const auto dumpType : openedDump_) {
        if (IsEnableDump(dumpType)) {
            const auto ret = SetDumpConfig(dumpType, config);
            IDE_CTRL_VALUE_FAILED(
                ret == ADUMP_SUCCESS, return ADUMP_FAILED, "[Set][Dump]Set dump off failed! dumpType=%s[%d], ret=%d",
                DumpConfigConverter::DumpTypeToStr(dumpType).c_str(), dumpType, ret);
            IDE_LOGI(
                "[Set][Dump]Set dump off successfully, dumpType=%s[%d]",
                DumpConfigConverter::DumpTypeToStr(dumpType).c_str(), dumpType);
        }
    }
    openedDump_.clear();
    // 同步触发callback事件
    for (auto& item : disableCallbackFunc_) {
        IDE_LOGI("UnSetDumpConfig start for module [%zu]", item.first);
        HandleDumpEvent(item.first, DumpEnableAction::DISABLE);
    }
    dumpConfigInfo_.clear();
    IDE_LOGI("Dump config info cleared.");

    // 等待所有 dump 操作完成并清理资源
    DumpResourceSafeMap::Instance().waitAndClear();
    // 释放device资源
    OperatorDumper::FreeDevMemCache();
    // 停止data dump server
    IDE_CTRL_VALUE_FAILED(StopDataDumpServer(), return ADUMP_FAILED, "Stop data dump server failed!");
    // 恢复算子超时时间
    IDE_CTRL_VALUE_FAILED(RestoreOpExecuteTimeOut(), return ADUMP_FAILED, "Restore op execute timeout failed!");

    return ADUMP_SUCCESS;
}

std::vector<std::string> DumpManager::GetBinNames() const
{
    auto plat = PlatformReflection<DataDumpInterface>::CreatePlatform(dumpSetting_.GetPlatformType());
    if (plat == nullptr) {
        return {};
    }
    return plat->GetKfcBinNames();
}

bool DumpManager::CheckBinValidation()
{
    const std::vector<std::string> opNames = GetBinNames();
    if ((dumpSetting_.GetDumpData().compare(DUMP_STATS_DATA) != 0) || opNames.empty()) {
        IDE_LOGI("CheckBinValidation result is false");
        return false;
    }
    for (const auto& opName : opNames) {
        const std::string opPath = LibPath::Instance().GetTargetPath(opName);
        IDE_CTRL_VALUE_FAILED(!opPath.empty(), continue, "Received an empty path for file %s.", opName.c_str());
        if (FileUtils::IsFileExist(opPath)) {
            IDE_LOGI("CheckBinValidation result is true with file %s", opName.c_str());
            return true;
        }
    }
    IDE_LOGI("CheckBinValidation result is false");
    return false;
}

bool DumpManager::IsEnableDump(DumpType dumpType)
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    if (dumpType == DumpType::ARGS_EXCEPTION) {
        return exceptionDumper_.GetArgsExceptionStatus() || exceptionDumper_.GetCoredumpStatus();
    } else if (dumpType == DumpType::OPERATOR) {
        return dumpSetting_.GetDumpStatus();
    } else if (dumpType == DumpType::OP_OVERFLOW) {
        return dumpSetting_.GetDumpDebugStatus();
    } else if (dumpType == DumpType::EXCEPTION) {
        return exceptionDumper_.GetExceptionStatus();
    } else if (dumpType == DumpType::AIC_ERR_DETAIL_DUMP) {
        return exceptionDumper_.GetCoredumpStatus();
    } else {
        IDE_LOGW(
            "Dump type %d is not supported, dumpType should be one of: ARGS_EXCEPTION(%d), "
            "OPERATOR(%d), OP_OVERFLOW(%d), EXCEPTION(%d), AIC_ERR_DETAIL_DUMP(%d).",
            static_cast<int32_t>(dumpType), static_cast<int32_t>(DumpType::ARGS_EXCEPTION),
            static_cast<int32_t>(DumpType::OPERATOR), static_cast<int32_t>(DumpType::OP_OVERFLOW),
            static_cast<int32_t>(DumpType::EXCEPTION), static_cast<int32_t>(DumpType::AIC_ERR_DETAIL_DUMP));
    }

    return false;
}

int32_t DumpManager::GetInputOutputTensors(
    const std::string& opType, const std::string& opName, const std::vector<TensorInfoV2>& tensors,
    std::vector<DumpTensor>& inputTensors, std::vector<DumpTensor>& outputTensors)
{
    for (const auto& tensorInfo : tensors) {
        if (tensorInfo.tensorAddr == nullptr || tensorInfo.tensorSize == 0) {
            IDE_LOGW(
                "Tensor of op=%s[%s] is empty, addr=%p, size=%zu, skip it.", opName.c_str(), opType.c_str(),
                tensorInfo.tensorAddr, tensorInfo.tensorSize);
            continue;
        }

        if (tensorInfo.placement != TensorPlacement::kOnDeviceHbm) {
            IDE_LOGW("Tensor of op=%s[%s] is not on device, skip it.", opName.c_str(), opType.c_str());
            continue;
        }

        if (tensorInfo.type == TensorType::INPUT) {
            inputTensors.emplace_back(tensorInfo);
        } else if (tensorInfo.type == TensorType::OUTPUT) {
            outputTensors.emplace_back(tensorInfo);
        }
    }
    return ADUMP_SUCCESS;
}

bool DumpManager::IsEnableDumpOperatorWithCapture(
    const std::string& opType, const std::string& opName, aclrtStream stream)
{
    rtStreamCaptureStatus status = RT_STREAM_CAPTURE_STATUS_MAX;
    rtModel_t captureMdl = nullptr;
    int32_t ret = rtStreamGetCaptureInfo(stream, &status, &captureMdl);
    if (ret != ACL_SUCCESS) {
        IDE_LOGW("Get stream capture info error: %d, will switch to common dump", ret);
        return false;
    }
    IDE_LOGI("%s[%s] : stream capture status: %d", opName.c_str(), opType.c_str(), status);
    if (status != RT_STREAM_CAPTURE_STATUS_ACTIVE) {
        return false;
    }
    // 取到 model 句柄的同一时机注册图销毁回调，回调按句柄定点回收该图的登记条目。
    // 注册失败仅告警（漏回收由容量兜底，不影响 dump）。
    if (captureMdl != nullptr && !RegisterModelDestroyCallback(captureMdl)) {
        IDE_LOGW("Register model destroy callback failed, op %s[%s].", opName.c_str(), opType.c_str());
    }
    return true;
}

int32_t DumpManager::DumpOperatorWithCfg(
    const std::string& opType, const std::string& opName, const std::vector<TensorInfo>& tensors, aclrtStream stream,
    const DumpCfg& dumpCfg)
{
    if (IsCurrentDeviceCcDumpRestricted()) {
        return ADUMP_SUCCESS;
    }
    std::lock_guard<std::mutex> lk(resourceMtx_);
    if (!dumpSetting_.GetDumpStatusEx() && !dumpSetting_.GetDumpDebugStatus()) {
        IDE_LOGW("Both operator and overflow dump are disabled; data cannot be dumped.");
        return ADUMP_SUCCESS;
    }

    bool isInvalid = dumpCfg.numAttrs != 0UL && dumpCfg.attrs == nullptr;
    IDE_CTRL_VALUE_FAILED(
        !isInvalid, return ADUMP_FAILED, "The dump cfg attrs is null pointer! op=%s[%s].", opName.c_str(),
        opType.c_str());

    std::vector<DumpTensor> inputTensors;
    std::vector<DumpTensor> outputTensors;
    int32_t ret =
        GetInputOutputTensors(opType, opName, ConvertTensorInfoToDumpTensorV2(tensors), inputTensors, outputTensors);
    IDE_CTRL_VALUE_FAILED(
        ret == ADUMP_SUCCESS, return ADUMP_FAILED, "Get input and output tensors failed! op=%s[%s].", opName.c_str(),
        opType.c_str());
    IDE_CTRL_VALUE_WARN(
        !inputTensors.empty() || !outputTensors.empty(), return ADUMP_SUCCESS, "No tensor need to dump. op=%s[%s].",
        opName.c_str(), opType.c_str());

    if (IsEnableDumpOperatorWithCapture(opType, opName, stream)) {
        if (dumpSetting_.GetDumpDebugStatus() || dumpSetting_.IsDumpDataStats()) {
            IDE_LOGI("Overflow dump and statistics collection are not allowed in a captured stream.");
            return ADUMP_SUCCESS;
        }
        return DumpOperatorWithCapture(opType, opName, inputTensors, outputTensors, stream);
    }

    OperatorDumper opDumper(opType, opName);
    ret = opDumper.SetDumpSetting(dumpSetting_)
              .RuntimeStream(stream)
              .InputDumpTensor(inputTensors)
              .OutputDumpTensor(outputTensors)
              .LaunchWithCfg(dumpCfg);
    IDE_CTRL_VALUE_FAILED(
        ret == ADUMP_SUCCESS, return ret, "Launch dump operator with dump cfg failed! op=%s[%s].", opName.c_str(),
        opType.c_str());
    return ADUMP_SUCCESS;
}

int32_t DumpManager::DumpOperator(
    const std::string& opType, const std::string& opName, const std::vector<TensorInfo>& tensors, aclrtStream stream)
{
    return DumpOperatorV2(opType, opName, ConvertTensorInfoToDumpTensorV2(tensors), stream);
}

int32_t DumpManager::DumpOperatorV2(
    const std::string& opType, const std::string& opName, const std::vector<TensorInfoV2>& tensors, aclrtStream stream)
{
    if (IsCurrentDeviceCcDumpRestricted()) {
        return ADUMP_SUCCESS;
    }
    std::lock_guard<std::mutex> lk(resourceMtx_);
    if (!dumpSetting_.GetDumpStatus() && !dumpSetting_.GetDumpDebugStatus()) {
        IDE_LOGW("Both operator and overflow dump are disabled; dumping is skipped.");
        return ADUMP_SUCCESS;
    }

    std::vector<DumpTensor> inputTensors;
    std::vector<DumpTensor> outputTensors;
    int32_t ret = GetInputOutputTensors(opType, opName, tensors, inputTensors, outputTensors);
    IDE_CTRL_VALUE_FAILED(
        ret == ADUMP_SUCCESS, return ADUMP_FAILED, "Get input and output tensors failed! opName: %s, opType: %s",
        opName.c_str(), opType.c_str());

    if (IsEnableDumpOperatorWithCapture(opType, opName, stream)) {
        if (dumpSetting_.GetDumpDebugStatus() || dumpSetting_.IsDumpDataStats()) {
            IDE_LOGI("Overflow dump and statistics collection are not allowed in a captured stream.");
            return ADUMP_SUCCESS;
        }
        return DumpOperatorWithCapture(opType, opName, inputTensors, outputTensors, stream);
    }

    OperatorDumper opDumper(opType, opName);
    ret = opDumper.SetDumpSetting(dumpSetting_)
              .RuntimeStream(stream)
              .InputDumpTensor(inputTensors)
              .OutputDumpTensor(outputTensors)
              .Launch();
    IDE_CTRL_VALUE_FAILED(
        ret == ADUMP_SUCCESS, return ret, "Launch dump operator failed! op=%s[%s].", opName.c_str(), opType.c_str());
    return ADUMP_SUCCESS;
}

int32_t DumpManager::DumpOperatorWithCapture(
    const std::string& opType, const std::string& opName, const std::vector<DumpTensor>& inputTensors,
    const std::vector<DumpTensor>& outputTensors, aclrtStream mainStream)
{
    if (mainStream == nullptr) {
        IDE_LOGE("mainStream is nullptr.");
        return ADUMP_FAILED;
    }

    if (!isCaptureDumpServerInit_.load(std::memory_order_relaxed)) {
        IDE_CTRL_VALUE_FAILED(StartDataDumpServer(), return ADUMP_FAILED, "Start data dump server failed!");
        isCaptureDumpServerInit_.store(true, std::memory_order_relaxed);
    }

    uint32_t streamId = 0;
    uint32_t taskId = 0;
    uint32_t deviceId = 0;
    std::string dumpPath;
    int32_t ret = CollectStreamContextInfo(mainStream, opName, opType, streamId, taskId, deviceId, dumpPath);
    if (ret != ADUMP_SUCCESS) {
        IDE_LOGE("%s(%s) collect stream context info failed.", opName.c_str(), opType.c_str());
        return ret;
    }

    // 本路径（图捕获/回放）的落盘拷贝跑在 dump 回调线程，该线程无 context
    // （rtMallocHost/rtMemcpy 全 107002，数据段落零填充）；且不经 OperatorDumper::Launch，
    // 存 context 的时机（SetDumpConfig）又早于 aclrtSetDevice。此处是本路径唯一
    // 处于 aclnn 调用栈内、主线程持有 context 的位置，故在这里
    // SaveCurrentContext()：按本线程 deviceId 分槽预存 ctx 并拉起 CopyWorker
    // （回调线程的拷贝任务各自带 deviceId，worker 按任务快照取对应分槽 / rtSetDevice 兜底）。
    DumpMemory::SaveCurrentContext();

    std::string mainStreamKey = std::to_string(streamId) + "_" + std::to_string(taskId);
    DumpInfoParams params = {
        mainStreamKey, inputTensors, outputTensors, opType, opName, streamId, taskId, deviceId, 0, 0, dumpPath};
    ret = GetDumpInfoFromMap(params);
    std::shared_ptr<DumpStreamInfo> dumpInfoPtr = DumpResourceSafeMap::Instance().get(mainStreamKey);
    if (ret != ADUMP_SUCCESS || dumpInfoPtr == nullptr) {
        IDE_LOGE("%s(%s) get dump info failed.", opName.c_str(), opType.c_str());
        return ADUMP_FAILED;
    }
    IDE_LOGI("%s(%s) dump data : create DumpStreamInfo success", opName.c_str(), opType.c_str());

    ret = SetupAsyncDump(dumpInfoPtr, opName, opType, mainStream);
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }
    IDE_LOGI(
        "%s(%s) set main stream %u, dump stream %u, callback function success", opName.c_str(), opType.c_str(),
        dumpInfoPtr->streamId, dumpInfoPtr->dumpStmId);

    return ADUMP_SUCCESS;
}

void DumpManager::AddExceptionOp(const OperatorInfo& opInfo) { exceptionDumper_.AddDumpOperator(opInfo); }

void DumpManager::AddExceptionOpV2(const OperatorInfoV2& opInfo) { exceptionDumper_.AddDumpOperatorV2(opInfo); }

void DumpManager::ConvertOperatorInfo(const OperatorInfo& opInfo, OperatorInfoV2& operatorInfoV2) const
{
    operatorInfoV2.agingFlag = opInfo.agingFlag;
    operatorInfoV2.taskId = opInfo.taskId;
    operatorInfoV2.streamId = opInfo.streamId;
    operatorInfoV2.deviceId = opInfo.deviceId;
    operatorInfoV2.contextId = opInfo.contextId;
    operatorInfoV2.opType = opInfo.opType;
    operatorInfoV2.opName = opInfo.opName;
    operatorInfoV2.tensorInfos = ConvertTensorInfoToDumpTensorV2(opInfo.tensorInfos);
    operatorInfoV2.deviceInfos = opInfo.deviceInfos;
    operatorInfoV2.additionalInfo = opInfo.additionalInfo;
}

std::vector<TensorInfoV2> DumpManager::ConvertTensorInfoToDumpTensorV2(const std::vector<TensorInfo>& tensorInfos) const
{
    std::vector<TensorInfoV2> tensors;
    tensors.reserve(tensorInfos.size());
    for (const auto& tensorInfo : tensorInfos) {
        TensorInfoV2 tensor = {};
        ConvertTensorInfo(tensorInfo, tensor);
        tensors.emplace_back(tensor);
    }
    return tensors;
}

void DumpManager::ConvertTensorInfo(const TensorInfo& tensorInfo, TensorInfoV2& tensor) const
{
    tensor.dataType = tensorInfo.dataType;
    tensor.format = tensorInfo.format;
    tensor.placement = tensorInfo.placement;
    tensor.tensorAddr = tensorInfo.tensorAddr;
    tensor.tensorSize = tensorInfo.tensorSize;
    tensor.type = tensorInfo.type;
    tensor.addrType = tensorInfo.addrType;
    tensor.argsOffSet = tensorInfo.argsOffSet;
    std::vector<int64_t> shape = tensorInfo.shape;
    for (auto dim : shape) {
        tensor.shape.emplace_back(static_cast<uint64_t>(dim));
    }
    std::vector<int64_t> originShape = tensorInfo.originShape;
    for (auto dim : originShape) {
        tensor.originShape.emplace_back(static_cast<uint64_t>(dim));
    }
}

int32_t DumpManager::DelExceptionOp(uint32_t deviceId, uint32_t streamId)
{
    return exceptionDumper_.DelDumpOperator(deviceId, streamId);
}

int32_t DumpManager::DumpExceptionInfo(const rtExceptionInfo& exception)
{
    return exceptionDumper_.DumpException(exception);
}

uint64_t DumpManager::AdumpGetDumpSwitch()
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    return dumpSetting_.GetDumpSwitch();
}

bool DumpManager::RegsiterExceptionCallback()
{
    if (!registered_ && rtRegTaskFailCallbackByModule(EXCEPTION_CB_MODULE, ExceptionCallback) == RT_ERROR_NONE) {
        registered_ = true;
    }
    IDE_LOGI("Register exception callback, registered: %d", static_cast<int32_t>(registered_));
    return registered_;
}

DumpSetting DumpManager::GetDumpSetting() const { return dumpSetting_; }

void DumpManager::ExceptionModeDowngrade() { exceptionDumper_.ExceptionModeDowngrade(); }

bool DumpManager::IsEnabledExceptionDump()
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    return exceptionDumper_.IsEnabledExceptionDump();
}

int32_t DumpManager::RegisterCallback(uint32_t moduleId, AdumpCallback enableFunc, AdumpCallback disableFunc)
{
    if (enableFunc == nullptr) {
        IDE_LOGE("Register callback failed: enableFunc is null for module %u", moduleId);
        return ADUMP_FAILED;
    }
    if (disableFunc == nullptr) {
        IDE_LOGE("Register callback failed: disableFunc is null for module %u", moduleId);
        return ADUMP_FAILED;
    }
    std::lock_guard<std::mutex> lk(resourceMtx2_);
    enableCallbackFunc_[moduleId] = enableFunc;
    disableCallbackFunc_[moduleId] = disableFunc;
    IDE_LOGI("Registered callback for module %u", moduleId);
    return HandleDumpEvent(moduleId, DumpEnableAction::AUTO);
}

namespace {
// strerror 为非可重入库函数，多线程环境下使用 std::error_code 获取等价的错误描述（glibc 文本一致）。
std::string SafeErrnoString() { return std::error_code(errno, std::generic_category()).message(); }

int32_t CheckOpInfoRecordPath(const std::string& dumpPath, std::string& normalizedPath)
{
    Adx::Path path(dumpPath);
    if (path.Empty()) {
        REPORT_EP0006_INVALID_ARGUMENT(
            FUNC_NAME_ACL_OP_START_DUMP_ARGS, dumpPath, FUNC_ACL_OP_START_DUMP_ARGS_PARAM_PATH,
            ADUMP_REASON_PARAM_PATH_EMPTY);
        return -1;
    }
    if (!path.Exist()) {
        if (!path.CreateDirectory(true)) {
            std::string reason = StrUtils::Format(ADUMP_REASON_PARAM_PATH_CREATE_DIR_ERROR, SafeErrnoString().c_str());
            REPORT_EP0006_INVALID_ARGUMENT(
                FUNC_NAME_ACL_OP_START_DUMP_ARGS, dumpPath, FUNC_ACL_OP_START_DUMP_ARGS_PARAM_PATH, reason);
            return -1;
        }
    }
    if (!path.IsDirectory()) {
        REPORT_EP0006_INVALID_ARGUMENT(
            FUNC_NAME_ACL_OP_START_DUMP_ARGS, dumpPath, FUNC_ACL_OP_START_DUMP_ARGS_PARAM_PATH,
            ADUMP_REASON_PARAM_PATH_NOT_DIRECTORY);
        return -1;
    }
    constexpr uint32_t accessMode = static_cast<uint32_t>(M_R_OK) | static_cast<uint32_t>(M_W_OK);
    if (!path.Asccess(accessMode)) {
        REPORT_EP0006_INVALID_ARGUMENT(
            FUNC_NAME_ACL_OP_START_DUMP_ARGS, dumpPath, FUNC_ACL_OP_START_DUMP_ARGS_PARAM_PATH,
            ADUMP_REASON_PATH_NO_PERMISSION);
        return -1;
    }
    normalizedPath = path.GetString();
    return 0;
}
} // namespace

int32_t DumpManager::StartDumpArgs(const std::string& dumpPath)
{
    uint64_t dumpSwitch = 0;
    {
        std::lock_guard<std::mutex> lk(resourceMtx_);
        dumpSwitch = dumpSetting_.GetDumpSwitch();
        if ((dumpSwitch & OP_INFO_RECORD_DUMP) == OP_INFO_RECORD_DUMP) {
            REPORT_EP0008_API_CALL_SEQUENCE(FUNC_NAME_ACL_OP_START_DUMP_ARGS, ADUMP_REASON_API_CALLED_REPEATEDLY);
            return -1;
        }
        std::string normalizedPath;
        if (CheckOpInfoRecordPath(dumpPath, normalizedPath) != 0) {
            return -1;
        }

        dumpSwitch |= OP_INFO_RECORD_DUMP;
        dumpSetting_.InitDumpSwitch(dumpSwitch);
        opInfoRecordPath_ = normalizedPath;
    }
    std::string dumpConfigSnapshot;
    std::vector<AdumpCallback> enableCallbacks;
    {
        std::lock_guard<std::mutex> lk(resourceMtx2_);
        dumpConfigSnapshot = dumpConfigInfo_;
        enableCallbacks.reserve(enableCallbackFunc_.size());
        for (auto& item : enableCallbackFunc_) {
            enableCallbacks.push_back(item.second);
        }
    }
    for (auto& callback : enableCallbacks) {
        callback(dumpSwitch, dumpConfigSnapshot.data(), static_cast<int32_t>(dumpConfigSnapshot.size()));
    }
    IDE_RUN_LOGI("OpInfoRecord start success!");
    return 0;
}

int32_t DumpManager::StopDumpArgs()
{
    uint64_t dumpSwitch = 0;
    {
        std::lock_guard<std::mutex> lk(resourceMtx_);
        dumpSwitch = dumpSetting_.GetDumpSwitch();
        if ((dumpSwitch & OP_INFO_RECORD_DUMP) != OP_INFO_RECORD_DUMP) {
            return 0;
        }
        IDE_RUN_LOGI("OpInfoRecord Stop Entry!");
        dumpSwitch &= ~OP_INFO_RECORD_DUMP;
        dumpSetting_.InitDumpSwitch(dumpSwitch);
    }
    std::string dumpConfigSnapshot;
    std::vector<AdumpCallback> disableCallbacks;
    {
        std::lock_guard<std::mutex> lk(resourceMtx2_);
        dumpConfigSnapshot = dumpConfigInfo_;
        disableCallbacks.reserve(disableCallbackFunc_.size());
        for (auto& item : disableCallbackFunc_) {
            disableCallbacks.push_back(item.second);
        }
    }
    for (auto& callback : disableCallbacks) {
        callback(dumpSwitch, dumpConfigSnapshot.data(), static_cast<int32_t>(dumpConfigSnapshot.size()));
    }
    IDE_RUN_LOGI("OpInfoRecord success!");
    return 0;
}

const char* DumpManager::GetExtraExceptionDumpPath()
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    exceptionDumper_.CreateExtraDumpPath();
    return exceptionDumper_.GetExtraDumpCPath();
}

const char* DumpManager::GetDataDumpPath()
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    return dumpSetting_.GetDumpCPath();
}

int32_t DumpManager::GetExceptionDumpPath(std::string& path)
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    return exceptionDumper_.GetExceptionDumpPath(path);
}

int32_t DumpManager::SaveExceptionInfo(
    const std::string& fileName, const std::string& userTag, const std::vector<TensorInfo>& tensors)
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    return exceptionDumper_.SaveExceptionInfo(fileName, userTag, tensors);
}

int32_t DumpManager::SaveFile(const char* data, size_t dataLen, const char* fileName, SaveType type)
{
    if (IsCurrentDeviceCcDumpRestricted()) {
        return ADUMP_SUCCESS;
    }
    // opInfoRecordPath_ 写侧在 StartDumpArgs 的 resourceMtx_ 内，读侧在此同步拷贝快照，
    // 避免并发 StartDumpArgs 换路径时 std::string 撕裂读。
    std::string opInfoRecordPathSnapshot;
    {
        std::lock_guard<std::mutex> lk(resourceMtx_);
        opInfoRecordPathSnapshot = opInfoRecordPath_;
    }
    std::string canonicalPath;
    if (!Adx::Path::BuildFullPathUnderRoot(opInfoRecordPathSnapshot, fileName, canonicalPath)) {
        IDE_LOGE("invalid fileName[%s], may escape root path.", fileName);
        return -1;
    }
    int32_t openFlag = 0;
    if (type == SaveType::OVERWRITE) {
        openFlag = O_CREAT | O_WRONLY | O_TRUNC;
    } else {
        openFlag = O_CREAT | O_WRONLY | O_APPEND;
    }
    File file(canonicalPath, openFlag);

    if (file.IsFileOpen() != 0) {
        IDE_LOGE("open file[%s] failed!", fileName);
        return -1;
    }
    int64_t ret = file.Write(data, dataLen);
    IDE_CTRL_VALUE_FAILED(ret >= 0, return -1, "Save file %s failed!", fileName);

    IDE_LOGI("DumpJsonToFile %s success!", fileName);
    return 0;
}

int32_t DumpManager::CallbackEnvExceptionDumpEvent(AdumpCallback callbackFunc)
{
    if (isEnvExceptionDump_) {
        IDE_LOGI("Callback module when exception dump enabled with env.");
        if (exceptionDumper_.GetArgsExceptionStatus() || exceptionDumper_.GetCoredumpStatus()) {
            return callbackFunc(DUMP_SWITCH_L0_MACK, nullptr, 0);
        } else if (exceptionDumper_.GetExceptionStatus()) {
            return callbackFunc(DUMP_SWITCH_L1_MACK, nullptr, 0);
        }
    }
    return ADUMP_SUCCESS;
}

// DUMP 配置变化时，触发dump事件，同步回调用户接口
int32_t DumpManager::HandleDumpEvent(uint32_t moduleId, DumpEnableAction action)
{
    const uint64_t dumpSwitch = dumpSetting_.GetDumpSwitch();
    auto callbackFunc = disableCallbackFunc_[moduleId];
    if (action == DumpEnableAction::ENABLE) {
        callbackFunc = enableCallbackFunc_[moduleId];
        // 回调环境变量开启exception dump
        (void)CallbackEnvExceptionDumpEvent(callbackFunc);
    }
    if (action == DumpEnableAction::AUTO) {
        // 回调环境变量开启exception dump
        (void)CallbackEnvExceptionDumpEvent(enableCallbackFunc_[moduleId]);
        if (dumpConfigInfo_.data() == nullptr || dumpConfigInfo_.size() == 0U) {
            IDE_LOGW("Config data is null or empty. Not trigger HandleDumpEvent.");
            return ADUMP_SUCCESS;
        }
        if (dumpSwitch > 0U) {
            callbackFunc = enableCallbackFunc_[moduleId];
        }
    }

    if (!callbackFunc) {
        IDE_LOGE("No registered callback for module %u", moduleId);
        return ADUMP_FAILED;
    }

    IDE_LOGI("HandleDumpEvent callbackFunc start for module [%zu]", moduleId);
    IDE_LOGI("HandleDumpEvent callbackFunc switch [%" PRIu64 "]", dumpSwitch);
    IDE_LOGI(
        "HandleDumpEvent callbackFunc Dump config info: addr=%p, size=%zu", dumpConfigInfo_.data(),
        dumpConfigInfo_.size());
    int32_t result = callbackFunc(dumpSwitch, dumpConfigInfo_.data(), dumpConfigInfo_.size());
    IDE_LOGI("callbackFunc returned: %d", result);
    return result;
}

#ifdef __ADUMP_LLT
void DumpManager::Reset()
{
    registered_ = false;
    exceptionDumper_.Reset();
}

bool DumpManager::GetKFCInitStatus() { return isKFCInit_; }

void DumpManager::SetKFCInitStatus(bool status) { isKFCInit_ = status; }
#endif

int32_t DumpManager::RegisterExceptionDumpCallback(ExceptionDumpCallback callback)
{
    return exceptionDumper_.RegisterExceptionDumpCallback(callback);
}

int32_t DumpManager::UnregisterExceptionDumpCallback(ExceptionDumpCallback callback)
{
    return exceptionDumper_.UnregisterExceptionDumpCallback(callback);
}

} // namespace Adx
