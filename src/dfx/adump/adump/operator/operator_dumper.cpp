/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "operator_dumper.h"
#include <atomic>
#include "runtime/rt.h"
#include "rts/rts_device.h"
#include "rts/rts_stream.h"
#include "rts/rts_kernel.h"
#include "runtime/stream.h"
#include "aicpu_sched/common/aicpu_task_struct.h"
#include "dump_datatype.h"
#include "dump_memory.h"
#include "dump_op_dispatcher.h"
#include "dump_ability_probe.h"
#include "dump_op_cache.h"
#include "adump_dsmi.h"
#include "log/adx_log.h"

namespace Adx {
namespace {
constexpr uint32_t AI_CPU_LOAD_FLAG = 1U;
constexpr uint32_t TASK_ID_BITS_MASK = 0x0000FFFFU; // 16 bits, 1111,1111,1111,1111
constexpr int32_t TASK_ID_LEN_16 = 16;
constexpr char DUMP_KERNAL_OP_NAME[] = "DumpDataInfo";
// Dump开关的device内存
void* g_devMemDumpSwitch{nullptr};
// 配置在开关分配之后又变过（重复 aclmdlSetDump 换 tensor/stats/overflow）：开关内存里还是旧位图，
// 由下次下发补写。常态为 false，检查只是一次 atomic 读。
std::atomic<bool> g_devMemSwitchDirty{false};
// 配置版本：每次配置变更自增。写设备前先取快照，写完仅当版本未变才清脏——否则说明写入期间
// 又有新配置落地，脏标记必须留着，由下一次下发再补写。
std::atomic<uint32_t> g_devMemSwitchVersion{0U};
// 静态图下发Dump算子proto的device内存
std::vector<void*> g_devMemProtoInfo;
constexpr uint32_t DUMP_SWITCH_DUMP_TENSOR = 0x1U;
constexpr uint32_t DUMP_SWITCH_DUMP_STATS = 0x2U;
constexpr uint32_t DUMP_SWITCH_DUMP_OVERFLOW = 0x4U;
} // namespace

OperatorDumper::OperatorDumper(const std::string& opType, const std::string& opName) : opType_(opType), opName_(opName)
{}

OperatorDumper::OperatorDumper(const DumpSetting& setting) : setting_(setting) {}

OperatorDumper& OperatorDumper::SetDumpSetting(const DumpSetting& setting)
{
    setting_ = setting;
    return *this;
}

OperatorDumper& OperatorDumper::InputDumpTensor(const std::vector<DumpTensor>& inputTensors)
{
    inputTensors_ = inputTensors;
    return *this;
}
OperatorDumper& OperatorDumper::OutputDumpTensor(const std::vector<DumpTensor>& outputTensors)
{
    outputTensors_ = outputTensors;
    return *this;
}

int32_t OperatorDumper::InitDevMemDumpSwitch() const
{
    if (g_devMemDumpSwitch == nullptr) {
        const uint32_t versionBeforeAlloc = g_devMemSwitchVersion.load(std::memory_order_acquire);
        uint64_t dumpSwitchSize = static_cast<uint64_t>(sizeof(uint64_t));
        uint16_t moduleId = static_cast<uint16_t>(IDEDD);
        rtError_t rtRet = rtMalloc(&g_devMemDumpSwitch, dumpSwitchSize, RT_MEMORY_HBM, moduleId);
        IDE_CTRL_VALUE_FAILED(
            rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "rtMalloc for dump switch on device failed! ret: 0x%X", rtRet);
        IDE_LOGI("rtMalloc for dump switch on device success. addr: %p, size: %lu", g_devMemDumpSwitch, dumpSwitchSize);
        if (SetDevMemDumpSwitch() != ADUMP_SUCCESS) {
            IDE_LOGE("Init to set dump switch on device failed!");
            DumpMemory::FreeDevice(g_devMemDumpSwitch);
            return ADUMP_FAILED;
        }
        // 首次分配即按当前配置写入，此前累积的"待刷新"一并满足；写入期间若又有新配置则保留标记。
        if (g_devMemSwitchVersion.load(std::memory_order_acquire) == versionBeforeAlloc) {
            g_devMemSwitchDirty.store(false, std::memory_order_release);
        }
        return ADUMP_SUCCESS;
    }
    // 已分配：配置在分配之后变更过才补写。不下发时这里只是一次 atomic 读。
    if (g_devMemSwitchDirty.load(std::memory_order_acquire)) {
        return SetDevMemDumpSwitch();
    }
    return ADUMP_SUCCESS;
}

int32_t OperatorDumper::SetDevMemDumpSwitch() const
{
    if (g_devMemDumpSwitch != nullptr) {
        const uint32_t versionBeforeWrite = g_devMemSwitchVersion.load(std::memory_order_acquire);
        uint64_t dumpSwitch = GetDevMemDumpSwitch();
        uint64_t dumpSwitchSize = static_cast<uint64_t>(sizeof(uint64_t));
        rtError_t rtRet =
            rtMemcpy(g_devMemDumpSwitch, dumpSwitchSize, &dumpSwitch, dumpSwitchSize, RT_MEMCPY_HOST_TO_DEVICE);
        IDE_CTRL_VALUE_FAILED(
            rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "rtMemcpy for dump switch on device failed! ret: 0x%X", rtRet);
        // 写入期间有新配置落地（版本变了）：本次写入的已过期，保留脏标记由下次下发再补。
        if (g_devMemSwitchVersion.load(std::memory_order_acquire) == versionBeforeWrite) {
            g_devMemSwitchDirty.store(false, std::memory_order_release);
        }
        IDE_LOGI("Set dump switch on device success. addr: %p, dump switch: %lu", g_devMemDumpSwitch, dumpSwitch);
    }
    return ADUMP_SUCCESS;
}

uint64_t OperatorDumper::GetDevMemDumpSwitch() const
{
    uint64_t dumpSwitch = 0;
    if (setting_.GetDumpStatusEx()) {
        dumpSwitch |= (setting_.IsDumpDataStats()) ? DUMP_SWITCH_DUMP_STATS : DUMP_SWITCH_DUMP_TENSOR;
    }
    if (setting_.GetDumpDebugStatus()) {
        dumpSwitch |= DUMP_SWITCH_DUMP_OVERFLOW;
        if (!setting_.GetDumpStatusEx()) {
            // 默认tensor的溢出检测
            dumpSwitch |= DUMP_SWITCH_DUMP_TENSOR;
        }
    }
    return dumpSwitch;
}

void OperatorDumper::FreeDevMemProtoCache()
{
    for (void* devMemPtr : g_devMemProtoInfo) {
        DumpMemory::FreeDevice(devMemPtr);
    }
    g_devMemProtoInfo.clear();
    IDE_LOGI("Free all proto messages on device success.");
}

int32_t OperatorDumper::UpdateDevMemCache()
{
    FreeDevMemProtoCache();
    return SetDevMemDumpSwitch();
}

void OperatorDumper::FreeDevMemCache()
{
    if (g_devMemDumpSwitch != nullptr) {
        DumpMemory::FreeDevice(g_devMemDumpSwitch);
        IDE_LOGI("Free the dump switch on device success.");
    }
    // 内存已释放，下次分配会重新写入，待刷新标记与版本随之作废。
    g_devMemSwitchDirty.store(false, std::memory_order_release);
    g_devMemSwitchVersion.store(0U, std::memory_order_release);
    FreeDevMemProtoCache();
}

void OperatorDumper::MarkDevMemSwitchDirty()
{
    g_devMemSwitchDirty.store(true, std::memory_order_release);
    (void)g_devMemSwitchVersion.fetch_add(1U, std::memory_order_acq_rel);
}

OperatorDumper& OperatorDumper::RuntimeStream(aclrtStream stream)
{
    stream_ = stream;
    return *this;
}

int32_t OperatorDumper::Launch()
{
    // 本线程持有 device context，先存下来供落盘/回调线程 rtCtxSetCurrent 复用
    // （否则那些线程 rtMallocHost 返回 107002，D2H 拷贝失败、dump 无产物）。
    DumpMemory::SaveCurrentContext();
    IDE_LOGI(
        "Start to launch dump with cfg for op %s[%s], inputSize(%zu), outputSize(%zu).", opName_.c_str(),
        opType_.c_str(), inputTensors_.size(), outputTensors_.size());

    IDE_CTRL_VALUE_FAILED(FillOpMappingInfo() == ADUMP_SUCCESS, return ADUMP_FAILED, "Fill op mapping info failed!");

    IDE_CTRL_VALUE_FAILED(LaunchDumpKernel() == ADUMP_SUCCESS, return ADUMP_FAILED, "Launch dump kernel failed!");
    return ADUMP_SUCCESS;
}

int32_t OperatorDumper::LaunchWithCfg(const DumpCfg& dumpCfg)
{
    // 与 Launch() 同口径：本线程持有 device context，先快照下来供落盘/回调线程复用
    // （worker 的 context 快路径来自这份分槽快照；缺失时每个任务只能走 rtSetDevice 兜底）。
    // 本函数不建立 context，只快照本线程已有的——放在 InitDevMemDumpSwitch 之前是为了与
    // Launch() 的位置一致、并让首次 rtMalloc 之前就把快照落下，不是那次 rtMalloc 的前置条件。
    DumpMemory::SaveCurrentContext();
    IDE_LOGI(
        "Start to launch dump with cfg for op %s[%s], inputSize(%zu), outputSize(%zu).", opName_.c_str(),
        opType_.c_str(), inputTensors_.size(), outputTensors_.size());

    IDE_CTRL_VALUE_FAILED(
        InitDevMemDumpSwitch() == ADUMP_SUCCESS, return ADUMP_FAILED, "Init dump switch on device failed!");

    IDE_CTRL_VALUE_FAILED(FillOpMappingInfo() == ADUMP_SUCCESS, return ADUMP_FAILED, "Fill op mapping info failed!");

    // 默认按静态图处理，下发算子后不执行同步流操作
    bool synchronize = false;
    FillOpMappingInfoWithCfg(dumpCfg, synchronize);

    IDE_CTRL_VALUE_FAILED(
        LaunchDumpKernel(synchronize) == ADUMP_SUCCESS, return ADUMP_FAILED, "Launch dump kernel with cfg failed!");
    return ADUMP_SUCCESS;
}

void OperatorDumper::FillOpMappingInfoWithCfg(const DumpCfg& dumpCfg, bool& synchronize)
{
    for (size_t i = 0; i < dumpCfg.numAttrs; ++i) {
        DumpAttr* attr = &(dumpCfg.attrs[i]);
        switch (attr->id) {
            case DUMP_ATTR_MODEL_NAME:
                if (attr->value.modelName != nullptr) {
                    opMappingInfo_.set_model_name(std::string(attr->value.modelName));
                    IDE_LOGD("Fill opMapping model_name: %s", attr->value.modelName);
                }
                break;
            case DUMP_ATTR_MODEL_ID:
                opMappingInfo_.set_model_id(attr->value.modelId);
                IDE_LOGD("Fill opMapping model_id: %u", attr->value.modelId);
                break;
            case DUMP_ATTR_STEP_ID_ADDR:
                if (attr->value.stepIdAddr != 0U) {
                    opMappingInfo_.set_step_id_addr(attr->value.stepIdAddr);
                    IDE_LOGD("Fill opMapping step_id_add: 0x%llx", attr->value.stepIdAddr);
                }
                break;
            case DUMP_ATTR_ITER_PER_LOOP_ADDR:
                if (attr->value.iterPerLoopAddr != 0U) {
                    opMappingInfo_.set_iterations_per_loop_addr(attr->value.iterPerLoopAddr);
                    IDE_LOGD("Fill opMapping iterations_per_loop_addr: 0x%llx", attr->value.iterPerLoopAddr);
                }
                break;
            case DUMP_ATTR_LOOP_COND_ADDR:
                if (attr->value.loopCondAddr != 0U) {
                    opMappingInfo_.set_loop_cond_addr(attr->value.loopCondAddr);
                    IDE_LOGD("Fill opMapping loop_cond_addr: 0x%llx", attr->value.loopCondAddr);
                }
                break;
            case DUMP_ATTR_DUMP_STEP:
                if (attr->value.dumpStep != nullptr) {
                    opMappingInfo_.set_dump_step(std::string(attr->value.dumpStep));
                    IDE_LOGD("Fill opMapping dump_step: %s", attr->value.dumpStep);
                }
                break;
            case DUMP_ATTR_STREAM_MODEL:
                // 0：静态图，不执行同步流
                synchronize = attr->value.streamModel == 0U ? false : true;
                IDE_LOGD("to synchronize stream: %d", synchronize);
                break;
            default:
                IDE_LOGD("not support attr id: %d", attr->id);
                break;
        }
    }
    IDE_LOGD("dump_switch_addr: 0x%llx", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_devMemDumpSwitch)));
    opMappingInfo_.set_dump_switch_addr(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_devMemDumpSwitch)));
}

int32_t OperatorDumper::FillOpMappingInfo()
{
    // Set default
    opMappingInfo_.clear_task();
    opMappingInfo_.set_flag(AI_CPU_LOAD_FLAG);
    if (setting_.IsDumpDataStats()) {
        opMappingInfo_.set_dump_data(toolkitV2::aicpu::dump::DumpData::STATS_DUMP_DATA);
    } else {
        opMappingInfo_.set_dump_data(toolkitV2::aicpu::dump::DumpData::TENSOR_DUMP_DATA);
    }

    int32_t deviceId = 0;
    rtError_t rtRet = rtGetDevice(&deviceId);
    if (rtRet != RT_ERROR_NONE || deviceId < 0) {
        IDE_LOGE("rtGetDevice failed, ret 0x%X, devId: %d", rtRet, deviceId);
        return ADUMP_FAILED;
    }

    IDE_CTRL_VALUE_FAILED(FillDumpPath(deviceId) == ADUMP_SUCCESS, return ADUMP_FAILED, "Fill dump path failed!");

    IDE_CTRL_VALUE_FAILED(FillDumpTask(deviceId) == ADUMP_SUCCESS, return ADUMP_FAILED, "Fill dump task failed!");
    return ADUMP_SUCCESS;
}

int32_t OperatorDumper::FillDumpPath(int32_t deviceId)
{
    Path dumpPathWithDevId(setting_.GetDumpPath());
    dumpPathWithDevId.Append(std::to_string(deviceId));
    opMappingInfo_.set_dump_path(dumpPathWithDevId.GetString());
    IDE_LOGI("Dump op to path %s.", dumpPathWithDevId.GetCString());
    return ADUMP_SUCCESS;
}

int32_t OperatorDumper::FillDumpTask(int32_t deviceId)
{
    toolkitV2::aicpu::dump::Task task;
    task.mutable_op()->set_op_name(opName_);
    task.mutable_op()->set_op_type(opType_);

    uint32_t taskId = 0U;
    rtError_t rtRet = rtsGetThreadLastTaskId(&taskId);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("Call rtsGetThreadLastTaskId failed, ret 0x%X", rtRet);
        return ADUMP_FAILED;
    }

    int32_t streamId = 0U;
    rtRet = rtsStreamGetId(stream_, &streamId);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("Call rtsStreamGetId failed, ret 0x%X", rtRet);
        return ADUMP_FAILED;
    }

    int32_t taskIdLen = 0;
    rtRet = rtsDeviceGetCapability(deviceId, RT_FEATURE_SYSTEM_TASKID_BIT_WIDTH, &taskIdLen);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("Call rtsDeviceGetCapability failed, ret 0x%X", rtRet);
        return ADUMP_FAILED;
    }
    if (taskIdLen == TASK_ID_LEN_16) {
        taskId = taskId & TASK_ID_BITS_MASK;
    }

    task.set_task_id(taskId);
    task.set_stream_id(static_cast<uint32_t>(streamId));
    IDE_LOGI("Task id is %u, stream id is %d", taskId, streamId);

    uint32_t dumpMode = setting_.GetDumpMode();
    if ((dumpMode & DUMP_MODE_OUTPUT) != 0) {
        DumpOutput(task);
    }

    if ((dumpMode & DUMP_MODE_INPUT) != 0) {
        DumpInput(task);
    }

    opMappingInfo_.mutable_task()->Add(std::move(task));
    return ADUMP_SUCCESS;
}

toolkitV2::aicpu::dump::AddressType OperatorDumper::ConvertAddressType(const DumpTensor& dumpTensor)
{
    AddressType addressType = dumpTensor.GetAddressType();
    if (addressType == AddressType::NOTILING) {
        return toolkitV2::aicpu::dump::AddressType::NOTILING_ADDR;
    } else if (addressType == AddressType::RAW) {
        return toolkitV2::aicpu::dump::AddressType::RAW_ADDR;
    } else {
        return toolkitV2::aicpu::dump::AddressType::TRADITIONAL_ADDR;
    }
}

void OperatorDumper::DumpInput(toolkitV2::aicpu::dump::Task& task)
{
    for (const auto& dumpTensor : inputTensors_) {
        toolkitV2::aicpu::dump::Input input;
        auto ir_data_type = DumpDataType::GetIrDataType(static_cast<GeDataType>(dumpTensor.GetDataType()));
        input.set_data_type(static_cast<int32_t>(ir_data_type));
        input.set_format(static_cast<int32_t>(dumpTensor.GetFormat()));

        std::vector<int64_t> shape = dumpTensor.GetShape();
        for (auto dim : shape) {
            input.mutable_shape()->add_dim(static_cast<uint64_t>(dim));
        }
        std::vector<int64_t> originShape = dumpTensor.GetOriginShape();
        for (auto dim : originShape) {
            input.mutable_origin_shape()->add_dim(static_cast<uint64_t>(dim));
        }

        size_t dumpSize = dumpTensor.GetSize();
        const void* dumpAddr = dumpTensor.GetAddress();
        input.set_size(static_cast<uint64_t>(dumpSize));
        input.set_address(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(dumpAddr)));
        IDE_LOGI("Dump op(%s) input addr(%p), size(%zu bytes).", opName_.c_str(), dumpAddr, dumpSize);
        input.set_addr_type(ConvertAddressType(dumpTensor));
        task.mutable_input()->Add(std::move(input));
    }
}

void OperatorDumper::DumpOutput(toolkitV2::aicpu::dump::Task& task)
{
    for (const auto& dumpTensor : outputTensors_) {
        toolkitV2::aicpu::dump::Output output;
        auto ir_data_type = DumpDataType::GetIrDataType(static_cast<GeDataType>(dumpTensor.GetDataType()));
        output.set_data_type(static_cast<int32_t>(ir_data_type));
        output.set_format(static_cast<int32_t>(dumpTensor.GetFormat()));
        std::vector<int64_t> shape = dumpTensor.GetShape();
        for (auto dim : shape) {
            output.mutable_shape()->add_dim(static_cast<uint64_t>(dim));
        }
        std::vector<int64_t> originShape = dumpTensor.GetOriginShape();
        for (auto dim : originShape) {
            output.mutable_origin_shape()->add_dim(static_cast<uint64_t>(dim));
        }

        size_t dumpSize = dumpTensor.GetSize();
        const void* dumpAddr = dumpTensor.GetAddress();
        output.set_size(static_cast<uint64_t>(dumpSize));
        output.set_address(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(dumpAddr)));
        IDE_LOGI("Dump op(%s) output addr(%p), size(%zu bytes).", opName_.c_str(), dumpAddr, dumpSize);
        output.set_addr_type(ConvertAddressType(dumpTensor));
        task.mutable_output()->Add(std::move(output));
    }
}

bool OperatorDumper::IsDeferredExecutionStream() const
{
    if (stream_ == nullptr) {
        return false;
    }

    // 下沉流：任务在host侧返回后才在设备上执行
    uint32_t streamFlags = 0U;
    rtError_t rtRet = rtStreamGetFlags(stream_, &streamFlags);
    if (rtRet != RT_ERROR_NONE) {
        // 查询失败时保守处理：维持原有同步行为
        IDE_LOGW(
            "rtStreamGetFlags failed, ret: 0x%X, op %s[%s], keep synchronize behavior.", rtRet, opName_.c_str(),
            opType_.c_str());
        return false;
    }

    if ((streamFlags & RT_STREAM_PERSISTENT) != 0U) {
        IDE_LOGI(
            "Stream(flags: 0x%X) of op %s[%s] is a sink(persistent) stream, dump task may execute after host return.",
            streamFlags, opName_.c_str(), opType_.c_str());
        return true;
    }
    return false;
}

// 下发：任务键采集——新老同口径（FillDumpTask 的抽取，含 16 位平台掩码；查询侧
// 65535 退化见登记缓存头注释）。任一 rt 查询失败即报错（与老路一致，不静默降级键值）。
int32_t OperatorDumper::CollectDumpTaskKeys(int32_t deviceId, uint32_t& taskId, uint32_t& streamId) const
{
    uint32_t rawTaskId = 0U;
    rtError_t rtRet = rtsGetThreadLastTaskId(&rawTaskId);
    IDE_CTRL_VALUE_FAILED(
        rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "Call rtsGetThreadLastTaskId failed, ret 0x%X", rtRet);

    int32_t rawStreamId = 0;
    rtRet = rtsStreamGetId(stream_, &rawStreamId);
    IDE_CTRL_VALUE_FAILED(rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "Call rtsStreamGetId failed, ret 0x%X", rtRet);

    int32_t taskIdLen = 0;
    rtRet = rtsDeviceGetCapability(deviceId, RT_FEATURE_SYSTEM_TASKID_BIT_WIDTH, &taskIdLen);
    IDE_CTRL_VALUE_FAILED(
        rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "Call rtsDeviceGetCapability failed, ret 0x%X", rtRet);
    if (taskIdLen == TASK_ID_LEN_16) {
        rawTaskId = rawTaskId & TASK_ID_BITS_MASK;
    }

    taskId = rawTaskId;
    streamId = (rawStreamId >= 0) ? static_cast<uint32_t>(rawStreamId) : 0U;
    IDE_LOGI("Dump task keys: taskId: %u, streamId: %u", taskId, streamId);
    return ADUMP_SUCCESS;
}

// 下发新路径四步：
//  ①能力闸门+判桶：DecideDumpOpMode(DumpAbilityProbe::IsNewDumpPathSupported())——两层能力
//    探测（host<->drv 地址区间查询 + host<->aicpu 目标 kernel 已注册）任一不就绪即 false 交回老路；
//    判桶（capture/persistent/normal）随 ②登记入登记缓存，决定回收时机。
//  ②登记/反查：全量算子信息（tensor 地址/shape/dtype/placement 原样照存——proto 不再随发，信息留 host）。
//  ③参数池领格：Acquire 36B 格子，SegRef 记入登记条目（回收/兜底路径据此归还；失败降级老路）。
//  ④launch：kernelName=DumpDataInfoWithId，36B 参数逐字段 memcpy（isNoNeedH2DCopy=0，
//    runtime 把参数拷入 device——参数池的格子是 host 侧池管理记账，实际 device 参数内存由
//    runtime 走现役 H2D 路径管理，与老算子 36B 栈参数同一链路）。
// 失败回滚纪律：②③④任何一步在 launch 成功前失败 → 归还参数池格子 + 删登记条目，返回 false 走老路；
// launch 已进流后不再降级（老算子不能与新算子同流双下发——同一 taskId 会被反查两次）。
bool OperatorDumper::TryLaunchDumpKernelWithId(bool synchronize, int32_t& ret) const
{
    ret = ADUMP_FAILED;
    // ①前置：结论未缓存时先取任务键，再探测。
    // 探测动作本身会在临时流上下发探针 kernel 并同步，那会更新本线程的 last task id；
    // 而任务键正是用 rtsGetThreadLastTaskId 取的——先探测后取键，进程里首个（探测失败重试
    // 时是前几个）走新链路的算子登记的 taskId 就会是探针任务的，REQ_WITH_ID 反查必然未命中、
    // 该算子 dump 数据丢失。
    // 只在"结论未缓存"这个窗口内提前取键：结论缓存后探测不下发任何任务（只一次 atomic 读），
    // 无需提前，老路径也不必为此多付这几次 rt 调用。
    uint32_t preTaskId = 0U;
    uint32_t preStreamId = 0U;
    bool hasPreKeys = false;
    if (!DumpAbilityProbe::IsProbeCached()) {
        int32_t probeDevId = 0;
        if ((rtGetDevice(&probeDevId) == RT_ERROR_NONE) && (probeDevId >= 0)) {
            hasPreKeys = (CollectDumpTaskKeys(probeDevId, preTaskId, preStreamId) == ADUMP_SUCCESS);
        }
    }

    // ①能力闸门（不用 rt/driver 两包版本号——独立发布不可比，且版本新≠能力可用）。
    // 两层能力均探测可用才走新算子，任一不成立交回老路：
    //   a) host<->drv  ：pcie through 地址区间查询可用（判向 H2H/D2H 正确）
    //   b) host<->aicpu：tsKernel:DumpDataInfoWithId 已注册（新算子可下发执行）
    // 探测结论进程级缓存，只真正探测一次；命中缓存仅一次 atomic 读。
    if (DecideDumpOpMode(DumpAbilityProbe::IsNewDumpPathSupported()) != DumpOpMode::PCIE_THROUGH_NEW_OP) {
        // DEBUG：能力未就绪是稳态（未注册 host 内存 / 旧固件），逐算子打 INFO 会刷屏；
        // 真正的原因在 dump_ability_probe 与会话首次下发处留痕。
        IDE_LOGD("Dump op %s[%s] keeps legacy op (new path capability not ready).", opName_.c_str(), opType_.c_str());
        return false;
    }
    // dump 开关 device 内存是新算子第 1 步要查的（36B 参数带地址）——老路此时尚未初始化，此处补上
    IDE_CTRL_VALUE_FAILED(
        InitDevMemDumpSwitch() == ADUMP_SUCCESS, return false, "Init dump switch on device failed! op %s[%s]",
        opName_.c_str(), opType_.c_str());

    // ②前置：任务键 + 设备号（新老同口径；失败交回老路——老路 FillDumpTask 会报同源错误）
    int32_t deviceId = 0;
    rtError_t rtRet = rtGetDevice(&deviceId);
    IDE_CTRL_VALUE_FAILED(
        rtRet == RT_ERROR_NONE && deviceId >= 0, return false, "rtGetDevice failed, ret 0x%X, devId: %d", rtRet,
        deviceId);
    uint32_t taskId = preTaskId;
    uint32_t streamId = preStreamId;
    if (!hasPreKeys) {
        // 探测前已取到键就用那份快照（那是探针之前的真实 last task id）；否则在此现取。
        IDE_CTRL_VALUE_FAILED(
            CollectDumpTaskKeys(deviceId, taskId, streamId) == ADUMP_SUCCESS, return false,
            "Collect dump task keys failed, op %s[%s]", opName_.c_str(), opType_.c_str());
    }

    // ②登记/反查（判桶：capture > persistent > normal；DumpManager 入口已分流 capture，此处兜底再判一次——
    // 图捕获中途状态可在 Launch 前变化，双保险不改变外层既有行为）
    DumpOpCache::StreamKind kind = DumpOpCache::StreamKind::kNormal;
    uintptr_t modelTag = 0U;
    rtStreamCaptureStatus captureStatus = RT_STREAM_CAPTURE_STATUS_MAX;
    rtModel_t captureMdl = nullptr;
    rtRet = rtStreamGetCaptureInfo(stream_, &captureStatus, &captureMdl);
    if (rtRet == RT_ERROR_NONE && captureStatus == RT_STREAM_CAPTURE_STATUS_ACTIVE) {
        kind = DumpOpCache::StreamKind::kCapture;
        // capture 条目记录所属图句柄值，图销毁回调按此定点回收——取不到句柄时置 0
        // （不匹配任何回调，由容量兜底淘汰，宁可慢回收不误删他图条目）
        modelTag = reinterpret_cast<uintptr_t>(captureMdl);
    } else {
        uint32_t streamFlags = 0U;
        rtRet = rtStreamGetFlags(stream_, &streamFlags);
        if (rtRet == RT_ERROR_NONE && (streamFlags & RT_STREAM_PERSISTENT) != 0U) {
            kind = DumpOpCache::StreamKind::kPersistent;
        }
    }

    DumpOpCache::Entry entry{};
    entry.deviceId = static_cast<uint32_t>(deviceId);
    entry.streamId = streamId;
    entry.taskId = taskId;
    entry.contextId = 0U; // A5 主链路下发侧无 context 语境（异常链才有）；反查不消费此字段入键
    entry.opType = opType_;
    entry.opName = opName_;
    entry.kind = kind;
    entry.modelTag = modelTag;
    // model 层随条目登记：GE WithCfg 路径才有值，普通 Launch 不填（不加层）。
    if (opMappingInfo_.has_model_name()) {
        entry.modelName = opMappingInfo_.model_name();
    }
    // dump_switch_addr 仅 GE WithCfg 线无条件下发，故字段有无即"登记的是否为 args 槽地址"的标记。
    entry.needResolveAddr = opMappingInfo_.has_dump_switch_addr();

    // modelId 层：proto oneof set-ness 直传布尔，去掉值哨兵（0xFFFFFFFF 真值不再误判）。
    entry.hasModelId = opMappingInfo_.has_model_id();
    if (entry.hasModelId) {
        entry.modelId = opMappingInfo_.model_id();
    }
    // dump_step（步数过滤，语法 "0|5-10"）：老链路随 proto 下发给 aicpu NeedDump，新链路的 36B
    // 参数不带该字段，故登记时留存，回传分支③落盘前自行过滤，否则配了 dump_step 的模型每步都落盘。
    entry.dumpStep = opMappingInfo_.dump_step();
    // stepId 层三地址（proto oneof）：只存地址，落盘请求到达时再读值。
    entry.stepIdAddr = opMappingInfo_.step_id_addr();
    entry.iterPerLoopAddr = opMappingInfo_.iterations_per_loop_addr();
    entry.loopCondAddr = opMappingInfo_.loop_cond_addr();
    entry.tensorInfos.reserve(inputTensors_.size() + outputTensors_.size());
    for (const auto& dumpTensor : inputTensors_) {
        entry.tensorInfos.emplace_back(dumpTensor.ToTensorInfo());
    }
    for (const auto& dumpTensor : outputTensors_) {
        entry.tensorInfos.emplace_back(dumpTensor.ToTensorInfo());
    }
    DumpOpCache::Instance().Register(entry);

    // ③参数池领格（失败只回滚本条登记——RemoveByStream 按流清空，会误删同流在途算子）
    void* segAddr = nullptr;
    const DumpParamPool::SegRef segRef = DumpParamPool::Instance().Acquire(&segAddr);
    if (segAddr == nullptr) {
        DumpOpCache::Instance().RemoveEntry(entry.deviceId, entry.streamId, taskId);
        IDE_LOGW("Dump param pool acquire failed, op %s[%s] degrades to legacy op.", opName_.c_str(), opType_.c_str());
        return false;
    }
    DumpOpCache::Entry regEntry{};
    if (!DumpOpCache::Instance().Lookup(entry.deviceId, streamId, taskId, regEntry)) {
        // 反查未命中：登记条目在反查前被删（流/图销毁回调、容量淘汰，或显式 BumpEpoch
        // 让 epoch 不等，见 DumpOpCache::Lookup）。此时格子无处挂账——不归还就永不回收；
        // 回传侧同样会 MISS，本条下发等价于白做。
        // 故按失败处理：还格 + 回滚本条登记 + 留带键告警，然后降级走老算子（老路径回传不依赖登记表）。
        DumpParamPool::Instance().Release(segRef);
        (void)DumpOpCache::Instance().RemoveEntry(entry.deviceId, streamId, taskId);
        IDE_LOGW(
            "Dump op cache lookup miss right after register (deviceId: %u, streamId: %u, taskId: %u), release seg and "
            "degrade to legacy op.",
            entry.deviceId, streamId, taskId);
        return false;
    }
    regEntry.segRef = segRef;
    DumpOpCache::Instance().Register(regEntry); // 同键覆盖：带 SegRef 的最新描述

    // ④launch 新算子（36B 参数按 :438 现役风格逐字段 memcpy 填装）
    rtArgsEx_t argsInfo = {};
    argsInfo.args = segAddr;
    argsInfo.argsSize = static_cast<uint32_t>(sizeof(DumpOpParamWithId));
    argsInfo.isNoNeedH2DCopy = 0U; // runtime 走现役 H2D：参数拷入 device（老算子同链路）

    DumpOpParamWithId* param = static_cast<DumpOpParamWithId*>(segAddr);
    param->headLength = sizeof(DumpOpParamWithId);
    param->headIoAddrNum = 0U; // ：三字段均非 tensor 地址，不按 io 语义解引用
    param->headExtInfoLen = 0U;
    param->headExtInfoAddr = 0ULL;
    param->taskId = taskId;
    param->streamId = streamId;
    param->dumpSwitchAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_devMemDumpSwitch));
    rtRet = rtCpuKernelLaunchWithFlag(nullptr, DUMP_KERNAL_OP_NAME_WITH_ID, 1U, &argsInfo, nullptr, stream_, 0U);
    if (rtRet != RT_ERROR_NONE) {
        // launch 未进流：完整回滚（还格 + 只删本条），降级老路重下
        DumpParamPool::Instance().Release(segRef);
        DumpOpCache::Instance().RemoveEntry(entry.deviceId, entry.streamId, taskId);
        IDE_LOGE(
            "rtCpuKernelLaunchWithFlag DumpDataInfoWithId failed, ret: 0x%X, op %s[%s] degrades to legacy op.", rtRet,
            opName_.c_str(), opType_.c_str());
        return false;
    }

    if (synchronize) {
        // 下沉流守卫（老路 IsDeferredExecutionStream 同款语义）：persistent 流任务在 host 返回后才执行，
        // 同步无意义且新路径无 proto device 内存可保护——参数池格子由 回收回调回收，这里直接跳同步。
        // 门限=0 跑 UT 时暴露（Test_DumpTensor_PersistentStream_DeferSync never-sync 断言炸）：
        // 此前门限占位期新路径不可达，defer 语义缺失被掩盖——真实缺陷，随门限打开必须带上。
        if (IsDeferredExecutionStream()) {
            IDE_LOGI(
                "Dump op %s[%s] new path on deferred-execution stream, skip stream synchronize.", opName_.c_str(),
                opType_.c_str());
        } else {
            rtRet = rtStreamSynchronize(stream_);
            if (rtRet != RT_ERROR_NONE) {
                IDE_LOGE("rtStreamSynchronize failed, ret: 0x%X", rtRet);
                ret = ADUMP_FAILED;
                return true; // 已 launch 进流：不降级（防同流双下发），同步失败按老路口径报错
            }
        }
    }

    IDE_LOGI("Kernel launch dump op %s with id success (streamId: %u, taskId: %u).", opName_.c_str(), streamId, taskId);
    ret = ADUMP_SUCCESS;
    return true;
}

int32_t OperatorDumper::LaunchDumpKernel(bool synchronize) const
{
    // 下发 版本闸门：达标走新算子四步——true 即新路径接管，proto 序列化/下发全部跳过
    int32_t newRet = ADUMP_FAILED;
    // 统计模式必须留在老流程（需求约定）：统计由 device 上加载的 KFC 算子完成，
    // 统计操作由 Vector 算子发起，天然支持 pcie through 内存，无需新链路承载。
    // 若误走新链路，36B 头(DumpOpParamWithId)与 DumpData proto 均无 statsType 载体，
    // 会导致按全量 tensor 落盘（统计类用例会失败）。
    if ((!setting_.IsDumpDataStats()) && TryLaunchDumpKernelWithId(synchronize, newRet)) {
        return newRet;
    }

    // 下沉流任务在host返回后才在设备执行，同步后立即释放proto device内存
    // 会导致AiCpu访问已释放的opMapping内存。此类流不执行流同步，
    // proto device内存进入g_devMemProtoInfo缓存，由UnSetDumpConfig统一延迟释放。
    if (synchronize && IsDeferredExecutionStream()) {
        IDE_LOGI(
            "Dump op %s[%s] runs on a deferred-execution stream, skip stream synchronize, "
            "proto device memory will be freed in UnSetDumpConfig.",
            opName_.c_str(), opType_.c_str());
        synchronize = false;
    }

    std::string protoMsg;
    const size_t protoSize = opMappingInfo_.ByteSizeLong();
    const bool bRet = opMappingInfo_.SerializeToString(&protoMsg);
    if ((!bRet) || (protoSize == 0U)) {
        IDE_LOGE("Serialize proto msg failed, size is %zu", protoSize);
        return ADUMP_FAILED;
    }

    void* protoMsgDevMem = DumpMemory::CopyHostToDevice(protoMsg.c_str(), static_cast<uint64_t>(protoSize));
    IDE_CTRL_VALUE_FAILED(
        protoMsgDevMem != nullptr, return ADUMP_FAILED, "Copy proto msg to device failed! size: %zu", protoSize);

    void* protoMsgSizeDevMem = DumpMemory::CopyHostToDevice(&protoSize, static_cast<uint64_t>(sizeof(size_t)));
    if (protoMsgSizeDevMem == nullptr) {
        DumpMemory::FreeDevice(protoMsgDevMem);
        IDE_LOGE("Copy proto msg size to device failed! size: %zu", protoSize);
        return ADUMP_FAILED;
    }
    int32_t ret = LaunchDumpKernel(protoMsgDevMem, protoMsgSizeDevMem, synchronize);
    if (synchronize) {
        DumpMemory::FreeDevice(protoMsgDevMem);
        DumpMemory::FreeDevice(protoMsgSizeDevMem);
    } else {
        g_devMemProtoInfo.push_back(protoMsgDevMem);
        g_devMemProtoInfo.push_back(protoMsgSizeDevMem);
    }
    return ret;
}

int32_t OperatorDumper::LaunchDumpKernel(
    const void* const protoMsgDevMem, const void* const protoMsgSizeDevMem, bool synchronize) const
{
    constexpr uint32_t ioAddrNum = 2U;
    constexpr uint32_t argSize = sizeof(aicpu::AicpuParamHead) + (ioAddrNum * sizeof(uint64_t));
    uint8_t args[argSize] = {};

    // fill head
    aicpu::AicpuParamHead* paramHead = reinterpret_cast<aicpu::AicpuParamHead*>(args);
    paramHead->length = argSize;
    paramHead->ioAddrNum = ioAddrNum;

    // fill body
    constexpr size_t protoMsgOffset = sizeof(aicpu::AicpuParamHead);
    constexpr size_t protoMsgSizeOffset = sizeof(aicpu::AicpuParamHead) + sizeof(uint64_t);
    uint64_t protoMsgDevAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(protoMsgDevMem));
    uint64_t protoMsgSizeDevAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(protoMsgSizeDevMem));

    // use memcpy to avoid 'uint64_t type 8 byte alignment requires'
    const auto cpyMsg = memcpy_s(&args[protoMsgOffset], sizeof(uint64_t), &protoMsgDevAddr, sizeof(uint64_t));
    if (cpyMsg != EOK) {
        IDE_LOGE("Copy addr to args failed");
        return ADUMP_FAILED;
    }
    const auto cpySize = memcpy_s(&args[protoMsgSizeOffset], sizeof(uint64_t), &protoMsgSizeDevAddr, sizeof(uint64_t));
    if (cpySize != EOK) {
        IDE_LOGE("Copy addr to args failed");
        return ADUMP_FAILED;
    }

    rtArgsEx_t argsInfo = {};
    argsInfo.args = reinterpret_cast<void*>(args);
    argsInfo.argsSize = argSize;
    // launch dump op
    rtError_t rtRet = rtCpuKernelLaunchWithFlag(nullptr, DUMP_KERNAL_OP_NAME, 1U, &argsInfo, nullptr, stream_, 0U);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("rtCpuKernelLaunchWithFlag failed, ret: 0x%X", rtRet);
        return ADUMP_FAILED;
    }

    if (synchronize) {
        rtRet = rtStreamSynchronize(stream_);
        IDE_CTRL_VALUE_FAILED(
            rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "rtStreamSynchronize failed, ret: 0x%X", rtRet);
    }

    IDE_LOGI("Kernel launch dump op %s success", opName_.c_str());
    return ADUMP_SUCCESS;
}
} // namespace Adx
