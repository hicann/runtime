/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "common/api_enum_log.hpp"
#include "runtime/base.h"
#include "common/driver_enum_desc.hpp"
#include "runtime.hpp"
#include "device_enum_desc.hpp"
#include <array>
#include <fstream>
#include <algorithm>
#include <dlfcn.h>
#include "mmpa/mmpa_api.h"
#include "driver/ascend_hal.h"
#include "api_impl.hpp"
#include "api_snapshot.hpp"
#include "api_impl_event.hpp"
#include "context.hpp"
#include "engine_stream_observer.hpp"
#include "raw_device.hpp"
#include "program.hpp"
#include "module.hpp"
#include "api_error.hpp"
#include "logger.hpp"
#include "profiler.hpp"
#include "api_profile_decorator.hpp"
#include "api_profile_log_decorator.hpp"
#include "stub_task.hpp"
#include "driver.hpp"
#include "npu_driver.hpp"
#include "subscribe.hpp"
#include "base.hpp"
#include "device_state_callback_manager.hpp"
#include "prof_ctrl_callback_manager.hpp"
#include "errcode_manage.hpp"
#include "error_message_manage.hpp"
#include "toolchain/prof_acl_api.h"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "prof_api.h"
#include "profiling_agent.hpp"
#include "task_submit.hpp"
#include "atrace_log.hpp"
#include "platform/platform_info.h"
#include "runtime_handle_guard.h"
#include "stream_state_callback_manager.hpp"
#include "memory_pool.hpp"
#include "ini_parse_utils.h"
#include "utils.h"
#include "device.hpp"
#include "timeout_set_task.h"
#include "device_error_proc.hpp"
#include "api_impl_creator.hpp"
#include "context_manage.hpp"
#include "dev_info_manage.h"
#include "soc_info.h"
#include "global_state_manager.hpp"
#include "kernel.hpp"
#include "stream_mem_pool.hpp"
#include "api_impl_soma.hpp"
#include "aicpu_timeout_manager.h"
#include "aicpu_custom_op_priv_switch.hpp"
#include "enum_desc.hpp"
#include "task.hpp"
#include "heterogenous.h"

namespace cce {
namespace runtime {
namespace {
// Launch blocking is enabled only when the environment variable is exactly "1".
constexpr char_t LAUNCH_BLOCKING_ENABLE_VALUE = '1';
constexpr size_t LAUNCH_BLOCKING_ENV_BUFFER_SIZE = 2U;
constexpr uint32_t TSD_OK = 0U;
constexpr int64_t RTS_INVALID_HARDWARE_VERSION = 0xFFFFFFFFFFFFFFFFLL;
constexpr uint32_t TSD_SUBPROCESS_NUM_EXCEED_THE_LIMIT = 100U;
constexpr uint32_t TSD_SUBPROCESS_BINARY_FILE_DAMAGED = 101U;
constexpr uint32_t TSD_DEVICE_DISCONNECTED = 102U;
constexpr uint32_t TSD_DRV_HDC_SEND_FILE_FAILED = 103U;
constexpr uint32_t TSD_ADD_AICPUSD_TO_CGROUP_FAILED = 104;
constexpr uint32_t TSD_OPEN_NOT_SUPPORT_FOR_MDC = 200U;
constexpr uint32_t MONITOR_THREAD_MAX_WAIT_TIMES = 10U;
constexpr uint32_t TSD_CLOSE_EX_FLAG_QUICK_CLOSE = 1U;
constexpr uint32_t PAGE_FAULT_CNT_THRESHOLD = 5000U; // 单次aicore可能发生最多缺页数量48*48
constexpr uint64_t PAGE_FAULT_TIME_THRESHOLD = 2000U;
constexpr uint32_t KERNEL_INFO_EXT_MAX = 4096U;
constexpr const char_t* CUSTOM_OP_PRIV_SWITCH_ENV = "CANN_RT_ENABLE_CUSTOM_AICPU_KERNEL_SYSTEM_PRIVILEGE";
constexpr uint64_t CUSTOM_OP_PRIV_SWITCH_ENV_SIZE = 2U;

enum AiCpuProfilingConfig : uint32_t {
    PROFILING_FEATURE_SWITCH = 0U,      // bit0 means profiling start or profiling stop
    PROFILING_FEATURE_KERNEL_MODE = 1U, // bit1 means profiling mode of kernel
    PROFILING_FEATURE_MODEL_MODE = 2U,  // bit2 means profiling mode of model
    PROFILING_FEATURE_TIME = 3U,        // bit3 means l0
    PROFILING_FEATURE_TIME_L1 = 4U,     // bit4 means l1
    PROFILING_FEATURE_TIME_L2 = 5U,     // bit5 means l2
    PROFILING_FEATURE_TIME_L3 = 6U,     // bit6 means l3
};

struct PrimaryContextInitInfo {
    Context* ctx = nullptr;
    Device* dev = nullptr;
    bool reusedCtx = false;
    bool attachedDevice = false;
    rtError_t err = RT_ERROR_NONE;
};

PrimaryContextInitInfo PreparePrimaryContext(
    Runtime* const runtime, RefObject<Context*>& refObj, const uint32_t devId, const uint32_t tsId)
{
    PrimaryContextInitInfo initInfo;
    initInfo.ctx = refObj.GetVal(false);
    initInfo.reusedCtx = (initInfo.ctx != nullptr);
    initInfo.dev = runtime->DeviceRetain(devId, tsId);
    if (initInfo.dev == nullptr) {
        initInfo.err = RT_ERROR_DEVICE_RETAIN;
        return initInfo;
    }

    if (!initInfo.reusedCtx) {
        initInfo.ctx = new (std::nothrow) Context(initInfo.dev, true);
        if (initInfo.ctx == nullptr) {
            RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(Context), "new");
            initInfo.err = RT_ERROR_CONTEXT_NEW;
            return initInfo;
        }
        RT_LOG(RT_LOG_INFO, "new Context ok, Runtime_alloc_size %zu bytes", sizeof(Context));
    }
    return initInfo;
}

rtError_t InitializePrimaryContext(PrimaryContextInitInfo& initInfo)
{
    initInfo.ctx->AttachDevice(initInfo.dev);
    initInfo.attachedDevice = true;
    initInfo.ctx->SetContextForceReset(false);
    Context* const previousCtx = InnerThreadLocalContainer::GetCurCtx();
    const bool previousInternalAccess = InnerThreadLocalContainer::IsInternalContextAccess();
    InnerThreadLocalContainer::SetCurCtx(initInfo.ctx, true);
    const ScopeGuard internalCtxGuard([previousCtx, previousInternalAccess]() {
        InnerThreadLocalContainer::SetCurCtx(previousCtx, previousInternalAccess);
    });

    rtError_t err = initInfo.ctx->Setup();
    ERROR_RETURN_MSG_INNER(
        err, "Primary context setup failed, devId=%u, retCode=%#x.", initInfo.dev->Id_(), static_cast<uint32_t>(err));

#ifndef CFG_DEV_PLATFORM_PC
    err = AicpuTimeoutManager::TryCloseAicpuMonitor(initInfo.dev);
    ERROR_RETURN(
        err, "Primary context close AI CPU monitor failed, devId=%u, retCode=%#x.", initInfo.dev->Id_(),
        static_cast<uint32_t>(err));

    if (!initInfo.dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_AICPUSD_LATER_PROCEDURE)) {
        err = initInfo.dev->CheckAicpuDfxSupport();
        if (err != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_WARNING, "CheckAicpuDfxSupport failed, devId=%u, retCode=%#x, aicpu printf will be disabled.",
                initInfo.dev->Id_(), static_cast<uint32_t>(err));
            initInfo.dev->SetAicpuDfxSupport(false);
        }
    }

    err = TrySetCustomOpPrivSwitch(initInfo.dev);
    ERROR_RETURN(
        err, "Primary context configure AICPU custom operator privilege failed, devId=%u, retCode=%#x.",
        initInfo.dev->Id_(), static_cast<uint32_t>(err));
#endif

    err = initInfo.dev->UpdateTimeoutConfig();
    ERROR_RETURN_MSG_INNER(
        err, "Primary context update timeout config failed, devId=%u, retCode=%#x.", initInfo.dev->Id_(),
        static_cast<uint32_t>(err));

    err = initInfo.dev->RegisterAndLaunchDcacheLockOp(initInfo.ctx);
    ERROR_RETURN_MSG_INNER(
        err, "Primary context register dcache lock op failed, devId=%u, retCode=%#x.", initInfo.dev->Id_(),
        static_cast<uint32_t>(err));

    return RT_ERROR_NONE;
}

void RollbackPrimaryContextInit(Runtime* const runtime, RefObject<Context*>& refObj, PrimaryContextInitInfo& initInfo)
{
    if ((initInfo.ctx != nullptr) && initInfo.attachedDevice) {
        Context* const previousCtx = InnerThreadLocalContainer::GetCurCtx();
        const bool previousInternalAccess = InnerThreadLocalContainer::IsInternalContextAccess();
        InnerThreadLocalContainer::SetCurCtx(initInfo.ctx, true);
        const ScopeGuard internalCtxGuard([previousCtx, previousInternalAccess]() {
            InnerThreadLocalContainer::SetCurCtx(previousCtx, previousInternalAccess);
        });
        (void)initInfo.ctx->TearDown();
        initInfo.ctx->ReleaseResourcesAfterTearDown();
    } else if (initInfo.dev != nullptr) {
        runtime->DeviceRelease(initInfo.dev, false);
    }

    if (!initInfo.reusedCtx) {
        DELETE_O(initInfo.ctx);
    }

    const bool resetRefSuccess = refObj.TrySetValAndResetRef(initInfo.reusedCtx ? initInfo.ctx : nullptr);
    if (!resetRefSuccess) {
        RT_LOG(RT_LOG_ERROR, "Rollback primary context init failed to reset ref.");
    }
    refObj.SetPrimaryCtxCallBackFlag(false);
}

void RestorePrimaryContextRef(RefObject<Context*>& refObj)
{
    Context* const ctx = refObj.GetVal(false);
    const uint64_t refCount = refObj.GetRefCount();
    if (refCount > 1ULL) {
        (void)refObj.DecRef();
        refObj.SetPrimaryCtxCallBackFlag(false);
        return;
    }
    if ((ctx != nullptr) && (refCount == 1ULL)) {
        (void)refObj.DecRef();
        (void)ctx->TearDown();
        ctx->ReleaseResourcesAfterTearDown();
        const bool resetRefSuccess = refObj.TrySetValAndResetRef(ctx);
        if (!resetRefSuccess) {
            RT_LOG(RT_LOG_ERROR, "Restore primary context ref failed to reset ref.");
        }
    }
    refObj.SetPrimaryCtxCallBackFlag(false);
}

bool MarkPrimaryRefUpdatingForForceReset(RefObject<Context*>& refObj, uint64_t& releasedRetainCount)
{
    releasedRetainCount = 0ULL;
    bool reset = false;
    while (!reset) {
        // Drain retain refs; the last decrement switches count_ to REF_UPDATING.
        const bool isRetainReleased = refObj.TryDecRef(reset);
        if (!isRetainReleased) {
            return false;
        }
        releasedRetainCount++;
    }
    return true;
}

enum class PrimaryReleaseAction : uint32_t {
    SKIP_SLOT,      // No teardown is needed for this primary slot.
    TEAR_DOWN_SLOT, // This slot should enter teardown.
    RETURN_ERROR,   // Release decision failed before teardown can start.
};

struct PrimaryReleaseDecision {
    PrimaryReleaseAction action; // Next operation for the primary slot.
    uint64_t retainRestoreCount; // Retain references to restore if teardown fails.
    bool originForceReset;       // Original force-reset flag saved before teardown.
};

PrimaryReleaseDecision DecideOrdinaryPrimaryReleaseAction(RefObject<Context*>& refObj, const uint32_t tsId, bool& ret)
{
    PrimaryReleaseDecision decision{PrimaryReleaseAction::TEAR_DOWN_SLOT, 0ULL, false};
    bool reset = false; // must be false.
    const bool isRetainReleased = refObj.TryDecRef(reset);
    ret = ret || isRetainReleased;
    const uint64_t refObjValue = refObj.GetRef();
    RT_LOG(RT_LOG_INFO, "Context TryDecRef, ts_id=%u, count=0x%llx, reset:%hhu", tsId, refObjValue, reset);
    if (!isRetainReleased) {
        decision.action = PrimaryReleaseAction::SKIP_SLOT;
        return decision;
    }
    if (!reset) {
        decision.action = PrimaryReleaseAction::SKIP_SLOT;
        return decision;
    }
    decision.retainRestoreCount = isRetainReleased ? 1ULL : 0ULL;
    return decision;
}

PrimaryReleaseDecision DecideForcePrimaryReleaseAction(RefObject<Context*>& refObj, Context* const ctx, bool& ret)
{
    PrimaryReleaseDecision decision{PrimaryReleaseAction::TEAR_DOWN_SLOT, 0ULL, false};
    if (ctx == nullptr) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "PrimaryContextRelease failed, total ref count is 0.");
        decision.action = PrimaryReleaseAction::RETURN_ERROR;
        return decision;
    }
    uint64_t releasedRetainCount = 0ULL;
    // Force reset drains retain refs before teardown.
    if (!MarkPrimaryRefUpdatingForForceReset(refObj, releasedRetainCount)) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "PrimaryContextRelease failed during force reset, retain count is 0.");
        decision.action = PrimaryReleaseAction::RETURN_ERROR;
        return decision;
    }
    decision.retainRestoreCount = releasedRetainCount;
    ret = true;
    return decision;
}

PrimaryReleaseDecision DecidePrimaryReleaseAction(
    RefObject<Context*>& refObj, Context* const ctx, const bool isForceReset, const uint32_t tsId, bool& ret)
{
    if (isForceReset) {
        return DecideForcePrimaryReleaseAction(refObj, ctx, ret);
    }
    return DecideOrdinaryPrimaryReleaseAction(refObj, tsId, ret);
}

rtError_t RollbackPrimaryTearDown(
    RefObject<Context*>& refObj, Context* const ctx, const uint32_t devId, const rtError_t tearDownRet,
    const uint64_t retainRestoreCount, const bool originForceReset)
{
    refObj.SetPrimaryCtxCallBackFlag(false);
    // Make the primary slot visible again with its original force-reset mode.
    ctx->SetContextForceReset(originForceReset);
    if (retainRestoreCount > 0ULL) {
        const bool restoreSuccess = refObj.RestoreValAfterFailedReset(ctx, retainRestoreCount);
        if (!restoreSuccess) {
            RT_LOG(RT_LOG_ERROR, "Primary context teardown failed and retain restore failed, devId=%u.", devId);
        }
    }
    RT_LOG(
        RT_LOG_ERROR, "Primary context teardown failed, devId=%u, retCode=%#x.", devId,
        static_cast<uint32_t>(tearDownRet));
    return tearDownRet;
}
} // namespace

TIMESTAMP_EXTERN(rtBinaryLoad_DevMemAlloc);
TIMESTAMP_EXTERN(rtBinaryLoad_MemCopySync);

uint32_t Runtime::starsPendingMax_ = 0U;
uint32_t Runtime::maxProgramNum_ = 0U;

Runtime::Runtime() : RuntimeIntf()
{
    cbSubscribe_ = nullptr;
    excptCallBack_ = nullptr;
    api_ = nullptr;
    apiMbuf_ = nullptr;
    apiSoma_ = nullptr;
    apiEvent_ = nullptr;
    apiKernelFunc_ = nullptr;
    apiEsched_ = nullptr;
    apiSnapshot_ = nullptr;
    apiRtConfig_ = nullptr;
    apiDeviceTopology_ = nullptr;
    apiKernelArgs_ = nullptr;
    apiIpcMemory_ = nullptr;
    apiHostMemory_ = nullptr;
    apiVmm_ = nullptr;
    apiXpu_ = nullptr;
    apiImpl_ = nullptr;
    apiImplMbuf_ = nullptr;
    apiImplSoma_ = nullptr;
    apiImplEvent_ = nullptr;
    apiImplKernelFunc_ = nullptr;
    apiImplKernelArgs_ = nullptr;
    apiImplEsched_ = nullptr;
    apiImplSnapshot_ = nullptr;
    apiImplRtConfig_ = nullptr;
    apiImplDeviceTopology_ = nullptr;
    apiImplIpcMemory_ = nullptr;
    apiImplHostMemory_ = nullptr;
    apiImplVmm_ = nullptr;
    apiImplXpu_ = nullptr;
    logger_ = nullptr;
    apiError_ = nullptr;
    profiler_ = nullptr;
    streamObserver_ = nullptr;
    aicpuStreamIdBitmap_ = nullptr;
    programAllocator_ = nullptr;
    threadGuard_ = nullptr;

    SetChipType(CHIP_BEGIN);
    tsNum_ = 1U;
    apiProfilingType_ = 0U;
    trackProfilingType_ = 0U;
    profileLogType_ = 0U;
    profileLogModeEnable_ = false;
    for (uint32_t i = 0U; i <= RT_MAX_DEV_NUM; i++) {
        for (uint32_t j = 0U; j < RT_MAX_TS_NUM; j++) {
            devNeedSendProf_[i][j] = 0ULL;
            devNeedSendProfSwitchHi_[i][j] = 0ULL;
            watchDogDevStatus_[i][j] = RT_DEVICE_STATUS_NORMAL;
        }
    }
    tsdClientHandle_ = nullptr;
    tsdOpen_ = nullptr;
    tsdOpenEx_ = nullptr;
    tsdClose_ = nullptr;
    tsdCloseEx_ = nullptr;
    tsdInitQs_ = nullptr;
    tsdInitFlowGw_ = nullptr;
    tsdHandleAicpuProfiling_ = nullptr;
    tsdSetProfCallback_ = nullptr;
    virAicoreNum_ = 0U;
    labelAllocator_ = nullptr;
    tsdSetAttr_ = nullptr;
    tsdGetCapability_ = nullptr;
    tsdGetHdcConctStatus_ = nullptr;
    tsdOpenNetService_ = nullptr;
    tsdCloseNetService_ = nullptr;
    timeoutConfig_.isCfgOpWaitTaskTimeout = false;
    timeoutConfig_.isCfgOpExcTaskTimeout = false;
    timeoutConfig_.opWaitTaskTimeout = 0ULL;
    timeoutConfig_.opExcTaskTimeout = 0ULL;
    isHaveDevice_ = false;
    profileEnabled_ = 0U;
    rasInfo_ = {.devId = MAX_UINT32_NUM, .eventId = 0U, .sysCnt = 0U};
}

Runtime* Runtime::runtime_ = nullptr;

void Runtime::AllocTaskSn(TaskInfo* const task, uint32_t& taskSn)
{
    if ((allocTaskSnHook_ != nullptr) && allocTaskSnHook_(TaskSnHookOp::ALLOC_TASK_SN, task, 0U, 0U, taskSn)) {
        return;
    }
    taskSn = taskSn_.FetchAndAdd(1U);
    taskSn = taskSn & 0x7FFFFFFFU;
}

void Runtime::SetAllocTaskSnHook(AllocTaskSnHook hook) { allocTaskSnHook_ = hook; }

uint32_t Runtime::GetModelTaskId(const TaskInfo& task) const
{
    uint32_t taskId = task.taskSn;
    if ((allocTaskSnHook_ != nullptr) && allocTaskSnHook_(TaskSnHookOp::MODEL_TASK_ID, &task, 0U, 0U, taskId)) {
        return taskId;
    }
    return task.taskSn;
}

uint32_t Runtime::GetExceptionTaskId(const TaskInfo& task) const
{
    uint32_t taskId = task.taskSn;
    if ((allocTaskSnHook_ != nullptr) && allocTaskSnHook_(TaskSnHookOp::EXCEPTION_TASK_ID, &task, 0U, 0U, taskId)) {
        return taskId;
    }
    return task.taskSn;
}

uint32_t Runtime::GetDvppReportTaskId(const uint32_t taskSn) const
{
    uint32_t taskId = taskSn;
    if ((allocTaskSnHook_ != nullptr) &&
        allocTaskSnHook_(TaskSnHookOp::DVPP_REPORT_TASK_ID, nullptr, 0U, taskSn, taskId)) {
        return taskId;
    }
    return taskSn;
}

uint32_t GetThreadLocalTaskId(const uint32_t streamId, const uint32_t taskId)
{
    const Runtime* const runtime = Runtime::runtime_;
    uint32_t taskSn = taskId;
    if ((runtime != nullptr) && (runtime->allocTaskSnHook_ != nullptr) &&
        runtime->allocTaskSnHook_(Runtime::TaskSnHookOp::THREAD_LOCAL_TASK_ID, nullptr, streamId, taskId, taskSn)) {
        return taskSn;
    }
    return taskId;
}

/*
 *   aicore level  1:32    2:30
 *   Ascend910  freq(MHz)
 *   CORE_LEVEL   FREQ_LEVEL   SOC
 *   1            1          Ascend910A          1.0Ghz@32core
 *   1            2          Ascend910ProA       1.1Ghz@32core
 *   1            3          Ascend910PremiumA   1.22Ghz@32core
 *   2            1          Ascend910B          0.9Ghz@30core
 *   2            2          Ascend910ProB       1.15Ghz@30core
 */
void Runtime::SocTypeInit(const int64_t aicoreNumLevel, const int64_t aicoreFreqLevel)
{
    switch (aicoreNumLevel) {
        case AICORE_NUM_LEVEL_AG:
            if (aicoreFreqLevel == AICORE_FREQ_LEVEL_BASE) {
                socVersion_ = "Ascend910A";
            } else if (aicoreFreqLevel == AICORE_FREQ_LEVEL_PRO) {
                socVersion_ = "Ascend910ProA";
            } else if (aicoreFreqLevel == AICORE_FREQ_LEVEL_PREMIUM) {
                socVersion_ = "Ascend910PremiumA";
            } else {
                socVersion_ = "";
            }
            break;
        case AICORE_NUM_LEVEL_PG:
            if (aicoreFreqLevel == AICORE_FREQ_LEVEL_BASE) {
                socVersion_ = "Ascend910B";
            } else if (aicoreFreqLevel == AICORE_FREQ_LEVEL_PRO) {
                socVersion_ = "Ascend910ProB";
            } else {
                socVersion_ = "";
            }
            break;
        default:
            socVersion_ = "";
            break;
    }
}

std::string Runtime::GetSocVersion() const
{
    if (!GlobalContainer::GetSocVersion().empty()) {
        return GlobalContainer::GetSocVersion();
    }
    return socVersion_;
}

std::string Runtime::GetRawSocVersion() const { return socVersion_; }

rtChipType_t Runtime::GetChipType() const
{
    if (GlobalContainer::GetRtChipType() != CHIP_END) {
        return GlobalContainer::GetRtChipType();
    }
    return chipType_;
}

bool Runtime::ChipIsHaveStars() const
{
    const rtChipType_t chipType = GetChipType();
    bool ret = false;
    auto it = propertiesMap_.find(chipType);
    if (it != propertiesMap_.end()) {
        ret = it->second.isStars;
    }
    return ret;
}

void Runtime::UpdateDevPropertiesFromIniAttrs(const rtChipType_t chipTypeValue, const RtIniAttributes& iniAttrs)
{
    DevProperties props;
    if (GET_DEV_PROPERTIES(chipTypeValue, props) != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "GetDevProperties failed for chip[%d], skip ini update.",
            static_cast<int32_t>(chipTypeValue));
        return;
    }

    if (iniAttrs.normalStreamNum != 0U) {
        props.maxAllocStreamNum = iniAttrs.normalStreamNum;
    }
    if (iniAttrs.normalStreamDepth != 0U) {
        props.rtsqDepth = iniAttrs.normalStreamDepth;
    }
    if (iniAttrs.hugeStreamNum != 0U) {
        props.maxAllocHugeStreamNum = iniAttrs.hugeStreamNum;
    }
    if (iniAttrs.hugeStreamDepth != 0U) {
        props.maxTaskNumPerHugeStream = iniAttrs.hugeStreamDepth;
    }
    if (iniAttrs.ioDieNum != 0U) {
        props.ioDieNum = iniAttrs.ioDieNum;
    }

    if ((iniAttrs.normalStreamDepth != 0U) && (props.rtsqReservedTaskNum > 0U)) {
        if (iniAttrs.normalStreamDepth <= props.rtsqReservedTaskNum) {
            RT_LOG(
                RT_LOG_WARNING, "normalStreamDepth[%u] <= rtsqReservedTaskNum[%u], skip maxTaskNumPerStream update.",
                iniAttrs.normalStreamDepth, props.rtsqReservedTaskNum);
        } else {
            props.maxTaskNumPerStream = iniAttrs.normalStreamDepth - props.rtsqReservedTaskNum;
        }
    } else if (iniAttrs.normalStreamDepth != 0U) {
        props.maxTaskNumPerStream = iniAttrs.normalStreamDepth;
    } else {
        // no update to maxTaskNumPerStream
    }

    if (iniAttrs.l0ASize != 0U) {
        props.l0ASize = iniAttrs.l0ASize;
    }
    if (iniAttrs.l0BSize != 0U) {
        props.l0BSize = iniAttrs.l0BSize;
    }
    if (iniAttrs.l0CSize != 0U) {
        props.l0CSize = iniAttrs.l0CSize;
    }
    if (iniAttrs.l1Size != 0U) {
        props.l1Size = iniAttrs.l1Size;
    }
    if (iniAttrs.ubSize != 0U) {
        props.ubSize = iniAttrs.ubSize;
    }

    props.npuArch = iniAttrs.npuArch;
    props.modelScheduleSoftware = (iniAttrs.modelScheduleSoftware == 1U);

    SET_DEV_PROPERTIES(chipTypeValue, props);
}

void Runtime::UpdateDevProperties(const rtChipType_t chipTypeValue, const std::string& socVersion)
{
    RtIniAttributes iniAttrs = {};
    ParseIniFile(socVersion, iniAttrs);
    UpdateDevPropertiesFromIniAttrs(chipTypeValue, iniAttrs);

    DevDynInfoProcFunc func{};
    if ((GET_DEV_INFO_PROC_FUNC(chipTypeValue, func) == RT_ERROR_NONE) && (func.devPropsUpdateFunc != nullptr)) {
        DevProperties props;
        (void)GET_DEV_PROPERTIES(chipTypeValue, props);
        func.devPropsUpdateFunc(props);
        SET_DEV_PROPERTIES(chipTypeValue, props);
    }

    DevProperties finalProps;
    if (GET_DEV_PROPERTIES(chipTypeValue, finalProps) == RT_ERROR_NONE) {
        starsPendingMax_ = finalProps.rtsqDepth * 3U / 4U;

        // Refresh cached DevProperties in Runtime
        propertiesMap_[chipTypeValue] = finalProps;
        if (chipTypeValue == GetChipType()) {
            curChipProperties_ = finalProps;
        }

        // Refresh cached DevProperties in NpuDriver (only if already constructed, avoid lazy creation)
        Driver* const npuDrv = driverFactory_.GetDriverIfCreated(NPU_DRIVER);
        if (npuDrv != nullptr) {
            npuDrv->RefreshDevProperties(finalProps);
        }
    }
    return;
}

void Runtime::TsdClientInit()
{
#if (!defined CFG_DEV_PLATFORM_PC)
    // unsupport in lhisi & nezha
    if (!isHaveDevice_ || !IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DEVICE_HAS_TS_DEAMON)) {
        return;
    }
    constexpr const char_t* libSoName = "libtsdclient.so";
    // global so should be set nodelete flag in case of core dump in dlclose func at singleton destructor
    constexpr const int32_t flags =
        static_cast<int32_t>(static_cast<uint32_t>(MMPA_RTLD_LAZY) | static_cast<uint32_t>(MMPA_RTLD_NODELETE));
    void* const handlePtr = mmDlopen(libSoName, flags);
    if (handlePtr == nullptr) {
        const char_t* const dlRet = mmDlerror();
        RT_LOG(RT_LOG_ERROR, "Open %s failed, dlerror() = %s.", libSoName, dlRet);
        return;
    }

    FUNC_TDT_OPEN openFunc = nullptr;
    FUNC_TDT_OPEN_EX openFuncEx = nullptr;

    if (IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DEVICE_TS_DEAMON_OPEN_EX)) {
        openFuncEx = RtPtrToPtr<FUNC_TDT_OPEN_EX, void*>(mmDlsym(handlePtr, "TsdOpenEx"));
        if (openFuncEx == nullptr) {
            RT_LOG(RT_LOG_ERROR, "No TsdOpenEx symbol found in %s.", libSoName);
            (void)mmDlclose(handlePtr);
            return;
        }
    } else {
        openFunc = RtPtrToPtr<FUNC_TDT_OPEN>(mmDlsym(handlePtr, "TsdOpen"));
        if (openFunc == nullptr) {
            RT_LOG(RT_LOG_ERROR, "No TsdOpen symbol found in %s.", libSoName);
            (void)mmDlclose(handlePtr);
            return;
        }
    }

    FUNC_TDT_CLOSE const closeFunc = RtPtrToPtr<FUNC_TDT_CLOSE>(mmDlsym(handlePtr, "TsdClose"));
    if (closeFunc == nullptr) {
        RT_LOG(RT_LOG_ERROR, "No TsdClose symbol found in %s.", libSoName);
        (void)mmDlclose(handlePtr);
        return;
    }

    FUNC_TDT_CLOSE_EX const closeFuncEx = RtPtrToPtr<FUNC_TDT_CLOSE_EX>(mmDlsym(handlePtr, "TsdCloseEx"));
    if (closeFuncEx == nullptr) {
        RT_LOG(RT_LOG_ERROR, "No TsdCloseEx symbol found in %s.", libSoName);
    }

    FUNC_TDT_UPDATE const updateFunc = RtPtrToPtr<FUNC_TDT_UPDATE>(mmDlsym(handlePtr, "UpdateProfilingMode"));
    if (updateFunc == nullptr) {
        // if runtime could not find new api, allow continuing set device and not dlclose
        RT_LOG(RT_LOG_WARNING, "No UpdateProfilingMode symbol found in %s.", libSoName);
    }

    FUNC_TDT_SET_PROF_CALLBACK const setProfCallback =
        RtPtrToPtr<FUNC_TDT_SET_PROF_CALLBACK>(mmDlsym(handlePtr, "TsdSetMsprofReporterCallback"));
    if (setProfCallback == nullptr) {
        // if runtime could not find new api, allow continuing set device and not dlclose
        RT_LOG(RT_LOG_WARNING, "No TsdSetMsprofReporterCallback symbol found in %s.", libSoName);
    }

    FUNC_TDT_INIT_QS const initQsFunc = RtPtrToPtr<FUNC_TDT_INIT_QS>(mmDlsym(handlePtr, "TsdInitQs"));
    if (initQsFunc == nullptr) {
        // if runtime could not find new api, allow continuing set device and not dlclose
        RT_LOG(RT_LOG_WARNING, "No TsdInitQs symbol found in %s.", libSoName);
    }
    FUNC_TDT_SET_ATTR const setAttrFunc = RtPtrToPtr<FUNC_TDT_SET_ATTR>(mmDlsym(handlePtr, "TsdSetAttr"));
    if (setAttrFunc == nullptr) {
        // if runtime cannot find callback, allow continuing
        RT_LOG(RT_LOG_WARNING, "No SetAttr symbol found in %s.", libSoName);
    }
    FUNC_TDT_GET_QOS const capabilityGetFunc = RtPtrToPtr<FUNC_TDT_GET_QOS>(mmDlsym(handlePtr, "TsdCapabilityGet"));
    if (capabilityGetFunc == nullptr) {
        // if runtime could not find new api, allow continuing
        RT_LOG(RT_LOG_WARNING, "No TsdCapabilityGet symbol found in %s.", libSoName);
    }

    FUNC_TDT_OPEN_AICPU_SD const openAicpuSdFunc =
        RtPtrToPtr<FUNC_TDT_OPEN_AICPU_SD>(mmDlsym(handlePtr, "TsdOpenAicpuSd"));
    if (openAicpuSdFunc == nullptr) {
        RT_LOG(RT_LOG_WARNING, "No TsdOpenAicpuSd symbol found in %s.", libSoName);
    }

    FUNC_TDT_OPEN_NET_SERVICE const openNetServiceFunc =
        RtPtrToPtr<FUNC_TDT_OPEN_NET_SERVICE>(mmDlsym(handlePtr, "TsdOpenNetService"));
    if (openNetServiceFunc == nullptr) {
        RT_LOG(RT_LOG_WARNING, "No TsdOpenNetService symbol found in %s.", libSoName);
    }

    FUNC_TDT_CLOSE_NET_SERVICE const closeNetServiceFunc =
        RtPtrToPtr<FUNC_TDT_CLOSE_NET_SERVICE>(mmDlsym(handlePtr, "TsdCloseNetService"));
    if (closeNetServiceFunc == nullptr) {
        RT_LOG(RT_LOG_WARNING, "No TsdCloseNetService symbol found in %s.", libSoName);
    }

    LoadFunction(handlePtr, libSoName);

    tsdClientHandle_ = handlePtr;
    tsdOpenEx_ = openFuncEx;
    tsdOpen_ = openFunc;
    tsdClose_ = closeFunc;
    tsdCloseEx_ = closeFuncEx;
    tsdInitQs_ = initQsFunc;
    tsdHandleAicpuProfiling_ = updateFunc;
    tsdSetProfCallback_ = setProfCallback;
    tsdSetAttr_ = setAttrFunc;
    tsdGetCapability_ = capabilityGetFunc;
    tsdOpenAicpuSd_ = openAicpuSdFunc;
    tsdOpenNetService_ = openNetServiceFunc;
    tsdCloseNetService_ = closeNetServiceFunc;
#endif
}

void Runtime::LoadFunction(void* const handlePtr, const char_t* const libSoName)
{
    FUNC_TDT_INIT_FLOW_GW const tsdInitFlowGwFunc =
        RtPtrToPtr<FUNC_TDT_INIT_FLOW_GW>(mmDlsym(handlePtr, "TsdInitFlowGw"));
    if (tsdInitFlowGwFunc == nullptr) {
        // if runtime could not find new api, allow continuing set device and not dlclose
        RT_LOG(RT_LOG_WARNING, "No TsdInitFlowGw symbol found in %s.", libSoName);
    }
    tsdInitFlowGw_ = tsdInitFlowGwFunc;

    FUNC_TDT_GET_HDC_CON_STA const getHdcConctStatus =
        RtPtrToPtr<FUNC_TDT_GET_HDC_CON_STA>(mmDlsym(handlePtr, "GetHdcConctStatus"));
    if (getHdcConctStatus == nullptr) {
        // if runtime cannot find callback, allow continuing
        RT_LOG(RT_LOG_WARNING, "No GetHdcConctStatus symbol found in %s.", libSoName);
    }
    tsdGetHdcConctStatus_ = getHdcConctStatus;
}

rtError_t Runtime::GetAicoreNumByLevel(const rtChipType_t chipTypeValue, int64_t& aicoreNumLevel, uint32_t& aicoreNum)
{
    if (IS_SUPPORT_CHIP_FEATURE(chipTypeValue, RtOptionalFeatureType::RT_FEATURE_DEVICE_AICORE_NUM_BY_LEVEL)) {
        uint32_t devCnt = 0U;
        drvError_t drvRet = drvGetDevNum(&devCnt);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(drvRet, "[drv api] drvGetDevNum failed: drvRetCode=%d.", static_cast<int32_t>(drvRet));
            return RT_GET_DRV_ERRCODE(drvRet);
        }

        for (uint32_t i = 0U; i < devCnt; i++) {
            drvRet = halGetDeviceInfo(i, MODULE_TYPE_AICORE, INFO_TYPE_CORE_NUM_LEVEL, &aicoreNumLevel);
            if (drvRet == DRV_ERROR_NONE) {
                workingDev_ = i;
                RT_LOG(RT_LOG_EVENT, "workingDev_=%u", workingDev_);
                break;
            }
        }

        UNUSED(chipTypeValue);

        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call halGetDeviceInfo failed: drvRetCode=%u, module type=%s, info type=%s.",
                static_cast<uint32_t>(drvRet), ModuleTypeToString(MODULE_TYPE_AICORE).c_str(),
                InfoTypeToString(INFO_TYPE_CORE_NUM_LEVEL).c_str());
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        RT_LOG(RT_LOG_INFO, "Get aicore num level=%" PRId64 ", chipTypeValue:%d", aicoreNumLevel, chipType_);
        if (aicoreNumLevel == AICORE_NUM_LEVEL_AG) {
            aicoreNum = RT_AICORE_NUM_32;
        } else if (aicoreNumLevel == AICORE_NUM_LEVEL_PG) {
            aicoreNum = RT_AICORE_NUM_30;
        } else {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR,
                "AI Core number level not supported, aicoreNumLevel=%" PRId64 ", chipType=%d, valid levels: "
                "AG(%d)/PG(%d).",
                aicoreNumLevel, static_cast<int32_t>(chipType_), static_cast<int32_t>(AICORE_NUM_LEVEL_AG),
                static_cast<int32_t>(AICORE_NUM_LEVEL_PG));
            return RT_ERROR_DRV_ERR;
        }
    }
    return RT_ERROR_NONE;
}

void Runtime::CheckVirtualMachineMode(uint32_t& aicoreNum, int64_t& vmAicoreNum)
{
    if (IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DEVICE_VIRTUAL_MODE_CHECK) &&
        (aicoreNum != static_cast<uint32_t>(vmAicoreNum))) {
#ifndef CFG_DEV_PLATFORM_PC
        isVirtualMode_ = true;
#endif
        virAicoreNum_ = static_cast<uint32_t>(vmAicoreNum);
        RT_LOG(
            RT_LOG_INFO, "Check virtual machine mode, vir aicore num=%" PRId64 ", phyc aicore num=%u.", vmAicoreNum,
            aicoreNum);
    }
}

void Runtime::InitSocTypeFrom310BVersion(const int64_t hardwareVersion)
{
    const rtPGVersion_t pgVer = static_cast<rtPGVersion_t>(PLAT_GET_VER(static_cast<uint64_t>(hardwareVersion)));
    if ((pgVer == RT_VER_BIN1) || (pgVer == RT_VER_NA)) {
        socVersion_ = "Ascend310B1";
    } else if (pgVer == RT_VER_BIN2) {
        socVersion_ = "Ascend310B2";
    } else if (pgVer == RT_VER_BIN3) {
        socVersion_ = "Ascend310B3";
    } else if (pgVer == RT_VER_BIN4) {
        socVersion_ = "Ascend310B4";
    } else {
        RT_LOG(
            RT_LOG_ERROR,
            "The hardwareVersion (%#" PRIx64 ") reported by the driver is invalid, expected version: "
            "RT_VER_NA or RT_VER_BIN1 through RT_VER_BIN4.",
            static_cast<uint64_t>(hardwareVersion));
    }
}

void Runtime::InitSocTypeFrom910BVersion(int64_t hardwareVersion)
{
    const rtPGVersion_t pgVer = static_cast<rtPGVersion_t>(PLAT_GET_VER(static_cast<uint64_t>(hardwareVersion)));
    if (pgVer == RT_VER_NA) {
        socVersion_ = "Ascend910B4";
    } else if (pgVer == RT_VER_BIN1) {
        socVersion_ = "Ascend910B1";
    } else if (pgVer == RT_VER_BIN2) {
        socVersion_ = "Ascend910B2";
    } else if (pgVer == RT_VER_BIN3) {
        socVersion_ = "Ascend910B3";
    } else if (pgVer == RT_VER_BIN8) {
        socVersion_ = "Ascend910B2C";
    } else if (pgVer == RT_VER_BIN10) {
        socVersion_ = "Ascend910B4-1";
    } else {
        RT_LOG(
            RT_LOG_ERROR,
            "The hardwareVersion (%#" PRIx64
            ") reported by the driver indicates that CANN and HDK may not be compatible.",
            static_cast<uint64_t>(hardwareVersion));
    }
}

void Runtime::InitSocTypeFromBS9SX1AXVersion()
{
    int64_t aicNum = 0;
    int64_t aivNum = 0;
    drvError_t drvRet = DRV_ERROR_NONE;

    socVersion_ = "BS9SX1AA";
    drvRet = halGetDeviceInfo(RT_DEV_ZERO, MODULE_TYPE_AICORE, INFO_TYPE_CORE_NUM, &aicNum);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Call halGetDeviceInfo failed: drvRetCode=%u, module type=%s, info type=%s.",
            static_cast<uint32_t>(drvRet), ModuleTypeToString(MODULE_TYPE_AICORE).c_str(),
            InfoTypeToString(INFO_TYPE_CORE_NUM).c_str());
        return;
    }

    drvRet = halGetDeviceInfo(RT_DEV_ZERO, MODULE_TYPE_VECTOR_CORE, INFO_TYPE_CORE_NUM, &aivNum);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Call halGetDeviceInfo failed: drvRetCode=%u, module type=%s, info type=%s.",
            static_cast<uint32_t>(drvRet), ModuleTypeToString(MODULE_TYPE_VECTOR_CORE).c_str(),
            InfoTypeToString(INFO_TYPE_CORE_NUM).c_str());
        return;
    }

    RT_LOG(RT_LOG_DEBUG, "aicNum=%" PRId64 ", aivNum=%" PRId64, aicNum, aivNum);

    if (((aicNum == RT_BS9SX1AA_AICORE_NUM_AG) && (aivNum == RT_BS9SX1AA_AIVECTOR_NUM_AG)) ||
        ((aicNum == RT_BS9SX1AA_AICORE_NUM) && (aivNum == RT_BS9SX1AA_AIVECTOR_NUM))) {
        socVersion_ = "BS9SX1AA";
    } else if (
        (aicNum == static_cast<int64_t>(RT_BS9SX1AB_AICORE_NUM)) &&
        (aivNum == static_cast<int64_t>(RT_BS9SX1AB_AIVECTOR_NUM))) {
        socVersion_ = "BS9SX1AB";
    } else if (
        (aicNum == static_cast<int64_t>(RT_BS9SX1AC_AICORE_NUM)) &&
        (aivNum == static_cast<int64_t>(RT_BS9SX1AC_AIVECTOR_NUM))) {
        socVersion_ = "BS9SX1AC";
    } else {
        RT_LOG(RT_LOG_DEBUG, "other version.");
    }
}

void Runtime::InitSocTypeFromADCVersion(const rtVersion_t ver, const int64_t hardwareVersion)
{
    UNUSED(hardwareVersion);
    socVersion_ = "Ascend610";
    if (ver == VER_CS) {
        InitSocTypeFromBS9SX1AXVersion();
    } else {
        // do nothing
    }
}

void Runtime::Init310PSocType(const int64_t vmAicoreNum)
{
    if (static_cast<uint32_t>(vmAicoreNum) == RT_AICORE_NUM_10) {
        socVersion_ = "Ascend310P1";
        return;
    }
    socVersion_ = "Ascend310P3";
#ifndef CFG_DEV_PLATFORM_PC
    halChipInfo chipInfo;
    const drvError_t drvRet = halGetChipInfo(workingDev_, &chipInfo);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Call halGetChipInfo failed: drvRetCode=%d, device=%u.", drvRet, workingDev_);
        return;
    }
    const char* chipName = RtPtrToPtr<const char*>(chipInfo.name);
    RT_LOG(RT_LOG_DEBUG, "device %u get chipName is %s.", workingDev_, chipName);
    if (strncmp(chipName, "310P5", sizeof("310P5") - 1U) == 0) {
        socVersion_ = "Ascend310P5";
    } else if (strncmp(chipName, "310P7", sizeof("310P7") - 1U) == 0) {
        socVersion_ = "Ascend310P7";
    } else {
        // do nothing
    }
#endif
}

void Runtime::InitSocTypeFromCloudVersion(const int64_t aicoreNumLevel)
{
    int64_t aicoreFreqLevel = 0;
    drvError_t drvRet = halGetDeviceInfo(workingDev_, MODULE_TYPE_AICORE, INFO_TYPE_FREQUE_LEVEL, &aicoreFreqLevel);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Call halGetDeviceInfo failed: drvRetCode=%u, module type=%s, info type=%s.",
            static_cast<uint32_t>(drvRet), ModuleTypeToString(MODULE_TYPE_AICORE).c_str(),
            InfoTypeToString(INFO_TYPE_FREQUE_LEVEL).c_str());
        return;
    }
    SocTypeInit(aicoreNumLevel, aicoreFreqLevel);
    RT_LOG(RT_LOG_INFO, "aicore freq level=%" PRId64, aicoreFreqLevel);
}

rtError_t Runtime::GetSocVersionByHardwareVer(int64_t hardwareVersion, int64_t aicoreNumLevel, int64_t vmAicoreNum)
{
    const rtVersion_t ver = static_cast<rtVersion_t>(PLAT_GET_VER(static_cast<uint64_t>(hardwareVersion)));
    switch (chipType_) {
        case CHIP_910_B_93:
            InitSocTypeFrom910BVersion(hardwareVersion);
            break;
        case CHIP_MINI_V3:
            InitSocTypeFrom310BVersion(hardwareVersion);
            break;
        case CHIP_ASCEND_031:
            socVersion_ = "Ascend031";
            break;
        case CHIP_CLOUD:
            InitSocTypeFromCloudVersion(aicoreNumLevel);
            break;
        case CHIP_ADC:
            InitSocTypeFromADCVersion(ver, hardwareVersion);
            break;
        case CHIP_DC:
            Init310PSocType(vmAicoreNum);
            break;
        case CHIP_AS31XM1:
            socVersion_ = "AS31XM1X";
            break;
        case CHIP_610LITE:
            socVersion_ = "Ascend610Lite";
            break;
        case CHIP_X90:
            socVersion_ = "KirinX90";
            break;
        case CHIP_9030:
            socVersion_ = "Kirin9030";
            break;
        case CHIP_9050:
            socVersion_ = "Kirin9050";
            break;
        case CHIP_DEV_0001:
            socVersion_ = "KirinDev0001";
            break;
        case CHIP_DEV_0002:
            socVersion_ = "KirinDev0002";
            break;
        case CHIP_DEV_0003:
            socVersion_ = "KirinDev0003";
            break;
        case CHIP_9020:
            socVersion_ = "Kirin9020";
            break;
        case CHIP_8020:
            socVersion_ = "Kirin8020";
            break;
        case CHIP_9030S:
            socVersion_ = "Kirin9030s";
            break;
        case CHIP_5162A:
            socVersion_ = "Ascend5162A";
            break;
        default:
            socVersion_ = "";
            break;
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitSocVersionByDrvSocVersion(
    const uint32_t deviceId, const bool isUserSetSocVersion, bool& isSocVersionInitialized)
{
    // Prefer the driver's soc name when available. If the user already set a target soc, the driver's soc name is
    // treated as raw hardware soc only.
    isSocVersionInitialized = false;
    drvError_t drvRet = DRV_ERROR_NONE;
    if (&halGetSocVersion != nullptr) {
        char_t socVersion[SOC_VERSION_LEN] = {0};
        drvRet = halGetSocVersion(deviceId, socVersion, SOC_VERSION_LEN);
        if ((drvRet != DRV_ERROR_NONE) && (drvRet != DRV_ERROR_NOT_SUPPORT)) {
            DRV_ERROR_PROCESS(
                drvRet, "[drv api] halGetSocVersion failed, device_id=%u, drvRetCode=%d.", deviceId, drvRet);
            return RT_GET_DRV_ERRCODE(drvRet);
        }

        if ((drvRet == DRV_ERROR_NONE) && (socVersion[0] != '\0')) {
            if (isUserSetSocVersion) {
                // Keep socVersion_ as the real hardware soc for later mismatch checks.
                // The effective target soc remains in GlobalContainer::socVersion_.
                chipType_ = GlobalContainer::GetRtChipType();
                socVersion_ = socVersion;
                RT_LOG(
                    RT_LOG_INFO, "user socVersion=%s, hardware socVersion=%s, chipType=%d",
                    GlobalContainer::GetSocVersion().c_str(), socVersion_.c_str(), chipType_);
                isSocVersionInitialized = true;
                return RT_ERROR_NONE;
            }

            rtChipType_t chipType = CHIP_END;
            const rtError_t ret = GetChipTypeFromPlatform(socVersion, chipType);
            ERROR_RETURN_MSG_INNER(
                ret,
                "Failed to obtain a valid chip type for SoC %s from the Runtime platform configuration "
                "(configuration item: version/Chip_type), retCode=%#x.",
                socVersion, static_cast<uint32_t>(ret));
            chipType_ = chipType;
            socVersion_ = socVersion;
            RT_LOG(RT_LOG_INFO, "socVersion=%s, chipType=%d", socVersion_.c_str(), chipType_);
            isSocVersionInitialized = true;
            return RT_ERROR_NONE;
        }
    }
    RT_LOG(RT_LOG_INFO, "drv_ret=%d", drvRet);
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitSocVersionByHardwareVersion(const uint32_t deviceId, const bool isUserSetSocVersion)
{
    // This path keeps the original hardware-version based soc deduction, including VM-mode adjustment.
    int64_t hardwareVersion = 0;
    drvError_t drvRet = halGetDeviceInfo(deviceId, MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION, &hardwareVersion);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "[drv api] halGetDeviceInfo failed, device_id=%u, drvRetCode=%d.", deviceId, drvRet);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    chipType_ = static_cast<rtChipType_t>(PLAT_GET_CHIP(static_cast<uint64_t>(hardwareVersion)));

    int64_t vmAicoreNum = 0;
    drvRet = halGetDeviceInfo(workingDev_, MODULE_TYPE_AICORE, INFO_TYPE_CORE_NUM, &vmAicoreNum);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] halGetDeviceInfo failed: drvRetCode=%u, module type=%s, info type=%s.",
            static_cast<uint32_t>(drvRet), ModuleTypeToString(MODULE_TYPE_AICORE).c_str(),
            InfoTypeToString(INFO_TYPE_CORE_NUM).c_str());
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    uint32_t aicoreNum = 0U;
    int64_t aicoreNumLevel = 0;
    const rtError_t ret = GetAicoreNumByLevel(chipType_, aicoreNumLevel, aicoreNum);
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, RT_ERROR_DRV_ERR, "Get AI Core number by level failed: aicoreNumLevel=%u.",
        static_cast<uint32_t>(aicoreNumLevel));

    CheckVirtualMachineMode(aicoreNum, vmAicoreNum);
    const rtError_t retSoc = GetSocVersionByHardwareVer(hardwareVersion, aicoreNumLevel, vmAicoreNum);
    if (retSoc != RT_ERROR_NONE) {
        return retSoc;
    }
    if (isUserSetSocVersion) {
        // GetSocVersionByHardwareVer updates socVersion_ with hardware-derived soc.
        // Restore chipType_ to the user target soc after VM-mode detection uses hardware chip type.
        chipType_ = GlobalContainer::GetRtChipType();
        RT_LOG(
            RT_LOG_INFO, "user socVersion=%s, hardware socVersion=%s, chipType=%d",
            GlobalContainer::GetSocVersion().c_str(), socVersion_.c_str(), chipType_);
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitSocVersionAndChipType(const uint32_t deviceId)
{
    const bool isUserSetSocVersion = !GlobalContainer::GetUserSocVersion().empty();
    bool isSocVersionInitialized = false;
    rtError_t ret = InitSocVersionByDrvSocVersion(deviceId, isUserSetSocVersion, isSocVersionInitialized);
    if ((ret != RT_ERROR_NONE) || isSocVersionInitialized) {
        return ret;
    }
    return InitSocVersionByHardwareVersion(deviceId, isUserSetSocVersion);
}

rtError_t Runtime::InitSocVersion()
{
    rtError_t error = InitSocVersionAndChipType(workingDev_);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Init socVersion and chipType failed.");
        return error;
    }

    if (chipType_ == CHIP_NO_DEVICE) {
        return RT_ERROR_NONE;
    }

    if (GlobalContainer::GetSocVersion().empty()) {
        GlobalContainer::SetRtChipType(chipType_);
        GlobalContainer::SetSocVersion(socVersion_);
    } else {
        RT_LOG(
            RT_LOG_DEBUG, "GlobalContainer socVersion_ = %s, chipType_ = %u", GlobalContainer::GetSocVersion().c_str(),
            GlobalContainer::GetRtChipType());
    }

    error = GetConnectUbFlagFromDrv(workingDev_, connectUbFlag_);
    if (error != RT_ERROR_NONE) {
        return error;
    }

    drvError_t drvRet;
    int64_t tsNumber = 0;
    drvRet = halGetDeviceInfo(workingDev_, MODULE_TYPE_SYSTEM, INFO_TYPE_CORE_NUM, &tsNumber);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call halGetDeviceInfo failed: drvRetCode=%u, module type=%s, info type=%s.",
            static_cast<uint32_t>(drvRet), ModuleTypeToString(MODULE_TYPE_SYSTEM).c_str(),
            InfoTypeToString(INFO_TYPE_CORE_NUM).c_str());
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, (tsNumber == 0) || (static_cast<uint32_t>(tsNumber) > RT_MAX_TS_NUM), RT_ERROR_DRV_ERR,
        "The value %" PRId64 " for tsNumber obtained from driver is invalid, valid range is [1, %u].", tsNumber,
        RT_MAX_TS_NUM);
    tsNum_ = static_cast<uint32_t>(tsNumber);
    return error;
}

rtError_t Runtime::InitChipTypeAndSocVersion()
{
    if (!CheckHaveDevice()) {
        chipType_ = GlobalContainer::GetRtChipType();
        socVersion_ = GlobalContainer::GetSocVersion();
        isHaveDevice_ = false;
    } else {
        rtError_t error = InitSocVersion();
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "Init socVersion failed.");
            return error;
        }
        error = InitAiCpuCnt();
        ERROR_RETURN(error, "Init AI CPU count failed, retCode=%#x.", static_cast<uint32_t>(error));
        isHaveDevice_ = true;
    }
    rtError_t ret = GET_ALL_DEV_PROPERTIES(propertiesMap_);
    ERROR_RETURN_MSG_INNER(ret, "Get all dev properties failed, retCode=%#x.", static_cast<uint32_t>(ret));
    ret = GET_DEV_PROPERTIES(chipType_, curChipProperties_);
    ERROR_RETURN_MSG_INNER(
        ret, "Get dev properties failed, chipType=%d, retCode=%#x.", static_cast<int32_t>(chipType_),
        static_cast<uint32_t>(ret));
    RT_LOG(
        RT_LOG_INFO, "Runtime init: device type=%d, soc version=%s, have device=%d", chipType_, socVersion_.c_str(),
        isHaveDevice_);
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitApiImplies()
{
    apiImpl_ = CreateImplAndGet();
    if (apiImpl_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, GetApiImplSize(), "new");
        RT_LOG(RT_LOG_ERROR, "create ApiImpl failed.");
        return RT_ERROR_API_NEW;
    }
    RT_LOG(RT_LOG_INFO, "ApiImpl:Runtime_alloc_size %zu bytes", sizeof(ApiImpl));

    if (IsImplMbufSupported()) {
        apiImplMbuf_ = CreateImplMbufAndGet();
        if (apiImplMbuf_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplSomaSupported()) {
        apiImplSoma_ = CreateImplSomaAndGet();
        if (apiImplSoma_ == nullptr) {
            RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ApiImplSoma), "new");
            RT_LOG(RT_LOG_ERROR, "create ApiImplSoma failed.");
            return RT_ERROR_API_NEW;
        }
        RT_LOG(RT_LOG_INFO, "ApiImplSoma:Runtime_alloc_size %zu bytes", sizeof(ApiImplSoma));
    }

    apiImplEvent_ = CreateImplEventAndGet();
    if (apiImplEvent_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ApiImplEvent), "new");
        RT_LOG(RT_LOG_ERROR, "create ApiImplEvent failed.");
        return RT_ERROR_API_NEW;
    }
    RT_LOG(RT_LOG_INFO, "ApiImplEvent:Runtime_alloc_size %zu bytes", sizeof(ApiImplEvent));

    if (IsImplKernelFuncSupported()) {
        apiImplKernelFunc_ = CreateImplKernelFuncAndGet();
        if (apiImplKernelFunc_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplEschedSupported()) {
        apiImplEsched_ = CreateImplEschedAndGet();
        if (apiImplEsched_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplSnapshotSupported()) {
        apiImplSnapshot_ = CreateImplSnapshotAndGet();
        if (apiImplSnapshot_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplRtConfigSupported()) {
        apiImplRtConfig_ = CreateImplRtConfigAndGet();
        if (apiImplRtConfig_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplDeviceTopologySupported()) {
        apiImplDeviceTopology_ = CreateImplDeviceTopologyAndGet();
        if (apiImplDeviceTopology_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplKernelArgsSupported()) {
        apiImplKernelArgs_ = CreateImplKernelArgsAndGet();
        if (apiImplKernelArgs_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplIpcMemorySupported()) {
        apiImplIpcMemory_ = CreateImplIpcMemoryAndGet();
        if (apiImplIpcMemory_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplHostMemorySupported()) {
        apiImplHostMemory_ = CreateImplHostMemoryAndGet();
        if (apiImplHostMemory_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplVmmSupported()) {
        apiImplVmm_ = CreateImplVmmAndGet();
        if (apiImplVmm_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }

    if (IsImplXpuSupported()) {
        apiImplXpu_ = CreateImplXpuAndGet();
        if (apiImplXpu_ == nullptr) {
            return RT_ERROR_API_NEW;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitLogger()
{
    logger_ = new (std::nothrow) Logger();
    if (logger_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(Logger), "new");
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    RT_LOG(RT_LOG_INFO, "Logger:Runtime_alloc_size %zu bytes", sizeof(Logger));
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitApiProfiler(Api* const apiObj)
{
    profiler_ = new (std::nothrow) Profiler(apiObj);
    if (profiler_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(Profiler), "new");
        return RT_ERROR_PROF_NEW;
    }
    RT_LOG(RT_LOG_INFO, "RProfiler:Runtime_alloc_size %zu bytes", sizeof(Profiler));

    const rtError_t error = profiler_->Init();
    if (error != RT_ERROR_NONE) {
        DELETE_O(profiler_);
        RT_LOG(RT_LOG_WARNING, "profiler_ init failed.");
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitApiErrorDecorator(Api* const apiObj)
{
    apiError_ = new (std::nothrow) ApiErrorDecorator(apiObj);
    if (apiError_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ApiErrorDecorator), "new");
        return RT_ERROR_API_NEW;
    }
    RT_LOG(RT_LOG_INFO, "ApiErrorDecorator:Runtime_alloc_size %zu bytes.", sizeof(ApiErrorDecorator));
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitThreadGuard()
{
    threadGuard_ = new (std::nothrow) ThreadGuard();
    if (threadGuard_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ThreadGuard), "new");
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    RT_LOG(RT_LOG_INFO, "Runtime init:new ThreadGuard ok, Runtime_alloc_size %zu bytes.", sizeof(ThreadGuard));
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitStreamObserver()
{
    streamObserver_ = new (std::nothrow) EngineStreamObserver();
    if (streamObserver_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(EngineStreamObserver), "new");
        return RT_ERROR_ENGINE_NEW;
    }
    RT_LOG(RT_LOG_INFO, "EngineStreamObserver:Runtime_alloc_size %zu bytes.", sizeof(EngineStreamObserver));
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitAicpuStreamIdBitmap()
{
    aicpuStreamIdBitmap_ = new (std::nothrow) Bitmap(RT_MAX_AICPU_STREAM_COUNT);
    if (aicpuStreamIdBitmap_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(Bitmap), "new");
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    RT_LOG(RT_LOG_INFO, "Bitmap(%u):Runtime_alloc_size %zu bytes.", RT_MAX_AICPU_STREAM_COUNT, sizeof(Bitmap));
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitCbSubscribe()
{
    int32_t maxGrpNum = RT_THREAD_GROUP_ID_MAX;

    rtError_t error = RT_ERROR_NONE;
    size_t outSize = sizeof(maxGrpNum);
    if (halTsdrvCtl != nullptr) {
        error = halTsdrvCtl(RT_DEV_ZERO, TSDRV_CTL_CMD_CB_GROUP_NUM_GET, nullptr, 0, &maxGrpNum, &outSize);
    }
    if (error != DRV_ERROR_NONE) {
        RT_LOG(RT_LOG_INFO, "Group count unavailable; use default.");
        maxGrpNum = RT_THREAD_GROUP_ID_MAX;
    }

    RT_LOG(RT_LOG_INFO, "The thread group num is %d", maxGrpNum);

    cbSubscribe_ = new (std::nothrow) CbSubscribe(static_cast<uint32_t>(maxGrpNum));
    if (cbSubscribe_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(CbSubscribe), "new");
        return RT_ERROR_SUBSCRIBE_NEW;
    }
    RT_LOG(RT_LOG_INFO, "Runtime init:new CbSubscribe ok, Runtime_alloc_size %zu bytes.", sizeof(CbSubscribe));
    return RT_ERROR_NONE;
}

void Runtime::TryToRecyclePool() const
{
    static mmTimespec beginTimeSpec = mmGetTickCount();
    const mmTimespec endTimeSpec = mmGetTickCount();
    const uint64_t beginCnt = static_cast<uint64_t>(beginTimeSpec.tv_sec) * RT_MS_PER_S +
                              static_cast<uint64_t>(beginTimeSpec.tv_nsec) / RT_MS_TO_NS;
    const uint64_t endCnt = static_cast<uint64_t>(endTimeSpec.tv_sec) * RT_MS_PER_S +
                            static_cast<uint64_t>(endTimeSpec.tv_nsec) / RT_MS_TO_NS;
    /* 翻转场景 */
    if (endCnt < beginCnt) {
        beginTimeSpec = endTimeSpec;
        return;
    }

    /* 600s轮询检测一次 */
    if (endCnt - beginCnt < 600000UL) {
        return;
    }

    beginTimeSpec = endTimeSpec;
    ContextManage::TryToRecycleCtxMdlPool();

    return;
}

rtError_t Runtime::InitProgramAllocator()
{
#if (defined CFG_DEV_PLATFORM_PC)
    maxProgramNum_ = 480000U;
    RT_LOG(RT_LOG_DEBUG, "max program num %u", maxProgramNum_);
#else
    if (!isHaveDevice_) {
        maxProgramNum_ = 480000U;
        RT_LOG(RT_LOG_DEBUG, "max program num %u", maxProgramNum_);
    } else {
        uint32_t runMode = RT_RUN_MODE_RESERVED;
        (void)drvGetPlatformInfo(&runMode);
        if (runMode == RT_RUN_MODE_ONLINE) {
            maxProgramNum_ = 40000000U;
        } else {
            maxProgramNum_ = 2000000U;
        }

        if (IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_KERNEL_DOT_PROGRAM_ALLOCATOR)) {
            maxProgramNum_ = 20000U;
        }
        const DevProperties& logProps = GetCurChipProperties();
        RT_LOG(
            RT_LOG_DEBUG, "run mode = " RT_ENUM_LOG_FORMAT("%u") ", max program num %u, rtsqDepth=%u.",
            RT_ENUM_LOG_VALUE(
                static_cast<uint32_t>(runMode),
                (runMode <= RT_RUN_MODE_RESERVED ? RtRunModeToString(static_cast<rtRunMode>(runMode)) : "UNKNOWN")),
            maxProgramNum_, logProps.rtsqDepth);
    }
#endif

    programAllocator_ =
        new (std::nothrow) ObjAllocator<RefObject<Program*>>(DEFAULT_PROGRAM_NUMBER, Runtime::maxProgramNum_);
    if (programAllocator_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ObjAllocator<RefObject<Program*>>), "new");
        return RT_ERROR_PROGRAM_NEW;
    }
    ObjAllocatorInitFailureInfo failureInfo;
    const rtError_t error = programAllocator_->Init(failureInfo);
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_MEMORY_ALLOCATION, error, ErrorCode::EE1013, failureInfo.allocSize,
        failureInfo.allocInterface);
    return error;
}

rtError_t Runtime::InitLabelAllocator()
{
    labelAllocator_ = new (std::nothrow) LabelAllocator(static_cast<uint16_t>(MAX_UINT16_NUM));
    if (labelAllocator_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(LabelAllocator), "new");
        return RT_ERROR_LABEL_ALLOCATOR;
    }
    RT_LOG(RT_LOG_INFO, "Runtime init:new LabelAllocator ok, Runtime_alloc_size %zu bytes.", sizeof(LabelAllocator));
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitSetRuntimeVersion()
{
    if (halSetRuntimeApiVer != nullptr) {
        halSetRuntimeApiVer(__HAL_API_VERSION);
        RT_LOG(RT_LOG_INFO, "set runtime api ver success");
    } else {
        RT_LOG(RT_LOG_WARNING, "Cannot find halSetRuntimeApiVer");
    }

    return RT_ERROR_NONE;
}

void Runtime::InitNpuCollectPath()
{
    const char_t* npuCollectPathEnv = nullptr;
    MM_SYS_GET_ENV(MM_ENV_NPU_COLLECT_PATH, npuCollectPathEnv);
    if (npuCollectPathEnv == nullptr) {
        RT_LOG(RT_LOG_INFO, "NPU_COLLECT_PATH is not set!");
    } else {
        SetNpuCollectFlag(true);
    }
    return;
}

void Runtime::InitLaunchBlocking()
{
    launchBlockingEnvEnabled_ = false;
    if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)) {
        return;
    }

    std::array<char_t, LAUNCH_BLOCKING_ENV_BUFFER_SIZE> launchBlockingEnv{};
    launchBlockingEnvEnabled_ =
        ((mmGetEnv(
              "ASCEND_RT_LAUNCH_BLOCKING", launchBlockingEnv.data(), static_cast<uint32_t>(launchBlockingEnv.size())) ==
          EN_OK) &&
         (launchBlockingEnv[0U] == LAUNCH_BLOCKING_ENABLE_VALUE) && (launchBlockingEnv[1U] == '\0'));
    if (launchBlockingEnvEnabled_) {
        RT_LOG(
            RT_LOG_EVENT,
            "ASCEND_RT_LAUNCH_BLOCKING is enabled. Kernel and model launches may run synchronously for operator "
            "debugging, which may significantly impact performance. Composite operators with task dependencies may "
            "deadlock unless non-blocking launch APIs or stream attributes are used.");
    }
    return;
}

void Runtime::InitCustomOpPrivSwitch()
{
    customOpPrivSwitch_ = 0U;
    std::array<char_t, CUSTOM_OP_PRIV_SWITCH_ENV_SIZE> value{};
    const int32_t ret = mmGetEnv(CUSTOM_OP_PRIV_SWITCH_ENV, value.data(), static_cast<uint32_t>(value.size()));
    if ((ret != EN_OK) || (value[0U] != '1') || (value[1U] != '\0')) {
        RT_LOG(
            RT_LOG_INFO,
            "Environment variable %s is unavailable or not set to '1'. Custom AICPU kernel system privilege is "
            "disabled, ret=%d.",
            CUSTOM_OP_PRIV_SWITCH_ENV, ret);
        return;
    }
    RT_LOG(
        RT_LOG_INFO, "Environment variable %s is set to '1'. Custom AICPU kernel system privilege is requested.",
        CUSTOM_OP_PRIV_SWITCH_ENV);
    customOpPrivSwitch_ = 1U;
}

void Runtime::InitStreamSyncMode()
{
    // StreamSyncEschedMode for 310P helper scene
    uint32_t runMode = RT_RUN_MODE_RESERVED;
    (void)drvGetPlatformInfo(&runMode);
    if (isHaveDevice_ && (runMode == RT_RUN_MODE_OFFLINE)) {
        ReadStreamSyncModeFromConfigIni();
    }
    return;
}

bool Runtime::CheckHaveDevice()
{
    int64_t hardwareVersion = RTS_INVALID_HARDWARE_VERSION;
    drvError_t drvRet = halGetDeviceInfo(RT_DEV_ZERO, MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION, &hardwareVersion);
    if (drvRet != DRV_ERROR_NONE) {
        uint32_t devCnt = 0U;
        const drvError_t drvNumRet = drvGetDevNum(&devCnt);
        if (drvNumRet != DRV_ERROR_NONE) {
            devCnt = RT_MAX_DEV_NUM;
        }

        for (uint32_t i = 0U; i < devCnt; i++) {
            drvRet = halGetDeviceInfo(i, MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION, &hardwareVersion);
            if (drvRet == DRV_ERROR_NONE) {
                workingDev_ = i;
                RT_LOG(RT_LOG_EVENT, "workingDev_=%u", workingDev_);
                break;
            }
        }
    }

    if (drvRet != DRV_ERROR_NONE) {
        if (drvRet != DRV_ERROR_NOT_SUPPORT) {
            RT_LOG(
                RT_LOG_ERROR, "Call halGetDeviceInfo failed: drvRet=%d, module type=%s, info type=%s.", drvRet,
                ModuleTypeToString(MODULE_TYPE_SYSTEM).c_str(), InfoTypeToString(INFO_TYPE_VERSION).c_str());
        } else {
            RT_LOG(
                RT_LOG_WARNING,
                "[Call][halGetDeviceInfo] failed, function is not supported, module type=%d,"
                " info type=%d.",
                MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION);
        }
    }

    RT_LOG(RT_LOG_INFO, "hardwareVersion=%#" PRIx64, hardwareVersion);
    return hardwareVersion != RTS_INVALID_HARDWARE_VERSION;
}

void Runtime::ParseHostCpuModelInfo()
{
    if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_HOST_CPU_MODEL_INFO_FROM_FILE)) {
        return;
    }
    const std::string hostCpu = "RK3588";
    std::string line;
    std::ifstream cpuModelFile("/proc/device-tree/model");
    if (!cpuModelFile.is_open()) {
        RT_LOG(RT_LOG_INFO, "can't find model file!");
        return;
    }

    while (std::getline(cpuModelFile, line)) {
        if (line.find(hostCpu) != std::string::npos) {
            isRk3588Cpu_ = true;
            break;
        }
    }
    cpuModelFile.close();
}

static rtError_t GetDcacheLockMixPath(std::string& binaryPath, string binaryName)
{
    Dl_info info;
    if (dladdr(RtPtrToPtr<void*>(&GetDcacheLockMixPath), &info) != 0 && info.dli_fname != nullptr) {
        std::string soPath = info.dli_fname;
        const auto pos = soPath.find_last_of('/');
        if (pos != std::string::npos) {
            binaryPath = soPath.substr(0, pos) + binaryName;
            std::ifstream file(binaryPath);
            if (file.good()) {
                file.close();
                return RT_ERROR_NONE;
            }
            file.close();
        }
    }
    return RT_ERROR_DEVICE_CHIPTYPE;
}

static rtError_t GetDavidDcacheLockMixPath(std::string& binaryPath)
{
    if (GetDcacheLockMixPath(binaryPath, "/dcache_lock_mix_ascend950.o") == RT_ERROR_NONE) {
        return RT_ERROR_NONE;
    }
    std::string libPath;
    const char_t* getPath = nullptr;
    MM_SYS_GET_ENV(MM_ENV_LD_LIBRARY_PATH, getPath);
    if (getPath == nullptr) {
        RT_LOG(RT_LOG_ERROR, "LD_LIBRARY_PATH is not set, skip locating the optional dcache lock operator.");
        return RT_ERROR_INVALID_VALUE;
    }

    libPath = getPath;
    RT_LOG(RT_LOG_INFO, "libPath:%s", libPath.c_str());
    const size_t mid = libPath.find("runtime/lib64");
    if (mid == libPath.npos) {
        RT_LOG(RT_LOG_WARNING, "Getenv runtime/lib64 failed.");
        return RT_ERROR_INVALID_VALUE;
    }
    size_t diff;
    const size_t find = libPath.find(":", mid);
    const size_t findr = libPath.rfind(":", mid);
    if (find == libPath.npos) {
        diff = libPath.length() - findr;
    } else {
        diff = find - findr;
    }
    binaryPath = libPath.substr(findr + 1U, diff - 1U);
    binaryPath = binaryPath + "/ascend910_95/dcache_lock_mix.o";
    RT_LOG(
        RT_LOG_INFO, "Path:%s, diff:%zu, find:%zu, findr:%zu, npos:%zu.", binaryPath.c_str(), diff, find, findr,
        libPath.npos);
    return RT_ERROR_NONE;
}

static void GetCloudV2DcacheLockMixPath(std::string& binaryPath)
{
    if (GetDcacheLockMixPath(binaryPath, "/dcache_lock_mix.o") == RT_ERROR_NONE) {
        return;
    }
    std::string libPath;
    if (GetDriverPath(libPath)) {
        binaryPath = libPath + "/driver/lib64/common/dcache_lock_mix.o";
    } else {
        binaryPath = "/usr/local/Ascend/driver/lib64/common/dcache_lock_mix.o";
    }
}

rtError_t Runtime::GetDcacheLockMixOpPath(std::string& dcacheLockMixOpPath) const
{
    DevProperties prop;
    const rtError_t ret = GET_DEV_PROPERTIES(chipType_, prop);
    COND_RETURN_ERROR_MSG_INNER(
        ret != RT_ERROR_NONE, ret, "Get dev properties failed, chipType=%d, retCode=%#x.",
        static_cast<int32_t>(chipType_), static_cast<uint32_t>(ret));
    if (prop.dcacheLockMixType == DcacheLockMixType::DCACHE_LOCK_MIX_TYPE_FROM_910_B_93) {
        GetCloudV2DcacheLockMixPath(dcacheLockMixOpPath);
    } else if (prop.dcacheLockMixType == DcacheLockMixType::DCACHE_LOCK_MIX_TYPE_FROM_STARS_V2) {
        GetDavidDcacheLockMixPath(dcacheLockMixOpPath);
    } else {
        return RT_ERROR_DEVICE_CHIPTYPE;
    }
    RT_LOG(RT_LOG_INFO, "dcacheLockMixOpPath %s.", dcacheLockMixOpPath.c_str());
    return RT_ERROR_NONE;
}

void Runtime::FindDcacheLockOp()
{
    if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DEVICE_DCACHE_LOCK)) {
        RT_LOG(RT_LOG_INFO, "Dcache lock feature is not supported on chip type=%u.", chipType_);
        return;
    }
    std::string dcacheLockMixOpPath;
    if (GetDcacheLockMixOpPath(dcacheLockMixOpPath) != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_WARNING, "get op path unexpected.");

        return;
    }
    if (dcacheLockMixOpPath.empty()) {
        RT_LOG(RT_LOG_INFO, "dcacheLockMixOpPath is invalid, path=[%s]", dcacheLockMixOpPath.c_str());
        return;
    }
    struct stat buf;
    if (stat(dcacheLockMixOpPath.c_str(), &buf) < 0) {
        RT_LOG(
            RT_LOG_INFO, "unable to find dcache lock op file, path=%s, reason is %s", dcacheLockMixOpPath.c_str(),
            strerror(errno));
        return;
    }

    std::ifstream file(dcacheLockMixOpPath, std::ios::binary);
    if (!file.is_open()) {
        RT_LOG(
            RT_LOG_INFO, "unable to open dcache lock op file, path=%s, reason is %s", dcacheLockMixOpPath.c_str(),
            strerror(errno));
        return;
    }

    dcacheLockMixOpData_.resize(buf.st_size);
    if (!file.read(dcacheLockMixOpData_.data(), dcacheLockMixOpData_.size())) {
        RT_LOG(
            RT_LOG_INFO, "unable to read dcache lock op file, path=%s, reason is %s", dcacheLockMixOpPath.c_str(),
            strerror(errno));
        dcacheLockMixOpData_.clear();
        return;
    }

    RT_LOG(RT_LOG_INFO, "read dcache lock op file success");
    return;
}

rtError_t Runtime::Init()
{
    FeatureToTsVersionInit();
    RegAtraceInfoInit();
    rtError_t error = InitChipTypeAndSocVersion();
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

    UpdateDevProperties(chipType_, GetSocVersion());
    ParseHostCpuModelInfo();
    (void)GetVisibleDevices();
    if (IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_OVERFLOW_MODE)) {
        SetSatMode(RT_OVERFLOW_MODE_INFNAN);
    }
    if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_TASK_VALUE_WAIT)) {
        GlobalContainer::SetEventWorkMode(static_cast<uint8_t>(CaptureEventModeType::HARDWARE_MODE));
    }

    error = InitApiImplies();
    Api* api = nullptr;
    COND_GOTO_ERROR(error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new ApiImpl.");

    api = apiImpl_;
    error = InitLogger();
    COND_GOTO_ERROR(error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new Logger.");

    error = InitApiProfiler(api);
    COND_GOTO_ERROR(error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new Profiler.");

    error = InitApiErrorDecorator(api);
    COND_GOTO_ERROR(error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new ApiErrorDecorator.");
    api_ = apiError_;
    apiMbuf_ = apiImplMbuf_; // apiImplMbuf_ no Profiler and Decorator
    apiSoma_ = apiImplSoma_; // apiImplSoma_ no Profiler and Decorator
    apiEvent_ = apiImplEvent_;
    apiKernelFunc_ = apiImplKernelFunc_;
    apiEsched_ = apiImplEsched_;
    apiSnapshot_ = apiImplSnapshot_;
    apiRtConfig_ = apiImplRtConfig_;
    apiDeviceTopology_ = apiImplDeviceTopology_;
    apiKernelArgs_ = apiImplKernelArgs_;
    apiIpcMemory_ = apiImplIpcMemory_;
    apiHostMemory_ = apiImplHostMemory_;
    apiVmm_ = apiImplVmm_;
    apiXpu_ = apiImplXpu_; // apiImplXpu_ no Profiler and Decorator

    error = InitThreadGuard();
    COND_GOTO_ERROR(error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new ThreadGuard.");

    error = InitStreamObserver();
    COND_GOTO_ERROR(error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new EngineStreamObserver.");

    error = InitAicpuStreamIdBitmap();
    COND_GOTO_ERROR(
        error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new Bitmap, num=%u.", RT_MAX_AICPU_STREAM_COUNT);

    error = InitCbSubscribe();
    COND_GOTO_ERROR(error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to new CbSubscribe.");

    error = InitProgramAllocator();
    COND_GOTO_ERROR_MSG_AND_ASSIGN_CALL(
        ERR_MODULE_SYSTEM, error != RT_ERROR_NONE, INIT_FAIL, error, error,
        "Init runtime failed, failed to new RefObject, num=%u.", maxProgramNum_);

    error = InitLabelAllocator();
    COND_GOTO_ERROR(
        error != RT_ERROR_NONE, INIT_FAIL, error, RT_ERROR_LABEL_ALLOCATOR, "Failed to new LabelAllocator, num=%u.",
        RT_MAX_LABEL_NUM);

    error = InitSetRuntimeVersion();
    COND_GOTO_ERROR_MSG_AND_ASSIGN_CALL(
        ERR_MODULE_SYSTEM, error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to set runtime version.");

    TsdClientInit();
    excptCallBack_ = nullptr;

    InitNpuCollectPath();
    InitLaunchBlocking();
    InitCustomOpPrivSwitch();
    InitStreamSyncMode();
    FindDcacheLockOp();

    // CC 特性初始化放在 Runtime 初始化末尾；失败时进入统一清理流程释放已初始化资源。
    error = InitCcFeature();
    COND_GOTO_ERROR_MSG_AND_ASSIGN_CALL(
        ERR_MODULE_SYSTEM, error != RT_ERROR_NONE, INIT_FAIL, error, error, "Failed to initialize CC feature.");
    if (apiImplSnapshot_ != nullptr) {
        apiImplSnapshot_->StartSnapshotService(GetChipType());
    }
    return error;

INIT_FAIL:
    DELETE_O(programAllocator_);
    DELETE_O(cbSubscribe_);
    DELETE_O(aicpuStreamIdBitmap_);
    DELETE_O(threadGuard_);
    DELETE_O(streamObserver_);
    DELETE_O(apiError_);
    DELETE_O(profiler_);
    DELETE_O(logger_);
    DestroyImplKernelArgs(apiImplKernelArgs_);
    DELETE_O(apiImpl_);
    DestroyImplMbuf(apiImplMbuf_);
    DELETE_O(apiImplSoma_);
    DELETE_O(apiImplEvent_);
    DestroyImplKernelFunc(apiImplKernelFunc_);
    DestroyImplEsched(apiImplEsched_);
    DestroyImplSnapshot(apiImplSnapshot_);
    DestroyImplRtConfig(apiImplRtConfig_);
    DestroyImplDeviceTopology(apiImplDeviceTopology_);
    DestroyImplIpcMemory(apiImplIpcMemory_);
    DestroyImplHostMemory(apiImplHostMemory_);
    DestroyImplVmm(apiImplVmm_);
    DestroyImplXpu(apiImplXpu_);
    return error;
}

rtError_t Runtime::WaitMonitorExit() const
{
    uint32_t cnt = 0U;
    while ((cnt < MONITOR_THREAD_MAX_WAIT_TIMES) && (monitorThreadNum_.Value() > 0U)) {
        (void)mmSleep(100U);
        ++cnt;
    }
    if (monitorThreadNum_.Value() > 0U) {
        RT_LOG(
            RT_LOG_EVENT, "wait monitor not complete, used count=%u, monitor thread num=%u.", cnt,
            monitorThreadNum_.Value());
    } else {
        RT_LOG(RT_LOG_EVENT, "wait monitor success, used count=%u.", cnt);
    }

    return RT_ERROR_NONE;
}

rtKernelAttrType Runtime::GetDefaultKernelAttrType(void) const
{
    DevProperties properties;
    auto error = GET_DEV_PROPERTIES(Runtime::Instance()->GetChipType(), properties);
    if ((error == RT_ERROR_NONE) && (properties.cvArchType == DeviceCvArchType::CV_ARCH_SEPARATION)) {
        return RT_KERNEL_ATTR_TYPE_CUBE;
    } else {
        return RT_KERNEL_ATTR_TYPE_AICORE;
    }
}

rtKernelAttrType Runtime::Magic2KernelAttrType(const uint32_t magic) const
{
    rtKernelAttrType kernelAttrType = static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID);

    switch (magic) {
        case RT_DEV_BINARY_MAGIC_ELF: {
            const auto rtInstance = Runtime::Instance();
            DevProperties properties;
            auto error = GET_DEV_PROPERTIES(rtInstance->GetChipType(), properties);
            if ((error == RT_ERROR_NONE) && (properties.cvArchType == DeviceCvArchType::CV_ARCH_SEPARATION)) {
                kernelAttrType = RT_KERNEL_ATTR_TYPE_MIX;
            } else {
                kernelAttrType = RT_KERNEL_ATTR_TYPE_AICORE;
            }
            break;
        }
        case RT_DEV_BINARY_MAGIC_PLAIN:
            kernelAttrType = RT_KERNEL_ATTR_TYPE_AICORE;
            break;
        case RT_DEV_BINARY_MAGIC_ELF_AICUBE:
            kernelAttrType = RT_KERNEL_ATTR_TYPE_CUBE;
            break;
        case RT_DEV_BINARY_MAGIC_ELF_AIVEC:
        case RT_DEV_BINARY_MAGIC_PLAIN_AIVEC:
            kernelAttrType = RT_KERNEL_ATTR_TYPE_VECTOR;
            break;
        case RT_DEV_BINARY_MAGIC_ELF_AICPU:
        case RT_DEV_BINARY_MAGIC_PLAIN_AICPU:
            kernelAttrType = RT_KERNEL_ATTR_TYPE_AICPU;
            break;
        default:
            break;
    }
    return kernelAttrType;
}

rtError_t Runtime::MallocProgramAndReg(const rtDevBinary_t* const bin, Program** const newProg) const
{
    Program* prog = nullptr;
    rtKernelAttrType kernelAttrType = Magic2KernelAttrType(bin->magic);
    switch (bin->magic) {
        case RT_DEV_BINARY_MAGIC_PLAIN:
        case RT_DEV_BINARY_MAGIC_PLAIN_AICPU:
        case RT_DEV_BINARY_MAGIC_PLAIN_AIVEC:
            prog = new (std::nothrow) PlainProgram(kernelAttrType);
            RT_LOG(
                RT_LOG_INFO, "new PlainProgram ok, magic=%#x, kernelAttrType=%s, Runtime_alloc_size=%zu", bin->magic,
                KernelAttrTypeToString(kernelAttrType).c_str(), sizeof(PlainProgram));
            break;
        case RT_DEV_BINARY_MAGIC_ELF:
        case RT_DEV_BINARY_MAGIC_ELF_AICUBE:
        case RT_DEV_BINARY_MAGIC_ELF_AICPU:
        case RT_DEV_BINARY_MAGIC_ELF_AIVEC:
            prog = new (std::nothrow) ElfProgram(kernelAttrType);
            RT_LOG(
                RT_LOG_INFO, "new ElfProgram ok, magic=%#x, kernelAttrType=%s, Runtime_alloc_size=%zu", bin->magic,
                KernelAttrTypeToString(kernelAttrType).c_str(), sizeof(ElfProgram));
            break;
        default:
            RT_LOG_CALL_MSG(ERR_MODULE_GE, "Program register failed, magic error, magic: %#x.", bin->magic);
            return RT_ERROR_INVALID_VALUE;
    }

    ElfProgram* const elfProg = dynamic_cast<ElfProgram*>(prog);
    if (elfProg != nullptr) {
        elfProg->SetElfMagic(bin->magic);
    }

    NULL_PTR_RETURN_MSG(prog, RT_ERROR_PROGRAM_NEW);
    const rtError_t error = prog->Register(bin->data, bin->length);
    if (error != RT_ERROR_NONE) {
        RT_LOG_CALL_MSG(ERR_MODULE_GE, "Program register failed, magic=%#x.", bin->magic);
        delete prog;
        prog = nullptr;
        return error;
    }

    *newProg = prog;
    return RT_ERROR_NONE;
}

rtError_t Runtime::AddProgramToPool(Program* const prog)
{
    // just for loop from last pos.
    static uint32_t programsTryIdx = 0U;
    const uint32_t newEnd =
        (maxProgramNum_ > (MAX_UINT32_NUM - programsTryIdx)) ? MAX_UINT32_NUM : (maxProgramNum_ + programsTryIdx);
    for (uint32_t i = programsTryIdx; i < newEnd; i++) {
        const uint32_t id = i % maxProgramNum_;
        RefObject<Program*>* const programItem = programAllocator_->GetDataToItem(id);
        if ((programItem != nullptr) && (programItem->TryIncAndSet(prog))) {
            const uint32_t poolIdx = id / DEFAULT_PROGRAM_NUMBER;
            const uint32_t count = programAllocator_->IncActiveCount(poolIdx);
            prog->SetId(id);
            latestPoolIdx_ = i / DEFAULT_PROGRAM_NUMBER;
            programsTryIdx = ((id + 1U) >= maxProgramNum_) ? 0U : (id + 1U);
            RT_LOG(RT_LOG_INFO, "progId=%u, poolIdx=%u, activeCount=%u", id, poolIdx, count);
            return RT_ERROR_NONE;
        }
    }
    RT_LOG_INNER_MSG(RT_LOG_ERROR, "Program register failed, program out of %u.", maxProgramNum_);
    return RT_ERROR_PROGRAM_USEOUT;
}

rtError_t Runtime::ProgramRegister(const rtDevBinary_t* bin, Program** result)
{
    Program* prog = nullptr;
    const rtError_t error = MallocProgramAndReg(bin, &prog);
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);
    *result = prog;
    return RT_ERROR_NONE;
}

bool Runtime::GetProgram(const Program* const prog)
{
    if ((prog == nullptr) || (prog->IsNewBinaryLoadFlow())) {
        return false;
    }

    COND_RETURN_WARN(
        (prog->Id_() >= maxProgramNum_), false, "id=%u, valid range is [0,%u)", prog->Id_(), maxProgramNum_);

    RefObject<Program*>* const refObj = programAllocator_->GetDataToItem(prog->Id_());
    if (refObj == nullptr) {
        return false;
    }

    return refObj->TryIncRef();
}

void Runtime::PutProgram(const Program* const programPtr, bool isUnRegisterApi)
{
    if (unlikely(programPtr == nullptr) || (programPtr->IsNewBinaryLoadFlow())) {
        return;
    }

    const uint32_t id = programPtr->Id_();
    COND_RETURN_VOID((id >= maxProgramNum_), "id=%u, valid range is [0,%u)", id, maxProgramNum_);

    bool needReset = false;
    RefObject<Program*>* const refObj = programAllocator_->GetDataToItem(id);
    if (refObj == nullptr) {
        return;
    }

    Program* prog = refObj->GetVal(false);

    if (!refObj->TryDecRef(needReset)) {
        RT_LOG(RT_LOG_WARNING, "Try to double free program");
        return;
    }
    if (!needReset) {
        if (isUnRegisterApi) {
            RT_LOG(RT_LOG_EVENT, "After unregister, prog is not nullptr!");
        }
        return;
    }

    refObj->ResetVal();
    /* kernelTable_.RemoveAll must be done after refObj.ResetVal.
     * Otherwise, KernelTable::Lookup may be
     * deadlocked with
     * kernelTable_.RemoveAll.
     */
    symbolTable_.RemoveByProgram(prog);
    funcSymbolTable_.Unregister(prog);
    (void)kernelTable_.RemoveAll(prog);
    ResetEmbeddedInnerHandle<Program>(prog);
    delete prog;
    prog = nullptr;
}

rtError_t Runtime::RegisterKernelByStubFunc(
    ElfProgram* elfProg, const void* stubFunc, const char_t* stubName, const void* const kernelInfoExt,
    const uint32_t funcMode, const char_t* kernelName)
{
    UNUSED(funcMode);
    const uint32_t kernelCount = elfProg->GetKernelsCount();
    bool isKernelFound = false;
    const RtKernel* kernels = elfProg->GetKernels();
    Kernel* kernelObj = nullptr;
    std::string aicMixSuffix = std::string(kernelName) + "_mix_aic";
    std::string aivMixSuffix = std::string(kernelName) + "_mix_aiv";
    const char* aicMixName = aicMixSuffix.c_str();
    const char* aivMixName = aivMixSuffix.c_str();

    for (uint32_t idx = 0U; idx < kernelCount; idx++) {
        const RtKernel* elfKernelInfo = &kernels[idx];
        if (strncmp(kernelName, elfKernelInfo->name, strlen(kernelName)) != 0) {
            continue;
        }

        if ((strncmp(kernelName, elfKernelInfo->name, std::max(strlen(kernelName), strlen(elfKernelInfo->name))) ==
             0) ||
            (strncmp(aicMixName, elfKernelInfo->name, std::max(strlen(aicMixName), strlen(elfKernelInfo->name))) ==
             0) ||
            (strncmp(aivMixName, elfKernelInfo->name, std::max(strlen(aivMixName), strlen(elfKernelInfo->name))) ==
             0)) {
            rtError_t error;
            if (kernelObj != nullptr) {
                error = elfProg->MergeKernel(elfKernelInfo, kernelObj);
                ERROR_RETURN(
                    error, "merge kernel failed, kernelName=%s. retCode=%#x.", elfKernelInfo->name,
                    static_cast<uint32_t>(error));
                return RT_ERROR_NONE;
            }

            isKernelFound = true;
            error = elfProg->BuildNewKernel(kernelName, elfKernelInfo, kernelObj);
            COND_RETURN_ERROR(
                (kernelObj == nullptr), error, "Kernel register failed, build new Kernel failed, kernelName=%s.",
                elfKernelInfo->name);

            kernelObj->SetStub_(stubFunc);
            kernelObj->SetStubName_(stubName);
            if (kernelInfoExt != nullptr) {
                kernelObj->SetKernelInfoExt(RtPtrToPtr<const char_t*>(kernelInfoExt));
            }

            /* add kernel to runtime KernelTable */
            error = kernelTable_.Add(kernelObj);
            COND_PROC_RETURN_ERROR(
                (error != RT_ERROR_NONE), error, DELETE_O(kernelObj),
                "kernel add fail, stubFunc=%p, stubName=%s, kernelInfoExt=%s, kernelName=%s.", (void*)stubFunc,
                stubName, kernelInfoExt, kernelName);
        }
    }

    COND_RETURN_ERROR_MSG_INNER(
        (!isKernelFound), RT_ERROR_KERNEL_NAME,
        "Kernel register failed, stubFunc=%p, "
        "stubName=%s, kernelInfoExt=%s.",
        (void*)stubFunc, stubName, (const char_t*)kernelInfoExt);
    return RT_ERROR_NONE;
}

rtError_t Runtime::KernelRegister(
    Program* prog, const void* stubFunc, const char_t* stubName, const void* const kernelInfoExt,
    const uint32_t funcMode)
{
    Kernel* kernelObj = kernelTable_.Lookup(stubFunc);
    if (kernelObj != nullptr) {
        PutProgram(kernelObj->Program_());
        RT_LOG(
            RT_LOG_WARNING, "kernel is registered, stubFunc=%p, stubName=%s, kernelInfoExt=%s.", (void*)stubFunc,
            stubName, kernelInfoExt);
        return RT_ERROR_KERNEL_DUPLICATE;
    }

    ElfProgram* const elfProg = dynamic_cast<ElfProgram*>(prog);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, elfProg == nullptr, RT_ERROR_INVALID_VALUE, "Failed to dynamic_cast program.");

    uint32_t kernelCount = elfProg->GetKernelsCount();
    if ((elfProg->GetKernels() == nullptr) || (kernelCount == 0U)) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Program kernels is empty, programId=%u, kernelCount=%u.", elfProg->Id_(), kernelCount);
        return RT_ERROR_PROGRAM_DATA;
    }

    prog->kernelCount_ = kernelCount;
    RT_LOG(RT_LOG_DEBUG, "kernelCount=%u.", prog->kernelCount_);

    const char_t* kernelName = RtPtrToPtr<const char_t*>(kernelInfoExt);
    const bool kernelInfoExtVaild = (kernelInfoExt != nullptr) && (strnlen(kernelName, KERNEL_INFO_EXT_MAX) != 0);
    // kernelInfoExtVaild=false,历史遗留场景, 视为找到注册第一个kernel.
    if (!kernelInfoExtVaild) {
        const RtKernel* const kernels = elfProg->GetKernels();
        const RtKernel* const elfKernelInfo = &kernels[0];

        /* 去掉kernelName的_mix_aic/_mix_aiv的后缀 */
        const std::string tripKName = elfProg->AdjustKernelName(elfKernelInfo->name);
        COND_RETURN_AND_MSG_OUTER(
            tripKName.empty(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1014,
            "The kernel name in the operator binary file is empty");
        return RegisterKernelByStubFunc(elfProg, stubFunc, stubName, kernelInfoExt, funcMode, tripKName.c_str());
    }

    return RegisterKernelByStubFunc(elfProg, stubFunc, stubName, kernelInfoExt, funcMode, kernelName);
}

rtError_t Runtime::AllKernelRegister(Program* const prog) const
{
    ElfProgram* const elfProg = dynamic_cast<ElfProgram*>(prog);
    COND_RETURN_ERROR_MSG_CALL(ERR_MODULE_SYSTEM, elfProg == nullptr, RT_ERROR_NONE, "Failed to dynamic_cast program.");

    prog->kernelCount_ = elfProg->GetKernelsCount();
    RT_LOG(RT_LOG_DEBUG, "kernelCount=%u.", prog->kernelCount_);

    rtError_t error = elfProg->RegisterAllKernelCommon();
    ERROR_RETURN(error, "register all kernel failed, retCode=%#x.", static_cast<uint32_t>(error));

    const std::map<std::string, Kernel*>& kernelNameMap = prog->GetKernelNameMap();
    for (auto iter = kernelNameMap.begin(); iter != kernelNameMap.end(); ++iter) {
        Kernel* kernelObj = iter->second;

        /* kernelTable_ will maintain kernel and the function PutProgram() will release memory. */
        if (prog->KernelTable_ == nullptr) {
            prog->KernelTable_ = new (std::nothrow) rtKernelArray_t[prog->kernelCount_];
            COND_RETURN_AND_MSG_OUTER(
                prog->KernelTable_ == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
                sizeof(rtKernelArray_t) * prog->kernelCount_, "new");
        }

        /* add kernel to KernelTable */
        bool isRepeated = false;
        error = prog->AllKernelAdd(kernelObj, isRepeated);
        ERROR_RETURN(
            error, "add kernel to tilingKey table failed, kernel_name=%s, tilingKey=%llu.", kernelObj->Name_().c_str(),
            kernelObj->TilingKey());
    }

    return RT_ERROR_NONE;
}

rtError_t Runtime::MixKernelRegister(Program* const prog)
{
    ElfProgram* const elfProg = dynamic_cast<ElfProgram*>(prog);
    COND_RETURN_ERROR_MSG_CALL(ERR_MODULE_SYSTEM, elfProg == nullptr, RT_ERROR_NONE, "Failed to dynamic_cast program.");

    prog->kernelCount_ = elfProg->GetKernelsCount();
    return elfProg->RegisterAllKernelCommon();
}

rtError_t Runtime::MallocProgramAndRegMixKernel(const void* data, const uint64_t length, Program** const newProg) const
{
    Program* prog = new (std::nothrow) ElfProgram(GetDefaultKernelAttrType());
    RT_LOG(RT_LOG_INFO, "New ElfProgram ok, Runtime_alloc_size %zu bytes", sizeof(ElfProgram));

    COND_RETURN_AND_MSG_OUTER(prog == nullptr, RT_ERROR_PROGRAM_NEW, ErrorCode::EE1013, sizeof(ElfProgram), "new");
    const rtError_t error = prog->Register(data, length);
    if (error != RT_ERROR_NONE) {
        RT_LOG_CALL_MSG(
            ERR_MODULE_GE, "Mix program register failed, retCode=%#x, data=%p, length=%" PRIu64 ".",
            static_cast<uint32_t>(error), data, length);
        delete prog;
        prog = nullptr;
        return error;
    }
    *newProg = prog;
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetTilingValue(const std::string& kernelInfoExt, uint64_t& tilingValue) const
{
    // dynamic shape kernel
    try {
        tilingValue = std::stoull(kernelInfoExt.c_str());
    } catch (const std::invalid_argument& ia) {
        RT_LOG(RT_LOG_WARNING, "%s failed, invalid_argument, tilingValue=%s.", ia.what(), kernelInfoExt.c_str());
        return RT_ERROR_INVALID_VALUE;
    } catch (const std::out_of_range& oor) {
        RT_LOG(RT_LOG_WARNING, "%s failed, out_of_range, tilingValue=%s.", oor.what(), kernelInfoExt.c_str());
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

const Kernel* Runtime::KernelLookup(const void* const stub) { return kernelTable_.Lookup(stub); }

const void* Runtime::StubFuncLookup(const char_t* const name) { return kernelTable_.InvLookup(name); }

rtError_t Runtime::SetAicpuAttr(const char_t* const key, const char_t* const value) const
{
    RT_LOG(RT_LOG_DEBUG, "key=%s, val=%s", (key != nullptr) ? key : "NULL", (value != nullptr) ? value : "NULL");

    if (tsdSetAttr_ != nullptr) {
        TDT_StatusType stat = tsdSetAttr_(key, value);
        if (stat != TSD_OK) {
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "Set AI CPU attribute failed, tdt error=%u.", stat);
            return RT_ERROR_DRV_TSD_ERR;
        }
    }

    return RT_ERROR_NONE;
}

rtError_t Runtime::GetTsdQos(const uint32_t devId, uint16_t& qos) const
{
    qos = 0U;

    if (devId == STUB_DEVICE_ID) {
        return RT_ERROR_NONE;
    }

    if (tsdGetCapability_ == nullptr) {
        RT_LOG(RT_LOG_INFO, "[TSD] tsdGetCapability func is null, devId=%u", devId);
        return RT_ERROR_NONE;
    }

    RT_LOG(RT_LOG_INFO, "[TSD] start get qos, devId=%u", devId);
    uint64_t tsdQos;
    uint32_t userDeviceId;
    const rtError_t error = GetUserDevIdByDeviceId(devId, &userDeviceId, true);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get userDeviceId failed. error=%#x, devId=%u.", static_cast<uint32_t>(error),
        devId);
    const TDT_StatusType tdtStat =
        tsdGetCapability_(static_cast<int32_t>(userDeviceId), 0, RtPtrToPtr<uintptr_t>(&tsdQos));
    if (tdtStat != TSD_OK) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "[TSD] get qos failed, userDeviceId=%u, devId=%u, tdt error=%u.", userDeviceId, devId,
            tdtStat);
        return RT_ERROR_DRV_TSD_ERR;
    }

    RT_LOG(RT_LOG_INFO, "[TSD] get qos success, userDeviceId=%u, devId=%u, qos=%" PRIu64, userDeviceId, devId, tsdQos);
    qos = static_cast<uint16_t>(tsdQos);
    return RT_ERROR_NONE;
}

#if (!defined CFG_DEV_PLATFORM_PC)
static void PrintfTsdError(const uint32_t devId, const TDT_StatusType tdtStatus)
{
    switch (tdtStatus) {
        case TSD_SUBPROCESS_NUM_EXCEED_THE_LIMIT: {
            RT_LOG_OUTER_MSG(
                RT_TSD_SUBPROCESS_NUM_EXCEED_THE_LIMIT_ERROR,
                "TsdOpen failed:The number of started NN processes exceeds the limit.");
            break;
        }
        case TSD_SUBPROCESS_BINARY_FILE_DAMAGED: {
            RT_LOG_OUTER_MSG(
                RT_TSD_SUBPROCESS_BINARY_FILE_DAMAGED,
                "TsdOpen failed:The binary file of the NN process is damaged or the file permissions are incorrect.");
            break;
        }
        case TSD_DEVICE_DISCONNECTED: {
            RT_LOG_OUTER_MSG(RT_TSD_DEVICE_DISCONNECTED, "TsdOpen failed:Device is disconnected.");
            break;
        }
        case TSD_DRV_HDC_SEND_FILE_FAILED: {
            RT_LOG_OUTER_MSG(RT_TSD_DRV_HDC_SEND_FILE_FAILED_ERROR, "TsdOpen failed:Failed to verify OPP package.");
            break;
        }
        case TSD_ADD_AICPUSD_TO_CGROUP_FAILED: {
            RT_LOG_OUTER_MSG(
                RT_TSD_ADD_AICPUSD_TO_CGROUP_FAILED,
                "TsdOpen failed:Failed to add the AI CPU scheduler to the Cgroup.");
            break;
        }
        default: {
            RT_LOG_CALL_MSG(ERR_MODULE_AICPU, "TsdOpen failed. devId=%u, tdt error=%u.", devId, tdtStatus);
            break;
        }
    }
    return;
}
#endif

// runtime on host,  whether to start aicpu depends on envFlags
// runtime on device, always start aicpu
rtError_t Runtime::startAicpuExecutor(const uint32_t devId, const uint32_t tsId)
{
    return StartAicpuExecutorTracked(devId, tsId, nullptr);
}

rtError_t Runtime::StartAicpuExecutorTracked(
    const uint32_t devId, const uint32_t tsId, bool* aicpuExecutorStarted) const
{
    rtError_t error = RT_ERROR_NONE;
    if (aicpuExecutorStarted != nullptr) {
        *aicpuExecutorStarted = false;
    }
    if ((tsId == RT_TSV_ID)) {
        return error;
    }

    if ((tsdOpen_ == nullptr) && (tsdOpenEx_ == nullptr)) {
        RT_LOG(RT_LOG_INFO, "no TsdOpen");
        return error;
    }

    RT_LOG(RT_LOG_INFO, "TsdOpen devId=%u", devId);
    const uint32_t envFlags = ThreadLocalContainer::GetEnvFlags();
    if ((envFlags & API_ENV_FLAGS_NO_TSD) != 0U) {
        RT_LOG(RT_LOG_INFO, "don't need TsdClient open, devId=%u", devId);
        return error;
    }

#if (!defined CFG_DEV_PLATFORM_PC)
    TDT_StatusType tdtStatus;
    uint32_t userDevId = 0U;
    error = GetUserDevIdByDeviceId(devId, &userDevId, true);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get userDeviceId failed. error=%#x, devId=%u.", error, devId);
    if (tsdOpenEx_ != nullptr) {
        tdtStatus = tsdOpenEx_(userDevId, 0U, 0);
    } else if (tsdOpen_ != nullptr) {
        tdtStatus = tsdOpen_(userDevId, 0U);
    } else {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "TsdOpen func is null.");
        return RT_ERROR_DRV_SYM_TSD;
    }
    RT_LOG(RT_LOG_INFO, "userDeviceId=%u, devId=%u, tsdOpen ret=%u", userDevId, devId, tdtStatus);

    /* call tsdOpen will not take effect. Should call openAiCpuSd in aicpu related procedure. */
    if ((IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DEVICE_AICPUSD_LAZY_START)) &&
        (tdtStatus == TSD_OPEN_NOT_SUPPORT_FOR_MDC)) {
        RT_LOG(RT_LOG_INFO, "TsdOpen success, will open ai cpu sd in later procedure, devId=%u", devId);
        return RT_ERROR_NONE;
    }

    if (tdtStatus != TSD_OK) {
        PrintfTsdError(devId, tdtStatus);
        return RT_ERROR_DRV_OPEN_TSD;
    }
    if (aicpuExecutorStarted != nullptr) {
        *aicpuExecutorStarted = true;
    }
    RT_LOG(RT_LOG_INFO, "TsdOpen success, devId=%u, ret=%u", devId, error);
#endif
    return error;
}

rtError_t Runtime::OpenNetService(const rtNetServiceOpenArgs* args) const
{
    rtError_t error = RT_ERROR_NONE;
    COND_RETURN_AND_MSG_OUTER(
        tsdOpenNetService_ == nullptr, RT_ERROR_DRV_TSD_ERR, ErrorCode::EE1015, "Starting the HCCP process",
        "Symbol TsdOpenNetService not found in libtsdclient.so.");
    Context* ctx = CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(ctx, RT_ERROR_CONTEXT_NULL);
    uint32_t userDeviceId = 0U;
    error = GetUserDevIdByDeviceId(ctx->Device_()->Id_(), &userDeviceId, true);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get userDeviceId failed. error=%#x, devId=%u.", static_cast<uint32_t>(error),
        ctx->Device_()->Id_());
    const TDT_StatusType tdtStatus = tsdOpenNetService_(userDeviceId, RtPtrToPtr<const NetServiceOpenArgs*>(args));
    if (tdtStatus != TSD_OK) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Open NetService failed, devId=%u, tdt error=%u.", userDeviceId, tdtStatus);
        return RT_ERROR_DRV_OPEN_TSD;
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::CloseNetService() const
{
    rtError_t error = RT_ERROR_NONE;
    COND_RETURN_AND_MSG_OUTER(
        tsdCloseNetService_ == nullptr, RT_ERROR_DRV_TSD_ERR, ErrorCode::EE1015, "Stopping the HCCP process",
        "Symbol TsdCloseNetService not found in libtsdclient.so.");
    Context* ctx = CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(ctx, RT_ERROR_CONTEXT_NULL);
    uint32_t userDeviceId = 0U;
    error = GetUserDevIdByDeviceId(ctx->Device_()->Id_(), &userDeviceId, true);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get userDeviceId failed. error=%#x, devId=%u.", static_cast<uint32_t>(error),
        ctx->Device_()->Id_());
    const TDT_StatusType tdtStatus = tsdCloseNetService_(userDeviceId);
    if (tdtStatus != TSD_OK) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Close AI CPU service failed, devId=%u, tdt error=%u.", userDeviceId, tdtStatus);
        return RT_ERROR_DRV_CLOSE_TSD;
    }

    return RT_ERROR_NONE;
}

rtError_t Runtime::StartAicpuSd(Device* const device) const
{
    rtError_t error = InitDrvEventThread(device->Id_());
    const bool isEventThreadNotSupport = (error == RT_ERROR_FEATURE_NOT_SUPPORT) || (error == RT_ERROR_DRV_NOT_SUPPORT);
    COND_PROC_RETURN_AND_MSG_OUTER(
        isEventThreadNotSupport, error, ErrorCode::EE1016,
        RT_LOG(
            RT_LOG_ERROR, "Init drv event thread failed, error=%#x, devId=%u.", static_cast<uint32_t>(error),
            device->Id_()),
        "Starting the AI CPU service", "The driver does not support initializing the event thread");
    ERROR_RETURN(
        error, "Init drv event thread failed, error=%#x, devId=%u.", static_cast<uint32_t>(error), device->Id_());
#if (!defined CFG_DEV_PLATFORM_PC)
    RT_LOG(
        RT_LOG_DEBUG, "OpenAicpuSd, devId=%u, chipType=%d, isAicpuSchStart=%u", device->Id_(), chipType_,
        device->IsAiCpuSdStarted());

    if ((!device->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_AICPUSD_LAZY_START)) ||
        (device->IsAiCpuSdStarted())) {
        return RT_ERROR_NONE;
    }

    const uint32_t envFlags = ThreadLocalContainer::GetEnvFlags();
    if ((envFlags & API_ENV_FLAGS_NO_TSD) != 0U) {
        RT_LOG(RT_LOG_INFO, "don't need OpenAicpuSd, devId=%u", device->Id_());
        return RT_ERROR_NONE;
    }

    SpinLock* const aicpuSchSdLock = device->GetAiCpuSdLock();
    aicpuSchSdLock->Lock();
    if (device->IsAiCpuSdStarted()) {
        aicpuSchSdLock->Unlock();
        return RT_ERROR_NONE;
    }

    COND_PROC_RETURN_AND_MSG_OUTER(
        tsdOpenAicpuSd_ == nullptr, RT_ERROR_DRV_SYM_TSD, ErrorCode::EE1015, aicpuSchSdLock->Unlock(),
        "Starting the AI CPU service", "Symbol TsdOpenAicpuSd not found in libtsdclient.so.");

    uint32_t userDeviceId;
    error = GetUserDevIdByDeviceId(device->Id_(), &userDeviceId, true);
    if (error != RT_ERROR_NONE) {
        aicpuSchSdLock->Unlock();
        RT_LOG(RT_LOG_ERROR, "Get userDeviceId failed. error=%#x, devId=%u.", error, device->Id_());
        return error;
    }
    const TDT_StatusType tdtStatus = tsdOpenAicpuSd_(userDeviceId);
    if (tdtStatus != TSD_OK) {
        aicpuSchSdLock->Unlock();
        PrintfTsdError(device->Id_(), tdtStatus);
        return RT_ERROR_DRV_OPEN_AICPU;
    }
    RT_LOG(RT_LOG_INFO, "TsdOpenAicpuSd success, userDeviceId=%u, devId=%u", userDeviceId, device->Id_());
    device->SetIsAiCpuSdStarted(true);
    aicpuSchSdLock->Unlock();
#endif
    return RT_ERROR_NONE;
}

rtError_t Runtime::StopAicpuExecutor(const uint32_t devId, const uint32_t tsId, const bool isQuickClose) const
{
    const rtError_t error = RT_ERROR_NONE;
    if ((tsId == RT_TSV_ID)) {
        return error;
    }

    if ((tsdClose_ == nullptr) && (tsdCloseEx_ == nullptr)) {
        RT_LOG(RT_LOG_INFO, "no TsdClose");
        return error;
    }

    RT_LOG(RT_LOG_DEBUG, "TsdClose devId=%u", devId);
    const uint32_t envFlags = ThreadLocalContainer::GetEnvFlags();
    if ((envFlags & API_ENV_FLAGS_NO_TSD) != 0U) {
        RT_LOG(RT_LOG_INFO, "don't need TsdClient close, devId=%u", devId);
        return error;
    }
#if (!defined CFG_DEV_PLATFORM_PC)
    if (tsdClose_ == nullptr) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "TsdClose is null.");
        return RT_ERROR_DRV_SYM_TSD;
    }
    uint32_t userDeviceId;
    const rtError_t err = GetUserDevIdByDeviceId(devId, &userDeviceId, true);
    COND_RETURN_ERROR_MSG_INNER(
        err != RT_ERROR_NONE, err, "Get userDeviceId failed. error=%#x, devId=%u.", static_cast<uint32_t>(err), devId);
    TDT_StatusType tdtStatus;
    if (isQuickClose && tsdCloseEx_ != nullptr) {
        RT_LOG(RT_LOG_INFO, "tsdCloseEx_ start, userDeviceId=%u, devId=%u", userDeviceId, devId);
        tdtStatus = tsdCloseEx_(userDeviceId, TSD_CLOSE_EX_FLAG_QUICK_CLOSE);
    } else {
        tdtStatus = tsdClose_(userDeviceId);
    }

    if (tdtStatus != TSD_OK) {
        RT_LOG_CALL_MSG(ERR_MODULE_AICPU, "TsdClose failed. devId=%u, tdt error=%u.", devId, tdtStatus);
        return RT_ERROR_DRV_CLOSE_TSD;
    }
    RT_LOG(RT_LOG_INFO, "TsdClose success, userDeviceId=%u, devId=%u, tdt status=%d", userDeviceId, devId, error);
#else
    UNUSED(isQuickClose);
#endif
    return error;
}

rtError_t Runtime::InitAicpuQS(const uint32_t devId, const char_t* const grpName) const
{
    rtInitFlowGwInfo_t info = {};
    info.groupName = grpName;
    return InitAicpuFlowGw(devId, &info);
}

rtError_t Runtime::InitAicpuFlowGw(const uint32_t devId, const rtInitFlowGwInfo_t* const initInfo) const
{
    if (devId == STUB_DEVICE_ID) {
        return RT_ERROR_NONE;
    }

    RT_LOG(RT_LOG_DEBUG, "TsdInitFlowGw drv devId=%u", devId);
    const uint32_t envFlags = ThreadLocalContainer::GetEnvFlags();
    if ((envFlags & API_ENV_FLAGS_NO_TSD) != 0U) {
        RT_LOG(RT_LOG_INFO, "don't need tsdInitQs, devId=%u", devId);
        return RT_ERROR_NONE;
    }

    if (!isHaveDevice_) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1005, "initializing the Flow Gateway");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    InitFlowGwInfo info = {};
    if (initInfo != nullptr) {
        info = {initInfo->groupName, initInfo->schedPolicy, initInfo->reschedInterval, {}};
    }
#if (!defined CFG_DEV_PLATFORM_PC)
    if (tsdInitFlowGw_ == nullptr) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1015, "Initializing the Flow Gateway", "The TsdInitFlowGw symbol is unavailable.");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    uint32_t userDeviceId;
    const rtError_t error = GetUserDevIdByDeviceId(devId, &userDeviceId, true);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get userDeviceId failed. error=%#x, devId=%u.", static_cast<uint32_t>(error),
        devId);
    const TDT_StatusType tdtStatus = tsdInitFlowGw_(userDeviceId, &info);
    if (tdtStatus != TSD_OK) {
        RT_LOG_CALL_MSG(ERR_MODULE_AICPU, "tsdInitFlowGw failed. drv devId=%u, tdt error=%u.", devId, tdtStatus);
        return RT_ERROR_DRV_CLOSE_TSD;
    }
    RT_LOG(
        RT_LOG_INFO, "tsdInitFlowGw success, userDeviceId=%u, drv devId=%u, tdt status=%u", userDeviceId, devId,
        tdtStatus);
#endif
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetHdcConctStatus(const uint32_t devId, int32_t& hdcSessStat)
{
#if (!defined CFG_DEV_PLATFORM_PC)
    if (tsdGetHdcConctStatus_ == nullptr) {
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    uint32_t userDeviceId;
    const rtError_t error = GetUserDevIdByDeviceId(devId, &userDeviceId, true, false, true);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get userDeviceId failed. error=%#x, devId=%u.", static_cast<uint32_t>(error),
        devId);
    const TDT_StatusType tdtStatus = tsdGetHdcConctStatus_(userDeviceId, &hdcSessStat);
    if (tdtStatus != TSD_OK) {
        RT_LOG_INNER_MSG(
            RT_LOG_WARNING, "Get Hdc Connection Status failed. userDeviceId=%u, devId=%u, tdt status=%u.", userDeviceId,
            devId, tdtStatus);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    return RT_ERROR_NONE;
#else
    UNUSED(devId);
    UNUSED(hdcSessStat);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
#endif
}

// isStart : 0:stop aicpu profiling 1:start aicpu profiling
rtError_t Runtime::HandleAiCpuProfiling(
    const uint64_t profConfig, const uint32_t devId, const bool isStart, const uint64_t profSwitchHi) const
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t profSwitch = 0U;
    RT_LOG(
        RT_LOG_INFO,
        "Handle aicpu profiling, profConfig=%#" PRIx64 ", profSwitchHi=%#" PRIx64 ", devId=%u, isHaveDevice=%d, "
        "isStart=%d(0:close, 1:open)",
        profConfig, profSwitchHi, devId, isHaveDevice_, isStart);
    if (!isHaveDevice_) {
        return error;
    }
    if (isStart) {
        profSwitch |= (1U << static_cast<uint32_t>(PROFILING_FEATURE_SWITCH));
    }
    if ((profConfig & PROF_AICPU_TRACE_MASK) != 0UL) {
        profSwitch |= (1U << static_cast<uint32_t>(PROFILING_FEATURE_KERNEL_MODE));
    }
    if ((profConfig & PROF_AICPU_MODEL_MASK) != 0UL) {
        profSwitch |= (1U << static_cast<uint32_t>(PROFILING_FEATURE_MODEL_MODE));
    }
    if ((profConfig & PROF_TASK_TIME_MASK) != 0UL) {
        profSwitch |= (1U << static_cast<uint32_t>(PROFILING_FEATURE_TIME));
    }
    if ((profConfig & PROF_TASK_TIME_L1_MASK) != 0UL) {
        profSwitch |= (1U << static_cast<uint32_t>(PROFILING_FEATURE_TIME_L1));
    }
    if ((profConfig & PROF_TASK_TIME_L2_MASK) != 0UL) {
        profSwitch |= (1U << static_cast<uint32_t>(PROFILING_FEATURE_TIME_L2));
    }
    if ((profConfig & PROF_TASK_TIME_L3_MASK) != 0UL) {
        profSwitch |= (1U << static_cast<uint32_t>(PROFILING_FEATURE_TIME_L3));
    }
    profSwitch |= static_cast<uint32_t>(
        (profSwitchHi >> 32ULL) & 0xFFFF0000ULL); // 32是因为profSwitch是uint32，且只需要profSwitchHi的高16位

    RT_LOG(RT_LOG_INFO, "Handle aicpu profiling, profSwitch=%#" PRIx64, profSwitch);
#if (!defined CFG_DEV_PLATFORM_PC)

    COND_RETURN_WARN(
        tsdHandleAicpuProfiling_ == nullptr, RT_ERROR_DRV_SYM_TSD,
        "handle is null, maybe cannot find symbol UpdateProfilingMode in libtsd_client.so.");

    uint32_t userDeviceId;
    const rtError_t err = GetUserDevIdByDeviceId(devId, &userDeviceId, true);
    COND_RETURN_ERROR_MSG_INNER(
        err != RT_ERROR_NONE, err, "Get userDeviceId failed. error=%#x, devId=%u.", static_cast<uint32_t>(err), devId);
    const TDT_StatusType tdtStatus = tsdHandleAicpuProfiling_(userDeviceId, profSwitch);
    if (tdtStatus != TSD_OK) {
        error = RT_ERROR_DRV_TSD_ERR;
        RT_LOG(RT_LOG_WARNING, "tsdHandleAicpuProfiling failed. devId=%u, tdt status=%u", devId, tdtStatus);
    }
    RT_LOG(
        RT_LOG_INFO, "tsdHandleAicpuProfiling success, userDeviceId=%u, devId=%u, tdt status=%u", userDeviceId, devId,
        tdtStatus);
#endif
    return error;
}

rtError_t Runtime::SetTsdProfCallback(const MsprofReporterCallback profReporterCallback) const
{
    UNUSED(profReporterCallback);

#if (!defined CFG_DEV_PLATFORM_PC)
    if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DEVICE_HAS_TS_DEAMON) &&
        (tsdSetProfCallback_ == nullptr)) {
        return RT_ERROR_NONE;
    }

    RT_LOG(RT_LOG_INFO, "set tsd prof callback");

    COND_RETURN_WARN(
        tsdSetProfCallback_ == nullptr, RT_ERROR_DRV_SYM_TSD,
        "handle is null, maybe no symbol TsdSetMsprofReporterCallback in libtsd_client.so.");

    const TDT_StatusType tdtStatus = tsdSetProfCallback_(profReporterCallback);
    if (tdtStatus != TSD_OK) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Set MsprofReporterCallback for tsdclient failed. tdt error=%u.", tdtStatus);
        return RT_ERROR_DRV_TSD_ERR;
    }
#endif
    return RT_ERROR_NONE;
}

rtError_t Runtime::LookupAddrByFun(const void* const stubFunc, Context* const ctx, void** const addr)
{
    uint64_t tmp_addr = 0U;
    Program* prog = nullptr;
    Module* programModule = nullptr;
    Runtime* const rt = Runtime::Instance();
    rtError_t error;
    const Kernel* const kernelObj = rt->kernelTable_.Lookup(stubFunc);
    if (unlikely(kernelObj == nullptr)) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Cannot find kernel, stubFunc=%p.", stubFunc);
        goto LOOKUP_ERROR;
    }

    prog = kernelObj->Program_();
    if (unlikely(prog == nullptr)) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Cannot find program for kernel, stubFunc=%p.", stubFunc);
        goto LOOKUP_ERROR;
    }

    programModule = ctx->GetModule(prog);
    if (unlikely(programModule == nullptr)) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Cannot find module for program=%p, stubFunc=%p.", prog, stubFunc);
        goto MODULE_ERROR;
    }

    prog->LoadDependencies(ctx);

    error = programModule->GetFunction(kernelObj, &tmp_addr);
    if (unlikely(error != RT_ERROR_NONE)) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Get function failed by kernel, stubFunc=%p, retCode=%#x.", stubFunc,
            static_cast<uint32_t>(error));
        goto MODULE_ERROR;
    }

    *addr = RtValueToPtr<void*>(tmp_addr);
    Runtime::Instance()->PutProgram(prog);
    return RT_ERROR_NONE;

MODULE_ERROR:
    Runtime::Instance()->PutProgram(prog);
LOOKUP_ERROR:
    return RT_ERROR_KERNEL_LOOKUP;
}

rtError_t Runtime::LookupAddrAndPrefCntWithHandle(
    const void* const handlePtr, const void* const kernelInfoExt, Context* const ctx, void** const addr,
    uint32_t* const prefetchCnt)
{
    UNUSED(handlePtr);
    Program* program = nullptr;
    Module* mdl = nullptr;

    const Kernel* fftsKernel = kernelTable_.KernelInfoExtLookup((const char_t*)kernelInfoExt);
    RT_LOG(RT_LOG_INFO, "Look up fftsKernel, kernelInfoExt=%s.", RtPtrToPtr<const char_t*>(kernelInfoExt));
    COND_RETURN_ERROR_MSG_INNER(fftsKernel == nullptr, RT_ERROR_KERNEL_LOOKUP, "Cannot find kernel.");

    program = fftsKernel->Program_();
    COND_RETURN_ERROR_MSG_INNER(program == nullptr, RT_ERROR_KERNEL_LOOKUP, "Cannot find program.");

    std::function<void()> programGuardFunc = [program, this]() { this->PutProgram(program); };
    ScopeGuard programGuard(programGuardFunc);
    mdl = ctx->GetModule(program);
    COND_RETURN_ERROR_MSG_INNER(mdl == nullptr, RT_ERROR_KERNEL_LOOKUP, "Cannot find module.");

    program->LoadDependencies(ctx);
    {
        uint64_t tmp_addr = 0U;
        rtError_t error = mdl->GetFunction(fftsKernel, &tmp_addr);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, RT_ERROR_KERNEL_LOOKUP, "Get function failed by kernel.");

        *addr = RtValueToPtr<void*>(tmp_addr);
        uint32_t cnt = 0U;
        error = mdl->GetPrefetchCnt(fftsKernel, cnt);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, RT_ERROR_KERNEL_LOOKUP, "Get prefetch cnt failed by kernel.");
        *prefetchCnt = cnt;
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::LookupAddrAndPrefCnt(
    const Kernel* const kernel, Context* const ctx, rtKernelDetailInfo_t* const kernelInfo)
{
    Program* prog = nullptr;
    Module* mdl = nullptr;

    prog = kernel->Program_();
    COND_RETURN_ERROR_MSG_INNER(prog == nullptr, RT_ERROR_KERNEL_LOOKUP, "Cannot find program.");

    std::function<void()> progGuardFunc = [prog, this]() { this->PutProgram(prog); };
    ScopeGuard progGuard(progGuardFunc);
    mdl = ctx->GetModule(prog);
    COND_RETURN_ERROR_MSG_INNER(mdl == nullptr, RT_ERROR_KERNEL_LOOKUP, "Cannot find module.");

    rtFunctionInfo_t* const functionInfo = kernelInfo->functionInfo;
    prog->LoadDependencies(ctx);
    {
        uint64_t tmpAddr1 = 0UL;
        uint64_t tmpAddr2 = 0UL;
        uint8_t functionNum = 1U;
        uint32_t cnt1 = 0U;
        uint32_t cnt2 = 0U;

        rtError_t error = mdl->GetFunction(kernel, &tmpAddr1, &tmpAddr2);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, RT_ERROR_KERNEL_LOOKUP, "Get function failed by kernel.");
        error = mdl->GetPrefetchCnt(kernel, cnt1, cnt2);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, RT_ERROR_KERNEL_LOOKUP, "Get prefetch cnt failed by kernel.");

        if (tmpAddr2 != 0UL) {
            functionNum = 2U;
        }
        kernelInfo->functionInfoNum = functionNum;
        functionInfo[0].pcAddr = RtValueToPtr<void*>(tmpAddr1);
        functionInfo[1].pcAddr = RtValueToPtr<void*>(tmpAddr2);
        functionInfo[0].prefetchCnt = cnt1;
        functionInfo[1].prefetchCnt = cnt2;
        functionInfo[0].mixType = kernel->GetMixType();
        functionInfo[1].mixType = kernel->GetMixType();

        const std::string kernelName = kernel->Name_();
        rtAddrKernelName_t mapInfo1 = {tmpAddr1, kernelName};
        rtAddrKernelName_t mapInfo2 = {tmpAddr2, kernelName};
        RT_LOG(RT_LOG_DEBUG, "tmpAddr1=%llu, tmpAddr2=%llu, kernel_name=%s", tmpAddr1, tmpAddr2, kernelName.c_str());
        (void)ctx->Device_()->AddAddrKernelNameMapTable(mapInfo1);
        (void)ctx->Device_()->AddAddrKernelNameMapTable(mapInfo2);
        (void)ctx->Device_()->AddAddrBinHandleMapTable(tmpAddr1, prog->GetInnerHandle());
        (void)ctx->Device_()->AddAddrBinHandleMapTable(tmpAddr2, prog->GetInnerHandle());
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::LookupAddrAndPrefCnt(
    const Kernel* const kernel, Context* const ctx, void** const addr, uint32_t* const prefetchCnt)
{
    Program* prog = nullptr;
    Module* mdl = nullptr;

    prog = kernel->Program_();
    COND_RETURN_ERROR_MSG_INNER(prog == nullptr, RT_ERROR_KERNEL_LOOKUP, "Cannot find program.");

    std::function<void()> progGuardFunc = [prog, this]() { this->PutProgram(prog); };
    ScopeGuard progGuard(progGuardFunc);
    mdl = ctx->GetModule(prog);
    COND_RETURN_ERROR_MSG_INNER(mdl == nullptr, RT_ERROR_KERNEL_LOOKUP, "Cannot find module.");

    prog->LoadDependencies(ctx);
    {
        uint64_t tmp_addr = 0U;
        rtError_t error = mdl->GetFunction(kernel, &tmp_addr);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, RT_ERROR_KERNEL_LOOKUP, "Get function failed by kernel.");

        *addr = RtValueToPtr<void*>(tmp_addr);
        uint32_t cnt = 0U;
        error = mdl->GetPrefetchCnt(kernel, cnt);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, RT_ERROR_KERNEL_LOOKUP, "Get prefetch cnt failed by kernel.");
        *prefetchCnt = cnt;
        const std::string kernelName = kernel->Name_();
        rtAddrKernelName_t mapInfo = {tmp_addr, kernelName};
        RT_LOG(RT_LOG_DEBUG, "tmp_addr=%llu, kernel_name=%s", tmp_addr, kernelName.c_str());
        (void)ctx->Device_()->AddAddrKernelNameMapTable(mapInfo);
        (void)ctx->Device_()->AddAddrBinHandleMapTable(tmp_addr, prog->GetInnerHandle());
    }
    return RT_ERROR_NONE;
}

RefObject<Context*>* Runtime::PrimaryContextRetain(const uint32_t devId)
{
    COND_RETURN_ERROR(
        devId >= RT_MAX_DEV_NUM, nullptr,
        "Primary context retain failed because value %u for parameter devId is invalid, valid range is [0, %u).", devId,
        RT_MAX_DEV_NUM);

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), nullptr,
        "Primary context retain failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);

    const bool sentinelMode = Runtime::Instance()->GetSentinelMode();
    if (sentinelMode) {
        RT_LOG(RT_LOG_EVENT, "sentinel mode or single f, set ts id[1]");
        InnerThreadLocalContainer::SetTsId(RT_TSV_ID);
    }

    for (uint32_t i = 0U; i < tsNum_; i++) {
        if ((sentinelMode) && (i == RT_TSC_ID)) {
            continue;
        }
        RefObject<Context*>& refObj = priCtxs_[devId][i];

        if (!refObj.IncRef()) {
            PrimaryContextInitInfo initInfo = PreparePrimaryContext(this, refObj, devId, i);
            if (initInfo.err == RT_ERROR_NONE) {
                initInfo.err = InitializePrimaryContext(initInfo);
            }
            if (initInfo.err != RT_ERROR_NONE) {
                RollbackPrimaryContextInit(this, refObj, initInfo);
                if (i == RT_TSV_ID) {
                    RestorePrimaryContextRef(priCtxs_[devId][RT_TSC_ID]);
                }
                RT_LOG(
                    RT_LOG_ERROR, "Primary context retain failed, devId=%u, ts_id=%u, retCode=%#x", devId, i,
                    static_cast<uint32_t>(initInfo.err));
                return nullptr;
            }

            if (!initInfo.reusedCtx) {
                ContextManage::InsertContext(initInfo.ctx);
            }
            refObj.SetVal(initInfo.ctx);
            refObj.SetPrimaryCtxCallBackFlag(false);
        }

        const uint64_t refObjValue = refObj.GetRef();
        RT_LOG(RT_LOG_DEBUG, "Context inc ref, devId=%u, ts_id=%u, count=%#llx", devId, i, refObjValue);
        Context* const ctx = refObj.GetVal();
        if (ctx != nullptr) {
            continue;
        }
        if (refObj.GetRef() != 0U && !refObj.DecRef()) {
            const bool resetRefSuccess = refObj.TrySetValAndResetRef(nullptr);
            if (!resetRefSuccess) {
                RT_LOG(RT_LOG_ERROR, "Primary context retain failed to reset ref, devId=%u, ts_id=%u.", devId, i);
            }
        }
        if (i == RT_TSV_ID) {
            RestorePrimaryContextRef(priCtxs_[devId][RT_TSC_ID]);
        }
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR,
            "Primary context retain failed because context is null, devId=%u, tsId=%u, refCount=%#" PRIx64 ".", devId,
            i, refObjValue);
        return nullptr;
    }

    MsProfNotifyWhenSetDevice(devId);

    if (InnerThreadLocalContainer::GetTsId() == RT_TSC_ID) {
        return &priCtxs_[devId][RT_TSC_ID];
    } else {
        return &priCtxs_[devId][RT_TSV_ID];
    }
}

rtError_t Runtime::GetPrimaryCtxState(const int32_t devId, uint32_t* flags, int32_t* active)
{
    *flags = 0U; // 0 means SCHED_AUTO;
    *active = 0;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (static_cast<uint32_t>(devId) >= RT_MAX_DEV_NUM || devId < 0), RT_ERROR_DEVICE_ID,
        "Obtaining the status of the default context", devId, RtFmtMsg("[0, %u)", RT_MAX_DEV_NUM));

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_DEVICE_ID,
        "GetPrimaryCtxState failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);

    for (uint32_t i = 0U; i < tsNum_; i++) {
        RefObject<Context*>& refObj = priCtxs_[devId][i];
        const uint64_t refCnt = refObj.GetRefCount();
        RT_LOG(RT_LOG_DEBUG, "Default ctx state, devId=%u, ts_id=%u, count=%#llx", devId, i, refCnt);
        if (refCnt > 0ULL) {
            *active = 1; // 1 means ctx is in use
            return RT_ERROR_NONE;
        }
    }
    return RT_ERROR_NONE;
}

void Runtime::PrimaryContextCallBack(const Context* const ctx, const uint32_t devId)
{
    if (!isExiting_) {
        StreamStateCallbackManager::Instance().Notify(ctx->Device_()->PrimaryStream_(), false);
        DeviceStateCallbackManager::Instance().Notify(devId, true, DEV_CB_POS_FRONT, RT_DEVICE_STATE_RESET_PRE);
    }
}

void Runtime::PrimaryContextCallBackAfterTeardown(const uint32_t devId) const
{
    if (!isExiting_) {
        DeviceStateCallbackManager::Instance().Notify(devId, false, DEV_CB_POS_BACK, RT_DEVICE_STATE_RESET_POST);
    }
}

bool Runtime::HasRuntimeExitHostState() const
{
    // A Runtime allocated only by ConstructRuntimeImpl may not call Init().
    // The members below are created during Init(), so their presence means the
    // destructor has host-side runtime state to detach/stop in process-exit mode.
    return (threadGuard_ != nullptr) || (programAllocator_ != nullptr) || (streamObserver_ != nullptr) ||
           (aicpuStreamIdBitmap_ != nullptr) || (cbSubscribe_ != nullptr) || (hbmRasThread_ != nullptr);
}

void Runtime::PrepareProcessExitNoThrow()
{
    if (apiImplSnapshot_ != nullptr) {
        apiImplSnapshot_->StopSnapshotService();
    }
    SetRuntimeExiting(true);
    isExiting_ = true;
    ResetPersistingL2CacheSizes();
    GlobalStateManager::GetInstance().ForceUnlocked();
    DestroyReportRasThread();
    (void)WaitMonitorExit();

    for (uint32_t devId = 0U; devId < RT_MAX_DEV_NUM; devId++) {
        for (uint32_t tsId = 0U; tsId < tsNum_; tsId++) {
            priCtxs_[devId][tsId].ResetVal();
        }
    }

    xpuCtxt_ = nullptr;
    xpuDevice_ = nullptr;

    if (programAllocator_ != nullptr) {
        for (uint32_t id = 0U; id < maxProgramNum_; id++) {
            if (!programAllocator_->CheckIdValid(id)) {
                continue;
            }

            RefObject<Program*>* const programItem = programAllocator_->GetDataToItem(id);
            if ((programItem != nullptr) && (programItem->GetVal(false) != nullptr)) {
                programItem->ResetVal();
            }
        }
    }

    for (auto& refObj : devices_) {
        for (uint32_t tsId = 0U; tsId < RT_MAX_TS_NUM; tsId++) {
            Device* const dev = refObj[tsId].GetVal(false);
            if (dev == nullptr) {
                continue;
            }
            dev->SetDeviceRelease();
            const rtError_t stopRet = dev->Stop();
            if (stopRet != RT_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_WARNING, "Runtime process exit stop device host threads failed, retCode=%#x.",
                    static_cast<uint32_t>(stopRet));
            }
            (void)SetWatchDogDevStatus(dev, RT_DEVICE_STATUS_NORMAL);
            refObj[tsId].ResetVal();
        }
    }

    InnerThreadLocalContainer::SetCurrentResLimitStream(nullptr);
    InnerThreadLocalContainer::SetCurRef(nullptr);
    InnerThreadLocalContainer::SetCurCtx(nullptr);
}

rtError_t Runtime::ExecutePrimaryTearDown(
    RefObject<Context*>& refObj, Context* const ctx, const uint32_t devId, const bool isForceReset, bool& earlyReturn)
{
    earlyReturn = false;
    if (unlikely(!ContextManage::CheckContextIsValid(ctx, ContextAccessMode::INTERNAL))) {
        refObj.SetPrimaryCtxCallBackFlag(false);
        earlyReturn = true;
        return RT_ERROR_CONTEXT_DEL;
    }
    rtError_t tearDownRet = RT_ERROR_NONE;
    {
        ctx->SetContextForceReset(isForceReset);
        if (!ctx->TearDownIsCanExecute()) {
            refObj.SetPrimaryCtxCallBackFlag(false);
            earlyReturn = true;
            return RT_ERROR_CONTEXT_DEL;
        }
        refObj.SetPrimaryCtxCallBackFlag(true);
        Context* const previousCtx = InnerThreadLocalContainer::GetCurCtx();
        const bool previousInternalAccess = InnerThreadLocalContainer::IsInternalContextAccess();
        Runtime::SetInternalThreadContext(ctx);
        const ScopeGuard internalCtxGuard([previousCtx, previousInternalAccess, ctx]() {
            InnerThreadLocalContainer::SetCurCtx((previousCtx == ctx) ? nullptr : previousCtx, previousInternalAccess);
        });
        PrimaryContextCallBack(ctx, devId);
        tearDownRet = ctx->TearDown();
        Stream* const ctrlSqStream = ctx->GetCtrlSQStream();
        if (ctrlSqStream != nullptr) {
            ctrlSqStream->SetContext(nullptr);
        }
        ctx->SetTearDownExecuteResult(
            (tearDownRet == RT_ERROR_NONE) ? TearDownStatus::TEARDOWN_SUCCESS : TearDownStatus::TEARDOWN_ERROR);
        if (tearDownRet == RT_ERROR_NONE) {
            ctx->ReleaseResourcesAfterTearDown();
            InnerThreadLocalContainer::SetCurRef(nullptr);
        }
    }
    return tearDownRet;
}

rtError_t Runtime::ReleasePrimaryContextSlot(
    const uint32_t devId, const uint32_t tsId, const bool isForceReset, const bool sentinelMode, bool& ret)
{
    RefObject<Context*>& refObj = priCtxs_[devId][tsId];
    if ((sentinelMode) && (tsId == RT_TSC_ID)) {
        return RT_ERROR_NONE;
    }
    Context* ctx = refObj.GetVal(false);
    PrimaryReleaseDecision decision = DecidePrimaryReleaseAction(refObj, ctx, isForceReset, tsId, ret);
    if (decision.action == PrimaryReleaseAction::SKIP_SLOT) {
        return RT_ERROR_NONE;
    }
    if (decision.action == PrimaryReleaseAction::RETURN_ERROR) {
        return RT_ERROR_CONTEXT_DEL;
    }
    decision.originForceReset = ctx->IsContextForceReset();
    bool earlyReturn = false;
    const rtError_t tearDownRet = ExecutePrimaryTearDown(refObj, ctx, devId, isForceReset, earlyReturn);
    if (earlyReturn) {
        return RollbackPrimaryTearDown(
            refObj, ctx, devId, tearDownRet, decision.retainRestoreCount, decision.originForceReset);
    }
    if (tearDownRet != RT_ERROR_NONE) {
        return RollbackPrimaryTearDown(
            refObj, ctx, devId, tearDownRet, decision.retainRestoreCount, decision.originForceReset);
    }
    PrimaryContextCallBackAfterTeardown(devId);
    refObj.SetPrimaryCtxCallBackFlag(false);
    const bool resetRefSuccess = refObj.TrySetValAndResetRef(ctx);
    COND_RETURN_ERROR_MSG_INNER(
        !resetRefSuccess, RT_ERROR_CONTEXT_DEL, "Primary context release failed to reset ref, devId=%u, ts_id=%u.",
        devId, tsId);
    return RT_ERROR_NONE;
}

rtError_t Runtime::PrimaryContextRelease(const uint32_t devId, const bool isForceReset)
{
    bool ret = false;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        devId >= RT_MAX_DEV_NUM, RT_ERROR_DEVICE_ID, "Releasing the main context of the device", devId,
        RtFmtMsg("[0, %u)", RT_MAX_DEV_NUM));
    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_CONTEXT_DEL,
        "PrimaryContextRelease failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);

    Device* const dev = GetDevice(devId, 0U);
    if (dev != nullptr) {
        dev->WaitForParsePrintf();
    }
    const bool sentinelMode = Runtime::Instance()->GetSentinelMode();
    for (uint32_t i = tsNum_; i > 0U; i--) {
        const uint32_t tsId = i - 1U;
        const rtError_t slotRet = ReleasePrimaryContextSlot(devId, tsId, isForceReset, sentinelMode, ret);
        if (slotRet != RT_ERROR_NONE) {
            return slotRet;
        }
    }
    return ret ? RT_ERROR_NONE : RT_ERROR_CONTEXT_DEL;
}

rtError_t Runtime::SetMsprofReporterCallback(MsprofReporterCallback callback)
{
    ProfCtrlCallbackManager::Instance().Notify(
        RT_PROF_CTRL_REPORTER, RtPtrToPtr<void*>(callback), sizeof(MsprofReporterCallback));

    ProfilingAgent::Instance().SetMsprofReporterCallback(callback);
    const Runtime* const rt = Runtime::Instance();
    return rt->SetTsdProfCallback(callback);
}

static void StartProfiler(const uint64_t profConfig, const uint32_t devId, Device* const dev)
{
    ProfStart(Runtime::Instance()->Profiler_(), profConfig, devId, dev);
    return;
}

static void StopProfiler(const uint64_t profConfig, const uint32_t devId, const Device* const dev)
{
    ProfStop(Runtime::Instance()->Profiler_(), profConfig, devId, dev);
    return;
}

void Runtime::OpenDeviceProfiling(const uint32_t devId, Device* const dev)
{
    rtError_t error = RT_ERROR_NONE;
    const uint32_t tsId = dev->DevGetTsId();

    profConfLock_.Lock();
    if (((devNeedSendProf_[devId][tsId] & PROF_AICPU_TRACE_MASK) != 0ULL)) {
        error = HandleAiCpuProfiling(devNeedSendProf_[devId][tsId], devId, true, devNeedSendProfSwitchHi_[devId][tsId]);
        if (error != RT_ERROR_NONE) {
            // allow aicpu profiling open failed, but set device normally
            RT_LOG(RT_LOG_WARNING, "HandleAiCpuProfiling failed, retCode=%#x, continue set device", error);
        } else {
            dev->SetDevProfStatus(PROF_AICPU_TRACE_MASK, true);
        }
    }

    if ((profiler_ != nullptr) && (devNeedSendProf_[devId][tsId] != 0ULL)) {
        StartProfiler(devNeedSendProf_[devId][tsId], devId, dev);
        dev->SetDevProfStatus(devNeedSendProf_[devId][tsId], true);
    }
    devNeedSendProf_[devId][tsId] = 0ULL;
    devNeedSendProfSwitchHi_[devId][tsId] = 0ULL;

    profConfLock_.Unlock();
}

void Runtime::NotifyProcWhenNewDevice(const uint32_t devId)
{
    const rtError_t error = SetMsprofReporterCallback(&MsprofReportData);
    if (error != MSPROF_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "SetMsprofReporterCallback Failed. ret= %d", error);
    }
    DeviceStateCallbackManager::Instance().ProfNotify(devId, true);
    return;
}

void Runtime::NotifyProcWhenReleaseDevice(const uint32_t devId) const
{
    DeviceStateCallbackManager::Instance().ProfNotify(devId, false);
    return;
}

void Runtime::MsProfNotifyWhenSetDevice(const uint32_t devId) const
{
    const auto profRet = MsprofNotifySetDevice(0, devId, true);
    if (profRet != MSPROF_ERROR_NONE) {
        RT_LOG(RT_LOG_WARNING, "MsprofNotifySetDevice failed, devId=%u, ret=%u", devId, profRet);
    }

    RT_LOG(RT_LOG_INFO, "MsprofNotifySetDevice success, devId=%u", devId);
    return;
}

void Runtime::InitAtrace(Device* dev, TraHandle& curAtraceHandle) const
{
    if (dev != nullptr && AtraceCreate != nullptr) {
        std::string curAtraceName =
            "RUNTIME_ATRACE_DEV" + std::to_string(dev->Id_()) + "_TS" + std::to_string(dev->DevGetTsId());
        curAtraceHandle = AtraceCreate(TracerType::TRACER_TYPE_SCHEDULE, curAtraceName.c_str());
        const TraEventHandle evHandle = AtraceEventCreate(curAtraceName.c_str());
        dev->SetAtraceEventHandle(evHandle);
        TraceEventAttr attr = {};
        attr.limitedNum = 1U;
        TraStatus ret = AtraceEventSetAttr(evHandle, &attr);
        if (ret != TRACE_SUCCESS) {
            RT_LOG(RT_LOG_WARNING, "Atrace event set attr failed , ret=%d", ret);
        } else {
            ret = AtraceEventBindTrace(evHandle, curAtraceHandle);
            if (ret != TRACE_SUCCESS) {
                RT_LOG(RT_LOG_WARNING, "Atrace event bind trace failed , ret=%d", ret);
            }
        }
    }
}

rtError_t Runtime::InitOpExecTimeout(const Device* dev)
{
    if (timeoutConfig_.isInit) {
        return RT_ERROR_NONE;
    }

    const bool isSupportScaleMdy =
        dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_EXEC_TIMEOUT_SCALE_MODIFY);
    const bool isSupportOpTimeoutMs = dev->CheckFeatureSupport(TS_FEATURE_OP_EXEC_TIMEOUT_MS);
    std::lock_guard<std::mutex> lock(timeoutConfig_.mtx);
    if (timeoutConfig_.isInit) {
        return RT_ERROR_NONE;
    }

    if ((!isSupportScaleMdy) || (!isSupportOpTimeoutMs)) {
        timeoutConfig_.interval = GetKernelCreditScaleUS();
        timeoutConfig_.isInit = true;
        RT_LOG(RT_LOG_INFO, "Operation execution timeout in milliseconds is not supported.");
        return RT_ERROR_NONE;
    }

    Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
    COND_RETURN_ERROR_MSG_INNER(curDrv == nullptr, RT_ERROR_DRV_NULL, "Get npu driver failed.");
    uint64_t timeoutInterval = 0ULL;
    const rtError_t error = curDrv->QueryOpExecTimeoutInterval(dev->Id_(), dev->DevGetTsId(), timeoutInterval);
    ERROR_RETURN(
        error, "Query op execute timeout failed, devId=%u, tsId=%u, retCode=%#x.", dev->Id_(), dev->DevGetTsId(),
        static_cast<uint32_t>(error));

    timeoutConfig_.interval = static_cast<float64_t>(timeoutInterval) / RT_TIMEOUT_US_TO_NS;
    timeoutConfig_.isOpTimeoutMs = (timeoutConfig_.interval < RT_STARS_OP_TIMEOUT_THRESHOLD &&
                                    timeoutConfig_.interval > RT_STARS_TASK_KERNEL_CREDIT_SCALE_MIN) ?
                                       true :
                                       false;
    timeoutConfig_.isInit = true;
    RT_LOG(
        RT_LOG_INFO, "devId=%u, tsId=%u, op execute timeout interval=%" PRIu64 "ns, isOpTimeoutMs=%d.", dev->Id_(),
        dev->DevGetTsId(), timeoutInterval, timeoutConfig_.isOpTimeoutMs);
    return RT_ERROR_NONE;
}

rtError_t Runtime::SetSuspendConfig(const uint32_t deviceId, const rtDeviceSuspendConfig& config)
{
    if (deviceId >= RT_MAX_DEV_NUM) {
        RT_LOG(RT_LOG_ERROR, "Failed to set suspend config, invalid device_id(%u).", deviceId);
        return RT_ERROR_DEVICE_ID;
    }
    RefObject<Device*>& refObj = devices_[deviceId][RT_TSC_ID];
    while (!refObj.IsValIdle()) {
        std::this_thread::yield();
    }
    const ScopeGuard unlock([&refObj]() { refObj.ChangeValStatus(refObj.STATUS_IDLE); });
    Device* device = refObj.GetVal(false);
    if (device != nullptr) {
        COND_RETURN_AND_MSG_OUTER(
            config.mode != RT_DEVICE_SUSPEND_MODE_DISABLE, RT_ERROR_INVALID_VALUE, ErrorCode::EE1018,
            "Configuring device execution suspension and resumption",
            RtFmtMsg(
                "Device-level execution suspension and resumption cannot be enabled or reconfigured "
                "while device (device_id=%u) is open. "
                "Close the device before changing the suspend/resume configuration",
                deviceId));
        COND_RETURN_AND_MSG_OUTER(
            suspendConfigs_[deviceId].mode == RT_DEVICE_SUSPEND_MODE_DISABLE, RT_ERROR_INVALID_VALUE, ErrorCode::EE1016,
            "Configuring device execution suspension and resumption",
            RtFmtMsg(
                "Execution suspension and resumption are disabled for device (device_id=%u). "
                "Close the device before changing the suspend/resume configuration",
                deviceId));
        DeviceSchedGate* gate = device->GetSchedGate();
        if (gate != nullptr) {
            // Open the gate before disabling control so existing waits can still complete.
            const rtError_t error = gate->Resume();
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
            gate->DisableInsertion();
        }
    }
    const uint32_t taskInterval = (config.taskInterval == 0U) ? 8U : config.taskInterval;
    suspendConfigs_[deviceId].mode = config.mode;
    suspendConfigs_[deviceId].taskInterval = (config.mode == RT_DEVICE_SUSPEND_MODE_DISABLE) ? 0U : taskInterval;
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetSuspendConfig(const uint32_t deviceId, rtDeviceSuspendConfig* const config)
{
    if (deviceId >= RT_MAX_DEV_NUM) {
        RT_LOG(RT_LOG_ERROR, "Failed to get suspend config, invalid device_id(%u).", deviceId);
        return RT_ERROR_DEVICE_ID;
    }
    COND_RETURN_ERROR(
        config == nullptr, RT_ERROR_INVALID_VALUE,
        "Failed to query the device suspend/resume configuration: internal config pointer is null.");
    RefObject<Device*>& refObj = devices_[deviceId][RT_TSC_ID];
    while (!refObj.IsValIdle()) {
        std::this_thread::yield();
    }
    *config = suspendConfigs_[deviceId];
    refObj.ChangeValStatus(refObj.STATUS_IDLE);
    return RT_ERROR_NONE;
}

rtError_t Runtime::ControlSchedGate(const uint32_t deviceId, const bool resume)
{
    if (deviceId >= RT_MAX_DEV_NUM) {
        return RT_ERROR_DEVICE_ID;
    }
    RefObject<Device*>& refObj = devices_[deviceId][RT_TSC_ID];
    while (!refObj.IsValIdle()) {
        std::this_thread::yield();
    }
    const ScopeGuard unlock([&refObj]() { refObj.ChangeValStatus(refObj.STATUS_IDLE); });
    Device* device = refObj.GetVal(false);
    const char_t* const funcDesc = resume ? "Resuming device execution" : "Suspending device execution";
    const char_t* const actionDesc = resume ? "resuming" : "suspending";
    COND_PROC_RETURN_AND_MSG_OUTER(
        device == nullptr, RT_ERROR_DEVICE_NULL, ErrorCode::EE1018,
        RT_LOG(RT_LOG_ERROR, "%s failed: device (device_id=%u) is not open.", funcDesc, deviceId), funcDesc,
        RtFmtMsg(
            "Device (device_id=%u) is not open. Configure device execution suspension and resumption before "
            "opening the device, then open it before %s execution",
            deviceId, actionDesc));
    DeviceSchedGate* gate = device->GetSchedGate();
    COND_RETURN_AND_MSG_OUTER(
        (gate == nullptr) || (suspendConfigs_[deviceId].mode == RT_DEVICE_SUSPEND_MODE_DISABLE), RT_ERROR_INVALID_VALUE,
        ErrorCode::EE1016, funcDesc,
        RtFmtMsg(
            "Execution suspension and resumption are not enabled for device (device_id=%u). "
            "Close the device, enable device-level execution suspension and resumption, and reopen the device",
            deviceId));
    return resume ? gate->Resume() : gate->Suspend();
}

Device* Runtime::DeviceRetain(const uint32_t devId, const uint32_t tsId)
{
    Device* dev = nullptr;
    rtError_t error = RT_ERROR_NONE;
    COND_RETURN_ERROR_MSG_INNER(
        devId > RT_MAX_DEV_NUM, nullptr, "Device retain failed, devId=%u, valid range is [0,%u].", devId,
        RT_MAX_DEV_NUM);
    COND_RETURN_ERROR_MSG_INNER(
        tsId > RT_MAX_TS_ID, nullptr, "Device retain failed, tsId=%u, valid range is [0,%u].", tsId, RT_MAX_TS_ID);
    RefObject<Device*>& refObj = devices_[devId][tsId];
    while (!refObj.IsValIdle()) {
        // wait idle
    }
    refObj.ChangeValStatus(refObj.STATUS_BUSY);
    if (!refObj.IncRef()) {
        do {
            TraHandle curAtraceHandle = -1;
            rtError_t errorTrace = RT_ERROR_NONE;
            bool aicpuExecutorStarted = false;
            DevDynInfoProcFunc devInfoProcFunc{};
            error = PrepareDeviceRetain(devId, tsId, errorTrace, aicpuExecutorStarted);
            ERROR_GOTO(error, DEV_ROLLBACK, "Start AI CPU executor failed, retCode=%#x, devId=%u.", error, devId);

            dev = static_cast<Device*>(new (std::nothrow) RawDevice(devId));
            COND_GOTO_MSG_OUTER(
                dev == nullptr, DEV_ROLLBACK, error, RT_ERROR_DEVICE_NEW, ErrorCode::EE1013, sizeof(RawDevice), "new");
            if (errorTrace == RT_ERROR_NONE) {
                dev->SetTsLogToHostFlag(RUNTIME_BUILD_VERSION);
            }

            RT_LOG(
                RT_LOG_INFO, "Successfully allocated the device, devId=%u, rawDevSize=%zu (bytes), ts_id=%u", devId,
                sizeof(RawDevice), tsId);
            error = dev->DevSetTsId(tsId);
            ERROR_GOTO(error, DEV_ROLLBACK, "Failed to set ts id.");

            error = dev->Init();
            if (GetIsUserSetSocVersion() &&
                (GlobalContainer::GetSocVersion() != GlobalContainer::GetHardwareSocVersion())) {
                std::string inputSocVersion = GlobalContainer::GetUserSocVersion();
                ERROR_GOTO_MSG_INNER(
                    RT_ERRORCODE_BASE, DEV_ROLLBACK,
                    "The soc version=%s has been set,"
                    " device cannot be created on real soc version=%s, the current input soc version does not match "
                    "the NPU type.",
                    GlobalContainer::GetSocVersion().c_str(), GlobalContainer::GetHardwareSocVersion().c_str());
            }

            ERROR_GOTO(error, DEV_ROLLBACK, "Failed to init device.");

            (void)DeviceAddObserver(dev);

            error = dev->Start();
            ERROR_GOTO(error, DEV_ROLLBACK, "Failed to start device.");

            if ((GET_DEV_INFO_PROC_FUNC(dev->GetChipType(), devInfoProcFunc) == RT_ERROR_NONE) &&
                (devInfoProcFunc.ccProcFunc.devResourceInit != nullptr)) {
                error = devInfoProcFunc.ccProcFunc.devResourceInit(dev);
                if (error != RT_ERROR_NONE) {
                    // Cache the release callback for device rollback.
                    dev->InitDevInfoProcFuncCache();
                    dev->SetDeviceRelease();
                    (void)dev->Stop();
                    ERROR_GOTO(
                        error, DEV_ROLLBACK, "Failed to initialize CC device resource, device_id=%u, retCode=%#x.",
                        devId, static_cast<uint32_t>(error));
                }
            }
            dev->InitDevInfoProcFuncCache();

            if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DFX_ATRACE)) {
                InitAtrace(dev, curAtraceHandle);
            }
            if (curAtraceHandle < 0) {
                RT_LOG(RT_LOG_WARNING, "Can't create Atrace instance.");
            }
            dev->SetAtraceHandle(curAtraceHandle);

            if ((tsId == RT_TSC_ID) && (suspendConfigs_[devId].mode == RT_DEVICE_SUSPEND_MODE_DEVICE)) {
                error = dev->SetupSchedGate(suspendConfigs_[devId].taskInterval);
                if (error != RT_ERROR_NONE) {
                    // Start succeeded; stop task callbacks before rollback destroys the gate and its event.
                    dev->SetDeviceRelease();
                    (void)dev->Stop();
                }
                ERROR_GOTO(error, DEV_ROLLBACK, "Failed to initialize scheduling gate, device_id=%u.", devId);
            }
            refObj.SetVal(dev);
            NotifyProcWhenNewDevice(devId);
            OpenDeviceProfiling(devId, dev);
            break;

        DEV_ROLLBACK:
            RollbackFailedDeviceRetain(refObj, dev, devId, tsId, aicpuExecutorStarted);
        } while (false);
    }

    dev = refObj.GetVal();
    NULL_PTR_GOTO_MSG_INNER(dev, DEV_DEC, error, RT_ERROR_DEVICE_NULL);
    refObj.ChangeValStatus(refObj.STATUS_IDLE);

    return dev;

DEV_DEC:
    if (!refObj.DecRef()) {
        refObj.ResetVal();
    }
    refObj.ChangeValStatus(refObj.STATUS_IDLE);
    return nullptr;
}

rtError_t Runtime::PrepareDeviceRetain(
    const uint32_t devId, const uint32_t tsId, rtError_t& errorTrace, bool& aicpuExecutorStarted) const
{
    if (DlogReportStart != nullptr) {
        RT_LOG(RT_LOG_INFO, "[dlog api] DlogReportStart exists.");
        const rtError_t error = DlogReportStart(static_cast<int32_t>(devId), LOG_SAVE_MODE_DEF_RUN);
        COND_LOG_WARN(error != RT_ERROR_NONE, "call DlogReportStart api failed, retCode=%#x devId=%u.", error, devId);
    }
    errorTrace = RT_ERROR_NONE;
    if (AtraceReportStart != nullptr) {
        RT_LOG(RT_LOG_INFO, "[dlog api] AtraceReportStart exists.");
        errorTrace = AtraceReportStart(static_cast<int32_t>(devId));
        COND_LOG_WARN(
            errorTrace != RT_ERROR_NONE, "call AtraceReportStart api failed, retCode=%#x devId=%u.", errorTrace, devId);
    }
    DeviceStateCallbackManager::Instance().Notify(devId, false, DEV_CB_POS_FRONT, RT_DEVICE_STATE_SET_PRE);
    return StartAicpuExecutorTracked(devId, tsId, &aicpuExecutorStarted);
}

void Runtime::RollbackFailedDeviceRetain(
    RefObject<Device*>& refObj, Device*& dev, const uint32_t devId, const uint32_t tsId,
    const bool aicpuExecutorStarted) const
{
    DELETE_O(dev)
    if (aicpuExecutorStarted) {
        (void)StopAicpuExecutor(devId, tsId);
    }
    refObj.SetVal(nullptr);
    COND_PROC((AtraceReportStop != nullptr), AtraceReportStop(static_cast<int32_t>(devId));)
    COND_PROC((DlogReportStop != nullptr), DlogReportStop(static_cast<int32_t>(devId));)
}

void Runtime::FinalizeDeviceRelease(RefObject<Device*>& refObj, Device* dev, const bool isForceReset)
{
    const uint32_t devId = dev->Id_();
    const uint32_t tsId = dev->DevGetTsId();
    profConfLock_.Lock();
    if ((profiler_ != nullptr) && (dev->GetDevProfStatus() != 0ULL)) {
        StopProfiler(dev->GetDevProfStatus(), devId, dev);
    }
    dev->SetDevProfStatus(0x0ULL, false);
    profConfLock_.Unlock();
    dev->SetDeviceRelease();
    (void)dev->Stop();
    if (tsId == RT_TSC_ID) {
        suspendConfigs_[devId] = {};
    }
    // Reset while the driver is still open, before detaching the device slot.
    ResetPersistingL2CacheSizes(devId);
    refObj.ResetVal();
    if (!isExiting_) {
        NotifyProcWhenReleaseDevice(devId);
        RT_LOG(RT_LOG_INFO, "device_id=%u stop profiling", devId);
    }
    (void)SetWatchDogDevStatus(dev, RT_DEVICE_STATUS_NORMAL);
    if ((dev->GetAtraceHandle() >= 0) && (AtraceDestroy != nullptr)) {
        AtraceDestroy(dev->GetAtraceHandle()); // handle的合法性校验由Atrace模块校验
        AtraceEventDestroy(dev->GetAtraceEventHandle());
    }

    const uint32_t devRunningState = dev->GetDevRunningState();
    // 1.drvrelease
    AicpuTimeoutManager::ClearAicpuTimeoutState(dev);
    DELETE_O(dev)

    // 2.tsdclose
    (void)StopAicpuExecutor(devId, tsId, (isForceReset && devRunningState == static_cast<uint32_t>(DEV_RUNNING_DOWN)));

    // 3.close log (in devicereset not in runtime destructor)
    if (!isExiting_) {
        COND_PROC((&AtraceReportStop != nullptr), AtraceReportStop(static_cast<int32_t>(devId));)
        COND_PROC((&DlogReportStop != nullptr), DlogReportStop(static_cast<int32_t>(devId));)
    }
}

Device* Runtime::GetDevice(const uint32_t devId, const uint32_t tsId, bool polling)
{
    COND_RETURN_ERROR_MSG_INNER(
        devId > RT_MAX_DEV_NUM, nullptr,
        "Get device failed because value %u for parameter devId is invalid, valid range is [0, %u].", devId,
        RT_MAX_DEV_NUM);
    COND_RETURN_ERROR_MSG_INNER(
        tsId > RT_MAX_TS_ID, nullptr,
        "Get device failed because value %u for parameter tsId is invalid, valid range is [0, %u].", tsId,
        RT_MAX_TS_ID);
    RefObject<Device*>& refObj = devices_[devId][tsId];

    return refObj.GetVal(polling);
}

void Runtime::DeviceRelease(Device* dev, const bool isForceReset)
{
    COND_RETURN_VOID_WARN(dev == nullptr, "ptr device is NULL!");
    const uint32_t tsId = dev->DevGetTsId();
    for (auto& refObj : devices_) {
        if (refObj[tsId].GetVal() != dev) {
            continue;
        }
        while (!refObj[tsId].IsValIdle()) {
            // wait idle
        }
        refObj[tsId].ChangeValStatus(refObj[tsId].STATUS_BUSY);
        if (!refObj[tsId].DecRef()) {
            if (isExiting_) {
                profConfLock_.Lock();
                dev->SetDevProfStatus(0x0ULL, false);
                profConfLock_.Unlock();
                dev->SetDeviceRelease();
                const rtError_t stopRet = dev->Stop();
                if (stopRet != RT_ERROR_NONE) {
                    RT_LOG(
                        RT_LOG_WARNING, "Runtime process exit device release host stop failed, retCode=%#x.",
                        static_cast<uint32_t>(stopRet));
                }
                refObj[tsId].ResetVal();
                (void)SetWatchDogDevStatus(dev, RT_DEVICE_STATUS_NORMAL);
            } else {
                FinalizeDeviceRelease(refObj[tsId], dev, isForceReset);
            }
            refObj[tsId].ChangeValStatus(refObj[tsId].STATUS_IDLE);
            // 1、2、3 order can not be changed (drv and log requirement)
            return;
        }
        refObj[tsId].ChangeValStatus(refObj[tsId].STATUS_IDLE);
    }
}

Device* Runtime::DeviceAddObserver(Device* dev)
{
    if (dev != nullptr) {
        if (streamObserver_ != nullptr) {
            dev->AddObserver(streamObserver_);
        }

        if (logger_ != nullptr) {
            dev->AddObserver(const_cast<EngineLogObserver*>(logger_->EngineLogObserver_()));
        }
    }

    return dev;
}

void Runtime::TsTimelineStart(const uint64_t profConfig, uint64_t& type, Device* const dev) const
{
    if ((profConfig & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) == 0ULL) {
            type |= PROF_SCHEDULE_TIMELINE_MASK;
        } else {
            RT_LOG(RT_LOG_WARNING, "ts timeline already enabled");
        }
    }
}

/* this function is for mini special case:PROF_TASK_TIME_MASK, PROF_SCHEDULE_TIMELINE_MASK
could both open ts timeline */
void Runtime::TsTimelineStart(const uint64_t profConfig, bool& needOpenTimeline, Device* const dev) const
{
    if ((profConfig & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) == 0ULL) { // acl not open timeline
            if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) == 0ULL) {
                dev->SetDevProfStatus(PROF_SCHEDULE_TIMELINE_MASK, true);
                needOpenTimeline = true;
            } else {
                RT_LOG(RT_LOG_WARNING, "ts timeline already enabled");
            }
        } else { // acl already open timeline
            RT_LOG(RT_LOG_WARNING, "ts timeline already enabled");
            if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) == 0ULL) {
                dev->SetDevProfStatus(PROF_SCHEDULE_TIMELINE_MASK, true);
            }
        }
    }

    if ((profConfig & PROF_TASK_TIME_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) == 0ULL) { // ge not open timeline
            if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) == 0ULL) {
                dev->SetDevProfStatus(PROF_TASK_TIME_MASK, true);
                needOpenTimeline = true;
            } else {
                RT_LOG(RT_LOG_WARNING, "ts timeline already enabled");
            }
        } else { // ge already open timeline
            RT_LOG(RT_LOG_WARNING, "ts timeline already enabled");
            if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) == 0ULL) {
                dev->SetDevProfStatus(PROF_TASK_TIME_MASK, true);
            }
        }
    }
}

void Runtime::AicMetricStart(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_AICORE_METRICS_MASK) != 0ULL) {
        if ((GetTsNum() == TS_NUM_ADC) && (dev->DevGetTsId() == 1U)) { // mdc
            RT_LOG(RT_LOG_WARNING, "MDC TS1 does not support AICore metrics");
        } else {
            if ((dev->GetDevProfStatus() & PROF_AICORE_METRICS_MASK) == 0ULL) { // disabled
                type |= PROF_AICORE_METRICS_MASK;
            } else {
                RT_LOG(RT_LOG_WARNING, "aicore metrics already enabled, devId=%u", devId);
            }
        }
    }
}
void Runtime::AivMetricStart(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_AIVECTORCORE_METRICS_MASK) != 0ULL) {
        if ((GetTsNum() == TS_NUM_ADC) && (dev->DevGetTsId() == 1U)) {                // mdc and ts1
            if ((dev->GetDevProfStatus() & PROF_AIVECTORCORE_METRICS_MASK) == 0ULL) { // disabled
                type |= PROF_AIVECTORCORE_METRICS_MASK;
            } else {
                RT_LOG(RT_LOG_WARNING, "aivector metrics already enabled, devId=%u", devId);
            }
        } else {
            RT_LOG(RT_LOG_WARNING, "AIVector metrics are not supported");
        }
    }
}
void Runtime::HwtsLogStart(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    RT_LOG(RT_LOG_DEBUG, "hwts log start execute!");

    if (((profConfig & PROF_TASK_TIME_MASK) == 0ULL) ||
        !IS_SUPPORT_CHIP_FEATURE(GetChipType(), RtOptionalFeatureType::RT_FEATURE_DFX_HWTS_LOG)) {
        return;
    }

    if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) == 0ULL) { // disabled
        type |= PROF_TASK_TIME_MASK;
    } else {
        RT_LOG(RT_LOG_WARNING, "hwts log already enabled, devId=%u", dev->Id_());
    }
}

void Runtime::AiCpuTraceStart(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_AICPU_TRACE_MASK) == 0ULL) {
        return;
    }
    if ((dev->GetDevProfStatus() & PROF_AICPU_TRACE_MASK) != 0ULL) {
        RT_LOG(RT_LOG_WARNING, "aicpu profiling already enabled, devId=%u", devId);
        return;
    }
    // disabled
    type |= PROF_AICPU_TRACE_MASK;
    return;
}

void Runtime::AiCpuModelTraceStart(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    RT_LOG(RT_LOG_INFO, "enter profConfig=%" PRIu64 ", type=%" PRIu64 ".", profConfig, type);
    if ((profConfig & PROF_AICPU_MODEL_MASK) == 0ULL) {
        return;
    }
    if ((dev->GetDevProfStatus() & PROF_AICPU_MODEL_MASK) != 0ULL) {
        RT_LOG(RT_LOG_WARNING, "aicpu model profiling already enabled, devId=%u", dev->Id_());
        return;
    }
    // disabled
    type |= PROF_AICPU_MODEL_MASK;
    RT_LOG(RT_LOG_INFO, "AiCpuModelTraceStart set done, profConfig=%" PRIu64 ", type=%" PRIu64 "", profConfig, type);
    return;
}

rtError_t Runtime::TsProfilerStart(const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList)
{
    bool flag = false;
    if (numsDev == -1) { // open all device
        Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
        NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
        const rtError_t error = curDrv->GetDeviceCount(&numsDev);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Ts profiler start failed, get device count failed.");
        flag = true;
    }

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_INVALID_VALUE,
        "Ts profiler start failed, tsNum=%u, valid range is [1,%u].", tsNum_, RT_MAX_TS_NUM);
    profConfLock_.Lock();

    for (int32_t i = 0; i < numsDev; i++) {
        const uint32_t devId = flag ? static_cast<uint32_t>(i) : deviceList[i];
        uint64_t tmp_type = 0ULL;
        COND_PROC_RETURN_ERROR_MSG_INNER(
            devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
            "Ts profiler start failed, devId=%u, valid range is [0,%u].", devId, RT_MAX_DEV_NUM);
        for (size_t j = 0U; j < tsNum_; j++) {
            RefObject<Device*>& refObj = devices_[devId][j];
            Device* const dev = refObj.GetVal();
            if (dev == nullptr) { // not set device
                devNeedSendProf_[devId][j] |= profConfig;
                continue;
            }
            // has set device
            COND_PROC_RETURN_ERROR_MSG_INNER(
                profiler_ == nullptr, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
                "Ts profiler start failed, profiler_ is null.");

            bool needOpenTimeline = false;
            TsTimelineStart(profConfig, tmp_type, dev);
            AicMetricStart(profConfig, tmp_type, dev);
            AivMetricStart(profConfig, tmp_type, dev);
            HwtsLogStart(profConfig, tmp_type, dev);
            dev->ProfSwitchEnable();
            if ((tmp_type == 0ULL) && (!needOpenTimeline)) {
                continue;
            }
            StartProfiler(tmp_type, devId, dev); // send task to ts
            dev->SetDevProfStatus(tmp_type, true);
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

bool Runtime::isConfigForProfileLog(const uint64_t profConfig) const
{
    // profiling not use PROF_RUNTIME_PROFILE_LOG_MASK now.
    return (profConfig & PROF_RUNTIME_PROFILE_LOG_MASK) != 0ULL;
}

rtError_t Runtime::RuntimeProfileLogStart(const uint64_t profConfig, const int32_t numsDev, uint32_t* const deviceList)
{
    UNUSED(profConfig);
    UNUSED(numsDev);
    UNUSED(deviceList);
    NULL_PTR_RETURN_MSG(apiError_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(apiImpl_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(profiler_, RT_ERROR_INVALID_VALUE);

    profConfLock_.Lock();

    const Api* const impl = profiler_->GetApiProfileLogDecorator_();
    COND_PROC_RETURN_ERROR_MSG_INNER(
        impl == nullptr, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
        "Runtime profiler log start failed, impl is null.");

    if ((profileLogType_ & PROF_RUNTIME_PROFILE_LOG_MASK) == 0ULL) { // disabled
        apiError_->SetImpl(const_cast<Api*>(impl));
        profileLogType_ |= PROF_RUNTIME_PROFILE_LOG_MASK;
        profiler_->SetProfLogEnable(true);
        RT_LOG(RT_LOG_INFO, "Start");
    } else {
        RT_LOG(RT_LOG_WARNING, "api profile log already enabled");
    }

    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Runtime::RuntimeProfileLogStop(
    const uint64_t profConfig, const int32_t numsDev, const uint32_t* const deviceList)
{
    UNUSED(profConfig);
    UNUSED(numsDev);
    UNUSED(deviceList);
    NULL_PTR_RETURN_MSG(apiError_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(apiImpl_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(profiler_, RT_ERROR_INVALID_VALUE);

    profConfLock_.Lock();
    if (profileLogType_ != 0ULL) { // enabled
        profiler_->SetProfLogEnable(false);
        apiError_->SetImpl(apiImpl_);
        profileLogType_ &= (~(PROF_RUNTIME_PROFILE_LOG_MASK));
        RT_LOG(RT_LOG_INFO, "Stop");
    } else {
        RT_LOG(RT_LOG_WARNING, "api profile log not enabled");
    }

    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Runtime::RuntimeApiProfilerStart(const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList)
{
    bool flag = false;
    rtError_t error = RT_ERROR_NONE;

    NULL_PTR_RETURN_MSG(apiError_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(apiImpl_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(profiler_, RT_ERROR_INVALID_VALUE);

    if (numsDev == -1) { // open all device
        Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
        NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
        error = curDrv->GetDeviceCount(&numsDev);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error,
            "Start profiler of runtime api failed, get device count failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        flag = true;
    }

    COND_RETURN_ERROR_MSG_INNER(
        (numsDev != 0) && ((tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM)), RT_ERROR_INVALID_VALUE,
        "Start profiler of runtime api failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);

    profConfLock_.Lock();

    const Api* const impl = profiler_->GetApiProfileDecorator();
    COND_PROC_RETURN_ERROR_MSG_INNER(
        impl == nullptr, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
        "Runtime api profiler start failed, impl is null.");

    if ((profConfig & PROF_RUNTIME_API_MASK) == 0ULL) {
        profConfLock_.Unlock();
        return RT_ERROR_NONE;
    }

    if ((apiProfilingType_ & PROF_RUNTIME_API_MASK) != 0ULL) {
        RT_LOG(RT_LOG_WARNING, "api profiling already enabled");
        profConfLock_.Unlock();
        return RT_ERROR_NONE;
    }
    // disabled
    apiError_->SetImpl(const_cast<Api*>(impl));
    apiProfilingType_ |= PROF_RUNTIME_API_MASK;

    char_t profilingToStdOut[128] = {};
    const bool enabled =
        (mmGetEnv("GE_PROFILING_TO_STD_OUT", static_cast<char_t*>(profilingToStdOut), sizeof(profilingToStdOut)) ==
         EN_OK);
    if (!enabled) {
        profiler_->SetApiProfEnable(true);
    }

    if (trackProfilingType_ == 0ULL) {
        profiler_->RuntimeProfilerStart();
    }
    for (int32_t i = 0; i < numsDev; i++) {
        const uint32_t devId = flag ? static_cast<uint32_t>(i) : deviceList[i];
        COND_PROC_RETURN_ERROR_MSG_INNER(
            devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
            "Runtime api profiler start failed because value %u for devId is invalid, valid range is [0, %u].", devId,
            RT_MAX_DEV_NUM);

        for (size_t j = 0U; j < tsNum_; j++) {
            RefObject<Device*>& refObj = devices_[devId][j];
            Device* const dev = refObj.GetVal();
            if (dev != nullptr) {
                dev->SetDevProfStatus(static_cast<uint64_t>(PROF_RUNTIME_API_MASK), true);
            }
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

void Runtime::ReportAllStreamSqInfo(const Device* const dev) const
{
    std::vector<uint32_t> streamIds;
    dev->GetStreamSqCqManage()->GetAllStreamId(streamIds);
    RT_LOG(RT_LOG_INFO, "Report all stream sq info, deviceId=%u, stream count=%zu", dev->Id_(), streamIds.size());
    for (uint32_t streamId : streamIds) {
        Stream* stm = nullptr;
        if ((dev->GetStreamSqCqManage()->GetStreamById(streamId, &stm) == RT_ERROR_NONE) && (stm != nullptr)) {
            ReportStreamSqInfoForProfiling(stm, STREAM_STATUS_CREATE);
        }
    }
}

rtError_t Runtime::RuntimeTrackProfilerStart(
    const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList, const uint32_t cacheFlag)
{
    bool flag = false;
    rtError_t error = RT_ERROR_NONE;

    if (numsDev == -1) { // open all device
        Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
        NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
        error = curDrv->GetDeviceCount(&numsDev);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error,
            "Start profiler of runtime track failed, get device count failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        flag = true;
    }

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_INVALID_VALUE,
        "Start profiler of runtime track failed, tsNum=%u, valid range is [1,%u].", tsNum_, RT_MAX_TS_NUM);
    profConfLock_.Lock();

    if ((profConfig & PROF_RUNTIME_TRACE_MASK) != 0ULL) {
        if ((trackProfilingType_ & PROF_RUNTIME_TRACE_MASK) == 0ULL) { // disabled
            trackProfilingType_ |= PROF_RUNTIME_TRACE_MASK;
            if (apiProfilingType_ == 0ULL) {
                profiler_->RuntimeProfilerStart();
            }
            profiler_->SetTrackProfEnable(true, static_cast<uint32_t>(cacheFlag));
            SetTrackProfFlag(true);
            for (int32_t i = 0; i < numsDev; i++) {
                const uint32_t devId = flag ? i : deviceList[i];
                COND_PROC_RETURN_ERROR_MSG_INNER(
                    devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
                    "Runtime track profiler start failed because value %u for devId is invalid, valid range is [0, "
                    "%u].",
                    devId, RT_MAX_DEV_NUM);
                for (size_t j = 0U; j < tsNum_; j++) {
                    RefObject<Device*>& refObj = devices_[devId][j];
                    Device* const dev = refObj.GetVal();
                    if (dev != nullptr) {
                        ReportAllStreamSqInfo(dev);
                        dev->SetDevProfStatus(static_cast<uint64_t>(PROF_RUNTIME_API_MASK), true);
                    }
                }
            }
        } else {
            RT_LOG(RT_LOG_WARNING, "runtime track profiling already enabled");
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Runtime::AiCpuProfilerStart(
    const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList, const uint64_t profSwitchHi)
{
    bool flag = false;
    rtError_t error;

    RT_LOG(
        RT_LOG_DEBUG, "profConfig=%#" PRIx64 ", profSwitchHi=%#" PRIx64 ", chipType_ = %d", profConfig, profSwitchHi,
        chipType_);
    if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_PROFILING_AICPU)) {
        RT_LOG(RT_LOG_WARNING, "AICPU profiling is not supported for chipType_=%d.", chipType_);
        return RT_ERROR_NONE;
    }

    if (numsDev == -1) { // open all device
        Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
        NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
        error = curDrv->GetDeviceCount(&numsDev);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error,
            "Start AI CPU profiler failed because getting the device count failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        flag = true;
    }

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_INVALID_VALUE,
        "Start AI CPU profiler failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);

    profConfLock_.Lock();

    for (int32_t i = 0; i < numsDev; i++) {
        const uint32_t devId = flag ? static_cast<uint32_t>(i) : deviceList[i];
        COND_PROC_RETURN_ERROR_MSG_INNER(
            devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
            "Start AI CPU profiler failed because value %u for devId is invalid, valid range is [0, %u].", devId,
            RT_MAX_DEV_NUM);
        for (size_t j = 0U; j < tsNum_; j++) {
            RefObject<Device*>& refObj = devices_[devId][j];
            Device* const dev = refObj.GetVal();
            if (dev == nullptr) { // not set device
                devNeedSendProf_[devId][j] |= profConfig;
                devNeedSendProfSwitchHi_[devId][j] |= profSwitchHi;
            } else { // has set device
                COND_PROC_RETURN_ERROR_MSG_INNER(
                    profiler_ == nullptr, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
                    "Start AI CPU profiler failed because profiler_ is nullptr.");
                // Compatible with the old code, set PROF_AICPU_MODEL_MASK and PROF_AICPU_TRACE_MASK to 0.
                uint64_t tmp_type = profConfig & 0xBFFFFFFFFFFFFFF7ULL;
                AiCpuTraceStart(profConfig, tmp_type, dev);
                AiCpuModelTraceStart(profConfig, tmp_type, dev);

                if (tmp_type != 0ULL) {
                    if (j == RT_TSC_ID) {
                        error = HandleAiCpuProfiling(tmp_type, devId, true, profSwitchHi); // open aicpu profiling
                        ERROR_PROC_RETURN_MSG_INNER(
                            error, profConfLock_.Unlock(), "Start AI CPU profiler failed, devId=%u.", devId);
                    }
                    dev->SetDevProfStatus(tmp_type, true);
                }
            }
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

void Runtime::ReportSoftwareSqEnableToMsprof(void) const
{
    COND_RETURN_VOID_WARN(
        (!(NpuDriver::CheckIsSupportFeature(0U, FEATURE_TRSDRV_IS_SQ_SUPPORT_DYNAMIC_BIND_VERSION))),
        "software sq is not supported.");

    MsprofCompactInfo compactInfo = {};
    compactInfo.level = MSPROF_REPORT_RUNTIME_LEVEL;
    compactInfo.type = RT_PROFILE_TYPE_SOFTWARE_SQ_ENABLE;
    compactInfo.timeStamp = MsprofSysCycleTime();
    compactInfo.threadId = GetCurrentTid();
    compactInfo.dataLen = static_cast<uint32_t>(sizeof(MsprofStreamExpandSpecInfo));
    compactInfo.data.streamExpandInfo.expandStatus = 1U; // 1: enable software sq  0: disable software sq
    compactInfo.data.streamExpandInfo.reserve1 = 0U;
    compactInfo.data.streamExpandInfo.reserve2 = 0U;

    const auto error = MsprofReportCompactInfo(0, &compactInfo, static_cast<uint32_t>(sizeof(MsprofCompactInfo)));
    COND_RETURN_VOID(error != MSPROF_ERROR_NONE, "report software sq enable failed, ret=%d.", error);

    RT_LOG(RT_LOG_DEBUG, "report software sq enable successfully.");
}

/* profConfig mask like PROF_SCHEDULE_TIMELINE_MASK is in hisi/inc/toolchain/prof_acl_api.h */
rtError_t Runtime::ProfilerStart(
    const uint64_t profConfig, const int32_t numsDev, uint32_t* const deviceList, const uint32_t cacheFlag,
    const uint64_t profSwitchHi)
{
    rtError_t error;
    RT_LOG(
        RT_LOG_INFO, "profConfig=%#" PRIx64 ", profSwitchHi=%#" PRIx64 " , numsDev=%d", profConfig, profSwitchHi,
        numsDev);

    if (profileLogModeEnable_) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1018, "Starting profiling analysis", "profiler is already enabled, cannot set repeatedly");
        return RT_ERROR_PROF_STATUS;
    }

    const bool bProfileLog = isConfigForProfileLog(profConfig);
    bool bTaskTrack = 0U;
    if ((profConfig & PROF_TASK_TIME_MASK) != 0ULL) {
        bTaskTrack = 1U;
        RT_LOG(RT_LOG_INFO, "PROF_TASK_TIME_MASK need to report task track.");
    }
    if (bProfileLog && (!bTaskTrack)) {
        RT_LOG(RT_LOG_INFO, "Start with new profiler log.");

        // status check:
        if ((apiProfilingType_ & PROF_RUNTIME_API_MASK) != 0ULL) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1018, "Starting profiling analysis", "profiler is already enabled, cannot set repeatedly");
            return RT_ERROR_PROF_STATUS;
        }

        if ((trackProfilingType_ & PROF_RUNTIME_TRACE_MASK) != 0ULL) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1018, "Starting profiling analysis", "profiler is already enabled, cannot set repeatedly");
            return RT_ERROR_PROF_STATUS;
        }

        COND_PROC((numsDev == 0), return RT_ERROR_NONE);

        error = RuntimeProfileLogStart(profConfig, numsDev, deviceList);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Runtime profiler log start failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        error = TsProfilerStart(profConfig, -1, nullptr);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Ts profiler start failed, retCode=%#x.", static_cast<uint32_t>(error));
        profileLogModeEnable_ = true;
    } else {
        RT_LOG(RT_LOG_INFO, "Start with original profiler.");

        // status check:
        if ((profileLogType_ & PROF_RUNTIME_PROFILE_LOG_MASK) != 0ULL) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1018, "Starting profiling analysis", "profiler is already enabled, cannot set repeatedly");
            return RT_ERROR_PROF_STATUS;
        }

        error = RuntimeApiProfilerStart(profConfig, numsDev, deviceList);
        ERROR_RETURN(error, "Runtime api profiler start failed, retCode=%#x", error);
        if (numsDev != 0) {
            error = RuntimeTrackProfilerStart(profConfig, numsDev, deviceList, cacheFlag);
            ERROR_RETURN(error, "Runtime track profiler start failed, retCode=%#x", error);
            error = TsProfilerStart(profConfig, numsDev, deviceList);
            ERROR_RETURN(error, "Ts profiler start failed, retCode=%#x", error);
            error = AiCpuProfilerStart(profConfig, numsDev, deviceList, profSwitchHi);
            ERROR_RETURN(error, "Aicpu profiler start failed, retCode=%#x", error);
        }
    }

    ReportSoftwareSqEnableToMsprof();

    return RT_ERROR_NONE;
}

void Runtime::TsTimelineStop(const uint64_t profConfig, uint64_t& type, Device* const dev) const
{
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) {
            type |= PROF_SCHEDULE_TIMELINE_MASK;
        } else {
            RT_LOG(RT_LOG_WARNING, "ts timeline has already disabled, devId=%u", devId);
        }
    }
}

/* this function is for mini special case:PROF_TASK_TIME_MASK, PROF_SCHEDULE_TIMELINE_MASK
could both open ts timeline */
void Runtime::TsTimelineStop(const uint64_t profConfig, bool& needCloseTimeline, Device* dev) const
{
    uint64_t tmp_type;
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) != 0ULL) { // acl not close timeline
            if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) {
                tmp_type = (~(PROF_SCHEDULE_TIMELINE_MASK));
                dev->SetDevProfStatus(tmp_type, false);
            } else {
                RT_LOG(RT_LOG_WARNING, "PROF_TASK_TIME_MASK exist, devId=%u", devId);
            }
        } else { // acl already closed timeline
            if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) {
                tmp_type = (~(PROF_SCHEDULE_TIMELINE_MASK));
                dev->SetDevProfStatus(tmp_type, false);
                needCloseTimeline = true;
            }
        }
    }
    if ((profConfig & PROF_TASK_TIME_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_SCHEDULE_TIMELINE_MASK) != 0ULL) { // ge not close timeline
            if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) != 0ULL) {
                tmp_type = (~(PROF_TASK_TIME_MASK));
                dev->SetDevProfStatus(tmp_type, false);
            } else {
                RT_LOG(RT_LOG_WARNING, "PROF_SCHEDULE_TIMELINE_MASK exist, devId=%u", devId);
            }
        } else { // ge already closed timeline
            if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) != 0ULL) {
                tmp_type = (~(PROF_TASK_TIME_MASK));
                dev->SetDevProfStatus(tmp_type, false);
                needCloseTimeline = true;
            }
        }
    }
}

void Runtime::AicMetricStop(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_AICORE_METRICS_MASK) != 0ULL) {
        if ((GetTsNum() == TS_NUM_ADC) && (dev->DevGetTsId() == 1U)) { // mdc
            RT_LOG(RT_LOG_WARNING, "MDC TS1 does not support AICore metrics");
        } else {
            if ((dev->GetDevProfStatus() & PROF_AICORE_METRICS_MASK) != 0ULL) { // enabled
                type |= PROF_AICORE_METRICS_MASK;
            } else {
                RT_LOG(RT_LOG_WARNING, "aicore metrics has already disabled, devId=%u", devId);
            }
        }
    }
}
void Runtime::AivMetricStop(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_AIVECTORCORE_METRICS_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_AIVECTORCORE_METRICS_MASK) != 0ULL) {
            if ((GetTsNum() == TS_NUM_ADC) && (dev->DevGetTsId() == 1U)) { // mdc and ts1
                type |= PROF_AIVECTORCORE_METRICS_MASK;
            } else {
                RT_LOG(RT_LOG_WARNING, "AIVector metrics are not supported");
            }
        } else {
            RT_LOG(RT_LOG_WARNING, "aivector metrics has already disabled, devId=%u.", devId);
        }
    }
}
void Runtime::HwtsLogStop(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    RT_LOG(RT_LOG_DEBUG, "hwts log stop execute!");

    if ((profConfig & PROF_TASK_TIME_MASK) == 0ULL) {
        return;
    }

    if (((profConfig & PROF_TASK_TIME_MASK) == 0ULL) ||
        !IS_SUPPORT_CHIP_FEATURE(GetChipType(), RtOptionalFeatureType::RT_FEATURE_DFX_HWTS_LOG)) {
        return;
    }

    if ((dev->GetDevProfStatus() & PROF_TASK_TIME_MASK) != 0ULL) { // enabled
        type |= PROF_TASK_TIME_MASK;
    } else {
        RT_LOG(RT_LOG_WARNING, "hwts log has already disabled, devId=%u", dev->Id_());
    }
}

void Runtime::AiCpuTraceStop(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    const uint32_t devId = dev->Id_();
    if ((profConfig & PROF_AICPU_TRACE_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_AICPU_TRACE_MASK) != 0ULL) {
            type |= PROF_AICPU_TRACE_MASK;
        } else {
            RT_LOG(RT_LOG_WARNING, "ai cpu profiling has already disabled, devId=%u", devId);
        }
    }
}

void Runtime::AiCpuModelTraceStop(const uint64_t profConfig, uint64_t& type, const Device* const dev) const
{
    if ((profConfig & PROF_AICPU_MODEL_MASK) != 0ULL) {
        if ((dev->GetDevProfStatus() & PROF_AICPU_MODEL_MASK) != 0ULL) {
            type |= PROF_AICPU_MODEL_MASK;
        } else {
            RT_LOG(RT_LOG_WARNING, "ai cpu model profiling has already disabled, devId=%u", dev->Id_());
        }
    }
}

rtError_t Runtime::TsProfilerStop(const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList)
{
    bool flag = false;
    if (numsDev == -1) { // close all device
        Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
        NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
        const rtError_t error = curDrv->GetDeviceCount(&numsDev);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Ts profiler stop failed, get device count failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        flag = true;
    }

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_INVALID_VALUE,
        "Ts profiler stop failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);
    profConfLock_.Lock();

    for (int32_t i = 0; i < numsDev; i++) {
        const uint32_t devId = flag ? static_cast<uint32_t>(i) : deviceList[i];

        COND_PROC_RETURN_ERROR_MSG_INNER(
            devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
            "Ts profiler stop failed because value %u for devId is invalid, valid range is [0, %u].", devId,
            RT_MAX_DEV_NUM);
        for (uint32_t j = tsNum_; j > 0U; j--) {
            RefObject<Device*>& refObj = devices_[devId][j - 1U];
            Device* const dev = refObj.GetVal();
            if (dev == nullptr) { // not set device
                devNeedSendProf_[devId][j - 1U] &= (~profConfig);
                continue;
            }
            COND_PROC_RETURN_ERROR_MSG_INNER(
                profiler_ == nullptr, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
                "Ts profiler stop failed because profiler_ is nullptr.");

            bool needCloseTimeline = false;
            uint64_t tmp_type = 0ULL;
            TsTimelineStop(profConfig, tmp_type, dev);
            AicMetricStop(profConfig, tmp_type, dev);
            AivMetricStop(profConfig, tmp_type, dev);
            HwtsLogStop(profConfig, tmp_type, dev);
            dev->ProfSwitchDisable();

            if ((tmp_type == 0ULL) && (!needCloseTimeline)) {
                continue;
            }
            StopProfiler(tmp_type, devId, dev); // send task to ts
            tmp_type = ~tmp_type;
            dev->SetDevProfStatus(tmp_type, false);
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Runtime::AiCpuProfilerStop(
    const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList, const uint64_t profSwitchHi)
{
    bool flag = false;
    rtError_t error;

    if (!IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_PROFILING_AICPU)) {
        RT_LOG(RT_LOG_WARNING, "AICPU profiling is not supported for chipType_=%d.", chipType_);
        return RT_ERROR_NONE;
    }

    if (numsDev == -1) { // close all device
        Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
        NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
        error = curDrv->GetDeviceCount(&numsDev);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "GetDeviceCount failed, retCode=%#x.", error);
        flag = true;
    }

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_INVALID_VALUE,
        "AI CPU profiler stop failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);
    profConfLock_.Lock();

    for (int32_t i = 0; i < numsDev; i++) {
        const uint32_t devId = flag ? static_cast<uint32_t>(i) : deviceList[i];
        COND_PROC_RETURN_ERROR_MSG_INNER(
            devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
            "AI CPU profiler stop failed because value %u for devId is invalid, valid range is [0, %u].", devId,
            RT_MAX_DEV_NUM);
        for (uint32_t j = tsNum_; j > 0U; j--) {
            RefObject<Device*>& refObj = devices_[devId][j - 1U];
            Device* const dev = refObj.GetVal();
            if (dev == nullptr) { // not set device
                devNeedSendProf_[devId][j - 1U] &= (~profConfig);
                devNeedSendProfSwitchHi_[devId][j - 1U] &= (~profSwitchHi);
                continue;
            }
            COND_PROC_RETURN_ERROR_MSG_INNER(
                profiler_ == nullptr, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
                "AI CPU profiler stop failed because profiler_ is nullptr.");

            // Compatible with the old code, set PROF_AICPU_MODEL_MASK and PROF_AICPU_TRACE_MASK to 0.
            uint64_t tmp_type = profConfig & 0xBFFFFFFFFFFFFFF7ULL;
            AiCpuTraceStop(profConfig, tmp_type, dev);
            AiCpuModelTraceStop(profConfig, tmp_type, dev);

            if (tmp_type == 0ULL) {
                continue;
            }
            if ((j - 1U) == RT_TSC_ID) {
                error = HandleAiCpuProfiling(tmp_type, devId, false, profSwitchHi); // stop aicpu profiling
                ERROR_PROC_RETURN_MSG_INNER(
                    error, profConfLock_.Unlock(), "AI CPU profiler stop failed, retCode=%#x devId=%u.", error, devId);
            }

            tmp_type = ~tmp_type;
            dev->SetDevProfStatus(tmp_type, false);
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Runtime::isOperateAllDevice(int32_t* const numsDev, bool& flag)
{
    if (*numsDev == -1) { // close all device
        Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
        NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
        const rtError_t error = curDrv->GetDeviceCount(numsDev);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Check operate of all device failed, get device count failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        flag = true;
    }
    return RT_ERROR_NONE;
}

int32_t Runtime::GetProfDeviceNum(const uint64_t profMask)
{
    int32_t cnt = 0;
    for (uint32_t i = 0U; i < RT_MAX_DEV_NUM; i++) {
        for (uint32_t j = tsNum_; j > 0U; j--) {
            RefObject<Device*>& refObj = devices_[i][j - 1U];
            const Device* const dev = refObj.GetVal();
            if ((dev != nullptr) && ((dev->GetDevProfStatus() & profMask) != 0ULL)) {
                cnt++;
            }
        }
    }
    return cnt;
}

rtError_t Runtime::RuntimeApiProfilerStop(const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList)
{
    bool flag = false;
    rtError_t error = RT_ERROR_NONE;

    NULL_PTR_RETURN_MSG(apiError_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(apiImpl_, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(profiler_, RT_ERROR_INVALID_VALUE);

    error = isOperateAllDevice(&numsDev, flag);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Runtime api profiler stop failed, check operation failed, retCode=%#x.", error);

    COND_RETURN_ERROR_MSG_INNER(
        (numsDev != 0) && ((tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM)), RT_ERROR_INVALID_VALUE,
        "Runtime api profiler stop failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);

    profConfLock_.Lock();

    if ((profConfig & PROF_RUNTIME_API_MASK) == 0UL) {
        profConfLock_.Unlock();
        return RT_ERROR_NONE;
    }
    // need stop runtime api profiling
    for (int32_t i = 0; i < numsDev; i++) {
        const uint32_t devId = flag ? static_cast<uint32_t>(i) : deviceList[i];
        COND_PROC_RETURN_ERROR_MSG_INNER(
            devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
            "Runtime api profiler stop failed because value %u for devId is invalid, valid range is [0, %u].", devId,
            RT_MAX_DEV_NUM);
        for (uint32_t j = tsNum_; j > 0U; j--) {
            RefObject<Device*>& refObj = devices_[devId][j - 1U];
            if (refObj.GetVal() != nullptr) { // already reset device
                Device* const dev = refObj.GetVal();
                constexpr uint64_t tmpType = (~(PROF_RUNTIME_API_MASK));
                dev->SetDevProfStatus(tmpType, false);
            }
        }
    }
    if (flag) {                          // close all device
        if (apiProfilingType_ != 0ULL) { // enabled
            profiler_->SetApiProfEnable(false);
            apiError_->SetImpl(apiImpl_);
            apiProfilingType_ &= (~(PROF_RUNTIME_API_MASK));
            if (trackProfilingType_ == 0ULL) {
                profiler_->RuntimeProfilerStop();
            }
        }
    } else {
        if (GetProfDeviceNum(PROF_RUNTIME_API_MASK) == 0) {
            profiler_->SetApiProfEnable(false);
            apiError_->SetImpl(apiImpl_);
            apiProfilingType_ &= (~(PROF_RUNTIME_API_MASK));
            if (trackProfilingType_ == 0ULL) {
                profiler_->RuntimeProfilerStop();
            }
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Runtime::RuntimeTrackProfilerStop(
    const uint64_t profConfig, int32_t numsDev, const uint32_t* const deviceList)
{
    bool flag = false;
    rtError_t error = RT_ERROR_NONE;

    error = isOperateAllDevice(&numsDev, flag);
    ERROR_RETURN(error, "Runtime track profiler stop failed, check operation failed, retCode=%#x", error);

    COND_RETURN_ERROR_MSG_INNER(
        tsNum_ > RT_MAX_TS_NUM, RT_ERROR_INVALID_VALUE,
        "Runtime track profiler stop failed because value %u for tsNum is invalid, valid range is [1, %u].", tsNum_,
        RT_MAX_TS_NUM);
    profConfLock_.Lock();

    if ((profConfig & PROF_RUNTIME_TRACE_MASK) != 0ULL) { // need stop runtime track profiling
        for (int32_t i = 0; i < numsDev; i++) {
            const uint32_t devId = flag ? static_cast<uint32_t>(i) : deviceList[i];
            COND_PROC_RETURN_ERROR_MSG_INNER(
                devId > RT_MAX_DEV_NUM, RT_ERROR_INVALID_VALUE, profConfLock_.Unlock(),
                "Runtime track profiler stop failed because value %u for devId is invalid, valid range is [0, %u].",
                devId, RT_MAX_DEV_NUM);
            for (uint32_t j = tsNum_; j > 0U; j--) {
                RefObject<Device*>& refObj = devices_[devId][j - 1U];
                if (refObj.GetVal() != nullptr) { // already reset device
                    Device* const dev = refObj.GetVal();
                    constexpr uint64_t tmpType = (~(PROF_RUNTIME_TRACE_MASK));
                    dev->SetDevProfStatus(tmpType, false);
                }
            }
        }
        if (flag) {                            // close all device
            if (trackProfilingType_ != 0ULL) { // enabled
                profiler_->SetTrackProfEnable(false);
                SetTrackProfFlag(false);
                trackProfilingType_ &= (~(PROF_RUNTIME_TRACE_MASK));
                // 本轮Track采集结束后复位Graph元数据上报状态，保证下一轮动态采集重新上报。
                ContextManage::ResetCaptureModelTrackDataReportFlag();
                if (apiProfilingType_ == 0ULL) {
                    profiler_->RuntimeProfilerStop();
                }
            }
        } else {
            if (GetProfDeviceNum(PROF_RUNTIME_TRACE_MASK) == 0) {
                profiler_->SetTrackProfEnable(false);
                SetTrackProfFlag(false);
                trackProfilingType_ &= (~(PROF_RUNTIME_TRACE_MASK));
                // 本轮Track采集结束后复位Graph元数据上报状态，保证下一轮动态采集重新上报。
                ContextManage::ResetCaptureModelTrackDataReportFlag();
                if (apiProfilingType_ == 0ULL) {
                    profiler_->RuntimeProfilerStop();
                }
            }
        }
    }
    profConfLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Runtime::ProfilerStop(
    const uint64_t profConfig, const int32_t numsDev, uint32_t* const deviceList, const uint64_t profSwitchHi)
{
    rtError_t error;
    RT_LOG(RT_LOG_INFO, "ProfilerStop stop, profConfig=%#" PRIx64 ", numsDev=%d", profConfig, numsDev);

    bool bTaskTrack = 0U;
    if ((profConfig & PROF_TASK_TIME_MASK) != 0ULL) {
        bTaskTrack = 1U;
    }
    const bool bConfig4Log = isConfigForProfileLog(profConfig);
    const bool bProfileLog = bConfig4Log && (!bTaskTrack);
    if (bProfileLog != profileLogModeEnable_) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "Stopping profiling analysis",
            "The ProfileLog mode does not match the mode used to start profiling");
        return RT_ERROR_PROF_STATUS;
    }

    if (bProfileLog) {
        RT_LOG(RT_LOG_INFO, "ProfilerLog Stop Path");
        COND_PROC((numsDev == 0), return RT_ERROR_NONE);
        error = TsProfilerStop(profConfig, -1, nullptr);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Ts profiler stop failed, retCode=%#x.", error);
        error = RuntimeProfileLogStop(profConfig, numsDev, deviceList);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Runtime api profiler stop failed, retCode=%#x.", error);
        profileLogModeEnable_ = false;
    } else {
        RT_LOG(RT_LOG_INFO, "Profiler Stop Path");
        error = RuntimeApiProfilerStop(profConfig, numsDev, deviceList);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Runtime api profiler stop failed, retCode=%#x.", error);
        if (numsDev != 0) {
            error = TsProfilerStop(profConfig, numsDev, deviceList);
            COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Ts profiler stop failed, retCode=%#x.", error);
            error = RuntimeTrackProfilerStop(profConfig, numsDev, deviceList);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "Runtime track profiler stop failed, retCode=%#x.", error);
            error = AiCpuProfilerStop(profConfig, numsDev, deviceList, profSwitchHi);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "Aicpu profiler stop failed, retCode=%#x.", error);
        }
    }
    kernelTable_.ResetAllKernelNameId();

    return RT_ERROR_NONE;
}

rtError_t Runtime::SetExceptCallback(const rtErrorCallback callback)
{
    excptCallBack_ = callback;
    return RT_ERROR_NONE;
}

rtError_t Runtime::SetTaskAbortCallBack(const char_t* regName, void* callback, void* args, TaskAbortCallbackType type)
{
    std::string moduleStr;
    (void)moduleStr.assign(RtPtrToPtr<const char_t*>(regName));
    const std::unique_lock<std::mutex> taskAbortLock(taskAbortMutex_);
    if (callback == nullptr) {
        (void)taskAbortCallbackMap_.erase(regName);
        RT_LOG(RT_LOG_DEBUG, "unregister stream state callback finish, name:%s.", regName);
        return RT_ERROR_NONE;
    }

    if (type == TaskAbortCallbackType::RT_SET_TASK_ABORT_CALLBACK) {
        taskAbortCallbackMap_[regName].callback = RtPtrToPtr<rtTaskAbortCallBack>(callback);
        taskAbortCallbackMap_[regName].callbackV2 = nullptr;
        taskAbortCallbackMap_[regName].args = args;
    } else if (type == TaskAbortCallbackType::RTS_SET_DEVICE_TASK_ABORT_CALLBACK) {
        COND_RETURN_AND_MSG_OUTER(
            taskAbortCallbackMap_.count(regName) > 0, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Registering the aborting callback function of a task", "regName",
            RtFmtMsg("The regName %s has been registered and cannot be registered again", regName));
        taskAbortCallbackMap_[regName].callback = nullptr;
        taskAbortCallbackMap_[regName].callbackV2 = RtPtrToPtr<rtsDeviceTaskAbortCallback>(callback);
        taskAbortCallbackMap_[regName].args = args;
    } else {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Task abort callback type UNKNOWN(%u) is invalid.", static_cast<uint32_t>(type));
        return RT_ERROR_INVALID_VALUE;
    }

    taskAbortCallbackMap_[regName].type = type;
    RT_LOG(RT_LOG_INFO, "register task abort callback finish, regName:%s.", regName);
    return RT_ERROR_NONE;
}

rtError_t Runtime::AllocAiCpuStreamId(int32_t& id)
{
    // 先申请bitmap，如果失败则继续上报EE1013，如果成功则AllocId，AllocId失败原因排除bitmap失败，按照资源不足上报EE1023
    // AllocId中再次调用bitmap时检查到已经申请成功，则直接返回，不重复申请
    const rtError_t error = aicpuStreamIdBitmap_->AllocBitmap();
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, RT_ERROR_STREAM_AICPU_ALLOC_FAIL, "Failed to allocate bitmap, retCode=%#x.",
        static_cast<uint32_t>(error));

    const int32_t tmpId = aicpuStreamIdBitmap_->AllocId();
    COND_RETURN_AND_MSG_OUTER(
        tmpId < 0, RT_ERROR_STREAM_AICPU_ALLOC_FAIL, ErrorCode::EE1023, "Allocating AI CPU stream resources",
        RtFmtMsg("No AI CPU stream ID is available. The maximum number of IDs is %u", RT_MAX_AICPU_STREAM_COUNT));
    id = static_cast<int32_t>(static_cast<uint32_t>(tmpId) | curChipProperties_.baseAicpuStreamId);
    return RT_ERROR_NONE;
}

rtError_t Runtime::TaskAbortCallBack(int32_t devId, rtTaskAbortStage_t stage, uint32_t timeout)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t userDeviceId = 0U;
    error = Runtime::Instance()->GetUserDevIdByDeviceId(static_cast<uint32_t>(devId), &userDeviceId);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get drvDeviceId:%d is err:%#x.", devId, static_cast<uint32_t>(error));

    std::map<std::string, TaskAbortCallbackInfo> notifyMap;
    {
        const std::unique_lock<std::mutex> taskAbortLock(taskAbortMutex_);
        notifyMap.insert(taskAbortCallbackMap_.cbegin(), taskAbortCallbackMap_.cend());
    }

    for (const auto& info : notifyMap) {
        RT_LOG(RT_LOG_DEBUG, "notify [%s] task abort start.", info.first.c_str());
        TaskAbortCallbackType const type = info.second.type;
        void* args = info.second.args;
        if (type == TaskAbortCallbackType::RT_SET_TASK_ABORT_CALLBACK) {
            auto callback = info.second.callback;
            error = callback(userDeviceId, stage, timeout, args);
            ERROR_RETURN_MSG_INNER(
                error, "Task abort call back func %p execution failed, regName=%s, retCode=%#x.", callback,
                info.first.c_str(), error);
        } else if (type == TaskAbortCallbackType::RTS_SET_DEVICE_TASK_ABORT_CALLBACK) {
            rtDeviceTaskAbortStage newStage = RT_DEVICE_TASK_ABORT_PRE;
            if (stage == RT_DEVICE_ABORT_POST) {
                newStage = RT_DEVICE_TASK_ABORT_POST;
            }
            auto callback = info.second.callbackV2;
            error = callback(userDeviceId, newStage, timeout, args);
            ERROR_RETURN_MSG_INNER(
                error, "task abort callback failed, regName=%s, retCode=%#x.", info.first.c_str(), error);
        } else {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Notify task abort type UNKNOWN(%u) is invalid.", static_cast<uint32_t>(type));
            return error;
        }
        RT_LOG(RT_LOG_DEBUG, "notify [%s] task abort end.", info.first.c_str());
    }
    return error;
}

void Runtime::FreeAiCpuStreamId(const int32_t id)
{
    const uint32_t tmpId = static_cast<uint32_t>(id) & (~curChipProperties_.baseAicpuStreamId);
    if (tmpId < curChipProperties_.baseAicpuStreamId) {
        aicpuStreamIdBitmap_->FreeId(static_cast<int32_t>(tmpId));
    } else {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Failed to free AI CPU stream ID %d, tmpId=%u.", id, tmpId);
    }
}

rtError_t Runtime::UnSubscribeReport(const uint64_t threadId, Stream* const stm)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->Delete(threadId, stm);
    ERROR_RETURN(
        error, "Unsubscribe report failed, streamId=%d, threadId=%" PRIu64 ", retCode=%#x.", stm->Id_(), threadId,
        static_cast<uint32_t>(error));
    stm->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_NONE);
    return error;
}

rtError_t Runtime::SubscribeReport(const uint64_t threadId, Stream* const stm, void* evtNotify)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->Insert(threadId, stm, evtNotify);
    ERROR_RETURN(
        error, "Subscribe report failed, streamId=%d, threadId=%" PRIu64 ", retCode=%#x.", stm->Id_(), threadId,
        static_cast<uint32_t>(error));
    stm->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_USER);
    return error;
}

rtError_t Runtime::UnSubscribeReport(Stream* const stm)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->Delete(stm);
    ERROR_RETURN(
        error, "Unsubscribe report failed, streamId=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    stm->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_NONE);
    return error;
}

void Runtime::UnSubscribeReportHostOnly(Stream* const stm)
{
    if ((cbSubscribe_ == nullptr) || (stm == nullptr)) {
        return;
    }
    cbSubscribe_->DeleteStreamHostOnly(stm);
    stm->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_NONE);
}

rtError_t Runtime::GetGroupIdByStreamId(const uint32_t devId, const int32_t streamId, uint32_t* const groupId)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->GetGroupIdByStreamId(devId, streamId, groupId);
    COND_RETURN_DEBUG(error != RT_ERROR_NONE, error, "get groupId fail, streamId=%d, retCode=%#x", streamId, error);
    return error;
}

rtError_t Runtime::GetDevAndGroupIdByThreadId(
    const uint64_t threadId, const Device** const dev, uint32_t* const groupId, const bool noLog)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->GetDevAndGroupIdByThreadId(threadId, dev, groupId, noLog);
    COND_RETURN_DEBUG(
        error != RT_ERROR_NONE, error, "get groupId fail, threadId=%" PRIu64 ", retCode=%#x", threadId, error);
    return error;
}

rtError_t Runtime::GetEventByStreamId(const uint32_t devId, const int32_t streamId, Event** const evt)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->GetEventByStreamId(devId, streamId, evt);
    COND_RETURN_DEBUG(error != RT_ERROR_NONE, error, "get event fail, streamId=%d, retCode=%#x", streamId, error);
    return error;
}

rtError_t Runtime::GetNotifyByStreamId(const uint32_t devId, const int32_t streamId, Notify** const notify)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->GetNotifyByStreamId(devId, streamId, notify);
    COND_RETURN_DEBUG(error != RT_ERROR_NONE, error, "get notify fail, streamId=%d, retCode=%#x", streamId, error);
    return error;
}

rtError_t Runtime::GetCqIdByStreamId(const uint32_t devId, const int32_t streamId, uint32_t* const cqId)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->GetCqIdByStreamId(devId, streamId, cqId);
    ERROR_RETURN_MSG_INNER(
        error, "Get CQ ID failed, streamId=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return error;
}

rtError_t Runtime::GetSqIdByStreamId(const uint32_t devId, const int32_t streamId, uint32_t* const sqId)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->GetSqIdByStreamId(devId, streamId, sqId);
    ERROR_RETURN_MSG_INNER(
        error, "Get SQ ID failed, streamId=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return error;
}

rtError_t Runtime::GetThreadIdByStreamId(const uint32_t devId, const int32_t streamId, uint64_t* const threadId)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->GetThreadIdByStreamId(devId, streamId, threadId);
    ERROR_RETURN_MSG_INNER(
        error, "Get threadId failed, streamId=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return error;
}

bool Runtime::IsHostFuncCbReg(const Stream* const stm) const
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, false);
    return cbSubscribe_->IsExistInStreamMap(stm);
}

Context* Runtime::GetPriCtxByDeviceId(const uint32_t deviceId, uint32_t tsId, const bool polling)
{
    if (deviceId >= RT_MAX_DEV_NUM) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Get primary context by deviceId=%u, valid range is [0,%u).", deviceId, RT_MAX_DEV_NUM);
        return nullptr;
    }

    if (tsId == MAX_UINT32_NUM) {
        tsId = InnerThreadLocalContainer::GetTsId();
    }

    if (tsId > RT_MAX_TS_ID) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Get primary context failed, tsId=%u, valid range is [0,%u].", tsId, RT_MAX_TS_ID);
        return nullptr;
    }

    RefObject<Context*>& refObj = priCtxs_[deviceId][tsId];
    if (!polling && refObj.IsUpdating()) {
        return nullptr;
    }
    Context* const ctx = (refObj.GetPrimaryCtxCallBackFlag() || !polling) ? refObj.GetVal(false) : refObj.GetVal();
    if (!ContextManage::IsActiveContextOnDevice(ctx, static_cast<int32_t>(deviceId))) {
        RT_LOG(RT_LOG_DEBUG, "Primary context is unavailable, deviceId=%u, tsId=%u, ctx=%p.", deviceId, tsId, ctx);
        return nullptr;
    }
    return ctx;
}

void Runtime::SetInternalThreadContext(Context* const ctx)
{
    Context* validCtx = nullptr;
    if (ContextManage::CheckContextIsValid(ctx, ContextAccessMode::INTERNAL)) {
        validCtx = ctx;
    }
    InnerThreadLocalContainer::SetCurCtx(validCtx, true);
}

RefObject<Context*>* Runtime::GetRefPriCtx(const uint32_t deviceId, const uint32_t tsId)
{
    if (deviceId >= RT_MAX_DEV_NUM) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Get primary context failed, deviceId=%u, valid range is [0,%u).", deviceId, RT_MAX_DEV_NUM);
        return nullptr;
    }

    if (tsId > RT_MAX_TS_ID) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Get primary context failed, tsId=%u, valid range is [0,%u].", tsId, RT_MAX_TS_ID);
        return nullptr;
    }
    return &priCtxs_[deviceId][tsId];
}

static rtError_t SetTimeoutConfigTaskSubmit(Stream* const stm, const rtTaskTimeoutType_t type, const uint32_t timeout)
{
    DevProperties prop;
    rtError_t ret = GET_DEV_PROPERTIES(Runtime::Instance()->GetChipType(), prop);
    COND_RETURN_ERROR_MSG_INNER(
        ret != RT_ERROR_NONE, ret, "GetDevProperties failed, retCode=%#x.", static_cast<uint32_t>(ret));
    if (prop.timeoutUpdateMethod == TimeoutUpdateMethod::TIMEOUT_WITHOUT_TASK) {
        return RT_ERROR_NONE;
    }
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* timeoutSetTask = stm->AllocTask(&submitTask, TS_TASK_TYPE_TASK_TIMEOUT_SET, errorReason);
    NULL_PTR_RETURN_MSG(timeoutSetTask, errorReason);

    rtError_t error = TimeoutSetTaskInit(timeoutSetTask, type, timeout);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE, "Failed to init TaskTimeoutSetTask, stream_id=%d, task_id=%u, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(timeoutSetTask->id), error);

    error = stm->Device_()->SubmitTask(timeoutSetTask);
    ERROR_GOTO_MSG_INNER(error, ERROR_RECYCLE, "Failed to submit TaskTimeoutSetTask, retCode=%#x.", error);
    error = stm->Synchronize();
    ERROR_RETURN_MSG_INNER(error, "Failed to synchronize TaskTimeoutSetTask, retCode=%#x.", error);
    return error;

ERROR_RECYCLE:
    (void)stm->Device_()->GetTaskFactory()->Recycle(timeoutSetTask);
    return error;
}

static uint64_t ConvertTimeoutToUs(const uint64_t timeout, const RtTaskTimeUnitType timeUnitType)
{
    uint64_t opExcTaskTimeout;
    if (timeUnitType == RT_TIME_UNIT_TYPE_S) {
        opExcTaskTimeout =
            (timeout > (MAX_UINT64_NUM / RT_TIMEOUT_S_TO_US)) ? MAX_UINT64_NUM : (timeout * RT_TIMEOUT_S_TO_US);
    } else if (timeUnitType == RT_TIME_UNIT_TYPE_MS) {
        opExcTaskTimeout =
            (timeout > (MAX_UINT64_NUM / RT_TIMEOUT_MS_TO_US)) ? MAX_UINT64_NUM : (timeout * RT_TIMEOUT_MS_TO_US);
    } else { // us
        opExcTaskTimeout = timeout;
    }
    COND_PROC(opExcTaskTimeout == MAX_UINT64_NUM, opExcTaskTimeout -= 1); // never timeout is not supported
    return opExcTaskTimeout;
}

rtError_t Runtime::SetTimeoutConfig(
    const rtTaskTimeoutType_t type, const uint64_t timeout, const RtTaskTimeUnitType timeUnitType)
{
    rtError_t error = RT_ERROR_NONE;

    COND_RETURN_ERROR_MSG_INNER(
        (tsNum_ == 0U) || (tsNum_ > RT_MAX_TS_NUM), RT_ERROR_DEVICE_INVALID,
        "Set timeout config failed, tsNum=%u, valid range is [1,%u].", tsNum_, RT_MAX_TS_NUM);
    const Runtime* const rtInstance = Runtime::Instance();
    const rtChipType_t chipType = rtInstance->GetChipType();
    // AS31XM1 use ms to calculate timeout cfg
    if ((socVersion_ == "AS31XM1X") || (chipType == CHIP_MC32DM11A) || (chipType == CHIP_MC62CM12A)) {
        COND_RETURN_AND_MSG_OUTER(
            timeUnitType == RT_TIME_UNIT_TYPE_US, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005,
            "configuring the operator execution timeout in microseconds on the current device");
        timeoutConfig_.mtx.lock();
        timeoutConfig_.isCfgOpExcTaskTimeout = true;
        timeoutConfig_.opExcTaskTimeout =
            (timeout > (MAX_UINT64_NUM / RT_TIMEOUT_MS_TO_US)) ? MAX_UINT64_NUM : (timeout * RT_TIMEOUT_MS_TO_US);
        timeoutConfig_.mtx.unlock();
        return RT_ERROR_NONE;
    }

    uint64_t opExcTaskTimeout = ConvertTimeoutToUs(timeout, timeUnitType);
    uint32_t taskTimeout;
    DevProperties prop;
    rtError_t ret = GET_DEV_PROPERTIES(chipType, prop);
    COND_RETURN_ERROR_MSG_INNER(
        ret != RT_ERROR_NONE, ret, "GetDevProperties failed, retCode=%#x.", static_cast<uint32_t>(ret));
    if ((type == RT_TIMEOUT_TYPE_OP_EXECUTE) && (prop.opExecuteTimeout)) {
        taskTimeout = opExcTaskTimeout / RT_TIMEOUT_MS_TO_US; // ms
    } else {
        taskTimeout = opExcTaskTimeout / RT_TIMEOUT_S_TO_US;  // s
    }
    /* avoid deadlock when multi thread call the function frequently */
    static uint32_t cnt = 0U;
    if ((cnt % 100U) == 0U) {
        (void)mmSleep(1U);
    }
    cnt++;
#ifndef CFG_DEV_PLATFORM_PC
    for (auto& refObj : devices_) {
        for (size_t i = 0UL; i < tsNum_; i++) {
            if (refObj[i].GetRef() == 0ULL) {
                continue;
            }

            Device* const device = refObj[i].GetVal();
            if (device == nullptr) {
                continue;
            }
            if (device->GetAicpuMonitorClosedStatus()) {
                RT_LOG(
                    RT_LOG_DEBUG, "AI CPU monitor is closed, skip setting timeout config, device_id=%u.",
                    device->Id_());
                continue;
            }

            Stream* const stm = device->GetCtrlStream(device->PrimaryStream_());
            NULL_PTR_RETURN_MSG(stm, RT_ERROR_STREAM_NULL);
            if (device->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
                error = SetTimeoutConfigTaskSubmitDavid(stm, type, taskTimeout);
            } else {
                error = SetTimeoutConfigTaskSubmit(stm, type, taskTimeout);
            }
            ERROR_RETURN(error, "Failed to exe SetTimeoutConfigTaskSubmit, retCode=%#x.", error);
        }
    }
#endif
    timeoutConfig_.mtx.lock();
    if (type == RT_TIMEOUT_TYPE_OP_WAIT) {
        timeoutConfig_.isCfgOpWaitTaskTimeout = true;
        timeoutConfig_.opWaitTaskTimeout = timeout;
    } else if (type == RT_TIMEOUT_TYPE_OP_EXECUTE) {
        timeoutConfig_.isCfgOpExcTaskTimeout = true;
        timeoutConfig_.opExcTaskTimeout = opExcTaskTimeout;
    } else {
        // no operation
    }
    timeoutConfig_.mtx.unlock();
    return error;
}

void Runtime::LockGroupId(const uint32_t groupId) { cbSubscribe_->LockGroupId(groupId); }

void Runtime::UnlockGroupId(const uint32_t groupId) { cbSubscribe_->UnlockGroupId(groupId); }

rtError_t Runtime::ProcessForAllOpenDevice(
    const std::function<rtError_t(Device*)>& processFunc, const bool exitWhenError)
{
    rtError_t firstError = RT_ERROR_NONE;
    for (auto& refObj : devices_) {
        for (uint32_t i = 0U; i < tsNum_; i++) {
            if (refObj[i].GetRef() == 0ULL) {
                continue;
            }

            Device* const openDevice = refObj[i].GetVal();
            if (openDevice == nullptr) {
                continue;
            }
            RT_LOG(RT_LOG_INFO, "begin to process device[%u], tsId=%u.", openDevice->Id_(), i);
            const rtError_t error = processFunc(openDevice);
            RT_LOG(RT_LOG_INFO, "end to process device[%u], tsId=%u, retCode=%#x.", openDevice->Id_(), i, error);

            if (error == RT_ERROR_NONE) {
                continue;
            }
            if (exitWhenError) {
                RT_LOG(RT_LOG_ERROR, "process device[%u] failed, tsId=%u, retCode=%#x", openDevice->Id_(), i, error);
                return error;
            }
            if (firstError == RT_ERROR_NONE) {
                firstError = error;
            }
        }
    }
    return firstError;
}

rtMemType_t Runtime::GetTsMemType(rtMemRequestFeature_t featureType, uint64_t memSize)
{
    UNUSED(featureType);
    DevProperties props;
    rtError_t error = GET_DEV_PROPERTIES(Runtime::Instance()->GetChipType(), props);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "GetDevProperties failed, retCode=%#x.", static_cast<uint32_t>(error));
    if (props.getTsMemTypeMethod == GetTsMemTypeMethod::GET_TS_MEM_TYPE_STATIC) {
        return RT_MEMORY_HBM;
    }

    Driver* const curDrv = driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN_MSG(curDrv, RT_ERROR_DRV_NULL);
    const bool isSupport = curDrv->CheckIfSupportNumaTs();
    if (isSupport) {
        return RT_MEMORY_TS;
    } else {
        constexpr rtMemType_t memType = RT_MEMORY_TS | static_cast<uint32_t>(RT_MEMORY_POLICY_HUGE_PAGE_ONLY);
        return (memSize > DEFAULT_PHY_PAGE_SIZE) ? memType : RT_MEMORY_HBM;
    }
}

static std::vector<std::string> SplitString(const std::string& str)
{
    std::vector<std::string> result;

    if (!isdigit(str[0U])) {
        return result;
    }

    std::string dataStr;
    char_t s[RT_SET_DEVICE_STR_MAX_LEN + 1U] = {0U};
    size_t dataCnt = 0U;
    size_t errCnt = 0U;
    for (size_t i = 0U; i < str.size(); i++) {
        if (isdigit(str[i]) != 0) {
            s[dataCnt] = str[i];
            dataCnt++;
            errCnt = 0U;
        } else {
            if (dataCnt != 0U) {
                dataStr = s;
                result.push_back(dataStr);
                dataCnt = 0U;
                (void)memset_s(
                    s, static_cast<size_t>(RT_SET_DEVICE_STR_MAX_LEN + 1U), 0U,
                    static_cast<size_t>(RT_SET_DEVICE_STR_MAX_LEN + 1U));
            }

            if (str[i] != ',') {
                break;
            }

            errCnt++;
            if (errCnt > 1U) {
                break;
            }
        }
    }

    if (static_cast<uint32_t>(strlen(s)) != 0U) {
        dataStr = s;
        result.push_back(dataStr);
    }
    return result;
}

static bool IsdigitString(const std::string& strPara)
{
    for (uint32_t i = 0U; i < static_cast<uint32_t>(strPara.size()); i++) {
        if (!isdigit(strPara[i])) {
            return false;
        }
    }
    return true;
}

bool Runtime::IsSupportVisibleDevices() const
{
    return IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DEVICE_VISIBLE);
}

bool Runtime::IsNeedChangeDeviceId(const uint32_t userDevId, const bool isDeviceSetResetOp) const
{
    if (!isSetVisibleDev) {
        return false;
    }

    /* 这里必须先判isDeviceSetResetOp再判mode, 编译态不需要切换deviceID */
    if (isDeviceSetResetOp) {
        return (!(userDevId == STUB_DEVICE_ID));
    }
    /* ctx is normal mode, need change deviceId. */
    return true;
}

rtError_t Runtime::ChgUserDevIdToDeviceId(
    const uint32_t userDevId, uint32_t* const deviceId, const bool isDeviceSetResetOp) const
{
    if (!IsNeedChangeDeviceId(userDevId, isDeviceSetResetOp)) {
        (*deviceId) = userDevId;
        return RT_ERROR_NONE;
    }

    if ((userDevId >= userDeviceCnt) || (deviceInfo[userDevId] == MAX_UINT32_NUM)) {
        RT_LOG(
            RT_LOG_ERROR,
            "input userDevId:%u is err, userDeviceCnt:%u, real deviceCnt:%u isSetVisibleDev:%d "
            "ASCEND_RT_VISIBLE_DEVICES:[%s], available visible devices:[%s]",
            userDevId, userDeviceCnt, deviceCnt, isSetVisibleDev, inputDeviceStr, availableDeviceStr);
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Obtaining the logical device ID based on the user device ID", userDevId, "userDevId",
            RtFmtMsg("[0, %u)", userDeviceCnt));
        return RT_ERROR_DEVICE_ID;
    }
    (*deviceId) = deviceInfo[userDevId];
    RT_LOG(RT_LOG_INFO, "devId=%u, drv devId=%u, isDeviceSetResetOp=%u", userDevId, *deviceId, isDeviceSetResetOp);
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetUserDevIdByDeviceId(
    const uint32_t deviceId, uint32_t* const userDevId, const bool isDeviceSetResetOp, const bool ignoredError,
    const bool checkLog) const
{
    if (!IsNeedChangeDeviceId(deviceId, isDeviceSetResetOp)) {
        (*userDevId) = deviceId;
        return RT_ERROR_NONE;
    }

    if ((deviceId >= deviceCnt) || (userDeviceInfo[deviceId] >= userDeviceCnt)) {
        if (!ignoredError) {
            RT_LOG(
                RT_LOG_ERROR,
                "Get userDevId failed, "
                "input deviceId:%u real deviceCnt:%u isSetVisibleDev:%d ASCEND_RT_VISIBLE_DEVICES:[%s].",
                deviceId, deviceCnt, isSetVisibleDev, inputDeviceStr);
        }
        return RT_ERROR_DEVICE_ID;
    }

    (*userDevId) = userDeviceInfo[deviceId];
    if (!checkLog) {
        RT_LOG(
            RT_LOG_INFO, "userDevId=%u, deviceId=%u, isDeviceSetResetOp=%u", *userDevId, deviceId, isDeviceSetResetOp);
    }
    return RT_ERROR_NONE;
}

static void BinaryMemFree(const Device* const device, Program* const prog, uint32_t alignSize)
{
    Driver* const curDrv = device->Driver_();
    void* baseAddr = prog->GetBinBaseAddr(device->Id_());
    // 使用 TryRelease 原子化 Contains + Release，消除 TOCTOU 竞争
    if ((device->GetKernelMemoryPool() != nullptr) && device->GetKernelMemoryPool()->TryRelease(baseAddr, alignSize)) {
        // 已通过内存池释放
    } else {
        (void)curDrv->DevMemFree(baseAddr, device->Id_());
    }
    prog->SetBinBaseAddr(nullptr, device->Id_());
    prog->SetBinAlignBaseAddr(nullptr, device->Id_());

    return;
}

rtError_t Runtime::BinaryLoad(const Device* const device, Program* const prog)
{
    void* devMem = nullptr;
    void* baseAddr = nullptr;
    const void* data = nullptr;
    std::unique_ptr<uint8_t[]> patchedBinary;
    bool readonly = true;
    uint32_t size = 0U;
    uint32_t alignSize = 0U;
    rtError_t error = RT_ERROR_NONE;
    Driver* const curDrv = device->Driver_();
    bool isPoolMem = true;

    NULL_PTR_RETURN_MSG(prog, RT_ERROR_PROGRAM_NULL);
    size = prog->LoadSize();
    data = prog->Data();
    readonly = prog->IsReadOnly();
    error =
        prog->RefreshSymbolAddr(); // May differ from the initially registered binary, mainly due to the symbol address
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, RT_ERROR_PROGRAM_DATA, "Refresh symbol address failed, retCode=%#x.",
        static_cast<uint32_t>(error));
    NULL_PTR_RETURN_MSG(data, RT_ERROR_PROGRAM_NULL);
    if (size == 0U) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Module load failed, prog size should be larger than 0, but current prog size is 0.");
        return RT_ERROR_PROGRAM_SIZE;
    }
    if (prog->GetDefaultKernelAttrType() != RT_KERNEL_ATTR_TYPE_AICPU && !prog->IsDcacheLockOp()) {
        error = Program::PrepareOperatorBinaryForAiCoreTaskSyncCheck(device, data, size, patchedBinary);
        ERROR_RETURN(
            error, "Failed to prepare operator binary for AI Core task synchronization check, retCode=%#x.",
            static_cast<uint32_t>(error));
    }

    TIMESTAMP_BEGIN(rtBinaryLoad_DevMemAlloc);
    const uint32_t devSize = size + prog->GetPrefetchIncreaseSize(device);
    if (device->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_MEMORY_POOL)) {
        alignSize = (devSize + POOL_ALIGN_SIZE) & (~POOL_ALIGN_SIZE);
        devMem = device->GetKernelMemoryPool()->Allocate(static_cast<size_t>(alignSize), readonly);
        isPoolMem = true;
    }

    DevMemAllocConfig allocConfig = {};
    allocConfig.readOnlyFlag = readonly;
    allocConfig.type = DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP;
    const uint64_t drvFlag = NpuDriver::BuildDevMemAllocFlag(device->Id_(), &allocConfig);
    if (devMem == nullptr) {
        error = curDrv->DevMemAllocWithFlag(
            &devMem, static_cast<uint64_t>(devSize + INSTR_ALIGN_SIZE), RT_MEMORY_HBM, device->Id_(), &allocConfig,
            drvFlag);
        isPoolMem = false;
    }
    TIMESTAMP_END(rtBinaryLoad_DevMemAlloc);

    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Malloc device program failed, retCode=%#x, size=%lluB", static_cast<uint32_t>(error),
            static_cast<uint64_t>(devSize + INSTR_ALIGN_SIZE));
        return error;
    }
    baseAddr = devMem;
    // cce instr addr should align to 4K for ARM instr ADRP
    if ((RtPtrToPtr<uintptr_t>(devMem) & 0xFFFULL) != 0ULL) {
        // 2 ^ 12 is 4K align
        const uintptr_t devMemAlign = (((RtPtrToPtr<uintptr_t>(devMem)) >> 12U) + 1UL) << 12U;
        devMem = RtPtrToPtr<void*>(devMemAlign);
    }

    if (isPoolMem) {
        error = Program::BinaryPoolMemCopySync(devMem, size, data, device, readonly);
    } else {
        const uint32_t adviseSize = static_cast<uint32_t>(devSize + INSTR_ALIGN_SIZE);
        error = Program::BinaryMemCopySync(devMem, adviseSize, size, data, device, readonly);
    }
    prog->SetBinBaseAddr(baseAddr, device->Id_());
    prog->SetBinAlignBaseAddr(devMem, device->Id_());

    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Memcpy failed, size=%u(bytes), type=%s, retCode=%#x", size,
            MemcpyKindToStr(RT_MEMCPY_HOST_TO_DEVICE), static_cast<uint32_t>(error));
        BinaryMemFree(device, prog, alignSize);
        return error;
    }

    RT_LOG(RT_LOG_DEBUG, "Load on device addr=%p, size=%u(bytes), program id=%u.", devMem, size, prog->Id_());
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetVisibleDevices()
{
    if ((!isHaveDevice_) || (!IsSupportVisibleDevices())) {
        isSetVisibleDev = false;
        return RT_ERROR_NONE;
    }

    const char_t* inputStr = nullptr;
    MM_SYS_GET_ENV(MM_ENV_ASCEND_RT_VISIBLE_DEVICES, inputStr);
    if (inputStr == nullptr) {
        RT_LOG(RT_LOG_EVENT, "ASCEND_RT_VISIBLE_DEVICES param was not set");
        return RT_ERROR_NONE;
    }

    if (deviceInfo == nullptr) {
        deviceInfo = new (std::nothrow) uint32_t[RT_SET_DEVICE_STR_MAX_LEN];
        if (deviceInfo == nullptr) {
            return RT_ERROR_NONE;
        }
    }
    (void)memset_s(
        deviceInfo, static_cast<size_t>(sizeof(uint32_t) * RT_SET_DEVICE_STR_MAX_LEN), MAX_UINT32_NUM,
        static_cast<size_t>(sizeof(uint32_t) * RT_SET_DEVICE_STR_MAX_LEN));

    if (userDeviceInfo == nullptr) {
        userDeviceInfo = new (std::nothrow) uint32_t[RT_MAX_DEV_NUM];
        if (userDeviceInfo == nullptr) {
            return RT_ERROR_NONE;
        }
    }
    (void)memset_s(
        userDeviceInfo, static_cast<size_t>(sizeof(uint32_t) * RT_MAX_DEV_NUM), MAX_UINT32_NUM,
        static_cast<size_t>(sizeof(uint32_t) * RT_MAX_DEV_NUM));

    isSetVisibleDev = true;
    const drvError_t drvRet = drvGetDevNum(&deviceCnt);
    if ((drvRet != DRV_ERROR_NONE) || (deviceCnt > RT_MAX_DEV_NUM)) {
        RT_LOG(
            RT_LOG_ERROR, "[drv api] drvGetDevNum failed: drvRetCode=%d, deviceCnt=[%u,%u].",
            static_cast<int32_t>(drvRet), deviceCnt, RT_MAX_DEV_NUM);
        retType = RT_GET_DRIVER_ERROR;
        return RT_ERROR_NONE;
    }

    uint32_t intDeviceLen = static_cast<uint32_t>(strlen(inputStr));
    intDeviceLen = (intDeviceLen > RT_SET_DEVICE_STR_MAX_LEN) ? RT_SET_DEVICE_STR_MAX_LEN : intDeviceLen;
    (void)memcpy_s(
        inputDeviceStr, static_cast<size_t>(RT_SET_DEVICE_STR_MAX_LEN + 1U), inputStr,
        static_cast<size_t>(intDeviceLen));
    inputDeviceStr[intDeviceLen] = '\0';

    std::string sourceStr = inputDeviceStr;
    std::vector<std::string> tokens = SplitString(sourceStr);
    uint32_t setDeviceCnt = 0U;
    for (uint32_t i = 0U; i < static_cast<uint32_t>(tokens.size()); i++) {
        if (!IsdigitString(tokens[i])) {
            break;
        }
        try {
            deviceInfo[setDeviceCnt] = static_cast<uint32_t>(std::stoi(tokens[i]));
        } catch (...) {
            deviceInfo[setDeviceCnt] = MAX_UINT32_NUM;
            RT_LOG(RT_LOG_EVENT, "ASCEND_RT_VISIBLE_DEVICES[%s] exceeds MAX_UINT32_NUM.", tokens[i].c_str());
        }
        if (deviceInfo[setDeviceCnt] > (deviceCnt - 1U)) {
            deviceInfo[setDeviceCnt] = MAX_UINT32_NUM;
            break;
        }

        userDeviceInfo[deviceInfo[setDeviceCnt]] = setDeviceCnt;

        for (uint32_t j = 0U; j < setDeviceCnt; j++) {
            if ((setDeviceCnt > 0) && (deviceInfo[setDeviceCnt] < deviceInfo[setDeviceCnt - 1])) {
                RT_LOG(
                    RT_LOG_ERROR, "set ASCEND_RT_VISIBLE_DEVICES:[%s] error, it must be configured in ascending order.",
                    inputStr);
                retType = RT_ALL_ORDER_ERROR;
                return RT_ERROR_NONE;
            }
            if (deviceInfo[j] == deviceInfo[setDeviceCnt]) {
                RT_LOG(
                    RT_LOG_ERROR, "set ASCEND_RT_VISIBLE_DEVICES:[%s] cannot be duplicated, input data range[0-%u)",
                    inputStr, deviceCnt);
                retType = RT_ALL_DUPLICATED_ERROR;
                return RT_ERROR_NONE;
            }
        }

        errno_t errNo = EOK;
        if (setDeviceCnt > 0) {
            errNo = strcat_s(availableDeviceStr, sizeof(availableDeviceStr), ",");
            COND_LOG_ERROR(
                errNo != EOK, "strcat_s failed, size=%zu(bytes), retCode=%d!", sizeof(availableDeviceStr), errNo);
        }
        errNo = strcat_s(availableDeviceStr, sizeof(availableDeviceStr), tokens[static_cast<size_t>(i)].c_str());
        COND_LOG_ERROR(
            errNo != EOK, "strcat_s failed, size=%zu(bytes), retCode=%d!", sizeof(availableDeviceStr), errNo);

        setDeviceCnt++;
        if (setDeviceCnt >= deviceCnt) {
            break;
        }
    }

    if (setDeviceCnt != 0U) {
        userDeviceCnt = setDeviceCnt;
    } else {
        RT_LOG(RT_LOG_ERROR, "set ASCEND_RT_VISIBLE_DEVICES:[%s] error, input data range[0-%u)", inputStr, deviceCnt);
        retType = RT_ALL_DATA_ERROR;
        return RT_ERROR_NONE;
    }

    retType = RT_ALL_DATA_OK;
    RT_LOG(
        RT_LOG_EVENT,
        "real deviceCnt:%u userDeviceCnt:%u isSetVisibleDev:%d ASCEND_RT_VISIBLE_DEVICES:[%s] available visible "
        "devices:[%s]",
        deviceCnt, userDeviceCnt, isSetVisibleDev, inputStr, availableDeviceStr);
    return RT_ERROR_NONE;
}

rtError_t Runtime::BinaryGetFunction(
    const Program* const prog, const uint64_t tilingKey, Kernel** const funcHandle) const
{
    Program* const progTmp = const_cast<Program*>(prog);
    const Kernel* kernel = progTmp->GetKernelByTillingKey(tilingKey);
    COND_RETURN_AND_MSG_OUTER(
        kernel == nullptr, RT_ERROR_KERNEL_NULL, ErrorCode::EE1011, "Querying the kernel function by tiling key",
        tilingKey, "tilingKey", "The kernel function corresponding to tilingKey does not exist");
    *funcHandle = const_cast<Kernel*>(kernel);
    return RT_ERROR_NONE;
}

rtError_t Runtime::BinaryGetFunctionByName(
    const Program* const binHandle, const char* kernelName, Kernel** const funcHandle) const
{
    rtError_t ret;
    const Program* const prog = binHandle;
    Program* const progTmp = const_cast<Program*>(prog);

    Context* const curCtx = CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    const Device* const dev = curCtx->Device_();
    NULL_PTR_RETURN_MSG(dev, RT_ERROR_DEVICE_NULL);
    if (!IS_SUPPORT_CHIP_FEATURE(dev->GetChipType(), RtOptionalFeatureType::RT_FEATURE_XPU)) {
        ret = progTmp->CopySoAndNameToCurrentDevice();
        ERROR_RETURN(ret, "Copy program to device failed, retCode=%#x.", ret);
    }

    Kernel* kernel = const_cast<Kernel*>(progTmp->GetKernelByName(kernelName));
    const uint32_t devId = static_cast<uint32_t>(dev->Id_());
    COND_RETURN_WITH_NOLOG(kernel == nullptr, RT_ERROR_KERNEL_NULL);

    *funcHandle = kernel;
    if (IS_SUPPORT_CHIP_FEATURE(dev->GetChipType(), RtOptionalFeatureType::RT_FEATURE_XPU)) {
        ret = progTmp->XpuSetKernelLiteralNameDevAddr(kernel, devId);
        ERROR_RETURN(ret, "Set xpu kernel literal name dev addr failed, retCode=%#x.", ret);
    }
    return RT_ERROR_NONE;
}

TIMESTAMP_EXTERN(rtBinaryUnLoad_DevMemRelease);
rtError_t Runtime::BinaryUnLoad(const Device* const device, Program* const prog) const
{
    TIMESTAMP_BEGIN(rtBinaryUnLoad_DevMemRelease);
    rtError_t ret = RT_ERROR_NONE;
    if (prog->GetBinBaseAddr(device->Id_()) != nullptr) {
        const uint32_t devSize = prog->LoadSize() + prog->GetPrefetchIncreaseSize(device);
        const uint32_t alignSize = (devSize + POOL_ALIGN_SIZE) & (~POOL_ALIGN_SIZE);
        // 使用 TryRelease 原子化 Contains + Release，消除 TOCTOU 竞争
        if ((device->GetKernelMemoryPool() != nullptr) &&
            device->GetKernelMemoryPool()->TryRelease(prog->GetBinBaseAddr(device->Id_()), alignSize)) {
            // 已通过内存池释放
        } else {
            Driver* const curDrv = device->Driver_();
            ret = curDrv->DevMemFree(prog->GetBinBaseAddr(device->Id_()), device->Id_());
        }
        ERROR_RETURN(ret, "Free svm mem free failed, retCode=%#x, dev_id=%u.", ret, device->Id_());
        prog->SetBinBaseAddr(nullptr, device->Id_());
        prog->SetBinAlignBaseAddr(nullptr, device->Id_());
    }

    ret = prog->FreeKernelLiteralNameDevMem(device);
    ERROR_RETURN(ret, "Fail to FreeKernelLiteralNameDevMem, retCode=%#x, dev_id=%u.", ret, device->Id_());

    // 此处考虑prog的释放，做log记录，不return
    ret = prog->ProcCpuKernelH2DMem(false, RtPtrToUnConstPtr<Device* const>(device));
    COND_PROC((ret != RT_ERROR_NONE), RT_LOG(RT_LOG_ERROR, "fail to free cpu so dev mem, retCode=%#x", ret));

    TIMESTAMP_END(rtBinaryUnLoad_DevMemRelease);
    return ret;
}

rtError_t Runtime::RegKernelLaunchFillFunc(const char* symbol, rtKernelLaunchFillFunc callback)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        symbol, RT_ERROR_INVALID_VALUE, "Registering the callback function for data filling during kernel startup");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        callback, RT_ERROR_INVALID_VALUE, "Registering the callback function for data filling during kernel startup");
    std::string symbolStr;
    (void)symbolStr.assign(RtPtrToPtr<const char_t*>(symbol));
    const std::unique_lock<std::mutex> regMapLock(mapMutex_);
    callbackMap_[symbolStr] = callback;
    RT_LOG(RT_LOG_INFO, "register callback finish, symbol:%s.", symbol);
    return RT_ERROR_NONE;
}

rtError_t Runtime::UnRegKernelLaunchFillFunc(const char* symbol)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        symbol, RT_ERROR_INVALID_VALUE, "Deregistering the callback function for data filling during kernel startup");
    std::string symbolStr;
    (void)symbolStr.assign(RtPtrToPtr<const char_t*>(symbol));
    const std::unique_lock<std::mutex> regMapLock(mapMutex_);
    (void)callbackMap_.erase(symbolStr);
    RT_LOG(RT_LOG_INFO, "unregister callback finish, symbol:%s.", symbol);
    return RT_ERROR_NONE;
}

rtError_t Runtime::ExeCallbackFillFunc(std::string symbol, void* cfgAddr, uint32_t size)
{
    RT_LOG(RT_LOG_DEBUG, "symbol:%s, cfgAddr:%p , cfg len:%u.", symbol.c_str(), cfgAddr, size);
    const std::unique_lock<std::mutex> regMapLock(mapMutex_);
    auto iter = callbackMap_.find(symbol);
    if (iter != callbackMap_.end()) {
        RT_LOG(RT_LOG_INFO, "ExeCallbackFillFunc start, symbol:%s", symbol.c_str());
        iter->second(cfgAddr, size);
        RT_LOG(RT_LOG_INFO, "ExeCallbackFillFunc end");
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetElfOffset(void* const elfData, const uint32_t elfLen, uint32_t* offset) const
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(elfData, RT_ERROR_INVALID_VALUE, "Obtaining the ElfData offset");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(offset, RT_ERROR_INVALID_VALUE, "Obtaining the ElfData offset");
    const int32_t error = GetEhSizeOffset(elfData, elfLen, offset);
    if (error != 0) {
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

// 调用方保证binFileName路径是realpath标准化之后的路径
rtError_t Runtime::GetKernelBinByFileName(
    const char_t* const binFileName, char_t** const buffer, uint64_t* length) const
{
    *length = 0U;
    std::ifstream file(binFileName, std::ios::binary | std::ios::in);
    COND_RETURN_AND_MSG_OUTER(
        !file.is_open(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1012, "Reading the operator binary file", binFileName,
        "binary file path",
        RtFmtMsg("The file does not exist or cannot be accessed, errno=%d, reason=%s", errno, strerror(errno)))

    const std::streampos begin = file.tellg();
    (void)file.seekg(0, std::ios::end);
    const std::streampos end = file.tellg();
    const uint64_t filelength = static_cast<uint64_t>(end - begin);
    if (filelength == 0U) {
        file.close();
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1014, RtFmtMsg("The operator binary file %s is empty", binFileName));
        return RT_ERROR_INVALID_VALUE;
    }

    *buffer = new (std::nothrow) char_t[filelength]();
    if (*buffer == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, filelength, "new");
        file.close();
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    (void)file.seekg(0, std::ios::beg);
    (void)file.read(*buffer, static_cast<int64_t>(filelength));
    if (!file) {
        DELETE_A(*buffer);
        file.close();
        return RT_ERROR_INVALID_VALUE;
    }
    *length = filelength;
    file.close();
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetEnvPath(std::string& binaryPath) const
{
    std::string libPath;
    const char_t* getPath = nullptr;
    MM_SYS_GET_ENV(MM_ENV_LD_LIBRARY_PATH, getPath);
    if (getPath == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE2002, "NULL", "LD_LIBRARY_PATH", "a valid path containing \"fwkacllib/lib64\"");
        return RT_ERROR_INVALID_VALUE;
    }

    libPath = getPath;
    const size_t mid = libPath.find("fwkacllib/lib64");
    if (mid == libPath.npos) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE2002, libPath, "LD_LIBRARY_PATH", "a valid path containing \"fwkacllib/lib64\"");
        return RT_ERROR_INVALID_VALUE;
    }
    size_t diff;
    const size_t find = libPath.find(":", mid);
    const size_t findr = libPath.rfind(":", mid);
    if ((find == libPath.npos) || (findr == libPath.npos)) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Failed to parse fwkacllib/lib64 path segment from LD_LIBRARY_PATH.");
        return RT_ERROR_INVALID_VALUE;
    }
    diff = find - findr;
    binaryPath = libPath.substr(findr + 1, diff - 1);
    binaryPath = binaryPath + "/";

    RT_LOG(RT_LOG_INFO, "path:%s", binaryPath.c_str());
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetKernelBin(const char_t* const binFileName, char_t** const buffer, uint32_t* length) const
{
    std::string binaryPath;
    const rtError_t ret = GetEnvPath(binaryPath);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "GetEnvPath failed");
        return ret;
    }

    binaryPath = binaryPath + binFileName;
    const std::string binRealPath = RealPath(binaryPath);
    if (binRealPath.empty()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1012, "Reading the operator binary file", binaryPath, "binary file path",
            "The path does not exist or cannot be accessed");
        return RT_ERROR_INVALID_VALUE;
    }

    RT_LOG(RT_LOG_INFO, "kernel bin full path:%s", binRealPath.c_str());
    uint64_t binaryLength = 0U;
    const rtError_t getBinRet = GetKernelBinByFileName(binRealPath.c_str(), buffer, &binaryLength);
    *length = static_cast<uint32_t>(binaryLength);
    return getBinRet;
}

rtError_t Runtime::GetBinBuffer(
    const rtBinHandle binHandle, const rtBinBufferType_t type, void** bin, uint32_t* binSize) const
{
    Program* const programHdl = static_cast<Program*>(binHandle);
    RT_LOG(
        RT_LOG_INFO, "Start to get bin buffer, bin handle %p, program id=%u, buffer type " RT_ENUM_LOG_FORMAT("%d"),
        binHandle, programHdl->Id_(), RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), RtBinBufferTypeToString(type)));
    *binSize = programHdl->GetBinarySize();
    if (type == RT_BIN_HOST_ADDR) {
        *bin = programHdl->GetBinary();
    } else if (type == RT_BIN_DEVICE_ADDR) {
        Context* curCtx = CurrentContext();
        CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
        const rtError_t ret = programHdl->CopySoAndNameToCurrentDevice();
        COND_RETURN_ERROR_MSG_INNER(
            ret != RT_ERROR_NONE, ret, "Copy bin to device failed device_id=%u, retCode=%#x.", curCtx->Device_()->Id_(),
            ret);
        *binSize = programHdl->LoadSize();
        *bin = RtPtrToUnConstPtr<void*>(programHdl->GetBinAlignBaseAddr(curCtx->Device_()->Id_()));
    } else {
        // do nothing
    }
    RT_LOG(RT_LOG_INFO, "Bin addr=%p, size=%uB", *bin, *binSize);
    return RT_ERROR_NONE;
}

rtError_t Runtime::FreeKernelBin(char_t* const buffer) const
{
    delete[] buffer;
    return RT_ERROR_NONE;
}

rtError_t Runtime::GetWatchDogDevStatus(uint32_t deviceId, rtDeviceStatus* deviceStatus)
{
    if (deviceId > RT_MAX_DEV_NUM) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Invalid deviceId=%u, range=[0, %u].", deviceId, RT_MAX_DEV_NUM);
        return RT_ERROR_DEVICE_ID;
    }
    const std::unique_lock<std::mutex> lk(watchDogDevStatusMutex_);
    *deviceStatus = RT_DEVICE_STATUS_NORMAL;
    for (uint32_t i = 0U; i < RT_MAX_TS_NUM; i++) {
        if (watchDogDevStatus_[deviceId][i] == RT_DEVICE_STATUS_ABNORMAL) {
            *deviceStatus = RT_DEVICE_STATUS_ABNORMAL;
            break;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::SetWatchDogDevStatus(const Device* device, rtDeviceStatus deviceStatus)
{
    if (device != nullptr) {
        const uint32_t deviceId = device->Id_();
        const uint32_t tsId = device->DevGetTsId();
        if ((deviceId > RT_MAX_DEV_NUM) || (tsId >= RT_MAX_TS_NUM)) {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Invalid deviceId=%u range=[0, %u], tsId=%u range=[0, %u).", deviceId, RT_MAX_DEV_NUM,
                tsId, RT_MAX_TS_NUM);
            return RT_ERROR_DEVICE_ID;
        }
        const std::unique_lock<std::mutex> lk(watchDogDevStatusMutex_);
        if ((watchDogDevStatus_[deviceId][tsId] != RT_DEVICE_STATUS_ABNORMAL) &&
            (deviceStatus == RT_DEVICE_STATUS_ABNORMAL)) {
            RT_LOG(RT_LOG_EVENT, "There is errInfo of devId=%u, tsId=%u", deviceId, tsId);
        }
        if (deviceStatus != RT_DEVICE_STATUS_NORMAL) {
            TrySaveAtraceLogs(device->GetAtraceEventHandle());
        }
        watchDogDevStatus_[deviceId][tsId] = deviceStatus;
        return RT_ERROR_NONE;
    } else {
        return RT_ERROR_DEVICE_NULL;
    }
}

void Runtime::ReadStreamSyncModeFromConfigIni(void)
{
    const char_t* env = nullptr;
    MM_SYS_GET_ENV(MM_ENV_ASCEND_LATEST_INSTALL_PATH, env);
    if ((env == nullptr) || (*env == '\0')) {
        RT_LOG(RT_LOG_WARNING, "Cannot read ASCEND_LATEST_INSTALL_PATH! using non esched mode");
        isStreamSyncEsched_ = false;
        return;
    }

    const std::string rtCfgFile("/runtime/conf/RuntimeConfig.ini");
    const std::string path(env);
    const std::string fileName = path + rtCfgFile;
    const std::string key("IsStreamSyncEschedMode=");

    int32_t valueStreamSyncEschedMode = 0;
    const bool ret = GetConfigIniValueInt32(fileName, key, valueStreamSyncEschedMode);
    isStreamSyncEsched_ = (ret && (valueStreamSyncEschedMode == 1)) ? true : false;
    RT_LOG(RT_LOG_INFO, "IsStreamSyncEschedMode=%d", isStreamSyncEsched_);
    return;
}

Context* Runtime::CurrentContext() const
{
    const ContextAccessMode accessMode =
        InnerThreadLocalContainer::IsInternalContextAccess() ? ContextAccessMode::INTERNAL : ContextAccessMode::USER;
    Context* const curCtx = InnerThreadLocalContainer::GetCurCtx();
    if (curCtx != nullptr) {
        return ContextManage::CheckContextIsValid(curCtx, accessMode) ? curCtx : nullptr;
    }

    RefObject<Context*>* const curRef = InnerThreadLocalContainer::GetCurRef();
    if (curRef != nullptr) {
        Context* const refCtx = curRef->GetPrimaryCtxCallBackFlag() ? curRef->GetVal(false) : curRef->GetVal();
        return ContextManage::CheckContextIsValid(refCtx, accessMode) ? refCtx : nullptr;
    }
    return nullptr;
}

Context* Runtime::CurrentContext(const bool isNeedSetDevice, int32_t deviceId) const
{
    Context* const curCtx = InnerThreadLocalContainer::GetCurCtx();
    if (curCtx != nullptr) {
        return curCtx;
    }

    RefObject<Context*>* const curRef = InnerThreadLocalContainer::GetCurRef();
    if (curRef != nullptr) {
        return curRef->GetPrimaryCtxCallBackFlag() ? curRef->GetVal(false) : curRef->GetVal();
    }

    // 异构场景不支持隐式setdevice
    if (RtIsHeterogenous()) {
        RT_LOG(RT_LOG_DEBUG, "current ctx is nullptr, Heterogeneous does not support set device.");
        return nullptr;
    }

    const int32_t defaultDeviceId = static_cast<int32_t>(GetDefaultDeviceId());
    const bool hasSetDefaultDevId = GetSetDefaultDevIdFlag();
    if (isNeedSetDevice && hasSetDefaultDevId) {
        if (deviceId == DEFAULT_DEVICE_ID) {
            // DEFAULT_DEVICE_ID代表无需校验deviceId是否和defaultDeviceID相等
            deviceId = defaultDeviceId;
        }

        if ((deviceId == defaultDeviceId) && (HaveDevice())) {
            const rtError_t error = ApiImpl_()->SetDevice(defaultDeviceId);
            if (error == RT_ERROR_NONE) {
                return InnerThreadLocalContainer::GetCurRef()->GetVal();
            }
        }
    }
    RT_LOG(RT_LOG_WARNING, "current ctx is nullptr!");
    return nullptr;
}

rtError_t Runtime::CheckDeviceIdIsValid(const int32_t devId)
{
    int32_t devCnt;
    Driver* const npuDrv = driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN_MSG(npuDrv, RT_ERROR_DRV_NULL);
    const rtError_t error = npuDrv->GetDeviceCount(&devCnt);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get device cnt failed, retCode=%#x", static_cast<uint32_t>(error));
    COND_RETURN_ERROR_MSG_INNER(
        devCnt < 0, RT_ERROR_INVALID_VALUE,
        "The device count %d obtained from the driver is invalid, valid device count must be at least 0.", devCnt);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (devId < 0) || ((devId >= devCnt) && (devCnt != 0)), RT_ERROR_DEVICE_ID, "Verifying the device ID validity",
        devId, "[0, " + std::to_string(devCnt) + ")");
    return RT_ERROR_NONE;
}

rtError_t Runtime::CheckCurCtxValid(const int32_t devId)
{
    if (Runtime::Instance()->GetSetDefaultDevIdFlag()) {
        Context* const curCtx = CurrentContext(true, devId);
        // 异构场景不校验context
        if (RtIsHeterogenous()) {
            RT_LOG(RT_LOG_DEBUG, "Heterogeneous mode does not check ctx.");
            return RT_ERROR_NONE;
        }
        CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    }
    return RT_ERROR_NONE;
}

rtError_t Runtime::InitAiCpuCnt()
{
    int64_t aicpuNum = DEFAULT_AICPU_INVALID_NUM;
    const drvError_t drvRet = halGetDeviceInfo(workingDev_, MODULE_TYPE_AICPU, INFO_TYPE_CORE_NUM, &aicpuNum);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] halGetDeviceInfo failed, drvRetCode=%u, module type=%s, info type=%s.",
            static_cast<uint32_t>(drvRet), ModuleTypeToString(MODULE_TYPE_AICPU).c_str(),
            InfoTypeToString(INFO_TYPE_CORE_NUM).c_str());
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    aicpuCnt_ = aicpuNum;
    RT_LOG(RT_LOG_DEBUG, "aicpuNum=%" PRId64, aicpuNum);
    return RT_ERROR_NONE;
}

driverType_t Runtime::GetDriverType(void) const
{
    const driverType_t drvType = NPU_DRIVER;
    return drvType;
}

void Runtime::StreamSyncEschedLock(void) { StreamSyncEschedMutex_.lock(); }

void Runtime::StreamSyncEschedUnLock(void) { StreamSyncEschedMutex_.unlock(); }

void Runtime::SetGlobalErr(const rtError_t errcode) const
{
    InnerThreadLocalContainer::SetGlobalErr(errcode);
    ContextManage::SetGlobalErrToCtx(errcode);
}

rtError_t Runtime::GetNpuDeviceCnt(int32_t& cnt)
{
    const auto npuDrv = driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN_MSG(npuDrv, RT_ERROR_API_NULL);
    int32_t tmpCnt = 1;
    const rtError_t error = npuDrv->GetDeviceCount(&tmpCnt);
    if (error == RT_ERROR_NONE) {
        cnt = tmpCnt;
    }
    return error;
}

rtError_t Runtime::CreateReportRasThread()
{
    const std::lock_guard<std::mutex> lk(hbmRasMtx_);
    // 仅创建一个线程用于上报ras
    if (hbmRasThread_ != nullptr) {
        return RT_ERROR_NONE;
    }

    void* const reportRas = ValueToPtr(THREAD_REPORTRAS);
    constexpr const char_t* threadName = "REPORT_RAS";
    hbmRasThread_.reset(OsalFactory::CreateThread(threadName, &ras_, reportRas));
    COND_RETURN_AND_MSG_OUTER(
        hbmRasThread_ == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, OsalFactory::GetThreadObjectSize(),
        "new");
    hbmRasThreadRunFlag_ = true;
    const int32_t error = hbmRasThread_->Start();
    if (error != EN_OK) {
        hbmRasThreadRunFlag_ = false;
        hbmRasThread_.reset(nullptr);
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "CreateReportRasThread failed, hbmRasThread start failed. error=%d.", error);
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    RT_LOG(RT_LOG_EVENT, "Start report ras thread success!");
    return RT_ERROR_NONE;
}

void Runtime::DestroyReportRasThread(void)
{
    const std::lock_guard<std::mutex> lk(hbmRasMtx_);
    if (hbmRasThread_ != nullptr) {
        hbmRasThreadRunFlag_ = false;
        hbmRasThread_->Join();
        RT_LOG(RT_LOG_EVENT, "Join report ras thread OK.");
        hbmRasThread_.reset(nullptr);
    }
}

void RuntimeRas::Run(const void* const param)
{
    UNUSED(param);
    Runtime::Instance()->ReportRasRun();
}

void Runtime::ReportRasRun(void)
{
    if (!IS_SUPPORT_CHIP_FEATURE(GetChipType(), RtOptionalFeatureType::RT_FEATURE_DFX_REPORT_RAS)) {
        RT_LOG(RT_LOG_WARNING, "ChipType %d does not support RAS reporting.", static_cast<int32_t>(GetChipType()));
        return;
    }
    GlobalStateManager::GetInstance().IncBackgroundThreadCount(__func__);
    while (hbmRasThreadRunFlag_ && !isExiting_ && threadGuard_->GetMonitorStatus()) {
        GlobalStateManager::GetInstance().BackgroundThreadWaitIfLocked(__func__);
        if ((hbmRasProcFlag_ != HBM_RAS_END) && (hbmRasProcFlag_ != HBM_RAS_NOT_SUPPORT)) {
            ReportHBMRasProc();
        }
        if (pageFaultSupportFlag_) {
            ReportPageFaultProc();
        }
        ReportUBMemRasProc();
        std::this_thread::sleep_for(std::chrono::milliseconds(RAS_QUERY_INTERVAL));
    }
    GlobalStateManager::GetInstance().DecBackgroundThreadCount(__func__);
    RT_LOG(RT_LOG_EVENT, "Report ras thread exits normally!");
}

void Runtime::ProcHBMRas(const uint32_t devId)
{
    RT_LOG(RT_LOG_ERROR, "ProcHBMRas start, device_id=%u.", devId);

    DevDynInfoProcFunc func{};
    if ((GET_DEV_INFO_PROC_FUNC(GetChipType(), func) == RT_ERROR_NONE) && (func.devHitBlackListErrors != nullptr) &&
        func.devHitBlackListErrors(devId)) {
        return;
    }

    // wait next cycle, check cqe error
    rtDeviceStatus deviceStatus = RT_DEVICE_STATUS_NORMAL;
    rtError_t error = GetWatchDogDevStatus(devId, &deviceStatus);
    RT_LOG(RT_LOG_ERROR, "get WatchDogDevStatus, ret=%s.", DeviceStatusToString(deviceStatus).c_str());
    if (error == RT_ERROR_NONE && deviceStatus == RT_DEVICE_STATUS_NORMAL) {
        RtHbmRasInfo rasInfo = {};
        rasInfo.eventId = HBM_ECC_EVENT_ID;
        error = NpuDriver::GetRasSyscnt(devId, &rasInfo);
        COND_RETURN_VOID((error != RT_ERROR_NONE), "get syscnt fail, ret=%u.", error);
        constexpr uint64_t offset = 200U * 1000U;
        constexpr uint64_t freqUs = static_cast<uint64_t>(RT_CHIP_CLOUD_V2_TIMESTAMP_FREQ) / 1000U;
        uint64_t timeUs = rasInfo.sysCnt / freqUs;
        timeUs = (timeUs > offset) ? timeUs - offset : timeUs;
        SetRasInfo(devId, timeUs);
        // all context enter context fail mode
        ContextManage::SetGlobalFailureErr(devId, RT_ERROR_MEM_RAS_ERROR);
        ContextManage::DeviceSetFaultType(devId, DeviceFaultType::HBM_UCE_ERROR);
        RT_LOG(RT_LOG_ERROR, "get syscnt, device_id=%u, time us=%" PRIu64 ".", devId, timeUs);
        RT_LOG_CALL_MSG(
            ERR_MODULE_DRV, "HBM MULTI BIT ECC, Uncorrectable ECC, device_id=%u, event_id=0x%x, time us=%" PRIu64 ".",
            devId, HBM_ECC_EVENT_ID, timeUs);
    }
}

static const char_t* GetEventAssertDesc(const uint8_t assertion)
{
    struct AssertDesInfo {
        uint8_t assert;
        const char_t* name;
    };

    enum RtAssertType : uint8_t {
        EVENT_RESUME = 0U,
        EVENT_OCCUR = 1U,
        ONE_TIME_EVENT = 2U,
    };
    const AssertDesInfo assertDesc[] = {
        {EVENT_RESUME, "Event resume"}, {EVENT_OCCUR, "Event occur"}, {ONE_TIME_EVENT, "One time event"}};

    for (uint32_t i = 0U; i < sizeof(assertDesc) / sizeof(AssertDesInfo); i++) {
        if (assertDesc[i].assert == assertion) {
            return assertDesc[i].name;
        }
    }
    return "unknown";
}

void Runtime::ReportHBMRasProc(void)
{
    if (hbmRasProcFlag_ == HBM_RAS_WAIT_PROC) {
        for (uint32_t i = 0U; hbmRasThreadRunFlag_ == true && i < (RAS_QUERY_MAX_COUNT - 1U); i++) {
            Device* dev = GetDevice(rasInfo_.devId, 0U, false);
            if (dev != nullptr && !dev->IsDeviceRelease()) {
                if (dev->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT) {
                    hbmRasProcFlag_ = HBM_RAS_WORKING;
                    RT_LOG(
                        RT_LOG_INFO, "device_id=%u is in the fast recovery phase and does not need to handle hbm ras.",
                        rasInfo_.devId);
                    break;
                }
                RT_LOG(RT_LOG_DEBUG, "wake up the recycle thread to receive cqe.");
                dev->WakeUpRecycleThread();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(RAS_QUERY_INTERVAL));
        }
        ProcHBMRas(rasInfo_.devId);
        hbmRasProcFlag_ = HBM_RAS_WORKING;
        return;
    }

    rtDmsEventFilter filter;
    filter.filterFlag =
        static_cast<uint64_t>(RT_DSM_EVENT_FILTER_FLAG_PID) | static_cast<uint64_t>(RT_DSM_EVENT_FILTER_FLAG_EVENT_ID);
    filter.eventId = HBM_ECC_NOTIFY_EVENT_ID;
    rtDmsFaultEvent dmsEvent;
    // read dmsEvent, if assertion, change flag to wait proc
    const rtError_t error = NpuDriver::ReadFaultEvent(-1, READ_FAULT_EVENT_TIMEOUT, &filter, &dmsEvent);
    if (error == RT_ERROR_DRV_NO_RESOURCES) {
        hbmRasProcFlag_ = HBM_RAS_END;
        RT_LOG(RT_LOG_EVENT, "read fault event drv no resources");
    } else if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
        hbmRasProcFlag_ = HBM_RAS_NOT_SUPPORT;
        RT_LOG(RT_LOG_EVENT, "Reading fault events is not supported");
    } else if (error == RT_ERROR_NONE && dmsEvent.eventId == HBM_ECC_NOTIFY_EVENT_ID) {
        RT_LOG(
            RT_LOG_ERROR, "get fault event, device_id=%u, assert=%u[%s], event_id=0x%x.", dmsEvent.deviceId,
            dmsEvent.assertion, GetEventAssertDesc(dmsEvent.assertion), dmsEvent.eventId);
        hbmRasProcFlag_ = HBM_RAS_WAIT_PROC;
        Device* dev = GetDevice(dmsEvent.deviceId, 0U);
        if (dev != nullptr) {
            dev->SetDeviceRas(true);
        }
        SetRasInfo(dmsEvent.deviceId, 0U);
    } else {
        // no op
    }
}

static void ProcUBMemNetworkException(const uint32_t devId, const rtDmsFaultEvent* faultEventInfo, uint32_t eventCount)
{
    static std::array<uint64_t, RT_MAX_DEV_NUM> lastReportTime = {};
    for (uint32_t faultIndex = 0U; faultIndex < eventCount; faultIndex++) {
        if ((faultEventInfo[faultIndex].eventId == UB_MEM_NETWORK_EXCEPTION_EVENT_ID) &&
            (faultEventInfo[faultIndex].alarmRaisedTime > lastReportTime[devId])) {
            lastReportTime[devId] = faultEventInfo[faultIndex].alarmRaisedTime;
            if (ContextManage::DeviceSetFaultTypeIfNoError(devId, DeviceFaultType::L3_PORT_ERROR)) {
                ContextManage::SetGlobalFailureErr(devId, RT_ERROR_L3_PORT_ERROR);
                RT_LOG(
                    RT_LOG_INFO, "set fault type for ub mem, device id=%u, event id=0x%x.", devId,
                    faultEventInfo[faultIndex].eventId);
            }
            break;
        }
    }
}

void Runtime::ReportUBMemRasProc()
{
    std::vector<rtDmsFaultEvent> faultEventInfo(RAS_GET_MAX_NUM, rtDmsFaultEvent{});
    for (uint32_t devId = 0U; devId < RT_MAX_DEV_NUM; devId++) {
        Device* dev = GetDevice(devId, 0U, false);
        if (dev == nullptr || dev->IsDeviceRelease()) {
            continue;
        }
        uint32_t eventCount = 0U;
        const rtError_t error = GetDeviceFaultEvents(devId, &faultEventInfo[0U], eventCount, false);
        if (error != RT_ERROR_NONE) {
            continue;
        }
        ProcUBMemNetworkException(devId, &faultEventInfo[0U], eventCount);
    }
}

void Runtime::ReportPageFaultProc(void)
{
    mmTimeval time = {};
    (void)mmGetTimeOfDay(&time, nullptr);
    const uint64_t currentTime =
        (static_cast<uint64_t>(time.tv_sec) * RT_MS_PER_S) + (static_cast<uint64_t>(time.tv_usec) / RT_US_TO_MS);
    for (uint32_t i = 0U; i < RT_MAX_DEV_NUM; i++) {
        auto& refObj = devices_[i];
        for (uint32_t j = 0U; j < tsNum_; j++) {
            if (refObj[j].GetRef() == 0ULL) {
                continue;
            }
            Device* const device = refObj[j].GetVal();
            if (device == nullptr) {
                continue;
            }
            uint32_t value = 0U;
            const rtError_t error = NpuDriver::GetPageFaultCount(device->Id_(), &value);
            if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
                pageFaultSupportFlag_ = false;
                RT_LOG(RT_LOG_EVENT, "pageFaultSupportFlag_=%d.", pageFaultSupportFlag_);
                return;
            } else if ((error == RT_ERROR_NONE) && (value != 0) && (device->GetPageFaultBaseCnt() == 0)) {
                device->SetPageFaultBaseCnt(value);
                device->SetPageFaultBaseTime(currentTime);
                continue;
            } else {
                // no op
            }
            COND_RETURN_VOID((error != RT_ERROR_NONE), "Get page fault count fail, ret=%u.", error);
            // value翻转异常场景
            if (value < device->GetPageFaultBaseCnt()) {
                device->SetPageFaultBaseCnt(value);
                device->SetPageFaultBaseTime(currentTime);
                continue;
            }
            const uint32_t pageFaultCnt = value - device->GetPageFaultBaseCnt();
            if (pageFaultCnt > PAGE_FAULT_CNT_THRESHOLD) {
                if ((currentTime - device->GetPageFaultBaseTime()) >= PAGE_FAULT_TIME_THRESHOLD) {
                    RT_LOG(
                        RT_LOG_ERROR,
                        "Page fault count exceeds the limit, drv devId=%u, current page fault count=%u, threshold=%u.",
                        device->Id_(), pageFaultCnt, PAGE_FAULT_CNT_THRESHOLD);
                    ProcPageFault(device, pageFaultCnt);
                }
            }
        }
    }
}

// 仅限于pagefault上报
void Runtime::ProcPageFault(Device* const device, const uint32_t value)
{
    const uint32_t devId = device->Id_();
    rtDeviceStatus deviceStatus = RT_DEVICE_STATUS_NORMAL;
    const rtError_t error = GetWatchDogDevStatus(devId, &deviceStatus);
    RT_LOG(
        RT_LOG_ERROR, "ProcPageFault start, drv devId=%u, get WatchDogDevStatus, ret=%s.", devId,
        DeviceStatusToString(deviceStatus).c_str());
    if (error == RT_ERROR_NONE && deviceStatus == RT_DEVICE_STATUS_NORMAL) {
        device->SetDevicePageFault(true);
        RT_LOG(RT_LOG_ERROR, "PageFault occurred, drv devId=%u, current page fault count=%u.", devId, value);
    }
    pageFaultSupportFlag_ = false;
}

rtError_t Runtime::SaveModelAllDataToHost(void)
{
    rtError_t ret = RT_ERROR_NONE;
    Runtime* const rt = Runtime::Instance();
    Driver* devDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);
    for (const auto& node : moduleBackupList_) {
        auto tempDrv = (node->drv == nullptr ? devDrv : node->drv);
        RT_LOG(
            RT_LOG_DEBUG, "device_id=%u, backup devAddr=0x%llx len=%" PRIu64, node->devId, node->devAddr,
            node->memSize);
        ret = tempDrv->MemCopySync(
            static_cast<void*>(node->hostAddr), node->memSize, node->devAddr, node->memSize, RT_MEMCPY_DEVICE_TO_HOST);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "MemCopySync fail! src=0x%llx, dst=0x%llx, len=%luB.", node->devAddr, node->hostAddr,
                node->memSize);
            DeleteModuleBackupPoint();
            break;
        }
    }
    return ret;
}

rtError_t Runtime::SaveModuleAicpuInfo(const Module* const module, const uint32_t devId, Driver* curDrv)
{
    void* soNameBase = nullptr;
    void* kernelNameBase = nullptr;
    uint32_t soNameSize = 0U;
    uint32_t kenelNameSize = 0U;
    rtError_t ret = RT_ERROR_NONE;

    module->GetAicpuLoadInfo(&soNameBase, &soNameSize, &kernelNameBase, &kenelNameSize);

    // back aicpu so name
    std::unique_ptr<ModuleMemInfo> soNameMemInfo(
        std::make_unique<ModuleMemInfo>(devId, soNameSize, soNameBase, curDrv, false));
    COND_PROC(soNameMemInfo == nullptr, ret = RT_ERROR_MEMORY_ALLOCATION);
    COND_RETURN_AND_MSG_OUTER(
        soNameMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
    COND_PROC(soNameBase != nullptr, moduleBackupList_.push_back(std::move(soNameMemInfo)));

    // backup aicpu kernel info
    std::unique_ptr<ModuleMemInfo> kernelNameMemInfo(
        std::make_unique<ModuleMemInfo>(devId, kenelNameSize, kernelNameBase, curDrv, false));
    COND_PROC(kernelNameMemInfo == nullptr, ret = RT_ERROR_MEMORY_ALLOCATION);
    COND_RETURN_AND_MSG_OUTER(
        kernelNameMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
    COND_PROC(kernelNameBase != nullptr, moduleBackupList_.push_back(std::move(kernelNameMemInfo)));

    return ret;
}

rtError_t Runtime::SaveModuleDataInfoToList(Program* prog)
{
    bool readonly = prog->IsReadOnly();
    for (uint32_t i = 0U; i < RT_MAX_DEV_NUM; i++) {
        if (prog->GetBinAlignBaseAddr(i) != nullptr) {
            // save program load addr
            std::unique_ptr<ModuleMemInfo> progMemInfo(
                std::make_unique<ModuleMemInfo>(i, prog->LoadSize(), prog->GetBinAlignBaseAddr(i), nullptr, readonly));
            COND_RETURN_AND_MSG_OUTER(
                progMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
            moduleBackupList_.push_back(std::move(progMemInfo));
        }

        const std::map<std::string, void*>& soNameDevAddrMap = prog->GetSoNameDevAddrMap(i);
        for (const auto& iter : soNameDevAddrMap) {
            const std::string& soName = iter.first;
            void* soNameDevAddr = iter.second;
            if (soNameDevAddr != nullptr) {
                std::unique_ptr<ModuleMemInfo> progMemInfo(
                    std::make_unique<ModuleMemInfo>(i, soName.size() + 1U, soNameDevAddr, nullptr, false));
                COND_RETURN_AND_MSG_OUTER(
                    progMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo),
                    "new");
                moduleBackupList_.push_back(std::move(progMemInfo));
                RT_LOG(
                    RT_LOG_INFO, "prog id=%u, soName=%s, soNameDevAddr=%p", prog->Id_(), soName.c_str(), soNameDevAddr);
            }
        }

        const std::map<std::string, void*>& funcNameDevAddrMap = prog->GetFuncNameDevAddrMap(i);
        for (const auto& iter : funcNameDevAddrMap) {
            const std::string& funcName = iter.first;
            void* funcNameDevAddr = iter.second;
            if (funcNameDevAddr != nullptr) {
                std::unique_ptr<ModuleMemInfo> progMemInfo(
                    std::make_unique<ModuleMemInfo>(i, funcName.size() + 1, funcNameDevAddr, nullptr, false));
                COND_RETURN_AND_MSG_OUTER(
                    progMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo),
                    "new");
                moduleBackupList_.push_back(std::move(progMemInfo));
                RT_LOG(
                    RT_LOG_INFO, "prog id=%u, funcName=%s, funcNameDevAddr=%p", prog->Id_(), funcName.c_str(),
                    funcNameDevAddr);
            }
        }
    }

    for (const auto iter : prog->GetCtxMap()) {
        COND_PROC(iter.first == nullptr, break);

        Context* const dereferenceCtx = iter.second;
        Module* const module = dereferenceCtx->GetModuleWithoutCreate(prog);
        COND_PROC(module == nullptr, break);

        Driver* curDrv = dereferenceCtx->Device_()->Driver_();
        const uint32_t devId = dereferenceCtx->Device_()->Id_();
        const void* devAddr = module->GetBaseAddr();
        uint32_t memSize = module->GetBaseAddrSize();
        // The address in the module may be the same as that in the prog.
        std::unique_ptr<ModuleMemInfo> kernelMemInfo(
            std::make_unique<ModuleMemInfo>(devId, memSize, devAddr, curDrv, readonly));
        COND_RETURN_AND_MSG_OUTER(
            kernelMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
        COND_PROC(
            (prog->GetBinAlignBaseAddr(devId) != devAddr && prog->LoadSize() != memSize),
            moduleBackupList_.push_back(std::move(kernelMemInfo)));

        rtError_t ret = SaveModuleAicpuInfo(module, devId, curDrv);
        COND_PROC(ret != RT_ERROR_NONE, return ret);
    }

    return RT_ERROR_NONE;
}

rtError_t Runtime::SaveModule(void)
{
    rtError_t ret = RT_ERROR_NONE;
    Runtime* const rt = Runtime::Instance();
    ObjAllocator<RefObject<Program*>>* programAllocator = rt->GetProgramAllocator();
    NULL_PTR_RETURN_MSG(programAllocator, RT_ERROR_PROGRAM_BASE);

    COND_PROC(moduleBackupList_.empty() == false, DeleteModuleBackupPoint());

    RefObject<Program*>** progPool = programAllocator->GetObjAllocatorPool();
    NULL_PTR_RETURN_MSG(progPool, RT_ERROR_PROGRAM_BASE);

    std::mutex* progMtx = programAllocator->GetObjAllocatorMutex();
    NULL_PTR_RETURN_MSG(progMtx, RT_ERROR_PROGRAM_BASE);

    const uint32_t poolNum = Runtime::maxProgramNum_ / DEFAULT_PROGRAM_NUMBER;

    for (uint32_t i = 0; i < poolNum; i++) {
        COND_PROC(progPool[i] == nullptr, continue);

        std::function<void()> const errRecycle = [ret, this]() {
            if (ret != RT_ERROR_NONE) {
                this->moduleBackupList_.clear();
            }
        };
        ScopeGuard tskErrRecycle(errRecycle);
        const std::lock_guard<std::mutex> lk(progMtx[i]);

        const uint32_t baseId = programAllocator->AccumulatePoolCount(i);
        for (uint32_t index = baseId; index < baseId + DEFAULT_PROGRAM_NUMBER; index++) {
            RefObject<Program*>* const refObj = programAllocator->GetDataToItemApplied(index);
            COND_PROC(refObj == nullptr, continue);

            const uint64_t refObjValue = refObj->GetRef();
            COND_PROC(refObjValue == 0, continue);

            Program* prog = refObj->GetVal(false);
            COND_PROC(prog == nullptr, continue);

            RT_LOG(RT_LOG_DEBUG, "prog ctx cnt=%u, prog id=%u", prog->GetCtxMap().size(), prog->Id_());
            ret = SaveModuleDataInfoToList(prog);
            COND_PROC(ret != RT_ERROR_NONE, return ret);
        }
    }

    ret = SaveModelAllDataToHost();
    return ret;
}

rtError_t Runtime::RestoreModule(void) const
{
    rtError_t ret = RT_ERROR_NONE;
    RT_LOG(RT_LOG_DEBUG, "backup begin");
    for (const auto& node : moduleBackupList_) {
        void* devAddr = const_cast<void*>(node->devAddr);
        const uint32_t memSize = static_cast<uint32_t>(node->memSize);
        void* hostAddr = static_cast<void*>(node->hostAddr);
        Device* device = const_cast<Runtime*>(this)->GetDevice(node->devId, 0U);
        COND_PROC((device == nullptr), return RT_ERROR_DEVICE_NULL);
        rtError_t error;
        // 使用 GetPoolMemInfo 原子化查询，避免 TOCTOU 竞争
        PoolMemInfo poolInfo = device->GetKernelMemoryPool()->GetPoolMemInfo(devAddr);
        if (poolInfo.found) {
            error = Program::BinaryPoolMemCopySync(
                devAddr, static_cast<uint32_t>(memSize), hostAddr, device, node->readonly);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "BinaryPoolMemCopySync failed, device_id=%u, src=%p, dest=%p, len=%uB.",
                node->devId, hostAddr, devAddr, memSize);
        } else {
            const uint32_t adviseSize = static_cast<uint32_t>(node->memSize + INSTR_ALIGN_SIZE);
            error = Program::BinaryMemCopySync(
                devAddr, adviseSize, static_cast<uint32_t>(memSize), hostAddr, device, node->readonly);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "BinaryMemCopySync failed, device_id=%u, src=%p, dest=%p, len=%uB.",
                node->devId, hostAddr, devAddr, memSize);
        }

        RT_LOG(RT_LOG_DEBUG, "baseAddr=0x%llx, hostMem=0x%llx.", devAddr, hostAddr);
    }
    RT_LOG(RT_LOG_DEBUG, "backup work finish");
    return ret;
}

void Runtime::DeleteModuleBackupPoint(void)
{
    RT_LOG(RT_LOG_DEBUG, "Delete begin");
    moduleBackupList_.clear();
    RT_LOG(RT_LOG_DEBUG, "Delete finish");
}

bool Runtime::JudgeNeedSubscribe(const uint64_t threadId, Stream* stm, const uint32_t deviceId)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, false);
    return cbSubscribe_->JudgeNeedSubscribe(threadId, stm, deviceId);
}

rtError_t Runtime::SubscribeCallback(const uint64_t threadId, Stream* stm, void* evtNotify)
{
    NULL_PTR_RETURN_MSG(cbSubscribe_, RT_ERROR_SUBSCRIBE_NULL);
    const rtError_t error = cbSubscribe_->SubscribeCallback(threadId, stm, evtNotify);
    ERROR_RETURN(
        error, "SubscribeCallback failed, stream_id=%d, threadId=%" PRIu64 ", retCode=%#x.", stm->Id_(), threadId,
        static_cast<uint32_t>(error));
    stm->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_RUNTIME);
    return error;
}

rtError_t Runtime::SetSimdPrintFifoSize(uint32_t val)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (val < SIMD_MIN_FIFO_PRINTF_SIZE || val > MAX_FIFO_PRINTF_SIZE), RT_ERROR_INVALID_VALUE,
        "Setting the size of the printf space for the AI Core in SIMD scenarios", val,
        RtFmtMsg("[%u, %u]", SIMD_MIN_FIFO_PRINTF_SIZE, MAX_FIFO_PRINTF_SIZE));
    uint32_t assignVal = (val + PRINTF_FIFO_ASSIGN - 1U) / PRINTF_FIFO_ASSIGN * PRINTF_FIFO_ASSIGN;
    printblockLen_ = assignVal;
    RT_LOG(RT_LOG_DEBUG, "Set simd printf fifo size succ, origin val=%u, assign val=%u", val, printblockLen_);
    return RT_ERROR_NONE;
}

rtError_t Runtime::SetSimtPrintFifoSize(uint32_t val)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (val < SIMT_MIN_FIFO_PRINTF_SIZE || val > MAX_FIFO_PRINTF_SIZE), RT_ERROR_INVALID_VALUE,
        "Setting the size of the printf space for the AI Core in SIMT scenarios", val,
        RtFmtMsg("[%u, %u]", SIMT_MIN_FIFO_PRINTF_SIZE, MAX_FIFO_PRINTF_SIZE));
    uint32_t assignVal = (val + PRINTF_FIFO_ASSIGN - 1U) / PRINTF_FIFO_ASSIGN * PRINTF_FIFO_ASSIGN;
    simtPrintLen_ = assignVal;
    RT_LOG(RT_LOG_DEBUG, "Set simt printf fifo size succ, origin val=%u, assign val=%u", val, simtPrintLen_);
    return RT_ERROR_NONE;
}

uint32_t GetRuntimeStreamNum(void)
{
    Runtime* rt = Runtime::Instance();
    if ((rt != nullptr) &&
        IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_STREAM_EXTENSION)) {
        const DevProperties& stmProps = rt->GetCurChipProperties();
        RT_LOG(RT_LOG_DEBUG, "StreamCnt=%u", stmProps.rsvAicpuStreamNum);
        return stmProps.maxAllocStreamNum + stmProps.rsvAicpuStreamNum;
    }
    RT_LOG(RT_LOG_DEBUG, "StreamCnt=%u", 3U * 1024U);
    return 3072U;
}

Stream* Runtime::GetCurStream(Stream* const stm) const
{
    if (stm == nullptr && IS_SUPPORT_CHIP_FEATURE(GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        Context* curCtx = CurrentContext();
        CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, nullptr);
        return curCtx->DefaultStream_();
    }
    return stm;
}

rtError_t Runtime::GetDeviceCount(int32_t* const cnt)
{
    if (!isSetVisibleDev) {
        return facadeDriver_.GetDeviceCount(cnt);
    }

    rtError_t error = RT_ERROR_NONE;
    switch (retType) {
        case RT_ALL_DATA_OK:
            *cnt = static_cast<int32_t>(userDeviceCnt);
            break;
        case RT_GET_DRIVER_ERROR:
            DRV_ERROR_PROCESS(
                DRV_ERROR_NO_DEVICE, "[drv api] drvGetDevNum failed: drvRetCode=%d!",
                static_cast<int32_t>(DRV_ERROR_NO_DEVICE));
            error = RT_GET_DRV_ERRCODE(DRV_ERROR_NO_DEVICE);
            break;
        case RT_ALL_DUPLICATED_ERROR:
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE2002, inputDeviceStr, "ASCEND_RT_VISIBLE_DEVICES", "Cannot be duplicated");
            error = RT_ERROR_DRV_NO_DEVICE;
            break;
        case RT_ALL_ORDER_ERROR:
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE2002, inputDeviceStr, "ASCEND_RT_VISIBLE_DEVICES", "configured in ascending order");
            error = RT_ERROR_DRV_NO_DEVICE;
            break;
        case RT_ALL_DATA_ERROR:
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE2002, inputDeviceStr, "ASCEND_RT_VISIBLE_DEVICES",
                "[0, " + std::to_string(deviceCnt) + ")");
            error = RT_ERROR_DRV_NO_DEVICE;
            break;
        default:
            break;
    }
    return error;
}

RuntimeProfApiData* Runtime::GetRuntimeReportProfApiData() const
{
    if ((profiler_ == nullptr) || (!profiler_->GetApiProfEnable())) {
        return nullptr;
    }
    ProfApiContext* const profApiContext = profiler_->GetTopProfApiContext();
    if ((profApiContext == nullptr) || (!profApiContext->needReport)) {
        return nullptr;
    }
    return &(profApiContext->apiData);
}

namespace {
uint16_t GetProfileDeviceId(const Runtime* const rtInstance)
{
    int32_t curDeviceId = 0;
    const rtError_t error = rtInstance->GetCurrentDeviceId(&curDeviceId);
    if ((error == RT_ERROR_NONE) && (curDeviceId >= 0) && (curDeviceId <= static_cast<int32_t>(UINT16_MAX))) {
        return static_cast<uint16_t>(curDeviceId);
    }
    return static_cast<uint16_t>(UINT16_MAX);
}
} // namespace

rtError_t Runtime::GetCurrentDeviceId(int32_t* const devId) const
{
    Context* const curCtx = CurrentContext();
    const bool flag = ContextManage::CheckContextIsValid(curCtx);
    if (!flag) {
        if (GetSetDefaultDevIdFlag()) {
            const uint32_t drvDeviceId = GetDefaultDeviceId();
            uint32_t deviceId = 0U;
            const rtError_t error = GetUserDevIdByDeviceId(drvDeviceId, &deviceId);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error,
                "Failed to convert the driver device ID %u to user device ID, retCode=%#x", drvDeviceId,
                static_cast<uint32_t>(error));
            *devId = static_cast<int32_t>(deviceId);
            return RT_ERROR_NONE;
        }
        return RT_ERROR_CONTEXT_NULL;
    }
    uint32_t deviceId = curCtx->UserDeviceId();
    rtError_t error = RT_ERROR_NONE;
    COND_PROC(deviceId == MAX_UINT32_NUM, error = GetUserDevIdByDeviceId(curCtx->Device_()->Id_(), &deviceId));
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Failed to convert the driver device ID %u to user device ID, retCode=%#x",
        curCtx->Device_()->Id_(), static_cast<uint32_t>(error));

    *devId = static_cast<int32_t>(deviceId);
    return RT_ERROR_NONE;
}

void Runtime::FillRuntimeMemMngExtInfo(
    const uint64_t address, const uint64_t size, const uint16_t memMngType, const uint32_t memoryType,
    const Stream* const stm) const
{
    RuntimeProfApiData* const profApiData = GetRuntimeReportProfApiData();
    if ((profApiData == nullptr) || (profApiData->extInfoCount >= RUNTIME_PROF_EXT_INFO_NUM)) {
        return;
    }

    RuntimeProfExtInfoItem& extInfoItem = profApiData->extInfos[profApiData->extInfoCount];
    extInfoItem.extInfoType = RT_PROFILE_TYPE_MEMMNG_INFO;
    extInfoItem.extInfo.memMngInfo.address = address;
    extInfoItem.extInfo.memMngInfo.size = size;
    extInfoItem.extInfo.memMngInfo.memoryType = memoryType;
    extInfoItem.extInfo.memMngInfo.memMngType = memMngType;
    extInfoItem.extInfo.memMngInfo.deviceId = GetProfileDeviceId(this);
    extInfoItem.extInfo.memMngInfo.streamId =
        (stm == nullptr) ? static_cast<uint32_t>(UINT32_MAX) : static_cast<uint32_t>(stm->Id_());
    extInfoItem.extInfo.memMngInfo.rsv = 0U;
    ++profApiData->extInfoCount;
}

void Runtime::CallApiBegin(const uint16_t profileType, const uint64_t dataSize, const uint16_t cpyDirection) const
{
    COND_RETURN_VOID(Profiler_() == nullptr, "profiler_ is nullptr");
    Profiler_()->CallApiBegin(profileType, dataSize, cpyDirection);
}

void Runtime::CallApiEnd(const rtError_t retCode, const uint32_t devId) const
{
    COND_RETURN_VOID(Profiler_() == nullptr, "profiler_ is nullptr");
    Profiler_()->CallApiEnd(retCode, devId);
}
} // namespace runtime
} // namespace cce
