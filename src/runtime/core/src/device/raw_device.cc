/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "common/enum_log.hpp"
#include "runtime/base.h"
#include "qos.hpp"
#include "raw_device.hpp"
#include "device_enum_desc.hpp"

#include <array>
#include <chrono>
#include "mmpa/mmpa_api.h"
#include "aicpu_dfx.hpp"
#include "device.hpp"
#include "device_snapshot.hpp"
#include "uma_arg_loader.hpp"
#include "runtime.hpp"
#include "context_manage.hpp"
#include "ctrl_stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "logic_sq_manage.hpp"
#include "program.hpp"
#include "module.hpp"
#include "api.hpp"
#include "driver/ascend_hal.h"
#include "task.hpp"
#include "device/device_error_proc.hpp"
#include "error_message_manage.hpp"
#include "enum_desc.hpp"
#include "thread_local_container.hpp"
#include "aicpu_err_msg.hpp"
#include "dvpp_grp.hpp"
#include "task_info.hpp"
#include "task_submit.hpp"
#include "event.hpp"
#include "ctrl_res_pool.hpp"
#include "npu_driver_dcache_lock.hpp"
#include "stream_factory.hpp"
#include "arg_loader_ub.hpp"
#include "stub_task.hpp"
#include "dev_info_manage.h"
#include "soc_info.h"
#include "notify.hpp"
#include "capture_model.hpp"
#include "device_sq_cq_pool.hpp"
#include "sq_addr_memory_pool.hpp"
#include "printf.hpp"
#include "parse_kernel_dfx_info.hpp"
#include "runtime_task_manager.h"
#include "maintenance_task.h"
#include "sq_exec_times_addr_task.h"
#include "timeout_set_task.h"
#include "aicpu_timeout_manager.h"

namespace cce {
namespace runtime {
constexpr uint32_t FREE_EVENT_QUEUE_SIZE = 64U * 1024U;
constexpr uint32_t SQ_ID_MEM_POOL_INIT_COUNT = 1024U;
constexpr uint32_t WAIT_PRINTF_THREAD_TIME_MAX = 1000U;
bool g_isAddrFlatDevice = false;

namespace {
constexpr char_t AICORE_SYNC_MATCH_CHECK_ENV[] = "ASCEND_AICORE_SYNC_MATCH_CHECK";
constexpr char_t AICORE_SYNC_MATCH_CHECK_ENABLE_VALUE = '1';
constexpr size_t AICORE_SYNC_MATCH_CHECK_ENV_BUFFER_SIZE = 2U;

void UnregisterDcacheLockOpProgram(Program*& program)
{
    if (program == nullptr) {
        return;
    }
    program->Dereference();
    program->SetUnRegisteringFlag();
    Runtime::Instance()->PutProgram(program, true);
    program = nullptr;
}
} // namespace

rtError_t Device::QueryC2cCtrlAddr(uint64_t* const addr, uint32_t* const len)
{
    const uint64_t cachedAddr = GetC2cCtrlAddr();
    const uint32_t cachedLen = GetC2cCtrlAddrLen();
    if ((cachedAddr != 0UL) && (cachedLen != 0U)) {
        *addr = cachedAddr;
        *len = cachedLen;
        return RT_ERROR_NONE;
    }

    const rtError_t error = Driver_()->GetC2cCtrlAddr(static_cast<int32_t>(Id_()), addr, len);
    if (error == RT_ERROR_NONE) {
        SetC2cCtrlAddr(*addr, *len);
    }
    return error;
}

RawDevice::RawDevice(const uint32_t devId)
    : GroupDevice(),
      primaryStream_(nullptr),
      ctrlStream_(nullptr),
      argLoader_(nullptr),
      ubArgLoader_(nullptr),
      modulesAllocator_(nullptr),
      deviceId_(devId),
      driver_(nullptr),
      engine_(nullptr),
      deviceStatus_(RT_ERROR_NONE),
      spmPool_(nullptr),
      eventPool_(nullptr),
      TTBR_(0U),
      SSID_(0U),
      TCR_(0U),
      l2buffer_(nullptr),
      chipType_(CHIP_END),
      onProfEnable_(false),
      tsId_(0U),
      taskFactory_(nullptr),
      kernelMemPoolMng_(nullptr),
      devProfStatus_(0U),
      streamSqCqManage_(nullptr),
      tschVersion_(0U),
      deviceErrorProc_(nullptr),
      errMsgObj_(nullptr),
      fastCqFlag_(true),
      dmaCpyUsedNum_(0U),
      phyChipId_(0),
      phyDieId_(0),
      sqVirtualArrBaseAddr_(nullptr),
      hcclStreamSize_(0U),
      noIndexHcclStmId(UINT32_MAX),
      isChipSupportRecycleThread_(false),
      isChipSupportEventThread_(false),
      lastUsagePoolTimeStamp_(mmGetTickCount()),
      simtStackPhyBase_(nullptr),
      simtStackPhyBaseAlign_(nullptr),
      eventExpandingPool_(nullptr),
      deviceSqCqPool_(nullptr),
      sqAddrMemoryOrder_(nullptr)
{
    const std::lock_guard<std::mutex> lk(GetHcclStreamIndexMutex());
    for (uint32_t i = 0; i < MAX_HCCL_STREAM_NUM; ++i) {
        hcclStream[i] = i;
    }

    captureModelExeInfoMap_.clear();
}

RawDevice::~RawDevice() noexcept
{
    const Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        return;
    }

    if (devInfoProcFuncCache_.ccProcFunc.devResourceRelease != nullptr) {
        devInfoProcFuncCache_.ccProcFunc.devResourceRelease(deviceId_);
    }

    ReleaseOwnedObjectsOnDestroy();
    DestroySyncArgs();
    ReleaseDriverResourcesOnDestroy();
    dCacheLockFlag_ = false;
    exceptionRegMap_.clear();
    captureModelExeInfoMap_.clear();
}

void RawDevice::ReleaseOwnedObjectsOnDestroy() noexcept
{
    DELETE_O(eventExpandingPool_);
    DELETE_O(deviceSqCqPool_);
    DELETE_O(eventPool_); // need free all id, may send task.
    DeleteStream(ctrlStream_);
    DELETE_O(ctrlRes_);
    DeleteStream(primaryStream_);
    ctrlSQ_.reset();
    DELETE_O(argLoader_);
    DELETE_O(ubArgLoader_);
    DELETE_O(spmPool_);
    DELETE_O(streamSqCqManage_);
    DELETE_O(logicSqManage_);
    DELETE_O(sqAddrMemoryOrder_);
    DELETE_O(kernelMemPoolMng_);
    DELETE_O(taskFactory_);
    DELETE_O(modulesAllocator_);
    DELETE_O(deviceErrorProc_);
    if (&DestroyAicpuErrMsg != nullptr) {
        DestroyAicpuErrMsg(errMsgObj_);
    }
    errMsgObj_ = nullptr;
    DELETE_O(engine_);
    if (&DestroyDeviceSnapshot != nullptr) {
        DestroyDeviceSnapshot(deviceSnapshot_);
    }
    deviceSnapshot_ = nullptr;
    DELETE_A(messageQueue_);
    DELETE_A(tschCapability_);
    DELETE_A(freeEvent_);
    DELETE_O(sqIdMemAddrPool_);
    resourceIdAllocator_.reset();
    jettyManager_.reset();
}

void RawDevice::ReleaseDriverResourcesOnDestroy() noexcept
{
    ReleaseSchedGate();
    if (driver_ != nullptr) {
        if (sqVirtualArrBaseAddr_ != nullptr) {
            (void)driver_->DevMemFree(sqVirtualArrBaseAddr_, deviceId_);
            sqVirtualArrBaseAddr_ = nullptr;
        }
        if (printfAddr_ != nullptr) {
            (void)driver_->DevMemFree(printfAddr_, deviceId_);
            printfAddr_ = nullptr;
        }
        if (simtPrintfAddr_ != nullptr) {
            (void)driver_->DevMemFree(simtPrintfAddr_, deviceId_);
            simtPrintfAddr_ = nullptr;
            simtPrintTlvCnt_.Set(0U);
        }
        if (aicpuPrintfAddr_ != nullptr) {
            (void)driver_->DevMemFree(aicpuPrintfAddr_, deviceId_);
            aicpuPrintfAddr_ = nullptr;
            aicpuPrintTlvCnt_.Set(0U);
        }
        (void)FreeSqExecTimesSvm();
        (void)driver_->DeviceClose(deviceId_, tsId_);
        driver_ = nullptr;
    }
}

rtError_t RawDevice::SetCurGroupInfo(void)
{
    rtError_t error = RT_ERROR_NONE;
    Context* ctx = nullptr;
    COND_RETURN_ERROR_MSG_INNER(
        (GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_DOWN)), RT_ERROR_DRV_ERR,
        "Device %u is unavailable.", Id_());

    if (deviceErrorProc_ != nullptr) {
        error = deviceErrorProc_->SendTaskToStopUseRingBuffer();
        ERROR_RETURN(error, "Send stop ringbuffer task failed, retCode=%#x.", static_cast<uint32_t>(error));
    }

    if (primaryStream_ != nullptr) {
        ctx = primaryStream_->Context_();
        rtError_t contextError = RT_ERROR_CONTEXT_NULL;
        if (!ContextManage::CheckContextIsValid(ctx, ContextAccessMode::INTERNAL, &contextError)) {
            RT_LOG(
                RT_LOG_WARNING,
                "Skip raw device default stream context rebinding because context is invalid, ctx=%p, retCode=%#x.",
                ctx, static_cast<uint32_t>(contextError));
            ctx = nullptr;
        }
        error = primaryStream_->TearDown();
        ERROR_RETURN(error, "Stream teardown failed, retCode=%#x.", static_cast<uint32_t>(error));
        DeleteStream(primaryStream_);
    }

    if (deviceErrorProc_ != nullptr) {
        error = deviceErrorProc_->DestroyDeviceRingBuffer();
        ERROR_RETURN(error, "Destroy ringbuffer failed, retCode=%#x.", static_cast<uint32_t>(error));
    }
    // 创建当前vf下的default stream，并设为当前设备的default stream
    uint32_t stmFlag = RT_STREAM_PRIMARY_FIRST_DEFAULT | RT_STREAM_PRIMARY_DEFAULT;
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        stmFlag =
            RT_STREAM_PRIMARY_FIRST_DEFAULT | RT_STREAM_PRIMARY_DEFAULT | RT_STREAM_FAST_LAUNCH | RT_STREAM_FAST_SYNC;
    }

    primaryStream_ = StreamFactory::CreateStream(this, 0U, stmFlag);
    COND_RETURN_AND_MSG_OUTER(primaryStream_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(Stream), "new");
    if (ctx != nullptr) {
        ctx->SetDefaultStream(primaryStream_);
    }

    error = primaryStream_->Setup();
    COND_PROC_RETURN_ERROR_MSG_INNER((error != RT_ERROR_NONE), error, DeleteStream(primaryStream_);
                                     , "The primary stream setup failed, retCode=0x%x.", static_cast<uint32_t>(error));

    RT_LOG(
        RT_LOG_INFO, "new primary Stream ok, Runtime_alloc_size %zu(bytes), stream_id=%d.", sizeof(Stream),
        primaryStream_->Id_());

    if (deviceErrorProc_ != nullptr) {
        error = deviceErrorProc_->CreateDeviceRingBufferAndSendTask();
        COND_PROC_RETURN_ERROR_MSG_INNER(
            (error != RT_ERROR_NONE) && (error != RT_ERROR_DRV_MEMORY), error, DeleteStream(primaryStream_);
            , "Failed to create ring buffer, errorcode = 0x%x.", static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t RawDevice::InitRawDriver()
{
    Runtime* const rt = Runtime::Instance();
    const driverType_t rawDrvType = rt->GetDriverType();
    Driver* const devDrv = rt->driverFactory_.GetDriver(rawDrvType);
    NULL_PTR_RETURN_MSG(devDrv, RT_ERROR_DRV_NULL);

    const rtError_t error = devDrv->DeviceOpen(deviceId_, tsId_, &SSID_);
    ERROR_RETURN(error, "Failed to open device, retCode=%#x, device_id=%u.", static_cast<uint32_t>(error), deviceId_);

    // fix drvMemGetAttribute bug
    isDrvSupportUserMem_ = NpuDriver::CheckIsSupportFeature(deviceId_, FEATURE_SVM_GET_USER_MALLOC_ATTR);

    isDrvSupportRegisterQueryAndGetAttr_ =
        NpuDriver::CheckIsSupportFeature(deviceId_, FEATURE_SVM_MEM_REGISTER_QUERY_AND_GET_ATTR);

    isDrvSupportPinRegister_ = NpuDriver::CheckIsSupportFeature(deviceId_, FEATURE_SVM_MEM_REGISTER_HOST_PINNED);

    driver_ = devDrv;
    return error;
}

rtError_t RawDevice::ResourceRestore()
{
    rtError_t ret = RT_ERROR_NONE;
    ret = GetStarsVersion();
    ERROR_RETURN(ret, "GetStarsVersion failed, ret=%#x, deviceId=%u", ret, deviceId_);

    if (deviceErrorProc_ != nullptr) {
        ret = deviceErrorProc_->RingBufferRestore();
    }
    ERROR_RETURN(ret, "RingBuffer restore failed, ret=%#x, deviceId=%u", ret, deviceId_);

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_DCACHE_LOCK_DOT_ALLOC_STACK)) {
        if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_16K_STACK)) {
            ret = Alloc32kStackAddrForDcache();
        } else {
            ret = AllocStackPhyBaseDavid();
        }
    }

    ERROR_RETURN(ret, "Alloc32kStackAddrForDcache failed, ret=%#x, deviceId=%u", ret, deviceId_);

    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_AICPUSD_LATER_PROCEDURE)) {
        ret = SendTopicMsgVersionToAicpu();
        ERROR_RETURN(ret, "Send topic msg version to aicpu failed, ret=%#x.", ret);
    }

    ret = UpdateTimeoutConfig();
    ERROR_RETURN(ret, "UpdateTimeoutConfig failed, ret=%#x, deviceId=%u", ret, deviceId_);

    Context* ctx = Runtime::Instance()->GetPriCtxByDeviceId(deviceId_, tsId_);
    CHECK_CONTEXT_VALID_WITH_RETURN(ctx, RT_ERROR_CONTEXT_NULL);
    ret = RegisterAndLaunchDcacheLockOp(ctx);
    ERROR_RETURN(ret, "RegisterAndLaunchDcacheLockOp failed, ret=%#x, deviceId=%u", ret, deviceId_);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::EventExpandingPoolRestore(void)
{
    if (eventExpandingPool_ == nullptr) {
        return RT_ERROR_NONE;
    }
    const rtError_t ret = eventExpandingPool_->ResetBufferForEvent();
    ERROR_RETURN(ret, "ResetBufferForEvent failed, ret=%#x, deviceId=%u", ret, deviceId_);
    return ret;
}

rtError_t RawDevice::ReOpen()
{
    rtError_t ret = driver_->HostDeviceClose(deviceId_);
    if (ret == RT_ERROR_DRV_NOT_SUPPORT) {
        return ret;
    }
    ERROR_RETURN(ret, "HostDeviceClose failed, ret=%#x, deviceId=%u", ret, deviceId_);

    // 重新拉起aicpu进程
    ret = Runtime::Instance()->StopAicpuExecutor(deviceId_, 0U, true);
    ERROR_RETURN(ret, "StopAicpuExecutor failed, ret=%#x, deviceId=%u", ret, deviceId_);
    ret = Runtime::Instance()->startAicpuExecutor(deviceId_, 0U);
    ERROR_RETURN(ret, "StartAicpuExecutor failed, ret=%#x, deviceId=%u", ret, deviceId_);

    // halDeviceOpen接口和halDeviceClose接口同时提供，此处不需要再判断RT_ERROR_DRV_NOT_SUPPORT
    ret = driver_->DeviceOpen(deviceId_, tsId_, &SSID_);
    ERROR_RETURN(ret, "Failed to open device, ret=%#x, deviceId=%u.", ret, deviceId_);
    driver_->SetAllocNumaTsSupported();
    return RT_ERROR_NONE;
}

void RawDevice::PushEvent(Event* const evt)
{
    std::unique_lock<std::mutex> taskLock(eventLock_);
    events_.insert(evt);
}

void RawDevice::RemoveEvent(Event* const evt)
{
    std::unique_lock<std::mutex> l(eventLock_);
    events_.erase(evt);
}

rtError_t RawDevice::EventsReAllocId(void)
{
    std::unique_lock<std::mutex> l(eventLock_);
    for (Event* e : events_) {
        const rtError_t error = e->ReAllocId();
        ERROR_RETURN(error, "Realloc event id %d failed, retCode=%#x.", e->EventId_(), error);
    }

    if (IsSupportEventPool()) {
        const rtError_t error = eventPool_->EventIdReAlloc();
        ERROR_RETURN(error, "Reallocate event id failed, drv devId=%u, retCode=%#x.", deviceId_, error);
    }
    return RT_ERROR_NONE;
}

void RawDevice::PushNotify(Notify* const nty)
{
    std::unique_lock<std::mutex> l(notifyLock_);
    notifies_.insert(nty);
}

void RawDevice::RemoveNotify(Notify* const nty)
{
    std::unique_lock<std::mutex> l(notifyLock_);
    notifies_.erase(nty);
}

rtError_t RawDevice::NotifiesReAllocId(void)
{
    std::unique_lock<std::mutex> l(notifyLock_);
    for (Notify* n : notifies_) {
        const rtError_t error = n->ReAllocId();
        ERROR_RETURN(error, "Realloc notify id %u failed, retCode=%#x.", n->GetNotifyId(), error);
    }
    return RT_ERROR_NONE;
}

rtError_t RawDevice::InitStreamSyncEsched() const
{
    Runtime* const rt = Runtime::Instance();

    if (rt->IsStreamSyncEsched()) {
        uint32_t grpId = UINT32_MAX;
        rtError_t error = NpuDriver::EschedAttachDevice(deviceId_);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        error = NpuDriver::EschedCreateGrpEx(deviceId_, STMSYNC_ESCHED_MAX_THREAD_NUM, &grpId);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        rt->SetStreamSyncEschedGrpID(grpId);
        RT_LOG(RT_LOG_INFO, "SetStreamSyncEsched GrpID=%u.", grpId);
    }
    return RT_ERROR_NONE;
}

rtError_t RawDevice::InitTsdQos()
{
    Runtime* const rt = Runtime::Instance();

    const rtError_t error = rt->GetTsdQos(deviceId_, tsdQos_);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "get tsd qos failed, device_id=%u", deviceId_);
    }
    return RT_ERROR_NONE;
}

bool RawDevice::CheckCanFreeModulesPool(uint32_t poolIdx)
{
    const uint32_t baseId = modulesAllocator_->AccumulatePoolCount(poolIdx);
    for (uint32_t index = baseId; index < baseId + DEFAULT_PROGRAM_NUMBER; index++) {
        RefObject<Module*>* const refObj = modulesAllocator_->GetDataToItemApplied(index);
        if (refObj == nullptr) {
            return false;
        }
        const uint64_t refObjValue = refObj->GetRef();
        if (refObjValue != 0U) {
            return false;
        }
    }
    return true;
}

void RawDevice::TryToRecycleModulesPool(uint32_t latestPoolIdx)
{
    if (modulesAllocator_ == nullptr) {
        return;
    }

    RefObject<Module*>** pool = modulesAllocator_->GetObjAllocatorPool();
    if (pool == nullptr) {
        return;
    }

    std::mutex* mdlMtx = modulesAllocator_->GetObjAllocatorMutex();
    if (mdlMtx == nullptr) {
        return;
    }

    RT_LOG(RT_LOG_INFO, "recycle raw dev pool");
    const uint32_t poolNum = Runtime::maxProgramNum_ / DEFAULT_PROGRAM_NUMBER;
    const uint32_t newStartPoolIdx = latestPoolIdx + RECYCLE_POOL_ISOLATION_WIDTH;
    const uint32_t newEndPoolIdx = newStartPoolIdx + poolNum - 1U;
    for (uint32_t idx = newStartPoolIdx; idx <= newEndPoolIdx; idx++) {
        const uint32_t i = idx % poolNum;
        if (pool[i] == nullptr) {
            continue;
        }

        mdlMtx[i].lock();
        if (CheckCanFreeModulesPool(i) == true) {
            modulesAllocator_->RecyclePool(i);
        }
        mdlMtx[i].unlock();
    }
    return;
}

rtError_t RawDevice::RegisterDcacheLockOp(Program*& dcacheLockOpProgram)
{
    Runtime* rtInstance = Runtime::Instance();
    NULL_PTR_RETURN_MSG(rtInstance, RT_ERROR_INSTANCE_NULL);
    const std::vector<char>& dcacheLockMixOpData = rtInstance->GetDcacheLockMixOpData();
    if (dcacheLockMixOpData.size() == 0) {
        // 对于在device侧发生SetDevice的逻辑时候，device侧并没有算子.o文件
        RT_LOG(RT_LOG_WARNING, "dcacheLockMixOpData size is 0, so dcache is not enabled");
        return RT_ERROR_NONE;
    }

    rtDevBinary_t devBinInfo = {};
    devBinInfo.magic = RT_DEV_BINARY_MAGIC_ELF;
    devBinInfo.data = static_cast<const void*>(dcacheLockMixOpData.data());
    devBinInfo.length = dcacheLockMixOpData.size();

    rtError_t error = rtInstance->ProgramRegister(&devBinInfo, &dcacheLockOpProgram);
    ScopeGuard programGuard([&dcacheLockOpProgram]() { UnregisterDcacheLockOpProgram(dcacheLockOpProgram); });
    if (error != RT_ERROR_NONE || dcacheLockOpProgram == nullptr) {
        RT_LOG(RT_LOG_ERROR, "register program failed, retCode=%#x", error);
        return error;
    }

    dcacheLockOpProgram->SetIsDcacheLockOp(true);
    void* funcAddr = static_cast<void*>(dcacheLockOpProgram);
    const std::string dcacheLockMixFuncName = "preload_stack_16KB";
    const std::string dcacheLockMixOpName = "preload_stack_16KB";

    error = rtInstance->KernelRegister(
        dcacheLockOpProgram, funcAddr, dcacheLockMixFuncName.c_str(), dcacheLockMixOpName.c_str(), 0);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "dcache lock op register program failed, retCode=%#x", error);
        return error;
    }
    programGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t RawDevice::RegisterAndLaunchDcacheLockOp(Context* ctx)
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_DCACHE_LOCK)) {
        RT_LOG(RT_LOG_INFO, "Dcache lock is not supported on chip type=%u.", GetChipType());
        return RT_ERROR_NONE;
    }

    if (!CheckFeatureSupport(TS_FEATURE_DCACHE_LOCK)) {
        RT_LOG(RT_LOG_INFO, "Current device does not support dcache lock.");
        return RT_ERROR_NONE;
    }

    if (dCacheLockFlag_ || !stackAddrIsDcache_) {
        RT_LOG(
            RT_LOG_INFO,
            "dcache lock has been set or stack addr is not for dcache, dCacheLockFlag_=%d, stackAddrIsDcache_=%d.",
            dCacheLockFlag_, stackAddrIsDcache_);
        return RT_ERROR_NONE;
    }

    (void)QueryDcacheLockStatus(deviceId_, tsId_, stackPhyBase32k_, dCacheLockFlag_);

    if (dCacheLockFlag_) {
        RT_LOG(RT_LOG_INFO, "dcache lock has been set.");
        return RT_ERROR_NONE;
    }

    Program* dcacheLockOpProgram = nullptr;
    rtError_t error = RegisterDcacheLockOp(dcacheLockOpProgram);
    if (error != RT_ERROR_NONE || dcacheLockOpProgram == nullptr) {
        return error;
    }
    ScopeGuard programGuard([&dcacheLockOpProgram]() { UnregisterDcacheLockOpProgram(dcacheLockOpProgram); });

    void* funcAddr = static_cast<void*>(dcacheLockOpProgram);
    int64_t blockDim = 0;
    error = driver_->GetDevInfo(deviceId_, MODULE_TYPE_AICORE, INFO_TYPE_CORE_NUM, &blockDim);
    ERROR_RETURN(error, "get device core num failed, retCode=%#x, blockDim=%lld", error, blockDim);
    RT_LOG(RT_LOG_DEBUG, "get device core num success, blockDim=%lld", blockDim);
    error = DcacheLockSendTask(ctx, static_cast<uint32_t>(blockDim), funcAddr, primaryStream_);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "launch kernel failed, retCode=%#x", error);
        return error;
    }

    error = primaryStream_->Synchronize(false, 600000); // 600000 : 10 mins
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "stream Synchronize failed, retCode=%#x", error);
        return error;
    }

    dCacheLockFlag_ = true;
    RT_LOG(RT_LOG_EVENT, "Launch dcache lock op success, blockDim=%lld.", blockDim);
    return RT_ERROR_NONE;
}

bool RawDevice::IsSupportFeature(RtOptionalFeatureType f) const
{
    const uint32_t index = static_cast<uint32_t>(f);
    if (index >= featureSet_.size()) {
        return false;
    }
    return featureSet_[index];
}

void RawDevice::InitDevInfoProcFuncCache()
{
    DevDynInfoProcFunc procFunc{};
    const rtError_t error = GET_DEV_INFO_PROC_FUNC(chipType_, procFunc);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_DEBUG, "Device process functions are not registered, chipType=%d, device_id=%u, retCode=%#x.",
            static_cast<int32_t>(chipType_), deviceId_, static_cast<uint32_t>(error));
        return;
    }
    devInfoProcFuncCache_ = procFunc;
}

rtError_t RawDevice::Init()
{
    rtError_t error = InitRawDriver();
    ObjAllocatorInitFailureInfo moduleAllocatorFailureInfo;
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to init RawDriver, device_id=%u, retCode=%#x.", deviceId_, static_cast<uint32_t>(error));

    error = InitStreamSyncEsched();
    ERROR_RETURN_MSG_INNER(error, "Failed to init StreamSyncEsched, retCode=%#x.", static_cast<uint32_t>(error));

    const rtChipType_t chipType = Runtime::Instance()->GetChipType();

    RefreshTaskFuncPointer(chipType);

    error = GET_CHIP_FEATURE_SET(chipType, featureSet_);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to get feature, chipType=%d, device_id=%u, retCode=%#x.", static_cast<int32_t>(chipType),
        deviceId_, static_cast<uint32_t>(error));

    error = GET_DEV_PROPERTIES(chipType, properties_);
    ERROR_RETURN_MSG_INNER(
        error, "GetDevProperties failed, chipType=%d, device_id=%u, retCode=%#x.", static_cast<int32_t>(chipType),
        deviceId_, static_cast<uint32_t>(error));

    if (GetDevProperties().eventTimestampFreq < 0.0F) {
        constexpr float32_t KHZ_PER_MHZ = 1000.0F;
        int64_t freqMHz = 0;
        error = driver_->GetDevInfo(deviceId_, MODULE_TYPE_AICORE, INFO_TYPE_FREQUE, &freqMHz);
        ERROR_RETURN(
            error, "Failed to get Event timestamp frequency, retCode=%#x, device_id=%u, info_type=INFO_TYPE_FREQUE.",
            static_cast<uint32_t>(error), deviceId_);
        COND_RETURN_ERROR(
            (freqMHz <= 0), RT_ERROR_DRV_ERR,
            "Invalid Event timestamp frequency, device_id=%u, frequency_mhz=%" PRId64 ".", deviceId_, freqMHz);
        const float32_t freqKHz = static_cast<float32_t>(freqMHz) * KHZ_PER_MHZ;
        properties_.eventTimestampFreq = freqKHz;
        RT_LOG(
            RT_LOG_DEBUG, "Got Event timestamp frequency, device_id=%u, frequency_mhz=%" PRId64 ".", deviceId_,
            freqMHz);
    }

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_OVERFLOW_MODE)) {
        SetSatMode(RT_OVERFLOW_MODE_INFNAN);
    }

    RT_LOG(RT_LOG_INFO, "chipType:%#x", chipType);
    chipDieOffset = RT_DIE_ADDR_OFFSET_1T;
    chipOffset = RT_CHIP_ADDR_OFFSET_8T;
    chipBaseAddr = 0ULL;
    starsRegBaseAddr_ = 0ULL;

    int64_t isAddrFlat = 0LL;
    (void)driver_->GetDevInfo(deviceId_, MODULE_TYPE_SYSTEM, INFO_TYPE_ADDR_MODE, &isAddrFlat);
    g_isAddrFlatDevice = (isAddrFlat != 0LL);
    if (g_isAddrFlatDevice) {
        chipBaseAddr = RT_CHIP_BASE_ADDR;
        chipOffset = RT_HCCS_CHIP_ADDR_OFFSET_2T;
    }
    RT_LOG(RT_LOG_EVENT, "isAddrFlat:%#x", isAddrFlat);

    if (GetDevProperties().starsBaseMethod == StarsBaseMethod::STARS_BASE_CALCULATE_BY_DRIVER) {
        error = driver_->GetStarsInfo(deviceId_, tsId_, starsRegBaseAddr_);
        RT_LOG(RT_LOG_INFO, "starsRegBaseAddr_=0x%llx.", starsRegBaseAddr_);
        ERROR_RETURN(
            error, "Failed to get stars info, retCode=%#x, device_id=%u.", static_cast<uint32_t>(error), deviceId_);
        int64_t dieNum = 0;
        error = driver_->GetDevInfo(deviceId_, MODULE_TYPE_AICORE, INFO_TYPE_DIE_NUM, &dieNum);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Get Ddie_die_num failed!, device_id=%u, module type=%s, info type=%s.", deviceId_,
                ModuleTypeToString(MODULE_TYPE_AICORE).c_str(), InfoTypeToString(INFO_TYPE_DIE_NUM).c_str());
        }
        davidDieNum_ = static_cast<uint8_t>(dieNum);
        RT_LOG(RT_LOG_INFO, "Ddie_die_num=%hhu", davidDieNum_);
    }
    // get runMode to runMode_
    const uint32_t runMode = driver_->GetRunMode();
    SetRunMode(runMode);

    InitSplitMode();
    driver_->SetAllocNumaTsSupported();
    chipType_ = chipType;
    socVersion_ = Runtime::Instance()->GetSocVersion();
    GlobalContainer::SetHardwareSocVersion(Runtime::Instance()->GetRawSocVersion());
    halCapabilityInfo capabilityInfo;
    error = driver_->GetChipCapability(deviceId_, &capabilityInfo);
    ERROR_GOTO(
        error, L2_FREE, "Failed to init dev capability, retCode=%#x, device_id=%u.", static_cast<uint32_t>(error),
        deviceId_);
    devCapInfo_.sdma_reduce_support = capabilityInfo.sdma_reduce_support;
    devCapInfo_.memory_support = capabilityInfo.memory_support;
    devCapInfo_.ts_group_number = capabilityInfo.ts_group_number;
    devCapInfo_.sdma_reduce_kind = capabilityInfo.sdma_reduce_kind;

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_GROUP_THREAD_LOCAL)) {
        error = GroupInfoSetup();
        ERROR_GOTO(error, L2_FREE, "Failed to get group info.");
        driver_->SetVfId(GetVfId());
    }

    if (IsStarsPlatform()) {
        error = AllocMemForSqVirtualArr();
        ERROR_GOTO(
            error, SQ_VIRTUAL_ADDR_FREE, "AllocMemForSqVirtualArr failed, retCode=%#x.", static_cast<uint32_t>(error));
        error = Driver_()->GetDevInfo(
            deviceId_, static_cast<int32_t>(MODULE_TYPE_SYSTEM), static_cast<int32_t>(INFO_TYPE_PHY_CHIP_ID),
            &phyChipId_);
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "Get phy chip failed!, device_id=%u", deviceId_);
        }

        error = Driver_()->GetDevInfo(
            deviceId_, static_cast<int32_t>(MODULE_TYPE_SYSTEM), static_cast<int32_t>(INFO_TYPE_PHY_DIE_ID),
            &phyDieId_);
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "Get phy die id failed!, device_id=%u", deviceId_);
        }
        SetBaseTime();
        RT_LOG(RT_LOG_INFO, "Get phy info, phy chip id %" PRId64 ", phy die id %" PRId64, phyChipId_, phyDieId_);
        (void)InitTsdQos();
        Runtime::Instance()->SetDisableThread(true);
    }

    engine_ = EngineFactory::CreateEngine(chipType, this);
    COND_GOTO_ERROR(
        engine_ == nullptr, SQ_VIRTUAL_ADDR_FREE, error, RT_ERROR_MEMORY_ALLOCATION, "CreateEngine failed.");

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_SPM_POOL)) {
        spmPool_ = new (std::nothrow) SpmPool(this);
        COND_GOTO_MSG_OUTER(
            spmPool_ == nullptr, ENGINE_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(SpmPool),
            "new");
        RT_LOG(RT_LOG_INFO, "new SpmPool ok, Runtime_alloc_size %zu(bytes)", sizeof(SpmPool));

        error = spmPool_->Init();
        ERROR_GOTO(error, SPM_FREE, "Failed to init spm pool, retCode=%#x.", static_cast<uint32_t>(error));
    } else {
        RT_LOG(RT_LOG_INFO, "AS31XM1X does not support SPM.");
    }
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_EVENT_POOL) && (runMode == RT_RUN_MODE_ONLINE)) {
        eventPool_ = new (std::nothrow) EventPool(this, tsId_);
        COND_GOTO_MSG_OUTER(
            eventPool_ == nullptr, SPM_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(EventPool),
            "new");
        error = eventPool_->Init();
        ERROR_GOTO(error, EVENT_FREE, "Failed to init event pool, retCode=%#x.", static_cast<uint32_t>(error));
    }

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DFX_PROCESS_SNAPSHOT)) {
        if (&CreateDeviceSnapshot != nullptr) {
            deviceSnapshot_ = CreateDeviceSnapshot(this);
            const size_t snapshotSize = (&GetDeviceSnapshotSize != nullptr) ? GetDeviceSnapshotSize() : 0U;
            COND_GOTO_MSG_OUTER(
                deviceSnapshot_ == nullptr, EVENT_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
                snapshotSize, "new");
        }
    }

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_VALUE_WAIT)) {
        eventExpandingPool_ = new (std::nothrow) EventExpandingPool(this);
        COND_GOTO_MSG_OUTER(
            eventExpandingPool_ == nullptr, SNAPSHOT_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
            sizeof(EventExpandingPool), "new");
    }

    argLoader_ = new (std::nothrow) UmaArgLoader(this);
    COND_GOTO_MSG_OUTER(
        argLoader_ == nullptr, EVENT_EXE_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(UmaArgLoader), "new");
    RT_LOG(RT_LOG_INFO, "new UmaArgLoader ok, Runtime_alloc_size %zu(bytes)", sizeof(UmaArgLoader));

    error = argLoader_->Init();
    ERROR_GOTO(error, LOADER_FREE, "Failed to init argLoader, retCode=%#x.", static_cast<uint32_t>(error));

    error = UbArgLoaderInit();
    ERROR_GOTO(error, LOADER_FREE, "Failed to init ubArgLoader, retCode=%#x.", static_cast<uint32_t>(error));

    streamSqCqManage_ = new (std::nothrow) StreamSqCqManage(this);
    COND_GOTO_MSG_OUTER(
        streamSqCqManage_ == nullptr, LOADER_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(StreamSqCqManage), "new");
    RT_LOG(RT_LOG_INFO, "new StreamSqCqManage ok, Runtime_alloc_size %zu(bytes)", sizeof(StreamSqCqManage));

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_ACL_GRAPH_SOFTWARE_ENABLE)) {
        logicSqManage_ = new (std::nothrow) LogicSqManage(this);
        COND_GOTO_MSG_OUTER(
            logicSqManage_ == nullptr, STREAM_TABLE_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
            sizeof(LogicSqManage), "new");
        RT_LOG(
            RT_LOG_INFO, "new LogicSqManage ok, device_id=%u, Runtime_alloc_size %zu(bytes)", Id_(),
            sizeof(LogicSqManage));
    } else {
        logicSqManage_ = nullptr;
    }

    taskFactory_ = new (std::nothrow) TaskFactory(this);
    COND_GOTO_MSG_OUTER(
        taskFactory_ == nullptr, LOGIC_SQ_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(TaskFactory), "new");
    RT_LOG(RT_LOG_INFO, "New taskFactory ok, Runtime_alloc_size %zu(bytes)", sizeof(TaskFactory));

    error = taskFactory_->Init();
    ERROR_GOTO(error, TASK_FACTORY_FREE, "Failed to init task factory, retCode=%#x.", static_cast<uint32_t>(error));

    kernelMemPoolMng_ = new (std::nothrow) MemoryPoolManager(this);
    COND_GOTO_MSG_OUTER(
        kernelMemPoolMng_ == nullptr, TASK_FACTORY_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(MemoryPoolManager), "new");
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_MEMORY_POOL)) {
        error = kernelMemPoolMng_->Init();
        ERROR_GOTO(
            error, KERNEL_POOL_FREE, "Failed to init MemoryPoolManager, retCode=%#x.", static_cast<uint32_t>(error));
    }

    modulesAllocator_ =
        new (std::nothrow) ObjAllocator<RefObject<Module*>>(DEFAULT_PROGRAM_NUMBER, Runtime::maxProgramNum_);
    COND_GOTO_MSG_OUTER(
        modulesAllocator_ == nullptr, KERNEL_POOL_FREE, error, RT_ERROR_MODULE_NEW, ErrorCode::EE1013,
        sizeof(ObjAllocator<RefObject<Module*>>), "new");

    error = modulesAllocator_->Init(moduleAllocatorFailureInfo);
    COND_GOTO_MSG_OUTER(
        error == RT_ERROR_MEMORY_ALLOCATION, MODULES_ALLOC_FREE, error, error, ErrorCode::EE1013,
        moduleAllocatorFailureInfo.allocSize, moduleAllocatorFailureInfo.allocInterface);
    ERROR_GOTO_MSG_INNER(
        error, MODULES_ALLOC_FREE, "Failed to init moduleAllocator_, retCode=%#x.", static_cast<uint32_t>(error));

    deviceSqCqPool_ = new (std::nothrow) DeviceSqCqPool(this);
    COND_GOTO_MSG_OUTER(
        deviceSqCqPool_ == nullptr, MODULES_ALLOC_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(DeviceSqCqPool), "new");
    RT_LOG(RT_LOG_INFO, "new DeviceSqCqPool ok, Runtime_alloc_size %zu(bytes)", sizeof(DeviceSqCqPool));
    error = deviceSqCqPool_->Init();
    ERROR_GOTO(
        error, DEVICE_SQ_CQ_FREE, "Init raw device failed, init deviceSqCqPool_ failed, retCode=%#x.",
        static_cast<uint32_t>(error));

    sqAddrMemoryOrder_ = new (std::nothrow) SqAddrMemoryOrder(this);
    COND_GOTO_MSG_OUTER(
        sqAddrMemoryOrder_ == nullptr, DEVICE_SQ_CQ_FREE, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(SqAddrMemoryOrder), "new");
    RT_LOG(RT_LOG_INFO, "new SqAddrMemoryOrder ok, Runtime_alloc_size %zu(bytes)", sizeof(SqAddrMemoryOrder));
    error = sqAddrMemoryOrder_->Init();
    ERROR_GOTO(
        error, SQ_ADDR_MEMORY_FREE, "Init raw device failed, init sqAddrMemoryOrder_ failed, retCode=%#x.",
        static_cast<uint32_t>(error));

    RT_LOG(RT_LOG_INFO, "Runtime_alloc_size=%zu(bytes)", sizeof(RefObject<Module*>) * DEFAULT_PROGRAM_NUMBER);

    CreateMessageQueue();
    CreateFreeEventQueue();
    isSupportStopOnStreamError_ = IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DFX_STOP_ON_STREAM_ERROR);

    if (Runtime::Instance()->GetConnectUbFlag()) {
        jettyManager_ = std::make_unique<JettyManager>(deviceId_);
        NULL_PTR_GOTO_MSG_INNER(jettyManager_, SQ_ADDR_MEMORY_FREE, error, RT_ERROR_MEMORY_ALLOCATION);
        RT_LOG(RT_LOG_INFO, "Jetty resources initialized for device_id=%u", deviceId_);
    }

    return RT_ERROR_NONE;
SQ_ADDR_MEMORY_FREE:
    DELETE_O(sqAddrMemoryOrder_);
DEVICE_SQ_CQ_FREE:
    DELETE_O(deviceSqCqPool_);
MODULES_ALLOC_FREE:
    DELETE_O(modulesAllocator_);
KERNEL_POOL_FREE:
    DELETE_O(kernelMemPoolMng_);
TASK_FACTORY_FREE:
    DELETE_O(taskFactory_);
LOGIC_SQ_FREE:
    DELETE_O(logicSqManage_);
STREAM_TABLE_FREE:
    DELETE_O(streamSqCqManage_);
LOADER_FREE:
    DELETE_O(argLoader_);
    DELETE_O(ubArgLoader_);
EVENT_EXE_FREE:
    DELETE_O(eventExpandingPool_);
SNAPSHOT_FREE:
    if (&DestroyDeviceSnapshot != nullptr) {
        DestroyDeviceSnapshot(deviceSnapshot_);
    }
    deviceSnapshot_ = nullptr;
EVENT_FREE:
    DELETE_O(eventPool_);
SPM_FREE:
    DELETE_O(spmPool_);
ENGINE_FREE:
    DELETE_O(engine_);
SQ_VIRTUAL_ADDR_FREE:
    if (sqVirtualArrBaseAddr_ != nullptr) {
        (void)driver_->DevMemFree(sqVirtualArrBaseAddr_, deviceId_);
        sqVirtualArrBaseAddr_ = nullptr;
    }
L2_FREE:
    (void)driver_->DeviceClose(deviceId_, tsId_);
    driver_ = nullptr;
    return error;
}

rtError_t RawDevice::AllocSqExecTimesSvm()
{
    rtError_t error = RT_ERROR_NONE;
    Runtime* const rtInstance = Runtime::Instance();

    const rtMemType_t memType = rtInstance->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, RT_SQ_EXEC_TIMES_SVM_4K);
    error = driver_->DevMemAllocWithBackupFlag(
        &sqExecTimesSvmBaseAddr_, RT_SQ_EXEC_TIMES_SVM_4K, memType, Id_(), DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP);

    COND_RETURN_AND_MSG_INNER(
        (error != RT_ERROR_NONE) || (sqExecTimesSvmBaseAddr_ == nullptr), error,
        "Failed to allocate sq execution times svm, retCode=%#x.", error);

    error = driver_->MemSetSync(sqExecTimesSvmBaseAddr_, RT_SQ_EXEC_TIMES_SVM_4K, 0xFFU, RT_SQ_EXEC_TIMES_SVM_4K);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to execute MemSetSync, retCode=%#x.", static_cast<uint32_t>(error));
    RT_LOG(RT_LOG_INFO, "Alloc sq execution times svm success.");
    return error;
}

rtError_t RawDevice::FreeSqExecTimesSvm()
{
    if (sqExecTimesSvmBaseAddr_ == nullptr) {
        return RT_ERROR_NONE;
    }

    const rtError_t error = driver_->DevMemFree(sqExecTimesSvmBaseAddr_, deviceId_);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to free sq execution times svm, retCode=%#x.",
        static_cast<uint32_t>(error));

    sqExecTimesSvmBaseAddr_ = nullptr;
    return RT_ERROR_NONE;
}

rtError_t RawDevice::Alloc32kStackAddrForDcache()
{
    rtError_t error = AllocAddrForDcache(deviceId_, stackPhyBase32k_, RT_SCALAR_BUFFER_SIZE_32K_75, drvMemCtrlHandle_);
    if (error != RT_ERROR_NONE) {
        error = driver_->DevMemAllocWithBackupFlag(
            &stackPhyBase32k_, RT_SCALAR_BUFFER_SIZE_32K_75, RT_MEMORY_DDR, Id_(),
            DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
        stackAddrIsDcache_ = false;
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE) || (stackPhyBase32k_ == nullptr), error,
            "Alloc stack phy base failed, mem alloc failed, retCode=%#x.", static_cast<uint32_t>(error));
    } else {
        stackAddrIsDcache_ = true;
    }
    stackPhyBase32kAlign_ = stackPhyBase32k_;
    return RT_ERROR_NONE;
}

rtError_t RawDevice::AllocStackPhyAddrForDcache()
{
    if (stackAddrIsDcache_) {
        RT_LOG(RT_LOG_INFO, "stackAddrIsDcache_ is true, no need to alloc.");
        return RT_ERROR_NONE;
    }

    rtError_t error = AllocAddrForDcache(deviceId_, stackPhyBase32k_, RT_SCALAR_BUFFER_SIZE_32K_75, drvMemCtrlHandle_);
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

    // alloc 16k stack for aic/aiv
    if (stackPhyBase16k_ != nullptr) {
        RT_LOG(RT_LOG_INFO, "16k stack buffer has been allocated, device_id=%u.", Id_());
        return RT_ERROR_NONE;
    }

    constexpr uint64_t stackPhySize = static_cast<uint64_t>(RT_SCALAR_BUFFER_SIZE_16K_75);
    error = driver_->DevMemAllocWithBackupFlag(
        &stackPhyBase16k_, stackPhySize, RT_MEMORY_DDR, deviceId_, DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if ((error != RT_ERROR_NONE) || (stackPhyBase16k_ == nullptr)) {
        FreeDcacheAddr(deviceId_, stackPhyBase32k_, drvMemCtrlHandle_);
        stackPhyBase32k_ = nullptr;
        RT_LOG(
            RT_LOG_ERROR, "Alloc stack phy base failed, mem alloc failed, retCode=%#x.", static_cast<uint32_t>(error));
        return error;
    }

    RT_LOG(
        RT_LOG_DEBUG, "AllocStackPhyBase device_id=%u, stackPhyBase16k_=0x%llx, stackPhySize=%" PRIu64 "B.", deviceId_,
        RtPtrToValue(stackPhyBase16k_), stackPhySize);
    stackAddrIsDcache_ = true;
    stackPhyBase32kAlign_ = stackPhyBase32k_;
    return RT_ERROR_NONE;
}

rtError_t RawDevice::AllocStackPhyBaseForCloudV2()
{
    const rtError_t ret = AllocStackPhyAddrForDcache();
    if (ret == RT_ERROR_NONE) {
        return RT_ERROR_NONE;
    }
    uint64_t stackPhySize = RT_SCALAR_BUFFER_SIZE_32K_75;
    rtError_t error = driver_->DevMemAllocWithBackupFlag(
        &stackPhyBase32k_, stackPhySize, RT_MEMORY_DDR, Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) || (stackPhyBase32k_ == nullptr), error,
        "Alloc stack phy base failed, mem alloc failed, retCode=%#x.", static_cast<uint32_t>(error));
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, stackPhyBase32k_=0x%llx, stackPhySize=%" PRIu64 "B.", Id_(),
        RtPtrToValue(stackPhyBase32k_), stackPhySize);
    stackPhyBase32kAlign_ = stackPhyBase32k_;
    // alloc 16k stack for aic/aiv
    if (stackPhyBase16k_ != nullptr) {
        RT_LOG(RT_LOG_WARNING, "16k stack buffer has been allocated, device_id=%u.", Id_());
        return RT_ERROR_NONE;
    }
    stackPhySize = static_cast<uint64_t>(RT_SCALAR_BUFFER_SIZE_16K_75);
    error = driver_->DevMemAllocWithBackupFlag(
        &stackPhyBase16k_, stackPhySize, RT_MEMORY_DDR, Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    RT_LOG(
        RT_LOG_DEBUG, "AllocStackPhyBase device_id=%u, stackPhyBase16k_=0x%llx, stackPhySize=%" PRIu64 "B.", Id_(),
        RtPtrToValue(stackPhyBase16k_), stackPhySize);
    if ((error != RT_ERROR_NONE) || (stackPhyBase16k_ == nullptr)) {
        (void)driver_->DevMemFree(stackPhyBase32k_, Id_());
        stackPhyBase32k_ = nullptr;
        RT_LOG(
            RT_LOG_ERROR, "Alloc stack phy base failed, mem alloc failed, retCode=%#x.", static_cast<uint32_t>(error));
        return error;
    }
    return RT_ERROR_NONE;
}

rtError_t RawDevice::AllocStackPhyBase()
{
    if (stackPhyBase32k_ != nullptr) {
        RT_LOG(RT_LOG_INFO, "32k stack buffer has been allocated, device_id=%u.", Id_());
        return RT_ERROR_NONE;
    }

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_DCACHE_LOCK_DOT_ALLOC_STACK)) {
        if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_16K_STACK)) {
            return AllocStackPhyBaseForCloudV2();
        }
        return AllocStackPhyBaseDavid();
    }

    const uint64_t stackPhySize = GetDevProperties().stackPhyBase;

    const rtError_t error = driver_->DevMemAllocWithBackupFlag(
        &stackPhyBase32k_, stackPhySize, RT_MEMORY_DDR, Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    RT_LOG(
        RT_LOG_INFO, "AllocStackPhyBase device_id=%u, stackPhyBase32k_=0x%llx, stackPhySize=%" PRIu64 "B.", Id_(),
        RtPtrToValue(stackPhyBase32k_), stackPhySize);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) || (stackPhyBase32k_ == nullptr), error,
        "Alloc stack phy base failed, mem alloc failed, retCode=%#x.", static_cast<uint32_t>(error));

    stackPhyBase32kAlign_ = stackPhyBase32k_;
    return RT_ERROR_NONE;
}

rtError_t RawDevice::AllocCustomerStackPhyBase()
{
    Runtime* rt = Runtime::Instance();
    const uint32_t customerStackSize = rt->GetDeviceCustomerStackSize();
    if (likely(customerStackSize == KERNEL_STACK_SIZE_32K)) {
        RT_LOG(RT_LOG_INFO, "drv devId=%u, customerStackSize=%u, not alloc", deviceId_, customerStackSize);
        return RT_ERROR_NONE;
    }

    auto props = GetDevProperties();
    COND_RETURN_AND_MSG_OUTER(
        customerStackSize > props.maxCustomerStackSize, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Allocating physical memory with a customized stack size", customerStackSize, "customerStackSize",
        RtFmtMsg(
            "The AI Core stack size %u set by calling rtDeviceSetLimit must be less than or equal to %u bytes",
            customerStackSize, props.maxCustomerStackSize));

    const uint64_t totalCoreNum = static_cast<uint64_t>(props.aicNum + props.aivNum);
    const uint64_t stackPhySize = totalCoreNum * customerStackSize;

    const rtError_t error = driver_->DevMemAllocWithBackupFlag(
        &customerStackPhyBase_, stackPhySize, RT_MEMORY_DDR, Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) || (customerStackPhyBase_ == nullptr), error,
        "Alloc customer stack memory failed, retCode=%#x, totalCoreNum=%#" PRIx64
        ", customerAiCoreStackSize=%u(bytes), "
        "stackPhySize=%#" PRIx64 ".",
        static_cast<uint32_t>(error), totalCoreNum, customerStackSize, stackPhySize);

    RT_LOG(
        RT_LOG_INFO, "device_id=%u, customerStackPhyBase_=%p, stackPhySize=%#" PRIx64 "B.", Id_(),
        customerStackPhyBase_, stackPhySize);
    deviceAllocStackSize_ = customerStackSize;
    SetDeviceCustomerStackLevel(customerStackSize);
    return RT_ERROR_NONE;
}

void RawDevice::FreeStackPhyBase()
{
    RT_LOG(
        RT_LOG_DEBUG,
        "FreeStackPhyBase drv devId=%u, stackPhyBase32k_=%p, drvMemCtrlHandle_=%p, stackAddrIsDcache_=%u.", deviceId_,
        stackPhyBase32k_, drvMemCtrlHandle_, stackAddrIsDcache_);
    if (stackPhyBase32k_ != nullptr) {
        if (stackAddrIsDcache_) {
            FreeDcacheAddr(deviceId_, stackPhyBase32k_, drvMemCtrlHandle_);
            stackAddrIsDcache_ = false;
        } else {
            (void)driver_->DevMemFree(stackPhyBase32k_, deviceId_);
        }
        stackPhyBase32k_ = nullptr;
        drvMemCtrlHandle_ = nullptr;
    }

    if (stackPhyBase16k_ != nullptr) {
        (void)driver_->DevMemFree(stackPhyBase16k_, deviceId_);
        stackPhyBase16k_ = nullptr;
    }
    RT_LOG(RT_LOG_DEBUG, "FreeStackPhyBase drv devId=%u", deviceId_);
}

void RawDevice::FreeCustomerStackPhyBase()
{
    if (customerStackPhyBase_ != nullptr) {
        (void)driver_->DevMemFree(customerStackPhyBase_, deviceId_);
        customerStackPhyBase_ = nullptr;
    }
}

static rtError_t GetOneAicoreQosCfg(const uint32_t deviceId, QosMasterConfigType& aicoreQosCfg)
{
    int32_t bufSize = static_cast<int32_t>(sizeof(QosMasterConfigType));
    RT_LOG(
        RT_LOG_INFO,
        "Begin to get QOS info from halGetDeviceInfoByBuff, deviceId=%u, type=" RT_ENUM_LOG_FORMAT(
            "%u") ", moduleType=%d, infoType=%d.",
        deviceId, RT_ENUM_LOG_VALUE(static_cast<uint32_t>(aicoreQosCfg.type), QosMasterTypeToString(aicoreQosCfg.type)),
        MODULE_TYPE_QOS, INFO_TYPE_QOS_MASTER_CONFIG);
    const rtError_t error = NpuDriver::GetDeviceInfoByBuff(
        deviceId, MODULE_TYPE_QOS, INFO_TYPE_QOS_MASTER_CONFIG, static_cast<void*>(&aicoreQosCfg), &bufSize);
    COND_RETURN_WARN(
        error == RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "Getting AICore QoS config is not supported.");
    if ((error != RT_ERROR_NONE) || (bufSize != static_cast<int32_t>(sizeof(QosMasterConfigType)))) {
        RT_LOG(
            RT_LOG_ERROR,
            "Calling drv api halGetDeviceInfoByBuff failed, bufSize is %d, expect bufSize is %d, error=%#x.", bufSize,
            sizeof(QosMasterConfigType), static_cast<uint32_t>(error));
        return RT_ERROR_DRV_ERR;
    }
    RT_LOG(
        RT_LOG_INFO,
        "The QOS info from halGetDeviceInfoByBuff is: type=" RT_ENUM_LOG_FORMAT(
            "%u") ", mpamId=%u, qos=%u, pmg=%u, mode=%u.",
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(aicoreQosCfg.type), QosMasterTypeToString(aicoreQosCfg.type)),
        aicoreQosCfg.mpamId, aicoreQosCfg.qos, aicoreQosCfg.pmg, aicoreQosCfg.mode);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::GetQosInfoByIpc()
{
    std::array<QosMasterConfigType, MAX_ACC_QOS_CFG_NUM> aicoreQosCfg = {};
    aicoreQosCfg
        [static_cast<int32_t>(QosMasterType::MASTER_AIC_DAT) - static_cast<int32_t>(QosMasterType::MASTER_AIC_DAT)]
            .type = QosMasterType::MASTER_AIC_DAT;
    aicoreQosCfg
        [static_cast<int32_t>(QosMasterType::MASTER_AIC_INS) - static_cast<int32_t>(QosMasterType::MASTER_AIC_DAT)]
            .type = QosMasterType::MASTER_AIC_INS;
    aicoreQosCfg
        [static_cast<int32_t>(QosMasterType::MASTER_AIV_DAT) - static_cast<int32_t>(QosMasterType::MASTER_AIC_DAT)]
            .type = QosMasterType::MASTER_AIV_DAT;
    aicoreQosCfg
        [static_cast<int32_t>(QosMasterType::MASTER_AIV_INS) - static_cast<int32_t>(QosMasterType::MASTER_AIC_DAT)]
            .type = QosMasterType::MASTER_AIV_INS;
    for (uint32_t i = 0U; i < MAX_ACC_QOS_CFG_NUM; i++) {
        rtError_t error = GetOneAicoreQosCfg(deviceId_, aicoreQosCfg[i]);
        if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
            RT_LOG(RT_LOG_WARNING, "Getting AICore QoS config is not supported.");
            return RT_ERROR_NONE;
        }
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "Get qos info by ipc failed, error=%#x, index=%u.", static_cast<uint32_t>(error), i);
            return error;
        }
        error = SetQosCfg(aicoreQosCfg[i], i);
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "Set qos to device failed, drv devId=%u, index=%u.", deviceId_, i);
            return error;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t RawDevice::InitQosCfg()
{
    rtError_t error = deviceErrorProc_->GetQosInfoFromRingbuffer();
    if (error != RT_ERROR_NONE) {
        error = GetQosInfoByIpc();
    }
    return error;
}

rtError_t RawDevice::InitSwapBufferInfo()
{
    if (!CheckFeatureSupport(TS_FEATURE_MEM_WAIT_PROF) || !IsDavidPlatform() ||
        IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_TSCH_PACAGE_COMPATABLE)) {
        return RT_ERROR_NONE;
    }

    uint64_t swapBufferBaseAddr = 0UL;
    const rtError_t error = driver_->GetSwapBufferInfo(deviceId_, tsId_, &swapBufferBaseAddr);
    if (error == RT_ERROR_NONE) {
        properties_.swapBufferBaseAddr = swapBufferBaseAddr;
        RT_LOG(RT_LOG_INFO, "Get SwapBufferInfo success, baseAddr=0x%llx.", swapBufferBaseAddr);
    }
    return error;
}

static rtError_t EnableAiCoreTaskSyncCheckOnDevice(const Device* const dev)
{
    COND_RETURN_WARN(&halTsdrvCtl == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halTsdrvCtl does not exist.");
    ts_ctrl_msg_body_t request = {};
    ts_ctrl_msg_body_t response = {};
    size_t responseSize = sizeof(ts_ctrl_msg_body_t);

    request.type = OP_ENABLE_AICORE_SYNC_CHECK;
    const uint32_t tsId = dev->DevGetTsId();
    struct tsdrv_ctrl_msg controlMessage = {};
    controlMessage.tsid = tsId;
    controlMessage.msg_len = sizeof(ts_ctrl_msg_body_t);
    controlMessage.msg = static_cast<void*>(&request);
    const uint32_t deviceId = dev->Id_();
    const drvError_t drvRet = halTsdrvCtl(
        deviceId, TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&controlMessage), sizeof(tsdrv_ctrl_msg),
        static_cast<void*>(&response), &responseSize);

    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet), "device_id=%u, ts_id=%u, drvRetCode=%d.",
        deviceId, tsId, static_cast<int32_t>(drvRet));
    return RT_ERROR_NONE;
}

rtError_t RawDevice::InitAiCoreTaskSyncCheck()
{
    if (!CheckFeatureSupport(TS_FEATURE_AICORE_SYNC_MATCH_CHECK)) {
        RT_LOG(RT_LOG_INFO, "Current device does not support AI Core task synchronization match check.");
        return RT_ERROR_NONE;
    }

    std::array<char_t, AICORE_SYNC_MATCH_CHECK_ENV_BUFFER_SIZE> envValue{};
    const bool isEnabled =
        ((mmGetEnv(AICORE_SYNC_MATCH_CHECK_ENV, envValue.data(), static_cast<uint32_t>(envValue.size())) == EN_OK) &&
         (envValue[0U] == AICORE_SYNC_MATCH_CHECK_ENABLE_VALUE) && (envValue[1U] == '\0'));
    if (!isEnabled) {
        return RT_ERROR_NONE;
    }

    const rtError_t error = EnableAiCoreTaskSyncCheckOnDevice(this);
    if (error == RT_ERROR_NONE) {
        SetAiCoreTaskSyncCheckEnabled(true);
    }
    return error;
}

void RawDevice::InitSplitMode()
{
    uint32_t drvSplitMode = 0U;
    const rtError_t error = driver_->GetDeviceSplitMode(deviceId_, &drvSplitMode);
    if (error != RT_ERROR_NONE) {
        return;
    }

    if (drvSplitMode == RT_VMNG_NORMAL_NONE_SPLIT_MODE) {
        splitMode_ = RT_NO_SPLIT_MODE;
    } else if (drvSplitMode == RT_VMNG_VIRTUAL_SPLIT_MODE || drvSplitMode == RT_VMNG_CONTAINER_SPLIT_MODE) {
        splitMode_ = RT_SPLIT_MODE;
    } else {
        ; // do nothing
    }

    RT_LOG(
        RT_LOG_INFO, "Get device split mode, device_id=%u, drvSplitMode=%u, splitMode=" RT_ENUM_LOG_FORMAT("%u") ".",
        deviceId_, drvSplitMode, RT_ENUM_LOG_VALUE(splitMode_, SplitModeToString(splitMode_)));
    return;
}

rtError_t RawDevice::InitResourceIdAllocator()
{
    constexpr uint32_t RT_STREAM_ID_ALLOC_MAX = 65535U; // 按照bitmap分配，最大支持64k
    constexpr uint32_t RT_MODEL_ID_ALLOC_MAX = 65536U;  // 按照bitmap分配，最大支持64k

    resourceIdAllocator_ = std::unique_ptr<ResourceIdAllocator>(CreateResourceIdAllocator());
    if (resourceIdAllocator_ == nullptr) {
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    rtError_t error = resourceIdAllocator_->Init(RT_STREAM_ID_ALLOC_MAX, RT_MODEL_ID_ALLOC_MAX);
    if (error != RT_ERROR_NONE) {
        return error;
    }

    /*
     * id分配策略：
     * 1、优先从bitMap中分配，支持Alloc和Free
     * 2、bitMap中分配不到，从hugeAllocId_中分配，只累加，不支持释放，支持无限规格
     * 3、如果当前device不支持bitMap分配，分配的id为-1
     * 4、重点，只有A5/A6形态支持
     * 5、hugeAllocId_当前不支持，1年兼容性周期之后，才能分配64k之后的id
     */

    uint32_t occupyStreamIdBegin = 0U;
    uint32_t occupyStreamIdEnd = 0U;
    uint32_t occupyModelIdBegin = 0U;
    uint32_t occupyModelIdEnd = 0U;
    if (splitMode_ == RT_NO_SPLIT_MODE) {
        occupyStreamIdEnd = 2047U; // 驱动物理机分配的范围, 2k: 0-2047
        occupyModelIdEnd = 2047U;  // 驱动物理机分配的范围, 2k: 0-2047
    } else {
        // 从驱动查询虚拟机场景下驱动占用的范围
        error = driver_->QueryStreamIdRange(deviceId_, tsId_, &occupyStreamIdBegin, &occupyStreamIdEnd);
        if (error != RT_ERROR_NONE) {
            return error;
        }

        error = driver_->QueryModelIdRange(deviceId_, tsId_, &occupyModelIdBegin, &occupyModelIdEnd);
        if (error != RT_ERROR_NONE) {
            return error;
        }
    }

    for (uint32_t id = occupyStreamIdBegin; id <= occupyStreamIdEnd; id++) {
        resourceIdAllocator_->OccupyStreamId(static_cast<int32_t>(id));
    }

    for (uint32_t id = occupyModelIdBegin; id <= occupyModelIdEnd; id++) {
        resourceIdAllocator_->OccupyModelId(static_cast<int32_t>(id));
    }

    RT_LOG(
        RT_LOG_INFO,
        "occupyStreamIdBegin=%u, occupyStreamIdEnd=%u, "
        "occupyModelIdBegin=%u, occupyModelIdEnd=%u.",
        occupyStreamIdBegin, occupyStreamIdEnd, occupyModelIdBegin, occupyModelIdEnd);

    return RT_ERROR_NONE;
}

rtError_t RawDevice::Start()
{
    COND_RETURN_INFO(primaryStream_ != nullptr, RT_ERROR_NONE, "primaryStream exists");
    rtError_t error = AllocSimtStackPhyBase(GetChipType());
    ERROR_RETURN(error, "Alloc simt stack phy base failed, retCode=%#x.", static_cast<uint32_t>(error));

    uint32_t stmFlag = RT_STREAM_PRIMARY_FIRST_DEFAULT | RT_STREAM_PRIMARY_DEFAULT;
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        stmFlag =
            RT_STREAM_PRIMARY_FIRST_DEFAULT | RT_STREAM_PRIMARY_DEFAULT | RT_STREAM_FAST_LAUNCH | RT_STREAM_FAST_SYNC;
    }

    if (IsStarsPlatform()) {
        error = AllocStackPhyBase();
        ERROR_GOTO_MSG_INNER(
            error, ERROR_FREE, "Failed to allocate stack phy, retCode=%#x.", static_cast<uint32_t>(error));
        error = AllocCustomerStackPhyBase();
        ERROR_GOTO(error, ERROR_FREE, "alloc customer stack phy failed, retCode=%#x.", static_cast<uint32_t>(error));
    }

    primaryStream_ = StreamFactory::CreateStream(this, 0U, stmFlag);
    COND_GOTO_MSG_OUTER(
        primaryStream_ == nullptr, ERROR_FREE, error, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(Stream), "new");
    error = primaryStream_->Setup();
    ERROR_GOTO_MSG_INNER(
        error, ERROR_FREE, "Failed to set up the primary stream, retCode=%#x.", static_cast<uint32_t>(error));

    RT_LOG(
        RT_LOG_INFO, "new primary Stream ok, Runtime_alloc_size %zu(bytes), stream_id=%d.", sizeof(Stream),
        primaryStream_->Id_());

    error = engine_->Start();
    ERROR_GOTO_MSG_INNER(error, ERROR_FREE, "Start runtime engine failed, retCode=%#x.", static_cast<uint32_t>(error));

    error = SetSupportHcomcpuFlag();
    ERROR_GOTO(error, ERROR_STOP, "Failed to set support HCOM CPU flag, retCode=%#x.", static_cast<uint32_t>(error));

    error = InitCtrlSQ();
    ERROR_GOTO_MSG_INNER(error, ERROR_STOP, "Failed to init Ctrl SQ, retCode=%#x.", static_cast<uint32_t>(error));

    error = GetStarsVersion();
    ERROR_GOTO_MSG_INNER(error, ERROR_STOP, "Failed to get Stars version, retCode=%#x.", static_cast<uint32_t>(error));

    RT_LOG(RT_LOG_INFO, "Get TschVersion, tschVersion=%u.", GetTschVersion());

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_FFTS_PLUS)) {
        uint32_t len = 0U;
        error = driver_->GetC2cCtrlAddr(static_cast<int32_t>(deviceId_), &interCoreSyncAddr_, &len);
        COND_PROC_GOTO_MSG_INNER(error != RT_ERROR_NONE, ERROR_STOP, ;
                                 , "Failed to get C2C ctrl address, retCode=%#x, device_id=%u.",
                                 static_cast<uint32_t>(error), deviceId_);
    }

    InitResource();

#ifndef CFG_DEV_PLATFORM_PC
    if (GetDevProperties().ringbufSize != 0) {
        deviceErrorProc_ = new (std::nothrow) DeviceErrorProc(this, GetDevProperties().ringbufSize);
        COND_GOTO_MSG_OUTER(
            deviceErrorProc_ == nullptr, ERROR_STOP, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
            sizeof(DeviceErrorProc), "new");
        error = deviceErrorProc_->CreateDeviceRingBufferAndSendTask();
        COND_PROC_GOTO_MSG_INNER((error != RT_ERROR_NONE) && (error != RT_ERROR_DRV_MEMORY), ERROR_STOP, ;
                                 , "Failed to create ring buffer, error_code=%#x.", static_cast<uint32_t>(error));
        error = deviceErrorProc_->CreateFastRingbuffer();
        COND_PROC_GOTO_MSG_INNER((error != RT_ERROR_NONE) && (error != RT_ERROR_DRV_MEMORY), ERROR_STOP, ;
                                 , "Failed to create fast ring buffer, error_code=%#x.", static_cast<uint32_t>(error));
        if (NpuDriver::CheckIsSupportFeature(deviceId_, FEATURE_DMS_GET_QOS_MASTER_CONFIG)) {
            error = InitQosCfg();
            ERROR_GOTO_MSG_INNER(
                error, ERROR_STOP, "Failed to get acc qos config, retCode=%#x, drv device_id=%u.",
                static_cast<uint32_t>(error), deviceId_);
        } else {
            RT_LOG(RT_LOG_WARNING, "Driver does not support FEATURE_DMS_GET_QOS_MASTER_CONFIG.");
        }
    } else {
        error = Runtime::Instance()->InitOpExecTimeout(this);
        COND_PROC_GOTO_MSG_INNER((error != RT_ERROR_NONE), ERROR_STOP, ;
                                 , "Failed to init op execute timeout, error_code=%#x.", static_cast<uint32_t>(error));
    }
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_AICPUSD_LATER_PROCEDURE)) {
        error = SendTopicMsgVersionToAicpu();
        ERROR_GOTO_MSG_INNER(
            error, ERROR_STOP, "Failed to send topic message version to AI CPU, retCode=%#x.",
            static_cast<uint32_t>(error));
    }

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DFX_AICPU_ERROR_MESSAGE)) {
        if (&InitAicpuErrMsg != nullptr) {
            InitAicpuErrMsg(this, &errMsgObj_);
            const size_t errMsgSize = (&GetAicpuErrMsgSize != nullptr) ? GetAicpuErrMsgSize() : 0U;
            COND_GOTO_MSG_OUTER(
                errMsgObj_ == nullptr, ERROR_STOP, error, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, errMsgSize,
                "new");
        }
    }

    if (CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING) &&
        !IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_TSCH_PACAGE_COMPATABLE)) {
        error = AllocSqExecTimesSvm();
        ERROR_GOTO(
            error, ERROR_STOP, "Failed to allocate sq exec times svm, retCode=%#x.", static_cast<uint32_t>(error));
        error = SendTaskToSetSqExecTimesAddr(this);
        ERROR_GOTO(
            error, ERROR_STOP, "Failed to send sq exec times addr task, retCode=%#x.", static_cast<uint32_t>(error));
    }
#else
    Runtime::Instance()->RtTimeoutConfigInit();
#endif

    error = InitSwapBufferInfo();
    ERROR_GOTO_MSG_INNER(error, ERROR_STOP, "init swap buffer failed, retCode=%#x.", static_cast<uint32_t>(error));

    error = AllocProfSwitchAddr();
    ERROR_GOTO(
        error, ERROR_STOP, "Failed to allocate the prof switch address, retCode=%#x.", static_cast<uint32_t>(error));

    error = InitAiCoreTaskSyncCheck();
    ERROR_GOTO(
        error, ERROR_STOP, "Failed to initialize AI Core task synchronization check, retCode=%#x.",
        static_cast<uint32_t>(error));
    if (CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING) &&
        IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID) &&
        (GetSplitMode() == RT_NO_SPLIT_MODE)) {
        error = InitResourceIdAllocator();
        ERROR_GOTO(
            error, ERROR_STOP, "Failed to initialize resource ID allocator, device_id=%u, retCode=%#x.", deviceId_,
            static_cast<uint32_t>(error));
    }

    error = AllocUserBufAddr();
    ERROR_GOTO(
        error, ERROR_STOP, "Failed to allocate the user buffer address, retCode=%#x.", static_cast<uint32_t>(error));

    return RT_ERROR_NONE;

ERROR_STOP:
    (void)Stop();

ERROR_FREE:
    FreeStackPhyBase();
    FreeCustomerStackPhyBase();
    static_cast<void>(FreeSimtStackPhyBase());
    DeleteStream(primaryStream_);
    return error;
}

void* RawDevice::MallocBufferForSqIdMem(const size_t size, void* const para)
{
    void* addr = nullptr;
    Device* const dev = static_cast<Device*>(para);
    const rtError_t error = dev->Driver_()->DevMemAllocWithBackupFlag(
        &addr, static_cast<uint64_t>(size), RT_MEMORY_HBM, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, nullptr,
        "alloc mem failed, "
        "size=%u(bytes), kind=%d, device_id=%u, retCode=%#x",
        size, RT_MEMORY_HBM, dev->Id_(), static_cast<uint32_t>(error));
    return addr;
}

void RawDevice::FreeBufferForSqIdMem(void* const addr, void* const para)
{
    Device* const dev = static_cast<Device*>(para);
    const rtError_t error = dev->Driver_()->DevMemFree(addr, dev->Id_());
    COND_LOG_WARN(
        error != RT_ERROR_NONE, "mem free failed, device_id=%u, retCode=%#x!", dev->Id_(),
        static_cast<uint32_t>(error));
}

uint64_t RawDevice::AllocSqIdMemAddr(void)
{
    if (sqIdMemAddrPool_ == nullptr) {
        sqIdMemAddrPool_ = new (std::nothrow) BufferAllocator(
            sizeof(uint64_t), SQ_ID_MEM_POOL_INIT_COUNT, GetDevProperties().maxAllocStreamNum, BufferAllocator::LINEAR,
            &MallocBufferForSqIdMem, &FreeBufferForSqIdMem, this);
        COND_RETURN_AND_MSG_OUTER(
            sqIdMemAddrPool_ == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(BufferAllocator), "new");
    }
    const auto id = sqIdMemAddrPool_->AllocId(true);
    return RtPtrToValue(sqIdMemAddrPool_->GetItemById(id));
}

void RawDevice::FreeSqIdMemAddr(const uint64_t sqIdAddr)
{
    if (sqIdMemAddrPool_ != nullptr) {
        sqIdMemAddrPool_->FreeByItem(RtValueToPtr<void*>(sqIdAddr));
    }

    return;
}

rtError_t RawDevice::AllocProfSwitchAddr(void)
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_WAIT_PROF)) {
        return RT_ERROR_NONE;
    }

    void* addr = nullptr;
    const rtError_t error = Driver_()->DevMemAllocWithBackupFlag(
        &addr, static_cast<uint64_t>(sizeof(uint64_t)), RT_MEMORY_HBM, deviceId_,
        DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error,
        "alloc mem failed, "
        "device_id=%u, retCode=%#x",
        deviceId_, static_cast<uint32_t>(error));

    profSwitchAddr_ = RtPtrToValue(addr);

    /* init value */
    constexpr uint64_t profSwitch = 0UL;
    (void)driver_->MemCopySync(
        RtValueToPtr<void*>(profSwitchAddr_), sizeof(uint64_t), static_cast<const void*>(&profSwitch), sizeof(uint64_t),
        RT_MEMCPY_HOST_TO_DEVICE);
    return RT_ERROR_NONE;
}

void RawDevice::FreeProfSwitchAddr(void)
{
    if (profSwitchAddr_ != 0UL) {
        (void)driver_->DevMemFree(RtValueToPtr<void*>(profSwitchAddr_), deviceId_);
        profSwitchAddr_ = 0UL;
    }

    return;
}

rtError_t RawDevice::AllocUserBufAddr(void)
{
    const uint32_t userBufferSize = GetDevProperties().userBufferSize;
    if (userBufferSize == 0U) {
        return RT_ERROR_NONE;
    }

    constexpr size_t OP_COMPAT_MODE_ENV_SIZE = 2U;
    std::array<char_t, OP_COMPAT_MODE_ENV_SIZE> opCompatModeEnv{};
    const auto ret =
        mmGetEnv("ASCEND_OP_COMPATIBILITY_MODE", opCompatModeEnv.data(), static_cast<uint32_t>(opCompatModeEnv.size()));
    if ((ret != EN_OK) || (opCompatModeEnv[0U] != '1') || (opCompatModeEnv[1U] != '\0')) {
        return RT_ERROR_NONE;
    }
    RT_LOG(RT_LOG_EVENT, "ASCEND_OP_COMPATIBILITY_MODE is enabled.");

    void* addr = nullptr;
    rtError_t error = Driver_()->DevMemAllocWithBackupFlag(
        &addr, static_cast<uint64_t>(userBufferSize), RT_MEMORY_HBM, deviceId_,
        DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error,
        "alloc user buffer failed, "
        "device_id=%u, retCode=%#x",
        deviceId_, static_cast<uint32_t>(error));

    userBufAddr_ = RtPtrToValue(addr);
    error = driver_->MemSetSync(addr, userBufferSize, 0U, userBufferSize);
    ERROR_RETURN(
        error, "Failed to clear the user buffer, device_id=%u, size=%u(bytes), retCode=%#x.", deviceId_, userBufferSize,
        static_cast<uint32_t>(error));

    return RT_ERROR_NONE;
}

void RawDevice::FreeUserBufAddr(void)
{
    if (userBufAddr_ != 0UL) {
        const rtError_t error = driver_->DevMemFree(RtValueToPtr<void*>(userBufAddr_), deviceId_);
        COND_LOG_WARN(
            error != RT_ERROR_NONE, "user buffer free failed, device_id=%u, retCode=%#x!", deviceId_,
            static_cast<uint32_t>(error));
        userBufAddr_ = 0UL;
    }

    return;
}

void RawDevice::ProfSwitchDisable()
{
    if (!CheckFeatureSupport(TS_FEATURE_MEM_WAIT_PROF) || (profSwitchAddr_ == 0UL)) {
        return;
    }

    constexpr uint64_t profSwitch = 0UL;
    (void)driver_->MemCopySync(
        RtValueToPtr<void*>(profSwitchAddr_), sizeof(uint64_t), static_cast<const void*>(&profSwitch), sizeof(uint64_t),
        RT_MEMCPY_HOST_TO_DEVICE);
    RT_LOG(RT_LOG_INFO, "profiling disabled, device_id=%u", deviceId_);
    return;
}

void RawDevice::ProfSwitchEnable()
{
    if (!CheckFeatureSupport(TS_FEATURE_MEM_WAIT_PROF) || (profSwitchAddr_ == 0UL)) {
        return;
    }

    constexpr uint64_t profSwitch = 1UL;
    (void)driver_->MemCopySync(
        RtValueToPtr<void*>(profSwitchAddr_), sizeof(uint64_t), static_cast<const void*>(&profSwitch), sizeof(uint64_t),
        RT_MEMCPY_HOST_TO_DEVICE);
    RT_LOG(RT_LOG_INFO, "profiling enabled, device_id=%u", deviceId_);
    return;
}

rtError_t RawDevice::Stop()
{
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        UnregisterAllProgram();
        // Direct exit only stops host threads. Device/stream/driver resources are left to process exit
        // and driver APP-exit cleanup; detach stream pointers because this device is removed from Runtime.
        ctrlStream_ = nullptr;
        primaryStream_ = nullptr;
        if (engine_ == nullptr) {
            return RT_ERROR_NONE;
        }
        return engine_->Stop();
    }

    // Handle the pending stop while HDC is still available.
    AicpuTimeoutManager::CheckAndStopAicpuProcess(this);

    bool isThreadAlive = false;
    const bool isDisableThread = rt->GetDisableThread();

    if (rt->IsStreamSyncEsched()) {
        const rtError_t ret = NpuDriver::EschedDettachDevice(deviceId_);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_DEBUG, "The return of esched detach device is %d.", ret);
        }
    }
    UnregisterAllProgram();

    if (IsStarsPlatform()) {
        isThreadAlive = true;
    } else {
        if (isDisableThread) {
            isThreadAlive = engine_->CheckMonitorThreadAlive();
        } else {
            isThreadAlive = engine_->CheckReceiveThreadAlive() && engine_->CheckSendThreadAlive();
        }
    }

    if (isThreadAlive) {
        rtError_t error = RT_ERROR_NONE;
        if ((GetSqExecTimesSvmBaseAddr_() != nullptr) &&
            (GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_NORMAL))) {
            (void)SendTaskToUnsetSqExecTimesAddr(this);
        }

        if ((deviceErrorProc_ != nullptr) && (GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_NORMAL))) {
            error = deviceErrorProc_->SendTaskToStopUseRingBuffer();
        }

        if (Runtime::Instance()->GetDisableThread()) {
            if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
                (void)TaskReclaimAllStream(this);
            } else {
                uint32_t taskId = 0U;
                (void)engine_->TaskReclaim(UINT32_MAX, false, taskId);
            }
        } else {
            WaitCompletion();
        }

        if (ctrlStream_ != nullptr) {
            if (isDisableThread) {
                DeleteStream(ctrlStream_);
            }
            ctrlStream_ = nullptr;
        }
        if (eventPool_ != nullptr) {
            eventPool_->FreeAllEvent();
        }
        bool isEventQueueEmpty = false;
        while (!isEventQueueEmpty) {
            {
                const std::unique_lock<std::mutex> lk(freeEventMutex_);
                isEventQueueEmpty = (freeEventQueueHead_ == freeEventQueueTail_);
            }
            (void)sched_yield();
        }
        if (primaryStream_ != nullptr) {
            if (GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_NORMAL)) {
                (void)primaryStream_->TearDown(true);
            }
            if (isDisableThread) {
                DeleteStream(primaryStream_);
            }
            primaryStream_ = nullptr;
        }
        WaitCompletion();

        if ((error == RT_ERROR_NONE) && (deviceErrorProc_ != nullptr)) {
            (void)deviceErrorProc_->DestroyDeviceRingBuffer();
        }
    } else {
        RT_LOG(RT_LOG_INFO, "No thread alive.");
    }
    FreeStackPhyBase();
    FreeCustomerStackPhyBase();
    (void)FreeSimtStackPhyBase();
    SetPageFaultBaseCnt(0U);
    SetPageFaultBaseTime(0U);
    FreeProfSwitchAddr();
    FreeUserBufAddr();
    FreeFftsPlusArgHandleCache();
    FreeSqExecTimesSvm();
    return engine_->Stop();
}

rtError_t RawDevice::ProcDeviceErrorInfo(TaskInfo* const taskPtr)
{
#ifndef CFG_DEV_PLATFORM_PC
    if (deviceErrorProc_ != nullptr) {
        // call function one time, it means has an error in device;
        deviceErrorProc_->ProduceProcNum();
        if (taskPtr != nullptr) {
            deviceErrorProc_->SetRealFaultTaskPtr(taskPtr);
        }
        return deviceErrorProc_->ProcErrorInfo(taskPtr);
    }
#endif
    UNUSED(taskPtr);
    return RT_ERROR_DEVICE_RINGBUFFER_NOT_INIT;
}

bool RawDevice::IsPrintStreamTimeoutSnapshot()
{
    if (deviceErrorProc_ != nullptr) {
        return deviceErrorProc_->IsPrintStreamTimeoutSnapshot();
    }
    return true;
}

void RawDevice::GetErrorPcArr(const uint16_t devId, uint64_t** errorPc, uint32_t* cnt) const
{
    if (deviceErrorProc_ != nullptr) {
        deviceErrorProc_->GetErrorPcArr(devId, errorPc, cnt);
    }
}

void RawDevice::SetSupportFlipVersionSwitch()
{
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_FLIP)) {
        if (CheckFeatureSupport(TS_FEATURE_FLIPTASK)) {
            supportFlipTask_ = true;
        }
    }
    RT_LOG(
        RT_LOG_DEBUG, "chipType=%u, tschVersion=%u, supportFlipTask_=%u", chipType, tschVersion_,
        static_cast<uint32_t>(supportFlipTask_));
}

rtError_t RawDevice::PrintStreamTimeoutSnapshotInfo()
{
    if (deviceErrorProc_ != nullptr) {
        return deviceErrorProc_->PrintStreamTimeoutSnapshotInfo();
    }
    return RT_ERROR_NONE;
}

void* RawDevice::GetSnapshotAddr()
{
    if (deviceErrorProc_ != nullptr) {
        return deviceErrorProc_->GetSnapshotAddr();
    }
    return nullptr;
}

uint32_t RawDevice::GetSnapshotLen()
{
    if (deviceErrorProc_ != nullptr) {
        return deviceErrorProc_->GetSnapshotLen();
    }
    return 0;
}

rtError_t RawDevice::UpdateTimeoutConfig()
{
    if (GetAicpuMonitorClosedStatus()) {
        RT_LOG(RT_LOG_DEBUG, "AI CPU monitor is closed, skip updating timeout config, device_id=%u.", deviceId_);
        return RT_ERROR_NONE;
    }
    Stream* const stm = GetCtrlStream(primaryStream_);
    const RtTimeoutConfig& timeoutConfig = Runtime::Instance()->GetTimeoutConfig();

    if ((!timeoutConfig.isCfgOpWaitTaskTimeout) && (!timeoutConfig.isCfgOpExcTaskTimeout)) {
        RT_LOG(RT_LOG_INFO, "No need to update timeout config.");
        return RT_ERROR_NONE;
    }
    auto props = GetDevProperties();
    if (props.timeoutUpdateMethod == TimeoutUpdateMethod::TIMEOUT_SET_WITH_AICPU) {
        // set op exec time out depend on aicpu in AS31XM1X
        ERROR_RETURN_MSG_INNER(
            Runtime::Instance()->StartAicpuSd(this),
            "Failed to update timeout configuration. Failed to check and start TsdOpenAicpuSd.");
    }

    if (props.timeoutUpdateMethod == TimeoutUpdateMethod::TIMEOUT_WITHOUT_TASK) {
        return RT_ERROR_NONE;
    }

    if (props.timeoutUpdateMethod == TimeoutUpdateMethod::TIMEOUT_WITHOUT_UPDATE) {
        return UpdateTimeoutConfigTaskSubmitDavid(stm, timeoutConfig);
    }

    NULL_PTR_RETURN_MSG(stm, RT_ERROR_STREAM_NULL);
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* timeoutTask = stm->AllocTask(&submitTask, TS_TASK_TYPE_TASK_TIMEOUT_SET, errorReason);
    NULL_PTR_RETURN_MSG(timeoutTask, errorReason);

    // if config first then setdevice maybe error
    TimeoutSetTaskInitV1(timeoutTask);
    if (timeoutConfig.isCfgOpWaitTaskTimeout) {
        TimeoutSetTaskUpdate(timeoutTask, RT_TIMEOUT_TYPE_OP_WAIT, timeoutConfig.opWaitTaskTimeout);
    }

    if (timeoutConfig.isCfgOpExcTaskTimeout) {
        uint32_t opExcTaskTimeout = static_cast<uint32_t>(timeoutConfig.opExcTaskTimeout / RT_TIMEOUT_MS_TO_US);
        if (props.timeoutUpdateMethod == TimeoutUpdateMethod::TIMEOUT_NEED_RESET) {
            opExcTaskTimeout = static_cast<uint32_t>(timeoutConfig.opExcTaskTimeout);
        }
        TimeoutSetTaskUpdate(timeoutTask, RT_TIMEOUT_TYPE_OP_EXECUTE, opExcTaskTimeout / RT_TIMEOUT_S_TO_MS);
    }

    rtError_t error = SubmitTask(timeoutTask);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE, "Failed to submit TaskTimeoutSetTask, retCode=%#x.", static_cast<uint32_t>(error));

    error = stm->Synchronize();
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));

    return error;

ERROR_RECYCLE:
    (void)GetTaskFactory()->Recycle(timeoutTask);
    return error;
}

Module* RawDevice::ModuleAlloc(Program* const prog)
{
    if (prog == nullptr) {
        return nullptr;
    }

    RefObject<Module*>* const refObj = modulesAllocator_->GetDataToItem(prog->Id_());
    if (refObj == nullptr) {
        return nullptr;
    }
    if (refObj->IncRef()) {
        return refObj->GetVal();
    }

    Module* mdl = new (std::nothrow) Module(this);
    COND_RETURN_AND_MSG_OUTER(mdl == nullptr, nullptr, ErrorCode::EE1013, sizeof(Module), "new");
    if (mdl->Load(prog) != RT_ERROR_NONE) {
        refObj->ResetValForAbort();
        delete mdl;
        mdl = nullptr;
        return nullptr;
    }

    refObj->SetVal(mdl);
    (void)Runtime::Instance()->GetProgram(prog);
    return mdl;
}

bool RawDevice::ModuleRetain(Module* const mdl)
{
    if (mdl == nullptr) {
        return false;
    }

    Program* program = mdl->GetProgram();
    if (program == nullptr) {
        return false;
    }

    RefObject<Module*>* const refObj = modulesAllocator_->GetDataToItem(program->Id_());
    if (refObj == nullptr) {
        return false;
    }

    return refObj->TryIncRef();
}

bool RawDevice::ModuleRelease(Module* mdl)
{
    if ((mdl == nullptr) || (mdl->GetProgram() == nullptr)) {
        return false;
    }
    Program* program = mdl->GetProgram();
    if (!modulesAllocator_->CheckIdValid(program->Id_())) {
        return false;
    }

    bool needReset = false;
    RefObject<Module*>* const refObj = modulesAllocator_->GetDataToItem(program->Id_());
    if (refObj == nullptr) {
        return false;
    }

    if (!refObj->TryDecRef(needReset)) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "The module is being double freed on the raw device.");
        return false;
    }

    if (!needReset) {
        return false;
    }

    refObj->ResetVal();

    Runtime::Instance()->PutProgram(program);
    delete mdl;
    mdl = nullptr;
    return true;
}

rtError_t RawDevice::DevSetLimit(const rtLimitType_t type, const uint32_t val)
{
    RT_LOG(
        RT_LOG_WARNING, "DevSetLimit, device_id=%u, type=%s, value=%u.", Id_(), LimitTypeToString(type).c_str(), val);
    if (type == RT_LIMIT_TYPE_LOW_POWER_TIMEOUT) {
        return RT_ERROR_NONE;
    }
    RT_LOG(RT_LOG_WARNING, "limit type wrong!,type=%s", LimitTypeToString(type).c_str());
    return RT_ERROR_NONE;
}

rtError_t RawDevice::DevSetTsId(const uint32_t taskSchId)
{
    RT_LOG(RT_LOG_INFO, "tsId=%u", taskSchId);
    tsId_ = taskSchId;
    return RT_ERROR_NONE;
}

rtError_t RawDevice::DevSetOnlineProfStart(const bool profEnable)
{
    RT_LOG(RT_LOG_INFO, "DevSetOnlineProf Enable.");
    onProfEnable_.Set(profEnable);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::AicpuModelLoad(void* const modelInfo) { return aicpuSdAgent_.AicpuModelLoad(modelInfo); }

rtError_t RawDevice::AicpuModelDestroy(const uint32_t modelId) { return aicpuSdAgent_.AicpuModelDestroy(modelId); }

rtError_t RawDevice::AicpuModelExecute(const uint32_t modelId) { return aicpuSdAgent_.AicpuModelExecute(modelId); }

rtError_t RawDevice::AicpuModelAbort(const uint32_t modelId)
{
    (void)modelId;
    RT_LOG(RT_LOG_ERROR, "AicpuModelAbort is not implemented.");
    return RT_ERROR_NONE;
}

rtError_t RawDevice::DatadumpInfoLoad(const void* const dumpInfo, const uint32_t length)
{
    return aicpuSdAgent_.DatadumpInfoLoad(dumpInfo, length);
}

rtError_t RawDevice::AllocMemForSqVirtualArr()
{
    const uint64_t allocSize = static_cast<uint64_t>(GetDevProperties().rtsqDepth * sizeof(uint64_t));
    rtError_t error = driver_->DevMemAllocWithBackupFlag(
        &sqVirtualArrBaseAddr_, allocSize, RT_MEMORY_DDR, deviceId_, DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    ERROR_RETURN(
        error,
        "Device memory allocation for SQ virtual addr failed, retCode=%#x, device_id=%u, "
        "size = %#" PRIx64 "(bytes).",
        static_cast<uint32_t>(error), deviceId_, allocSize);
    error = driver_->MemSetSync(sqVirtualArrBaseAddr_, allocSize, 0U, allocSize);
    ERROR_RETURN(
        error, "Failed to memset value, size=%#" PRIx64 "(bytes), retCode=%#x.", allocSize,
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

void RawDevice::DelStreamFromMessageQueue(Stream* const stm)
{
    if (messageQueue_ == nullptr) {
        return;
    }

    const std::unique_lock<std::mutex> lk(messageQueueMutex_);
    uint32_t head = messageQueueHead_;
    const uint32_t tail = messageQueueTail_;

    while (head != tail) {
        if (messageQueue_[head] == RtPtrToValue(stm)) {
            messageQueue_[head] = 0ULL;
        }
        head = (head + 1U) % messageQueueSize_;
    }
    return;
}

bool RawDevice::AddStreamToMessageQueue(Stream* stm)
{
    if (messageQueue_ == nullptr) {
        return false;
    }

    const std::unique_lock<std::mutex> lk(messageQueueMutex_);
    if (((messageQueueTail_ + 1U) % messageQueueSize_) == messageQueueHead_) {
        RT_LOG(RT_LOG_EVENT, "message queue is full, head=%u, tail=%u", messageQueueHead_, messageQueueTail_);
        return false;
    }

    /* current stream is exits, do not add to message queue */
    uint32_t head = messageQueueHead_;
    const uint32_t tail = messageQueueTail_;
    const uint64_t addStm = RtPtrToValue(stm);
    while (head != tail) {
        if (messageQueue_[head] == addStm) {
            return false;
        }
        head = (head + 1U) % messageQueueSize_;
    }

    messageQueue_[messageQueueTail_] = addStm;
    messageQueueTail_ = (messageQueueTail_ + 1U) % messageQueueSize_;
    return true;
}

Stream* RawDevice::GetNextRecycleStream()
{
#if !(defined(__arm__))
    if ((messageQueue_ == nullptr) || (messageQueueHead_ == messageQueueTail_)) {
        return nullptr;
    }

    const std::unique_lock<std::mutex> lk(messageQueueMutex_);

    /* find the first stream which is not null */
    while ((messageQueueHead_ != messageQueueTail_) && (messageQueue_[messageQueueHead_] == 0ULL)) {
        messageQueueHead_ = (messageQueueHead_ + 1U) % messageQueueSize_;
    }

    /* update the queue head */
    Stream* recycleStream = RtPtrToPtr<Stream*>(messageQueue_[messageQueueHead_]);
    messageQueue_[messageQueueHead_] = 0ULL;
    if (messageQueueHead_ != messageQueueTail_) {
        messageQueueHead_ = (messageQueueHead_ + 1U) % messageQueueSize_;
    }
    if (recycleStream != nullptr) {
        recycleStream->SetThreadProcFlag(true);
    }
    return recycleStream;
#else
    return nullptr;
#endif
}

void RawDevice::CreateMessageQueue()
{
    if ((Runtime::Instance()->GetDisableThread()) &&
        (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_MESSAGE_QUEUE)) &&
        (Driver_()->GetRunMode() == RT_RUN_MODE_ONLINE)) {
        const uint32_t arraySize = messageQueueSize_;
        messageQueue_ = new (std::nothrow) uint64_t[arraySize]();
        COND_RETURN_VOID_AND_MSG_OUTER(
            messageQueue_ == nullptr, ErrorCode::EE1013, arraySize * sizeof(uint64_t), "new");

        (void)memset_s(messageQueue_, arraySize * sizeof(uint64_t), 0x0, arraySize * sizeof(uint64_t));
    }
}

void RawDevice::CreateFreeEventQueue()
{
    constexpr uint32_t arraySize = FREE_EVENT_QUEUE_SIZE;

    freeEvent_ = new (std::nothrow) int32_t[arraySize]();
    COND_RETURN_VOID_AND_MSG_OUTER(freeEvent_ == nullptr, ErrorCode::EE1013, arraySize * sizeof(int32_t), "new");

    (void)memset_s(freeEvent_, arraySize * sizeof(int32_t), 0x0, arraySize * sizeof(int32_t));
}

Stream* RawDevice::GetCtrlStream(Stream* const stream) const
{
    // dc,cloud继续用ctrl stm,stars形态用ctrl sq
    if ((Runtime::Instance()->GetDisableThread()) /* virtual situation, not enough sq for ctrlsq */
        && (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_STREAM_CTRL)) &&
        (GetTschVersion() >= static_cast<uint32_t>(TS_VERSION_CTRL_SQ)) && (CtrlStream_() != nullptr)) {
        return CtrlStream_();
    } else if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ) && (ctrlSQ_.get() != nullptr)) {
        return GetCtrlSQ().GetStream();
    } else {
        return stream;
    }
}

Stream* RawDevice::GetCtrlSQStream(Stream* const stream) const
{
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ) && (ctrlSQ_.get() != nullptr)) {
        return GetCtrlSQ().GetStream();
    } else {
        return stream;
    }
}

bool RawDevice::AllocHcclIndex(uint16_t& hcclIndex, uint16_t stmid)
{
    if (hcclStreamSize_ >= MAX_HCCL_STREAM_NUM) {
        noIndexHcclStmId = stmid;
        return false;
    }
    hcclIndex = hcclStream[hcclStreamSize_];
    hcclStream[hcclStreamSize_] = stmid;
    hcclStreamSize_++;
    return true;
}

void RawDevice::FreeHcclIndex(uint16_t stmid)
{
    if (hcclStreamSize_ == 0U) {
        RT_LOG(RT_LOG_ERROR, "hcclStreamSize=0, nothing to free.");
        return;
    }
    for (uint32_t i = 0; (i < hcclStreamSize_) && (i < MAX_HCCL_STREAM_NUM); ++i) {
        if (stmid == hcclStream[i]) {
            hcclStream[i] = hcclStream[hcclStreamSize_ - 1U];
            hcclStream[hcclStreamSize_ - 1U] = i;
            hcclStreamSize_--;
            RT_LOG(RT_LOG_INFO, "Free hccl index stream_id=%hu, hccl size=%hu.", stmid, hcclStreamSize_);
            return;
        }
    }
    RT_LOG(RT_LOG_ERROR, "Free stream_id=%hu is not found in array, size=%u.", stmid, hcclStreamSize_);
    return;
}

bool RawDevice::PopNextPoolFreeEventId()
{
    freeEventMutex_.lock();
    if (freeEventQueueHead_ == freeEventQueueTail_) {
        freeEventMutex_.unlock();
        return false;
    }

    const int32_t evenId = freeEvent_[freeEventQueueHead_];
    freeEventQueueHead_ = (freeEventQueueHead_ + 1U) % FREE_EVENT_QUEUE_SIZE;
    freeEventMutex_.unlock();
    FreePoolEvent(evenId);
    RT_LOG(RT_LOG_INFO, "pool get recycle event_id=%d.", evenId);
    return true;
}

bool RawDevice::IsNeedFreeEventId() { return (freeEventQueueHead_ != freeEventQueueTail_); }

void RawDevice::PushNextPoolFreeEventId(int32_t eventId)
{
    // only 71/ 51 support event pool
    if (IsStarsPlatform() && GetIsChipSupportRecycleThread()) {
        (void)FreePoolEvent(eventId);
        return;
    }
    if (freeEvent_ == nullptr) {
        return;
    }

    freeEventMutex_.lock();
    if (((freeEventQueueTail_ + 1U) % FREE_EVENT_QUEUE_SIZE) == freeEventQueueHead_) {
        freeEventMutex_.unlock();
        RT_LOG(RT_LOG_DEBUG, "event queue is full, head=%u, tail=%u", freeEventQueueHead_, freeEventQueueTail_);
        return;
    }

    freeEvent_[freeEventQueueTail_] = eventId;
    freeEventQueueTail_ = (freeEventQueueTail_ + 1U) % FREE_EVENT_QUEUE_SIZE;
    freeEventMutex_.unlock();
}

rtError_t RawDevice::FreeEventIdFromDrv(const int32_t eventId, const uint32_t eventFlag, bool freeSyncFlag)
{
    rtError_t error = RT_ERROR_NONE;
    // for stars, no need to send task
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_NOTIFY_ONLY)) {
        const uint32_t flag = (eventFlag == RT_EVENT_MC2) ? RT_NOTIFY_MC2 : 0U;
        error =
            Driver_()->NotifyIdFree(static_cast<int32_t>(Id_()), static_cast<uint32_t>(eventId), DevGetTsId(), flag);
        ERROR_RETURN(
            error,
            "Event id tear down failed, device_id=%u, event_id=%d,"
            " retCode=%#x",
            Id_(), eventId, static_cast<uint32_t>(error));
        RT_LOG(RT_LOG_INFO, "device_id=%u, event_id=%d tear down.", Id_(), eventId);
        return error;
    } else if (IsStarsPlatform()) {
        error = Driver_()->EventIdFree(static_cast<int32_t>(eventId), Id_(), DevGetTsId(), eventFlag);
        ERROR_RETURN(
            error,
            "Event id tear down failed, device_id=%u, event_id=%d,"
            " retCode=%#x",
            Id_(), eventId, static_cast<uint32_t>(error));
        RT_LOG(RT_LOG_INFO, "device_id=%u, event_id=%d tear down.", Id_(), eventId);
        return error;
    } else {
        // no op
    }

    const auto tskFactory = GetTaskFactory();
    error = RT_ERROR_TASK_NEW;
    TaskInfo* tsk = tskFactory->Alloc(PrimaryStream_(), TS_TASK_TYPE_MAINTENANCE, error);
    NULL_PTR_GOTO_MSG_INNER(tsk, ERROR_RETURN, error, error);
    error = MaintenanceTaskInit(tsk, MT_EVENT_DESTROY, static_cast<uint32_t>(eventId), false, eventFlag);
    ERROR_GOTO(
        error, ERROR_RECYCLE, "Failed to init the event destruction task, device_id=%u, event_id=%d, retCode=%#x.",
        Id_(), eventId, static_cast<uint32_t>(error));
    if (freeSyncFlag == true) {
        const std::lock_guard<std::mutex> lock(syncEventMapLock_);
        syncEventMap_.insert(static_cast<uint16_t>(eventId));
        RT_LOG(RT_LOG_INFO, "event_id=%d, insert.", eventId);
    }

    error = SubmitTask(tsk);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE,
        "Failed to submit the event destruction task, device_id=%u, event_id=%d, "
        "retCode=%#x.",
        Id_(), eventId, static_cast<uint32_t>(error));
    if (freeSyncFlag == true) {
        bool needWait = true;
        bool isExist = true;
        while (needWait) {
            {
                const std::lock_guard<std::mutex> lock(syncEventMapLock_);
                isExist = syncEventMap_.find(static_cast<uint16_t>(eventId)) != syncEventMap_.end();
            }
            if (!isExist || (GetDevRunningState() != static_cast<uint32_t>(DEV_RUNNING_NORMAL))) {
                needWait = false;
            }
            (void)sched_yield();
        }
    }

    RT_LOG(RT_LOG_INFO, "device_id=%u, event_id=%d, freeSyncFlag=%d tear down.", Id_(), eventId, freeSyncFlag);
    return RT_ERROR_NONE;

ERROR_RECYCLE:
    (void)GetTaskFactory()->Recycle(tsk);
ERROR_RETURN:
    return error;
}

void RawDevice::CtrlResEntrySetup()
{
    ctrlRes_ = new (std::nothrow) CtrlResEntry();
    COND_RETURN_VOID_AND_MSG_OUTER(ctrlRes_ == nullptr, ErrorCode::EE1013, sizeof(CtrlResEntry), "new");
    const rtError_t error = ctrlRes_->Init(this);
    COND_PROC((error != RT_ERROR_NONE), DELETE_O(ctrlRes_);)
}

void RawDevice::TryFreeAllEventPoolId()
{
    if (eventPool_ == nullptr) {
        RT_LOG(RT_LOG_WARNING, "eventPool is nullptr, no need free.");
        return;
    }

    mmTimespec endTime = mmGetTickCount();
    const uint64_t beginCnt = static_cast<uint64_t>(lastUsagePoolTimeStamp_.tv_sec) * RT_MS_PER_S +
                              static_cast<uint64_t>(lastUsagePoolTimeStamp_.tv_nsec) / RT_MS_TO_NS;
    const uint64_t endCnt =
        static_cast<uint64_t>(endTime.tv_sec) * RT_MS_PER_S + static_cast<uint64_t>(endTime.tv_nsec) / RT_MS_TO_NS;
    const uint64_t count = (endCnt > beginCnt) ? (endCnt - beginCnt) : 0ULL;
    if (count > 3000U) {
        (void)eventPool_->FreeAllEvent();
    }
}
void RawDevice::PrintExceedLimitHcclStream()
{
    const std::lock_guard<std::mutex> lk(GetHcclStreamIndexMutex());
    if (noIndexHcclStmId == UINT32_MAX) {
        return;
    }
    const uint32_t streamId = noIndexHcclStmId;
    noIndexHcclStmId = UINT32_MAX;

    RT_LOG(
        RT_LOG_ERROR, "hccl streams greater than %u!, no index stream_id=%d", MAX_HCCL_STREAM_NUM,
        static_cast<int32_t>(streamId));
    for (uint16_t index = 0U; (index < hcclStreamSize_) && (index < MAX_HCCL_STREAM_NUM); index++) {
        RT_LOG(RT_LOG_ERROR, "index=%u, Hccl stream_id=%u", index, this->GetHcclStreamIdWithIndex(index));
    }
}

void RawDevice::CtrlStreamSetup()
{
    RT_LOG(RT_LOG_INFO, "[ctrlsq]New ctrlStream set up start.");
    if (ctrlRes_ == nullptr) {
        RT_LOG(RT_LOG_INFO, "ctrl stream is not set up, use normal stream.");
        return;
    }

    ctrlStream_ = new (std::nothrow) CtrlStream(this);
    COND_PROC_RETURN_VOID_AND_MSG_OUTER(
        ctrlStream_ == nullptr, ErrorCode::EE1013, DELETE_O(ctrlRes_), sizeof(CtrlStream), "new");

    const rtError_t error = ctrlStream_->Setup();
    COND_PROC((error != RT_ERROR_NONE), DeleteStream(ctrlStream_); DELETE_O(ctrlRes_); return;)
    RT_LOG(
        RT_LOG_INFO, "[ctrlsq]New ctrlStream ok, Runtime_alloc_size %zu(bytes), stream_id=%d.", sizeof(Stream),
        ctrlStream_->Id_());
    return;
}

void RawDevice::SetTschVersion(const uint32_t tschVersion)
{
    if ((tschVersion >= static_cast<uint32_t>(TS_VERSION_CTRL_SQ)) && (Runtime::Instance()->GetDisableThread()) &&
        (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_STREAM_CTRL))) {
        if (!ctrlStreamObj.IncRef()) {
            CtrlResEntrySetup();
            CtrlStreamSetup();
            ctrlStreamObj.SetVal(ctrlStream_);
        }
    }
    tschVersion_ = tschVersion;
    RT_LOG(RT_LOG_INFO, "Set tsch version=%u.", tschVersion);

    Runtime::Instance()->SetTsVersion(tschVersion);

    SetSupportFlipVersionSwitch();
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_GET_STARS_VERSION)) {
        return;
    }
#ifdef CFG_DEV_PLATFORM_PC
    SetTschVersionForCmodel();
#else
    if (tschVersion_ < static_cast<uint32_t>(TS_VERSION_EXPAND_STREAM_TASK)) {
        RT_LOG(
            RT_LOG_ERROR, "current tsch version [%u] is an old version and does not match the current runtime version.",
            tschVersion_);
    }
#endif
}

rtError_t RawDevice::GetStarsVersion()
{
#ifndef CFG_DEV_PLATFORM_PC
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_GET_STARS_VERSION)) {
        COND_PROC(IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MOCK_TS_VERSION),
                  SetTschVersion(static_cast<uint32_t>(TS_VERSION_LATEST)););
        return RT_ERROR_NONE;
    }
    Stream* stream = GetCtrlStream(PrimaryStream_());
    COND_RETURN_INFO(stream == nullptr, RT_ERROR_NONE, "primary stream is null");

    rtError_t error = RT_ERROR_NONE;
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_TS_COMMON_CPU)) {
        uint32_t tsfwVersion = 0U;
        error = driver_->GetTsfwVersion(deviceId_, tsId_, tsfwVersion);
        if (error == RT_ERROR_NONE) {
            SetTschVersion(tsfwVersion);
        }
    } else {
        error = stream->GetStarsVersion();
    }
    RT_LOG(RT_LOG_INFO, "send alloc get stars version task, stream_id=%d, retCode:%d", stream->Id_(), error);
    return error;
#else
    return RT_ERROR_NONE;
#endif
}

rtError_t RawDevice::AddAddrKernelNameMapTable(rtAddrKernelName_t& mapInfo)
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_NAME_MAP_TABLE)) {
        RT_LOG(RT_LOG_DEBUG, "Current platform is not supported.");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    COND_PROC(mapInfo.addr == 0U, return RT_ERROR_NONE);
    const std::unique_lock<std::mutex> lk(addrKernelNameMap_.mapMutex);
    const std::pair<std::map<uint64_t, std::string>::iterator, bool> ret =
        addrKernelNameMap_.mapInfo.insert(std::pair<uint64_t, std::string>(mapInfo.addr, mapInfo.kernelName));
    COND_RETURN_INFO(
        !ret.second, RT_ERROR_KERNEL_OFFSET,
        "Kernel address is already mapped, deviceId=%u, name=%s, addr=%#" PRIx64 ", mappedName=%s.", deviceId_,
        mapInfo.kernelName.c_str(), mapInfo.addr, ret.first->second.c_str());
    RT_LOG(
        RT_LOG_DEBUG, "insert deviceId:%u success, name:%s, addr:%#" PRIx64 ".", deviceId_, mapInfo.kernelName.c_str(),
        mapInfo.addr);
    return RT_ERROR_NONE;
}

std::string RawDevice::LookupKernelNameByAddr(const uint64_t addr) const
{
    const std::unique_lock<std::mutex> lk(addrKernelNameMap_.mapMutex);
    const auto iter = addrKernelNameMap_.mapInfo.find(addr);
    if (iter != addrKernelNameMap_.mapInfo.end()) {
        return iter->second;
    }
    return "not found kernel name";
}

void RawDevice::AddAddrBinHandleMapTable(const uint64_t addr, void* const handle)
{
    COND_PROC(addr == 0U, return);
    const std::unique_lock<std::mutex> lk(addrBinHandleMap_.mtx);
    addrBinHandleMap_.map[addr] = handle;
    RT_LOG(RT_LOG_DEBUG, "insert deviceid:%u success, addr:0x%llx, handle:0x%llx.", deviceId_, addr, handle);
}

void* RawDevice::LookupBinHandleByAddr(const uint64_t addr)
{
    const std::unique_lock<std::mutex> lk(addrBinHandleMap_.mtx);
    const auto& iter = addrBinHandleMap_.map.find(addr);
    if (iter != addrBinHandleMap_.map.end()) {
        return iter->second;
    }
    return nullptr;
}

rtError_t RawDevice::ReportRingBuffer(uint16_t* errorStreamId)
{
    if (deviceErrorProc_ != nullptr) {
        return deviceErrorProc_->ReportRingBuffer(errorStreamId);
    }
    return RT_ERROR_NONE;
}

void RawDevice::ProcessReportFastRingBuffer() const
{
    if (deviceErrorProc_ != nullptr) {
        deviceErrorProc_->ProcessReportFastRingBuffer();
    }
}

rtError_t RawDevice::ProcCleanRingbuffer()
{
    if (deviceErrorProc_ != nullptr) {
        return deviceErrorProc_->ProcCleanRingbuffer();
    }
    return RT_ERROR_NONE;
}

void RawDevice::ProcClearFastRingBuffer() const
{
    if (deviceErrorProc_ != nullptr) {
        return deviceErrorProc_->ProcClearFastRingBuffer();
    }
}

const std::map<uint32_t, uint32_t> RawDevice::tsFeatureMap_ = {
    {TS_FEATURE_STARS_COMPATIBILITY, RT_FEATURE_STARS_COMPATIBILITY},
    {TS_FEATURE_IPC_NOTICE_DC, RT_FEATURE_IPC_NOTICE_DC},
    {TS_FEATURE_FFTSPLUS_TASKID_SAME_FIX, RT_FEATURE_FFTSPLUS_TASKID_SAME_FIX},
    {TS_FEATURE_OVER_FLOW_DEBUG, RT_FEATURE_OVER_FLOW_DEBUG},
    {TS_FEATURE_D2D_ADDR_ASYNC, RT_FEATURE_D2D_ADDR_ASYNC},
    {TS_FEATURE_FLIPTASK, RT_FEATURE_FLIPTASK},
    {TS_FEATURE_FFTSPLUS_TIMEOUT, RT_FEATURE_FFTSPLUS_TIMEOUT},
    {TS_FEATURE_MC2_RTS_SUPPORT_HCCL, RT_FEATURE_MC2_RTS_SUPPORT_HCCL},
    {TS_FEATURE_IPC_NOTICE_CLOUD_V2, RT_FEATURE_IPC_NOTICE_CLOUD_V2},
    {TS_FEATURE_MC2_RTS_SUPPORT_HCCL_DC, RT_FEATURE_MC2_RTS_SUPPORT_HCCL_DC},
    {TS_FEATURE_REDUCE_V2_SUPPORT_DC, RT_FEATURE_SUPPORT_REDUCEASYNC_V2_DC},
    {TS_FEATURE_TILING_KEY_SINK, RT_FEATURE_TILING_KEY_SINK},
    {TS_FEATURE_MC2_ENHANCE, RT_FEATURE_MC2_ENHANCE},
    {TS_FEATURE_TASK_SAME_FOR_ALL, RT_FEATURE_FFTSPLUS_TASKID_SAME_FOR_ALL},
    {TS_FEATURE_TASK_ABORT, RT_FEATURE_TASK_ABORT}};

uint32_t RawDevice::ConvertTsFeature(const uint32_t tsFeature) const
{
    uint32_t feature = RT_FEATURE_MAX;
    const auto it = tsFeatureMap_.find(tsFeature);
    if (it != tsFeatureMap_.end()) {
        feature = it->second;
    } else {
        RT_LOG(RT_LOG_WARNING, "tsFeature=%u should not use old solution.", tsFeature);
    }
    return feature;
}

bool RawDevice::CheckFeatureSupport(const uint32_t tsFeature) const
{
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_TSCH_PACAGE_COMPATABLE)) {
        return true;
    }

    if ((tschCapability_ != nullptr) && (tschCapaDepth_ != 0U)) {
        return CheckTschCapability(tsFeature);
    }

    // use old solution
    const uint32_t feature = ConvertTsFeature(tsFeature);
    return CheckFeatureIsSupportOld(tschVersion_, static_cast<rtFeature>(feature));
}

bool RawDevice::CheckTschCapability(const uint32_t tsFeature) const
{
    const uint32_t pos = (tsFeature / ONE_BYTE_BITS) % tschCapaDepth_;
    if (pos >= tschCapaLen_) {
        return false;
    }

    const bool isSupport = ((static_cast<uint32_t>(tschCapability_[pos]) >> (tsFeature % ONE_BYTE_BITS)) & 1U);
    return isSupport;
}

rtError_t RawDevice::EnableP2PWithOtherDevice(const uint32_t peerPhyDeviceId)
{
    uint32_t phyDeviceId = 0U;
    auto error = driver_->GetDevicePhyIdByIndex(deviceId_, &phyDeviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    uint32_t peerDeviceId = 0U;
    error = driver_->GetDeviceIndexByPhyId(peerPhyDeviceId, &peerDeviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    if (phyDeviceId != peerPhyDeviceId) {
        error = NpuDriver::EnableP2P(peerDeviceId, phyDeviceId, 0U);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        error = NpuDriver::EnableP2P(deviceId_, peerPhyDeviceId, 0U);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }
    return RT_ERROR_NONE;
}

rtError_t RawDevice::WriteDevString(void* const dest, const size_t max, const char_t* const str)
{
    const size_t devStrLen = strnlen(str, max);
    COND_RETURN_ERROR(
        devStrLen == 0UL, RT_ERROR_INVALID_VALUE,
        "Failed to write device string, string length must be greater than 0.");

    const size_t devStrBufLen = devStrLen + 1UL;
    rtError_t error = driver_->MemSetSync(dest, devStrBufLen, 0U, devStrBufLen);
    ERROR_RETURN(error, "Failed to memset string, size=%zu, retCode=%#x.", devStrBufLen, static_cast<uint32_t>(error));
    error = driver_->MemCopySync(
        dest, static_cast<uint64_t>(devStrLen), str, static_cast<uint64_t>(devStrLen), RT_MEMCPY_HOST_TO_DEVICE);
    ERROR_RETURN(
        error, "Failed to copy memory for string, size=%zu(bytes), kind=%s, retCode=%#x.", devStrLen,
        MemcpyKindToStr(RT_MEMCPY_HOST_TO_DEVICE), static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t RawDevice::WriteDevValue(void* const dest, const size_t size, const void* const data)
{
    COND_RETURN_ERROR(
        size == 0U, RT_ERROR_INVALID_VALUE, "Failed to write device value, data size(%zu) must be greater than 0.",
        size);

    rtError_t error = driver_->MemSetSync(dest, static_cast<uint64_t>(size), 0U, static_cast<uint64_t>(size));
    ERROR_RETURN(error, "Failed to memset string, size=%zu, retCode=%#x.", size, static_cast<uint32_t>(error));
    error = driver_->MemCopySync(
        dest, static_cast<uint64_t>(size), data, static_cast<uint64_t>(size), RT_MEMCPY_HOST_TO_DEVICE);
    ERROR_RETURN(
        error, "Failed to copy memory value, size=%zu(bytes), kind=%s, retCode=%#x.", size,
        MemcpyKindToStr(RT_MEMCPY_HOST_TO_DEVICE), static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t RawDevice::InitPrintInfo()
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_ERROR_MSG_INNER(rt == nullptr, RT_ERROR_INSTANCE_NULL, "Runtime instance is null.");
    printblockLen_ = rt->GetSimdPrintFifoSize();
    auto props = GetDevProperties();
    const uint64_t totalCoreNum = static_cast<uint64_t>(props.aicNum) + static_cast<uint64_t>(props.aivNum);
    rtError_t ret =
        driver_->DevMemAllocWithBackupFlag(&printfAddr_, printblockLen_ * totalCoreNum, RT_MEMORY_HBM, deviceId_);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "Malloc mem failed, device_id=%u, ret=%u.", deviceId_, ret);

    // 如果初始化失败，需要free后返回
    ret = InitPrintf(printfAddr_, printblockLen_, this);
    if (ret != RT_ERROR_NONE) {
        (void)driver_->DevMemFree(printfAddr_, deviceId_);
        printfAddr_ = nullptr;
        RT_LOG(RT_LOG_ERROR, "InitPrintf failed, device_id=%u, ret=%u.", deviceId_, ret);
        return ret;
    }
    RT_LOG(
        RT_LOG_DEBUG, "InitPrintInfo succ, device_id=%u, printfAddr_=%p, printblockLen_=%u.", deviceId_, printfAddr_,
        printblockLen_);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::InitSimtPrintInfo()
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_ERROR_MSG_INNER(rt == nullptr, RT_ERROR_INSTANCE_NULL, "Runtime instance is null.");
    simtPrintLen_ = rt->GetSimtPrintFifoSize();

    rtError_t ret = driver_->DevMemAllocWithBackupFlag(&simtPrintfAddr_, simtPrintLen_, RT_MEMORY_HBM, deviceId_);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "Malloc mem failed, device_id=%u, ret=%u.", deviceId_, ret);

    // 如果初始化失败，需要free后返回
    ret = InitSimtPrintf(simtPrintfAddr_, simtPrintLen_, driver_);
    if (ret != RT_ERROR_NONE) {
        (void)driver_->DevMemFree(simtPrintfAddr_, deviceId_);
        simtPrintfAddr_ = nullptr;
        RT_LOG(RT_LOG_ERROR, "InitSimtPrintf failed, device_id=%u, ret=%u.", deviceId_, ret);
        return ret;
    }
    RT_LOG(
        RT_LOG_DEBUG, "InitSimtPrintf succ, device_id=%u, simtPrintfAddr_=%p, simtPrintLen_=%u.", deviceId_,
        simtPrintfAddr_, simtPrintLen_);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::ParseSimtPrintInfo()
{
    if (!simtEnable_) {
        return RT_ERROR_NONE;
    }
    rtError_t ret = RT_ERROR_NONE;
    if (simtPrintfAddr_ == nullptr) {
        RT_LOG(RT_LOG_EVENT, "Printf addr is nullptr when parsing simt print info, device_id=%u", deviceId_);
        ret = InitSimtPrintInfo();
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret, "InitSimtPrintInfo failed, device_id=%u, ret=%u.", deviceId_, ret);
    }

    uint32_t userDeviceId = deviceId_;
    if (Runtime::Instance()->GetUserDevIdByDeviceId(deviceId_, &userDeviceId, false, false, true) != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_WARNING, "GetUserDevIdByDeviceId failed, fallback to driver deviceId=%u.", deviceId_);
        userDeviceId = deviceId_;
    }
    rtParseDfxInfoFunc const cb = GetParseDfxInfoFunc();
    if (cb != nullptr) {
        ret = ParseSimtPrintfV2(simtPrintfAddr_, simtPrintLen_, driver_, userDeviceId);
    } else {
        ret = ParseSimtPrintf(simtPrintfAddr_, simtPrintLen_, driver_, this);
    }
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "ParseSimtPrintInfo failed, device_id=%u, ret=%u.", deviceId_, ret);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::ParseSimdPrintInfo()
{
    if (!simdEnable_) {
        return RT_ERROR_NONE;
    }
    rtError_t ret = RT_ERROR_NONE;
    if (printfAddr_ == nullptr) {
        RT_LOG(RT_LOG_EVENT, "Printf addr is nullptr when parsing simd print info, device_id=%u", deviceId_);
        ret = InitPrintInfo();
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "InitPrintInfo failed, device_id=%u, ret=%u.", deviceId_, ret);
    }

    uint32_t userDeviceId = deviceId_;
    if (Runtime::Instance()->GetUserDevIdByDeviceId(deviceId_, &userDeviceId, false, false, true) != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_WARNING, "GetUserDevIdByDeviceId failed, fallback to driver deviceId=%u.", deviceId_);
        userDeviceId = deviceId_;
    }
    rtParseDfxInfoFunc const cb = GetParseDfxInfoFunc();
    if (cb != nullptr) {
        ret = ParsePrintfV2(printfAddr_, printblockLen_, driver_, userDeviceId);
    } else {
        ret = ParsePrintf(printfAddr_, printblockLen_, driver_);
    }
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "ParsePrintf failed, device_id=%u, ret=%u.", deviceId_, ret);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::ParseSimdPrintInfoWithLock()
{
    std::unique_lock<std::mutex> l(printfMtx_);
    return ParseSimdPrintInfo();
}

rtError_t RawDevice::ParsePrintInfo()
{
    std::unique_lock<std::mutex> l(printfMtx_);
    // 最多等待200ms，或被WakeUpPrintf唤醒
    (void)printfCv_.wait_for(l, std::chrono::milliseconds(200));
    (void)ParseSimdPrintInfo();
    (void)ParseSimtPrintInfo();
    (void)ParseAicpuPrintInfo();
    ++parseCounter_;
    return RT_ERROR_NONE;
}

void RawDevice::WakeUpPrintf() { printfCv_.notify_one(); }

void RawDevice::WaitForParsePrintf()
{
    if (!engine_->isEnablePrintfThread()) {
        RT_LOG(RT_LOG_DEBUG, "The print thread is not enabled.");
        return;
    }
    uint64_t curParseCounter = parseCounter_;
    uint32_t i = 0;

    RT_LOG(RT_LOG_DEBUG, "Wait for the last print thread, print count=%llu!", curParseCounter);
    WakeUpPrintf();
    while (curParseCounter == parseCounter_) {
        if (i == WAIT_PRINTF_THREAD_TIME_MAX) {
            break;
        }
        i++;
        (void)mmSleep(1U);
    }
    curParseCounter = parseCounter_;
    RT_LOG(RT_LOG_DEBUG, "Wait for the last print thread, success, print count=%llu!", curParseCounter);
}

rtError_t RawDevice::GetPrintSimdAddress(uint64_t* const addr)
{
    std::unique_lock<std::mutex> l(printfMtx_);
    rtError_t ret = RT_ERROR_NONE;
    if (printfAddr_ == nullptr) {
        ret = InitPrintInfo();
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "InitPrintInfo failed, device_id=%u, ret=%u.", deviceId_, ret);
    }
    simdEnable_ = true;
    *addr = RtPtrToPtr<uint64_t>(printfAddr_);
    return ret;
}

rtError_t RawDevice::GetPrintFifoAddrAndCreateThread(uint64_t* const addr, const uint32_t model)
{
    std::unique_lock<std::mutex> l(printfMtx_);
    rtError_t ret = RT_ERROR_NONE;
    if (model == PRINT_SIMD) {
        if (printfAddr_ == nullptr) {
            ret = InitPrintInfo();
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret, "InitPrintInfo failed, device_id=%u, ret=%u.", deviceId_, ret);
        }
        // 内部会判空保证不重复创建线程
        ret = engine_->CreatePrintfThread();
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret, "CreatePrintfThread failed, device_id=%u, ret=%u.", deviceId_, ret);
        simdEnable_ = true;
        *addr = RtPtrToPtr<uint64_t>(printfAddr_);
    } else if (model == PRINT_SIMT) {
        if (simtPrintfAddr_ == nullptr) {
            ret = InitSimtPrintInfo();
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret, "InitSimtPrintInfo failed, device_id=%u, ret=%u.", deviceId_, ret);
            ret = engine_->CreatePrintfThread();
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret, "CreatePrintfThread failed, device_id=%u, ret=%u.", deviceId_, ret);
        }
        simtEnable_ = true;
        *addr = RtPtrToPtr<uint64_t>(simtPrintfAddr_);
    } else if (model == PRINT_AICPU) {
        if (aicpuPrintfAddr_ == nullptr) {
            ret = InitAicpuPrintInfo();
            COND_RETURN_WARN(
                (ret != RT_ERROR_NONE), ret, "InitAicpuPrintInfo failed, device_id=%u, ret=%u.", deviceId_, ret);
        }
        ret = engine_->CreatePrintfThread();
        COND_RETURN_WARN(
            (ret != RT_ERROR_NONE), ret, "CreatePrintfThread failed, device_id=%u, ret=%u.", deviceId_, ret);
        *addr = RtPtrToPtr<uint64_t>(aicpuPrintfAddr_);
    } else {
        ret = RT_ERROR_INVALID_VALUE;
        RT_LOG(RT_LOG_ERROR, "Invalid parallelism model, model=%u, device_id=%u, ret=%u.", model, deviceId_, ret);
    }

    return ret;
}

rtError_t RawDevice::StoreEndGraphNotifyInfo(
    const uint32_t streamId, Model* captureModel, uint32_t endGraphNotifyPos, uint64_t expectTotalRecvCqeCnt)
{
    auto key = std::make_tuple(streamId, captureModel);
    size_t numOfPos = 0U;

    captureModelExeInfoLock_.lock();

    auto it = captureModelExeInfoMap_.find(key);
    if (it == captureModelExeInfoMap_.end()) {
        numOfPos = 1U;
        (void)captureModelExeInfoMap_.emplace(
            key, std::list<std::pair<uint32_t, uint64_t>>(numOfPos, {endGraphNotifyPos, expectTotalRecvCqeCnt}));
    } else {
        std::list<std::pair<uint32_t, uint64_t>>& posList = captureModelExeInfoMap_[key];
        (void)posList.emplace_back(endGraphNotifyPos, expectTotalRecvCqeCnt);
        numOfPos = posList.size();
    }

    captureModelExeInfoLock_.unlock();

    RT_LOG(
        RT_LOG_INFO,
        "Store exeStreamId=%u captureModelId=%u endGraphNotifyPos=%u in captureModelExeInfoMap_, numOfPos=%zu.",
        streamId, captureModel->Id_(), endGraphNotifyPos, numOfPos);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::DeleteEndGraphNotifyInfo(
    const uint32_t streamId, Model* captureModel, uint32_t endGraphNotifyPos, const uint32_t errCode)
{
    COND_PROC((captureModel == nullptr), return RT_ERROR_NONE);
    auto key = std::make_tuple(streamId, captureModel);
    uint32_t numOfPos = 0;

    captureModelExeInfoLock_.lock();

    auto it = captureModelExeInfoMap_.find(key);
    if (it != captureModelExeInfoMap_.end()) {
        std::list<std::pair<uint32_t, uint64_t>>& posList = captureModelExeInfoMap_[key];
        auto posIt = std::find_if(
            posList.begin(), posList.end(),
            [endGraphNotifyPos](const std::pair<uint32_t, uint64_t>& item) { return item.first == endGraphNotifyPos; });
        if (posIt != posList.end()) {
            (void)posList.erase(posIt);
        } else {
            captureModelExeInfoLock_.unlock();
            return RT_ERROR_NONE;
        }

        numOfPos = posList.size();
        if (posList.empty()) {
            (void)captureModelExeInfoMap_.erase(it);
        }

        CaptureModel* captureModelTmp = static_cast<CaptureModel*>(captureModel);
        if (captureModelTmp != nullptr) {
            (void)captureModelTmp->CaptureModelExecuteFinish(errCode);
        }
    }

    captureModelExeInfoLock_.unlock();

    RT_LOG(
        RT_LOG_INFO,
        "Delete exeStreamId=%u captureModelId=%u endGraphNotifyPos=%u in captureModelExeInfoMap_, numOfPos=%u.",
        streamId, captureModel->Id_(), endGraphNotifyPos, numOfPos);
    return RT_ERROR_NONE;
}

rtError_t RawDevice::ClearEndGraphNotifyInfoByModel(Model* captureModel)
{
    captureModelExeInfoLock_.lock();

    for (auto it = captureModelExeInfoMap_.begin(); it != captureModelExeInfoMap_.end();) {
        uint32_t streamId = 0U;
        Model* model;
        std::tie(streamId, model) = it->first;

        if (model == captureModel) {
            it = captureModelExeInfoMap_.erase(it);
        } else {
            ++it;
        }
    }

    captureModelExeInfoLock_.unlock();

    RT_LOG(RT_LOG_INFO, "Clear all model info, captureModelId=%u.", captureModel->Id_());
    return RT_ERROR_NONE;
}

bool JudgeIsExecuted(const uint16_t sqHead, const uint16_t sqTail, const uint32_t pos)
{
    bool isExecuted = false;

    if (sqHead < sqTail) {
        if (sqHead > pos || pos > sqTail) {
            isExecuted = true;
        } else {
            isExecuted = false;
        }
    } else if (sqHead > sqTail) {
        if (pos >= sqHead || pos < sqTail) {
            isExecuted = false;
        } else {
            isExecuted = true;
        }
    } else {
        isExecuted = true;
    }

    RT_LOG(RT_LOG_INFO, "JudgeIsExecuted: isExecuted=%d, head=%u, tail=%u, pos=%u", isExecuted, sqHead, sqTail, pos);

    return isExecuted;
}

bool RawDevice::JudgeIsEndGraphNotifyWaitExecuted(
    const Stream* const exeStream, Model* captureModel, std::list<std::pair<uint32_t, uint64_t>>& sqePosList) const
{
    uint16_t sqHead = 0U;
    const uint32_t sqId = exeStream->GetSqId();
    const uint32_t tsId = DevGetTsId();

    for (auto it = sqePosList.begin(); it != sqePosList.end();) {
        // update head and tail timingly
        const uint16_t sqTail = exeStream->GetTaskPosTail();
        const rtError_t error = this->Driver_()->GetSqHead(this->Id_(), tsId, sqId, sqHead);
        const uint32_t endGraphNotifyPos = (*it).first;
        const uint64_t expectTotalRecvCqeCnt = (*it).second;
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, false, "Query sq head failed in JudgeIsEndGraphNotifyWaitExecuted, retCode=%#x.",
            static_cast<uint32_t>(error));

        CaptureModel* captureModelTmp = static_cast<CaptureModel*>(captureModel);
        if (JudgeIsExecuted(sqHead, sqTail, endGraphNotifyPos) && captureModelTmp != nullptr &&
            captureModelTmp->GetGraphUpdateInfo().totalRecvCqeCnt.Value() >= expectTotalRecvCqeCnt) {
            it = sqePosList.erase(it);
            CaptureModel* captureModelTmp = static_cast<CaptureModel*>(captureModel);
            (void)captureModelTmp->CaptureModelExecuteFinish(RT_ERROR_NONE);
        } else {
            break;
        }
    }

    // if all sqePos in sqePosList have been executed, then it is considered as executed
    return (sqePosList.size() == 0);
}

void RawDevice::PollEndGraphNotifyInfo()
{
    captureModelExeInfoLock_.lock();
    std::shared_ptr<Stream> exeStream = nullptr;
    uint32_t streamId = 0U;
    for (auto it = captureModelExeInfoMap_.begin(); it != captureModelExeInfoMap_.end();) {
        Model* model;
        std::tie(streamId, model) = it->first;
        rtError_t ret = GetStreamSqCqManage()->GetStreamSharedPtrById(streamId, exeStream);
        COND_PROC(((ret != RT_ERROR_NONE) || (exeStream == nullptr)), it = captureModelExeInfoMap_.erase(it);
                  continue;);

        std::list<std::pair<uint32_t, uint64_t>>& sqePosList = it->second;
        const bool isAlreadyExecuted = JudgeIsEndGraphNotifyWaitExecuted(exeStream.get(), model, sqePosList);
        exeStream.reset();
        if (isAlreadyExecuted) {
            it = captureModelExeInfoMap_.erase(it);
        } else {
            ++it;
        }
    }

    captureModelExeInfoLock_.unlock();
}

void RawDevice::PollEndGraphNotifyInfoByModelId(const uint32_t modelId)
{
    captureModelExeInfoLock_.lock();
    std::shared_ptr<Stream> exeStream = nullptr;
    uint32_t streamId = 0U;
    for (auto it = captureModelExeInfoMap_.begin(); it != captureModelExeInfoMap_.end();) {
        Model* model;
        std::tie(streamId, model) = it->first;
        COND_PROC((model->Id_() != modelId), ++it; continue;);
        const rtError_t ret = GetStreamSqCqManage()->GetStreamSharedPtrById(streamId, exeStream);
        COND_PROC(((ret != RT_ERROR_NONE) || (exeStream == nullptr)), it = captureModelExeInfoMap_.erase(it); break;);

        std::list<std::pair<uint32_t, uint64_t>>& sqePosList = it->second;
        const bool isAlreadyExecuted = JudgeIsEndGraphNotifyWaitExecuted(exeStream.get(), model, sqePosList);
        exeStream.reset();
        if (isAlreadyExecuted) {
            it = captureModelExeInfoMap_.erase(it);
        }

        break;
    }

    captureModelExeInfoLock_.unlock();
}

rtError_t RawDevice::InitCtrlSQ()
{
    rtError_t ret = RT_ERROR_NONE;
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        ctrlSQ_ = std::make_unique<CtrlSQ>(this);
        ret = ctrlSQ_->Setup();
        if (ret != RT_ERROR_NONE) {
            ctrlSQ_.reset();
        }
    }
    return ret;
}
void RawDevice::RegisterProgram(Program* prog)
{
    programMtx_.lock();
    (void)programSet_.insert(prog);
    programMtx_.unlock();
}
void RawDevice::UnRegisterProgram(Program* prog) { (void)programSet_.erase(prog); }
void RawDevice::UnregisterAllProgram()
{
    programMtx_.lock();
    for (auto& prog : programSet_) {
        prog->SetDeviceSoAndNameInvalid(Id_());
    }
    programSet_.clear();
    programMtx_.unlock();
}

rtError_t RawDevice::SetSupportHcomcpuFlag()
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_TS_COMMON_CPU)) {
        return RT_ERROR_NONE;
    }

    int64_t hcomCpuNum = 0;
    const rtError_t error = driver_->GetDevInfo(deviceId_, MODULE_TYPE_HCOM_CPU, INFO_TYPE_CORE_NUM, &hcomCpuNum);
    ERROR_RETURN(
        error, "get hcom cpu num failed, deviceId=%d, retCode=%#x, hcomCpuNum=%lld", deviceId_, error, hcomCpuNum);
    isSupportHcomcpu_ = (hcomCpuNum == 0) ? 0U : 1U;
    return RT_ERROR_NONE;
}

rtError_t RawDevice::SetQosCfg(const QosMasterConfigType& qosCfg, uint32_t index)
{
    COND_RETURN_ERROR(
        index >= MAX_ACC_QOS_CFG_NUM, RT_ERROR_INVALID_VALUE, "invalid index=%u, range=[0, %u).", index,
        MAX_ACC_QOS_CFG_NUM);

    aicoreQosCfgs_.aicoreQosCfg[index].type = qosCfg.type;
    aicoreQosCfgs_.aicoreQosCfg[index].mpamId = qosCfg.mpamId;
    aicoreQosCfgs_.aicoreQosCfg[index].qos = qosCfg.qos;
    aicoreQosCfgs_.aicoreQosCfg[index].pmg = qosCfg.pmg;
    aicoreQosCfgs_.aicoreQosCfg[index].mode = qosCfg.mode;
    if (qosCfg.mode == 0) {
        // 任意一个aicoreQosCfg被设置为0，就认为是需要更新sqe的场景
        aicoreQosCfgs_.isAicoreQosConfiged = TRUE;
    }

    return RT_ERROR_NONE;
}

rtError_t RawDevice::RestoreSqCqPool()
{
    RT_LOG(RT_LOG_INFO, "Begin restore deviceSqCqPool_, deviceId=%u.", Id_());
    deviceSqCqPool_->FreeOccupyList();
    const rtError_t err = deviceSqCqPool_->ReAllocSqCqForFreeList();

    COND_RETURN_ERROR(
        err != RT_ERROR_NONE, err, "Failed to realloc sqcq in deviceSqCqFreeList_, device_id=%u, retCode=%#x",
        deviceId_, static_cast<uint32_t>(err));

    return RT_ERROR_NONE;
}

void RawDevice::PushFftsPlusArgHandle(void* argHandle)
{
    std::lock_guard<std::mutex> lock(fftsPlusArgHandleMutex_);
    fftsPlusArgHandleCache_.push_back(argHandle);
}

void RawDevice::FreeFftsPlusArgHandleCache()
{
    std::lock_guard<std::mutex> lock(fftsPlusArgHandleMutex_);
    for (void* handle : fftsPlusArgHandleCache_) {
        (void)ArgLoader_()->Release(handle);
    }
    fftsPlusArgHandleCache_.clear();
}

void RawDevice::SetBaseTime()
{
    int64_t currTime = 0;
    const rtError_t error = driver_->GetDevInfo(deviceId_, MODULE_TYPE_SYSTEM, INFO_TYPE_REAL_TIME, &currTime);
    COND_RETURN_VOID(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_FEATURE_NOT_SUPPORT) && (error != RT_ERROR_DRV_INPUT),
        "get device time failed, deviceId=%u, retCode=%#x.", deviceId_, static_cast<uint32_t>(error));
    if (error != RT_ERROR_NONE) {
        return;
    }
    baseTime_ = currTime;
    RT_LOG(RT_LOG_DEBUG, "device base time=%" PRId64 "ms", baseTime_.load());
}

int64_t RawDevice::GetDeviceCurrentTime() const
{
    int64_t currTime = 0;
    const rtError_t error = driver_->GetDevInfo(deviceId_, MODULE_TYPE_SYSTEM, INFO_TYPE_REAL_TIME, &currTime);
    if ((error != RT_ERROR_NONE) && (error != RT_ERROR_FEATURE_NOT_SUPPORT) && (error != RT_ERROR_DRV_INPUT)) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to get device current time, deviceId=%u, retCode=%#x.", deviceId_,
            static_cast<uint32_t>(error));
        return 0;
    }
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_INFO, "Getting device current time is not supported, deviceId=%u, retCode=%#x.", deviceId_,
            static_cast<uint32_t>(error));
        return 0;
    }
    return currTime;
}

rtError_t RawDevice::InitAicpuPrintInfo() { return InitAicpuPrintInfoImpl(this); }

rtError_t RawDevice::ParseAicpuPrintInfo() { return ParseAicpuPrintInfoImpl(this); }

rtError_t RawDevice::CheckAicpuDfxSupport() { return CheckAicpuDfxSupportImpl(this); }

rtError_t RawDevice::ReInitAicpuPrintfMem()
{
    if (aicpuPrintfAddr_ == nullptr) {
        RT_LOG(RT_LOG_ERROR, "aicpuPrintfAddr_ is null, cannot reinit, deviceId=%u.", deviceId_);
        return RT_ERROR_INVALID_VALUE;
    }
    SetAicpuDfxSent(false);
    aicpuPrintTlvCnt_.Set(0U);
    return InitAicpuPrintf(aicpuPrintfAddr_, static_cast<size_t>(aicpuPrintfMemSize_), driver_);
}

} // namespace runtime
} // namespace cce
