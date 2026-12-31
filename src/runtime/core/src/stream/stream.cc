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
#include "runtime/event.h"
#include "runtime/base.h"
#include <cinttypes>
#include <iomanip>
#include <limits>
#include "stream.hpp"
#include "stream_launch_manager.hpp"
#include "device_enum_desc.hpp"
#include "dev_info_manage.h"
#include "resource_id_allocator.hpp"
#include "model_update_task.h"
#include "runtime_handle_guard.h"
#include "arg_loader.hpp"
#include "stars_arg_manager.hpp"
#include "stream_sqcq_manage.hpp"
#include "cond_c.hpp"
#include "runtime.hpp"
#include "context.hpp"
#include "group_device.hpp"
#include "event.hpp"
#include "api.hpp"
#include "npu_driver.hpp"
#include "task.hpp"
#include "error_message_manage.hpp"
#ifndef CFG_DEV_PLATFORM_PC
#include "error_manager.h"
#endif
#include "dvpp_grp.hpp"
#include "profiler.hpp"
#include "task_res.hpp"
#include "task_submit.hpp"
#include "stream_state_callback_manager.hpp"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "stream_task.h"
#include "error_code.h"
#include "capture_func.hpp"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "task_david.hpp"
#include "stub_task.hpp"
#include "device_error_info.hpp"
#include "capture_adapt.hpp"
#include "memory_task.h"
#include "maintenance_task.h"
#include "sq_addr_memory_pool.hpp"
#include "capture_model_utils.hpp"
#include "capture_model.hpp"
#include "cond_handle.hpp"
#include "davinci_kernel_task.h"
#include "kernel_fusion_task.h"
#include "event_task.h"
#include <thread>
#include "ctrl_sq.hpp"
#include <cstring>
#include "utils.h"

namespace cce {
namespace runtime {
namespace {
void CheckAndPrintPlaceHolder(
    const rtPlaceHolderInfo_t* const placeHolderArray, const size_t placeHolderNum, const uint32_t offset,
    std::stringstream& ss)
{
    if (placeHolderArray == nullptr) {
        return;
    }
    for (size_t i = 0; i < placeHolderNum; i++) {
        if (offset == placeHolderArray[i].addrOffset) {
            ss << "(placeHolderAddr" << i << ")";
            return;
        }
        if (offset == placeHolderArray[i].dataOffset) {
            ss << "(placeHolderData" << i << ")";
            return;
        }
    }
}

// build the hex string of the args content, marking placeholder slots when the table is present
static std::string BuildTraceArgsString(
    uint8_t* const hostData, const uint32_t totalLen, const rtPlaceHolderInfo_t* const placeHolderArray,
    const size_t placeHolderNum)
{
    std::stringstream ss;
    for (uint32_t i = 0U; i < totalLen; ++i) {
        CheckAndPrintPlaceHolder(placeHolderArray, placeHolderNum, i * static_cast<uint32_t>(sizeof(uint64_t)), ss);
        ss << "0x" << std::hex << std::setw(16) << std::setfill('0') << *(RtPtrToPtr<uint64_t*>(hostData) + i);
        if (i + 1U < totalLen) {
            ss << " ";
        }
    }
    return ss.str();
}

bool IsNeedMoveMultipleSteps(const tsTaskType_t type)
{
    return (type == TS_TASK_TYPE_DIRECT_SEND) || (type == TS_TASK_TYPE_MEMCPY) || (type == TS_TASK_TYPE_CCU_LAUNCH) ||
           (type == TS_TASK_TYPE_FUSION_KERNEL) || (type == TS_TASK_TYPE_IPC_WAIT);
}
} // namespace

TIMESTAMP_EXTERN(rtStreamCreate_drvMemAllocL2buffAddr);
TIMESTAMP_EXTERN(rtStreamCreate_taskPublicBuff);
TIMESTAMP_EXTERN(rtStreamCreate_drvStreamIdAlloc);
TIMESTAMP_EXTERN(rtStreamCreate_AllocLogicCq);
TIMESTAMP_EXTERN(rtStreamCreate_AllocStreamSqCq);
TIMESTAMP_EXTERN(rtStreamCreate_CreateTaskResource);
TIMESTAMP_EXTERN(rtStreamCreate_SubmitCreateStreamTask);
TIMESTAMP_EXTERN(rtStreamDestroy_drvMemReleaseL2buffAddr);
TIMESTAMP_EXTERN(rtStreamDestroy_drvMemFreeManaged);
TIMESTAMP_EXTERN(rtStreamDestroy_drvStreamIdFree);
TIMESTAMP_EXTERN(rtStreamDestroy_drvMemFreeManaged_arg);
constexpr uint32_t ERROR_MESSAGE_MAX_SIZE = 10U;
__THREAD_LOCAL__ bool Stream::isNeedStreamAsyncRecycle_ = false;

constexpr uint64_t TASK_SENDING_WAIT_CHECK_TIME = 180000U;
constexpr uint16_t TASK_SENDING_WAIT_CHECK_COUNT = 2U;
constexpr uint16_t SQE_DEPTH_1k = 1024U;
Stream::Stream(Device* const dev, const uint32_t prio) : Stream(dev, prio, 0U) {}

Stream::Stream(Device* const dev, const uint32_t prio, const uint32_t stmFlags, DvppGrp* const dvppGrp)
    : NoCopy(),
      device_(dev),
      streamId_(-1),
      sqId_(UINT32_MAX),
      cqId_(UINT32_MAX),
      priority_(prio),
      flags_(stmFlags),
      errCode_(0U),
      drvErr_(0U),
      dvppGrp_(dvppGrp),
      sqRegVirtualAddr_(0ULL),
      taskPersistentHead_(0U),
      taskPersistentTail_(0U),
      l2BaseVaddr_(nullptr),
      needSubmitTask_(true),
      fusioning_(false),
      lastTaskId_(MAX_UINT16_NUM),
      onProfDeviceAddr_(nullptr),
      onProfHostRtAddr_(nullptr),
      onProfHostTsAddr_(nullptr),
      taskHead_(0U),
      taskTail_(0U),
      countingNum_(0U),
      davinciTaskHead_(0U),
      davinciTaskTail_(0U),
      countingPersistentNum_(0U),
      bindFlag_(false),
      subscribeFlag_(StreamSubscribeFlag::SUBSCRIBE_NONE),
      countingActiveNum_(0U),
      isDebugRegister_(false),
      isOverflowSwitchOn_(false),
      earlyRecycleTaskHead_(0U),
      executedTimesSvm_(nullptr),
      taskIdFlipNum_(0U),
      needFastcqFlag_(false),
      recycleFlag_(false),
      tid_(PidTidFetcher::GetCurrentTid()),
      limitFlag_(false),
      streamGeOpTag_(UINT32_MAX),
      taskPosHead_(0U),
      taskPosTail_(0U),
      context_(nullptr),
      satMode_(RT_OVERFLOW_MODE_SATURATION),
      sqDepth_((device_ != nullptr) ? device_->GetDevProperties().rtsqDepth : 0U),
      pendingNum_(0U),
      argRecycleList_(nullptr),
      argRecycleListHead_(0U),
      argRecycleListTail_(0U),
      isCtrlStream_(false),
      sqTailPos_(0U),
      sqHeadPos_(0U),
      failureMode_(CONTINUE_ON_FAILURE),
      fftsMemAllocCnt(0U),
      fftsMemFreeCnt(0U),
      hcclIndex_(UINT16_MAX),
      syncTimeout_(-1),
      abortStatus_(RT_ERROR_NONE)
{}

Stream::Stream(const Context* const stmCtx, const uint32_t prio) : Stream(stmCtx->Device_(), prio) {}

Stream::Stream(const Context* const stmCtx, const uint32_t prio, const uint32_t stmFlags)
    : Stream(stmCtx->Device_(), prio, stmFlags)
{}

void Stream::CacheCaptureTaskId(const uint16_t taskId) { GetCaptureFunc().cacheCaptureTaskId(this, taskId); }

StreamExtension* Stream::GetExtension() const
{
    const std::lock_guard<std::mutex> lock(extensionLock_);
    return extension_.get();
}

StreamExtension* Stream::EnsureExtension() const
{
    const std::lock_guard<std::mutex> lock(extensionLock_);
    if (extension_ != nullptr) {
        return extension_.get();
    }

    const PfnCreateStreamExtension createStreamExtension = GetCaptureFunc().createStreamExtension;
    if (createStreamExtension == nullptr) {
        return nullptr;
    }

    extension_.reset(createStreamExtension(const_cast<Stream*>(this)));
    return extension_.get();
}

void Stream::ResetExtension()
{
    const std::lock_guard<std::mutex> lock(extensionLock_);
    extension_.reset();
}

void Stream::ResetCaptureInfo()
{
    /* exit capture status */
    std::unique_lock<std::mutex> lk(captureLock_);
    UpdateCaptureStream(nullptr);
    SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_NONE);

    return;
}

Stream::~Stream()
{
    // Release optional state before the process-exit and device-fault early returns below.
    StreamLaunchManager::ReleaseLaunchManager(this);
    ResetEmbeddedInnerHandle<Stream>(this);
    const ScopeGuard extensionGuard([this]() { ResetExtension(); });
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        FinalizeHostStateOnExit();
        return;
    }

    ClearLogicSqId();
    const auto releaseHostBuffers = [this]() {
        try {
            DELETE_A(taskPublicBuff_);
            DELETE_A(davinciTaskList_);
            DELETE_A(posToTaskIdMap_);
            DELETE_A(wrRecordQueue_.queue);
            DELETE_A(sqeBuffer_);
        } catch (...) {
        }
    };
    if (device_ != nullptr) {
        if ((device_->GetDevStatus() != RT_ERROR_NONE) && (this->GetBindFlag())) {
            RT_LOG(
                RT_LOG_WARNING,
                "Device fault and the model binds this stream, device_id=%u, stream_id=%d, "
                "Cannot delete.",
                device_->Id_(), streamId_);
            DestroyArgRecycleList(static_cast<uint32_t>(argRecycleListSize_));
            releaseHostBuffers();
            return;
        }

        (void)FreeExecutedTimesSvm();

        if ((!NeedDelSelfStream()) && (device_->GetTaskFactory() != nullptr)) {
            device_->GetTaskFactory()->FreeStreamRes(streamId_);
        }

        if (Runtime::Instance()->GetDisableThread()) {
            if (dvppGrp_ != nullptr) {
                (void)device_->Driver_()->StreamUnBindLogicCq(
                    device_->Id_(), device_->DevGetTsId(), streamId_, dvppGrp_->getLogicCqId());
            } else {
                (void)device_->GetStreamSqCqManage()->FreeLogicCq(static_cast<uint32_t>(streamId_));
            }
        }

        void* const dvppRRTaskAddr = dvppRRTaskAddr_.Value();
        if (dvppRRTaskAddr != nullptr) {
            (void)device_->Driver_()->DevMemFree(dvppRRTaskAddr, device_->Id_());
            dvppRRTaskAddr_.Set(nullptr);
        }

        ReleaseStreamArgRes();
        ReleaseStreamTaskRes();
        if (hcclIndex_ != static_cast<uint16_t>(UINT16_MAX)) {
            const std::lock_guard<std::mutex> lk(device_->GetHcclStreamIndexMutex());
            device_->FreeHcclIndex(static_cast<uint16_t>(streamId_));
        }

        if (device_->GetDevRunningState() != static_cast<uint32_t>(DEV_RUNNING_DOWN)) {
            FreeStreamId();
        }

        for (void* const switchArg : switchNArg_) {
            TIMESTAMP_BEGIN(rtStreamDestroy_drvMemFreeManaged_arg);
            (void)device_->Driver_()->DevMemFree(switchArg, device_->Id_());
            TIMESTAMP_END(rtStreamDestroy_drvMemFreeManaged_arg);
        }
        switchNArg_.clear();
        if (timelineAddr_ != nullptr) {
            (void)device_->Driver_()->DevMemFree(timelineAddr_, device_->Id_());
            timelineAddr_ = nullptr;
        }
        if (memContainOverflowAddr_ != nullptr) {
            (void)device_->Driver_()->DevMemFree(memContainOverflowAddr_, device_->Id_());
            memContainOverflowAddr_ = nullptr;
        }
        for (void* const addr : devTilingTblAddr) {
            RT_LOG(RT_LOG_INFO, "Id=%u, devCopyMem=%p", device_->Id_(), addr);
            (void)device_->Driver_()->DevMemFree(addr, device_->Id_());
        }

        for (const auto devAddr : recordDevMemAddr_) {
            (void)device_->Driver_()->DevMemFree(devAddr, device_->Id_());
        }

        if (IsSoftwareSqEnable() && (GetSqBaseAddr() != 0U)) {
            SqAddrMemoryOrder* sqAddrMemoryManage = device_->GetSqAddrMemoryManage();
            if (sqAddrMemoryManage != nullptr) {
                (void)sqAddrMemoryManage->FreeSqAddr(RtValueToPtr<uint64_t*>(GetSqBaseAddr()), GetSqMemOrderType());
            }
        }

        if (GetSqIdMemAddr() != 0UL) {
            device_->FreeSqIdMemAddr(GetSqIdMemAddr());
        }
        recordDevMemAddr_.clear();
        devTilingTblAddr.clear();

        // CC 模式回调：释放 Stream 级 CC BAR 资源并取消未执行任务。
        // 时序保证：Worker 处理任务期间持有 shared_ptr<Stream>，~Stream 在所有引用释放后才执行，
        // 因此回调不会与执行中的 Worker 并发访问 CCStreamResManage。回调仅在 CC 模式注册。
        const DevDynInfoProcFunc& func = device_->GetCachedDevInfoProcFunc();
        if (func.ccProcFunc.streamResDestroy != nullptr) {
            func.ccProcFunc.streamResDestroy(this);
        }

        captureStream_ = nullptr;
        streamResId = RTS_INVALID_RES_ID;
        context_ = nullptr;
        device_ = nullptr;
        l2BaseVaddr_ = nullptr;
        model_ = nullptr;
        onProfDeviceAddr_ = nullptr;
        onProfHostRtAddr_ = nullptr;
        onProfHostTsAddr_ = nullptr;
        dvppGrp_ = nullptr;
        GetCaptureFunc().resetTaskGroup(this);
        isSoftwareSqEnable_ = false;
        sqAddr_ = 0ULL;
        sqMemOrderType_ = SQ_ADDR_MEM_ORDER_TYPE_MAX;
        UpdateTaskGroupStatus(StreamTaskGroupStatus::NONE);
    }

    DestroyArgRecycleList(static_cast<uint32_t>(argRecycleListSize_));
    taskIdToTaskTagMap_.clear();

    DELETE_O(lastHalfRecord_);
    releaseHostBuffers();
}

void Stream::FreeStreamId()
{
    if (streamId_ == -1) {
        RT_LOG(RT_LOG_INFO, "Free Stream_id is -1,no need free.");
        return;
    }

    if ((flags_ & RT_STREAM_FORBIDDEN_DEFAULT) != 0U) {
        RT_LOG(RT_LOG_INFO, "Free forbidden default stream_id=%d.", streamId_);
    } else if ((flags_ & RT_STREAM_AICPU) != 0U) {
        Runtime::Instance()->FreeAiCpuStreamId(streamId_);
    } else {
        RT_LOG(RT_LOG_INFO, "Free stream_id=%d.", streamId_);
        if (IsIdAllocByRuntime()) {
            ResourceIdAllocator* const allocator = device_->GetResourceIdAllocator();
            if (allocator != nullptr) {
                allocator->FreeStreamId(streamId_);
                SetIdAllocByRuntimeFlag(false);
                RT_LOG(RT_LOG_INFO, "Free runtime stream_id=%d.", streamId_);
            }
            return;
        }
        if (!IsSoftwareSqEnable() && !IsAutoSplitSq()) {
            TIMESTAMP_BEGIN(rtStreamDestroy_drvStreamIdFree);
            const uint32_t drvFlag =
                ((flags_ & RT_STREAM_CP_PROCESS_USE) != 0) ? static_cast<uint32_t>(TSDRV_FLAG_REMOTE_ID) : 0U;
            (void)device_->GetStreamSqCqManage()->DeAllocStreamSqCq(static_cast<uint32_t>(streamId_), cqId_, drvFlag);
        }

        Driver* const dev = device_->Driver_();
        const rtError_t ret = dev->StreamIdFree(streamId_, device_->Id_(), device_->DevGetTsId(), flags_);
        Runtime* const rtInstance = Runtime::Instance();
        if ((ret != RT_ERROR_NONE) && (rtInstance->excptCallBack_ != nullptr)) {
            Runtime::Instance()->excptCallBack_(RT_EXCEPTION_STREAM_ID_FREE_FAILED);
        }
        TIMESTAMP_END(rtStreamDestroy_drvStreamIdFree);
    }
}

rtError_t Stream::CheckGroup()
{
    uint32_t groupCount = 0U;
    (void)device_->GetGroupCount(&groupCount);
    if ((groupCount > 1U) && (device_->DefaultGroup() == -1) && (device_->GetGroupId() == UNINIT_GROUP_ID)) {
        if ((flags_ & RT_STREAM_PRIMARY_DEFAULT) != 0U) {
            RT_LOG(
                RT_LOG_WARNING, "Multiple groups have been created, but no default group exists."
                                " Please use rtSetGroup to set a group first!");
        } else {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1018, "Computing power group check",
                "When a stream is created, the device has multiple computing power groups. "
                "You must call the rtSetGroup API to specify the computing power group to be used for the current "
                "operation");
            return RT_ERROR_GROUP_NOT_SET;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Stream::CreateStreamTaskRes(void)
{
    // The fast launch flag is used to determine whether to apply for reserved resources.
    // In addition, streams with reserved resources cannot be bound to models.
    if ((flags_ & RT_STREAM_FAST_LAUNCH) == 0U && !device_->IsStarsPlatform()) {
        RT_LOG(RT_LOG_INFO, "Normal STREAM Setup stream_id=%d flags_=0x%x", streamId_, flags_);
        return RT_ERROR_NONE;
    }
    taskResMang_ = new (std::nothrow) TaskResManage;
    if (taskResMang_ == nullptr) {
        RT_LOG(RT_LOG_WARNING, "new TaskResManage fail.");
        return RT_ERROR_NONE;
    }

    bool flag = taskResMang_->CreateTaskRes(this);
    if (!flag) {
        RT_LOG(RT_LOG_WARNING, "CreateTaskRes fail.");
        delete taskResMang_;
        taskResMang_ = nullptr;
        return RT_ERROR_NONE;
    }

    RT_LOG(RT_LOG_INFO, "STREAM TaskRes Setup stream_id=%d, flags_=0x%x.", streamId_, flags_);
    return RT_ERROR_NONE;
}

void Stream::ReleaseStreamTaskRes(void)
{
    if (taskResMang_ != nullptr) {
        taskResMang_->ReleaseTaskResource(this);
    }

    delete taskResMang_;
    taskResMang_ = nullptr;
}

bool Stream::CheckASyncRecycle()
{
    // todo need to limit ctrlStream
    NULL_PTR_RETURN_MSG(device_->PrimaryStream_(), false);
    if (device_->PrimaryStream_()->Id_() == Id_()) {
        return false;
    }

    if (Runtime::Instance()->GetNpuCollectFlag()) {
        return false;
    }

    const bool isDisableThread = Runtime::Instance()->GetDisableThread();
    if ((!GetBindFlag()) && (!IsBindDvppGrp()) && isDisableThread &&
        (device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_STREAM_RECLAIM_ASYNC)) &&
        (device_->Driver_()->GetRunMode() == RT_RUN_MODE_ONLINE) && streamFastSync_) {
        return true;
    }
    return false;
}

rtError_t Stream::CreateArgRecycleList(uint32_t size)
{
    argRecycleList_ = new (std::nothrow) RecycleArgs* [size] {};
    if (argRecycleList_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(RecycleArgs*) * size, "new");
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    argRecycleListSize_ = size;
    for (uint32_t i = 0U; i < size; i++) {
        argRecycleList_[i] = new (std::nothrow) RecycleArgs();
        if (argRecycleList_[i] == nullptr) {
            argRecycleListSize_ = i;
            RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(RecycleArgs), "new");
            return RT_ERROR_MEMORY_ALLOCATION;
        }
        argRecycleList_[i]->argHandle = nullptr;
        argRecycleList_[i]->mixDescBuf = nullptr;
    }

    return RT_ERROR_NONE;
}

void Stream::DestroyArgRecycleList(uint32_t size)
{
    if (argRecycleList_ == nullptr) {
        return;
    }

    for (uint32_t i = 0U; i < size; i++) {
        DELETE_O(argRecycleList_[i]);
    }

    DELETE_A(argRecycleList_);
    return;
}

bool Stream::AddArgToRecycleList(TaskInfo* const tsk)
{
    const bool isAicTask = (tsk->type == TS_TASK_TYPE_KERNEL_AICORE) || (tsk->type == TS_TASK_TYPE_KERNEL_AIVEC);
    if (isAicTask && static_cast<uint32_t>(tsk->u.aicTaskInfo.mixOpt) != 0U) {
        RT_LOG(RT_LOG_DEBUG, "mix Optimized");
        return false;
    }
    if (argRecycleList_ == nullptr) {
        return false;
    }

    const std::unique_lock<std::mutex> lk(argRecycleListMutex_);
    if (((argRecycleListTail_ + 1U) % argRecycleListSize_) == argRecycleListHead_) {
        RT_LOG(RT_LOG_DEBUG, "arg handle list is full, head=%hu, tail=%hu", argRecycleListHead_, argRecycleListTail_);
        return false;
    }

    RecycleArgs* recycleArgs = *(argRecycleList_ + argRecycleListTail_);

    if (isAicTask) {
        recycleArgs->argHandle = tsk->u.aicTaskInfo.comm.argHandle;
        recycleArgs->mixDescBuf = tsk->u.aicTaskInfo.descBuf;
        tsk->u.aicTaskInfo.comm.argHandle = nullptr;
        tsk->u.aicTaskInfo.descBuf = nullptr;
    } else if (tsk->type == TS_TASK_TYPE_KERNEL_AICPU) {
        recycleArgs->argHandle = tsk->u.aicpuTaskInfo.comm.argHandle;
        tsk->u.aicpuTaskInfo.comm.argHandle = nullptr;
    } else {
        // no operation
    }
    argRecycleListTail_ = (argRecycleListTail_ + 1U) % argRecycleListSize_;

    return true;
}

RecycleArgs* Stream::GetNextRecycleArg(void)
{
    if (argRecycleList_ == nullptr) {
        return nullptr;
    }

    const std::unique_lock<std::mutex> lk(argRecycleListMutex_);
    if (argRecycleListHead_ == argRecycleListTail_) {
        return nullptr;
    }

    /* update the queue head */
    RecycleArgs* recycleArgs = *(argRecycleList_ + argRecycleListHead_);
    argRecycleListHead_ = (argRecycleListHead_ + 1U) % argRecycleListSize_;

    return recycleArgs;
}

void Stream::ProcArgRecycleList(void)
{
    RecycleArgs* recycleArgs = GetNextRecycleArg();
    while (recycleArgs != nullptr) {
        if (recycleArgs->argHandle != nullptr) {
            (void)Device_()->ArgLoader_()->Release(recycleArgs->argHandle);
            recycleArgs->argHandle = nullptr;
        }

        if (recycleArgs->mixDescBuf != nullptr) {
            (void)(Device_()->Driver_())->DevMemFree(recycleArgs->mixDescBuf, Device_()->Id_());
            recycleArgs->mixDescBuf = nullptr;
        }

        recycleArgs = GetNextRecycleArg();
    }
}

bool Stream::IsReclaimAsync(const TaskInfo* const tsk) const
{
    if ((tsk->type == TS_TASK_TYPE_FFTS_PLUS) || (tsk->type == TS_TASK_TYPE_NOTIFY_WAIT) ||
        (tsk->type == TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT) || (tsk->type == TS_TASK_TYPE_NOTIFY_RECORD)) {
        return true;
    }
    if (tsk->type == TS_TASK_TYPE_MEMCPY) {
        const uint32_t copyTypeFlag = tsk->u.memcpyAsyncTaskInfo.copyType;
        if (device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_MEMCOPY_RECLAIM_ASYNC_WITHOUR_PCIE_BAR)) {
            if ((copyTypeFlag == RT_MEMCPY_DIR_H2D) || (copyTypeFlag == RT_MEMCPY_DIR_D2H) ||
                (copyTypeFlag == RT_MEMCPY_DIR_D2D_PCIe)) {
                return false;
            }
            return true;
        } else {
            if ((copyTypeFlag != RT_MEMCPY_DIR_D2D_SDMA) && (copyTypeFlag != RT_MEMCPY_DIR_SDMA_AUTOMATIC_ADD) &&
                (copyTypeFlag != RT_MEMCPY_ADDR_D2D_SDMA)) {
                return false;
            }
            return true;
        }
    }
    return false;
}

bool Stream::IsNeedPostProc(const TaskInfo* const tsk) const
{
    if (tsk->stream->isHasPcieBar_) {
        const bool isAicTask = (tsk->type == TS_TASK_TYPE_KERNEL_AICORE) || (tsk->type == TS_TASK_TYPE_KERNEL_AIVEC);
        if (isAicTask) {
            // some aicpu launch size < 1K, but no use pcie
            const uint8_t mixType =
                (tsk->u.aicTaskInfo.kernel != nullptr) ? tsk->u.aicTaskInfo.kernel->GetMixType() : 0U;
            if ((tsk->u.aicTaskInfo.comm.argHandle == nullptr) &&
                (tsk->u.aicTaskInfo.comm.argsSize <= RTS_LITE_PCIE_BAR_COPY_SIZE) && (mixType == NO_MIX)) {
                return false;
            }
        } else if (tsk->type == TS_TASK_TYPE_KERNEL_AICPU) {
            if ((tsk->u.aicpuTaskInfo.comm.argHandle == nullptr) &&
                (tsk->u.aicTaskInfo.comm.argsSize <= RTS_LITE_PCIE_BAR_COPY_SIZE)) {
                return false;
            }
        } else if (
            (tsk->type == TS_TASK_TYPE_NOTIFY_WAIT) || (tsk->type == TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT) ||
            (tsk->type == TS_TASK_TYPE_NOTIFY_RECORD)) {
            return false;
        } else {
            // do nothing
        }
        return true;
    } else {
        if (IsDavinciTask(tsk) || IsReclaimAsync(tsk)) {
            return false;
        }
        return true;
    }
}

rtError_t Stream::EschedManage(const bool enFlag) const
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t eschedTid = 0U;
    uint32_t grpId = UINT32_MAX;
    const int32_t curTid = mmGetTid();
    const uint32_t devId = device_->Id_();
    const uint32_t tsId = device_->DevGetTsId();
    constexpr uint64_t eventBitmap = (0x1ULL << static_cast<uint64_t>(EVENT_TS_CALLBACK_MSG)); // EVENT TYPE

    Runtime* const rtInstance = Runtime::Instance();
    if (!rtInstance->IsStreamSyncEsched()) {
        return error;
    }

    grpId = rtInstance->GetStreamSyncEschedGrpID();
    if (enFlag) {
        error = NpuDriver::StreamEnableStmSyncEsched(
            devId, tsId, static_cast<uint32_t>(streamId_), grpId, EVENT_TS_CALLBACK_MSG);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }

    rtInstance->StreamSyncEschedLock();
    std::map<int32_t, uint32_t>::iterator it = rtInstance->eschedMap_.find(curTid);
    if (it != rtInstance->eschedMap_.end()) {
        rtInstance->StreamSyncEschedUnLock();
        return RT_ERROR_NONE;
    }

    if (rtInstance->lastEschedTid_ >= STMSYNC_ESCHED_MAX_THREAD_NUM) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "The number of threads subscribing to synchronous scheduling exceeds the maximum value %u.",
            STMSYNC_ESCHED_MAX_THREAD_NUM);
        rtInstance->StreamSyncEschedUnLock();
        return RT_ERROR_INVALID_VALUE;
    }

    eschedTid = rtInstance->lastEschedTid_;
    rtInstance->eschedMap_[curTid] = eschedTid;
    rtInstance->lastEschedTid_ += 1;
    rtInstance->StreamSyncEschedUnLock();

    RT_LOG(RT_LOG_DEBUG, "Add mapping relation ostid=%u, eschedTid=%u.", curTid, eschedTid);

    error = NpuDriver::EschedSubscribeEvent(static_cast<int32_t>(devId), grpId, eschedTid, eventBitmap);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    RT_LOG(
        RT_LOG_DEBUG, "EschedSubscribeEvent devId=%u, eschedTid=%u, eventBitmap=%llu.", devId, eschedTid, eventBitmap);

    rtEschedEventSummary_t evt = {};
    (void)NpuDriver::EschedWaitEvent(static_cast<int32_t>(devId), grpId, eschedTid, 0, &evt);

    return error;
}

rtError_t Stream::AllocStreamIdFromDriver()
{
    TIMESTAMP_BEGIN(rtStreamCreate_drvStreamIdAlloc);
    const rtError_t error =
        device_->Driver_()->StreamIdAlloc(&streamId_, device_->Id_(), device_->DevGetTsId(), priority_, flags_);
    device_->GetStreamSqCqManage()->SetStreamIdToStream(static_cast<uint32_t>(streamId_), this);
    TIMESTAMP_END(rtStreamCreate_drvStreamIdAlloc);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Failed to alloc stream id, retCode=%#x.", static_cast<uint32_t>(error));
        if ((error == RT_ERROR_DRV_NO_RESOURCES) || (error == RT_ERROR_DRV_NO_STREAM_RESOURCES)) {
            RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1023, "Alloc Stream resource", "Too many streams are created");
        }
        return error;
    }
    return RT_ERROR_NONE;
}

rtError_t Stream::AllocStreamId()
{
    int32_t id = -1;

    /* 目前只有A5支持runtime自己分配streamId, 其他形态都不支持，后续A6也会支持 */
    if (!device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID)) {
        return AllocStreamIdFromDriver();
    }

    /* aclGraph扩流场景 */
    if (IsSoftwareSqEnable()) {
        /* 扩流场景：
         * 支持解耦的场景: 新2包 + 物理机 + 支持pcie bar, runtime自己分配id
         * 不支持解耦的场景: 老2包/新2包 + 物理机 + 不支持pcie bar，走老的GE流程，id需要全局唯一，由驱动分配
         */
        uint32_t val = RT_CAPABILITY_NOT_SUPPORT;
        (void)device_->Driver_()->CheckSupportPcieBarCopy(device_->Id_(), val, false);
        const bool isPcieBarSupport = (val == RT_CAPABILITY_SUPPORT);
        if (device_->CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING) && isPcieBarSupport) {
            ResourceIdAllocator* const allocator = device_->GetResourceIdAllocator();
            id = (allocator != nullptr) ? allocator->AllocStreamId() : -1;
        } else {
            return AllocStreamIdFromDriver();
        }
    } else {
        /* 非扩流场景：包括GE/单算子/普通aclGraph场景
         * 虚拟机场景：驱动普通方式申请
         * 物理机场景：
         *           A5/A6 + 新2包：驱动指定范围0-2k申请
         *           other：驱动普通方式申请
         */
        if (device_->GetSplitMode() == RT_SPLIT_MODE) {
            return AllocStreamIdFromDriver();
        } else {
            /* 场景：
             * 支持解耦的场景: 新2包 + 物理机 + 支持pcie bar
             * 非aclGraph扩流的流通过驱动接口指定范围申请，避免和runtime申请的冲突
             * 默认流的创建在获取能力集之前, 需要使用驱动能力集
             */
            uint32_t val = RT_CAPABILITY_NOT_SUPPORT;
            (void)device_->Driver_()->CheckSupportPcieBarCopy(device_->Id_(), val, false);
            const bool isPcieBarSupport = (val == RT_CAPABILITY_SUPPORT);
            if (NpuDriver::CheckIsSupportFeature(device_->Id_(), FEATURE_TRSDRV_SUPPORT_UNLIMIT_STREAM) &&
                isPcieBarSupport) {
                // 通过驱动接口指定范围申请，指定范围为0-2k
                const rtError_t error = device_->Driver_()->StreamIdAllocByRange(
                    &streamId_, device_->Id_(), device_->DevGetTsId(), priority_, 0U, 2047U,
                    flags_); // 指定范围为0-2k
                COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
                device_->GetStreamSqCqManage()->SetStreamIdToStream(static_cast<uint32_t>(streamId_), this);
                RT_LOG(
                    RT_LOG_DEBUG, "Alloc stream id by range success, device_id=%u, stream_id=%d.", device_->Id_(),
                    streamId_);
                return RT_ERROR_NONE;
            } else {
                return AllocStreamIdFromDriver();
            }
        }
    }

    if (id < 0) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1023, "Alloc Stream resource", "Too many streams are captured");
        RT_LOG(RT_LOG_ERROR, "Failed to alloc stream id, device_id=%u.", device_->Id_());
        return RT_ERROR_STREAM_NO_RESOURCES;
    }

    streamId_ = id;
    SetIdAllocByRuntimeFlag(true);
    device_->GetStreamSqCqManage()->SetStreamIdToStream(static_cast<uint32_t>(streamId_), this);
    RT_LOG(RT_LOG_DEBUG, "Alloc stream id by runtime success, device_id=%u, stream_id=%d.", device_->Id_(), streamId_);
    return RT_ERROR_NONE;
}

rtError_t Stream::Setup()
{
    rtError_t error;
    const uint32_t rtsqDepth =
        (((flags_ & RT_STREAM_HUGE) != 0U) && (device_->GetDevProperties().maxTaskNumPerHugeStream != 0)) ?
            device_->GetDevProperties().maxTaskNumPerHugeStream :
            device_->GetDevProperties().rtsqDepth;
    SetSqDepth(rtsqDepth);

    const bool isDisableThread = Runtime::Instance()->GetDisableThread();

    if (!IsSeparateSendAndRecycle()) {
        TIMESTAMP_BEGIN(rtStreamCreate_taskPublicBuff);
        taskPublicBuffSize_ = isDisableThread ? STREAM_PUBLIC_TASK_BUFF_SIZE : STREAM_TASK_BUFF_SIZE;
        taskPublicBuff_ = new (std::nothrow) uint32_t[taskPublicBuffSize_];
        TIMESTAMP_END(rtStreamCreate_taskPublicBuff);
        COND_RETURN_AND_MSG_OUTER(
            taskPublicBuff_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(uint32_t) * taskPublicBuffSize_,
            "new");
    }

    if (CheckASyncRecycle() && !IsSeparateSendAndRecycle()) {
        SetIsSupportASyncRecycle(true);
        davinciTaskListSize_ = STREAM_PUBLIC_TASK_BUFF_SIZE;
        davinciTaskList_ = new (std::nothrow) uint32_t[davinciTaskListSize_];
        COND_RETURN_AND_MSG_OUTER(
            davinciTaskList_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013,
            sizeof(uint32_t) * davinciTaskListSize_, "new");
    }

    posToTaskIdMapSize_ = rtsqDepth;
    posToTaskIdMap_ = new (std::nothrow) uint16_t[posToTaskIdMapSize_];
    COND_RETURN_AND_MSG_OUTER(
        posToTaskIdMap_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(uint16_t) * posToTaskIdMapSize_,
        "new");

    const errno_t ret =
        memset_s(posToTaskIdMap_, posToTaskIdMapSize_ * sizeof(uint16_t), 0XFF, posToTaskIdMapSize_ * sizeof(uint16_t));
    if (ret != EOK) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "memset_s failed for posToTaskIdMap_, dest=%p, dest_max=%zu, c=0xFF, count=%zu, retCode=%d.",
            posToTaskIdMap_, posToTaskIdMapSize_ * sizeof(uint16_t), posToTaskIdMapSize_ * sizeof(uint16_t), ret);
        return RT_ERROR_SEC_HANDLE;
    }

    wrRecordQueue_.queue = new (std::nothrow) uint32_t[rtsqDepth];
    if (wrRecordQueue_.queue == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(uint32_t) * rtsqDepth, "new");
        return RT_ERROR_STREAM_NEW;
    }
    (void)memset_s(wrRecordQueue_.queue, rtsqDepth * sizeof(uint32_t), 0, rtsqDepth * sizeof(uint32_t));
    wrRecordQueue_.size = rtsqDepth;

    error = CheckGroup();
    if (error != RT_ERROR_NONE) {
        return error;
    }

    if ((flags_ & RT_STREAM_FORBIDDEN_DEFAULT) != 0U) {
        streamId_ = static_cast<int32_t>(MAX_INT32_NUM);
        RT_LOG(RT_LOG_DEBUG, "create a forbidden stream, stream_id=%u", streamId_);
        InitEmbeddedInnerHandle<Stream>(this);
        StreamStateCallbackManager::Instance().Notify(this, true);
        return RT_ERROR_NONE;
    }
    if ((flags_ & RT_STREAM_AICPU) != 0U) {
        error = Runtime::Instance()->AllocAiCpuStreamId(streamId_);
        ERROR_RETURN(
            error, "Failed to alloc aicpu stream id, retCode=%#x, stream_id=%d.", static_cast<uint32_t>(error),
            streamId_);
        InitEmbeddedInnerHandle<Stream>(this);
        StreamStateCallbackManager::Instance().Notify(this, true);
        return RT_ERROR_NONE; // AiCpuStream not participate in scheduling
    }

    if ((flags_ & RT_STREAM_OVERFLOW) != 0U) {
        SetOverflowSwitch(true);
    }
    error = AllocStreamId();
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    RT_LOG(RT_LOG_DEBUG, "Alloc stream, stream_id=%d", streamId_);

    error = AllocExecutedTimesSvm();
    ERROR_RETURN(error, "Failed to alloc svm for executed times, retCode=%#x.", static_cast<uint32_t>(error));

    SetSatMode(device_->GetSatMode());
    TIMESTAMP_BEGIN(rtStreamCreate_AllocStreamSqCq);
    /**** alloc sq cq id *****/
    const auto stmSqCqManage = const_cast<StreamSqCqManage*>(device_->GetStreamSqCqManage());

    uint32_t tmpSqId = 0U;
    uint32_t tmpCqId = 0U;
    error = stmSqCqManage->AllocStreamSqCq(this, priority_, 0U, tmpSqId, tmpCqId);
    if (error == RT_ERROR_DRV_NO_RESOURCES) {
        DeviceSqCqPool* sqcqPool = device_->GetDeviceSqCqManage();
        if ((sqcqPool->GetSqCqPoolFreeResNum() == 0U) && (Context_() != nullptr)) {
            (void)Context_()->TryRecycleModelResource(1U, 0U, nullptr);
        }

        if ((sqcqPool != nullptr) && (sqcqPool->GetSqCqPoolFreeResNum() != 0U)) {
            if (sqcqPool->TryFreeSqCqToDrv() == RT_ERROR_NONE) {
                error = stmSqCqManage->AllocStreamSqCq(this, priority_, 0U, tmpSqId, tmpCqId);
            }
        }
    }

    TIMESTAMP_END(rtStreamCreate_AllocStreamSqCq);
    if (error != RT_ERROR_NONE) {
        if ((error == RT_ERROR_DRV_NO_RESOURCES) || (error == RT_ERROR_DEVICE_SQCQ_POOL_RESOURCE_FULL)) {
            RT_LOG(
                RT_LOG_ERROR, "Alloc sq cq failed, stream_id=%d, retCode=%#x.", streamId_,
                static_cast<uint32_t>(error));
            RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1023, "Alloc Stream resource", "Too many streams are created");
        } else {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Alloc sq cq failed, stream_id=%d, retCode=%#x.", streamId_,
                static_cast<uint32_t>(error));
        }
        device_->GetStreamSqCqManage()->DelStreamIdToStream(static_cast<uint32_t>(streamId_));
        (void)device_->Driver_()->StreamIdFree(streamId_, device_->Id_(), device_->DevGetTsId());
        streamId_ = -1;
        return error;
    }

    sqId_ = tmpSqId;
    cqId_ = tmpCqId;
    RT_LOG(
        RT_LOG_DEBUG, "[StreamSetup]alloc sq cq success: stream_id=%d, sqId=%u, cqId=%u", streamId_, tmpSqId, tmpCqId);

    const bool starsFlag = device_->IsStarsPlatform();
    if (isDisableThread && (!starsFlag)) {
        error = device_->InitStreamRes(static_cast<uint32_t>(streamId_));
        ERROR_RETURN_MSG_INNER(error, "Failed to Init cq share memory, stream_id=%d.", streamId_);
    }

    TIMESTAMP_BEGIN(rtStreamCreate_AllocLogicCq);
    error = AllocLogicCq(isDisableThread, starsFlag, stmSqCqManage);
    TIMESTAMP_END(rtStreamCreate_AllocLogicCq);
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

    if (starsFlag) {
        // get virtual addr from Driver by sqId.
        uint32_t addrLen = 0U;
        error = device_->Driver_()->GetSqRegVirtualAddrBySqid(
            static_cast<int32_t>(device_->Id_()), device_->DevGetTsId(), sqId_, &sqRegVirtualAddr_, &addrLen);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to get sq reg virtual addr, deviceId=%u, sqId=%u.", device_->Id_(), sqId_);
        RT_LOG(RT_LOG_INFO, "Successfully got sq=%u sq reg virtual addr length=%u.", sqId_, addrLen);
        if (device_->GetSocVersion() == "Ascend031") {
            sqRegVirtualAddr_ = RT_STARS_BASE_ADDR_78000000 + RT_SIMPLE_SQ0_STARS_P0_SQ_CFG4_0_REG +
                                sqId_ * RT_SIMPLE_SQ_OFFSET_1000 - STARS_SIMPLE_SQ_HEAD_OFFSET;
        }
        error = SetSqRegVirtualAddrToDevice(sqRegVirtualAddr_);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to copy virtual addr to device, sqid=%u, error=%#x.", sqId_, static_cast<uint32_t>(error));
    }

    TIMESTAMP_BEGIN(rtStreamCreate_CreateTaskResource);
    CreateStreamTaskRes();
    TIMESTAMP_END(rtStreamCreate_CreateTaskResource);

    error = CreateStreamArgRes();
    COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "new args res manage fail.");

    SetMaxTaskId(isDisableThread);
    if (GetIsSupportASyncRecycle() && isHasPcieBar_) {
        error = CreateArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, RT_ERROR_STREAM_NEW,
            "Failed to create args recycle list, stream_id=%d, size=%u, retCode=%#x.", streamId_,
            STREAM_PUBLIC_TASK_BUFF_SIZE, static_cast<uint32_t>(error));
    }

    isFlowCtrl = false;

    /* 1980C no need to seed task.
     * A message will be sent in NormalSqCqAllocate via mailbox to ts.
     * Then, ts will config sq swap buffer info on STARS.
     */
    TIMESTAMP_BEGIN(rtStreamCreate_SubmitCreateStreamTask);
    if (!starsFlag) {
        error = SubmitCreateStreamTask();
        ERROR_RETURN(error, "Failed to submit create stream task, stream_id=%d.", streamId_);
    }
    TIMESTAMP_END(rtStreamCreate_SubmitCreateStreamTask);

    error = EschedManage(true);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    RT_LOG(
        RT_LOG_INFO, "stream setup end, stream_id=%d, IsTaskSink=%d, sqId=%u, cqId=%u, deviceId=%u, streamResId=%u",
        streamId_, static_cast<int32_t>(IsTaskSink()), sqId_, cqId_, device_->Id_(), streamResId);
    InitEmbeddedInnerHandle<Stream>(this);
    StreamStateCallbackManager::Instance().Notify(this, true);

    return RT_ERROR_NONE;
}

void Stream::UpdateSqCq(const rtDeviceSqCqInfo_t* const sqCqInfo)
{
    sqId_ = sqCqInfo->sqId;
    cqId_ = sqCqInfo->cqId;
    sqRegVirtualAddr_ = sqCqInfo->sqRegVirtualAddr;

    StreamSqCqManage* stmSqCqManage = device_->GetStreamSqCqManage();
    (void)stmSqCqManage->BindSqToStream(static_cast<uint32_t>(streamId_), sqCqInfo->sqId);
    return;
}

void Stream::ResetSqCq(void)
{
    StreamSqCqManage* stmSqCqManage = device_->GetStreamSqCqManage();
    (void)stmSqCqManage->UnBindSqToStream(static_cast<uint32_t>(streamId_), sqId_);

    sqId_ = UINT32_MAX;
    cqId_ = UINT32_MAX;
    sqRegVirtualAddr_ = 0ULL;

    return;
}

rtError_t Stream::CreateStreamArgRes()
{
    argManage_ = new (std::nothrow) PcieArgManage(this);
    if (argManage_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(PcieArgManage), "new");
        return RT_ERROR_CALLOC;
    }
    return RT_ERROR_NONE;
}

void Stream::ReleaseStreamArgRes()
{
    isHasArgPool_ = false;
    if (argManage_ != nullptr) {
        argManage_->ReleaseArgRes();
        DELETE_O(argManage_);
    }
}

uint32_t Stream::GetArgPos() const { return UINT32_MAX; }

void Stream::ReleaseArgHandle(void* const handle) const
{
    if (handle == nullptr) {
        return;
    }
    if (argManage_ != nullptr) {
        argManage_->RecycleDevLoader(handle);
        return;
    }
    if (device_ != nullptr) {
        (void)device_->ArgLoader_()->Release(handle);
    }
}

void Stream::ArgReleaseSingleTask(TaskInfo* const taskInfo, bool freeStmPool)
{
    UNUSED(taskInfo);
    UNUSED(freeStmPool);
}

void Stream::ArgReleaseStmPool(TaskInfo* const taskInfo) const { UNUSED(taskInfo); }

void Stream::ArgReleaseMultipleTask(TaskInfo* const taskInfo) { UNUSED(taskInfo); }

rtError_t Stream::SetupWithoutBindSq()
{
    rtError_t error;
    const bool isDisableThread = Runtime::Instance()->GetDisableThread();
    SetSqDepth(STREAM_SQ_MAX_DEPTH);

    SetIsSupportASyncRecycle(false);
    posToTaskIdMapSize_ = GetSqDepth();
    posToTaskIdMap_ = new (std::nothrow) uint16_t[posToTaskIdMapSize_];
    COND_RETURN_AND_MSG_OUTER(
        posToTaskIdMap_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(uint16_t) * posToTaskIdMapSize_,
        "new");

    errno_t ret =
        memset_s(posToTaskIdMap_, posToTaskIdMapSize_ * sizeof(uint16_t), 0XFF, posToTaskIdMapSize_ * sizeof(uint16_t));
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_STREAM_NEW,
        "memset_s failed for posToTaskIdMap_, dest=%p, dest_max=%zu, c=0xFF, count=%zu, retCode=%d.", posToTaskIdMap_,
        posToTaskIdMapSize_ * sizeof(uint16_t), posToTaskIdMapSize_ * sizeof(uint16_t), ret);

    error = CreateStreamArgRes(); // only for stars v2
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "New args res manage failed.");

    error = AllocStreamId();
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    RT_LOG(RT_LOG_DEBUG, "Alloc stream, stream_id=%d", streamId_);

    error = AllocExecutedTimesSvm();
    ERROR_RETURN(error, "Failed to alloc svm for executed times, retCode=%#x.", static_cast<uint32_t>(error));

    SetSatMode(device_->GetSatMode());
    const bool starsFlag = device_->IsStarsPlatform();

    /**** alloc logic sq cq id *****/
    if (!(device_->CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))) {
        const auto stmSqCqManage = RtPtrToUnConstPtr<StreamSqCqManage*>(device_->GetStreamSqCqManage());
        TIMESTAMP_BEGIN(rtStreamCreate_AllocLogicCq);
        error = AllocLogicCq(isDisableThread, starsFlag, stmSqCqManage);
        TIMESTAMP_END(rtStreamCreate_AllocLogicCq);
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "Alloc Sq fail ret=0x%llx", error);
    } else {
        if (Context_()->GetCtxMode() == CONTINUE_ON_FAILURE) {
            // 支持解耦的场景下，默认开启遇错即停
            (void)SetFailMode(STOP_ON_FAILURE);
        }
    }

    SetMaxTaskId(isDisableThread);
    isFlowCtrl = false;

    sqeBufferSize_ = STREAM_SQE_BUFFER_MAX_SIZE;
    sqeBuffer_ = new (std::nothrow) uint8_t[sqeBufferSize_];
    COND_RETURN_AND_MSG_OUTER(sqeBuffer_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sqeBufferSize_, "new");

    ret = memset_s(sqeBuffer_, sqeBufferSize_, 0U, sqeBufferSize_);
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_STREAM_NEW,
        "memset_s failed for sqeBuffer_, dest=%p, dest_max=%u, c=0, count=%u, retCode=%d.", sqeBuffer_, sqeBufferSize_,
        sqeBufferSize_, ret);

    /* pre alloc sq and cq */
    device_->GetDeviceSqCqManage()->PreAllocSqCq();
    RT_LOG(
        RT_LOG_INFO,
        "stream setup end, stream_id=%d, IsTaskSink=%d, sqId=%u, cqId=%u, deviceId=%u, streamResId=%u, sqAddr=0x%llx",
        streamId_, static_cast<int32_t>(IsTaskSink()), sqId_, cqId_, device_->Id_(), streamResId, sqAddr_);

    InitEmbeddedInnerHandle<Stream>(this);
    StreamStateCallbackManager::Instance().Notify(this, true);
    return RT_ERROR_NONE;
}

rtError_t Stream::InitAutoSplitBasicParams()
{
    SetSqDepth(STREAM_SQ_MAX_DEPTH);
    SetIsSupportASyncRecycle(false);
    streamSwitchInfo_ = new (std::nothrow) struct sq_switch_stream_info[1U]();
    COND_PROC_RETURN_AND_MSG_OUTER(
        streamSwitchInfo_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013,
        RT_LOG(RT_LOG_ERROR, "new sq switch info failed, stream_id=%u.", Id_()), sizeof(sq_switch_stream_info), "new");
    return RT_ERROR_NONE;
}

rtError_t Stream::AllocPosToTaskIdMap()
{
    posToTaskIdMapSize_ = GetSqDepth();
    posToTaskIdMap_ = new (std::nothrow) uint16_t[posToTaskIdMapSize_];
    COND_RETURN_AND_MSG_OUTER(
        posToTaskIdMap_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(uint16_t) * posToTaskIdMapSize_,
        "new");

    const errno_t ret =
        memset_s(posToTaskIdMap_, posToTaskIdMapSize_ * sizeof(uint16_t), 0XFF, posToTaskIdMapSize_ * sizeof(uint16_t));
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_STREAM_NEW,
        "memset_s failed for posToTaskIdMap_, dest=%p, dest_max=%zu, c=0xFF, count=%zu, retCode=%d.", posToTaskIdMap_,
        posToTaskIdMapSize_ * sizeof(uint16_t), posToTaskIdMapSize_ * sizeof(uint16_t), ret);

    return RT_ERROR_NONE;
}

rtError_t Stream::AllocAutoSplitContext()
{
    autoSplitCtx_ = new (std::nothrow) AutoSplitSqContext();
    COND_RETURN_AND_MSG_OUTER(
        autoSplitCtx_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(AutoSplitSqContext), "new");

    autoSplitCtx_->exposedStreamId = streamId_;
    autoSplitCtx_->curStreamSqeCount = 0U;

    return RT_ERROR_NONE;
}

rtError_t Stream::AllocSqeBufferForAutoSplit()
{
    sqeBufferSize_ = STREAM_SQE_BUFFER_INIT_SIZE;
    sqeBuffer_ = new (std::nothrow) uint8_t[sqeBufferSize_];
    COND_RETURN_AND_MSG_OUTER(sqeBuffer_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sqeBufferSize_, "new");

    const errno_t ret = memset_s(sqeBuffer_, sqeBufferSize_, 0U, sqeBufferSize_);
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_STREAM_NEW,
        "memset_s failed for sqeBuffer_, dest=%p, dest_max=%u, c=0, count=%u, retCode=%d.", sqeBuffer_, sqeBufferSize_,
        sqeBufferSize_, ret);

    return RT_ERROR_NONE;
}

rtError_t Stream::AllocStreamIdForAutoSplit()
{
    const rtError_t error = AllocStreamId();
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    RT_LOG(
        RT_LOG_DEBUG, "Alloc stream for auto split, master_stream_id=%d, cur_stream_id=%d", GetExposedStreamId(),
        Id_());
    return RT_ERROR_NONE;
}

rtError_t Stream::AllocSqCqForAutoSplitWithRetry()
{
    rtDeviceSqCqInfo_t sqCqInfo = {};
    rtError_t error = device_->GetDeviceSqCqManage()->AllocSqCqForAutoSplit(&sqCqInfo, priority_);
    if (error == RT_ERROR_DRV_NO_RESOURCES) {
        RT_LOG(
            RT_LOG_DEBUG, "Auto-split SQ/CQ alloc no resources, retry recycling, master_stream_id=%d, cur_stream_id=%d",
            GetExposedStreamId(), Id_());
        DeviceSqCqPool* sqcqPool = device_->GetDeviceSqCqManage();
        if ((sqcqPool->GetSqCqPoolFreeResNum() == 0U) && (Context_() != nullptr)) {
            Context_()->TryRecycleModelResource(1U, 0U, nullptr);
        }

        if ((sqcqPool != nullptr) && (sqcqPool->GetSqCqPoolFreeResNum() != 0U)) {
            if (sqcqPool->TryFreeSqCqToDrv() == RT_ERROR_NONE) {
                error = device_->GetDeviceSqCqManage()->AllocSqCqForAutoSplit(&sqCqInfo, priority_);
            }
        }
    }

    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "[SqCqManage]Alloc sq cq fail, stream_id=%d, retCode=%#x.", streamId_,
            static_cast<uint32_t>(error));
        if ((error == RT_ERROR_DRV_NO_RESOURCES) || (error == RT_ERROR_DEVICE_SQCQ_POOL_RESOURCE_FULL)) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1023, "SQ/CQ allocation during automatic stream splitting",
                RtFmtMsg(
                    "Device %u has insufficient queue resources for the stream (stream_id=%d). "
                    "Release unused streams and retry",
                    device_->Id_(), GetExposedStreamId()));
        }
        return error;
    }

    UpdateSqCq(&sqCqInfo);
    return RT_ERROR_NONE;
}

rtError_t Stream::SetupForAutoSplit()
{
    RT_LOG(RT_LOG_DEBUG, "Enter SetupForAutoSplit, master_stream_id=%d, cur_stream_id=%d", GetExposedStreamId(), Id_());
    const bool isDisableThread = Runtime::Instance()->GetDisableThread();

    rtError_t error = InitAutoSplitBasicParams();
    ERROR_RETURN_MSG_INNER(error, "Init auto split basic params failed, retCode=%#x.", static_cast<uint32_t>(error));

    error = AllocPosToTaskIdMap();
    ERROR_RETURN_MSG_INNER(error, "Alloc pos to task id map failed, retCode=%#x.", static_cast<uint32_t>(error));

    error = CreateStreamArgRes();
    ERROR_RETURN_MSG_INNER(error, "Create stream arg res failed.");

    error = AllocStreamIdForAutoSplit();
    if (error != RT_ERROR_NONE) {
        if ((error == RT_ERROR_DRV_NO_RESOURCES) || (error == RT_ERROR_DRV_NO_STREAM_RESOURCES)) {
            RT_LOG(
                RT_LOG_ERROR, "Failed to alloc stream id for auto split, retCode=%#x.", static_cast<uint32_t>(error));
            return error;
        }
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to alloc stream id for auto split, retCode=%#x.", static_cast<uint32_t>(error));
        return error;
    }

    error = AllocExecutedTimesSvm();
    ERROR_RETURN_MSG_INNER(error, "Failed to alloc svm for executed times, retCode=%#x.", static_cast<uint32_t>(error));

    SetSatMode(device_->GetSatMode());

    error = AllocAutoSplitContext();
    ERROR_RETURN_MSG_INNER(error, "Alloc auto split context failed.");

    error = AllocSqeBufferForAutoSplit();
    ERROR_RETURN_MSG_INNER(error, "Alloc sqe buffer failed.");

    error = AllocSqCqForAutoSplitWithRetry();
    ERROR_RETURN_MSG_INNER(error, "Alloc sq cq for auto split failed.");

    SetMaxTaskId(isDisableThread);
    isFlowCtrl = false;
    BufferAllocator::OpenHugeBuff();
    InitEmbeddedInnerHandle<Stream>(this);

    RT_LOG(
        RT_LOG_INFO,
        "stream setup for auto split end, master_stream_id=%d, cur_stream_id=%d, sq_id=%u, cq_id=%u, deviceId=%u, "
        "sqeBufferSize=%u",
        GetExposedStreamId(), Id_(), sqId_, cqId_, device_->Id_(), sqeBufferSize_);

    StreamStateCallbackManager::Instance().Notify(this, true);
    return RT_ERROR_NONE;
}

void Stream::SetAbortStatus(rtError_t status)
{
    StreamLock();
    abortStatus_ = status;
    StreamUnLock();
}

rtError_t Stream::GetAbortStatus() const { return abortStatus_; }

void Stream::SetBeingAbortedFlag(bool abortFlag) { isBeingAborted_ = abortFlag; }

bool Stream::GetBeingAbortedFlag() { return isBeingAborted_; }

rtError_t Stream::TaskAbortAndQueryStatus(const uint32_t opType)
{
    rtError_t ret = RT_ERROR_NONE;
    uint32_t result = static_cast<uint32_t>(RT_ERROR_NONE);
    const char* operation = (opType == OP_STOP_STREAM) ? "stop" : "abort";
    const uint64_t startTime = ClockGetTimeUs();
    uint64_t count = 0ULL;
    do {
        // 3.send message to TS to abort sq
        ret = TaskAbortByType(result, opType, sqId_);
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret, "Failed to abort stream, stream_id=%d, sq_id=%u, retCode=%#x.", streamId_,
            sqId_, static_cast<uint32_t>(ret));

        if (result == TS_SUCCESS) {
            break;
        }

        COND_RETURN_ERROR_MSG_INNER(
            (result == TS_ERROR_ILLEGAL_PARAM) || (result == TS_APP_EXIT_UNFINISHED) ||
                (result == TS_ERROR_ABORT_UNFINISHED),
            RT_ERROR_TSFW_ILLEGAL_PARAM,
            "Failed to %s task by type for stream (stream_id=%d), device (device_id=%u), SQ (sq_id=%u), result=%u.",
            operation, streamId_, device_->Id_(), sqId_, result);

        count = ClockGetTimeIntervalUs(startTime);
        COND_RETURN_ERROR_MSG_INNER(
            (count >= ABORT_STREAM_TIMEOUT), RT_ERROR_WAIT_TIMEOUT,
            "Failed to %s stream (stream_id=%d) because the TS request queue is full, device (device_id=%u), "
            "SQ (sq_id=%u), result=%u, time=%" PRIu64 " us, timeout_threshold=%" PRIu64 " us.",
            operation, streamId_, device_->Id_(), sqId_, result, count, ABORT_STREAM_TIMEOUT);
        (void)mmSleep(1U);
    } while (result == TS_ERROR_APP_QUEUE_FULL);

    uint32_t status = 0U;
    while (true) {
        // 4.polling if TS has aborted sq successfully until timeout
        ret = QueryAbortStatusByType(status, APP_ABORT_STS_QUERY_BY_SQ, sqId_);
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret,
            "Failed to query the %s status of the stream, stream_id=%d, sq_id=%u, retCode=%#x.", operation, streamId_,
            sqId_, static_cast<uint32_t>(ret));

        if (status == DAVID_ABORT_TERMINATE_SUCC) {
            break;
        }

        COND_RETURN_ERROR_MSG_INNER(
            (status == DAVID_ABORT_TERMINATE_FAIL), RT_ERROR_TSFW_ILLEGAL_PARAM,
            "The %s status queried for stream (stream_id=%d) from device (device_id=%u) is invalid, SQ (sq_id=%u), "
            "status=%u.",
            operation, streamId_, device_->Id_(), sqId_, status);

        count = ClockGetTimeIntervalUs(startTime);
        COND_RETURN_ERROR_MSG_INNER(
            (count >= ABORT_STREAM_TIMEOUT), RT_ERROR_WAIT_TIMEOUT,
            "Query %s status timeout for stream (stream_id=%d), device (device_id=%u), SQ (sq_id=%u), status=%u, "
            "time=%" PRIu64 " us, timeout_threshold=%" PRIu64 " us.",
            operation, streamId_, device_->Id_(), sqId_, status, count, ABORT_STREAM_TIMEOUT);
        (void)mmSleep(5U);
    }

    return ret;
}

rtError_t Stream::StreamStop()
{
    if (device_->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "rtsStreamStop",
            "The task on device " + std::to_string(device_->Id_()) + " is in abort state, stream_id=" +
                std::to_string(streamId_) + ", sq_id=" + std::to_string(sqId_) + ", cq_id=" + std::to_string(cqId_));
        return RT_ERROR_STREAM_ABORT;
    }

    if (GetAbortStatus() == RT_ERROR_STREAM_ABORT) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "rtsStreamStop",
            "The stream " + std::to_string(streamId_) + " is in abort state, sq_id=" + std::to_string(sqId_) +
                ", cq_id=" + std::to_string(cqId_));
        return RT_ERROR_STREAM_ABORT;
    }

    rtError_t ret = RT_ERROR_NONE;
    std::unique_lock<std::mutex> taskLock(Context_()->streamLock_);

    // send message to TS to abort sq
    ret = TaskAbortAndQueryStatus(OP_STOP_STREAM);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "TaskStop retCode=%#x.", static_cast<uint32_t>(ret));
    SetStopped(true);
    RT_LOG(RT_LOG_INFO, "Finish StreamStop, stream_id=%d, sq_id=%u, cq_id=%u", streamId_, sqId_, cqId_);

    return RT_ERROR_NONE;
}

rtError_t Stream::StreamAbort()
{
    RT_LOG(RT_LOG_INFO, "Enter StreamAbort, stream_id=%d, sq_id=%u, cq_id=%u", streamId_, sqId_, cqId_);
    if (device_->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT) {
        RT_LOG(
            RT_LOG_INFO, "device is in device abort status, stream_id=%d, sq_id=%u, cq_id=%u", streamId_, sqId_, cqId_);
        return RT_ERROR_NONE;
    }

    rtError_t ret = RT_ERROR_NONE;
    // 1.set stream abort status
    SetAbortStatus(RT_ERROR_STREAM_ABORT);
    // wait others thread finish sendTask
    (void)mmSleep(10U);
    // WARNING: streamLock_ must be locked after abort status is set,
    //          otherwise there could be mutual lock with Context::Synchronize
    std::unique_lock<std::mutex> taskLock(Context_()->streamLock_);

    // 2.clean up buffer for the 2nd stage of the sq pipeline
    ret = CleanSq();
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "CleanSq retCode=%#x.", static_cast<uint32_t>(ret));

    // 3.send message to TS to abort sq
    ret = TaskAbortAndQueryStatus(OP_ABORT_STREAM);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "TaskAbort retCode=%#x.", static_cast<uint32_t>(ret));

    // 4.recycle runtime task related resources
    ret = ResClear(ABORT_STREAM_TIMEOUT);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "ResClear retCode=%#x.", static_cast<uint32_t>(ret));

    // 5.clean up sq and cq in driver
    ret = SqCqUpdate();
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "SqCqUpdate retCode=%#x.", static_cast<uint32_t>(ret));
    RT_LOG(RT_LOG_INFO, "After sq cp update, stream_id=%d, sq_id=%u, cq_id=%u", streamId_, sqId_, cqId_);

    // 6.restore stream normal state
    SetStopped(false);
    SetAbortStatus(RT_ERROR_NONE);
    RT_LOG(RT_LOG_INFO, "Finish StreamAbort, stream_id=%d, sq_id=%u, cq_id=%u", streamId_, sqId_, cqId_);

    return RT_ERROR_NONE;
}

rtError_t Stream::CleanSq()
{
    const rtError_t error = device_->Driver_()->CleanSq(device_->Id_(), device_->DevGetTsId(), sqId_, flags_);
    return error;
}

rtError_t Stream::QuerySq(const uint32_t queryType, uint32_t& status)
{
    const rtError_t error =
        device_->Driver_()->QuerySq(device_->Id_(), device_->DevGetTsId(), sqId_, queryType, status);
    return error;
}

rtError_t Stream::TaskAbortByType(uint32_t& result, const uint32_t opType, const uint32_t targetId)
{
    const rtError_t error =
        device_->Driver_()->TaskAbortByType(device_->Id_(), device_->DevGetTsId(), opType, targetId, result);
    return error;
}

rtError_t Stream::QueryAbortStatusByType(uint32_t& status, const uint32_t opType, const uint32_t targetId)
{
    const rtError_t error =
        device_->Driver_()->QueryAbortStatusByType(device_->Id_(), device_->DevGetTsId(), opType, targetId, status);
    return error;
}

rtError_t Stream::RecoverAbortByType(const uint32_t opType, const uint32_t targetId, uint32_t& result)
{
    const rtError_t error =
        device_->Driver_()->RecoverAbortByType(device_->Id_(), device_->DevGetTsId(), opType, targetId, result);
    return error;
}

rtError_t Stream::QueryRecoverStatusByType(uint32_t& status, const uint32_t opType, const uint32_t targetId)
{
    const rtError_t error =
        device_->Driver_()->QueryRecoverStatusByType(device_->Id_(), device_->DevGetTsId(), opType, targetId, status);
    return error;
}

rtError_t Stream::TaskKill(const uint32_t operationType)
{
    const rtError_t error = device_->Driver_()->TaskKill(device_->Id_(), device_->DevGetTsId(), sqId_, operationType);
    return error;
}

rtError_t Stream::SqCqUpdate()
{
    /**** update sq cq id *****/
    const auto stmSqCqManage = const_cast<StreamSqCqManage*>(device_->GetStreamSqCqManage());
    rtError_t error = stmSqCqManage->UpdateStreamSqCq(this);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to update sq/cq, deviceId=%u, streamId=%d, sqId=%u.", device_->Id_(), streamId_, sqId_);

    if ((flags_ & RT_STREAM_CP_PROCESS_USE) == 0U) {
        uint32_t addrLen = 0U;
        error = device_->Driver_()->GetSqRegVirtualAddrBySqid(
            static_cast<int32_t>(device_->Id_()), device_->DevGetTsId(), sqId_, &sqRegVirtualAddr_, &addrLen);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to get sq reg virtual addr, deviceId=%u, sqId=%u.", device_->Id_(), sqId_);

        error = SetSqRegVirtualAddrToDevice(sqRegVirtualAddr_);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to copy virtual addr to device, sqId=%u, error=%#x.", sqId_, static_cast<uint32_t>(error));
    }
    return error;
}

rtError_t Stream::ReAllocStreamId()
{
    if (!IsIdAllocByRuntime()) {
        const uint32_t remoteFlag = ((flags_ & static_cast<uint32_t>(RT_STREAM_CP_PROCESS_USE)) != 0U) ?
                                        static_cast<uint32_t>(TSDRV_FLAG_REMOTE_ID) :
                                        0U;
        const rtError_t error = device_->Driver_()->ReAllocResourceId(
            device_->Id_(), device_->DevGetTsId(), priority_, static_cast<uint32_t>(streamId_), DRV_STREAM_ID,
            remoteFlag);
        ERROR_RETURN_MSG_INNER(
            error, "Realloc stream id failed, streamId=%d, deviceId=%u, ret=%d.", streamId_, device_->Id_(), error);
    }

    StreamSqCqManage* stmSqCqManage = device_->GetStreamSqCqManage();
    rtError_t error = stmSqCqManage->ReAllocSqCqId(this);
    ERROR_RETURN_MSG_INNER(
        error, "Realloc sqcq id failed, streamId=%d, deviceId=%u, sqId=%u, ret=%d.", streamId_, device_->Id_(), sqId_,
        error);

    if ((flags_ & static_cast<uint32_t>(RT_STREAM_CP_PROCESS_USE)) == 0U) {
        uint32_t addrLen = 0U;
        error = device_->Driver_()->GetSqRegVirtualAddrBySqid(
            static_cast<int32_t>(device_->Id_()), device_->DevGetTsId(), sqId_, &sqRegVirtualAddr_, &addrLen);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to get sq reg virtual addr, deviceId=%u, sqId=%u.", device_->Id_(), sqId_);

        error = SetSqRegVirtualAddrToDevice(sqRegVirtualAddr_);
        ERROR_RETURN_MSG_INNER(error, "Failed to copy virtual addr to device, sqid=%u, error=%d.", sqId_, error);
    }
    return error;
}

rtError_t Stream::ReBuildDriverStreamResource()
{
    if (IsIdAllocByRuntime()) {
        return RT_ERROR_NONE;
    }

    Driver* const drv = device_->Driver_();
    const uint32_t deviceId = device_->Id_();
    const uint32_t tsId = device_->DevGetTsId();
    rtError_t error = drv->StreamIdReservedFree(streamId_, deviceId, tsId);
    COND_RETURN_ERROR(
        error, error, "free stream id failed, streamId=%d, deviceId=%u, ret=%d.", streamId_, deviceId, error);
    error = drv->ReAllocResourceId(deviceId, tsId, priority_, static_cast<uint32_t>(streamId_), DRV_STREAM_ID);
    COND_RETURN_ERROR(
        error, error, "realloc stream id failed, streamId=%d, deviceId=%u, ret=%d.", streamId_, deviceId, error);

    if (!IsSoftwareSqEnable() || (logicalCqId_ == MAX_UINT32_NUM)) {
        return RT_ERROR_NONE;
    }

    error = drv->StreamBindLogicCq(deviceId, tsId, streamId_, logicalCqId_);
    COND_RETURN_ERROR(
        error, error, "bind stream and logic cq failed, streamId=%d, logicCqId=%u, deviceId=%u, ret=%d.", streamId_,
        logicalCqId_, deviceId, error);
    return error;
}

rtError_t Stream::Restore()
{
    rtError_t error = ReAllocStreamId();
    ERROR_RETURN(
        error, "Realloc stream id failed, streamId=%d, deviceId=%u, ret=%d.", streamId_, device_->Id_(), error);

    uint16_t* const execTimesSvm = GetExecutedTimesSvm();
    if (execTimesSvm != nullptr) {
        error = device_->Driver_()->MemSetSync(execTimesSvm, sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "MemSetSync stream executed times SVM failed, retCode=%#x.",
            static_cast<uint32_t>(error));
    }
    return error;
}

rtError_t Stream::SubmitCreateStreamTask()
{
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* createStmTsk = AllocTask(&submitTask, TS_TASK_TYPE_CREATE_STREAM, errorReason);
    NULL_PTR_RETURN_MSG(createStmTsk, errorReason);

    rtError_t error = CreateStreamTaskInit(createStmTsk, flags_);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_TASK, "Failed to init task, task_id=%hu, stream_id=%d, retCode=%#x.", submitTask.id, streamId_,
        error);

    error = device_->SubmitTask(createStmTsk);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_TASK, "Failed to submit task, task_id=%hu, stream_id=%d, retCode=%#x.", submitTask.id, streamId_,
        error);
    return RT_ERROR_NONE;

ERROR_TASK:
    (void)device_->GetTaskFactory()->Recycle(createStmTsk);
    return error;
}

rtError_t Stream::SubmitStreamRecycle(Stream* exeStream, bool isForceRecycle, uint16_t logicCqId, TaskInfo*& task) const
{
    TaskInfo submitRecycleTask = {};
    TaskInfo* maintenanceTsk = nullptr;
    rtError_t errorReason;
    if (this != exeStream && device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        RtMaintainceParam param = {streamId_, isForceRecycle, logicCqId};
        return device_->GetCtrlSQ().SendStreamRecycleMsg(param, task);
    }

    NULL_PTR_RETURN_MSG(exeStream, RT_ERROR_STREAM_NULL);
    maintenanceTsk = exeStream->AllocTask(&submitRecycleTask, TS_TASK_TYPE_MAINTENANCE, errorReason);
    NULL_PTR_RETURN_MSG(maintenanceTsk, errorReason);

    (void)MaintenanceTaskInit(maintenanceTsk, MT_STREAM_RECYCLE_TASK, static_cast<uint32_t>(streamId_), isForceRecycle);
    maintenanceTsk->u.maintenanceTaskInfo.waitCqId = logicCqId;
    task = maintenanceTsk;
    const rtError_t error = device_->SubmitTask(maintenanceTsk);
    if (error != RT_ERROR_NONE) {
        (void)device_->GetTaskFactory()->Recycle(maintenanceTsk);
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to submit task, stream_id=%d, task_id=%u, retCode=%#x.", streamId_,
            static_cast<uint32_t>(maintenanceTsk->id), error);
    }
    return error;
}

rtError_t Stream::TearDown(const bool terminal, bool flag)
{
    Runtime* const rt = Runtime::Instance();
    if (destroyTaskRecycledOnTearDownOutput_ != nullptr) {
        *destroyTaskRecycledOnTearDownOutput_ = false;
    }
    TaskInfo submitDestroyTask = {};
    TaskInfo* tsk = nullptr;
    Stream* exeStream = this;
    Device* const dev = device_;
    const int32_t stmId = streamId_;
    uint32_t logicCqId = 0U;
    uint32_t tskForceRecycleCnt = 0;
    rtError_t error = RT_ERROR_NONE;
    const uint32_t devId = dev->Id_();
    const uint32_t tsId = dev->DevGetTsId();
    uint32_t tryWaitCnt = 0U;
    uint32_t waitCnt = 0U;
    uint16_t sqHead = 0;
    uint16_t sqTail = 0;
    bool sqEnable = true;
    rtError_t errorReason;

    if (fusioning_) {
        RT_LOG(RT_LOG_WARNING, "fusion does not match, stream_id=%d", stmId);
    }
    const bool starsFlag = dev->IsStarsPlatform();
    if (Runtime::IsProcessExiting(rt)) {
        WaitAsyncRecycleThreadOnTearDown(starsFlag);
        RecycleDelayedTasksAfterTearDown(false);
        return FinalizeTearDownWithoutDestroyTask(starsFlag);
    }
    if (argsHandle_ != nullptr) {
        (void)dev->ArgLoader_()->Release(argsHandle_);
        argsHandle_ = nullptr;
    }
    if (rt->GetDisableThread() && (!starsFlag)) {
        bool isFastCq = false;
        error = dev->GetStreamSqCqManage()->AllocLogicCq(
            static_cast<uint32_t>(stmId), IsSteamNeedFastCq(), logicCqId, isFastCq);
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "Alloc logic cq failed.");
        RT_LOG(
            RT_LOG_DEBUG, "stream teardown. stream_id=%d, logic_cq_id=%u, is_Fast_Cq=%u", stmId, logicCqId,
            static_cast<uint32_t>(isFastCq));
    }
    bool isForceRecycle = GetForceRecycleFlag(flag);
    const uint64_t failureMode = GetFailureMode();
    RT_LOG(
        RT_LOG_INFO,
        "stream_id=%d, sqId=%u, pendingNum=%u, isForceRecycle_=%d, flag=%d, "
        "failMode=" RT_ENUM_LOG_FORMAT("%" PRIu64) ".",
        stmId, sqId_, pendingNum_.Value(), isForceRecycle, flag,
        RT_ENUM_LOG_VALUE(failureMode, StreamFailureModeLogToString(failureMode)));
    if (isForceRecycle) {
        // force recycle may use ctrlsq
        exeStream = dev->GetCtrlStream(this);
        if (starsFlag) {
            exeStream = dev->PrimaryStream_();
            if (this == exeStream) {
                isForceRecycle = false;
            }
            isForceRecycle_ = isForceRecycle;
        }
    }
    if (unlikely(pendingNum_.Value() > 0U)) {
        (void)SubmitStreamRecycle(exeStream, isForceRecycle, static_cast<uint16_t>(logicCqId), tsk);
    }

    bool oldFlag = isForceRecycle;
    bool isNeedRetry;
    while ((pendingNum_.Value() > 0U) && (device_->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_NORMAL))) {
        // Stream may be destroyed without sync, so MT task can get abort_failure status
        isForceRecycle = GetForceRecycleFlag(flag);
        isForceRecycle_ = isForceRecycle;
        COND_RETURN_AND_MSG_OUTER(
            IsStopped() && !isForceRecycle, RT_ERROR_STREAM_STOPPED, ErrorCode::EE1018, "Destroying a stream",
            RtFmtMsg(
                "Stream (stream_id=%d) is stopped and has unfinished tasks. Call aclrtStreamAbort to clean up tasks "
                "and restore the stream before destroying it",
                stmId));
        if (dev->CtrlStream_() != nullptr) {
            isNeedRetry = true;
        } else {
            isNeedRetry = (oldFlag != true);
        }
        if (isNeedRetry && isForceRecycle && (dev->GetCtrlStream(nullptr) != nullptr)) {
            oldFlag = true;
            // ctrl sq is fast, normal task may be handled after ctrl task
            // so try to send more force recycle task.
            tskForceRecycleCnt = (tskForceRecycleCnt >= RECYCLE_CNT) ? RECYCLE_CNT : tskForceRecycleCnt;
            error = RecycleTaskWithCtrlsq(dev, logicCqId, tskForceRecycleCnt++);
            COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "Force recycle with ctrlsq failed.");
            if ((GetFailureMode() == ABORT_ON_FAILURE) && tskForceRecycleCnt >= RECYCLE_CNT) {
                RT_LOG(RT_LOG_ERROR, "stream_id=%d is ABORT, pendingNum=%u.", stmId, pendingNum_.Value());
                break;
            }
        }
        if (starsFlag) {
            error = dev->Driver_()->GetSqHead(devId, tsId, sqId_, sqHead);
            ERROR_GOTO_MSG_INNER(
                error, ERROR_FREE,
                "Get sq head failed, stream_id=%d, sqId=%u, pendingNum=%u, "
                "isForceRecycle_=%d.",
                stmId, sqId_, pendingNum_.Value(), isForceRecycle_);

            error = dev->Driver_()->GetSqTail(devId, tsId, sqId_, sqTail);
            ERROR_GOTO_MSG_INNER(
                error, ERROR_FREE,
                "Get sq tail failed, stream_id=%d, sqId=%u, pendingNum=%u, "
                "isForceRecycle_=%d.",
                stmId, sqId_, pendingNum_.Value(), isForceRecycle_);

            RT_LOG(
                RT_LOG_INFO, "submitTaskFail=%d, stream_id=%d, sqHead=%u, sqTail=%u, tryWaitCnt=%u, pendingNum=%u",
                isSubmitTaskFail_, stmId, sqHead, sqTail, tryWaitCnt, pendingNum_.Value());
            constexpr uint32_t maxWaitCnt = 6U;
            if ((isSubmitTaskFail_) && (waitCnt > maxWaitCnt)) {
                break;
            }
            error = dev->Driver_()->GetSqEnable(devId, tsId, sqId_, sqEnable);
            ERROR_GOTO_MSG_INNER(
                error, ERROR_FREE,
                "Get sq enable failed, stream_id=%d, sqId=%u, pendingNum=%u, "
                "isForceRecycle_=%d.",
                stmId, sqId_, pendingNum_.Value(), isForceRecycle_);

            // Wait sqHead == sqTail in 30s
            constexpr uint32_t waitTimeout = 3000U;
            // dvpp需要等待response状态返回才拉低Sq，同时head=tail， 其他的场景当sq是disable的时候需要直接回收。
            if ((sqHead == sqTail) || (tryWaitCnt > waitTimeout) || !sqEnable) {
                uint32_t reclaimTaskId = UINT32_MAX;
                RT_LOG(
                    RT_LOG_INFO, "stream_id=%d, sqId_=%u, pendingNum=%u, isForceRecycle_=%d, isSubmitTaskFail_=%d.",
                    stmId, sqId_, pendingNum_.Value(), isForceRecycle_, isSubmitTaskFail_);

                if (IsSeparateSendAndRecycle()) {
                    StreamRecycleLock();
                    dev->RecycleSeparatedStmByFinishedId(this, static_cast<uint16_t>(lastTaskId_));
                    StreamRecycleUnlock();
                } else {
                    StreamSyncLock();
                    (void)dev->TaskReclaim(static_cast<uint32_t>(streamId_), false, reclaimTaskId);
                    StreamSyncUnLock();
                }
                waitCnt++;
            } else {
                (void)mmSleep(1U);
            }
            tryWaitCnt++;
        }
    }

    WaitAsyncRecycleThreadOnTearDown(starsFlag);
    RecycleDelayedTasksAfterTearDown(true);
    error = UnsubscribeStreamReportOnTearDown(rt);
    ERROR_RETURN(
        error, "Failed to unsubscribe stream (stream_id=%d), retCode=%#x.", stmId, static_cast<uint32_t>(error));

    (void)SendFlipTaskWithStreamId(this);
    // on stars, there is no need to send destroy task
    if (ShouldSkipDestroyTaskSubmissionOnTearDown(starsFlag)) {
        return FinalizeTearDownWithoutDestroyTask(starsFlag);
    }
    exeStream = this;
    if ((GetFailureMode() == ABORT_ON_FAILURE) ||
        ((exeStream->Context_() != nullptr) && (exeStream->Context_()->GetFailureError() != RT_ERROR_NONE) &&
         (dev->PrimaryStream_()->Id_() != stmId))) {
        // stream is abort, only ctrl sq can destroy stream.
        exeStream = dev->GetCtrlStream(this);
    }

    tsk = exeStream->AllocTask(&submitDestroyTask, TS_TASK_TYPE_MAINTENANCE, errorReason);
    NULL_PTR_RETURN_MSG(tsk, errorReason);

    error = MaintenanceTaskInit(tsk, MT_STREAM_DESTROY, static_cast<uint32_t>(stmId), false);
    tsk->u.maintenanceTaskInfo.waitCqId = static_cast<uint16_t>(logicCqId);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_FREE, "Failed to init maintenance task, retCode=%#x.", static_cast<uint32_t>(error));

    if (terminal) {
        tsk->terminal = true;
    }

    error = dev->SubmitTask(tsk);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_FREE, "Failed to submit maintenance task, retCode=%#x, stream_id=%d, task_id=%u.",
        static_cast<uint32_t>(error), stmId, static_cast<uint32_t>(tsk->id));
    // MT task sent by ctrlsq, taskid in stream will be recycled here, otherwise recycled in Recycle(tsk)
    if (Runtime::Instance()->GetDisableThread()) {
        FreePersistentTaskID(exeStream);
        ReportDestroyFlipTask();
    }
    return RT_ERROR_NONE;

ERROR_FREE:
    if (tsk != nullptr && tsk->stream != nullptr) {
        if ((tsk->stream == this) && (!tsk->stream->IsCtrlStream()) && IsNeedFreeStreamRes(tsk) &&
            (!rt->GetDisableThread()) && (destroyTaskRecycledOnTearDownOutput_ != nullptr)) {
            *destroyTaskRecycledOnTearDownOutput_ = true;
            destroyTaskRecycledOnTearDownOutput_ = nullptr;
        }
        (void)dev->GetTaskFactory()->Recycle(tsk);
    }
    return error;
}

void Stream::WaitAsyncRecycleThreadOnTearDown(const bool starsFlag)
{
    if (!isSupportASyncRecycle_) {
        return;
    }

    uint32_t tryWaitCnt = 0U;
    device_->DelStreamFromMessageQueue(this);
    while (isRecycleThreadProc_ && starsFlag) {
        (void)mmSleep(1U);
        // Wait RecycleThread done in 10s
        if ((tryWaitCnt++) > 1000U) {
            RT_LOG(RT_LOG_WARNING, "stream_id=%d, RecycleThread process over 1s.", streamId_);
            break;
        }
    }
}

void Stream::RecycleDelayedTasksAfterTearDown(const bool eraseProfiler)
{
    RT_LOG(RT_LOG_INFO, "stream_id=%d, delay recycle task num=%zu.", streamId_, delayRecycleTaskid_.size());
    if (eraseProfiler && !delayRecycleTaskid_.empty()) {
        Runtime* const rt = Runtime::Instance();
        if (rt != nullptr) {
            Profiler* const profilerPtr = rt->Profiler_();
            if (profilerPtr != nullptr) {
                profilerPtr->EraseStream(this);
            }
        }
    }

    while (!delayRecycleTaskid_.empty()) {
        const uint16_t taskId = delayRecycleTaskid_.back();
        TaskInfo* const recycleTask = device_->GetTaskFactory()->GetTask(streamId_, taskId);
        if (recycleTask == nullptr) {
            RT_LOG(
                RT_LOG_WARNING, "Cannot find task from the factory, stream_id=%d task_id=%u", streamId_,
                static_cast<uint32_t>(taskId));
            delayRecycleTaskid_.pop_back();
            continue;
        }
        (void)device_->GetTaskFactory()->Recycle(recycleTask);
        delayRecycleTaskid_.pop_back();
    }
    conditionTaskIds_.clear();
}

rtError_t Stream::UnsubscribeStreamReportOnTearDown(Runtime* const rt)
{
    if (GetSubscribeFlag() == StreamSubscribeFlag::SUBSCRIBE_NONE) {
        return RT_ERROR_NONE;
    }
    return rt->UnSubscribeReport(this);
}

bool Stream::ShouldSkipDestroyTaskSubmissionOnTearDown(const bool starsFlag) const
{
    return starsFlag || ((flags_ & RT_STREAM_CP_PROCESS_USE) != 0);
}

rtError_t Stream::FinalizeTearDownWithoutDestroyTask(const bool starsFlag)
{
    UNUSED(starsFlag);
    const std::lock_guard<std::mutex> stmLock(persistentTaskMutex_);
    persistentTaskid_.clear();
    ReportDestroyFlipTask();
    return RT_ERROR_NONE;
}

void Stream::FinalizeHostStateOnExit()
{
    Runtime* const rt = Runtime::Instance();
    DetachOwnerOnExit(rt);
    ResetHostPointersOnExit();
    UpdateTaskGroupStatus(StreamTaskGroupStatus::NONE);
}

void Stream::DetachOwnerOnExit(Runtime* const rt)
{
    if ((rt != nullptr) && (GetSubscribeFlag() != StreamSubscribeFlag::SUBSCRIBE_NONE)) {
        rt->UnSubscribeReportHostOnly(this);
    }

    if (device_ != nullptr) {
        if (isSupportASyncRecycle_) {
            device_->DelStreamFromMessageQueue(this);
        }
        if ((((flags_ & RT_STREAM_FORBIDDEN_DEFAULT) == 0U) && ((flags_ & RT_STREAM_AICPU) == 0U)) &&
            (device_->GetStreamSqCqManage() != nullptr)) {
            device_->GetStreamSqCqManage()->DelStreamIdToStream(static_cast<uint32_t>(streamId_));
        }
    }
}

void Stream::ResetHostPointersOnExit()
{
    streamResId = RTS_INVALID_RES_ID;
    context_ = nullptr;
    device_ = nullptr;
    l2BaseVaddr_ = nullptr;
    onProfDeviceAddr_ = nullptr;
    onProfHostRtAddr_ = nullptr;
    onProfHostTsAddr_ = nullptr;
    dvppGrp_ = nullptr;
    GetCaptureFunc().resetTaskGroup(this);
    captureStream_ = nullptr;
    argManage_ = nullptr;
    lastHalfRecord_ = nullptr;
    dvppRRTaskAddr_.Set(nullptr);
    timelineAddr_ = nullptr;
    memContainOverflowAddr_ = nullptr;
    argsHandle_ = nullptr;
    executedTimesSvm_ = nullptr;
    isSoftwareSqEnable_ = false;
    sqAddr_ = 0ULL;
    sqRegVirtualAddr_ = 0ULL;
    sqMemOrderType_ = SQ_ADDR_MEM_ORDER_TYPE_MAX;
    sqIdMemAddr_ = 0UL;
}

rtError_t Stream::RecycleTaskWithCtrlsq(Device* const dev, const uint32_t logicCqId, const uint32_t recycleCnt)
{
    // use ctrl sq to force recycle task in stream.
    rtError_t error = RT_ERROR_NONE;
    TaskInfo* tsk = nullptr;
    NULL_PTR_RETURN(dev, RT_ERROR_DEVICE_NULL);

    // avoid too fast recycle task to occupy tsch resource
    COND_PROC(recycleCnt >= RECYCLE_CNT, (void)mmSleep(RECYCLE_INTERVAL));

    Stream* exeStream = dev->GetCtrlStream(this);
    error = RT_ERROR_TASK_NEW;
    tsk = dev->GetTaskFactory()->Alloc(exeStream, TS_TASK_TYPE_MAINTENANCE, error);
    NULL_PTR_RETURN_MSG(tsk, error);
    std::function<void()> const mtTaskRecycle = [&dev, &tsk]() { (void)dev->GetTaskFactory()->Recycle(tsk); };
    ScopeGuard taskGuard(mtTaskRecycle);
    error = MaintenanceTaskInit(tsk, MT_STREAM_RECYCLE_TASK, static_cast<uint32_t>(streamId_), true);
    ERROR_RETURN_MSG_INNER(error, "Failed to init maintenance task, retCode=%#x, stream_id=%d.", error, streamId_);
    tsk->u.maintenanceTaskInfo.waitCqId = static_cast<uint16_t>(logicCqId);

    RT_LOG(
        RT_LOG_INFO, "ctrlsq=%d alloc MT task_id=%u for stream_id=%d with pendingNum=%d to force recycle task",
        exeStream->streamId_, tsk->id, streamId_, pendingNum_.Value());

    error = dev->SubmitTask(tsk);
    ERROR_RETURN_MSG_INNER(error, "Failed to submit maintenance task, retCode=%#x, stream_id=%d.", error, streamId_);
    taskGuard.ReleaseGuard();

    uint32_t reclaimTaskId = UINT32_MAX;
    StreamSyncLock();
    (void)dev->TaskReclaim(static_cast<uint32_t>(streamId_), false, reclaimTaskId);
    StreamSyncUnLock();
    return error;
}

rtError_t Stream::WaitEvent(Event* const evt, const uint32_t timeout) { return evt->Wait(this, timeout); }

rtError_t Stream::ProcessDrvErr(void)
{
    const rtError_t error = static_cast<rtError_t>(GetDrvErr());
    if (unlikely(error == RT_ERROR_NONE)) {
        return RT_ERROR_NONE;
    }
    // report driver error
    if (error == RT_ERROR_SOCKET_CLOSE) {
        RT_LOG_INNER_DETAIL_MSG(RT_DRV_INNER_ERROR, {}, {});
    }
    // report error message error
    const std::lock_guard<std::mutex> errLock(errorMsgLock_);
    for (const auto& errMsg : errorMsg_) {
        RT_LOG_CALL_MSG(errMsg.first, "%s", errMsg.second.c_str());
    }
    return error;
}
rtError_t Stream::GetSynchronizeError(rtError_t error)
{
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);
    error = GetError();
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);
    return GetSynchronizeStatusError();
}

rtError_t Stream::GetSynchronizeStatusError()
{
    if (GetBindFlag() || context_ == nullptr) {
        return RT_ERROR_NONE;
    }
    if (this == context_->GetCtrlSQStream()) {
        return RT_ERROR_NONE;
    }
    if (device_->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT) {
        return RT_ERROR_DEVICE_TASK_ABORT;
    }
    // if the context enter failure mode,return the failure error
    return (context_->GetCtxMode() == CONTINUE_ON_FAILURE) ? RT_ERROR_NONE : context_->GetFailureError();
}

uint32_t Stream::GetRtsqResumeOffset(const TaskInfo* const taskInfo, const uint32_t sqHead) const
{
    UNUSED(sqHead);
    const tsTaskType_t type = taskInfo->type;
    if (type == TS_TASK_TYPE_MODEL_EXECUTE) {
        return 2U; // if model execute sqe, need skip model_execute and wait_end_graph sqe
    }
    if (type == TS_TASK_TYPE_MODEL_SERIAL_SCHED_PREPROC) {
        return 5U; // Skip the serial group through postproc.
    }
    if (type == TS_TASK_TYPE_MODEL_SERIAL_SCHED_NOTIFY_WAIT) {
        return 4U; // Preproc has already completed.
    }
    if (IsNeedMoveMultipleSteps(type)) {
        return taskInfo->sqeNum;
    }
    return 1U; // skip the error sqe
}

rtError_t Stream::GetError(void)
{
    rtError_t error = RT_ERROR_NONE;
    if (unlikely(ProcessDrvErr() != RT_ERROR_NONE)) {
        return static_cast<rtError_t>(GetDrvErr());
    }
    const uint32_t tmpErrCode = GetErrCode();
    if (tmpErrCode != static_cast<uint32_t>(RT_ERROR_NONE)) {
        if (tmpErrCode == static_cast<uint32_t>(TS_ERROR_END_OF_SEQUENCE)) {
            error = RT_ERROR_END_OF_SEQUENCE;
        } else if (tmpErrCode == static_cast<uint32_t>(TS_MODEL_ABORT_NORMAL)) {
            error = RT_ERROR_MODEL_ABORT_NORMAL;
        } else if (tmpErrCode == static_cast<uint32_t>(TS_ERROR_AICORE_OVERFLOW)) {
            error = RT_ERROR_TSFW_AICORE_OVER_FLOW_FAIL;
        } else if (tmpErrCode == static_cast<uint32_t>(TS_ERROR_AIVEC_OVERFLOW)) {
            error = RT_ERROR_TSFW_AIVEC_OVER_FLOW_FAIL;
        } else if (tmpErrCode == static_cast<uint32_t>(TS_ERROR_AICPU_OVERFLOW)) {
            error = RT_ERROR_TSFW_AICPU_OVER_FLOW_FAIL;
        } else if (tmpErrCode == static_cast<uint32_t>(TS_ERROR_SDMA_OVERFLOW)) {
            error = RT_ERROR_TSFW_SDMA_OVER_FLOW_FAIL;
        } else if (tmpErrCode == static_cast<uint32_t>(TS_ERROR_MODEL_ABORTED)) {
            error = RT_ERROR_MODEL_ABORT_NORMAL;
        } else if (tmpErrCode == static_cast<uint32_t>(TS_ERROR_AICPU_TIMEOUT)) {
            error = RT_ERROR_TSFW_AICPU_TIMEOUT;
        } else if (tmpErrCode == static_cast<uint32_t>(RT_ERROR_HOST_FUNC_EXE_FAILED)) {
            error = RT_ERROR_HOST_FUNC_EXE_FAILED;
        } else {
            RT_LOG(
                RT_LOG_ERROR, "Stream Synchronize failed, stream_id=%d, retCode=%#x, [%s].", streamId_, tmpErrCode,
                GetTsErrCodeMap(tmpErrCode, &error));
            const std::lock_guard<std::mutex> errLock(errorMsgLock_);
            for (const auto& errMsg : errorMsg_) {
                RT_LOG_CALL_MSG(errMsg.first, "%s", errMsg.second.c_str());
            }
            errorMsg_.clear();
        }
        if (GetFailureMode() != ABORT_ON_FAILURE) {
            errCode_ = static_cast<uint32_t>(RT_ERROR_NONE);
        }
    }
    return error;
}

rtError_t Stream::GetErrorForAbortOnFailure(rtError_t defaultError)
{
    const rtError_t error = GetError();
    if (error == RT_ERROR_NONE) {
        return defaultError;
    }

    return error;
}
rtError_t Stream::CheckContextStatus(const bool isBlockDefaultStream) const
{
    if (context_ == nullptr) {
        if (device_ != nullptr) {
            (void)device_->GetDevRunningState();
            rtError_t status = device_->GetDevStatus();
            COND_PROC_RETURN_ERROR_MSG_CALL(
                ERR_MODULE_DRV, status != RT_ERROR_NONE, status,
                RT_LOG_INNER_DETAIL_MSG(RT_DRV_INNER_ERROR, {"device_id"}, {std::to_string(device_->Id_())});
                , "Device %u is faulty, ret=%#x.", device_->Id_(), status);
            status = device_->GetDeviceStatus();
            COND_RETURN_ERROR_MSG_INNER(
                status != RT_ERROR_NONE, status, "Device %u is faulty, status=%#x.", device_->Id_(),
                static_cast<uint32_t>(status));
        }
        return RT_ERROR_NONE;
    } else {
        return context_->CheckStatus(this, isBlockDefaultStream);
    }
}

rtError_t Stream::CheckContextTaskSend(const TaskInfo* const workTask) const
{
    if (context_ == nullptr) {
        if (device_ != nullptr) {
            (void)device_->GetDevRunningState();
            rtError_t status = device_->GetDevStatus();
            COND_PROC_RETURN_ERROR_MSG_CALL(
                ERR_MODULE_DRV, status != RT_ERROR_NONE, status,
                RT_LOG_INNER_DETAIL_MSG(RT_DRV_INNER_ERROR, {"device_id"}, {std::to_string(device_->Id_())});
                , "Device %u is faulty, ret=%#x.", device_->Id_(), status);
            status = device_->GetDeviceStatus();
            COND_RETURN_ERROR_MSG_INNER(
                status != RT_ERROR_NONE, status, "Device %u is faulty, status=%d.", device_->Id_(), status);
        }
        return RT_ERROR_NONE;
    } else {
        return context_->CheckTaskSend(workTask);
    }
}

rtError_t Stream::GetFinishedTaskIdBySqHead(uint16_t& sqHead, uint32_t& finishedId)
{
    // sqHead indicates the current position of execution; it has not yet been completed.
    const uint32_t rtsqDepth =
        (((flags_ & RT_STREAM_HUGE) != 0U) && (device_->GetDevProperties().maxTaskNumPerHugeStream != 0)) ?
            device_->GetDevProperties().maxTaskNumPerHugeStream :
            device_->GetDevProperties().rtsqDepth;
    const uint16_t lastId = lastTaskId_;
    const uint32_t posTail = GetTaskPosTail();
    const uint32_t posHead = GetTaskPosHead();
    rtError_t error = device_->Driver_()->GetSqHead(device_->Id_(), device_->DevGetTsId(), sqId_, sqHead);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Query sq head failed, retCode=%#x.", static_cast<uint32_t>(error));
    if (((posTail + rtsqDepth - sqHead) % rtsqDepth) >= (posTail + rtsqDepth - posHead) % rtsqDepth) {
        return RT_ERROR_NONE;
    }
    uint32_t endTaskId = MAX_UINT16_NUM;
    uint32_t nextTaskId = MAX_UINT16_NUM;
    (void)GetTaskIdByPos(sqHead, nextTaskId); // sqhead is next executed task pos.

    const uint16_t finishedPos = static_cast<uint16_t>((sqHead + rtsqDepth - 1) % rtsqDepth);
    (void)GetTaskIdByPos(finishedPos, endTaskId); // sqhead-1 is finished pos.
    const uint32_t reReadPosTail = GetTaskPosTail();
    // tail未变化但最新任务已变化，说明本次读取的taskId可能属于新下发任务。
    if (reReadPosTail == posTail && lastTaskId_ != lastId) {
        return RT_ERROR_NONE;
    }
    // tail已发生变化且新tail到达sqHead，sqHead - 1位置可能读到新下发任务。
    if ((reReadPosTail + rtsqDepth - sqHead) % rtsqDepth < ((reReadPosTail + rtsqDepth - posTail) % rtsqDepth)) {
        return RT_ERROR_NONE;
    }
    // sqHead - 1位置读到的任务不能比入口时的最新任务更新。
    const bool isDavidStream = device_->IsDavidPlatform();
    if (!isDavidStream && (endTaskId != MAX_UINT16_NUM) && TASK_ID_GT(endTaskId, lastId)) {
        return RT_ERROR_NONE;
    }
    RT_LOG(
        RT_LOG_INFO, "stream_id=%d, sq_id=%u, sqHead=%u, nextTaskId=%u, finishedPos=%u, endTaskId=%u", streamId_, sqId_,
        sqHead, nextTaskId, finishedPos, endTaskId);

    // In scenarios with multiple SQEs, ffts+, mem wait, determine whether a task has been completed.
    // If the task IDs before and after are the same, it is considered that the task has not been completed.
    // In the multi-task scenario, the task is reclaimed after all the tasks are executed.
    if ((sqHead == posTail) || (nextTaskId != endTaskId)) {
        finishedId = endTaskId;
    }

    return RT_ERROR_NONE;
}

bool Stream::IsTaskExcuted(const uint32_t executeEndTaskid, const uint32_t taskId, bool* recycleConfirmed)
{
    UNUSED(recycleConfirmed);
    return TASK_ID_GEQ(executeEndTaskid, taskId);
}

bool Stream::SynchronizeDelayTime(const uint16_t finishedId, const uint16_t taskId, bool* recycleConfirmed)
{
    UNUSED(recycleConfirmed);
    constexpr uint16_t LARGER_THRESHOLD = 10U;
    constexpr uint16_t SLEEP_UNIT = 5U;
    constexpr uint16_t perSchedYield = 100U;
    uint16_t exeTaskId = (finishedId == MAX_UINT16_NUM) ? executeEndTaskid_.Value() : finishedId;
    if (TASK_ID_LEQ(TASK_ID_ADD(exeTaskId, LARGER_THRESHOLD), taskId)) {
        std::this_thread::sleep_for(std::chrono::microseconds(LARGER_THRESHOLD * SLEEP_UNIT));
    } else if (TASK_ID_LEQ(TASK_ID_ADD(exeTaskId, 1U), taskId)) {
        uint32_t tryCount = 0U;
        const uint64_t beginTime = GetWallUs();
        while (GetWallUs() - beginTime < SLEEP_UNIT) {
            if ((executeEndTaskid_.Value() != MAX_UINT16_NUM) && (TASK_ID_GEQ(executeEndTaskid_.Value(), taskId))) {
                return true;
            }
            tryCount++;
            if (tryCount % perSchedYield == 0) {
                std::this_thread::yield();
            }
        }
    }
    return false;
}

rtError_t Stream::SyncWaitPolling(
    const uint32_t taskId, const mmTimespec& beginTime, int32_t timeout, uint32_t mode, bool* recycleConfirmed)
{
    uint16_t sqHead = static_cast<uint16_t>(MAX_UINT16_NUM);
    rtError_t error = RT_ERROR_NONE;
    constexpr uint64_t STREAM_SYNC_REPORT_INTERVAL_MS = 180ULL * 1000ULL;
    uint64_t reportTime = STREAM_SYNC_REPORT_INTERVAL_MS;
    constexpr int32_t FAST_SYNC_TIMES = 170;
    int32_t syncTimes = 0;
    const uint32_t posTail = GetTaskPosTail();
    RT_LOG(
        RT_LOG_DEBUG, "Begin sync polling, device_id=%u, stream_id=%d, task_id=%u, mode=%u, timeout=%dms.",
        device_->Id_(), streamId_, taskId, mode, timeout);
    while (true) {
        if (mode == RT_DEVICE_SCHEDULE_YIELD) {
            (void)sched_yield();
        }
        if (mode != RT_DEVICE_SCHEDULE_AUTO) {
            PauseInstruction();
        }
        COND_PROC_RETURN_ERROR_MSG_INNER(
            (IsProcessTimeout(beginTime, timeout)), RT_ERROR_STREAM_SYNC_TIMEOUT, this->SetNeedSyncFlag(true);
            , "Stream synchronize timeout, device_id=%u, stream_id=%d, timeout=%dms.", device_->Id_(), streamId_,
            timeout);
        if (GetTimeInterval(beginTime) >= reportTime) {
            reportTime += STREAM_SYNC_REPORT_INTERVAL_MS;
            RT_LOG(
                RT_LOG_EVENT,
                "report three minutes timeout! stream_id=%d, sq_id=%u, task_id=%u, sqHead=%u, flip_num=%u, "
                "pendingNum=%u.",
                Id_(), GetSqId(), taskId, sqHead, GetTaskIdFlipNum(), GetPendingNum());
            if (Runtime::Instance()->excptCallBack_ != nullptr) {
                Runtime::Instance()->excptCallBack_(RT_EXCEPTION_TASK_TIMEOUT);
            }
        }
        COND_RETURN_ERROR_MSG_INNER(
            (abortStatus_ == RT_ERROR_STREAM_ABORT), RT_ERROR_STREAM_ABORT,
            "The stream is in abort state, stream_id=%u.", streamId_);
        error = CheckContextStatus(false);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Context is abort, status=%#x, device_id=%u, stream_id=%d, task_id=%u.",
            static_cast<uint32_t>(error), device_->Id_(), streamId_, taskId);
        COND_RETURN_ERROR_MSG_INNER(
            (GetStreamStatus() != StreamStatus::NORMAL), RT_ERROR_STREAM_SYNC,
            "The stream status is ABNORMAL(%u), device_id=%u, stream_id=%d.", static_cast<uint32_t>(GetStreamStatus()),
            device_->Id_(), Id_());
        const uint16_t exeEndTaskId = GetExecuteEndTaskId();
        if (((exeEndTaskId != MAX_UINT16_NUM) && IsTaskExcuted(exeEndTaskId, taskId, recycleConfirmed)) ||
            (sqHead == posTail)) {
            return RT_ERROR_NONE;
        }
        if (!device_->GetIsDoingRecycling()) {
            device_->WakeUpRecycleThread();
        }
        uint32_t finishedId = MAX_UINT16_NUM;
        error = GetFinishedTaskIdBySqHead(sqHead, finishedId);
        COND_PROC((error != RT_ERROR_NONE), return error);
        COND_PROC((sqHead == posTail), return RT_ERROR_NONE);
        if (mode == RT_DEVICE_SCHEDULE_AUTO) {
            if ((syncTimes > FAST_SYNC_TIMES) && SynchronizeDelayTime(finishedId, taskId, recycleConfirmed)) {
                return RT_ERROR_NONE;
            }
            syncTimes = syncTimes > FAST_SYNC_TIMES ? syncTimes : syncTimes + 1;
        }
        COND_RETURN_AND_MSG_OUTER(
            IsStopped(), RT_ERROR_STREAM_STOPPED, ErrorCode::EE1018, "Synchronizing a stream",
            RtFmtMsg(
                "Stream (stream_id=%d) is stopped and has unfinished tasks (task_id=%u, sqHead=%hu, sqTail=%u). "
                "Call aclrtStreamAbort to clean up tasks and restore the stream before synchronizing it",
                Id_(), taskId, sqHead, posTail));
        COND_PROC((finishedId == MAX_UINT16_NUM), continue);
        if (IsTaskExcuted(finishedId, taskId, recycleConfirmed)) {
            return RT_ERROR_NONE;
        }
    }
}

rtError_t Stream::SynchronizeExecutedTask(
    const uint32_t taskId, const mmTimespec& beginTime, int32_t timeout, uint32_t mode, bool* recycleConfirmed)
{
    if (mode == RT_DEVICE_SCHEDULE_BLOCKING_SYNC) {
        return SynchronizeBlocking(timeout);
    } else {
        return SyncWaitPolling(taskId, beginTime, timeout, mode, recycleConfirmed);
    }
}

rtError_t Stream::WaitConcernedTaskRecycled(const uint16_t taskId, const mmTimespec& beginTime, int32_t timeout)
{
    uint32_t tryCount = 0U;
    rtError_t error = RT_ERROR_NONE;
    constexpr uint16_t perSchedYield = 1000U;
    RT_LOG(RT_LOG_DEBUG, "stream_id=%u, task_id=%u, recycleEndTaskId_=%u.", Id_(), taskId, recycleEndTaskId_.Value());
    while (true) {
        COND_RETURN_ERROR_MSG_INNER(
            (IsProcessTimeout(beginTime, timeout)), RT_ERROR_STREAM_SYNC_TIMEOUT,
            "Task reclaim timeout, device_id=%u, stream_id=%d, timeout=%dms, tryCount=%u.", device_->Id_(), streamId_,
            timeout, tryCount);
        COND_RETURN_ERROR_MSG_INNER(
            (abortStatus_ == RT_ERROR_STREAM_ABORT), RT_ERROR_STREAM_ABORT, "The stream %u is in abort state.",
            streamId_);
        error = CheckContextStatus(false);
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "context is abort, status=%#x.", static_cast<uint32_t>(error));
        if (IsTaskExcuted(recycleEndTaskId_.Value(), taskId)) {
            return RT_ERROR_NONE;
        }
        if (!device_->GetIsDoingRecycling()) {
            device_->WakeUpRecycleThread();
        }
        tryCount++;
        if (tryCount % perSchedYield == 0) {
            std::this_thread::yield();
        }
        PauseInstruction();
    }
}

rtError_t Stream::SynchronizeImpl(
    const uint32_t syncTaskId, const uint16_t concernedTaskId, int32_t timeout, uint32_t mode)
{
    const mmTimespec beginTime = mmGetTickCount();
    mode = ResolveSyncScheduleMode(mode);
    bool recycleConfirmed = false;
    rtError_t error = SynchronizeExecutedTask(syncTaskId, beginTime, timeout, mode, &recycleConfirmed);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Synchronize executed task failed, stream_id=%d, retCode=%#x.", Id_(), error);
    StreamSyncFinishReport();
    if (concernedTaskId == MAX_UINT16_NUM) {
        device_->WakeUpRecycleThread();
        RT_LOG(
            RT_LOG_INFO, "device_id=%d, stream_id=%d, task_id=%u has been completed, no concerned cqe.", device_->Id_(),
            streamId_, syncTaskId);
        return RT_ERROR_NONE;
    }
    if (!recycleConfirmed || (syncTaskId != static_cast<uint32_t>(concernedTaskId))) {
        error = WaitConcernedTaskRecycled(concernedTaskId, beginTime, timeout);
    }
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Wait for concerned task recycling failed, stream_id=%d, retCode=%#x.", Id_(),
        error);
    RT_LOG(
        RT_LOG_INFO,
        "device_id=%d, stream_id=%d, task_id=%u has been completed, concerned task_id=%u has been recycled.",
        device_->Id_(), streamId_, syncTaskId, concernedTaskId);
    return error;
}

uint32_t Stream::ResolveSyncScheduleMode(const uint32_t mode) const
{
    if ((mode == RT_DEVICE_SCHEDULE_AUTO) || (context_ == nullptr) || GetBindFlag() || !IsSeparateSendAndRecycle()) {
        RT_LOG(RT_LOG_INFO, "Stream synchronization uses AUTO mode, stream_id=%d, requested_mode=%u.", Id_(), mode);
        return RT_DEVICE_SCHEDULE_AUTO;
    }
    if ((mode == RT_DEVICE_SCHEDULE_BLOCKING_SYNC) && (GetSubscribeFlag() == StreamSubscribeFlag::SUBSCRIBE_USER)) {
        RT_LOG(
            RT_LOG_INFO, "Stream with user subscription uses AUTO mode, stream_id=%d, requested_mode=%u.", Id_(), mode);
        return RT_DEVICE_SCHEDULE_AUTO;
    }
    return mode;
}

rtError_t Stream::Synchronize(const bool isNeedWaitSyncCq, int32_t timeout, uint32_t mode)
{
    EnterStreamSync();
    ScopeGuard streamSyncGuard([this]() { ExitStreamSync(); });
    rtError_t error = RT_ERROR_NONE;
    if (device_->IsStarsPlatform()) {
        if (!IsSeparateSendAndRecycle() || GetBindFlag()) {
            error = StarsWaitForTask(lastTaskId_, isNeedWaitSyncCq, timeout);
        } else {
            if (!IsSyncFinished()) {
                error = SynchronizeImpl(lastTaskId_, latestConcernedTaskId.Value(), timeout, mode);
            }
        }
        if (context_ != nullptr) {
            context_->PopContextErrMsg();
        }
        return GetSynchronizeError(error);
    }

    if (Runtime::Instance()->GetDisableThread()) {
        error = WaitForTask(lastTaskId_, isNeedWaitSyncCq, timeout);
        return GetSynchronizeError(error);
    }
    COND_RETURN_ERROR_MSG_INNER(
        (GetFailureMode() == ABORT_ON_FAILURE), GetError(), "The stream %u is in abort state.", Id_());

    Event* event = new (std::nothrow) Event(device_, RT_EVENT_DEFAULT, Context_(), true);
    COND_RETURN_AND_MSG_OUTER(event == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, sizeof(Event), "new");
    uint32_t tryCount = 50U;

    while (tryCount > 0U) {
        error = event->Record(this);
        if (error == RT_ERROR_NONE) {
            break;
        }
        tryCount--;
    }
    ERROR_GOTO_MSG_INNER(error, ERROR_FREE, "Failed to record, retCode=%#x.", static_cast<uint32_t>(error));
    error = event->Synchronize(timeout);
    error = (error == RT_ERROR_EVENT_SYNC_TIMEOUT) ? RT_ERROR_STREAM_SYNC_TIMEOUT : error;
#ifndef CFG_DEV_PLATFORM_PC
    if (error == RT_ERROR_STREAM_SYNC_TIMEOUT) {
        RT_LOG(RT_LOG_ERROR, "Synchronize event failed, retCode=%#x.", static_cast<uint32_t>(error));
        goto ERROR_FREE;
    }
    ERROR_GOTO_MSG_INNER(error, ERROR_FREE, "Synchronize event failed, retCode=%#x.", static_cast<uint32_t>(error));
#else
    if (error != RT_ERROR_NONE) {
        goto ERROR_FREE;
    }
#endif
    TryToFreeEventIdAndDestroyEvent(&event, event->EventId_(), true);
    if (fftsMemAllocCnt != fftsMemFreeCnt) {
        RT_LOG(RT_LOG_ERROR, "fftsMemAllocCnt=%u, fftsMemFreeCnt=%u.", fftsMemAllocCnt, fftsMemFreeCnt);
    }
    error = GetError();

    return error;
ERROR_FREE:
    TryToFreeEventIdAndDestroyEvent(&event, event->EventId_(), true);
    return error;
}

void Stream::StreamSyncFinishReport() const
{
    Profiler* const profilerPtr = Runtime::Instance()->Profiler_();
    if (profilerPtr != nullptr) {
        profilerPtr->ReportStreamSynctaskFinish(RT_PROF_API_STREAM_SYNC_TASK_FINISH);
    }
}

rtError_t Stream::Query(void) const
{
    // Sending and receiving thread will update pendingNum_
    if (!Runtime::Instance()->GetDisableThread()) {
        return (pendingNum_.Value() == 0U) ? RT_ERROR_NONE : RT_ERROR_STREAM_NOT_COMPLETE;
    }
    rtError_t error;
    // Check whether the tasks are complete
    if (device_->IsStarsPlatform()) {
        const bool isPersistent = (Flags() & RT_STREAM_PERSISTENT) != 0U;
        // 非 Persistent 流先取软件 tail，避免并发提交使 tail 回绕后与旧硬件 head 相等，误判为完成。
        uint16_t tail = isPersistent ? 0U : static_cast<uint16_t>(GetTaskPosTail());
        uint16_t sqHead = 0U;
        error = device_->Driver_()->GetSqHead(device_->Id_(), device_->DevGetTsId(), this->GetSqId(), sqHead);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, RT_ERROR_STREAM_NOT_COMPLETE, "Query sq head failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        if (isPersistent) {
            error = device_->Driver_()->GetSqTail(device_->Id_(), device_->DevGetTsId(), this->GetSqId(), tail);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, RT_ERROR_STREAM_NOT_COMPLETE, "Query sq tail failed, retCode=%#x.",
                static_cast<uint32_t>(error));
        }
        if (sqHead != tail) {
            RT_LOG(RT_LOG_DEBUG, "Task not complete, stream_id=%d, sqHead=%hu, sqTail=%hu", this->Id_(), sqHead, tail);
            return RT_ERROR_STREAM_NOT_COMPLETE;
        }
    } else {
        uint32_t latestTskId = 0U;
        error = device_->QueryLatestTaskId(static_cast<uint32_t>(streamId_), latestTskId);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, RT_ERROR_STREAM_NOT_COMPLETE, "Query task id failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        if ((latestTskId == UINT32_MAX) || (latestTskId != lastTaskId_)) {
            RT_LOG(
                RT_LOG_DEBUG,
                "Task not complete or query an invalid id,"
                " stream_id=%d, latestTskId=%u, lastTaskId_=%u",
                this->Id_(), latestTskId, lastTaskId_);
            return RT_ERROR_STREAM_NOT_COMPLETE;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Stream::FreePersistentTaskID(TaskAllocator* const tskAllocator)
{
    const rtError_t error = RT_ERROR_NONE;
    NULL_PTR_RETURN_MSG(tskAllocator, RT_ERROR_TASK_ALLOCATOR);
    const std::lock_guard<std::mutex> stmLock(persistentTaskMutex_);
    while (!persistentTaskid_.empty()) {
        tskAllocator->FreeById(this, static_cast<int32_t>(persistentTaskid_.back()), true);
        persistentTaskid_.pop_back();
    }
    return error;
}

void Stream::FreePersistentTaskID(const Stream* const exeStream)
{
    if (device_ == nullptr) {
        // 1910 may desconstruct stream in another thread, so device_ here may be nullptr.
        return;
    }
    TaskFactory* const taskGenerator = device_->GetTaskFactory();
    if ((exeStream != this) && (taskGenerator != nullptr) && (taskGenerator->GetAllocator() != nullptr)) {
        const rtError_t error = this->FreePersistentTaskID(taskGenerator->GetAllocator());
        COND_LOG_ERROR(error != RT_ERROR_NONE, "After teardown FreePersistentTaskID failed, retCode=%#x.", error);
    }
}

bool Stream::NeedSaveTask(const TaskInfo* const tsk) const
{
    if (((flags_ & RT_STREAM_AICPU) != 0U) && (tsk != nullptr)) {
        const tsTaskType_t type = tsk->type;
        if ((type == TS_TASK_TYPE_ACTIVE_AICPU_STREAM) || (type == TS_TASK_TYPE_KERNEL_AICPU) ||
            (type == TS_TASK_TYPE_MODEL_END_GRAPH)) {
            const uint32_t modelId = static_cast<uint32_t>(Id_());
            const uint16_t taskId = tsk->id;
            RT_LOG(
                RT_LOG_DEBUG, "need save task data, stream_id=%d, task_id=%u, task_type=%d(%s)", modelId,
                static_cast<uint32_t>(taskId), static_cast<int32_t>(type), tsk->typeName);
            return true;
        }
    }
    return false;
}

bool Stream::NeedDelSelfStream(void) const
{
    return (((flags_ & RT_STREAM_FORBIDDEN_DEFAULT) != 0U) || ((flags_ & RT_STREAM_AICPU) != 0U));
}

uint32_t Stream::GetCbRptCqid() const
{
    uint32_t tmpCqId = 0U;
    Runtime* const rt = Runtime::Instance();
    (void)rt->GetCqIdByStreamId(device_->Id_(), streamId_, &tmpCqId);
    return tmpCqId;
}

uint32_t Stream::GetCbGrpId() const
{
    uint32_t grpId = 0U;
    Runtime* const rt = Runtime::Instance();
    (void)rt->GetGroupIdByStreamId(device_->Id_(), streamId_, &grpId);
    return grpId;
}

bool Stream::IsHostFuncCbReg() { return Runtime::Instance()->IsHostFuncCbReg(this); }

bool Stream::IsDavinciTask(const TaskInfo* const tsk) const
{
    const tsTaskType_t tskType = tsk->type;
    if ((tskType == TS_TASK_TYPE_KERNEL_AICORE) || (tskType == TS_TASK_TYPE_KERNEL_AICPU) ||
        (tskType == TS_TASK_TYPE_KERNEL_AIVEC)) {
        return true;
    }
    return false;
}

bool Stream::IsFusionKernelTask(const TaskInfo* const tsk) const
{
    return (tsk->type == TS_TASK_TYPE_FUSION_KERNEL) ? true : false;
}

// add task to taskPublicBuff_ or davinciTaskList_
rtError_t Stream::AddTaskToList(const TaskInfo* const tsk)
{
    if (isSupportASyncRecycle_ && (!IsNeedPostProc(tsk))) {
        if (isHasPcieBar_) {
            /* support O(n) -- O(1) */
            return RT_ERROR_NONE;
        }

        const std::lock_guard<std::mutex> stmLock(davinciTaskMutex_);
        COND_RETURN_WARN(
            davinciTaskHead_ == ((davinciTaskTail_ + 1U) % davinciTaskListSize_), RT_ERROR_STREAM_FULL,
            "davinci task list is full, stream_id=%d, task_id=%u, tail=%u", streamId_, tsk->id, davinciTaskTail_);
        davinciTaskList_[davinciTaskTail_ % davinciTaskListSize_] = tsk->id;
        davinciTaskTail_ = ((davinciTaskTail_ + 1U) % davinciTaskListSize_);
    } else {
        const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
        COND_RETURN_WARN(
            taskHead_ == ((taskTail_ + 1U) % taskPublicBuffSize_), RT_ERROR_STREAM_FULL,
            "task public buff full, stream_id=%d, task_id=%hu, tail=%u", streamId_, tsk->id, taskTail_);
        taskPublicBuff_[taskTail_ % taskPublicBuffSize_] = tsk->id;
        taskTail_ = ((taskTail_ + 1U) % taskPublicBuffSize_);
    }

    return RT_ERROR_NONE;
}

rtError_t Stream::AddTaskToStream(const TaskInfo* const tsk)
{
    NULL_PTR_RETURN_MSG(tsk, RT_ERROR_TASK_NULL);
    ZERO_RETURN_MSG(taskPublicBuffSize_);
    if (static_cast<bool>(tsk->bindFlag)) {
        COND_RETURN_WARN(
            taskPersistentHead_.Value() == ((taskPersistentTail_.Value() + 1U) % STREAM_TASK_BUFF_SIZE),
            RT_ERROR_STREAM_FULL, "task persistent buff full, stream_id=%d, task_id=%hu, tail=%u", streamId_, tsk->id,
            taskPersistentTail_.Value());

        const rtError_t ret = PackingTaskGroup(tsk, static_cast<uint16_t>(streamId_));
        COND_PROC_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, SetTaskGroupErrCode(ret), "pack task group failed, stream_id=%d, task_id=%hu.",
            streamId_, tsk->id);

        taskPersistentBuff_[taskPersistentTail_.Value() % STREAM_TASK_BUFF_SIZE] = tsk->id;
        taskPersistentTail_.Set((taskPersistentTail_.Value() + 1U) % STREAM_TASK_BUFF_SIZE);
        delayRecycleTaskid_.push_back(tsk->id);
        RT_LOG(
            RT_LOG_INFO,
            "persistent task, stream_id=%d, task_id=%hu, task_type=%d (%s), "
            "head=%u, tail=%u, delay recycle task num=%zu.",
            streamId_, tsk->id, static_cast<int32_t>(tsk->type), tsk->typeName, taskPersistentHead_.Value(),
            taskPersistentTail_.Value(), delayRecycleTaskid_.size());
    } else {
        const rtError_t ret = AddTaskToList(tsk);
        COND_RETURN_WITH_NOLOG((ret != RT_ERROR_NONE), ret);
    }

    SetLastTaskId(static_cast<uint32_t>(tsk->id));
    return RT_ERROR_NONE;
}

//  erase the stream which only bind model without loading anything when unbind model
void Stream::EraseCacheStream()
{
    if (delayRecycleTaskid_.empty()) {
        Profiler* const profilerPtr = Runtime::Instance()->Profiler_();
        if (profilerPtr != nullptr) {
            profilerPtr->EraseStream(this);
        }
    }
}

// insert stream when bind model
void Stream::InsertCacheStream()
{
    Profiler* const profilerPtr = Runtime::Instance()->Profiler_();
    if (profilerPtr != nullptr) {
        profilerPtr->InsertStream(this);
    }
}

const std::list<uint16_t>& Stream::GetCacheTrackTaskList() const { return cacheTrackTaskid_; }

void Stream::SetMaxTaskId(const bool isDisableThread)
{
    UNUSED(isDisableThread);
    maxTaskId_ = static_cast<uint16_t>(MAX_UINT16_NUM - 1U);
    RT_LOG(RT_LOG_DEBUG, "SetMaxTaskId, maxTaskId_=%hu", maxTaskId_);
}

rtError_t Stream::ProcFlipTask(TaskInfo*& tsk, uint16_t flipNum)
{
    rtError_t errorReason;
    TaskInfo* rtFlipTask = AllocTask(tsk, TS_TASK_TYPE_FLIP, errorReason, 1U, UpdateTaskFlag::NOT_SUPPORT_AND_SKIP);
    NULL_PTR_RETURN_MSG(rtFlipTask, errorReason);
    tsk = rtFlipTask;

    FlipTaskInit(rtFlipTask, flipNum);
    return RT_ERROR_NONE;
}

bool Stream::IsNeedSendFlipTask(uint16_t preTaskId)
{
    RT_LOG(
        RT_LOG_DEBUG,
        "IsNeedSendFlipTask, preTaskId=%hu, maxTaskId=%hu, trackProfFlag=%d, isCtrlStream_=%d, isTsSupport=%d.",
        preTaskId, GetMaxTaskId(), Runtime::Instance()->GetTrackProfFlag(), isCtrlStream_,
        device_->IsSupportTsVersionForFlipTask());
    if (preTaskId != GetMaxTaskId()) {
        return false;
    }

    if (Runtime::Instance()->GetTrackProfFlag()) {
        const bool isTsSupport = device_->IsSupportTsVersionForFlipTask();
        RT_LOG(RT_LOG_INFO, "IsNeedSendFlipTask, isCtrlStream_=%d, isTsSupport=%d.", isCtrlStream_, isTsSupport);
        if (!isCtrlStream_ && isTsSupport) {
            return true;
        }
    }

    return false;
}

void Stream::ReportDestroyFlipTask()
{
    if (!IsNeedSendFlipTask(GetMaxTaskId())) {
        return;
    }

    Profiler* profilerPtr = Runtime::Instance()->Profiler_();
    if (profilerPtr != nullptr) {
        profilerPtr->ReportDestroyFlipTask(this, device_->Id_());
    }
    return;
}

rtError_t Stream::TryDelRecordedTask(const bool isTaskBind, const uint16_t tailTaskId)
{
    ZERO_RETURN_MSG(taskPublicBuffSize_);
    const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
    if (Runtime::Instance()->GetDisableThread() && (taskHead_ != taskTail_)) {
        const uint32_t fixTaskId = taskPublicBuff_[taskHead_ % taskPublicBuffSize_];
        const uint16_t relTaskId = static_cast<uint16_t>(fixTaskId & 0xFFFFU);
        if (TASK_ID_GT(relTaskId, tailTaskId)) {
            RT_LOG(
                RT_LOG_DEBUG,
                "delTaskId is greater than tailTaskId, stream_id=%d, tailTaskId=%u, relTaskId=%u,"
                " head=%u, tail=%u",
                streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), taskHead_, taskTail_);
            return RT_ERROR_STREAM_INVALID;
        }

        taskHead_ = ((taskHead_ + 1U) % taskPublicBuffSize_);
        earlyRecycleTaskHead_ = (taskHead_ % STREAM_PUBLIC_TASK_BUFF_SIZE);
        RT_LOG(
            RT_LOG_DEBUG, "del public task from stream, stream_id=%d, tailTaskId=%u, delTaskId=%u, head=%u, tail=%u",
            streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), taskHead_, taskTail_);
        finishTaskId_ = relTaskId;
        return RT_ERROR_NONE;
    }

    uint16_t delTaskId;

    if (isTaskBind) {
        if (taskPersistentHead_.Value() == taskPersistentTail_.Value()) {
            RT_LOG(
                RT_LOG_ERROR, "Task persistent buff null, stream_id=%d, task_id=%u, head=%u, tail=%u.", streamId_,
                static_cast<uint32_t>(tailTaskId), taskPersistentHead_.Value(), taskPersistentTail_.Value());
            return RT_ERROR_STREAM_EMPTY;
        }
        delTaskId = taskPersistentBuff_[taskPersistentHead_.Value() % STREAM_TASK_BUFF_SIZE];
        taskPersistentHead_.Set((taskPersistentHead_.Value() + 1U) % STREAM_TASK_BUFF_SIZE);
        RT_LOG(
            RT_LOG_DEBUG,
            "del persistent task from stream, stream_id=%d, tailTaskId=%u, delTaskId=%hu, "
            "head=%u, tail=%u",
            streamId_, static_cast<uint32_t>(tailTaskId), delTaskId, taskPersistentHead_.Value(),
            taskPersistentTail_.Value());
    } else {
        if (taskHead_ == taskTail_) {
            RT_LOG(
                RT_LOG_DEBUG, "task public buff null, stream_id=%d, task_id=%u, head=%u, tail=%u", streamId_,
                static_cast<uint32_t>(tailTaskId), taskHead_, taskTail_);
            return RT_ERROR_STREAM_EMPTY;
        }
        delTaskId = static_cast<uint16_t>(taskPublicBuff_[taskHead_ % taskPublicBuffSize_]);
        taskHead_ = ((taskHead_ + 1U) % taskPublicBuffSize_);
        earlyRecycleTaskHead_ = (taskHead_ % STREAM_PUBLIC_TASK_BUFF_SIZE);
        RT_LOG(
            RT_LOG_DEBUG,
            "del public task from stream, stream_id=%d, tailTaskId=%u, delTaskId=%hu, "
            "head=%u, tail=%u",
            streamId_, static_cast<uint32_t>(tailTaskId), delTaskId, taskHead_, taskTail_);
    }

    finishTaskId_ = delTaskId;
    return RT_ERROR_NONE;
}

rtError_t Stream::GetPublicTaskHead(const bool isTaskBind, const uint16_t tailTaskId, uint16_t* const delTaskId)
{
    NULL_PTR_RETURN_MSG(delTaskId, RT_ERROR_TASK_NULL);
    ZERO_RETURN_MSG(taskPublicBuffSize_);
    const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
    if (Runtime::Instance()->GetDisableThread() && (taskHead_ != taskTail_)) {
        const uint32_t fixTaskId = taskPublicBuff_[taskHead_ % taskPublicBuffSize_];
        const uint16_t relTaskId = static_cast<uint16_t>(fixTaskId & 0xFFFFU);
        if (TASK_ID_GT(relTaskId, tailTaskId)) {
            RT_LOG(
                RT_LOG_DEBUG,
                "delTaskId is greater than tailTaskId, stream_id=%d, tailTaskId=%u, relTaskId=%u,"
                " head=%u, tail=%u",
                streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), taskHead_, taskTail_);
            return RT_ERROR_STREAM_INVALID;
        }
        *delTaskId = relTaskId;
        return RT_ERROR_NONE;
    }

    if (isTaskBind) {
        if (taskPersistentHead_.Value() == taskPersistentTail_.Value()) {
            RT_LOG(
                RT_LOG_ERROR, "Task persistent buff null, stream_id=%d, task_id=%u, head=%u, tail=%u.", streamId_,
                static_cast<uint32_t>(tailTaskId), taskPersistentHead_.Value(), taskPersistentTail_.Value());
            return RT_ERROR_STREAM_EMPTY;
        }
        *delTaskId = taskPersistentBuff_[taskPersistentHead_.Value() % STREAM_TASK_BUFF_SIZE];
    } else {
        if (taskHead_ == taskTail_) {
            RT_LOG(
                RT_LOG_DEBUG, "task public buff null, stream_id=%d, task_id=%u, head=%u, tail=%u", streamId_,
                static_cast<uint32_t>(tailTaskId), taskHead_, taskTail_);
            return RT_ERROR_STREAM_EMPTY;
        }
        *delTaskId = taskPublicBuff_[taskHead_ % taskPublicBuffSize_];
    }

    return RT_ERROR_NONE;
}

rtError_t Stream::TryDelDavinciRecordedTask(const uint16_t tailTaskId, uint16_t* const delTaskId)
{
    if (!Runtime::Instance()->GetDisableThread()) {
        return RT_ERROR_STREAM_EMPTY;
    }

    NULL_PTR_RETURN_MSG(delTaskId, RT_ERROR_TASK_NULL);
    if (davinciTaskListSize_ == 0U) {
        return RT_ERROR_STREAM_EMPTY;
    }

    const std::lock_guard<std::mutex> stmLock(davinciTaskMutex_);
    if (davinciTaskHead_ != davinciTaskTail_) {
        const uint32_t fixTaskId = davinciTaskList_[davinciTaskHead_ % davinciTaskListSize_];
        const uint16_t relTaskId = static_cast<uint16_t>(fixTaskId & 0xFFFFU);
        if (TASK_ID_GT(relTaskId, tailTaskId)) {
            RT_LOG(
                RT_LOG_DEBUG,
                "delTaskId is greater than tailTaskId, stream_id=%d, tailTaskId=%u, relTaskId=%u,"
                " head=%u, tail=%u",
                streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), davinciTaskHead_,
                davinciTaskTail_);
            return RT_ERROR_STREAM_INVALID;
        }

        *delTaskId = relTaskId;
        davinciTaskHead_ = ((davinciTaskHead_ + 1U) % davinciTaskListSize_);
        RT_LOG(
            RT_LOG_DEBUG, "del public task from stream, stream_id=%d, tailTaskId=%u, delTaskId=%u, head=%u, tail=%u",
            streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), davinciTaskHead_,
            davinciTaskTail_);
        finishTaskId_ = relTaskId;
        return RT_ERROR_NONE;
    } else {
        RT_LOG(
            RT_LOG_DEBUG, "davinci task list null, stream_id=%d, task_id=%u, head=%u, tail=%u", streamId_,
            static_cast<uint32_t>(tailTaskId), davinciTaskHead_, davinciTaskTail_);
        return RT_ERROR_STREAM_EMPTY;
    }
}

TIMESTAMP_EXTERN(BatchDelDavinciRecordedTask);
void Stream::BatchDelDavinciRecordedTask(const uint16_t tailTaskId, const uint32_t davinciTaskNum)
{
    if ((!Runtime::Instance()->GetDisableThread())) {
        return;
    }

    TIMESTAMP_BEGIN(BatchDelDavinciRecordedTask);
    pendingNum_.Sub(davinciTaskNum);
    finishTaskId_ = tailTaskId;
    RT_LOG(
        RT_LOG_DEBUG,
        "batch del davinci task from stream, stream_id=%d, tailTaskId=%u,"
        " finishTaskId=%u, recycleTaskNum=%u.",
        streamId_, static_cast<uint32_t>(tailTaskId), finishTaskId_, davinciTaskNum);

    TIMESTAMP_END(BatchDelDavinciRecordedTask);
    return;
}

int32_t Stream::GetRecycleTaskHeadId(const uint16_t tailTaskId, uint16_t& recycleTaskId)
{
    const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
    if (earlyRecycleTaskHead_ != taskTail_) {
        recycleTaskId = taskPublicBuff_[earlyRecycleTaskHead_ % STREAM_PUBLIC_TASK_BUFF_SIZE];
        earlyRecycleTaskHead_ = ((earlyRecycleTaskHead_ + 1U) % STREAM_PUBLIC_TASK_BUFF_SIZE);
        RT_LOG(
            RT_LOG_INFO, "get task headId from stream, stream_id=%d, tailTaskId=%u, TaskId=%u, head=%u, tail=%u",
            streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(recycleTaskId), earlyRecycleTaskHead_,
            taskTail_);
    } else {
        RT_LOG(RT_LOG_INFO, "earlyRecycleTaskHead_ value is equal to taskTail_[%u]", static_cast<uint32_t>(tailTaskId));
        return RT_ERROR_STREAM_EMPTY;
    }
    return RT_ERROR_NONE;
}

void Stream::ClearTaskCount(const bool isTaskBind)
{
    if (isTaskBind) {
        countingPersistentNum_.Set(0U);
    } else {
        countingNum_.Set(0U);
    }
}

uint8_t Stream::GetTaskRevFlag(const bool isTaskBind)
{
    if (isTaskBind) {
        if (((countingPersistentNum_.Value() + 1U) % TASK_NO_SEND_CQ_MAX) == 0U || IsPersistentTaskFull()) {
            countingPersistentNum_.Set(0U);
            RT_LOG(
                RT_LOG_INFO, "set recv cq flag when persistent task count=%u, isPersistentTaskFull=%u",
                TASK_NO_SEND_CQ_MAX, IsPersistentTaskFull());
            return TASK_NEED_SEND_CQ;
        } else {
            countingPersistentNum_.Add(1U);
            return TASK_NO_SEND_CQ;
        }
    } else {
        if (((countingNum_.Value() + 1U) % TASK_NO_SEND_CQ_MAX) == 0U) {
            countingNum_.Set(0U);
            RT_LOG(RT_LOG_INFO, "set recv cq flag when public task count=%u", TASK_NO_SEND_CQ_MAX);
            return TASK_NEED_SEND_CQ;
        } else {
            countingNum_.Add(1U);
            return TASK_NO_SEND_CQ;
        }
    }
}

void Stream::StreamLock() { streamMutex_.lock(); }

void Stream::StreamUnLock() { streamMutex_.unlock(); }

void Stream::ModelExecuteGroupLock() { modelExecuteGroupMutex_.lock(); }

void Stream::ModelExecuteGroupUnLock() { modelExecuteGroupMutex_.unlock(); }

void Stream::StreamSyncLock() { streamSyncMutex_.lock(); }

bool Stream::StreamSyncTryLock(uint64_t time) { return streamSyncMutex_.try_lock_for(std::chrono::milliseconds(time)); }

void Stream::StreamSyncUnLock() { streamSyncMutex_.unlock(); }

void Stream::StreamRecycleLock() { recycleMutex_.lock(); }

void Stream::StreamRecycleUnlock() { recycleMutex_.unlock(); }

rtError_t Stream::AcquireTimeline(uint64_t& base, uint32_t& offset)
{
    constexpr uint32_t maxTimelineNum = 512U; // 4K.

    const std::lock_guard<std::mutex> timelineLock(timelineMutex_);
    if (timelineAddr_ == nullptr) {
        Driver* const devDrv = device_->Driver_();
        constexpr uint32_t maxTimelineSize = maxTimelineNum * sizeof(uint64_t);
        Runtime* const rtInstance = Runtime::Instance();
        const rtMemType_t memType = rtInstance->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, maxTimelineSize);
        rtError_t error = devDrv->DevMemAllocWithBackupFlag(
            RtPtrToPtr<void**>(&timelineAddr_), maxTimelineSize, memType, device_->Id_(),
            DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
        COND_PROC_RETURN_ERROR(
            error != RT_ERROR_NONE, error, timelineAddr_ = nullptr, "Malloc timeline buffer failed, type=%u, error=%#x",
            static_cast<uint32_t>(memType), static_cast<uint32_t>(error));

        ScopeGuard timelineGuard([this, devDrv]() {
            (void)devDrv->DevMemFree(timelineAddr_, device_->Id_());
            timelineAddr_ = nullptr;
            timelineBase_ = 0U;
        });

        error = devDrv->MemSetSync(timelineAddr_, maxTimelineSize, 0xFFU, maxTimelineSize);
        ERROR_RETURN(
            error, "Memset timeline buffer failed, type=%u, error=%#x.", static_cast<uint32_t>(memType),
            static_cast<uint32_t>(error));

        error = devDrv->MemAddressTranslate(
            static_cast<int32_t>(device_->Id_()), RtPtrToValue(timelineAddr_), &timelineBase_);
        ERROR_RETURN(error, "Convert address to physical failed! error=%#x.", static_cast<uint32_t>(error));
        RT_LOG(RT_LOG_DEBUG, "stream_id=%d, base=%#" PRIx64 "", streamId_, timelineBase_);
        timelineGuard.ReleaseGuard();
    }

    for (uint32_t i = 0U; i < maxTimelineNum; ++i) {
        if (timelineOffset_.count(i) == 0U) {
            base = timelineBase_;
            offset = i;
            (void)timelineOffset_.insert(i);
            RT_LOG(
                RT_LOG_DEBUG, "Acquire Timeline, stream_id=%d, base=%#" PRIx64 ", offset=%u", streamId_, base, offset);
            return RT_ERROR_NONE;
        }
    }

    RT_LOG(RT_LOG_INFO, "Too much timeline in use, max count=%u", maxTimelineNum);
    return RT_ERROR_DEVICE_LIMIT;
}

rtError_t Stream::ReleaseTimeline(const uint64_t base, const uint32_t offset)
{
    RT_LOG(RT_LOG_DEBUG, "Release Timeline, stream_id=%d, base=%#" PRIx64 ", offset=%u.", streamId_, base, offset);
    const std::lock_guard<std::mutex> timelineLock(timelineMutex_);
    if (base != timelineBase_) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Release timeline failed, base=%#" PRIx64 " is invalid, valid value=%#" PRIx64, base,
            timelineBase_);
        return RT_ERROR_INVALID_VALUE;
    }

    const auto it = timelineOffset_.find(offset);
    if (it == timelineOffset_.end()) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Timeline offset=%u is invalid", offset);
        return RT_ERROR_INVALID_VALUE;
    }

    (void)timelineOffset_.erase(it);
    return RT_ERROR_NONE;
}

uint64_t Stream::GetTimelineValue(const uint64_t base, const uint32_t offset)
{
    uint64_t val = 0U;
    if (base != timelineBase_) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Get timeline failed, base=%#" PRIx64 " is invalid, valid value=%#" PRIx64, base,
            timelineBase_);
        return val;
    }

    const std::lock_guard<std::mutex> timelineLock(timelineMutex_);
    const auto it = timelineOffset_.find(offset);
    if (it == timelineOffset_.end()) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Timeline offset=%u invalid", offset);
        return val;
    }

    Driver* const dev = device_->Driver_();
    const rtError_t error =
        dev->MemCopySync(&val, sizeof(uint64_t), timelineAddr_ + offset, sizeof(uint64_t), RT_MEMCPY_DEVICE_TO_HOST);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Copy Timeline failed, error=%#x", static_cast<uint32_t>(error));
        return val;
    }

    RT_LOG(
        RT_LOG_DEBUG, "Timeline stream_id=%u, base=%#" PRIx64 ", offset=%u, value=%#" PRIx64, streamId_, base, offset,
        val);
    return val;
}

void Stream::SetStreamMark(const TaskInfo* const tsk)
{
    if (IsTaskSink()) {
        return;
    }

    // Record half event record.
    StreamLock();
    const ScopeGuard stmUnlock([this]() { StreamUnLock(); });
    if (tsk->type == TS_TASK_TYPE_EVENT_RECORD) {
        lastEventId_ = tsk->id;
    }
}

bool Stream::IsTaskLimited(const TaskInfo* const tsk)
{
    UNUSED(tsk);
    if (IsTaskSink()) {
        // for 1910 check all stream tasks, others check current stream tasks.
        return (pendingNum_.Value() > RT_MAX_TASK_NUM);
    }

    uint32_t pendingMaxValue = taskPublicBuffSize_ - 1U;
    if ((device_->GetTschVersion() < TS_VERSION_SUPPORT_STREAM_TASK_FULL) ||
        ((device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_STREAM_PENGING_HALF_DEEPTH)) &&
         (GetFailureMode() != ABORT_ON_FAILURE))) {
        pendingMaxValue = RT_HALF_TASK_NUM;
    }
    if (pendingNum_.Value() < pendingMaxValue) {
        return false;
    }

    RT_LOG(RT_LOG_DEBUG, "Sending task is limited, stream_id=%d, pendingNum=%u", streamId_, pendingNum_.Value());

    return true; // Event not happen, need wait.
}

rtError_t Stream::ProcRecordTask(TaskInfo*& tsk)
{
    StreamLock();
    const ScopeGuard stmUnlock([this]() { StreamUnLock(); });
    rtError_t error = RT_ERROR_NONE;
    rtError_t errorReason;
    if (lastHalfRecord_ == nullptr) {
        lastHalfRecord_ = new (std::nothrow) Event(device_, RT_EVENT_STREAM_MARK, Context_(), true);
        COND_RETURN_AND_MSG_OUTER(
            lastHalfRecord_ == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, sizeof(Event), "new");
        error = lastHalfRecord_->GenEventId();
        COND_PROC_RETURN_ERROR(error != RT_ERROR_NONE, error, DELETE_O(lastHalfRecord_), "Alloc event id failed.");
    }

    TaskInfo* eventRecordTsk =
        AllocTask(tsk, TS_TASK_TYPE_EVENT_RECORD, errorReason, 1U, UpdateTaskFlag::NOT_SUPPORT_AND_SKIP);
    COND_PROC_RETURN_ERROR(eventRecordTsk == nullptr, errorReason, DELETE_O(lastHalfRecord_), "Alloc task failed.");
    tsk = eventRecordTsk;

    error = EventRecordTaskInit(eventRecordTsk, lastHalfRecord_, true, lastHalfRecord_->EventId_());
    ERROR_GOTO_MSG_INNER(error, ERROR_TASK, "Failed to init event record task.");

    return RT_ERROR_NONE;

ERROR_TASK:
    if (lastHalfRecord_ != nullptr) {
        lastHalfRecord_->DeleteRecordResetFromMap(tsk);
        lastHalfRecord_->EventIdCountSub(lastHalfRecord_->EventId_());
    }
    (void)device_->GetTaskFactory()->Recycle(eventRecordTsk);
    RT_LOG(RT_LOG_ERROR, "Stream setup failed, stream_id=%d", streamId_);
    return error;
}

bool Stream::IsWaitFinish(const uint32_t finishedTaskId, const uint32_t submittedTaskId)
{
    return (finishedTaskId != UINT16_MAX) && TASK_ID_GEQ(finishedTaskId, submittedTaskId);
}

rtError_t Stream::WaitTask(bool const isReclaim, const uint32_t taskId, const int32_t timeout)
{
    if (IsSeparateSendAndRecycle()) {
        return SynchronizeImpl(taskId, static_cast<uint16_t>(taskId), timeout);
    }
    rtError_t error = RT_ERROR_NONE;
    uint32_t currId = UINT16_MAX;
    mmTimespec beginTimeSpec;
    mmTimespec endTimeSpec;
    uint64_t beginCnt;
    uint64_t endCnt;
    uint64_t count;
    const uint32_t deviceId = device_->Id_();

    RT_LOG(
        RT_LOG_INFO, "Begin wait task, device_id=%u, stream_id=%d, task_id=%u, finish_task_id=%u, last_task_id=%u",
        deviceId, streamId_, taskId, finishTaskId_, lastTaskId_);

    beginTimeSpec = mmGetTickCount();
    beginCnt = static_cast<uint64_t>(beginTimeSpec.tv_sec) * RT_MS_PER_S +
               static_cast<uint64_t>(beginTimeSpec.tv_nsec) / RT_MS_TO_NS;
    int32_t remainTime = timeout;
    while (streamStopSyncFlag_) {
        if (isReclaim) {
            StreamSyncLock();
            this->SetSyncRemainTime(remainTime);
            if (device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
                error = TaskReclaimByStream(this, false);
                currId = static_cast<uint32_t>(GetRecycleEndTaskId());
            } else {
                error = device_->TaskReclaim(static_cast<uint32_t>(streamId_), false, currId);
            }
            this->SetSyncRemainTime(-1);
            StreamSyncUnLock();
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "Failed to reclaim the task, retCode=%#x.",
                static_cast<uint32_t>(error));
        } else {
            error = GetLastFinishTaskId(taskId, currId, timeout);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "Get finish TaskId failed, retCode=%#x.", static_cast<uint32_t>(error));
        }

        if (IsWaitFinish(currId, taskId)) { // Event occurred.
            RT_LOG(
                RT_LOG_DEBUG, "Wait finish, device_id=%u, stream_id=%d, task_id=%u, current_id=%u", deviceId, streamId_,
                taskId, currId);
            return RT_ERROR_NONE;
        }
        if (abortStatus_ == RT_ERROR_STREAM_ABORT) {
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "The stream %u is in abort state.", streamId_);
            return RT_ERROR_STREAM_ABORT;
        }
        error = CheckContextStatus();
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "context is abort, status=%#x.", static_cast<int32_t>(error));

        if ((currId != UINT32_MAX) && TASK_ID_LT(TASK_ID_ADD(currId, RT_SYNC_SLEEP_INTERVAL), taskId)) {
            (void)mmSleep(1U);
        }

        if (timeout > 0) {
            endTimeSpec = mmGetTickCount();
            endCnt = static_cast<uint64_t>(endTimeSpec.tv_sec) * 1000UL +
                     static_cast<uint64_t>(endTimeSpec.tv_nsec) / RT_MS_TO_NS;
            count = endCnt > beginCnt ? (endCnt - beginCnt) : 0;
            if (count >= static_cast<uint64_t>(timeout)) {
                RT_LOG_INNER_MSG(
                    RT_LOG_ERROR,
                    "Stream synchronize timeout, device_id=%u, stream_id=%d, time=%" PRIu64 "ms, timeout=%dms.",
                    deviceId, streamId_, count, timeout);
                return RT_ERROR_STREAM_SYNC_TIMEOUT;
            }
            remainTime = (timeout - static_cast<int32_t>(count));
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Stream::QueryWaitTask(bool& isWaitFlag, const uint32_t taskId)
{
    isWaitFlag = false;
    uint32_t currId = 0U;
    rtError_t error = RT_ERROR_NONE;

    RT_LOG(
        RT_LOG_DEBUG, "Begin query wait task, stream_id=%d, task_id=%u, finish_task_id=%u, last_task_id=%u", streamId_,
        taskId, finishTaskId_, lastTaskId_);

    if (device_->IsStarsPlatform()) {
        error = GetLastTaskIdFromRtsq(currId);
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_DEBUG, "GetLastTaskIdFromRtsq fail, error=%d", error);
            return RT_ERROR_NONE;
        }
    } else {
        error = device_->QueryLatestTaskId(static_cast<uint32_t>(streamId_), currId);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Query Task status failed, retCode=%#x.", static_cast<uint32_t>(error));
        if (currId == UINT32_MAX) {
            isWaitFlag = false;
            return RT_ERROR_NONE;
        }
    }

    if ((currId != UINT32_MAX) && TASK_ID_GEQ(currId, taskId)) {
        RT_LOG(RT_LOG_DEBUG, "Wait finish, stream_id=%d, task_id=%u, current_id=%u", streamId_, taskId, currId);
        isWaitFlag = true;
    }

    return RT_ERROR_NONE;
}

rtError_t Stream::GetLastTaskIdFromCqShm(uint32_t& lastTaskId)
{
    RT_LOG(
        RT_LOG_DEBUG, "Begin query task, stream_id=%d, finish_task_id=%u, last_task_id=%u", streamId_, finishTaskId_,
        lastTaskId_);
    if (device_ != nullptr) {
        const rtError_t error = device_->QueryLatestTaskId(static_cast<uint32_t>(streamId_), lastTaskId);
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "Query Task status failed.");
    }
    return RT_ERROR_NONE;
}

uint32_t Stream::GetMaxTryCount() const
{
    if (static_cast<rtRunMode>(device_->Driver_()->GetRunMode()) == RT_RUN_MODE_OFFLINE) {
        return RT_QUERY_TIMES_THRESHOLD;
    }

    if (streamFastSync_) {
        if (isModelExcel || isModelComplete || IsModelStream()) {
            return RT_QUERY_TIMES_THRESHOLD_20;
        }
        return RT_QUERY_TIMES_THRESHOLD_DC;
    }

    if (device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_STREAM_POLLING_TASK_POSITION_PREFER) &&
        IsSteamNeedFastCq()) {
        return RT_QUERY_TIMES_THRESHOLD_CLOUD_FAST;
    }

    return RT_QUERY_TIMES_THRESHOLD;
}

bool Stream::IsSyncFinished()
{
    if (unlikely(GetBindFlag() || !Runtime::Instance()->GetDisableThread())) {
        return false;
    }
    if (IsSeparateSendAndRecycle()) {
        return IsTaskExcuted(executeEndTaskid_.Value(), lastTaskId_) &&
               (latestConcernedTaskId.Value() == MAX_UINT16_NUM);
    } else {
        return GetPendingNum() == 0U;
    }
}

rtError_t Stream::WaitForTask(const uint32_t taskId, const bool isNeedWaitSyncCq, int32_t timeout)
{
    const uint32_t deviceId = device_->Id_();
    const uint32_t tsId = device_->DevGetTsId();
    uint32_t logicCqId = 0U;
    uint32_t tryCount = 0U;
    constexpr uint16_t perSchedYield = 1000U;
    rtError_t error = RT_ERROR_NONE;
    uint32_t currentId = 0U;

    RT_LOG(
        RT_LOG_DEBUG,
        "Begin wait for task, device_id=%u, ts_id=%u, stream_id=%d, task_id=%u, finish_task_id=%u, "
        "last_task_id=%u, timeout=%dms",
        deviceId, tsId, streamId_, taskId, finishTaskId_, lastTaskId_, timeout);

    const uint32_t maxTryCount = GetMaxTryCount();

    const mmTimespec beginTimeSpec = mmGetTickCount();
    while (!isNeedWaitSyncCq) {
        StreamSyncLock();
#if !(defined(__arm__))
        SetStreamAsyncRecycleFlag(true);
        error = device_->TaskReclaim(static_cast<uint32_t>(streamId_), false, currentId);
        SetStreamAsyncRecycleFlag(false);
#else
        error = device_->TaskReclaim(static_cast<uint32_t>(streamId_), false, currentId);
#endif
        StreamSyncUnLock();
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Query Task status failed, device_id=%u, ts_id=%u, stream_id=%d, retCode=%#x", deviceId,
                tsId, streamId_, error);
            return error;
        }

        // Event occurred.
        if ((currentId != UINT32_MAX) && TASK_ID_GEQ(currentId, taskId)) {
            StreamSyncFinishReport();
            RT_LOG(
                RT_LOG_DEBUG,
                "Wait finish, device_id=%u, ts_id=%u, stream_id=%d, task_id=%u, current_id=%u, "
                "tryCount=%u",
                deviceId, tsId, streamId_, taskId, currentId, tryCount);
            return RT_ERROR_NONE;
        }

        if (tryCount >= maxTryCount) {
            if (timeout > 0) {
                const uint64_t count = GetTimeInterval(beginTimeSpec);
                COND_RETURN_ERROR_MSG_INNER(
                    (count >= static_cast<uint64_t>(timeout)), RT_ERROR_STREAM_SYNC_TIMEOUT,
                    "Stream synchronize timeout, device_id=%u, stream_id=%d, time=%" PRIu64
                    "ms, timeout=%dms, tryCount=%u.",
                    deviceId, streamId_, count, timeout, tryCount);
                timeout = (timeout - static_cast<int32_t>(count));
            }
            break;
        }
        error = CheckContextStatus(false);
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "context is abort, status=%#x.", static_cast<int32_t>(error));

        if ((currentId != UINT32_MAX) && TASK_ID_LT(TASK_ID_ADD(currentId, RT_SYNC_SLEEP_INTERVAL), taskId)) {
            (void)mmSleep(1U);
        }

        tryCount++;

        if ((tryCount % perSchedYield) == 0) {
            if (timeout > 0) {
                uint64_t count = GetTimeInterval(beginTimeSpec);
                COND_RETURN_ERROR_MSG_INNER(
                    (count >= static_cast<uint64_t>(timeout)), RT_ERROR_STREAM_SYNC_TIMEOUT,
                    "Stream synchronize timeout, device_id=%u, stream_id=%d, time=%" PRIu64 "ms, timeout=%dms, "
                    "tryCount=%u, RunningState=%s.",
                    deviceId, streamId_, count, timeout, tryCount,
                    DevRunningStateToString(device_->GetDevRunningState()).c_str());
            }
            (void)sched_yield();
        }
    }

    error = EschedManage(false);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    TaskInfo submitTask = {};
    TaskInfo* tsk = &submitTask;
    error = ProcRecordTask(tsk);
    ERROR_RETURN(error, "Failed to submit create record task, stream_id=%d.", streamId_);

    // get logic cq
    bool isFastCq = false;

    StreamSqCqManage* const stmSqCqManage = const_cast<StreamSqCqManage*>(device_->GetStreamSqCqManage());
    COND_RETURN_ERROR(stmSqCqManage == nullptr, RT_ERROR_INVALID_VALUE, "Failed to get SqCqManager.");
    error = stmSqCqManage->AllocLogicCq(static_cast<uint32_t>(streamId_), IsSteamNeedFastCq(), logicCqId, isFastCq);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "alloc logic cq failed.");

    EventRecordTaskInfo* const eventRecordTsk = &(tsk->u.eventRecordTaskInfo);
    eventRecordTsk->waitCqflag = true;
    eventRecordTsk->waitCqId = static_cast<uint16_t>(logicCqId);
    eventRecordTsk->timeout = timeout;
    tsk->isNeedStreamSync = true;

    error = device_->SubmitTask(tsk, nullptr, timeout);
    if (error != RT_ERROR_NONE) {
        eventRecordTsk->event->DeleteRecordResetFromMap(tsk);
        eventRecordTsk->event->EventIdCountSub(eventRecordTsk->eventid);
    }

    if (error == RT_ERROR_STREAM_SYNC_TIMEOUT) {
        return error;
    }
    COND_PROC_RETURN_ERROR(
        error != RT_ERROR_NONE, error, (void)device_->GetTaskFactory()->Recycle(tsk),
        "Failed to submit EventRecordTask.");

    error = stmSqCqManage->FreeLogicCqByThread(static_cast<uint32_t>(streamId_));
    COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Failed to free logical cq.");

    return error;
}

void Stream::ReportErrorMessage(const uint32_t errCode, const std::string& errMsg)
{
    const std::lock_guard<std::mutex> errLock(errorMsgLock_);
    if (errorMsg_.size() < ERROR_MESSAGE_MAX_SIZE) {
        errorMsg_.emplace_back(std::make_pair(errCode, errMsg));
    }
}

void Stream::ClearErrorMessage()
{
    const std::lock_guard<std::mutex> errLock(errorMsgLock_);
    errorMsg_.clear();
}

/* Alloc SVM to save stream executed times, which is used in RDMA c-core SQE to calculate PI */
rtError_t Stream::AllocExecutedTimesSvm()
{
    rtError_t error = RT_ERROR_NONE;
    if (IsSoftwareSqEnable() && device_->CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING)) {
        isPoolMemForExecutedTimesSvm_ = true;
        return error;
    }

    if (Runtime::Instance()->ChipIsHaveStars()) {
        Runtime* const rtInstance = Runtime::Instance();
        const rtMemType_t memType = rtInstance->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, sizeof(uint16_t));

        error = device_->Driver_()->DevMemAllocWithBackupFlag(
            RtPtrToPtr<void**>(&executedTimesSvm_), sizeof(uint16_t), memType, device_->Id_(),
            DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE) || (executedTimesSvm_ == nullptr), error, "Failed to Allocate SVM, retCode=%#x.",
            error);
        RT_LOG(RT_LOG_INFO, "stream_id=%d.", streamId_);

        error = device_->Driver_()->MemSetSync(executedTimesSvm_, sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "MemSetSync stream executed times SVM failed, retCode=%#x.",
            static_cast<uint32_t>(error));
    }
    return error;
}

uint16_t* Stream::GetExecutedTimesSvm()
{
    if (!isPoolMemForExecutedTimesSvm_) {
        return executedTimesSvm_;
    }

    void* const baseAddr = device_->GetSqExecTimesSvmBaseAddr_();
    if (baseAddr == nullptr || sqId_ >= (RT_SQ_EXEC_TIMES_SVM_4K / sizeof(uint16_t))) {
        return nullptr;
    }

    return RtPtrToPtr<uint16_t*>(baseAddr) + sqId_;
}

rtError_t Stream::FreeExecutedTimesSvm()
{
    if (isPoolMemForExecutedTimesSvm_) {
        uint16_t* const execTimesSvm = GetExecutedTimesSvm();
        if (execTimesSvm == nullptr) {
            return RT_ERROR_NONE;
        }

        const rtError_t error = device_->Driver_()->MemSetSync(execTimesSvm, sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "MemSetSync stream executed times SVM failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        return RT_ERROR_NONE;
    }

    if (executedTimesSvm_ == nullptr) {
        return RT_ERROR_NONE;
    }

    if (!Runtime::Instance()->ChipIsHaveStars()) {
        return RT_ERROR_NONE;
    }

    const rtError_t error = device_->Driver_()->DevMemFree(executedTimesSvm_, device_->Id_());
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Free executedTimes SVM failed, mem free failed, retCode=%#x.", error);
    executedTimesSvm_ = nullptr;
    return RT_ERROR_NONE;
}

rtError_t Stream::SetSqRegVirtualAddrToDevice(uint64_t sqRegVirtualAddr) const
{
    rtError_t error = RT_ERROR_NONE;
    if ((device_->GetSqVirtualArrBaseAddr_() != nullptr) && (sqRegVirtualAddr != 0ULL)) {
        uint64_t* deviceMemForVirAddr = static_cast<uint64_t*>(device_->GetSqVirtualArrBaseAddr_()) + sqId_;
        error = device_->Driver_()->MemCopySync(
            static_cast<void*>(deviceMemForVirAddr), sizeof(uint64_t), static_cast<void*>(&sqRegVirtualAddr),
            sizeof(uint64_t), RT_MEMCPY_HOST_TO_DEVICE);
    }
    return error;
}

bool Stream::IsPersistentTaskFull()
{
    const std::lock_guard<std::mutex> stmLock(persistentTaskMutex_);
    return (persistentTaskid_.size() >= device_->GetDevProperties().maxPersistTaskNum);
}

void Stream::InsertPendingList(uint32_t hostTaskType, HostTaskBase* base)
{
    const std::lock_guard<std::mutex> hostTaskLock(hostTaskMutex_);
    hostTaskPendingList_[hostTaskType].push_back(base);
}

rtError_t Stream::ExecPendingList(uint32_t hostTaskType)
{
    const std::lock_guard<std::mutex> hostTaskLock(hostTaskMutex_);
    rtError_t retCode = RT_ERROR_NONE;
    rtError_t errorCode = RT_ERROR_NONE;

    for (auto iter = hostTaskPendingList_[hostTaskType].begin(); iter != hostTaskPendingList_[hostTaskType].end();
         iter++) {
        retCode = (*iter)->WaitFinish();
        if (retCode != RT_ERROR_NONE) {
            errorCode = retCode;
            RT_LOG(
                RT_LOG_ERROR, "ExecPendingList result failed, hostTaskType=HOST_TASK_TYPE_MEMCPY(%u), retCode=%#x.",
                hostTaskType, errorCode);
        }
        DELETE_O(*iter);
    }
    (void)hostTaskPendingList_.erase(hostTaskType);
    return errorCode;
}

bool Stream::IsPendingListEmpty(uint32_t hostTaskType)
{
    const std::lock_guard<std::mutex> hostTaskLock(hostTaskMutex_);
    const auto iter = hostTaskPendingList_.find(hostTaskType);
    if (iter != hostTaskPendingList_.end()) {
        return (iter->second).empty();
    }
    return true;
}

void Stream::StarsShowStmDfxInfo(void)
{
    uint16_t sqHead = 0U;
    uint16_t sqTail = 0U;
    const uint32_t sqId = GetSqId();
    const uint32_t tsId = device_->DevGetTsId();
    rtError_t error;

    error = device_->Driver_()->GetSqHead(device_->Id_(), tsId, sqId, sqHead);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Query sq head, device_id=%u, stream_id=%d, retCode=%#x", device_->Id_(), Id_(),
            static_cast<uint32_t>(error));
        return;
    }

    error = device_->Driver_()->GetSqTail(device_->Id_(), tsId, sqId, sqTail);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Query sq tail failed, device_id=%u, stream_id=%d, retCode=%#x", device_->Id_(), Id_(),
            static_cast<uint32_t>(error));
        return;
    }

    RT_LOG(
        RT_LOG_EVENT, "Current sq head and tail info, device_id=%u, stream_id=%d, sqHead=%hu, sqTail=%hu",
        device_->Id_(), Id_(), sqHead, sqTail);

    uint32_t headTaskId = UINT16_MAX;
    error = GetTaskIdByPos(sqHead, headTaskId);
    if (error == RT_ERROR_NONE) {
        TaskInfo* const workTask = device_->GetTaskFactory()->GetTask(Id_(), static_cast<uint16_t>(headTaskId));
        if (workTask != nullptr) {
            RT_LOG(
                RT_LOG_EVENT,
                "Current work task info, device_id=%u, stream_id=%d, task_id=%u, task_type=%u, "
                "sqHead=%hu, sqTail=%hu",
                device_->Id_(), Id_(), workTask->id, workTask->type, sqHead, sqTail);
        }
    } else {
        RT_LOG(
            RT_LOG_ERROR, "Get task failed, device_id=%u, stream_id=%d, sqHead=%hu, sqTail=%hu, retCode=%#x",
            device_->Id_(), Id_(), sqHead, sqTail, static_cast<uint32_t>(error));
    }

    RT_LOG(
        RT_LOG_EVENT,
        "Stream res info, finishTaskId=%u, lastTaskId=%u, pendingNum=%u, "
        "davinciTaskHead=%u, davinciTaskTail=%u, taskHead=%u, taskTail=%u, taskPosHead=%u, taskPosTail=%u,",
        finishTaskId_, lastTaskId_, pendingNum_.Value(), davinciTaskHead_, davinciTaskTail_, taskHead_, taskTail_,
        taskPosHead_.Value(), taskPosTail_.Value());
    const uint32_t rtsqDepth =
        (((flags_ & RT_STREAM_HUGE) != 0U) && (device_->GetDevProperties().maxTaskNumPerHugeStream != 0)) ?
            device_->GetDevProperties().maxTaskNumPerHugeStream :
            GetSqDepth();

    const uint32_t headStart = (taskPosHead_.Value() + rtsqDepth - 5U) % rtsqDepth;
    const uint32_t tailStart = (taskPosTail_.Value() + rtsqDepth - 5U) % rtsqDepth;
    uint32_t headIndex[SHOW_DFX_INFO_TASK_NUM] = {0};
    uint32_t tailIndex[SHOW_DFX_INFO_TASK_NUM] = {0};

    for (uint32_t i = 0; i <= 5U; i++) {
        headIndex[i] = (headStart + i) % rtsqDepth;
    }
    RT_LOG(
        RT_LOG_EVENT, "Task pos info for head, pos:taskId %u:%hu, %u:%hu, %u:%hu, %u:%hu, %u:%hu, %u:%hu",
        headIndex[0U], posToTaskIdMap_[headIndex[0U]], headIndex[1U], posToTaskIdMap_[headIndex[1U]], headIndex[2U],
        posToTaskIdMap_[headIndex[2U]], headIndex[3U], posToTaskIdMap_[headIndex[3U]], headIndex[4U],
        posToTaskIdMap_[headIndex[4U]], headIndex[5U], posToTaskIdMap_[headIndex[5U]]);

    for (uint32_t i = 0; i <= 5U; i++) {
        tailIndex[i] = (tailStart + i) % rtsqDepth;
    }
    RT_LOG(
        RT_LOG_EVENT, "Task pos info for tail, pos:taskId %u:%hu, %u:%hu, %u:%hu, %u:%hu, %u:%hu, %u:%hu",
        tailIndex[0U], posToTaskIdMap_[tailIndex[0U]], tailIndex[1U], posToTaskIdMap_[tailIndex[1U]], tailIndex[2U],
        posToTaskIdMap_[tailIndex[2U]], tailIndex[3U], posToTaskIdMap_[tailIndex[3U]], tailIndex[4U],
        posToTaskIdMap_[tailIndex[4U]], tailIndex[5U], posToTaskIdMap_[tailIndex[5U]]);

    if (taskResMang_ != nullptr) {
        taskResMang_->ShowDfxInfo();
    }
}

void Stream::DcShowStmDfxInfo(void)
{
    // get current task id
    uint32_t headTaskId = UINT16_MAX;
    const rtError_t error = GetLastTaskIdFromCqShm(headTaskId);
    if (error == RT_ERROR_NONE) {
        TaskInfo* const workTask = device_->GetTaskFactory()->GetTask(Id_(), static_cast<uint16_t>(headTaskId));
        if (workTask != nullptr) {
            RT_LOG(
                RT_LOG_EVENT, "Current work task info, device_id=%u, stream_id=%d, task_id=%u, task_type=%u",
                device_->Id_(), Id_(), workTask->id, workTask->type);
        }
    } else {
        RT_LOG(
            RT_LOG_ERROR, "Get task failed, device_id=%u, stream_id=%d, retCode=%#x", device_->Id_(), Id_(),
            static_cast<uint32_t>(error));
    }
    const uint32_t streamShmTaskId = device_->GetTaskIdFromStreamShmTaskId(static_cast<uint32_t>(streamId_));
    RT_LOG(
        RT_LOG_EVENT,
        "Stream res info, finishTaskId=%u, lastTaskId=%u, pendingNum=%u, davinciTaskHead=%u, "
        "davinciTaskTail=%u, taskHead=%u, taskTail=%u, headTaskId=%u, streamShmTaskId=%u",
        finishTaskId_, lastTaskId_, pendingNum_.Value(), davinciTaskHead_, davinciTaskTail_, taskHead_, taskTail_,
        headTaskId, streamShmTaskId);

    if ((taskPublicBuff_ != nullptr) && taskPublicBuffSize_ > 0) {
        uint32_t taskPublicHeadIndex[SHOW_DFX_INFO_TASK_NUM] = {0};
        uint32_t taskPublicTailIndex[SHOW_DFX_INFO_TASK_NUM] = {0};
        const uint32_t taskPublicHeadStart = (taskHead_ + taskPublicBuffSize_ - 5U) % taskPublicBuffSize_;
        const uint32_t taskPublicTailStart = (taskTail_ + taskPublicBuffSize_ - 5U) % taskPublicBuffSize_;

        for (uint32_t i = 0; i <= 5U; i++) {
            taskPublicHeadIndex[i] = (taskPublicHeadStart + i) % taskPublicBuffSize_;
            taskPublicTailIndex[i] = (taskPublicTailStart + i) % taskPublicBuffSize_;
        }
        // taskPublicBuffer_ : 保存非davinci类型的task，回收时在主线程回收
        RT_LOG(
            RT_LOG_EVENT, "Task pos info for task public head, pos:taskId %u:%u, %u:%u, %u:%u, %u:%u, %u:%u, %u:%u",
            taskPublicHeadIndex[0U], taskPublicBuff_[taskPublicHeadIndex[0U]], taskPublicHeadIndex[1U],
            taskPublicBuff_[taskPublicHeadIndex[1U]], taskPublicHeadIndex[2U], taskPublicBuff_[taskPublicHeadIndex[2U]],
            taskPublicHeadIndex[3U], taskPublicBuff_[taskPublicHeadIndex[3U]], taskPublicHeadIndex[4U],
            taskPublicBuff_[taskPublicHeadIndex[4U]], taskPublicHeadIndex[5U],
            taskPublicBuff_[taskPublicHeadIndex[5U]]);

        RT_LOG(
            RT_LOG_EVENT, "Task pos info for task public tail, pos:taskId %u:%u, %u:%u, %u:%u, %u:%u, %u:%u, %u:%u",
            taskPublicTailIndex[0U], taskPublicBuff_[taskPublicTailIndex[0U]], taskPublicTailIndex[1U],
            taskPublicBuff_[taskPublicTailIndex[1U]], taskPublicTailIndex[2U], taskPublicBuff_[taskPublicTailIndex[2U]],
            taskPublicTailIndex[3U], taskPublicBuff_[taskPublicTailIndex[3U]], taskPublicTailIndex[4U],
            taskPublicBuff_[taskPublicTailIndex[4U]], taskPublicTailIndex[5U],
            taskPublicBuff_[taskPublicTailIndex[5U]]);
    }
    if ((davinciTaskList_ != nullptr) && (davinciTaskListSize_ > 0)) {
        uint32_t davinciTaskHeadIndex[SHOW_DFX_INFO_TASK_NUM] = {0};
        uint32_t davinciTaskTailIndex[SHOW_DFX_INFO_TASK_NUM] = {0};
        const uint32_t davinciTaskHeadStart = (davinciTaskHead_ + davinciTaskListSize_ - 5U) % davinciTaskListSize_;
        const uint32_t davinciTaskTailStart = (davinciTaskTail_ + davinciTaskListSize_ - 5U) % davinciTaskListSize_;
        for (uint32_t i = 0; i <= 5U; i++) {
            davinciTaskHeadIndex[i] = (davinciTaskHeadStart + i) % davinciTaskListSize_;
            davinciTaskTailIndex[i] = (davinciTaskTailStart + i) % davinciTaskListSize_;
        }
        // davinciTaskList_ : 保存davinci类型的task，回收时在回收线程回收
        RT_LOG(
            RT_LOG_EVENT, "Task pos info for davinci task head, pos:taskId %u:%u, %u:%u, %u:%u, %u:%u, %u:%u, %u:%u",
            davinciTaskHeadIndex[0U], davinciTaskList_[davinciTaskHeadIndex[0U]], davinciTaskHeadIndex[1U],
            davinciTaskList_[davinciTaskHeadIndex[1U]], davinciTaskHeadIndex[2U],
            davinciTaskList_[davinciTaskHeadIndex[2U]], davinciTaskHeadIndex[3U],
            davinciTaskList_[davinciTaskHeadIndex[3U]], davinciTaskHeadIndex[4U],
            davinciTaskList_[davinciTaskHeadIndex[4U]], davinciTaskHeadIndex[5U],
            davinciTaskList_[davinciTaskHeadIndex[5U]]);

        RT_LOG(
            RT_LOG_EVENT, "Task pos info for davinci task tail, pos:taskId %u:%u, %u:%u, %u:%u, %u:%u, %u:%u, %u:%u",
            davinciTaskTailIndex[0U], davinciTaskList_[davinciTaskTailIndex[0U]], davinciTaskTailIndex[1U],
            davinciTaskList_[davinciTaskTailIndex[1U]], davinciTaskTailIndex[2U],
            davinciTaskList_[davinciTaskTailIndex[2U]], davinciTaskTailIndex[3U],
            davinciTaskList_[davinciTaskTailIndex[3U]], davinciTaskTailIndex[4U],
            davinciTaskList_[davinciTaskTailIndex[4U]], davinciTaskTailIndex[5U],
            davinciTaskList_[davinciTaskTailIndex[5U]]);
    }
    if (taskResMang_ != nullptr) {
        taskResMang_->ShowDfxInfo();
    }
}

void Stream::ShowStmDfxInfo(void)
{
    if (Device_()->IsStarsPlatform()) {
        StarsShowStmDfxInfo();
    } else {
        DcShowStmDfxInfo();
    }
}

void Stream::StarsStmDfxCheck(uint64_t& beginCnt, uint64_t& endCnt, uint16_t& checkCount)
{
    if (checkCount >= TASK_SENDING_WAIT_CHECK_COUNT) {
        return;
    }

    if (beginCnt == 0ULL) {
        mmTimespec beginTimeSpec = mmGetTickCount();
        beginCnt = static_cast<uint64_t>(beginTimeSpec.tv_sec) * RT_MS_PER_S +
                   static_cast<uint64_t>(beginTimeSpec.tv_nsec) / RT_MS_TO_NS;
        return;
    }

    mmTimespec endTimeSpec = mmGetTickCount();
    endCnt = static_cast<uint64_t>(endTimeSpec.tv_sec) * RT_MS_PER_S +
             static_cast<uint64_t>(endTimeSpec.tv_nsec) / RT_MS_TO_NS;

    const uint64_t spendTime = (endCnt > beginCnt) ? (endCnt - beginCnt) : 0ULL;

    if (spendTime > TASK_SENDING_WAIT_CHECK_TIME) {
        StarsShowStmDfxInfo();
        beginCnt = endCnt;
        checkCount++;
    }
}

void Stream::StmDfxCheck(uint64_t& beginCnt, uint64_t& endCnt, uint16_t& checkCount)
{
    if (checkCount >= TASK_SENDING_WAIT_CHECK_COUNT) {
        return;
    }

    if (beginCnt == 0ULL) {
        mmTimespec beginTimeSpec = mmGetTickCount();
        beginCnt = static_cast<uint64_t>(beginTimeSpec.tv_sec) * RT_MS_PER_S +
                   static_cast<uint64_t>(beginTimeSpec.tv_nsec) / RT_MS_TO_NS;
        return;
    }

    mmTimespec endTimeSpec = mmGetTickCount();
    endCnt =
        static_cast<uint64_t>(endTimeSpec.tv_sec) * 1000UL + static_cast<uint64_t>(endTimeSpec.tv_nsec) / RT_MS_TO_NS;

    const uint64_t spendTime = (endCnt > beginCnt) ? (endCnt - beginCnt) : 0ULL;

    if (spendTime > TASK_SENDING_WAIT_CHECK_TIME) {
        ShowStmDfxInfo();
        beginCnt = endCnt;
        checkCount++;
    }
}

rtError_t Stream::PrintStmDfxAndCheckDevice(
    uint64_t& beginCnt, uint64_t& endCnt, uint16_t& checkCount, uint32_t tryCount)
{
    constexpr uint16_t perDetectTimes = 1000U;
    if ((tryCount % perDetectTimes) == 0) {
        if (device_->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_DOWN)) {
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "Device %u is unavailable, stream_id=%d.", device_->Id_(), Id_());
            ShowStmDfxInfo();
            return RT_ERROR_DRV_ERR;
        } else {
            StmDfxCheck(beginCnt, endCnt, checkCount);
        }
    }
    return RT_ERROR_NONE;
}

// taskPersistentTail_/taskPosTail_ save the position of rtsq tail
rtError_t Stream::StarsAddTaskToStream(TaskInfo* const tsk, const uint32_t sendSqeNum)
{
    NULL_PTR_RETURN_MSG(tsk, RT_ERROR_TASK_NULL);
    const bool bind = GetBindFlag();
    const uint32_t posTail = bind ? taskPersistentTail_.Value() : taskPosTail_.Value();
    const uint32_t rtsqDepth =
        (((flags_ & RT_STREAM_HUGE) != 0U) && (device_->GetDevProperties().maxTaskNumPerHugeStream != 0)) ?
            device_->GetDevProperties().maxTaskNumPerHugeStream :
            GetSqDepth();
    const uint32_t newPosTail = (posTail + sendSqeNum) % rtsqDepth;
    if (bind) {
        COND_RETURN_AND_MSG_OUTER(
            posTail + sendSqeNum >= rtsqDepth, RT_ERROR_STREAM_FULL, ErrorCode::EE1019, "Adding task to stream",
            "The model stream is full, stream_id=" + std::to_string(streamId_) +
                ", task_id=" + std::to_string(tsk->id) + ", posTail=" + std::to_string(posTail) +
                ", sendSqeNum=" + std::to_string(sendSqeNum) + ", rtsqDepth=" + std::to_string(rtsqDepth));
        const rtError_t ret = PackingTaskGroup(tsk, static_cast<uint16_t>(streamId_));
        COND_PROC_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, SetTaskGroupErrCode(ret), "Pack task group failed, stream_id=%d, task_id=%hu.",
            streamId_, tsk->id);
        taskPersistentTail_.Set(newPosTail);
        delayRecycleTaskid_.push_back(tsk->id);

        Model* model = tsk->stream->Model_();
        if ((model != nullptr) && (model->GetModelType() == RT_MODEL_CAPTURE_MODEL)) {
            tsk->modelSeqId = GetCaptureFunc().generateSeqId(model);
            RT_LOG(
                RT_LOG_INFO, "device_id=%u, stream_id=%d, task_id=%hu, sequence id=%u.", tsk->stream->Device_()->Id_(),
                streamId_, tsk->id, tsk->modelSeqId);
        }
    } else {
        const uint32_t posHead = bind ? taskPersistentHead_.Value() : taskPosHead_.Value();
        const bool stmFullFlag = IsStreamFull(posHead, posTail, rtsqDepth, sendSqeNum);
        if (unlikely(stmFullFlag)) {
            return RT_ERROR_STREAM_FULL;
        }

        if (!IsSeparateSendAndRecycle()) {
            const rtError_t ret = AddTaskToList(tsk);
            COND_RETURN_WITH_NOLOG((ret != RT_ERROR_NONE), ret);
        }

        taskPosTail_.Set(newPosTail);
    }

    posToTaskIdMapLock_.lock();
    for (uint32_t i = 0U; i < sendSqeNum; ++i) {
        posToTaskIdMap_[((posTail + i) % rtsqDepth)] = tsk->id;
    }
    posToTaskIdMapLock_.unlock();

    SetSqPos(tsk, posTail);
    SetLastTaskId(static_cast<uint32_t>(tsk->id));
    UpdateLatestConcernedTaskId(tsk);
    return RT_ERROR_NONE;
}

// taskPersistentTail_/taskPosTail_ save the position of rtsq tail
rtError_t Stream::StarsAddTaskToStreamForModelUpdate(TaskInfo* const tsk, const uint32_t sendSqeNum)
{
    const uint32_t posTail = taskPersistentTail_.Value();
    const uint32_t rtsqDepth = GetSqDepth();
    const uint32_t newPosTail = (posTail + sendSqeNum) % rtsqDepth;
    // If model stream is already full, return STREAM_FULL.
    COND_RETURN_AND_MSG_OUTER(
        (posTail + sendSqeNum >= rtsqDepth), RT_ERROR_STREAM_FULL, ErrorCode::EE1019,
        "Adding task to stream for model update",
        "The model stream is full, stream_id=" + std::to_string(streamId_) + ", task_id=" + std::to_string(tsk->id) +
            ", posTail=" + std::to_string(posTail) + ", sendSqeNum=" + std::to_string(sendSqeNum) +
            ", rtsqDepth=" + std::to_string(rtsqDepth));
    taskPersistentTail_.Set(newPosTail);
    delayRecycleTaskid_.push_back(tsk->id);

    posToTaskIdMapLock_.lock();
    for (uint32_t i = 0U; i < sendSqeNum; ++i) {
        posToTaskIdMap_[((posTail + i) % rtsqDepth)] = tsk->id;
    }
    posToTaskIdMapLock_.unlock();

    SetSqPos(tsk, posTail);
    SetLastTaskId(static_cast<uint32_t>(tsk->id));
    return RT_ERROR_NONE;
}

rtError_t Stream::HandleTaskUpdate(TaskInfo* workTask, Model* model, uint8_t* sqeBufferBackup, uint32_t sendSqeNum)
{
    RT_LOG(
        RT_LOG_INFO, "update task begin, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_, workTask->id,
        workTask->type, workTask->typeName);
    // Release the old model-owned args before Complete records the replacement handle.
    GetCaptureFunc().releaseArgHandle(model, static_cast<uint16_t>(streamId_), workTask->id);
    model->SetKernelTaskId(static_cast<uint32_t>(workTask->id), streamId_);
    rtTsCommand_t cmdLocal = {};
    cmdLocal.cmdType = RT_TASK_COMMAND_TYPE_STARS_SQE;
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(workTask, static_cast<void*>(cmdLocal.cmdBuf.sqe), sqeInfo);
    SetExpectedTaskReportNum(workTask, sendSqeNum);
    // Update the host-side head and tail
    // 这里的pending num再发生错误的时候不需要减1
    rtError_t error = StarsAddTaskToStreamForModelUpdate(workTask, sendSqeNum);
    ERROR_RETURN_MSG_INNER(error, "Add task to stream failed, stream_id=%d, task_id=%u.", streamId_, workTask->id);

    const uint64_t sqeBytes = GetTaskSqeBytes(workTask->sqeNum);
    const auto ret = memcpy_s(
        static_cast<void*>(GetSqeAddr(sqeBufferBackup, workTask->pos)), sqeBytes,
        static_cast<void*>(cmdLocal.cmdBuf.sqe), sqeBytes);
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_INVALID_VALUE,
        "memcpy_s failed, dest=%p, dest_max=%zu, src=%p, count=%zu, retCode=%d, device_id=%u, stream_id=%d, "
        "task_id=%hu, task_type=%d(%s).",
        GetSqeAddr(sqeBufferBackup, workTask->pos), static_cast<size_t>(sqeBytes), cmdLocal.cmdBuf.sqe,
        static_cast<size_t>(sqeBytes), ret, device_->Id_(), streamId_, workTask->id, workTask->type,
        workTask->typeName);

    Complete(workTask, device_->Id_());
    RT_LOG(
        RT_LOG_INFO, "update task finish, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_, workTask->id,
        workTask->type, workTask->typeName);
    return RT_ERROR_NONE;
}

rtError_t Stream::HandleTaskDisable(TaskInfo* workTask, Model* model)
{
    RT_LOG(
        RT_LOG_INFO, "disable task, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_, workTask->id,
        workTask->type, workTask->typeName);
    // Release the model-owned args before recycling the disabled task.
    GetCaptureFunc().releaseArgHandle(model, static_cast<uint16_t>(streamId_), workTask->id);
    // 释放老的taskInfo 释放mix任务的subContext
    (void)device_->GetTaskFactory()->Recycle(workTask);
    return RT_ERROR_NONE;
}

rtError_t Stream::HandleTaskDefault(TaskInfo* workTask, Model* model, uint8_t* sqeBufferBackup, uint32_t sendSqeNum)
{
    model->SetKernelTaskId(static_cast<uint32_t>(workTask->id), streamId_);
    // 获取老的sqe
    uint8_t* oldhostSqeAddr = GetHostSqeAddrByPos(workTask->pos);
    rtTsCommand_t cmdLocal = {};
    if (NeedReBuildSqe(workTask)) {
        cmdLocal.cmdType = RT_TASK_COMMAND_TYPE_STARS_SQE;
        const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
        ToConstructSqe(workTask, static_cast<void*>(cmdLocal.cmdBuf.sqe), sqeInfo);
        SetExpectedTaskReportNum(workTask, sendSqeNum);
        oldhostSqeAddr = cmdLocal.cmdBuf.sqe;
    }
    COND_PROC((oldhostSqeAddr == nullptr), return RT_ERROR_INVALID_VALUE);
    // Update the host-side head and tail
    const rtError_t error = StarsAddTaskToStreamForModelUpdate(workTask, sendSqeNum);
    ERROR_RETURN_MSG_INNER(error, "Add task to stream failed, stream_id=%d, task_id=%u.", streamId_, workTask->id);

    const uint64_t sqeBytes = GetTaskSqeBytes(workTask->sqeNum);
    const auto ret = memcpy_s(
        static_cast<void*>(GetSqeAddr(sqeBufferBackup, workTask->pos)), sqeBytes, static_cast<void*>(oldhostSqeAddr),
        sqeBytes);
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_INVALID_VALUE,
        "memcpy_s failed, dest=%p, dest_max=%zu, src=%p, count=%zu, retCode=%d, device_id=%u, stream_id=%d, "
        "task_id=%hu, task_type=%d(%s).",
        GetSqeAddr(sqeBufferBackup, workTask->pos), static_cast<size_t>(sqeBytes), oldhostSqeAddr,
        static_cast<size_t>(sqeBytes), ret, device_->Id_(), streamId_, workTask->id, workTask->type,
        workTask->typeName);
    RT_LOG(
        RT_LOG_INFO, "handle default task finish, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_,
        workTask->id, workTask->type, workTask->typeName);
    return RT_ERROR_NONE;
}

rtError_t Stream::UpdateAllPersistentTask()
{
    std::vector<uint16_t> taskIdVec = delayRecycleTaskid_;
    delayRecycleTaskid_.clear();
    taskPersistentHead_.Set(0U);
    taskPersistentTail_.Set(0U);
    const errno_t ret =
        memset_s(posToTaskIdMap_, posToTaskIdMapSize_ * sizeof(uint16_t), 0XFF, posToTaskIdMapSize_ * sizeof(uint16_t));
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_STREAM_NEW,
        "memset_s failed for posToTaskIdMap_, dest=%p, dest_max=%zu, c=0xFF, count=%zu, retCode=%d.", posToTaskIdMap_,
        posToTaskIdMapSize_ * sizeof(uint16_t), posToTaskIdMapSize_ * sizeof(uint16_t), ret);
    Model* mdl = Model_();
    Model* captureModel = GetCaptureFunc().getModelIfCapture(mdl);
    // 存在融合后sqe变多的场景，这里的buffer是按内存64字节逐个访问，为了提升性能不做memset
    if (sqeBuffer_ == nullptr) {
        sqeBufferSize_ = STREAM_SQE_BUFFER_MAX_SIZE;
        sqeBuffer_ = new (std::nothrow) uint8_t[sqeBufferSize_];
        COND_RETURN_AND_MSG_OUTER(sqeBuffer_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sqeBufferSize_, "new");
    }

    uint32_t totalSendSqeNum = 0U;
    rtError_t error = RT_ERROR_NONE;
    // sqAddr还回池子，并恢复为默认值，防止执行后再次更新模型执行时，SQE个数增加(例如kernel->valueWait
    // 4个)并跨档导致更新失败
    if (sqAddr_ != 0U) {
        SqAddrMemoryOrder* sqAddrMemoryManage = Device_()->GetSqAddrMemoryManage();
        if (sqAddrMemoryManage != nullptr) {
            error = sqAddrMemoryManage->FreeSqAddr(RtValueToPtr<uint64_t*>(sqAddr_), sqMemOrderType_);
            COND_RETURN_ERROR(
                (error != RT_ERROR_NONE), error, "Free sq addr failed, streamId=%d, ret=%#x.", streamId_, error);
            SetSqBaseAddr(0ULL);
            SetSqDepth(STREAM_SQ_MAX_DEPTH);
        }
    }
    for (uint16_t taskId : taskIdVec) {
        TaskInfo* workTask = device_->GetTaskFactory()->GetTask(streamId_, taskId);
        COND_RETURN_ERROR_MSG_INNER(
            workTask == nullptr, RT_ERROR_TASK_NULL, "Get task failed, stream_id=%d, task_id=%hu.", streamId_, taskId);
        const uint32_t sendSqeNum = GetSendSqeNum(workTask);
        const uint32_t maxSqeNumPerTask =
            Device_()->IsDavidPlatform() ? SQE_NUM_PER_DAVID_TASK_MAX : SQE_NUM_PER_STARS_TASK_MAX;
        COND_RETURN_ERROR_MSG_INNER(
            sendSqeNum > maxSqeNumPerTask, RT_ERROR_INVALID_VALUE,
            "Value %u of sendSqeNum cannot be greater than the maximum number (%u) of SQEs allowed by the task. "
            "task_id=%hu, task_type=%d(%s).",
            sendSqeNum, maxSqeNumPerTask, workTask->id, workTask->type, workTask->typeName);
        workTask->sqeNum = static_cast<uint8_t>(sendSqeNum);
        if (workTask->updateFlag == static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE) ||
            workTask->updateFlag == static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP)) {
            COND_RETURN_AND_MSG_OUTER(
                (totalSendSqeNum + sendSqeNum) >= STREAM_SQ_MAX_DEPTH, RT_ERROR_STREAM_FULL, ErrorCode::EE1019,
                "Updating all persistent tasks",
                "The total number of SQEs " + std::to_string(totalSendSqeNum + sendSqeNum) +
                    " cannot be greater than or equal to the SQ depth " + std::to_string(STREAM_SQ_MAX_DEPTH));
        }
        const bool taskDisabled = workTask->updateFlag == static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_DISABLE);
        switch (workTask->updateFlag) {
            case static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE):
                error = HandleTaskUpdate(workTask, captureModel, RtPtrToPtr<uint8_t*>(sqeBuffer_), sendSqeNum);
                totalSendSqeNum += sendSqeNum;
                break;
            case static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_DISABLE):
                error = HandleTaskDisable(workTask, captureModel);
                break;
            case static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP):
                error = HandleTaskDefault(workTask, captureModel, RtPtrToPtr<uint8_t*>(sqeBuffer_), sendSqeNum);
                totalSendSqeNum += sendSqeNum;
                break;
            default:
                RT_LOG(
                    RT_LOG_ERROR, "Invalid updateFlag: updateFlag=UNKNOWN(%u), stream_id=%d, task_id=%hu",
                    static_cast<uint32_t>(workTask->updateFlag), streamId_, workTask->id);
                error = RT_ERROR_INVALID_VALUE;
                break;
        }
        ERROR_RETURN(
            error, "deal with task failed, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_, workTask->id,
            workTask->type, workTask->typeName);
        if (!taskDisabled) {
            workTask->isEnabled = 1U;
            workTask->updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP);
        }
    }

    if (totalSendSqeNum == 0U) {
        error = SendNopTask(Context_(), this);
        ERROR_RETURN(error, "construct nop failed, stream_id=%d.", streamId_);

        RT_LOG(RT_LOG_INFO, "construct nop success, stream_id=%d.", streamId_);
        return RT_ERROR_NONE;
    }

    taskPersistentHead_.Set(taskPersistentTail_.Value());
    RT_LOG(RT_LOG_INFO, "update all task finish, stream_id=%d, totalSendSqeNum=%u.", streamId_, totalSendSqeNum);
    return RT_ERROR_NONE;
}

bool Stream::StarsCheckSqeFull(const uint32_t sendSqeNum)
{
    const uint32_t rtsqDepth = GetSqDepth();
    if (sendSqeNum >= rtsqDepth) {
        return true;
    }
    const uint32_t posTail = sqTailPos_;
    const uint32_t posHead = sqHeadPos_;
    if (!IsStreamFull(posHead, posTail, rtsqDepth, sendSqeNum)) {
        return false;
    }

    uint16_t sqHead = 0U;
    const uint32_t sqId = GetSqId();
    const uint32_t tsId = device_->DevGetTsId();
    const rtError_t error = device_->Driver_()->GetSqHead(device_->Id_(), tsId, sqId, sqHead);
    if (error != RT_ERROR_NONE) {
        return true;
    }
    // There is a delay in updating the sqHead using the cqe response. Here, update the sqHead again.
    sqHeadPos_ = sqHead;

    return IsStreamFull(sqHead, posTail, rtsqDepth, sendSqeNum);
}

void Stream::StarsSqTailAdd()
{
    const uint32_t rtsqDepth = GetSqDepth();
    const uint32_t posTail = sqTailPos_;
    const uint32_t newPosTail = (posTail + 1U) % rtsqDepth;
    sqTailPos_ = newPosTail;
}

void Stream::StarsSqHeadSet(const uint32_t data)
{
    const uint32_t rtsqDepth = GetSqDepth();
    sqHeadPos_ = (data + 1U) % rtsqDepth;
    return;
}

void Stream::UpdateTaskPosHead(const uint32_t sqPos, const uint32_t sqeNum)
{
    if ((!device_->IsStarsPlatform()) || GetBindFlag()) {
        return;
    }

    const uint32_t rtsqDepth = GetSqDepth();
    taskPosHead_.Set((sqPos + sqeNum) % rtsqDepth);
    return;
}

rtError_t Stream::TryDelPublicRecordedTask(const uint16_t tailTaskId)
{
    if (taskPublicBuffSize_ == 0U) {
        return RT_ERROR_STREAM_EMPTY;
    }

    const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
    if (taskHead_ != taskTail_) {
        const uint32_t fixTaskId = taskPublicBuff_[taskHead_ % taskPublicBuffSize_];
        const uint16_t relTaskId = static_cast<uint16_t>(fixTaskId & 0xFFFFU);
        if (TASK_ID_GT(relTaskId, tailTaskId)) {
            RT_LOG(
                RT_LOG_DEBUG,
                "delTaskId is larger than tailTaskId, stream_id=%d, tailTaskId=%u, relTaskId=%u, "
                "head=%u, tail=%u",
                streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), taskHead_, taskTail_);
            return RT_ERROR_STREAM_INVALID;
        }

        taskHead_ = ((taskHead_ + 1U) % taskPublicBuffSize_);
        RT_LOG(
            RT_LOG_DEBUG, "del public task from stream, stream_id=%d, tailTaskId=%u, delTaskId=%u, head=%u, tail=%u",
            streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), taskHead_, taskTail_);
        finishTaskId_ = relTaskId;
        return RT_ERROR_NONE;
    } else {
        RT_LOG(
            RT_LOG_DEBUG, "public task list null, stream_id=%d, task_id=%u, head=%u, tail=%u", streamId_,
            static_cast<uint32_t>(tailTaskId), taskHead_, taskTail_);
        return RT_ERROR_STREAM_EMPTY;
    }
}

rtError_t Stream::StarsTryDelRecordedTask(
    const TaskInfo* const workTask, const bool isTaskBind, const uint16_t tailTaskId)
{
    if (!isTaskBind) {
        return TryDelPublicRecordedTask(tailTaskId);
    }
    NULL_PTR_RETURN_MSG(workTask, RT_ERROR_TASK_NULL);
    // the flow is the proc for taskBind
    // finishTaskId_ is the last released task, tailTaskId is the last task id want to release
    // the maximum task ID of the lite stream is 65533.
    if (finishTaskId_ != tailTaskId) {
        uint16_t delTaskId = workTask->id;
        finishTaskId_ = delTaskId;

        const uint32_t rtsqDepth = GetSqDepth();
        taskPersistentHead_.Set((workTask->pos + 1) % rtsqDepth);
        RT_LOG(
            RT_LOG_INFO, "del persistent task, stream_id=%d, tailTaskId=%u, delTaskId=%hu, head=%hu, tail=%u",
            streamId_, static_cast<uint32_t>(tailTaskId), delTaskId, workTask->pos, taskPersistentTail_.Value());
        return RT_ERROR_NONE;
    } else {
        RT_LOG(
            RT_LOG_ERROR, "Task persistent buff null, stream_id=%d, task_id=%u, head=%u, tail=%u", streamId_,
            static_cast<uint32_t>(tailTaskId), workTask->pos, taskPersistentTail_.Value());
        return RT_ERROR_STREAM_EMPTY;
    }
}

rtError_t Stream::StarsGetPublicTaskHead(
    TaskInfo* workTask, const bool isTaskBind, const uint16_t tailTaskId, uint16_t* const delTaskId)
{
    NULL_PTR_RETURN_MSG(delTaskId, RT_ERROR_TASK_NULL);

    if (!isTaskBind) {
        const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
        if (taskHead_ != taskTail_) {
            const uint32_t fixTaskId = taskPublicBuff_[taskHead_ % taskPublicBuffSize_];
            const uint16_t relTaskId = static_cast<uint16_t>(fixTaskId & 0xFFFFU);
            if (TASK_ID_GT(relTaskId, tailTaskId)) {
                RT_LOG(
                    RT_LOG_DEBUG,
                    "delTaskId is larger than tailTaskId, stream_id=%d, tailTaskId=%u, relTaskId=%u, "
                    "head=%u, tail=%u",
                    streamId_, static_cast<uint32_t>(tailTaskId), static_cast<uint32_t>(relTaskId), taskHead_,
                    taskTail_);
                return RT_ERROR_STREAM_INVALID;
            }

            *delTaskId = relTaskId;
            return RT_ERROR_NONE;
        } else {
            RT_LOG(
                RT_LOG_DEBUG, "public task list null, stream_id=%d, task_id=%u, head=%u, tail=%u", streamId_,
                static_cast<uint32_t>(tailTaskId), taskHead_, taskTail_);
            return RT_ERROR_STREAM_EMPTY;
        }
    }

    // the flow is the proc for taskBind
    // finishTaskId_ is the last released task, tailTaskId is the last task id want to release
    // the maximum task ID of the lite stream is 65533.
    if ((finishTaskId_ < tailTaskId) || (finishTaskId_ == MAX_UINT32_NUM)) {
        *delTaskId = static_cast<uint16_t>((finishTaskId_ + 1U) % MAX_UINT16_NUM);
        return RT_ERROR_NONE;
    } else {
        RT_LOG(
            RT_LOG_DEBUG,
            "Task persistent buff null, stream_id=%d, task_id=%u, head=%u, tail=%u, "
            "finishTaskId=%u, endTaskId=%hu",
            streamId_, static_cast<uint32_t>(tailTaskId), workTask->pos, taskPersistentTail_.Value(), finishTaskId_,
            tailTaskId);
        return RT_ERROR_STREAM_EMPTY;
    }
}

rtError_t Stream::ModelWaitForTask(const uint32_t taskId, const bool isNeedWaitSyncCq)
{
    uint32_t idx = 0U;
    uint16_t sqTail = 0U;
    const uint32_t devId = device_->Id_();
    const uint32_t tsId = device_->DevGetTsId();
    TaskInfo* const preTask = device_->GetTaskFactory()->GetTask(streamId_, static_cast<uint16_t>(taskId));

    while (!isNeedWaitSyncCq) {
        COND_RETURN_ERROR_MSG_INNER(
            (device_->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_DOWN)), RT_ERROR_DRV_ERR,
            "Device %u is unavailable, stream_id=%u.", device_->Id_(), streamId_);

        const rtError_t error = device_->Driver_()->GetSqTail(devId, tsId, sqId_, sqTail);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to get sq tail, stream_id=%d, task_id=%u, dev_id=%u, ts_id=%u.", streamId_, taskId, devId,
            tsId);

        // Sq have no task, return OK
        if (sqTail == 0U) {
            RT_LOG(
                RT_LOG_EVENT, "Model wait finish, device_id=%u, ts_id=%u, stream_id=%d, sqTail=%u", devId, tsId,
                streamId_, sqTail);
            return RT_ERROR_NONE;
        }

        // eg: prePos is loadCompleteTask's position of occupy, sqTail is the position of rtsq's tail
        NULL_PTR_RETURN_MSG(preTask, RT_ERROR_TASK_NULL);
        const uint32_t prePos = preTask->pos;
        if (TASK_ID_GEQ(sqTail, prePos)) {
            RT_LOG(
                RT_LOG_DEBUG, "Model wait finish, device_id=%u, ts_id=%u, stream_id=%d, prePos=%u, sqTail=%u", devId,
                tsId, streamId_, prePos, sqTail);
            return RT_ERROR_NONE;
        }

        if (TASK_ID_LT(TASK_ID_ADD(sqTail, RT_SYNC_SLEEP_INTERVAL), prePos)) {
            (void)mmSleep(1U);
        }

        if ((idx % 80000U) == 0U) { // 80000:print debug info per 80000 times
            RT_LOG(RT_LOG_DEBUG, "model wait for task, taskId=%u, prePos=%u, sqTail=%hu", taskId, prePos, sqTail);
        }
        idx++;
    }
    return RT_ERROR_NONE;
}

uint32_t Stream::StarsGetMaxTryCount() const
{
    if (static_cast<rtRunMode>(device_->Driver_()->GetRunMode()) == RT_RUN_MODE_OFFLINE) {
        return RT_QUERY_TIMES_THRESHOLD;
    }

    if (pendingNum_.Value() == 0U) {
        return 0U;
    }

    if (streamFastSync_) {
        if (isModelExcel || isModelComplete || IsModelStream()) {
            return RT_QUERY_TIMES_THRESHOLD;
        }
        return RT_QUERY_TIMES_THRESHOLD_STARS;
    }

    return device_->IsAddrFlatDev() ? RT_QUERY_TIMES_THRESHOLD_DOUBLE_DIE_STARS : RT_QUERY_TIMES_THRESHOLD;
}

rtError_t Stream::SubmitRecordTask(int32_t timeout)
{
    TaskInfo submitTask = {};
    TaskInfo* tsk = &submitTask;
    rtError_t error = ProcRecordTask(tsk);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit record task, device_id=%u, stream_id=%d.", device_->Id_(), streamId_);

    EventRecordTaskInfo* const eventRecordTsk = &(tsk->u.eventRecordTaskInfo);
    eventRecordTsk->waitCqflag = true;
    eventRecordTsk->timeout = timeout;
    tsk->isNeedStreamSync = true;

    error = device_->SubmitTask(tsk, nullptr, timeout);
    // ERROR CASE1: task send successfully but sync failed, and pendingNum_ has been incremented, simply return, don't
    // recycle task here; in the case of stream abort, task is recycled in Stream::ResClear instead;
    if ((error == RT_ERROR_STREAM_SYNC_TIMEOUT) || (error == RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL) ||
        (error == RT_ERROR_DEVICE_ABORT_SYNC_TASK_FAIL)) {
        RT_LOG(
            RT_LOG_WARNING, "Failed to submit EventRecordTask, because timeout or stream is abort status, retCode=%#x.",
            static_cast<uint32_t>(error));
        SetNeedSyncFlag(true);
        return error;
    }
    // ERROR CASE2: task sending failed and pendingNum_ has not been incremented;
    if (error != RT_ERROR_NONE) {
        eventRecordTsk->event->DeleteRecordResetFromMap(tsk);
        eventRecordTsk->event->EventIdCountSub(eventRecordTsk->eventid);
        (void)device_->GetTaskFactory()->Recycle(tsk);
        RT_LOG(
            RT_LOG_ERROR, "Failed to submit EventRecordTask, retCode=%#x, device_id=%u, stream_id=%d.",
            static_cast<uint32_t>(error), device_->Id_(), streamId_);
    }
    return error;
}

rtError_t Stream::SubmitSyncRecordTask(int32_t timeout, SyncRecordInfo& recordId)
{
    UNUSED(timeout);
    UNUSED(recordId);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t Stream::WaitTaskFinished(const SyncRecordInfo& recordId, int32_t timeout)
{
    UNUSED(recordId);
    return Synchronize(false, timeout);
}

rtError_t Stream::StarsWaitForTask(const uint32_t taskId, const bool isNeedWaitSyncCq, int32_t timeout)
{
    rtError_t errorCode = RT_ERROR_NONE;
    const uint32_t deviceId = device_->Id_();
    RT_LOG(
        RT_LOG_DEBUG,
        "Begin wait for task, device_id=%u, stream_id=%d, task_id=%u, finish_task_id=%u, "
        "last_task_id=%u, timeout=%dms.",
        deviceId, streamId_, taskId, finishTaskId_, lastTaskId_, timeout);

    if ((Model_() != nullptr) && Model_()->IsSupportDecoupling()) {
        // aclgraph模型流不支持同步
        RT_LOG(RT_LOG_DEBUG, "Stream belongs to the decoupled model.");
        return RT_ERROR_NONE;
    }

    if ((!device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_STREAM_DOT_SYNC)) && (GetBindFlag())) {
        return ModelWaitForTask(taskId, isNeedWaitSyncCq);
    }

    uint32_t currentId = UINT16_MAX;
    uint32_t tryCount = 0U;
    constexpr uint16_t perSchedYield = 1000U;
    const uint32_t maxTryCount = StarsGetMaxTryCount();
    if (maxTryCount == 0U) {
        return RT_ERROR_NONE;
    }

    int32_t remainTime = timeout;
    const mmTimespec beginTime = mmGetTickCount();
    const bool isNeedRecordSyncTimeout =
        device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_STREAM_DOT_RECORD_SYNC_TIMEOUT);
    while (!isNeedWaitSyncCq) {
        StreamSyncLock();
        // WARNING: abort status must be checked after locking StreamSyncLock
        //  to avoid parallelized execution with Stream::SqcqUpdate
        if (abortStatus_ == RT_ERROR_STREAM_ABORT) {
            StreamSyncUnLock();
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "The stream %u is in abort state, sq_id=%u, cq_id=%u.", streamId_, sqId_, cqId_);
            return RT_ERROR_STREAM_ABORT;
        }

        this->SetSyncRemainTime(remainTime);
#if !(defined(__arm__))
        SetStreamAsyncRecycleFlag(true);
        const rtChipType_t chipType = Runtime::Instance()->GetChipType();
        if (IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
            errorCode = TaskReclaimByStream(this, false);
            currentId = static_cast<uint32_t>(GetRecycleEndTaskId());
        } else {
            errorCode = device_->TaskReclaimByStm(this, false, currentId);
        }
        SetStreamAsyncRecycleFlag(false);
#else
        if (device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
            errorCode = TaskReclaimByStream(this, false);
            currentId = static_cast<uint32_t>(GetRecycleEndTaskId());
        } else {
            errorCode = device_->TaskReclaimByStm(this, false, currentId);
        }
#endif
        if (tryCount <= RT_QUERY_TIMES_THRESHOLD) {
            RT_LOG(RT_LOG_INFO, "No.%u stream_id=%d, taskId=%u, currentId=%u", tryCount, streamId_, taskId, currentId);
        }
        this->SetSyncRemainTime(-1);
        StreamSyncUnLock();
        if (errorCode != RT_ERROR_NONE) {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Failed to query task (stream_id=%d, device_id=%u) status, retCode=%#x.", streamId_,
                deviceId, static_cast<uint32_t>(errorCode));
            return errorCode;
        }

        // Event occurred.
        if (IsWaitFinish(currentId, taskId)) {
            StreamSyncFinishReport();
            RT_LOG(
                RT_LOG_DEBUG,
                "Wait finish, device_id=%u, stream_id=%d, task_id=%u, current_id=%u, "
                "tryCount=%u",
                deviceId, streamId_, taskId, currentId, tryCount);
            const uint64_t timeCnt1 = isNeedRecordSyncTimeout ? GetTimeInterval(beginTime) : 0ULL;
            COND_PROC(
                (isNeedRecordSyncTimeout && (timeCnt1 > ADC_MODEL_EXE_TIMEOUT)),
                RT_LOG(
                    RT_LOG_EVENT, "sync/model exec timeout, timeCnt1=%" PRIu64 "ms, stream_id=%d", timeCnt1,
                    streamId_));
            return RT_ERROR_NONE;
        }

        if (tryCount >= maxTryCount) {
            if (timeout > 0) {
                const uint64_t count = GetTimeInterval(beginTime);
                COND_RETURN_ERROR_MSG_INNER(
                    (count >= static_cast<uint64_t>(timeout)), RT_ERROR_STREAM_SYNC_TIMEOUT,
                    "Stream synchronize timeout, device_id=%u, stream_id=%d, time=%" PRIu64
                    "ms, timeout=%dms, tryCount=%u.",
                    deviceId, streamId_, count, timeout, tryCount);
                timeout = (timeout - static_cast<int32_t>(count));
            }
            break;
        }

        errorCode = CheckContextStatus(false);
        COND_RETURN_ERROR(
            errorCode != RT_ERROR_NONE, errorCode, "context is abort, status=%#x.", static_cast<uint32_t>(errorCode));

        if ((currentId != UINT16_MAX) && TASK_ID_LT(TASK_ID_ADD(currentId, RT_SYNC_SLEEP_INTERVAL), taskId)) {
            (void)mmSleep(1U);
        }

        tryCount++;

        if ((tryCount % perSchedYield) == 0U) {
            if (timeout > 0) {
                const uint64_t count = GetTimeInterval(beginTime);
                COND_RETURN_WARN(
                    (count >= static_cast<uint64_t>(timeout)), RT_ERROR_STREAM_SYNC_TIMEOUT,
                    "SchedYield stream sync timeout, device_id=%u, stream_id=%d, time=%lums, timeout=%dms, "
                    "tryCount=%u",
                    deviceId, streamId_, count, timeout, tryCount);
                remainTime = (timeout - static_cast<int32_t>(count));
            }
            (void)sched_yield();
        }
    }
    const uint64_t timeCnt2 = GetTimeInterval(beginTime);
    errorCode = SubmitRecordTask(timeout);
    const uint64_t timeCnt3 = GetTimeInterval(beginTime);
    COND_PROC(
        (isNeedRecordSyncTimeout && (timeCnt3 > ADC_MODEL_EXE_TIMEOUT)),
        RT_LOG(
            RT_LOG_EVENT, "sync/model exec timeout, timeCnt2=%" PRIu64 "ms, timeCnt3=%" PRIu64 "ms, stream_id=%d",
            timeCnt2, timeCnt3, streamId_));
    return errorCode;
}

rtError_t Stream::GetTaskIdByPos(const uint16_t recycleHead, uint32_t& taskId)
{
    const uint32_t rtsqDepth =
        (((flags_ & RT_STREAM_HUGE) != 0U) && (device_->GetDevProperties().maxTaskNumPerHugeStream != 0)) ?
            device_->GetDevProperties().maxTaskNumPerHugeStream :
            GetSqDepth();

    posToTaskIdMapLock_.lock();
    if (unlikely(recycleHead >= rtsqDepth) || (posToTaskIdMap_[recycleHead] == MAX_UINT16_NUM)) {
        posToTaskIdMapLock_.unlock();
        RT_LOG(RT_LOG_DEBUG, "invalid recycleHead=%hu, rtsqDepth=%u.", recycleHead, rtsqDepth);
        return RT_ERROR_INVALID_VALUE;
    }

    taskId = posToTaskIdMap_[recycleHead];
    posToTaskIdMapLock_.unlock();
    return RT_ERROR_NONE;
}

bool Stream::GetHwPosByPos(const uint32_t pos, uint32_t& logicSqId, uint32_t& hwPos) const
{
    const auto it = posToHwPos_.find(pos);
    if (it == posToHwPos_.end()) {
        return false;
    }
    logicSqId = it->second.first;
    hwPos = it->second.second;

    RT_LOG(
        RT_LOG_DEBUG, "get pos success. device_id=%u, logicSqId=%u, pos=%u, hwPos=%u.", device_->Id_(), logicSqId, pos,
        hwPos);
    return true;
}

LogicSq* Stream::GetLogicSqByPos(const uint32_t pos) const
{
    uint32_t logicSqId = 0U;
    uint32_t hwPos = 0U;
    if (!GetHwPosByPos(pos, logicSqId, hwPos)) {
        return nullptr;
    }

    LogicSq* sq = nullptr;
    if ((device_->GetLogicSqManage()->GetLogicSqById(logicSqId, sq) != RT_ERROR_NONE) || (sq == nullptr)) {
        return nullptr;
    }
    return sq;
}

void Stream::SetPosToHwPos(const uint32_t pos, const uint32_t logicSqId, const uint32_t hwPos)
{
    posToHwPos_[pos] = std::make_pair(logicSqId, hwPos);
}

uint8_t* Stream::GetHostSqeAddrByPos(const uint32_t pos) const
{
    const uint32_t sqeSize = SQE_SIZE_UNIT;
    Model* mdl = Model_();

    // 非capture stream，或者capture model还没finish capture
    if ((!IsSoftwareSqEnable()) || (!GetCaptureFunc().isCaptureFinish(mdl))) {
        const uint64_t offset = static_cast<uint64_t>(pos) * static_cast<uint64_t>(sqeSize);
        if ((sqeBuffer_ == nullptr) || ((offset + sqeSize) > sqeBufferSize_)) {
            return nullptr;
        }
        return sqeBuffer_ + offset;
    }

    uint32_t logicSqId = 0U;
    uint32_t hwPos = 0U;
    if (!GetHwPosByPos(pos, logicSqId, hwPos)) {
        RT_LOG(
            RT_LOG_WARNING, "no hwPos, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u", device_->Id_(),
            mdl->Id_(), Id_(), pos);
        return nullptr;
    }

    LogicSq* sq = nullptr;
    if ((device_->GetLogicSqManage()->GetLogicSqById(logicSqId, sq) != RT_ERROR_NONE) || (sq == nullptr)) {
        RT_LOG(
            RT_LOG_WARNING,
            "Get logicSq failed, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u, logic_sq_id=%u, hwPos=%u.",
            device_->Id_(), mdl->Id_(), Id_(), pos, logicSqId, hwPos);
        return nullptr;
    }

    void* hostSqeAddr = sq->GetHostSqeAddr();
    const uint64_t offset = static_cast<uint64_t>(hwPos) * static_cast<uint64_t>(sqeSize);
    if ((hostSqeAddr == nullptr) || ((offset + sqeSize) > sq->GetHostSqeSize())) {
        RT_LOG(
            RT_LOG_WARNING,
            "Invalid logicSq host sqe addr, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u, logic_sq_id=%u, "
            "hw_pos=%u.",
            device_->Id_(), mdl->Id_(), Id_(), pos, logicSqId, hwPos);
        return nullptr;
    }
    return RtPtrToPtr<uint8_t*>(hostSqeAddr) + offset;
}

void* Stream::GetDeviceSqeAddrByPos(const uint32_t pos) const
{
    const uint32_t sqeSize = SQE_SIZE_UNIT;
    Model* mdl = Model_();
    if ((!IsSoftwareSqEnable()) || (!GetCaptureFunc().isCaptureFinish(mdl))) {
        const uint64_t offset = static_cast<uint64_t>(pos) * static_cast<uint64_t>(sqeSize);
        if ((GetSqBaseAddr() == 0ULL) || (pos >= GetSqDepth())) {
            return nullptr;
        }
        return RtValueToPtr<void*>(GetSqBaseAddr() + offset);
    }

    uint32_t logicSqId = 0U;
    uint32_t hwPos = 0U;
    if (!GetHwPosByPos(pos, logicSqId, hwPos)) {
        RT_LOG(
            RT_LOG_WARNING, "no hwPos, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u", device_->Id_(),
            mdl->Id_(), Id_(), pos);
        return nullptr;
    }

    LogicSq* sq = nullptr;
    if ((device_->GetLogicSqManage()->GetLogicSqById(logicSqId, sq) != RT_ERROR_NONE) || (sq == nullptr)) {
        RT_LOG(
            RT_LOG_WARNING, "Get logicSq failed, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u, logic_sq_id=%u.",
            device_->Id_(), mdl->Id_(), Id_(), pos, logicSqId);
        return nullptr;
    }

    void* deviceSqeAddr = sq->GetDeviceSqeAddr();
    if ((deviceSqeAddr == nullptr) || (hwPos >= sq->GetLogicSqDepth())) {
        RT_LOG(
            RT_LOG_WARNING,
            "Invalid logicSq device sqe addr, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u, logic_sq_id=%u, "
            "hw_pos=%u.",
            device_->Id_(), mdl->Id_(), Id_(), pos, logicSqId, hwPos);
        return nullptr;
    }
    return RtPtrToPtr<uint8_t*>(deviceSqeAddr) + static_cast<uint64_t>(hwPos) * static_cast<uint64_t>(sqeSize);
}

uint64_t Stream::GetSqIdMemAddrByPos(const uint32_t pos) const
{
    Model* mdl = Model_();
    if ((!IsSoftwareSqEnable()) || (!GetCaptureFunc().isCaptureFinish(mdl))) {
        return GetSqIdMemAddr();
    }

    uint32_t logicSqId = 0U;
    uint32_t hwPos = 0U;
    if (!GetHwPosByPos(pos, logicSqId, hwPos)) {
        RT_LOG(
            RT_LOG_WARNING, "no hwPos, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u", device_->Id_(),
            mdl->Id_(), Id_(), pos);
        return 0UL;
    }

    LogicSq* sq = nullptr;
    if ((device_->GetLogicSqManage()->GetLogicSqById(logicSqId, sq) != RT_ERROR_NONE) || (sq == nullptr)) {
        RT_LOG(
            RT_LOG_WARNING, "Get logicSq failed, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u, logic_sq_id=%u.",
            device_->Id_(), mdl->Id_(), Id_(), pos, logicSqId);
        return 0UL;
    }

    return sq->GetSqIdMemAddr();
}

uint32_t Stream::GetHwPosByPos(const uint32_t pos) const
{
    // 非aclgraph扩流场景，task info里面的pos就是实际的硬件执行的pos
    uint32_t realPos = pos;

    // 单算子场景
    Model* mdl = Model_();
    COND_PROC(mdl == nullptr, return realPos;);

    // 非aclgraph场景
    Model* captureModel = GetCaptureFunc().getModelIfCapture(mdl);
    COND_PROC(captureModel == nullptr, return realPos;);

    if (IsSoftwareSqEnable() && GetCaptureFunc().isCaptureFinish(captureModel)) {
        uint32_t logicSqId = 0U;
        uint32_t hwPos = 0U;
        if (GetHwPosByPos(pos, logicSqId, hwPos)) {
            return hwPos;
        }

        RT_LOG(
            RT_LOG_EVENT, "no hwPos, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u", device_->Id_(),
            captureModel->Id_(), Id_(), pos);
    }

    return realPos;
}

uint32_t Stream::GetSqIdByPos(const uint32_t pos) const
{
    Model* mdl = Model_();
    if ((!IsSoftwareSqEnable()) || (!GetCaptureFunc().isCaptureFinish(mdl))) {
        return GetSqId();
    }

    uint32_t logicSqId = 0U;
    uint32_t hwPos = 0U;
    if (!GetHwPosByPos(pos, logicSqId, hwPos)) {
        RT_LOG(
            RT_LOG_WARNING, "no hwPos, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u", device_->Id_(),
            mdl->Id_(), Id_(), pos);
        return MAX_UINT32_NUM;
    }

    uint32_t rtsqId = MAX_UINT32_NUM;
    if ((device_->GetLogicSqManage()->GetRtsqIdByLogicSqId(logicSqId, rtsqId) != RT_ERROR_NONE)) {
        RT_LOG(
            RT_LOG_WARNING, "Get logicSq failed, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u, logic_sq_id=%u.",
            device_->Id_(), mdl->Id_(), Id_(), pos, logicSqId);
        return MAX_UINT32_NUM;
    }

    return rtsqId;
}

uint32_t Stream::GetSqDepthByPos(const uint32_t pos) const
{
    Model* mdl = Model_();
    if ((!IsSoftwareSqEnable()) || (!GetCaptureFunc().isCaptureFinish(mdl))) {
        return GetSqDepth();
    }

    uint32_t logicSqId = 0U;
    uint32_t hwPos = 0U;
    if (!GetHwPosByPos(pos, logicSqId, hwPos)) {
        RT_LOG(
            RT_LOG_WARNING, "no hwPos, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u", device_->Id_(),
            mdl->Id_(), Id_(), pos);
        return MAX_UINT32_NUM;
    }

    uint32_t sqDepth = MAX_UINT32_NUM;
    if ((device_->GetLogicSqManage()->GetSqDepthByLogicSqId(logicSqId, sqDepth) != RT_ERROR_NONE)) {
        RT_LOG(
            RT_LOG_WARNING, "Get logicSq failed, device_id=%u, model_id=%u, stream_id=%d, task_pos=%u, logic_sq_id=%u.",
            device_->Id_(), mdl->Id_(), Id_(), pos, logicSqId);
        return MAX_UINT32_NUM;
    }

    return sqDepth;
}

rtError_t Stream::AllocLogicCq(
    const bool isDisableThread, const bool starsFlag, StreamSqCqManage* const stmSqCqManage, const uint32_t drvFlag)
{
    if (!isDisableThread) {
        return RT_ERROR_NONE;
    }

    uint32_t logicCqId;
    bool isFastCq = false;
    const uint32_t devId = device_->Id_();
    const uint32_t tsId = device_->DevGetTsId();

    rtError_t error;
    if (dvppGrp_ == nullptr) {
        error = stmSqCqManage->AllocLogicCq(
            static_cast<uint32_t>(streamId_), needFastcqFlag_, logicCqId, isFastCq, true, drvFlag);
        ERROR_RETURN_MSG_INNER(error, "Failed to alloc logic cq, stream_id=%d.", streamId_);
        if (needFastcqFlag_ && (!isFastCq)) {
            RT_LOG(RT_LOG_DEBUG, "Failed to alloc fast logic cq, stream_id=%d.", streamId_);
            return RT_ERROR_STREAM_INVALID;
        }
    } else {
        logicCqId = dvppGrp_->getLogicCqId();
        RT_LOG(RT_LOG_DEBUG, "stream bind to dvpp grp, streamId_=%d, logicCq=%u.", streamId_, logicCqId);
    }

    if (starsFlag) {
        SetLogicalCqId(logicCqId);
        // stars need streamId binding logicCqId
        error =
            device_->Driver_()->StreamBindLogicCq(devId, tsId, static_cast<uint32_t>(streamId_), logicCqId, drvFlag);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to bind streamId and logicCqId, stream_id=%d, logicCq=%u.", streamId_, logicCqId);
    }
    RT_LOG(RT_LOG_DEBUG, "alloc logic cq success, stream_id=%d, logicCq=%u.", streamId_, logicCqId);

    return RT_ERROR_NONE;
}

// get taskId by rtsq head that has Finished
rtError_t Stream::GetLastTaskIdFromRtsq(uint32_t& lastTaskId)
{
    if (device_ == nullptr) {
        RT_LOG(RT_LOG_WARNING, "device is null, stream_id=%d", streamId_);
        return RT_ERROR_NONE;
    }
    uint16_t sqHead = 0U;
    const uint32_t sqId = GetSqId();
    const uint32_t tsId = device_->DevGetTsId();

    rtError_t error = device_->Driver_()->GetSqHead(device_->Id_(), tsId, sqId, sqHead);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Query sq head failed, retCode=%#x", static_cast<uint32_t>(error));

    // get taskId by position, sqHead is executing Currently, pos has been executed.
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    uint16_t pos = 0U;
    if (IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_STREAM_EXECUTED_POS_INIT_DOT_STATIC)) {
        pos = (sqHead == 0U) ? RT_MILAN_POSITION_NUM_MAX_MINIV3 : (sqHead - 1U);
    } else {
        pos = (sqHead == 0U) ? (GetSqDepth() - 1U) : (sqHead - 1U);
    }
    error = GetTaskIdByPos(pos, lastTaskId);
    lastTaskId = lastTaskId & 0xFFFFU;
    if ((error != RT_ERROR_NONE) && (sqHead != 0U)) {
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "GetTaskIdByPos fail, sqHead=%hu, retCode=%#x.", sqHead,
            static_cast<uint32_t>(error));
        return error;
    }
    return error;
}

rtError_t Stream::JudgeTaskFinish(uint16_t taskPos, bool& isFinished)
{
    UNUSED(taskPos);
    UNUSED(isFinished);
    return RT_ERROR_NONE;
}

rtError_t Stream::JudgeHeadTailPos(rtEventStatus_t* const status, uint16_t eventPos)
{
    COND_RETURN_WARN(device_ == nullptr, RT_ERROR_NONE, "device is null, stream_id=%d", streamId_);

    uint16_t sqHead = 0U;
    const uint32_t sqId = GetSqId();
    const uint32_t tsId = device_->DevGetTsId();
    const uint16_t sqTail = taskPosTail_.Value();
    const rtError_t error = device_->Driver_()->GetSqHead(device_->Id_(), tsId, sqId, sqHead);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Query sq head failed, retCode=%#x", static_cast<uint32_t>(error));
    if (sqHead < sqTail) {
        if (sqHead > eventPos || eventPos > sqTail) {
            *status = RT_EVENT_RECORDED;
        } else {
            *status = RT_EVENT_INIT;
        }
    } else if (sqHead > sqTail) {
        if (eventPos >= sqHead || eventPos < sqTail) {
            *status = RT_EVENT_INIT;
        } else {
            *status = RT_EVENT_RECORDED;
        }
    } else {
        *status = RT_EVENT_RECORDED;
    }
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, status=" RT_ENUM_LOG_FORMAT("%d") ", stream_id=%u, head=%u, tail=%u, pos=%u",
        device_->Id_(), RT_ENUM_LOG_VALUE(static_cast<int32_t>(*status), RtEventStatusToString(*status)), streamId_,
        sqHead, sqTail, eventPos);
    return RT_ERROR_NONE;
}

rtError_t Stream::GetLastFinishTaskId(const uint32_t taskId, uint32_t& currId, int32_t timeout)
{
    rtError_t errorCode = RT_ERROR_NONE;

    if (device_->IsStarsPlatform()) {
        errorCode = StarsWaitForTask(taskId, false, timeout);
        currId = taskId;
    } else {
        TaskInfo* eventRecordTsk = device_->GetTaskFactory()->GetTask(streamId_, static_cast<uint16_t>(taskId));
        if (eventRecordTsk == nullptr) {
            RT_LOG(RT_LOG_WARNING, "Get null task from stream_id=%d, task_id=%u", streamId_, taskId);
            errorCode = device_->QueryLatestTaskId(static_cast<uint32_t>(streamId_), currId);
            COND_RETURN_ERROR(
                errorCode != RT_ERROR_NONE, errorCode, "Query null Task status failed, retCode=%#x.",
                static_cast<uint32_t>(errorCode));
            return errorCode;
        }
        const uint64_t eventFlag = eventRecordTsk->u.eventRecordTaskInfo.event->GetEventFlag();
        if ((eventFlag & RT_EVENT_TIME_LINE) != 0U) {
            errorCode = WaitForTask(taskId, false, timeout);
            currId = taskId;
        } else {
            errorCode = device_->QueryLatestTaskId(static_cast<uint32_t>(streamId_), currId);
        }
        COND_RETURN_ERROR(
            errorCode != RT_ERROR_NONE, errorCode, "Query Task status failed, retCode=%#x.",
            static_cast<uint32_t>(errorCode));
    }
    return errorCode;
}

// dvpp rr task need 32 byte mem, addr align to 32 byte
// default align of DevMemAlloc is 4K(page size)
void* Stream::GetDvppRRTaskAddr(void)
{
    void* addr = dvppRRTaskAddr_.Value();
    if (addr != nullptr) {
        return addr;
    }

    const std::lock_guard<std::mutex> lock(dvppRRTaskAddrLock_);
    // Double check after acquiring the lock: a concurrent caller may have allocated meanwhile,
    // and allocating again would overwrite the pointer and leak the earlier device memory.
    addr = dvppRRTaskAddr_.Value();
    if (addr != nullptr) {
        return addr;
    }

    const rtError_t error = device_->Driver_()->DevMemAllocWithBackupFlag(
        &addr, DVPP_RR_WRITE_VALUE_LEN, RT_MEMORY_DEFAULT, device_->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to allocate device memory, stream_id=%d, size=%u bytes, retCode=%#x", streamId_,
            DVPP_RR_WRITE_VALUE_LEN, static_cast<uint32_t>(error));
        return nullptr;
    }

    dvppRRTaskAddr_.Set(addr);
    RT_LOG(RT_LOG_INFO, "stream_id=%d", streamId_);
    return addr;
}

rtError_t Stream::SetFailMode(const uint64_t mode)
{
    if (device_->IsStarsPlatform()) {
        SetFailureMode(mode);
        SetMode(GetMode() | (mode & STREAM_FAILURE_MODE_MASK));
        context_->SetCtxMode(STOP_ON_FAILURE);
        RT_LOG(RT_LOG_INFO, "stream_id=%d is updated from CONTINUE to STOP.", Id_());
        // stars no need to send task
        return RT_ERROR_NONE;
    }
    rtError_t errorCode = RT_ERROR_NONE;
    TaskInfo submitTask = {};
    rtError_t errorReason;

    TaskInfo* tsk = AllocTask(&submitTask, TS_TASK_TYPE_SET_STREAM_MODE, errorReason);
    NULL_PTR_RETURN_MSG(tsk, errorReason);

    (void)SetStreamModeTaskInit(tsk, mode);
    errorCode = device_->SubmitTask(tsk);
    ERROR_GOTO_MSG_INNER(
        errorCode, RECYCLE, "Submit set stream failure mode task failed, retCode=%#x.",
        static_cast<uint32_t>(errorCode));
    SetFailureMode(mode);
    SetMode(GetMode() | (mode & STREAM_FAILURE_MODE_MASK));
    context_->SetCtxMode(STOP_ON_FAILURE);
    RT_LOG(RT_LOG_INFO, "stream_id=%d is updated from CONTINUE to STOP.", Id_());
    return errorCode;
RECYCLE:
    (void)device_->GetTaskFactory()->Recycle(tsk);
    return errorCode;
}

void Stream::EnterFailureAbort()
{
    if (context_ == nullptr) {
        if (GetFailureMode() != STOP_ON_FAILURE) {
            return;
        }
    } else {
        const bool isSupportDecoupling = ((Model_() != nullptr) && (Model_()->IsSupportDecoupling()));
        const bool isNeedPushError = (IsSeparateSendAndRecycle() || isSupportDecoupling);
        if (isNeedPushError) {
            context_->PushContextErrMsg();
        }
        if (context_->GetCtxMode() != STOP_ON_FAILURE) {
            return;
        }
        if (context_->GetFailureError() == RT_ERROR_NONE) {
            // GetError 中会打印打屏日志， 如果是异步线程回收的信息，需要在给context置错之前push。
            const rtError_t err = GetError();
            if (isNeedPushError) {
                context_->PushContextErrMsg();
            }
            context_->SetFailureError(err);
        }
    }
    SetFailureMode(ABORT_ON_FAILURE);
    RT_LOG(RT_LOG_ERROR, "stream_id=%d enter failure abort.", Id_());
    if (!Runtime::Instance()->GetDisableThread()) {
        const std::lock_guard<std::mutex> eventTaskLock(eventTaskListLock_);
        for (auto& evtTsk : eventTaskList) {
            if ((evtTsk != nullptr) && (evtTsk->type == TS_TASK_TYPE_EVENT_RECORD) && (evtTsk->stream == this)) {
                RT_LOG(
                    RT_LOG_INFO, "stream_id=%u task_id=%u trigger event_id=%u.", Id_(), evtTsk->id,
                    evtTsk->u.eventRecordTaskInfo.eventid);
                TaskTriggerEvent(evtTsk);
            }
        }
        eventTaskList.clear();
    }
}
bool Stream::IsSeparateSendAndRecycle() const
{
    return device_->IsStarsPlatform() && device_->GetIsChipSupportRecycleThread() && !IsBindDvppGrp() &&
           !IsSoftwareSqEnable() && ((Flags() & (RT_STREAM_AICPU | RT_STREAM_CP_PROCESS_USE)) == 0U);
}

void Stream::EraseEventTask(TaskInfo* const tsk)
{
    if (Runtime::Instance()->GetDisableThread()) {
        return;
    }
    const std::lock_guard<std::mutex> eventTaskLock(eventTaskListLock_);
    if (tsk->type == TS_TASK_TYPE_EVENT_RECORD) {
        const auto it = eventTaskList.find(tsk);
        if (it == eventTaskList.end()) {
            return;
        }
        eventTaskList.erase(tsk);
        RT_LOG(
            RT_LOG_INFO, "stream_id=%d task_id=%u with event_id=%d is erased.", Id_(), tsk->id,
            tsk->u.eventRecordTaskInfo.eventid);
    }
}
void Stream::InsertEventTask(TaskInfo* const tsk)
{
    if (Runtime::Instance()->GetDisableThread()) {
        return;
    }
    if (GetFailureMode() == CONTINUE_ON_FAILURE) {
        return;
    }
    const std::lock_guard<std::mutex> eventTaskLock(eventTaskListLock_);
    if (tsk->type == TS_TASK_TYPE_EVENT_RECORD) {
        (void)eventTaskList.insert(tsk);
        RT_LOG(
            RT_LOG_INFO, "stream_id=%u task_id=%u with event_id=%d is inserted.", Id_(), tsk->id,
            tsk->u.eventRecordTaskInfo.eventid);
    }
}

bool Stream::AbortedStreamToFull() const
{
    if (taskPublicBuffSize_ < STREAM_TO_FULL_CNT) {
        return false;
    }
    if ((GetFailureMode() == ABORT_ON_FAILURE) && (GetPendingNum() >= (taskPublicBuffSize_ - STREAM_TO_FULL_CNT))) {
        return true;
    }
    return false;
}

void Stream::SetContextFailureCode()
{
    if (context_ != nullptr) {
        context_->SetFailureError(GetError());
    }
}

void Stream::DelPosToTaskIdMap(uint16_t pos) const
{
    const uint32_t rtsqDepth =
        (((flags_ & RT_STREAM_HUGE) != 0U) && (device_->GetDevProperties().maxTaskNumPerHugeStream != 0)) ?
            device_->GetDevProperties().maxTaskNumPerHugeStream :
            GetSqDepth();
    if (pos >= rtsqDepth) {
        return;
    }

    posToTaskIdMap_[pos] = MAX_UINT16_NUM;
}

bool Stream::IsExistCqe(void) const
{
    bool status = false;
    const uint32_t sqId = GetSqId();
    const uint32_t tsId = device_->DevGetTsId();

    /* 支持sq和stream动态绑定 */
    if (sqId == UINT32_MAX) {
        return false;
    }

    const rtError_t error = device_->Driver_()->GetCqeStatus(device_->Id_(), tsId, sqId, status);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_DEBUG, "Get cqe status failed, retCode=%#x.", error);
    }
    return status;
}

void Stream::AddTaskTag(const uint16_t taskId, const std::string& taskTag)
{
    const std::unique_lock<std::mutex> lk(taskIdToTaskTagMapMutex_);
    taskIdToTaskTagMap_[taskId] = taskTag;
}

void Stream::DelTaskTag(const uint16_t taskId)
{
    const std::unique_lock<std::mutex> lk(taskIdToTaskTagMapMutex_);
    (void)taskIdToTaskTagMap_.erase(taskId);
}

rtError_t Stream::GetStarsVersion()
{
    NULL_PTR_RETURN(device_, RT_ERROR_DEVICE_NULL);
    auto* const factory = device_->GetTaskFactory();

    TaskInfo taskSubmit = {};
    TaskInfo* tsk = &taskSubmit;
    Stream* stm = this;
    tsk->stream = stm;
    rtError_t error = RT_ERROR_TASK_NEW;
    if (taskResMang_ == nullptr) {
        tsk = factory->Alloc(stm, TS_TASK_TYPE_GET_STARS_VERSION, error);
        NULL_PTR_RETURN(tsk, error);
    }

    error = StarsVersionTaskInit(tsk);
    ERROR_GOTO(error, ERROR_TASK, "Failed to init get stars version task.");

    error = device_->SubmitTask(tsk);
    ERROR_GOTO(error, ERROR_TASK, "Failed to SubmitTask task.");
    error = stm->GetError();
    return error;
ERROR_TASK:
    (void)factory->Recycle(tsk);
    return error;
}

const std::string Stream::GetTaskTag(const uint16_t taskId)
{
    const std::unique_lock<std::mutex> lk(taskIdToTaskTagMapMutex_);
    auto iter = taskIdToTaskTagMap_.find(taskId);
    if (iter != taskIdToTaskTagMap_.end()) {
        return iter->second;
    }

    return "";
}

bool Stream::GetForceRecycleFlag(bool flag) const
{
    bool forceRecycleFlag =
        (flag || (GetFailureMode() == ABORT_ON_FAILURE)) || ((GetStreamStatus() != StreamStatus::NORMAL));
    if ((context_ != nullptr) && (context_->GetFailureError() != RT_ERROR_NONE)) {
        forceRecycleFlag = true;
    }
    return forceRecycleFlag;
}

rtError_t Stream::ModelTaskUpdate(
    const Stream* desStm, uint32_t desTaskId, void* devCopyMem, uint32_t tilingTabLen, rtMdlTaskUpdateInfo_t* para)
{
    NULL_PTR_RETURN(device_, RT_ERROR_DEVICE_NULL);

    TaskInfo taskSubmit = {};
    rtError_t errorReason = RT_ERROR_NONE;
    TaskInfo* tsk = AllocTask(&taskSubmit, TS_TASK_TYPE_MODEL_TASK_UPDATE, errorReason);
    NULL_PTR_RETURN_MSG(tsk, errorReason);

    auto* const factory = device_->GetTaskFactory();
    rtError_t error = ModelTaskUpdateInit(
        tsk, static_cast<uint16_t>(desStm->Id_()), desTaskId, static_cast<uint16_t>(Id_()), devCopyMem, tilingTabLen,
        para);
    COND_PROC(
        (error == RT_ERROR_DRV_IOCTRL),
        RT_LOG(RT_LOG_ERROR, "MemTranslate offset may be used up, please reduce IFA update task num."));

    ERROR_GOTO(error, ERROR_TASK, "Failed to init model update task. error=%d.", error);

    RT_LOG(RT_LOG_DEBUG, "SubmitTask streamId_=%u tsk->id=%u.", Id_(), tsk->id);
    error = device_->SubmitTask(tsk);
    ERROR_GOTO(error, ERROR_TASK, "Failed to submit model update task. error=%d.", error);

    return RT_ERROR_NONE;
ERROR_TASK:
    (void)factory->Recycle(tsk);
    return error;
}

void Stream::FreeOnlineProf() const
{
    rtError_t error;
    (void)Device_()->DevSetOnlineProfStart(false);
    if (onProfDeviceAddr_ != nullptr) {
        error = device_->Driver_()->DevMemFree(onProfDeviceAddr_, device_->Id_());
        COND_LOG_WARN(
            error != RT_ERROR_NONE, "Free online profiling memory deviceMem failed, retCode=%#x",
            static_cast<uint32_t>(error));
    }
    if (onProfHostRtAddr_ != nullptr) {
        error = device_->Driver_()->HostMemFree(onProfHostRtAddr_);
        COND_LOG_WARN(
            error != RT_ERROR_NONE, "Free online profiling memory hostRtMem failed, retCode=%#x",
            static_cast<uint32_t>(error));
    }
    if (onProfHostTsAddr_ != nullptr) {
        error = device_->Driver_()->HostMemFree(onProfHostTsAddr_);
        COND_LOG_WARN(
            error != RT_ERROR_NONE, "Free online profiling memory hostTsMem failed, retCode=%#x",
            static_cast<uint32_t>(error));
    }
}

void Stream::ResetStreamConstruct()
{
    lastTaskId_ = MAX_UINT16_NUM;
    checkTaskId_ = MAX_UINT32_NUM;
    (void)FreeOnlineProf();
    taskHead_ = 0U;
    taskTail_ = 0U;
    davinciTaskHead_ = 0U;
    davinciTaskTail_ = 0U;
    finishTaskId_ = MAX_UINT32_NUM;
    earlyRecycleTaskHead_ = 0U;
    taskIdFlipNum_.Set(0);
    recycleFlag_.Set(false);
    limitFlag_.Set(false);
    (void)memset_s(
        posToTaskIdMap_, posToTaskIdMapSize_ * sizeof(uint16_t), 0xFFU, posToTaskIdMapSize_ * sizeof(uint16_t));
    SetRecycleEndTaskId(MAX_UINT16_NUM);
    SetExecuteEndTaskId(static_cast<uint16_t>(MAX_UINT16_NUM));
    taskPosHead_.Set(0);
    taskPosTail_.Set(0);
    isNeedRecvCqe_ = false;
    cqePendingCnt_.Set(0U);
    needSync_ = false;
    lastRecyclePos_ = 0xFFFFU;
    pendingNum_.Set(0);
    sqTailPos_ = 0U;
    sqHeadPos_ = 0U;
    fftsMemAllocCnt = 0U;
    fftsMemFreeCnt = 0U;
    syncTimeout_ = -1;
    isForceRecycle_ = false;
    errCode_ = 0U;
    drvErr_ = 0U;
    failureMode_.Set(GetMode());
    SetStreamAsyncRecycleFlag(false);
    ClearErrorMessage();
    taskIdToTaskTagMap_.clear();
    latestConcernedTaskId.Set(MAX_UINT16_NUM);
    SetStopped(false);
    SetStreamStatus(StreamStatus::NORMAL);
    if (taskResMang_ != nullptr) {
        taskResMang_->ResetTaskRes();
    }
}

void Stream::ResetHostResourceForPersistentStream()
{
    ResetStreamConstruct();
    isModelComplete = false;
    delayRecycleTaskid_.clear();
    conditionTaskIds_.clear();
    taskPersistentHead_.Set(0U);
    taskPersistentTail_.Set(0U);
    (void)memset_s(taskPersistentBuff_, sizeof(taskPersistentBuff_), 0U, sizeof(taskPersistentBuff_));
    cacheTrackTaskid_.clear();
}

rtError_t Stream::ResClear(uint64_t timeout)
{
    // old sq stop and head == tail
    RT_LOG(
        RT_LOG_INFO, "stream_id=%d, pendingNum=%u, force recycle, recycle task begin.", streamId_, pendingNum_.Value());
    uint64_t tryCount = 0;
    constexpr uint64_t perDetectTimes = 1000U;
    const uint64_t startTime = ClockGetTimeUs();
    while (pendingNum_.Value() > 0U) {
        COND_RETURN_ERROR_MSG_INNER(
            (device_->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_DOWN)), RT_ERROR_DRV_ERR,
            "Device %u is unavailable, clear stream_id=%u.", device_->Id_(), streamId_);
        if (IsSeparateSendAndRecycle()) {
            isForceRecycle_ = true;
            SetNeedRecvCqeFlag(false);
            StreamRecycleLock();
            (void)device_->RecycleSeparatedStmByFinishedId(this, static_cast<uint16_t>(lastTaskId_));
            StreamRecycleUnlock();
        } else {
            StreamSyncLock();
            isForceRecycle_ = true;
            SetNeedRecvCqeFlag(false);
            uint32_t reclaimTaskId = UINT32_MAX;
            (void)device_->TaskReclaim(static_cast<uint32_t>(streamId_), false, reclaimTaskId);
            StreamSyncUnLock();
        }
        tryCount++;
        if (timeout > 0 && tryCount % perDetectTimes == 0) {
            const uint64_t timeCost = ClockGetTimeIntervalUs(startTime);
            COND_RETURN_ERROR_MSG_INNER(
                (timeCost > timeout), RT_ERROR_WAIT_TIMEOUT,
                "Task reclaim timeout, stream_id=%d, sq_id=%u, cq_id=%u, pendingNum=%u, timeout=%" PRIu64 "us.",
                streamId_, sqId_, cqId_, pendingNum_.Value(), timeout);
        }
    }
    rtError_t error = RT_ERROR_NONE;
    uint16_t* const execTimesSvm = GetExecutedTimesSvm();
    if (execTimesSvm != nullptr) {
        error = device_->Driver_()->MemSetSync(execTimesSvm, sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
    }
    // reconstruct will modify resHead and resTail, lock by recycleMutex_.
    StreamRecycleLock();
    ResetStreamConstruct();
    StreamRecycleUnlock();
    device_->GetTaskFactory()->ClearSerialVecId(this);
    if (isSupportASyncRecycle_) {
        device_->DelStreamFromMessageQueue(this);
    }
    RT_LOG(RT_LOG_INFO, "stream_id=%d, pendingNum=%u, recycle task end.", streamId_, pendingNum_.Value());
    return error;
}

void Stream::Destructor()
{
    if ((((flags_ & RT_STREAM_FORBIDDEN_DEFAULT) == 0U) && ((flags_ & RT_STREAM_AICPU) == 0U))) {
        device_->GetStreamSqCqManage()->DelStreamIdToStream(static_cast<uint32_t>(streamId_));
    }
    if (myself == nullptr) {
        delete this;
    } else {
        myself.reset();
    }
}

uint8_t Stream::GetGroupId() const
{
    uint8_t groupId = UNINIT_GROUP_ID;
    if (device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_GROUP_THREAD_LOCAL)) {
        const uint8_t tmpGroupId = InnerThreadLocalContainer::GetGroupId();
        groupId = (tmpGroupId != UNINIT_GROUP_ID) ? tmpGroupId : device_->GetGroupId();
    } else {
        groupId = device_->GetGroupId();
    }

    return groupId;
}

TaskInfo* Stream::HandleTaskGroupUpdate(tsTaskType_t taskType, UpdateTaskFlag flag, rtError_t& errorReason)
{
    if (flag != UpdateTaskFlag::SUPPORT) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1006, "Updating the task group",
            RtFmtMsg(
                "Task type %s(%u)", GetTaskDescByType(static_cast<uint32_t>(taskType)),
                static_cast<uint32_t>(taskType)),
            "Only tasks running on Cube Core or Vector Core support task group update");
        errorReason = RT_ERROR_TASK_NOT_SUPPORT;
        return nullptr;
    }
    TaskInfo* updateTask = nullptr;
    errorReason = GetCaptureFunc().updateTask(this, &updateTask);
    if (errorReason != RT_ERROR_NONE) {
        return nullptr;
    }
    return updateTask;
}

TaskInfo* Stream::AllocCaptureTask(tsTaskType_t taskType, uint32_t sqeNum, TaskInfo* pTask, rtError_t& errorReason)
{
    TaskInfo* captureTask = pTask;
    errorReason = GetCaptureFunc().allocCaptureTask(this, taskType, sqeNum, &captureTask);
    if (errorReason == RT_ERROR_STREAM_CAPTURE_EXIT) {
        return AllocNonCaptureTask(this, pTask, taskType, errorReason, sqeNum);
    }

    if (errorReason != RT_ERROR_NONE) {
        return nullptr;
    }
    return captureTask;
}

// pTask: stars v2 路径传 nullptr；stars v1 路径传 &submitTask（临时变量）, 不能为空
TaskInfo* Stream::AllocTask(
    TaskInfo* pTask, tsTaskType_t taskType, rtError_t& errorReason, uint32_t sqeNum, UpdateTaskFlag flag)
{
    errorReason = RT_ERROR_TASK_NEW;
    if (IsTaskGroupUpdate() && flag != UpdateTaskFlag::NOT_SUPPORT_AND_SKIP) {
        return HandleTaskGroupUpdate(taskType, flag, errorReason);
    }

    if (IsAutoSplitSq()) {
        TaskInfo* task = nullptr;
        errorReason = AllocAutoSplitTaskInfo(&task, this, sqeNum);
        return task;
    }

    if (GetCaptureStatus() != RT_STREAM_CAPTURE_STATUS_NONE) {
        return AllocCaptureTask(taskType, sqeNum, pTask, errorReason);
    }

    return AllocNonCaptureTask(this, pTask, taskType, errorReason, sqeNum);
}

rtError_t Stream::TaskReclaim(void)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t currId = UINT32_MAX;

    StreamSyncLock();
    error = device_->TaskReclaim(static_cast<uint32_t>(streamId_), false, currId);
    StreamSyncUnLock();
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Failed to reclaim the task, stream_id=%d, device_id=%u, retCode=%#x.", Id_(),
        device_->Id_(), error);
    return error;
}

bool Stream::IsStreamFull(const uint32_t head, const uint32_t tail, const uint32_t depth, const uint32_t addCnt)
{
    if ((tail < head) && (tail + addCnt >= head)) {
        return true;
    }
    if ((tail >= head) && (tail + addCnt >= depth) && (((tail + addCnt) % depth) >= head)) {
        return true;
    }
    return false;
}

void Stream::GetTaskEventIdOrNotifyId(TaskInfo* taskInfo, int32_t& eventId, uint32_t& notifyId, uint64_t& devAddr) const
{
    EventRecordTaskInfo* eventRecordTask = nullptr;
    EventWaitTaskInfo* eventWaitTask = nullptr;
    EventResetTaskInfo* eventResetTask = nullptr;
    NotifyWaitTaskInfo* notifyWaitTask = nullptr;
    NotifyRecordTaskInfo* notifyRecord = nullptr;
    MemWriteValueTaskInfo* memWriteValueTask = nullptr;
    MemWaitValueTaskInfo* memWaitValueTask = nullptr;

    switch (taskInfo->type) {
        case TS_TASK_TYPE_EVENT_RECORD:
            eventRecordTask = &(taskInfo->u.eventRecordTaskInfo);
            eventId = eventRecordTask->eventid;
            break;
        case TS_TASK_TYPE_STREAM_WAIT_EVENT:
            eventWaitTask = &(taskInfo->u.eventWaitTaskInfo);
            eventId = eventWaitTask->eventId;
            break;
        case TS_TASK_TYPE_EVENT_RESET:
            eventResetTask = &(taskInfo->u.eventResetTaskInfo);
            eventId = eventResetTask->eventid;
            break;
        case TS_TASK_TYPE_NOTIFY_WAIT:
            notifyWaitTask = &(taskInfo->u.notifywaitTask);
            notifyId = notifyWaitTask->notifyId;
            break;
        case TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT:
            notifyId = taskInfo->u.endGraphNotifyWaitTask.notifyId;
            break;
        case TS_TASK_TYPE_NOTIFY_RECORD:
            notifyRecord = &(taskInfo->u.notifyrecordTask);
            notifyId = notifyRecord->notifyId;
            break;
        case TS_TASK_TYPE_CAPTURE_RECORD:
        case TS_TASK_TYPE_MEM_WRITE_VALUE:
            memWriteValueTask = &taskInfo->u.memWriteValueTask;
            devAddr = memWriteValueTask->devAddr;
            break;
        case TS_TASK_TYPE_CAPTURE_WAIT:
        case TS_TASK_TYPE_MEM_WAIT_VALUE:
            memWaitValueTask = &taskInfo->u.memWaitValueTask;
            devAddr = memWaitValueTask->devAddr;
            break;

        default:
            break;
    }
}

rtError_t Stream::AllocAutoSplitSqAddr()
{
    rtError_t ret = RT_ERROR_NONE;
    const uint32_t deviceId = Context_()->Device_()->Id_();
    SqAddrMemoryOrder* sqAddrMemoryManage = Context_()->Device_()->GetSqAddrMemoryManage();
    COND_RETURN_ERROR(
        (sqAddrMemoryManage == nullptr), RT_ERROR_INVALID_VALUE, "sqAddrMemoryManage is null, device_id=%u.", deviceId);
    uint32_t sqeNum = GetDelayRecycleTaskSqeNum() + Device_()->GetDevProperties().expandStreamAdditionalSqeNum;

    // 按1k粒度向上取整
    uint32_t sqDepth = (sqeNum + SQE_DEPTH_1k - 1U) / SQE_DEPTH_1k * SQE_DEPTH_1k;
    sqDepth = sqDepth > STREAM_SQ_MAX_DEPTH ? STREAM_SQ_MAX_DEPTH : sqDepth;
    if (GetSqBaseAddr() == 0ULL) {
        const uint32_t allocMemSize = static_cast<uint32_t>(GetTaskSqeBytes(sqDepth));
        const uint32_t memOrderType = sqAddrMemoryManage->GetMemOrderTypeByMemSize(allocMemSize);
        uint64_t* sqBaseAddr = nullptr;
        ret = Context_()->Device_()->GetSqAddrMemoryManage()->AllocSqAddr(memOrderType, &sqBaseAddr);
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret,
            "AllocSqAddr failed. device_id=%u, stream_id=%d, "
            "retCode=%#x.",
            deviceId, Id_(), ret);

        SetSqMemOrderType(memOrderType);
        SetSqBaseAddr(RtPtrToValue(sqBaseAddr));
    }

    // stars v2要求sq深度必须是8的整数倍+1
    SetSqDepth(sqDepth - Device_()->GetDevProperties().expandStreamSqDepthAdapt);
    return ret;
}

bool Stream::StartModelDebugDotStream(ModelDebugTaskCursor& cursor) const
{
    if (!GetBindFlag()) {
        RT_LOG(RT_LOG_DEBUG, "non-model stream, device_id=%u, stream_id=%d.", device_->Id_(), Id_());
        return false;
    }
    cursor = CreateModelDebugTaskCursor();
    return true;
}

void Stream::LogModelDebugDotTask(TaskInfo* const task, const ModelDebugTaskCursor& cursor) const
{
    const uint16_t taskId = delayRecycleTaskid_[cursor.nextTask - 1U];
    int32_t eventId = INVALID_EVENT_ID;
    uint32_t notifyId = MAX_UINT32_NUM;
    uint64_t devAddr = MAX_UINT64_NUM;
    GetTaskEventIdOrNotifyId(task, eventId, notifyId, devAddr);

    if ((task->type == TS_TASK_TYPE_STREAM_ACTIVE) && task->u.streamactiveTask.isFlattenedOut) {
        return;
    }

    if (eventId != INVALID_EVENT_ID) {
        RT_LOG_MODEL_DOT(
            "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, event_id=%d.", device_->Id_(), Id_(), taskId,
            task->typeName, eventId);
        return;
    }

    if (notifyId != MAX_UINT32_NUM) {
        RT_LOG_MODEL_DOT(
            "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, notify_id=%u.", device_->Id_(), Id_(), taskId,
            task->typeName, notifyId);
        return;
    }

    if ((task->type == TS_TASK_TYPE_KERNEL_AICORE) || (task->type == TS_TASK_TYPE_KERNEL_AIVEC)) {
        std::string mixTypeName = "NO_MIX";
        const auto& aicTaskInfo = task->u.aicTaskInfo;
        const uint8_t mixType = (aicTaskInfo.kernel != nullptr) ? aicTaskInfo.kernel->GetMixType() : 0U;
        if (mixType == MIX_AIC || mixType == MIX_AIC_AIV_MAIN_AIC) {
            (void)mixTypeName.assign("MIX_AIC");
        } else if (mixType == MIX_AIV || mixType == MIX_AIC_AIV_MAIN_AIV) {
            (void)mixTypeName.assign("MIX_AIV");
        } else {
            ;
        }

        RT_LOG_MODEL_DOT(
            "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, mix_type=%s.", device_->Id_(), Id_(), taskId,
            task->typeName, mixTypeName.c_str());
        return;
    }

    RT_LOG_MODEL_DOT(
        "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s.", device_->Id_(), Id_(), taskId, task->typeName);
}

std::string Stream::TraceEventToJson(const TraceEvent& record)
{
    std::ostringstream oss;
    oss << "{";
    oss << "\"name\":\"" << record.name << "\",";
    oss << "\"pid\":\"" << record.pid << "\",";
    oss << "\"tid\":\"" << record.tid << "\",";
    oss << std::setprecision(std::numeric_limits<double>::max_digits10);
    oss << "\"ts\":" << record.ts << ",";
    oss << "\"dur\":" << record.dur << ",";
    oss << "\"ph\":\"" << record.ph << "\",";
    oss << "\"args\":{";
    oss << "\"Model Id\":" << record.args.modelId << ",";
    oss << "\"Stream Id\":" << record.args.streamId << ",";
    oss << "\"Task Id\":" << record.args.taskId << ",";
    oss << "\"Task Type\":\"" << record.args.taskType << "\"";
    if (!record.args.conditionalNodeType.empty()) {
        oss << ",\"Conditional node types\":\"" << record.args.conditionalNodeType << "\"";
        oss << ",\"Conditional node size\":" << record.args.conditionalNodeSize;
        oss << ",\"Sub model id\":\"" << record.args.subGraphIdList << "\"";
    }
    if (record.args.parentGraphId != MAX_UINT32_NUM) {
        oss << ",\"Parent model id\":" << record.args.parentGraphId;
    }
    if (!record.args.extendInfo.empty()) {
        oss << ",\"ExtendInfo\":\"" << EscapeJsonString(record.args.extendInfo) << "\"";
    }
    if (record.args.taskType.rfind("STREAM_ACTIVE", 0) == 0) {
        oss << ",\"Active Stream Id\":" << record.args.activeStreamId;
    }
    if (record.args.numBlocks != -1) {
        oss << ",\"Numblocks\":" << record.args.numBlocks;
    }
    if (record.args.taskType.rfind("KERNEL_MIX", 0) == 0) {
        oss << ",\"Task Ration\":" << record.args.taskRation;
    }
    if (record.args.schemMode != static_cast<int32_t>(RT_SCHEM_MODE_END)) {
        oss << ",\"Schem Mode\":" << record.args.schemMode;
    }
    if (record.args.argsSize != 0U) {
        oss << ",\"Kernel Args\":\"" << record.args.kernelArgs << "\"";
        oss << ",\"Kernel Args Size\":" << record.args.argsSize;
    }
    oss << "}";
    oss << "}";
    return oss.str();
}

std::string Stream::GetTaskTypeForMixKernel(const uint8_t mixType, const std::string& originTaskType) const
{
    switch (mixType) {
        case MIX_AIC:
        case MIX_AIC_AIV_MAIN_AIC:
            return "KERNEL_MIX_AIC";

        case MIX_AIV:
        case MIX_AIC_AIV_MAIN_AIV:
            return "KERNEL_MIX_AIV";

        default:
            return originTaskType;
    }
}

void Stream::FillTaskExtendInfo(const TaskInfo* task, TraceEvent& record) const
{
    record.args.extendInfo.clear();
    Model* mdl = Model_();
    if (mdl == nullptr) {
        return;
    }

    std::string extendInfo;
    const rtError_t ret = mdl->GetTaskExtendInfo(Id_(), GetTaskId(task), extendInfo);
    if (ret == RT_ERROR_NONE) {
        record.args.extendInfo = std::move(extendInfo);
    }
}

void Stream::SetTraceKernelArgs(const TaskInfo* const taskInfo, const uint16_t taskId, TraceArgs& args) const
{
    RT_LOG(
        RT_LOG_DEBUG, "Start to set trace kernel args, device_id=%u, stream_id=%d, taskId=%u.", device_->Id_(), Id_(),
        taskId);
    const AicTaskInfo* const aicTaskInfo = &(taskInfo->u.aicTaskInfo);
    // For SIMT tasks, skip the implicit header (sync counter + dim params) to trace only the user area
    const uint32_t simtOffset = aicTaskInfo->simtParamOffset;
    COND_RETURN_VOID(
        ((aicTaskInfo->comm.args == nullptr) || (aicTaskInfo->comm.argsSize <= simtOffset)),
        "Can't find kernel args! streamId=%d, taskId=%u", Id_(), taskId);
    const void* const deviceAddr = static_cast<const uint8_t*>(aicTaskInfo->comm.args) + simtOffset;
    const uint32_t argsSize = aicTaskInfo->comm.argsSize - simtOffset;

    std::vector<uint8_t> hostData(argsSize + 1U, 0U);
    const rtError_t error = device_->Driver_()->MemCopySync(
        &hostData[0U], static_cast<uint64_t>(argsSize + 1U), deviceAddr, static_cast<uint64_t>(argsSize),
        RT_MEMCPY_DEVICE_TO_HOST);
    COND_RETURN_VOID((error != RT_ERROR_NONE), "Call d2h memcpy failed! ret=%d", error);

    // placeHolder table from the merged cache, read under the graph update lock against a concurrent Set
    const uint32_t totalLen = argsSize / static_cast<uint32_t>(sizeof(uint64_t));
    CaptureModel* const captureModel = dynamic_cast<CaptureModel*>(Model_());
    if (captureModel != nullptr) {
        const std::lock_guard<std::mutex> graphUpdateLock(captureModel->GetGraphUpdateInfo().updateMutex);
        const rtPlaceHolderInfo_t* placeHolderArray = nullptr;
        size_t placeHolderNum = 0U;
        const TaskUpdateInfo* const updateInfo = taskInfo->updateInfo;
        if ((updateInfo != nullptr) && (updateInfo->latestParams.isValid == 1U)) {
            if (updateInfo->latestParams.type == RT_TASK_KERNEL) {
                const KernelTaskUpdateInfo& kernelUpdateInfo = updateInfo->latestParams.u.kernelUpdateParams;
                if (kernelUpdateInfo.argsType == RT_KERNEL_ARGS_HOST_BUFFER) {
                    placeHolderArray = kernelUpdateInfo.hostBuffer.placeHolderArray;
                    placeHolderNum = kernelUpdateInfo.hostBuffer.placeHolderNum;
                }
            } else if (updateInfo->latestParams.type == RT_TASK_SIMT_KERNEL) {
                const SimtKernelTaskUpdateInfo& kernelUpdateInfo = updateInfo->latestParams.u.simtKernelUpdateParams;
                if (kernelUpdateInfo.argsType == RT_KERNEL_ARGS_HOST_BUFFER) {
                    placeHolderArray = kernelUpdateInfo.hostBuffer.placeHolderArray;
                    placeHolderNum = kernelUpdateInfo.hostBuffer.placeHolderNum;
                }
            }
        }
        args.kernelArgs = BuildTraceArgsString(&hostData[0U], totalLen, placeHolderArray, placeHolderNum);
    } else { // non-capture model: no cached kernel args entry, annotate without placeholders
        args.kernelArgs = BuildTraceArgsString(&hostData[0U], totalLen, nullptr, 0U);
    }
    args.argsSize = argsSize;
}

void Stream::ConstructTraceEventFromTask(TaskInfo* const task, const uint32_t flags, TraceEvent& record) const
{
    std::string taskName;
    std::string taskType = (task->typeName != nullptr) ? task->typeName : "Unknown";
    if ((task->type == TS_TASK_TYPE_KERNEL_AICORE) || (task->type == TS_TASK_TYPE_KERNEL_AIVEC)) {
        AicTaskInfo* aicTaskInfo = &(task->u.aicTaskInfo);
        record.args.numBlocks = static_cast<int32_t>(aicTaskInfo->comm.dim);
        const Kernel* kernel = aicTaskInfo->kernel;
        record.args.taskRation = kernel->GetTaskRation();
        record.args.schemMode = static_cast<int32_t>(aicTaskInfo->schemMode);
        taskType = GetTaskTypeForMixKernel(kernel->GetMixType(), taskType);
        taskName = kernel->Name_();
        if ((flags & DEBUG_JSON_PRINT_VERBOSE) != 0U) {
            SetTraceKernelArgs(task, task->id, record.args);
        }
    } else if (task->type == TS_TASK_TYPE_KERNEL_AICPU) {
        AicpuTaskInfo* aicpuTaskInfo = &(task->u.aicpuTaskInfo);
        record.args.numBlocks = static_cast<int32_t>(aicpuTaskInfo->comm.dim);
        const Kernel* kernel = aicpuTaskInfo->kernel;
        std::string kernelName = (kernel != nullptr) ? kernel->GetCpuOpType() : "AICPU_KERNEL";
        taskName = (!kernelName.empty()) ? kernelName : "AICPU_KERNEL";
    } else if (task->type == TS_TASK_TYPE_STREAM_ACTIVE) {
        StreamActiveTaskInfo* streamActiveTaskInfo = &(task->u.streamactiveTask);
        record.args.activeStreamId = static_cast<int32_t>(streamActiveTaskInfo->activeStreamId);
        taskName = task->typeName;
    } else {
        taskName = task->typeName;
    }
    int32_t eventId = INVALID_EVENT_ID;
    uint32_t notifyId = MAX_UINT32_NUM;
    uint64_t devAddr = MAX_UINT64_NUM;
    GetTaskEventIdOrNotifyId(task, eventId, notifyId, devAddr);
    if (task->type == TS_TASK_TYPE_CAPTURE_CONDITION) {
        devAddr = RtPtrToValue(task->u.captureConditionTask.condHandle->GetDevAddr());
    }
    if (eventId != INVALID_EVENT_ID) {
        record.name = taskName + "_" + std::to_string(eventId);
    } else if (notifyId != MAX_UINT32_NUM) {
        record.name = taskName + "_" + std::to_string(notifyId);
    } else if (devAddr != MAX_UINT64_NUM) {
        record.name = taskName + "_" + std::to_string(devAddr);
    } else {
        record.name = taskName;
    }
    record.args.taskType = taskType;
    return;
}

ModelDebugTaskCursor Stream::CreateModelDebugTaskCursor() const { return {0U, delayRecycleTaskid_.size()}; }

TaskInfo* Stream::GetNextModelDebugTask(ModelDebugTaskCursor& cursor) const
{
    while (cursor.nextTask < cursor.endTask) {
        const uint16_t taskId = delayRecycleTaskid_[cursor.nextTask++];
        TaskInfo* const task = device_->GetTaskFactory()->GetTask(Id_(), taskId);
        if (task != nullptr) {
            return task;
        }
    }
    return nullptr;
}

double Stream::BuildModelDebugTraceEvent(TaskInfo* const task, const uint32_t flags, TraceEvent& record) const
{
    ConstructTraceEventFromTask(task, flags, record);
    record.args.taskId = task->id;
    FillTaskExtendInfo(task, record);
    if (record.args.taskType == "NOP") {
        record.dur = NOP_TASK_DURATION;
        return NOP_TASK_E2E_DURATION;
    }
    if (record.args.taskType.find("RECORD") != std::string::npos) {
        record.dur = RECORD_TASK_DURATION;
        return RECORD_TASK_E2E_DURATION;
    }
    if (record.args.taskType.find("WAIT") != std::string::npos) {
        record.dur = WAIT_TASK_DURATION;
        return WAIT_TASK_E2E_DURATION;
    }
    record.dur = DEFAULT_TASK_DURATION;
    return DEFAULT_TASK_E2E_DURATION;
}

static uint32_t GetTraceParentModelId(const Model* const model)
{
    if ((model != nullptr) && (model->GetModelType() == RT_MODEL_CAPTURE_MODEL)) {
        const CaptureModel* const captureModel = static_cast<const CaptureModel*>(model);
        if (captureModel->IsSubCaptureModel()) {
            const auto* inner = static_cast<const rtInnerObject*>(captureModel->GetCondHandle());
            const auto* parentHandle = static_cast<const CondHandle*>(inner->object);
            return parentHandle->GetParentModel()->Id_();
        }
    }
    return MAX_UINT32_NUM;
}

static void FillTraceConditionArgs(CondHandle& handle, TraceArgs& args)
{
    switch (handle.GetCondType()) {
        case RT_COND_TASK_TYPE_IF:
            args.conditionalNodeType = "IF";
            break;
        case RT_COND_TASK_TYPE_SWITCH:
            args.conditionalNodeType = "SWITCH";
            break;
        case RT_COND_TASK_TYPE_WHILE:
            args.conditionalNodeType = "WHILE";
            break;
        default:
            break;
    }
    args.conditionalNodeSize = handle.GetCondSize();
    for (const Model* const subModel : handle.GetSubCaptureModels()) {
        if (!args.subGraphIdList.empty()) {
            args.subGraphIdList += " ";
        }
        args.subGraphIdList += std::to_string(subModel->Id_());
    }
}

struct ModelTraceStreamFrame {
    ModelTraceStreamFrame(const Stream* const stm, const uint32_t id, const double ts, const size_t parentIndex)
        : stream(stm), modelId(id), startTs(ts), nextTaskTs(ts), endTs(ts), parentFrameIndex(parentIndex)
    {}

    const Stream* stream;
    uint32_t modelId;
    double startTs;
    double nextTaskTs;
    double endTs;
    size_t parentFrameIndex;
    size_t conditionRecordIndex = 0U;
    ModelDebugTaskCursor taskCursor{};
    bool started = false;
};

double Stream::CollectTraceEventsForModelStm(
    std::vector<TraceEvent>& recordArray, const uint32_t modelId, const double startTs, const uint32_t flags)
{
    const std::string pid = std::to_string(getpid()) + " ACL Graph";
    const double conditionGap = DEFAULT_TASK_E2E_DURATION - DEFAULT_TASK_DURATION;
    std::vector<ModelTraceStreamFrame> streamStack;
    streamStack.emplace_back(this, modelId, startTs, 0U);

    while (!streamStack.empty()) {
        ModelTraceStreamFrame& frame = streamStack.back();
        const Stream* const stream = frame.stream;
        if (!frame.started) {
            if (!stream->GetBindFlag()) {
                RT_LOG(
                    RT_LOG_DEBUG, "non-model stream, device_id=%u, stream_id=%d.", stream->device_->Id_(),
                    stream->Id_());
                streamStack.pop_back();
                continue;
            }
            frame.taskCursor = stream->CreateModelDebugTaskCursor();
            stream->LogModelDebugJsonStream(frame.taskCursor);
            frame.started = true;
        }

        TaskInfo* const task = stream->GetNextModelDebugTask(frame.taskCursor);
        if (task == nullptr) {
            const double span = frame.endTs - frame.startTs;
            const size_t parentFrameIndex = frame.parentFrameIndex;
            streamStack.pop_back();
            if (streamStack.empty()) {
                return span;
            }
            ModelTraceStreamFrame& parent = streamStack[parentFrameIndex];
            TraceEvent& condition = recordArray[parent.conditionRecordIndex];
            condition.dur = std::max(condition.dur, span);
            parent.endTs = condition.ts + condition.dur;
            parent.nextTaskTs = parent.endTs + conditionGap;
            continue;
        }
        // 时序图只展示最终执行序列，过滤已被平铺替换的源级联 Active。
        if ((task->type == TS_TASK_TYPE_STREAM_ACTIVE) && task->u.streamactiveTask.isFlattenedOut) {
            continue;
        }

        TraceEvent record = {};
        record.pid = pid;
        record.tid = "model" + std::to_string(frame.modelId) + "_stream" + std::to_string(stream->Id_());
        record.ph = "X";
        record.ts = frame.nextTaskTs;
        record.args.modelId = frame.modelId;
        record.args.streamId = stream->Id_();
        record.args.parentGraphId = GetTraceParentModelId(stream->Model_());
        const double taskStep = stream->BuildModelDebugTraceEvent(task, flags, record);
        if (task->type != TS_TASK_TYPE_CAPTURE_CONDITION) {
            frame.endTs = record.ts + record.dur;
            frame.nextTaskTs += taskStep;
            recordArray.emplace_back(std::move(record));
            continue;
        }

        CondHandle& handle = *task->u.captureConditionTask.condHandle;
        FillTraceConditionArgs(handle, record.args);
        record.dur = 0.0;
        const double branchStart = record.ts;
        frame.endTs = branchStart;
        frame.nextTaskTs = branchStart + conditionGap;
        frame.conditionRecordIndex = recordArray.size();
        recordArray.emplace_back(std::move(record));

        // Push in reverse order so the first branch and its first stream are visited first.
        const size_t parentFrameIndex = streamStack.size() - 1U;
        const auto& subModels = handle.GetSubCaptureModels();
        for (auto subModel = subModels.rbegin(); subModel != subModels.rend(); ++subModel) {
            const auto subStreams = (*subModel)->StreamList_();
            for (auto subStream = subStreams.rbegin(); subStream != subStreams.rend(); ++subStream) {
                streamStack.emplace_back(*subStream, (*subModel)->Id_(), branchStart, parentFrameIndex);
            }
        }
    }
    return 0.0;
}

rtError_t Stream::PackingTaskGroup(const TaskInfo* const task, const uint16_t streamId)
{
    return GetCaptureFunc().packingTaskGroup(this, task, streamId);
}

rtError_t Stream::UpdateTaskGroupStatus(const StreamTaskGroupStatus status)
{
    if (status == taskGroupStatus_) {
        return RT_ERROR_NONE;
    }
    if (status >= StreamTaskGroupStatus::BUTT) {
        return RT_ERROR_STREAM_TASKGRP_STATUS;
    }
    if ((status != StreamTaskGroupStatus::NONE) && (taskGroupStatus_ != StreamTaskGroupStatus::NONE)) {
        return RT_ERROR_STREAM_TASKGRP_STATUS;
    }
    taskGroupStatus_ = status;
    return RT_ERROR_NONE;
}

bool Stream::IsTaskGrouping(void) const { return (taskGroupStatus_ == StreamTaskGroupStatus::SAMPLE); }

void Stream::SetTaskGroupErrCode(const rtError_t errorCode) const
{
    GetCaptureFunc().setTaskGroupErrCode(this, errorCode);
}

void Stream::InsertResLimit(const rtDevResLimitType_t type, const uint32_t value)
{
    if (type < RT_DEV_RES_TYPE_MAX && type >= 0) {
        resLimitArray_[type] = value;
        resLimitFlag_[type] = true;
    }
}

void Stream::ResetResLimit(void)
{
    for (uint32_t i = 0; i < RT_DEV_RES_TYPE_MAX; i++) {
        resLimitArray_[i] = 0U;
        resLimitFlag_[i] = false;
    }
}

bool Stream::GetResLimitFlag(const rtDevResLimitType_t type) const
{
    if (type < RT_DEV_RES_TYPE_MAX && type >= 0) {
        return resLimitFlag_[type];
    }
    return false;
}

uint32_t Stream::GetResValue(const rtDevResLimitType_t type) const
{
    if (type < RT_DEV_RES_TYPE_MAX && type >= 0) {
        return resLimitArray_[type];
    }
    return 0U;
}

void Stream::RecycleModelDelayRecycleTask()
{
    if (bindFlag_.Value() == false) {
        RT_LOG(RT_LOG_WARNING, "This stream is not model stream.");
        return;
    }
    TaskFactory* factory = device_->GetTaskFactory();
    NULL_PTR_RETURN_DIRECTLY(factory);
    StreamLock();
    const ScopeGuard streamUnlock([this]() { StreamUnLock(); });
    for (const uint16_t taskId : delayRecycleTaskid_) {
        TaskInfo* recycleTask = factory->GetTask(streamId_, taskId);
        if (recycleTask == nullptr) {
            RT_LOG(RT_LOG_WARNING, "Cannot find task from the factory, stream_id=%d task_id=%u", streamId_, taskId);
            continue;
        }
        (void)device_->GetTaskFactory()->Recycle(recycleTask);
    }
    ResetHostResourceForPersistentStream();
    RT_LOG(RT_LOG_INFO, "Recycle all task finish, stream_id=%d", streamId_);
}

rtError_t Stream::StreamTaskClean(void)
{
    const uint32_t devId = device_->Id_();
    Driver* const devDrv = device_->Driver_();
    const uint32_t tsId = device_->DevGetTsId();
    bool enable = true;
    rtError_t error = devDrv->GetSqEnable(devId, tsId, sqId_, enable);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "Get sq enable status fail, drv devId=%u, tsId=%u, stream_id=%d, sq_id=%u",
        devId, tsId, streamId_, sqId_);
    COND_RETURN_ERROR_MSG_INNER(
        (enable != false), RT_ERROR_STREAM_INVALID,
        "During task cleaning, the SQ must be disabled, drv devId=%u, tsId=%u, stream_id=%d, sq_id=%u.", devId, tsId,
        streamId_, sqId_);
    RecycleModelDelayRecycleTask();
    // set head and tail to 0
    error = device_->Driver_()->SetSqTail(devId, tsId, sqId_, 0U);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "SetSqTail fail, retCode=%#x.", static_cast<uint32_t>(error));
    error = device_->Driver_()->SetSqHead(devId, tsId, sqId_, 0U);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "SetSqHead fail, retCode=%#x.", static_cast<uint32_t>(error));
    RT_LOG(RT_LOG_INFO, "stream task clean finish, stream_id=%d", streamId_);
    return error;
}

rtError_t Stream::ReBuildStreamId()
{
    rtError_t error = RT_ERROR_NONE;
    if (GetSqBaseAddr() != 0U) {
        streamSwitchInfo_[0].stream_id = UINT32_MAX;
        streamSwitchInfo_[0].sq_id = GetSqId();
        streamSwitchInfo_[0].sq_depth = GetSqDepth();
        streamSwitchInfo_[0].stream_mem = RtValueToPtr<void*>(GetSqBaseAddr());
        streamSwitchInfo_[0].ts_agent_flag = false;
        streamSwitchInfo_[0].by_pass_stream_id_flag = false;
        /* stream unbind sq */
        error = device_->Driver_()->SqSwitchStreamBatch(device_->Id_(), streamSwitchInfo_, 1U);
        if (error == RT_ERROR_DRV_NOT_SUPPORT) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1016, "Unbinding the stream from the SQ/CQ",
                "The driver does not support unbinding the stream from the SQ/CQ");
        }

        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "stream unbind sq failed, stream_id=%u, sq_id=%u, retCode=%#x.", Id_(),
            GetSqId(), static_cast<uint32_t>(error));
    }
    error = ReBuildDriverStreamResource();
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "free stream id and realloc stream id failed, stream_id=%u, retCode=%#x.",
        Id_(), static_cast<uint32_t>(error));

    if (GetSqBaseAddr() != 0ULL) {
        SqAddrMemoryOrder* sqAddrMemoryManage = device_->GetSqAddrMemoryManage();
        if (sqAddrMemoryManage != nullptr) {
            error = sqAddrMemoryManage->FreeSqAddr(RtValueToPtr<uint64_t*>(GetSqBaseAddr()), GetSqMemOrderType());
            COND_RETURN_ERROR(
                (error != RT_ERROR_NONE), error, "Free sq addr failed, stream_id=%d, retCode=%#x.", Id_(),
                static_cast<uint32_t>(error));
        }
    }
    SetSqBaseAddr(0ULL);
    SetSqDepth(STREAM_SQ_MAX_DEPTH);
    return error;
}

rtError_t Stream::UpdateSnapShotSqe()
{
    if (IsSoftwareSqEnable()) {
        return UpdateHostSqeForSnapshot();
    }
    return UpdateDeviceSqeForSnapshot();
}

rtError_t Stream::UpdateDeviceSqeForSnapshot()
{
    for (const uint16_t taskId : delayRecycleTaskid_) {
        TaskInfo* task = device_->GetTaskFactory()->GetTask(Id_(), taskId);
        NULL_PTR_RETURN_MSG(task, RT_ERROR_INVALID_VALUE);
        // 非software sq场景，需要更新Stream active任务的funcCall memory
        rtError_t error;
        switch (task->type) {
            case TS_TASK_TYPE_STREAM_ACTIVE: {
                error = UpdateStreamActiveTaskFuncCallForSnapshot(task);
                ERROR_RETURN(
                    error,
                    "Failed to update stream active task func call for snapshot, stream_id=%d, task_id=%u, ret=%#x.",
                    Id_(), task->id, error);
                break;
            }
            case TS_TASK_TYPE_MEMCPY: {
                if (task->u.memcpyAsyncTaskInfo.copyMethod != static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D) ||
                    !NeedUpdateMemcpyTaskInfoForSnapshot(task)) {
                    break;
                }
                error = UpdateMemcpyTaskInfoForSnapshot(task);
                ERROR_RETURN(error, "Failed to update memcpy dma for snapshot, task_id=%u, ret=%#x.", task->id, error);
                error = SubmitMemCpyAsyncTask(task);
                ERROR_RETURN(error, "Failed to update memcpy sqe for snapshot, task_id=%u, ret=%#x.", task->id, error);
                break;
            }
            case TS_TASK_TYPE_STREAM_SWITCH:
            case TS_TASK_TYPE_MODEL_TASK_UPDATE: {
                error = SubmitMemCpyAsyncTask(task);
                ERROR_RETURN(error, "Failed to update task, ret=%#x", error);
                break;
            }
            default:
                break;
        }
    }
    Stream* const stm = context_->GetCtrlSQStream();
    constexpr int32_t waitTimeout = 1000 * 60 * 10; // 超时等待十分钟
    const rtError_t error = stm->Synchronize(false, waitTimeout);
    ERROR_RETURN(error, "Synchronize failed, streamId=%u, retCode=%#x.", Id_(), error);
    return RT_ERROR_NONE;
}

rtError_t Stream::UpdateHostSqeForSnapshot()
{
    for (const uint16_t taskId : delayRecycleTaskid_) {
        TaskInfo* task = device_->GetTaskFactory()->GetTask(Id_(), taskId);
        NULL_PTR_RETURN_MSG(task, RT_ERROR_INVALID_VALUE);
        if (task->type != TS_TASK_TYPE_MEMCPY) {
            continue;
        }

        if (task->u.memcpyAsyncTaskInfo.copyMethod != static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D) ||
            !NeedUpdateMemcpyTaskInfoForSnapshot(task)) {
            continue;
        }

        rtError_t error = UpdateMemcpyTaskInfoForSnapshot(task);
        ERROR_RETURN(
            error, "Failed to update memcpy dma for software sq snapshot, task_id=%u, ret=%#x.", task->id, error);

        error = UpdateHostSqeBufferByTask(task);
        ERROR_RETURN(error, "Failed to rebuild memcpy host sqe for snapshot, task_id=%u, ret=%#x.", task->id, error);
    }
    return RT_ERROR_NONE;
}

rtError_t Stream::SubmitMemCpyAsyncTask(TaskInfo* const updateTask)
{
    void* sqeDeviceAddr = nullptr;
    rtError_t error = RT_ERROR_NONE;

    error = device_->Driver_()->DevMemAllocWithBackupFlag(
        &sqeDeviceAddr, SQE_SIZE_UNIT, RT_MEMORY_HBM, device_->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    COND_RETURN_ERROR_MSG_INNER(
        (error != RT_ERROR_NONE) || (sqeDeviceAddr == nullptr), error, "Failed to allocate device memory, retCode=%#x.",
        error);
    updateTask->stream->RecordDevMemAddr(sqeDeviceAddr);

    error = UpdateTaskH2DSubmit(updateTask, context_->GetCtrlSQStream(), sqeDeviceAddr);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "h2d task submit failed, ret=%d", error);

    error = UpdateTaskD2HSubmit(updateTask, sqeDeviceAddr, context_->GetCtrlSQStream());
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "d2h task submit failed, ret=%d", error);
    return RT_ERROR_NONE;
}

rtError_t Stream::StreamGetTasks(void** tasks, uint32_t* numTasks)
{
    RT_LOG(
        RT_LOG_INFO, "start to get all tasks in streams, streamId=%d, deviceId=%u, input numTasks=%u.", streamId_,
        device_->Id_(), *numTasks);
    std::vector<uint16_t> taskIdList;
    {
        StreamLock();
        const ScopeGuard stmUnlock([this]() { StreamUnLock(); });
        taskIdList = delayRecycleTaskid_;
    }
    const uint32_t capacity = *numTasks;
    uint32_t taskNum = 0U;
    TaskFactory* taskFactory = device_->GetTaskFactory();
    // 过滤内部任务，修正任务数量
    for (const uint16_t taskId : taskIdList) {
        TaskInfo* task = taskFactory->GetTask(streamId_, taskId);
        if (task == nullptr) {
            RT_LOG(
                RT_LOG_ERROR, "task is nullptr, device_id=%u, stream_id=%d, task_id=%u.", device_->Id_(), streamId_,
                taskId);
            return RT_ERROR_INVALID_VALUE;
        }
        if (task->taskOwner == static_cast<uint8_t>(TaskOwner::RT_TASK_INNER)) {
            continue;
        }
        if ((tasks != nullptr) && (taskNum < capacity)) {
            tasks[taskNum] = RtPtrToPtr<void*>(task);
        }
        ++taskNum;
    }
    if (tasks == nullptr) {
        *numTasks = taskNum;
        return RT_ERROR_NONE;
    }
    const uint32_t retTaskNum = std::min(capacity, taskNum);
    // 如果numTasks大于实际task数量，剩余空间填充null
    for (uint32_t i = retTaskNum; i < capacity; i++) {
        tasks[i] = nullptr;
    }
    *numTasks = retTaskNum;
    COND_RETURN_AND_MSG_OUTER(
        *numTasks < taskNum, RT_ERROR_INSUFFICIENT_INPUT_ARRAY, ErrorCode::EE1011, "Obtaining all tasks in a stream",
        *numTasks, "numTasks",
        "The array space is insufficient. The array size is less than the total number of tasks in model streams " +
            std::to_string(taskNum));
    RT_LOG(
        RT_LOG_INFO,
        "end to get all tasks in streams, streamId=%d, deviceId=%u, output numTasks=%u, streamNumTasks=%u.", streamId_,
        device_->Id_(), *numTasks, taskNum);
    return RT_ERROR_NONE;
}

void Stream::GetDelayRecycleTaskIdWithLock(std::vector<uint16_t>& taskIds)
{
    StreamLock();
    const ScopeGuard stmUnlock([this]() { StreamUnLock(); });
    taskIds = delayRecycleTaskid_;
}

rtError_t Stream::RestoreForSoftwareSq()
{
    RT_LOG(RT_LOG_INFO, "Begin restore capture stream, StreamId=%u.", Id_());
    const Device* dev = Device_();
    Driver* drv = dev->Driver_();
    const int32_t deviceId = dev->Id_();
    const uint32_t tsId = dev->DevGetTsId();
    constexpr uint32_t drvFlag = TSDRV_FLAG_SPECIFIED_CQ_ID;
    rtError_t error = RT_ERROR_NONE;

    // streamID 重申请
    if (!IsIdAllocByRuntime()) {
        error = drv->ReAllocResourceId(
            static_cast<uint32_t>(deviceId), tsId, priority_, static_cast<uint32_t>(streamId_), DRV_STREAM_ID);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Realloc stream id from driver failed, streamId=%d, deviceId=%u, ret=%d.",
            streamId_, deviceId, error);
    }

    // logicCqID 重申请
    if (logicalCqId_ != UINT32_MAX) {
        error = drv->LogicCqAllocateV2(deviceId, tsId, streamId_, logicalCqId_, IsBindDvppGrp(), drvFlag);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Alloc logicCq from driver failed, streamId=%u, logicCqId=%u, retCode=%d.",
            streamId_, logicalCqId_, error);
        error = drv->StreamBindLogicCq(deviceId, tsId, streamId_, logicalCqId_);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "Bind logicCq to stream failed, streamId=%d, deviceId=%u, logicCqId=%u, ret=%d.", streamId_, deviceId,
            logicalCqId_, error);
    }

    uint16_t* const execTimesSvm = GetExecutedTimesSvm();
    if (execTimesSvm != nullptr) {
        error = device_->Driver_()->MemSetSync(execTimesSvm, sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "MemSetSync stream executed times SVM failed, retCode=%#x.",
            static_cast<uint32_t>(error));
    }

    // SqId_恢复默认值、cqId_恢复默认值、sqRegVirtualAddr恢复默认值
    ResetSqCq();

    // sqDepth_恢复默认值
    SetSqDepth(STREAM_SQ_MAX_DEPTH);

    // sqAddr还回池子，并恢复为默认值
    if (sqAddr_ != 0U) {
        SqAddrMemoryOrder* sqAddrMemoryManage = dev->GetSqAddrMemoryManage();
        if (sqAddrMemoryManage != nullptr) {
            error = sqAddrMemoryManage->FreeSqAddr(RtValueToPtr<uint64_t*>(sqAddr_), sqMemOrderType_);
            COND_RETURN_ERROR(
                (error != RT_ERROR_NONE), error, "Free sq addr failed, streamId=%d, deviceId=%u, ret=%d.", streamId_,
                deviceId, error);
            SetSqBaseAddr(0ULL);
        }
    }

    return RT_ERROR_NONE;
}

void Stream::GetCurrentRunningTaskInfo(uint16_t& taskId, tsTaskType_t& taskType, const char_t*& taskTypeName) const
{
    taskId = MAX_UINT16_NUM;
    taskTypeName = "UNKNOWN";
    taskType = TS_TASK_TYPE_RESERVED;
    uint16_t sqHead = 0U;
    (void)device_->Driver_()->GetSqHead(device_->Id_(), device_->DevGetTsId(), sqId_, sqHead);
    const uint32_t taskPos = static_cast<uint32_t>(sqHead);

    if (IsSoftwareSqEnable() || IsAutoSplitSq() || !device_->IsDavidPlatform()) {
        if (taskPos < posToTaskIdMapSize_) {
            taskId = posToTaskIdMap_[taskPos];
        }
    } else {
        taskId = sqHead;
    }

    if (taskId == MAX_UINT16_NUM) {
        return;
    }

    TaskInfo* taskInfo = nullptr;
    if (taskResMang_ != nullptr) {
        taskInfo = taskResMang_->GetTaskInfo(taskId);
    }

    if (taskInfo != nullptr) {
        taskTypeName = taskInfo->typeName;
        taskType = taskInfo->type;
    }
}
rtError_t Stream::GetDevArgsAddr(
    const rtArgsEx_t* const argsInfo, void** const devArgsAddr, void** const argsHandle, const uint32_t logDeviceId)
{
    StarsArgLoaderResult result = {};
    const rtError_t error = LoadArgsInfo(argsInfo, false, &result, LoadPolicy::LP_NO_MIX);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error,
        "Failed to load args, stream_id=%d,"
        " retCode=%#x.",
        Id_(), error);

    *devArgsAddr = result.kerArgs;
    *argsHandle = result.handle;
    fftsMemAllocCnt++;
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, stream_id=%d, argSize=%u, hasTiling=%u, isNoNeedH2DCopy=%u, hand=%p", logDeviceId,
        Id_(), argsInfo->argsSize, argsInfo->hasTiling, argsInfo->isNoNeedH2DCopy, result.handle);
    if (CheckLogLevel(static_cast<int32_t>(RUNTIME), DLOG_INFO) == 0) {
        return error;
    }
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, stream_id=%d argSize=%u hand=%p", logDeviceId, Id_(), argsInfo->argsSize,
        result.handle);
    const uint32_t* const cmd = RtPtrToPtr<const uint32_t*, void*>(argsInfo->args);
    for (size_t i = 0UL; i < (argsInfo->argsSize) / sizeof(uint32_t); i++) {
        RT_LOG(RT_LOG_INFO, "args[%u]:%08x", i, cmd[i]);
    }
    return error;
}

void Stream::InsertLogicSqId(uint32_t logicSqId)
{
    const std::lock_guard<std::mutex> logicSqIdLock(logicSqIdLock_);
    logicSqIds_.insert(logicSqId);
}

void Stream::ClearLogicSqId(void)
{
    const std::lock_guard<std::mutex> logicSqIdLock(logicSqIdLock_);
    logicSqIds_.clear();
}

std::set<uint32_t> Stream::GetLogicSqIds() const
{
    const std::lock_guard<std::mutex> logicSqIdLock(logicSqIdLock_);
    return logicSqIds_;
}

} // namespace runtime
} // namespace cce
