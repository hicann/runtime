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
#include "stream_david.hpp"
#include "cnt_notify_res.hpp"
#include "runtime_task_manager.h"
#include "stream_sqcq_manage.hpp"
#include "runtime.hpp"
#include "context.hpp"
#include "device.hpp"
#include "npu_driver.hpp"
#include "task.hpp"
#include "memory_task.h"
#include "error_message_manage.hpp"
#include "dvpp_grp.hpp"
#include "thread_local_container.hpp"
#include "task_res_da.hpp"
#include "task_submit.hpp"
#include "task_david.hpp"
#include "task_recycle.hpp"
#include "maintenance_task.h"
#include "event_c.hpp"
#include "profiler_c.hpp"
#include "inner_thread_local.hpp"
#include "stream_c.hpp"
#include "stream_state_callback_manager.hpp"
#include "fusion_task.h"
#include "stream_task.h"
#include <thread>
#include "raw_device.hpp"
#include "aix_c.hpp"
#include "capture_func.hpp"
#include "capture_model_utils.hpp"
#include "cond_handle.hpp"
#include "kernel_utils.hpp"
#include "jetty_manager.h"

namespace cce {
namespace runtime {
TIMESTAMP_EXTERN(rtStreamCreate_AllocStreamSqCq);
TIMESTAMP_EXTERN(rtStreamCreate_AllocLogicCq);

DavidStream::DavidStream(Device* const dev, const uint32_t prio, const uint32_t stmFlags, DvppGrp* const dvppGrp)
    : Stream(dev, prio, stmFlags, dvppGrp)
{}

DavidStream::~DavidStream()
{
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        FinalizeDavidHostStateOnExit();
        return;
    }
    RecycleArgHandlesOnDestroy();

    if (GetSubscribeFlag() != StreamSubscribeFlag::SUBSCRIBE_NONE) {
        (void)rt->UnSubscribeReport(this);
    }
    if (device_ != nullptr) {
        if (!ReleaseDriverResourcesOnDestroy()) {
            return;
        }
        ResetHostStateOnDestroy();
    }
    ReleaseStreamTaskRes();
    DestroyArgRecycleList(static_cast<uint32_t>(argRecycleListSize_));
    DELETE_O(lastHalfRecord_);
    DELETE_A(taskPublicBuff_);
}

void DavidStream::RecycleArgHandlesOnDestroy()
{
    if (this->GetArgHandle() != nullptr) {
        this->ArgManagePtr()->RecycleDevLoader(this->GetArgHandle());
        this->SetArgHandle(nullptr);
    }
}

void DavidStream::ReleaseSqCqResourcesOnDestroy()
{
    if (((flags_ & RT_STREAM_PERSISTENT) != 0U) && (sqRegVirtualAddr_ != 0U)) {
        (void)device_->Driver_()->UnmapSqRegVirtualAddrBySqid(
            static_cast<int32_t>(device_->Id_()), device_->DevGetTsId(), sqId_);
    }
    sqRegVirtualAddr_ = 0U;

    if ((!NeedDelSelfStream()) && (Device_()->GetTaskFactory() != nullptr)) {
        device_->GetTaskFactory()->FreeStreamRes(streamId_);
    }

    if (dvppGrp_ != nullptr) {
        (void)device_->Driver_()->StreamUnBindLogicCq(
            device_->Id_(), device_->DevGetTsId(), static_cast<uint32_t>(streamId_), dvppGrp_->getLogicCqId());
    } else {
        (void)device_->GetStreamSqCqManage()->FreeLogicCq(static_cast<uint32_t>(streamId_));
    }

    void* const dvppRRTaskAddr = dvppRRTaskAddr_.Value();
    if (dvppRRTaskAddr != nullptr) {
        (void)device_->Driver_()->DevMemFree(dvppRRTaskAddr, device_->Id_());
        dvppRRTaskAddr_.Set(nullptr);
    }
}

bool DavidStream::ReleaseDriverResourcesOnDestroy()
{
    if ((device_->GetDevStatus() != RT_ERROR_NONE) && (this->GetBindFlag())) {
        RT_LOG(
            RT_LOG_WARNING,
            "Device fault and the model binds this stream, device_id=%u, stream_id=%d, "
            "Cannot delete.",
            device_->Id_(), streamId_);
        return false;
    }
    (void)FreeExecutedTimesSvm();
    ReleaseSqCqResourcesOnDestroy();

    {
        const std::lock_guard<std::mutex> notifyLock(cntNotifyInfoLock_);
        if (cntNotifyRes_ != nullptr) {
            (void)DestroyCrossEventSharedInfo(device_, cntNotifySharedInfo_);
            cntNotifyRes_->ReleaseOwner(); // owner 引用；归零则 NotifyIdFree + delete
            cntNotifyRes_ = nullptr;
        }
    }

    if (GetMemContainOverflowAddr() != nullptr) {
        (void)device_->Driver_()->DevMemFree(GetMemContainOverflowAddr(), device_->Id_());
        SetMemContainOverflowAddr(nullptr);
    }

    for (void* const addr : devTilingTblAddr) {
        RT_LOG(RT_LOG_INFO, "Id=%u, devCopyMem=%p", device_->Id_(), addr);
        (void)device_->Driver_()->DevMemFree(addr, device_->Id_());
    }
    return true;
}

void DavidStream::ResetHostStateOnDestroy()
{
    FreeStreamIdAndSqCq();
    ReleaseStreamArgRes();
    devTilingTblAddr.clear();
    streamResId = RTS_INVALID_RES_ID;
    SetContext(nullptr);
    device_ = nullptr;
    model_ = nullptr;
    dvppGrp_ = nullptr;
    cntNotifyRes_ = nullptr;
}

void DavidStream::FinalizeDavidHostStateOnExit()
{
    if (taskResMang_ != nullptr) {
        taskResMang_->ReleaseHostStateOnExit();
        DELETE_O(taskResMang_);
    }
    cntNotifyRes_ = nullptr;
}

rtError_t DavidStream::SkipTearDownOnExit(Device* const dev, int32_t stmId)
{
    UNUSED(stmId);
    if (dev != nullptr) {
        dev->DelStreamFromMessageQueue(this);
    }
    return RT_ERROR_NONE;
}

void DavidStream::TearDownAutoSplitSlaves()
{
    if (!(IsAutoSplitSq() && autoSplitCtx_ != nullptr && !IsSlaveStream())) {
        return;
    }
    for (Stream* slave : autoSplitCtx_->slaveStreams) {
        if (slave != nullptr) {
            (void)Context_()->TearDownStream(slave, true);
        }
    }
    autoSplitCtx_->slaveStreams.clear();
}

void DavidStream::WaitRecycleThreadProcDone()
{
    uint32_t tryWaitCnt = 0U;
    while (isRecycleThreadProc_) {
        (void)mmSleep(1U);
        // Wait RecycleThread done in 1.5s
        if ((tryWaitCnt++) > 1500U) {
            RT_LOG(RT_LOG_ERROR, "stream_id=%d, RecycleThread process over 1.5s.", streamId_);
            break;
        }
    }
}

void DavidStream::FreeStreamIdAndSqCq()
{
    DELETE_O(autoSplitCtx_);
    if (IsAutoSplitSq()) {
        const uint32_t sqId = GetSqId();
        const uint32_t cqId = GetCqId();
        ResetSqCq();
        if (GetSqBaseAddr() != 0U) {
            streamSwitchInfo_[0].stream_id = UINT32_MAX;
            streamSwitchInfo_[0].sq_id = sqId;
            streamSwitchInfo_[0].sq_depth = GetSqDepth();
            streamSwitchInfo_[0].stream_mem = RtValueToPtr<void*>(GetSqBaseAddr());
            streamSwitchInfo_[0].ts_agent_flag = false;
            streamSwitchInfo_[0].by_pass_stream_id_flag = false;
            /* stream unbind sq */
            (void)device_->Driver_()->SqSwitchStreamBatch(device_->Id_(), streamSwitchInfo_, 1U);
        }
        (void)device_->GetDeviceSqCqManage()->FreeSqCqToDrv(sqId, cqId);
    }
    DELETE_A(streamSwitchInfo_);
    FreeStreamId();
    if ((IsSoftwareSqEnable() || IsAutoSplitSq()) && (GetSqBaseAddr() != 0U)) {
        SqAddrMemoryOrder* sqAddrMemoryManage = device_->GetSqAddrMemoryManage();
        if (sqAddrMemoryManage != nullptr) {
            (void)sqAddrMemoryManage->FreeSqAddr(RtValueToPtr<uint64_t*>(GetSqBaseAddr()), GetSqMemOrderType());
        }
    }
    if (GetSqIdMemAddr() != 0UL) {
        device_->FreeSqIdMemAddr(GetSqIdMemAddr());
    }
}

rtError_t DavidStream::CreateStreamArgRes()
{
    if (Runtime::Instance()->GetConnectUbFlag()) {
        argManage_ = new (std::nothrow) UbArgManage(this);
    } else {
        argManage_ = new (std::nothrow) PcieArgManage(this);
    }
    COND_RETURN_AND_MSG_OUTER(argManage_ == nullptr, RT_ERROR_CALLOC, ErrorCode::EE1013, sizeof(UbArgManage), "new");

    if ((flags_ & RT_STREAM_FAST_LAUNCH) == 0U) {
        RT_LOG(
            RT_LOG_INFO, "Non-fast_launch stream does not alloc args res, stream_id=%d, flags=0x%x", streamId_, flags_);
        return RT_ERROR_NONE;
    }

    isHasArgPool_ = argManage_->CreateArgRes();
    return RT_ERROR_NONE;
}

rtError_t DavidStream::SubmitMaintenanceTask(
    const MtType type, bool isForceRecycle, int32_t targetStmId, const uint32_t logicCqId, bool terminal)
{
    (void)terminal;
    (void)logicCqId;
    TaskInfo* tsk = nullptr;
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = this;
    rtError_t error = CheckTaskCanSend(this);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check if task can be sent, stream_id=%d, target_stream_id=%d, retCode=%#x.", streamId_,
        targetStmId, static_cast<uint32_t>(error));
    StreamLock();
    tsk = AllocTask(nullptr, TS_TASK_TYPE_MAINTENANCE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(tsk == nullptr, error, StreamUnLock();
                                     ,
                                     "Failed to alloc task, stream_id=%d, target_stream_id=%d,"
                                     " retCode=%#x.",
                                     streamId_, targetStmId, static_cast<uint32_t>(error));
    pos = tsk->id;
    dstStm = tsk->stream;
    (void)MaintenanceTaskInit(tsk, type, static_cast<uint32_t>(targetStmId), isForceRecycle);
    tsk->isCqeNeedConcern = true;
    error = DavidSendTask(tsk, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(tsk); TaskRollBack(dstStm, pos); StreamUnLock();
                                , "Failed to submit task, retCode=%#x, stream_id=%d, target_stream_id=%d, pos=%u.",
                                static_cast<uint32_t>(error), streamId_, targetStmId, pos);
    StreamUnLock();
    const bool isNeedStreamSync = (tsk->isNeedStreamSync == 0U) ? false : true;
    error = SubmitTaskPostProc(dstStm, pos, isNeedStreamSync);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit task post-process, stream_id=%d, target_stream_id=%d, retCode=%#x.", streamId_,
        targetStmId, static_cast<uint32_t>(error));
    return error;
}

static void ProcessEventRecordTask(TaskInfo* taskInfo, int32_t& eventId, uint32_t& isCountNotify, uint32_t& countValue)
{
    DavidEventRecordTaskInfo* eventRecordTaskInfo = &(taskInfo->u.davidEventRecordTaskInfo);
    eventId = eventRecordTaskInfo->eventId;
    if (eventRecordTaskInfo->isCountNotify == 1U) {
        isCountNotify = 1U;
        countValue = eventRecordTaskInfo->countValue;
    }
}

static void ProcessEventWaitTask(TaskInfo* taskInfo, int32_t& eventId, uint32_t& isCountNotify, uint32_t& countValue)
{
    DavidEventWaitTaskInfo* eventWaitTaskInfo = &(taskInfo->u.davidEventWaitTaskInfo);
    eventId = eventWaitTaskInfo->eventId;
    if (eventWaitTaskInfo->isCountNotify == 1U) {
        isCountNotify = 1U;
        countValue = eventWaitTaskInfo->countValue;
    }
}

static void GetEventIdOrNotifyId(
    TaskInfo* taskInfo, int32_t& eventId, uint32_t& isCountNotify, uint32_t& countValue, uint32_t& notifyId,
    uint64_t& devAddr)
{
    DavidEventResetTaskInfo* eventResetTaskInfo = nullptr;
    NotifyWaitTaskInfo* notifyWaitTask = nullptr;
    NotifyRecordTaskInfo* notifyRecord = nullptr;
    MemWriteValueTaskInfo* memWriteValueTask = nullptr;
    MemWaitValueTaskInfo* memWaitValueTask = nullptr;

    switch (taskInfo->type) {
        case TS_TASK_TYPE_DAVID_EVENT_RECORD:
            ProcessEventRecordTask(taskInfo, eventId, isCountNotify, countValue);
            break;
        case TS_TASK_TYPE_DAVID_EVENT_WAIT:
            ProcessEventWaitTask(taskInfo, eventId, isCountNotify, countValue);
            break;
        case TS_TASK_TYPE_DAVID_EVENT_RESET:
            eventResetTaskInfo = &(taskInfo->u.davidEventResetTaskInfo);
            eventId = eventResetTaskInfo->eventId;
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
            memWriteValueTask = &(taskInfo->u.memWriteValueTask);
            devAddr = memWriteValueTask->devAddr;
            break;
        case TS_TASK_TYPE_CAPTURE_WAIT:
        case TS_TASK_TYPE_MEM_WAIT_VALUE:
            memWaitValueTask = &(taskInfo->u.memWaitValueTask);
            devAddr = memWaitValueTask->devAddr;
            break;
        default:
            break;
    }
}

bool DavidStream::StartModelDebugDotStream(ModelDebugTaskCursor& cursor) const
{
    if (!GetBindFlag()) {
        RT_LOG(RT_LOG_DEBUG, " device_id=%u, stream_id=%d.", device_->Id_(), Id_());
        return false;
    }
    cursor = CreateModelDebugTaskCursor();
    const uint16_t head = static_cast<uint16_t>(cursor.nextTask);
    const uint16_t tail = static_cast<uint16_t>(cursor.endTask);
    if (IsJsonDebugPrintActive()) {
        RT_LOG(RT_LOG_DEBUG, "stream_id=%d, head=%hu, tail=%hu.", Id_(), head, tail);
    } else {
        RT_LOG(RT_LOG_INFO, "stream_id=%d, head=%hu, tail=%hu.", Id_(), head, tail);
    }
    return true;
}

void DavidStream::LogModelDebugDotTask(TaskInfo* const task, const ModelDebugTaskCursor&) const
{
    int32_t eventId = INVALID_EVENT_ID;
    uint32_t notifyId = MAX_UINT32_NUM;
    uint32_t countValue = MAX_UINT32_NUM;
    uint32_t isCountNotify = 0U;
    uint64_t devAddr = MAX_UINT64_NUM;
    GetEventIdOrNotifyId(task, eventId, isCountNotify, countValue, notifyId, devAddr);

    if ((task->type == TS_TASK_TYPE_STREAM_ACTIVE) && task->u.streamactiveTask.isFlattenedOut) {
        return;
    }

    if (eventId != INVALID_EVENT_ID) {
        if (isCountNotify == 1U) {
            RT_LOG_MODEL_DOT(
                "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, event_id=%d, cnt_value=%u.", device_->Id_(),
                Id_(), task->id, task->typeName, eventId, countValue);
        } else {
            RT_LOG_MODEL_DOT(
                "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, event_id=%d.", device_->Id_(), Id_(), task->id,
                task->typeName, eventId);
        }
        return;
    }

    if (notifyId != MAX_UINT32_NUM) {
        RT_LOG_MODEL_DOT(
            "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, notify_id=%u.", device_->Id_(), Id_(), task->id,
            task->typeName, notifyId);
        return;
    }

    if (devAddr != MAX_UINT64_NUM) {
        RT_LOG_MODEL_DOT(
            "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, dev_addr=0x%llx.", device_->Id_(), Id_(), task->id,
            task->typeName, devAddr);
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
            "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s, mix_type=%s.", device_->Id_(), Id_(), task->id,
            task->typeName, mixTypeName.c_str());
        return;
    }

    RT_LOG_MODEL_DOT(
        "device_id=%u, stream_id=%d, task_id=%hu, task_type=%s.", device_->Id_(), Id_(), task->id, task->typeName);
}

ModelDebugTaskCursor DavidStream::CreateModelDebugTaskCursor() const
{
    uint16_t head = 0U;
    uint16_t tail = 0U;
    GetTaskQueueHeadTail(head, tail);
    return {head, tail};
}

TaskInfo* DavidStream::GetNextModelDebugTask(ModelDebugTaskCursor& cursor) const
{
    while (cursor.nextTask < cursor.endTask) {
        TaskInfo* const task =
            GetTaskInfo(Device_(), static_cast<uint32_t>(Id_()), static_cast<uint32_t>(cursor.nextTask));
        if (unlikely(task == nullptr)) {
            ++cursor.nextTask;
            continue;
        }
        const uint32_t taskSize = (IsSoftwareSqEnable() || IsAutoSplitSq()) ? 1U : task->sqeNum;
        cursor.nextTask = static_cast<uint32_t>(task->id) + taskSize;
        return task;
    }
    return nullptr;
}

void DavidStream::LogModelDebugJsonStream(const ModelDebugTaskCursor& cursor) const
{
    RT_LOG(
        RT_LOG_DEBUG, "Model debug json print, device_id=%u, stream_id=%d, head=%hu, tail=%hu.", device_->Id_(), Id_(),
        static_cast<uint16_t>(cursor.nextTask), static_cast<uint16_t>(cursor.endTask));
}

double DavidStream::BuildModelDebugTraceEvent(TaskInfo* const task, const uint32_t flags, TraceEvent& record) const
{
    std::string taskName;
    std::string taskType = (task->typeName != nullptr) ? task->typeName : "Unknown";
    const Kernel* kernel = nullptr;

    // 获取任务名称
    if ((task->type == TS_TASK_TYPE_KERNEL_AICORE) || (task->type == TS_TASK_TYPE_KERNEL_AIVEC)) {
        AicTaskInfo* aicTaskInfo = &(task->u.aicTaskInfo);
        kernel = aicTaskInfo->kernel;
        record.args.numBlocks = static_cast<int32_t>(aicTaskInfo->comm.dim);
        record.args.schemMode = static_cast<int32_t>(aicTaskInfo->schemMode);
        record.args.taskRation = (kernel != nullptr) ? static_cast<int32_t>(kernel->GetTaskRation()) : 0;
        std::string kernelNameStr = (kernel != nullptr) ? kernel->Name_() : "AICORE_KERNEL";
        taskName = kernelNameStr;
        if ((flags & DEBUG_JSON_PRINT_VERBOSE) != 0U) {
            SetTraceKernelArgs(task, task->id, record.args);
        }
    } else if (task->type == TS_TASK_TYPE_KERNEL_AICPU) {
        AicpuTaskInfo* aicpuTaskInfo = &(task->u.aicpuTaskInfo);
        record.args.numBlocks = static_cast<int32_t>(aicpuTaskInfo->comm.dim);
        kernel = aicpuTaskInfo->kernel;
        std::string kernelName = (kernel != nullptr) ? kernel->GetCpuOpType() : "AICPU_KERNEL";
        taskName = (!kernelName.empty()) ? kernelName : "AICPU_KERNEL";
    } else if (task->type == TS_TASK_TYPE_FUSION_KERNEL) {
        FusionTaskInfo* fusionTaskInfo = &(task->u.fusionKernelTask);
        taskName = BuildFusionKernelTaskName(fusionTaskInfo);
    } else {
        taskName = task->typeName;
    }

    // 获取事件ID和通知ID
    int32_t eventId = INVALID_EVENT_ID;
    uint32_t notifyId = MAX_UINT32_NUM;
    uint32_t countValue = MAX_UINT32_NUM;
    uint32_t isCountNotify = 0U;
    uint64_t devAddr = MAX_UINT64_NUM;
    GetEventIdOrNotifyId(task, eventId, isCountNotify, countValue, notifyId, devAddr);
    if (task->type == TS_TASK_TYPE_CAPTURE_CONDITION) {
        devAddr = RtPtrToValue(task->u.captureConditionTask.condHandle->GetDevAddr());
    }

    // 构建完整的任务名称
    if (eventId != INVALID_EVENT_ID) {
        if (isCountNotify == 1U) {
            taskName += "_" + std::to_string(eventId) + "_" + std::to_string(countValue);
        } else {
            taskName += "_" + std::to_string(eventId);
        }
    } else if (notifyId != MAX_UINT32_NUM) {
        taskName += "_" + std::to_string(notifyId);
    } else if (devAddr != MAX_UINT64_NUM) {
        taskName += "_" + std::to_string(devAddr);
    } else {
        // no op
    }
    record.name = taskName;
    record.args.taskId = task->id;
    record.args.taskType = taskType;
    FillTaskExtendInfo(task, record);
    record.dur = DEFAULT_TASK_DURATION;
    return static_cast<double>(DEFAULT_TASK_E2E_DURATION);
}

rtError_t DavidStream::TearDown(const bool terminal, bool flag)
{
    (void)terminal;
    Stream* exeStream = this;
    Device* const dev = device_;
    const int32_t stmId = streamId_;
    uint16_t head = 0U;
    uint16_t tail = 0U;
    rtError_t error = RT_ERROR_NONE;
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        return SkipTearDownOnExit(dev, stmId);
    }

    TearDownAutoSplitSlaves();

    if ((flags_ & RT_STREAM_PERSISTENT) != 0U) {
        RecycleModelBindStreamAllTask(this, false);
        return RT_ERROR_NONE;
    }

    if (taskResMang_ == nullptr) {
        return RT_ERROR_NONE;
    }
    taskResMang_->GetHeadTail(head, tail);
    bool isForceRecycle = GetForceRecycleFlag(flag);
    if (isForceRecycle) {
        exeStream = dev->GetCtrlSQStream(dev->PrimaryStream_());
        if (this == exeStream) {
            isForceRecycle = false;
        }
        isForceRecycle_ = isForceRecycle;
    }
    const uint64_t failureMode = GetFailureMode();
    RT_LOG(
        RT_LOG_INFO,
        "stream_id=%d, sq_id=%u, head=%hu, tail=%hu, isForceRecycle=%d, flag=%d, "
        "failMode=" RT_ENUM_LOG_FORMAT("%" PRIu64) ".",
        stmId, sqId_, head, tail, isForceRecycle, flag,
        RT_ENUM_LOG_VALUE(failureMode, StreamFailureModeLogToString(failureMode)));
    if (!taskResMang_->IsEmpty()) {
        COND_RETURN_AND_MSG_OUTER(
            IsStopped() && !isForceRecycle, RT_ERROR_STREAM_STOPPED, ErrorCode::EE1018, "Destroying a stream",
            RtFmtMsg(
                "Stream (stream_id=%d) is stopped and has unfinished tasks. Call aclrtStreamAbort to clean up tasks "
                "and restore the stream before destroying it",
                stmId));
        NULL_PTR_RETURN_MSG(exeStream, RT_ERROR_STREAM_NULL);
        (void)static_cast<DavidStream*>(exeStream)->SubmitMaintenanceTask(
            MT_STREAM_RECYCLE_TASK, isForceRecycle, stmId);
    }

    bool hasSubmittedForceRecycle = isForceRecycle;
    while ((!taskResMang_->IsEmpty()) && (device_->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_NORMAL))) {
        if (abortStatus_ == RT_ERROR_DEVICE_TASK_ABORT) {
            RT_LOG(RT_LOG_WARNING, "stream is aborted, stream_id=%d, pendingNum=%d.", stmId, pendingNum_.Value());
            break;
        }
        isForceRecycle = GetForceRecycleFlag(flag);
        if (isForceRecycle) {
            exeStream = dev->GetCtrlSQStream(dev->PrimaryStream_());
            if (this == exeStream) {
                isForceRecycle = false;
            }
            isForceRecycle_ = isForceRecycle;
        }
        COND_RETURN_AND_MSG_OUTER(
            IsStopped() && !isForceRecycle, RT_ERROR_STREAM_STOPPED, ErrorCode::EE1018, "Destroying a stream",
            RtFmtMsg(
                "Stream (stream_id=%d) is stopped and has unfinished tasks. Call aclrtStreamAbort to clean up tasks "
                "and restore the stream before destroying it",
                stmId));
        if (isForceRecycle && !hasSubmittedForceRecycle) {
            NULL_PTR_RETURN_MSG(exeStream, RT_ERROR_STREAM_NULL);
            error = static_cast<DavidStream*>(exeStream)->SubmitMaintenanceTask(
                MT_STREAM_RECYCLE_TASK, isForceRecycle, stmId);
            if (error != RT_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_WARNING,
                    "Failed to submit force stream recycle task, execute_stream_id=%d, target_stream_id=%d, "
                    "retCode=%#x. Continue tearing down the stream.",
                    exeStream->Id_(), stmId, static_cast<uint32_t>(error));
            }
            hasSubmittedForceRecycle = true;
        }

        StreamSyncLock();
        taskResMang_->GetHeadTail(head, tail);
        RT_LOG(
            RT_LOG_DEBUG, "recycling stream_id=%d, head=%hu, tail=%hu, isForceRecycle=%u.", stmId, head, tail,
            isForceRecycle);
        (void)TaskReclaimByStream(this, false);
        StreamSyncUnLock();
    }

    RawDevice* const rawDev = dynamic_cast<RawDevice*>(device_);
    rawDev->PollEndGraphNotifyInfo();

    dev->DelStreamFromMessageQueue(this);
    WaitRecycleThreadProcDone();
    if ((!isRecycleThreadProc_) && (argRecycleListHead_ != argRecycleListTail_)) {
        ProcArgRecycleList();
    }
    return RT_ERROR_NONE;
}

rtError_t DavidStream::SetupByFlagAndCheck(void)
{
    rtError_t error = RT_ERROR_NONE;
    error = CreateStreamTaskRes();
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, RT_ERROR_STREAM_NEW, "Failed to create stream task res, stream_id=%d, retCode=%#x.",
        streamId_, static_cast<uint32_t>(error));
    taskPublicBuffSize_ = GetSqDepth();
    taskPublicBuff_ = new (std::nothrow) uint32_t[taskPublicBuffSize_];
    COND_RETURN_AND_MSG_OUTER(
        taskPublicBuff_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(uint32_t) * taskPublicBuffSize_,
        "new");
    error = CreateArgRecycleList(static_cast<uint32_t>(taskPublicBuffSize_));
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, RT_ERROR_STREAM_NEW,
        "Failed to create args recycle list, stream_id=%d, size=%u, retCode=%#x.", streamId_, taskPublicBuffSize_,
        static_cast<uint32_t>(error));
    error = CreateStreamArgRes();
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Failed to create stream args res, stream_id=%d, retCode=%#x.", streamId_,
        static_cast<uint32_t>(error));

    error = CheckGroup();
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

    if ((flags_ & RT_STREAM_FORBIDDEN_DEFAULT) != 0U) {
        streamId_ = static_cast<int32_t>(MAX_INT32_NUM);
        RT_LOG(RT_LOG_DEBUG, "create a forbidden stream, stream_id=%u", streamId_);
        return RT_ERROR_NONE;
    }
    if ((flags_ & RT_STREAM_AICPU) != 0U) {
        error = Runtime::Instance()->AllocAiCpuStreamId(streamId_);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to alloc aicpu stream id, retCode=%#x, stream_id=%d.", static_cast<uint32_t>(error),
            streamId_);
        return RT_ERROR_NONE; // AiCpuStream not participate in scheduling
    }

    if ((flags_ & RT_STREAM_OVERFLOW) != 0U) {
        SetOverflowSwitch(true);
    }
    error = AllocStreamId();
    ERROR_RETURN(error, "Failed to alloc stream id, retCode=%#x.", static_cast<uint32_t>(error));
    RT_LOG(RT_LOG_DEBUG, "Alloc stream, stream_id=%d", streamId_);
    this->taskResMang_->streamId_ = streamId_;
    SetSatMode(device_->GetSatMode());

    /**** alloc sq cq id *****/
    uint64_t sqAddr = 0ULL;
    const auto stmSqCqManage = RtPtrToUnConstPtr<StreamSqCqManage*>(device_->GetStreamSqCqManage());
    error = stmSqCqManage->AllocDavidStreamSqCq(this, priority_, 0U, sqId_, cqId_, sqAddr);
    if (error == RT_ERROR_DRV_NO_RESOURCES) {
        DeviceSqCqPool* sqcqPool = device_->GetDeviceSqCqManage();
        if ((sqcqPool->GetSqCqPoolFreeResNum() == 0U) && (Context_() != nullptr)) {
            (void)Context_()->TryRecycleModelResource(1U, 0U, nullptr);
        }

        if ((sqcqPool != nullptr) && (sqcqPool->GetSqCqPoolFreeResNum() != 0U)) {
            if (sqcqPool->TryFreeSqCqToDrv() == RT_ERROR_NONE) {
                error = stmSqCqManage->AllocDavidStreamSqCq(this, priority_, 0U, sqId_, cqId_, sqAddr);
            }
        }
    }

    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "[SqCqManage]Alloc sq cq fail, stream_id=%d, retCode=%#x.", streamId_,
            static_cast<uint32_t>(error));
        if ((error == RT_ERROR_DRV_NO_RESOURCES) || (error == RT_ERROR_DEVICE_SQCQ_POOL_RESOURCE_FULL)) {
            RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1023, "Alloc Stream resource", "Too many streams are created");
        }
        return error;
    }
    SetSqBaseAddr(sqAddr);
    RT_LOG(RT_LOG_DEBUG, "[StreamSetup]alloc sq cq success: stream_id=%d, sqId=%u, cqId=%u", streamId_, sqId_, cqId_);

    error = AllocLogicCq(true, true, stmSqCqManage);
    TIMESTAMP_END(rtStreamCreate_AllocLogicCq);
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

    if ((flags_ & RT_STREAM_PERSISTENT) != 0U) {
        error = AllocExecutedTimesSvm();
        ERROR_RETURN_MSG_INNER(
            error, "Failed to alloc svm for executed times, stream_id=%d, retCode=%#x.", streamId_,
            static_cast<uint32_t>(error));
        uint32_t addrLen = 0U;
        error = device_->Driver_()->GetSqRegVirtualAddrBySqid(
            static_cast<int32_t>(device_->Id_()), device_->DevGetTsId(), sqId_, &sqRegVirtualAddr_, &addrLen);
        ERROR_RETURN(
            error, "Failed to get sq reg virtual addr, deviceId=%u, sqId=%u, retCode=%#x.", device_->Id_(), sqId_,
            static_cast<uint32_t>(error));
        RT_LOG(RT_LOG_INFO, "Successfully got sq=%u sq reg virtual addr length=%u.", sqId_, addrLen);
        error = SetSqRegVirtualAddrToDevice(sqRegVirtualAddr_);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to set sq virtual addr to device, sqId=%u, retCode=%#x.", sqId_,
            static_cast<uint32_t>(error));
    }

    return RT_ERROR_NONE;
}

rtError_t DavidStream::Setup()
{
    rtError_t error = SetupByFlagAndCheck();
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    SetMaxTaskId(true);
    ClearFlowCtrlFlag();

    error = EschedManage(true);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    InitEmbeddedInnerHandle<Stream>(this);
    RT_LOG(
        RT_LOG_INFO, "stream setup end, stream_id=%d, sq_id=%u, cq_id=%u, device_id=%u, isHasArgPool_=%d, flag=%u.",
        streamId_, sqId_, cqId_, device_->Id_(), isHasArgPool_, flags_);
    StreamStateCallbackManager::Instance().Notify(this, true);
    return RT_ERROR_NONE;
}

rtError_t DavidStream::AddTaskToList(const TaskInfo* const tsk)
{
    if (tsk->needPostProc == true) {
        const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
        const uint32_t tail = (publicQueueTail_ + 1U) % taskPublicBuffSize_;
        if (unlikely(publicQueueHead_ == tail)) {
            RT_LOG(
                RT_LOG_WARNING, "task public buff full, stream_id=%d, task_id=%hu, head=%u, tail=%u", streamId_,
                tsk->id, publicQueueHead_, publicQueueTail_);
            return RT_ERROR_STREAM_FULL;
        }
        taskPublicBuff_[publicQueueTail_ % taskPublicBuffSize_] = tsk->id;
        publicQueueTail_ = tail;
        RT_LOG(
            RT_LOG_INFO,
            "public task, stream_id=%d, task_id=%hu, task_type=%d (%s), head=%u, "
            "tail=%u",
            streamId_, tsk->id, static_cast<int32_t>(tsk->type), tsk->typeName, publicQueueHead_, publicQueueTail_);
    }

    return RT_ERROR_NONE;
}

void DavidStream::RecordPosToTaskIdMap(TaskInfo* const tsk, const uint32_t sendSqeNum)
{
    const uint32_t rtsqDepth = GetSqDepth();
    // 正常不会翻转，申请task的地方，如果task超规格会申请级联流
    const uint32_t posTail = taskPersistentTail_.Value();
    const uint32_t newPosTail = (posTail + sendSqeNum) % rtsqDepth;
    taskPersistentTail_.Set(newPosTail);

    posToTaskIdMapLock_.lock();
    for (uint32_t i = 0U; i < sendSqeNum; ++i) {
        posToTaskIdMap_[((posTail + i) % rtsqDepth)] = tsk->id;
    }
    posToTaskIdMapLock_.unlock();
    tsk->pos = posTail;
    return;
}

rtError_t DavidStream::StarsAddTaskToStream(TaskInfo* const tsk, const uint32_t sendSqeNum)
{
    NULL_PTR_RETURN_MSG(tsk, RT_ERROR_TASK_NULL);
    if (!GetBindFlag() && !IsAutoSplitSq()) {
        const rtError_t ret = AddTaskToList(tsk);
        if (ret != RT_ERROR_NONE) {
            return ret;
        }
    } else {
        const rtError_t ret = PackingTaskGroup(tsk, static_cast<uint16_t>(streamId_));
        COND_PROC_RETURN_ERROR(ret != RT_ERROR_NONE, ret, SetTaskGroupErrCode(ret);
                               , "Failed to pack task group, stream_id=%d, task_id=%hu.", streamId_, tsk->id);
        if ((this->Model_() != nullptr) && (tsk->type != TS_TASK_TYPE_MODEL_MAINTAINCE)) {
            this->Model_()->SetKernelTaskId(Runtime::Instance()->GetModelTaskId(*tsk), GetExposedStreamId());
        }
        delayRecycleTaskid_.push_back(tsk->id);

        Model* model = tsk->stream->Model_();
        if ((model != nullptr) && (model->GetModelType() == RT_MODEL_CAPTURE_MODEL)) {
            tsk->modelSeqId = GetCaptureFunc().generateSeqId(model);
            RT_LOG(
                RT_LOG_INFO, "device_id=%u, stream_id=%d, task_id=%hu, sequence id=%u.", tsk->stream->Device_()->Id_(),
                streamId_, tsk->id, tsk->modelSeqId);
        }
    }
    RT_LOG(
        RT_LOG_INFO,
        "%s stream, stream_id=%d, task_id=%hu, task_sn=%u, type=%d(%s), "
        "sqe_num=%u, device_id=%u",
        GetBindFlag() ? "model" : "single-operator", streamId_, tsk->id, tsk->taskSn, static_cast<int32_t>(tsk->type),
        tsk->typeName, sendSqeNum, tsk->stream->Device_()->Id_());
    SetLastTaskId(static_cast<uint32_t>(tsk->id));
    UpdateLatestConcernedTaskId(tsk);

    if (IsSoftwareSqEnable() || IsAutoSplitSq()) {
        RecordPosToTaskIdMap(tsk, sendSqeNum);
    } else {
        SetEndGraphNotifyWaitSqPos(tsk, tsk->id); // 非aclgraph模型流，task->id就是pos
    }

    return RT_ERROR_NONE;
}

bool DavidStream::IsCntNotifyReachThreshold(void)
{
    const std::lock_guard<std::mutex> notifyLock(cntNotifyInfoLock_);
    if ((cntNotifyRes_ != nullptr) && (recordVersion_.Value() >= COUNT_NOTIFY_STATIC_THRESHOLD)) {
        return true;
    }
    return false;
}

rtError_t DavidStream::ApplyCntValue(uint32_t& cntValue)
{
    if (cntNotifyRes_ == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    recordVersion_.Add(1U);
    cntValue = recordVersion_.Value();
    return RT_ERROR_NONE;
}

rtError_t DavidStream::ApplyCntNotifyId(int32_t& newEventId)
{
    const std::lock_guard<std::mutex> notifyLock(cntNotifyInfoLock_);
    if (unlikely(cntNotifyRes_ == nullptr)) {
        const auto deviceId = device_->Id_();
        const auto tsId = device_->DevGetTsId();
        auto driver = device_->Driver_();
        uint32_t cntNotifyId = MAX_UINT32_NUM;
        const rtError_t error = driver->NotifyIdAlloc(static_cast<int32_t>(deviceId), &cntNotifyId, tsId, 0U, true);
        if (error != RT_ERROR_NONE) {
            if ((error == RT_ERROR_DRV_NO_NOTIFY_RESOURCES) || (error == RT_ERROR_DRV_NO_RESOURCES)) {
                RT_LOG_OUTER_MSG_IMPL(
                    ErrorCode::EE1023, "Alloc CntNotify resource", "Too many CntNotify objects are created");
            } else {
                RT_LOG_INNER_MSG(
                    RT_LOG_ERROR, "Alloc notifyId failed, device_id=%u, retCode=%#x.", deviceId,
                    static_cast<uint32_t>(error));
            }
            return error;
        }

        CntNotifyRes* const res = new (std::nothrow) CntNotifyRes(device_, tsId, cntNotifyId);
        if (unlikely(res == nullptr)) {
            (void)driver->NotifyIdFree(static_cast<int32_t>(deviceId), cntNotifyId, tsId, 0U, true);
            RT_LOG(RT_LOG_ERROR, "new CntNotifyRes failed, device_id=%u, notify_id=%u.", deviceId, cntNotifyId);
            return RT_ERROR_MEMORY_ALLOCATION;
        }
        res->Acquire(); // 先持 owner 引用再发布，避免并发看到 refs_ 为 0 的对象
        cntNotifyRes_ = res;
        recordVersion_.Set(0);
    }
    newEventId = static_cast<int32_t>(cntNotifyRes_->GetNotifyId());
    return RT_ERROR_NONE;
}

CntNotifyRes* DavidStream::GetCntNotifyRes() { return cntNotifyRes_; }

rtError_t DavidStream::GetCountNotifyIpcName(int32_t eventId, char* name, uint32_t len)
{
    const std::lock_guard<std::mutex> notifyLock(cntNotifyInfoLock_);
    NULL_PTR_RETURN_MSG(cntNotifyRes_, RT_ERROR_INVALID_VALUE);
    const uint32_t notifyId = cntNotifyRes_->GetNotifyId();
    COND_RETURN_ERROR(
        notifyId != static_cast<uint32_t>(eventId), RT_ERROR_INVALID_VALUE,
        "Event notify ID does not match source stream count notify, stream_id=%d, event_id=%d, notify_id=%u.", Id_(),
        eventId, notifyId);
    return GetOrCreateCrossEventSharedInfo(Device_(), notifyId, true, cntNotifySharedInfo_, name, len);
}

uint32_t DavidStream::GetCurSqPos() const
{
    if (IsSoftwareSqEnable() || IsAutoSplitSq()) {
        return Stream::GetCurSqPos();
    }

    return static_cast<uint32_t>(taskResMang_->GetResTail());
}

rtError_t DavidStream::StarsGetPublicTaskHead(
    TaskInfo* workTask, const bool isTaskBind, const uint16_t tailTaskId, uint16_t* const delTaskId)
{
    (void)workTask;
    (void)isTaskBind;
    NULL_PTR_RETURN_MSG(delTaskId, RT_ERROR_TASK_NULL);
    const uint32_t taskResTail = taskResMang_->GetResTail();
    const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
    if (publicQueueHead_ != publicQueueTail_) {
        const uint32_t fixTaskPos = taskPublicBuff_[publicQueueHead_];
        const uint16_t relTaskPos = static_cast<uint16_t>(fixTaskPos & 0xFFFFU);
        if (tailTaskId < taskResTail) {
            if (tailTaskId >= relTaskPos || relTaskPos > taskResTail) {
                *delTaskId = relTaskPos;
                return RT_ERROR_NONE;
            }
            RT_LOG(
                RT_LOG_DEBUG,
                "relTask is not executed in scenario 1, stream_id=%d, tailTaskId=%u, relTaskPos=%u, "
                "publicHead=%u, publicTail=%u, taskResTail=%u.",
                streamId_, tailTaskId, relTaskPos, publicQueueHead_, publicQueueTail_, taskResTail);
            return RT_ERROR_STREAM_INVALID;
        } else if (tailTaskId > taskResTail) {
            if (relTaskPos <= tailTaskId && relTaskPos > taskResTail) {
                *delTaskId = relTaskPos;
                return RT_ERROR_NONE;
            }
            RT_LOG(
                RT_LOG_DEBUG,
                "relTask is not executed in scenario 2, stream_id=%d, tailTaskId=%u, relTaskPos=%u, "
                "publicHead=%u, publicTail=%u, taskResTail=%u.",
                streamId_, tailTaskId, relTaskPos, publicQueueHead_, publicQueueTail_, taskResTail);
            return RT_ERROR_STREAM_INVALID;
        } else {
            // no operation
        }

        RT_LOG(
            RT_LOG_ERROR,
            "tailTaskId[%u] == taskResTail[%u] is invalid, stream_id=%d, publicHead=%u, publicTail=%u, "
            "taskResTail=%u.",
            tailTaskId, taskResTail, streamId_, publicQueueHead_, publicQueueTail_, taskResTail);
        return RT_ERROR_INVALID_VALUE;
    } else {
        // no operation
    }
    RT_LOG(
        RT_LOG_DEBUG,
        "public task list null, stream_id=%d, tailTaskId=%u, publicHead=%u, publicTail=%u, taskResTail=%u", streamId_,
        static_cast<uint32_t>(tailTaskId), publicQueueHead_, publicQueueTail_, taskResTail);
    return RT_ERROR_STREAM_EMPTY;
}

rtError_t DavidStream::DavidUpdatePublicQueue()
{
    const std::lock_guard<std::mutex> stmLock(publicTaskMutex_);
    if (publicQueueHead_ != publicQueueTail_) {
        const uint32_t fixTaskPos = taskPublicBuff_[publicQueueHead_];
        const uint16_t relTaskPos = static_cast<uint16_t>(fixTaskPos & 0xFFFFU);
        publicQueueHead_ = ((publicQueueHead_ + 1U) % taskPublicBuffSize_);
        finishTaskId_ = relTaskPos;
        RT_LOG(
            RT_LOG_DEBUG, "public task list update, stream_id=%d, finishTaskId_=%u, head=%u, tail=%u", streamId_,
            finishTaskId_, publicQueueHead_, publicQueueTail_);
        return RT_ERROR_NONE;
    } else {
        RT_LOG(
            RT_LOG_DEBUG, "public task list null, stream_id=%d, head=%u, tail=%u", streamId_, publicQueueHead_,
            publicQueueTail_);
        return RT_ERROR_STREAM_EMPTY;
    }
}

rtError_t DavidStream::CreateStreamTaskRes(void)
{
    taskResMang_ = new (std::nothrow) TaskResManageDavid();
    if (taskResMang_ == nullptr) {
        RT_LOG(RT_LOG_WARNING, "new TaskResManage fail.");
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    const bool flag = taskResMang_->CreateTaskRes(this);
    if (!flag) {
        RT_LOG(RT_LOG_WARNING, "CreateTaskRes fail, stream_id=%d, flags=0x%x.", streamId_, flags_);
        delete taskResMang_;
        taskResMang_ = nullptr;
        return RT_ERROR_STREAM_INVALID;
    }

    RT_LOG(RT_LOG_INFO, "STREAM TaskRes Setup. flags_=0x%x.", flags_);
    return RT_ERROR_NONE;
}

void DavidStream::StarsShowPublicQueueDfxInfo(void)
{
    if (publicQueueHead_ == publicQueueTail_) {
        return;
    }

    const uint32_t headStart = (publicQueueHead_ + taskPublicBuffSize_ - SHOW_DFX_INFO_TASK_NUM) % taskPublicBuffSize_;
    const uint32_t tailStart = (publicQueueTail_ + taskPublicBuffSize_ - SHOW_DFX_INFO_TASK_NUM) % taskPublicBuffSize_;

    uint32_t headIndex[SHOW_DFX_INFO_TASK_NUM] = {0};
    uint32_t tailIndex[SHOW_DFX_INFO_TASK_NUM] = {0};

    for (uint32_t i = 0; i < SHOW_DFX_INFO_TASK_NUM; i++) {
        headIndex[i] = (headStart + i) % taskPublicBuffSize_;
        tailIndex[i] = (tailStart + i) % taskPublicBuffSize_;
    }

    RT_LOG(
        RT_LOG_ERROR, "public head info, headStart=%u, public_pos_id::%u, %u, %u, %u, %u, %u.", headStart,
        taskPublicBuff_[headIndex[0U]], taskPublicBuff_[headIndex[1U]], taskPublicBuff_[headIndex[2U]],
        taskPublicBuff_[headIndex[3U]], taskPublicBuff_[headIndex[4U]], taskPublicBuff_[headIndex[5U]]);

    RT_LOG(
        RT_LOG_ERROR, "public tail info, tailStart=%u, public_pos_id::%u, %u, %u, %u, %u, %u.", tailStart,
        taskPublicBuff_[tailIndex[0U]], taskPublicBuff_[tailIndex[1U]], taskPublicBuff_[tailIndex[2U]],
        taskPublicBuff_[tailIndex[3U]], taskPublicBuff_[tailIndex[4U]], taskPublicBuff_[tailIndex[5U]]);
}

void DavidStream::StarsShowStmDfxInfo(void)
{
    if (taskResMang_ != nullptr) {
        taskResMang_->ShowDfxInfo();
    }
}

uint32_t DavidStream::GetPendingNum() const
{
    if (likely(taskResMang_ != nullptr)) {
        return taskResMang_->GetPendingNum();
    }
    return 0U;
}

rtError_t DavidStream::SubmitRecordTask(int32_t timeout)
{
    const rtError_t error = ProcStreamRecordTask(this, timeout);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit record task, device_id=%u, stream_id=%d, retCode=%#x.", device_->Id_(), streamId_,
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t DavidStream::PrintStmDfxAndCheckDevice(
    uint64_t& beginCnt, uint64_t& endCnt, uint16_t& checkCount, uint32_t tryCount)
{
    constexpr uint16_t perDetectTimes = 1000U;
    if ((tryCount % perDetectTimes) == 0) {
        if (device_->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_DOWN)) {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Failed to send a task because device %u is unavailable, stream_id=%d.", device_->Id_(),
                Id_());
            StarsShowStmDfxInfo();
            return RT_ERROR_DRV_ERR;
        } else {
            StarsStmDfxCheck(beginCnt, endCnt, checkCount);
        }
    }
    return RT_ERROR_NONE;
}

rtError_t DavidStream::QueryWaitTask(bool& isWaitFlag, const uint32_t taskId)
{
    if (device_ == nullptr) {
        RT_LOG(RT_LOG_WARNING, "device is null, stream_id=%d", streamId_);
        return RT_ERROR_NONE;
    }
    COND_RETURN_AND_MSG_INNER(
        taskResMang_ == nullptr, RT_ERROR_INVALID_VALUE, "taskResMang_ is nullptr, stream_id=%d.", streamId_);
    uint16_t sqHead = 0U;
    const uint16_t sqTail = taskResMang_->GetResTail();
    const rtError_t error = GetDrvSqHead(this, sqHead);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "Query sq head failed, retCode=%#x", static_cast<uint32_t>(error));

    if (sqHead < sqTail) {
        if (sqHead > taskId || taskId > sqTail) {
            isWaitFlag = true;
        }
    } else if (sqHead > sqTail) {
        if (taskId >= sqTail && taskId < sqHead) {
            isWaitFlag = true;
        }
    } else {
        isWaitFlag = true;
    }
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, isWaitFlag=%d, stream_id=%u, head=%u, tail=%u, pos=%u.", device_->Id_(), isWaitFlag,
        streamId_, sqHead, sqTail, taskId);
    return RT_ERROR_NONE;
}

rtError_t DavidStream::GetLastTaskIdFromRtsq(uint32_t& lastTaskId)
{
    UNUSED(lastTaskId);
    return RT_ERROR_NONE;
}

uint32_t DavidStream::StarsGetMaxTryCount() const
{
#ifndef CFG_DEV_PLATFORM_PC
    if (this->GetPendingNum() == 0U) {
        return 0U;
    }
    return RT_QUERY_TIMES_THRESHOLD;
#else
    return RT_QUERY_TIMES_THRESHOLD_STARS;
#endif
}

rtError_t DavidStream::JudgeTaskFinish(uint16_t taskPos, bool& isFinished)
{
    COND_RETURN_WARN(device_ == nullptr, RT_ERROR_NONE, "device is null, stream_id=%d", streamId_);
    COND_RETURN_AND_MSG_INNER(
        taskResMang_ == nullptr, RT_ERROR_INVALID_VALUE, "taskResMang_ is nullptr, stream_id=%d.", streamId_);
    uint16_t sqHead = 0U;
    const uint32_t sqId = sqId_;
    const uint32_t tsId = device_->DevGetTsId();
    const uint16_t sqTail = taskResMang_->GetResTail();
    const rtError_t error = device_->Driver_()->GetSqHead(device_->Id_(), tsId, sqId, sqHead);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Query sq head failed, retCode=%#x.", static_cast<uint32_t>(error));

    if (sqHead < sqTail) {
        if (sqHead > taskPos || taskPos > sqTail) {
            isFinished = true;
        } else {
            isFinished = false;
        }
    } else if (sqHead > sqTail) {
        if (taskPos >= sqHead || taskPos < sqTail) {
            isFinished = false;
        } else {
            isFinished = true;
        }
    } else {
        isFinished = true;
    }
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, is_finished=%u, stream_id=%d, head=%u, tail=%u, pos=%u", device_->Id_(), isFinished,
        streamId_, sqHead, sqTail, taskPos);
    return RT_ERROR_NONE;
}

rtError_t DavidStream::JudgeHeadTailPos(rtEventStatus_t* const status, uint16_t eventPos)
{
    bool isFinished = false;
    const rtError_t error = JudgeTaskFinish(eventPos, isFinished);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Query task status failed, retCode=%#x.", static_cast<uint32_t>(error));

    if (isFinished) {
        *status = RT_EVENT_RECORDED;
    } else {
        *status = RT_EVENT_INIT;
    }

    RT_LOG(
        RT_LOG_DEBUG, "device_id=%u, status=" RT_ENUM_LOG_FORMAT("%d") ", stream_id=%d, pos=%u", device_->Id_(),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(*status), RtEventStatusToString(*status)), streamId_, eventPos);
    return RT_ERROR_NONE;
}

void DavidStream::ResetDavidStreamConstruct()
{
    InitSchedOperatorCount();
    publicQueueHead_ = 0U;
    publicQueueTail_ = 0U;
    recordVersion_.Set(0);
    finishTaskId_ = MAX_UINT32_NUM;
    SetTaskIdFlipNum(0);
    SetRecycleFlag(false);
    SetLimitFlag(false);
    SetRecycleEndTaskId(MAX_UINT16_NUM);
    isNeedRecvCqe_ = false;
    cqePendingCnt_.Set(0U);
    SetNeedSyncFlag(false);
    syncTimeout_ = -1;
    isForceRecycle_ = false;
    errCode_ = 0U;
    drvErr_ = 0U;
    failureMode_.Set(GetMode());
    SetLastTaskId(MAX_UINT32_NUM);
    ClearErrorMessage();
    latestConcernedTaskId.Set(MAX_UINT16_NUM);
    SetExecuteEndTaskId(static_cast<uint16_t>(MAX_UINT16_NUM));
    SetStopped(false);
    SetStreamStatus(StreamStatus::NORMAL);
    if (taskResMang_ != nullptr) {
        taskResMang_->ResetTaskRes();
    }
}

uint32_t DavidStream::GetDelayRecycleTaskSqeNum(void) const
{
    if (IsSoftwareSqEnable() || IsAutoSplitSq()) {
        return Stream::GetDelayRecycleTaskSqeNum();
    }

    if (taskResMang_ != nullptr) {
        return taskResMang_->GetResTail();
    }
    return 0UL;
}

rtError_t DavidStream::ResClear(uint64_t timeout)
{
    const uint64_t startTime = ClockGetTimeUs();
    uint64_t timeCost = 0ULL;
    uint64_t tryCount = 0ULL;
    constexpr uint64_t perDetectTimes = 1000ULL;
    if (taskResMang_ != nullptr) {
        while (taskResMang_->GetPendingNum() > 0U) {
            COND_RETURN_AND_MSG_INNER(
                (device_->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_DOWN)), RT_ERROR_DRV_ERR,
                "device_id=%u is down, clear stream_id=%u", device_->Id_(), streamId_);
            isForceRecycle_ = true;
            SetNeedRecvCqeFlag(false);
            RT_LOG(
                RT_LOG_INFO, "force recycle, stream_id=%d, pendingNum=%d.", streamId_, taskResMang_->GetPendingNum());
            StreamSyncLock();
            if (IsSeparateSendAndRecycle()) {
                StreamRecycleLock();
                (void)RecycleTaskBySqHeadForRecycleThread(this);
                StreamRecycleUnlock();
            } else {
                (void)TaskReclaimByStream(this, false);
            }
            StreamSyncUnLock();
            timeCost = ClockGetTimeIntervalUs(startTime);
            tryCount++;
            if (timeout > 0ULL && tryCount % perDetectTimes == 0ULL) {
                COND_RETURN_AND_MSG_INNER(
                    (timeCost >= timeout), RT_ERROR_WAIT_TIMEOUT,
                    "TaskReclaimByStream timeout, device_id=%u, stream_id=%d, time=%" PRIu64 " us.", device_->Id_(),
                    streamId_, timeCost);
                (void)mmSleep(1U);
            }
        }
    }
    StreamRecycleLock();
    ResetDavidStreamConstruct();
    StreamRecycleUnlock();
    return RT_ERROR_NONE;
}

void DavidStream::ModelTaskClean()
{
    RecycleModelBindStreamAllTask(this, true);
    isModelComplete = false;
    if (Model_() != nullptr) {
        Model_()->SetIsSendSqe(false);
    }
}

rtError_t DavidStream::StreamRecoverAbort()
{
    rtError_t error;
    const mmTimespec beginTime = mmGetTickCount();
    uint32_t result = static_cast<uint32_t>(RT_ERROR_NONE);
    uint64_t count;
    do {
        error = RecoverAbortByType(OP_RECOVER_STREAM, sqId_, result);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "Failed to recover stream, stream_id=%d, sq_id=%d, "
            "retCode=%#x.",
            streamId_, sqId_, static_cast<uint32_t>(error));
        if (result == TS_SUCCESS) {
            break;
        }
        COND_RETURN_AND_MSG_INNER(
            (result == TS_ERROR_ILLEGAL_PARAM) || (result == TS_APP_EXIT_UNFINISHED), RT_ERROR_TSFW_ILLEGAL_PARAM,
            "Tsfw param invalid or app exit unfinished, device_id=%u, "
            "stream_id=%d, sq_id=%d, result=%u.",
            device_->Id_(), streamId_, sqId_, result);

        count = GetTimeInterval(beginTime);
        COND_RETURN_AND_MSG_INNER(
            (count >= static_cast<uint64_t>(RT_ABORT_STREAM_TIMEOUT)), RT_ERROR_WAIT_TIMEOUT,
            "Abort query timeout, device_id=%u, stream_id=%d, time=%" PRIu64 " ms.", device_->Id_(), streamId_, count);
        (void)mmSleep(1U);
    } while (result == TS_ERROR_APP_QUEUE_FULL);

    uint32_t status;
    do {
        error = QueryRecoverStatusByType(status, RECOVER_STS_QUERY_BY_SQID, sqId_);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "abort query fail, retCode=%#x.", static_cast<uint32_t>(error));
        if (status == RECOVER_SUCC) {
            break;
        }
        COND_RETURN_AND_MSG_INNER(
            (status == TS_ERROR_ILLEGAL_PARAM), RT_ERROR_TSFW_ILLEGAL_PARAM,
            "Tsfw param invalid or app exit unfinished, device_id=%u, stream_id=%d, sq_id=%d, status=%u.",
            device_->Id_(), streamId_, sqId_, status);
        count = GetTimeInterval(beginTime);
        COND_RETURN_AND_MSG_INNER(
            (count >= static_cast<uint64_t>(RT_ABORT_STREAM_TIMEOUT)), RT_ERROR_WAIT_TIMEOUT,
            "Abort query timeout, device_id=%u, stream_id=%d, time=%" PRIu64 " ms.", device_->Id_(), streamId_, count);
        (void)mmSleep(5U);
    } while (true);

    if (status == RECOVER_SUCC) {
        error = device_->Driver_()->ResetSqCq(device_->Id_(), device_->DevGetTsId(), sqId_, Flags());
        COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "ResetSqCq fail, retCode=%#x.", error);
        error = device_->Driver_()->ResetLogicCq(device_->Id_(), device_->DevGetTsId(), GetLogicalCqId(), Flags());
        COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "ResetLogicCq fail, retCode=%#x.", error);
    }

    return error;
}

rtError_t DavidStream::StreamTaskClean()
{
    const uint32_t devId = device_->Id_();
    Driver* const devDrv = device_->Driver_();
    const uint32_t tsId = device_->DevGetTsId();
    bool enable = true;
    rtError_t error = devDrv->GetSqEnable(devId, tsId, sqId_, enable);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "Get sq enable status fail, device_id=%u, ts_id=%d, stream_id=%d, sq_id=%d",
        devId, tsId, streamId_, sqId_);
    COND_RETURN_AND_MSG_INNER(
        (enable != false), RT_ERROR_STREAM_INVALID,
        "Sq must be disabled when cleaning task, device_id=%u, ts_id=%d, stream_id=%d, sq_id=%d", devId, tsId,
        streamId_, sqId_);
    if (IsAutoSplitSq() && !IsSlaveStream() && autoSplitCtx_ != nullptr) {
        for (Stream* slave : autoSplitCtx_->slaveStreams) {
            error = Model_()->UnbindStream(slave, false);
            COND_RETURN_AND_MSG_INNER(
                (error != RT_ERROR_NONE), error, "UnbindStream failed, stream_id=%u, retCode=%#x.", slave->Id_(),
                static_cast<uint32_t>(error));
            (void)Context_()->TearDownStream(slave, true);
        }
        error = Model_()->ModelUnBindTaskSubmit(this, true);
        COND_RETURN_AND_MSG_INNER(
            (error != RT_ERROR_NONE), error, "Stream unbind failed, stream_id=%d, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
        Model_()->ModelPushFrontStream(this);
        error = ReBuildStreamId();
        COND_RETURN_AND_MSG_INNER(
            (error != RT_ERROR_NONE), error, "ReBuildStreamId failed, stream_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
        autoSplitCtx_->slaveStreams.clear();
        autoSplitCtx_->curStreamSqeCount = 0;
    }
    ModelTaskClean();
    COND_PROC((IsAutoSplitSq()), return RT_ERROR_NONE);
    // set tail 0
    error = device_->Driver_()->SetSqTail(device_->Id_(), device_->DevGetTsId(), sqId_, 0U);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "SetSqTail fail, retCode=%#x.", static_cast<uint32_t>(error));
    error = device_->Driver_()->SetSqHead(device_->Id_(), device_->DevGetTsId(), sqId_, 0U);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "SetSqHead fail, retCode=%#x.", static_cast<uint32_t>(error));
    return error;
}

bool DavidStream::IsWaitFinish(const uint32_t finishedTaskId, const uint32_t submittedTaskId)
{
    UNUSED(finishedTaskId);
    uint16_t head = 0U;
    uint16_t tail = 0U;
    taskResMang_->GetHeadTail(head, tail);
    const bool flip = (head < tail) ? false : true;
    const bool flag1 = (!flip) && (!((submittedTaskId >= head) && (submittedTaskId < tail)));
    const bool flag2 = flip && ((submittedTaskId >= tail) && (submittedTaskId < head));
    return (flag1 || flag2 || (head == tail));
}

rtError_t DavidStream::GetAbortStatus() const { return abortStatus_; }

bool DavidStream::AddArgToRecycleList(TaskInfo* const tsk)
{
    if (argRecycleList_ == nullptr) {
        return false;
    }

    const std::unique_lock<std::mutex> lk(argRecycleListMutex_);
    if (((argRecycleListTail_ + 1U) % argRecycleListSize_) == argRecycleListHead_) {
        RT_LOG(RT_LOG_DEBUG, "arg handle list is full, head=%hu, tail=%hu", argRecycleListHead_, argRecycleListTail_);
        return false;
    }

    RecycleArgs* recycleArgs = *(argRecycleList_ + argRecycleListTail_);
    if ((tsk->type == TS_TASK_TYPE_KERNEL_AICORE) || (tsk->type == TS_TASK_TYPE_KERNEL_AIVEC)) {
        recycleArgs->argHandle = tsk->u.aicTaskInfo.comm.argHandle;
        tsk->u.aicTaskInfo.comm.argHandle = nullptr;
    } else if (tsk->type == TS_TASK_TYPE_KERNEL_AICPU) {
        recycleArgs->argHandle = tsk->u.aicpuTaskInfo.comm.argHandle;
        tsk->u.aicpuTaskInfo.comm.argHandle = nullptr;
    } else if (tsk->type == TS_TASK_TYPE_FUSION_KERNEL) {
        recycleArgs->argHandle = tsk->u.fusionKernelTask.argHandle;
        tsk->u.fusionKernelTask.argHandle = nullptr;
    } else {
        // no operation
    }
    argRecycleListTail_ = (argRecycleListTail_ + 1U) % argRecycleListSize_;
    return true;
}

void DavidStream::ProcArgRecycleList(void)
{
    RecycleArgs* recycleArgs = GetNextRecycleArg();
    while (recycleArgs != nullptr) {
        if (recycleArgs->argHandle != nullptr) {
            if (argManage_ != nullptr) {
                argManage_->RecycleDevLoader(recycleArgs->argHandle);
            }
            recycleArgs->argHandle = nullptr;
        }
        recycleArgs = GetNextRecycleArg();
    }
}

void DavidStream::ArgReleaseSingleTask(TaskInfo* const taskInfo, bool freeStmPool)
{
    if (freeStmPool) {
        if (argManage_ != nullptr) {
            (void)argManage_->RecycleStmArgPos(taskInfo->id, taskInfo->stmArgPos);
        }
        taskInfo->stmArgPos = UINT32_MAX;
    }
    if (IsDavinciTask(taskInfo)) {
        auto commDavinciInfo = (taskInfo->type == TS_TASK_TYPE_KERNEL_AICPU) ? &(taskInfo->u.aicpuTaskInfo.comm) :
                                                                               &(taskInfo->u.aicTaskInfo.comm);

        if (taskInfo->type == TS_TASK_TYPE_KERNEL_AICPU) {
            this->SetArgHandle(commDavinciInfo->argHandle);
        } else {
            if (argManage_ != nullptr) {
                argManage_->RecycleDevLoader(commDavinciInfo->argHandle);
            }
        }

        commDavinciInfo->argHandle = nullptr;
    } else if (IsFusionKernelTask(taskInfo)) {
        FusionTaskInfo* fusionKernelTask = &(taskInfo->u.fusionKernelTask);
        if (argManage_ != nullptr) {
            argManage_->RecycleDevLoader(fusionKernelTask->argHandle);
        }
        fusionKernelTask->argHandle = nullptr;
    } else {
        // no operation
    }
}

void DavidStream::ArgReleaseStmPool(TaskInfo* const taskInfo) const
{
    if (argManage_ != nullptr) {
        (void)argManage_->RecycleStmArgPos(taskInfo->id, taskInfo->stmArgPos);
    }
    taskInfo->stmArgPos = UINT32_MAX;
}

void DavidStream::ArgReleaseMultipleTask(TaskInfo* const taskInfo)
{
    DavinciMultiTaskInfo* davMultiTaskInfo = &(taskInfo->u.davinciMultiTaskInfo);
    if (davMultiTaskInfo->argHandleVec != nullptr) {
        for (auto iter : *(davMultiTaskInfo->argHandleVec)) {
            if (argManage_ != nullptr) {
                argManage_->RecycleDevLoader(iter);
            }
        }
        davMultiTaskInfo->argHandleVec->clear();
        delete davMultiTaskInfo->argHandleVec;
        davMultiTaskInfo->argHandleVec = nullptr;
    }
}

uint32_t DavidStream::GetArgPos() const
{
    if (argManage_ != nullptr) {
        return argManage_->GetStmArgPos();
    }
    return UINT32_MAX;
}

bool DavidStream::IsTaskExcuted(const uint32_t executeEndTaskid, const uint32_t taskId, bool* recycleConfirmed)
{
    const bool finished = IsWaitFinish(executeEndTaskid, taskId);
    if (recycleConfirmed != nullptr) {
        *recycleConfirmed = finished;
    }
    return finished;
}

rtError_t DavidStream::GetTaskIdByPos(const uint16_t pos, uint32_t& taskId)
{
    if (IsSoftwareSqEnable() || IsAutoSplitSq()) {
        return Stream::GetTaskIdByPos(pos, taskId);
    }

    COND_RETURN_DEBUG(taskResMang_ == nullptr, RT_ERROR_NONE, "taskResMang_ is null");

    TaskInfo* taskInfo = taskResMang_->GetTaskInfo(pos);
    COND_RETURN_WARN(taskInfo == nullptr, RT_ERROR_INVALID_VALUE, "taskInfo is null, pos=%u", pos);

    taskId = taskInfo->id;
    return RT_ERROR_NONE;
}

uint32_t DavidStream::GetTaskPosHead() const
{
    COND_RETURN_DEBUG(taskResMang_ == nullptr, RT_ERROR_NONE, "taskResMang_ is null");

    return static_cast<uint32_t>(taskResMang_->GetResHead());
}

uint32_t DavidStream::GetTaskPosTail() const
{
    COND_RETURN_DEBUG(taskResMang_ == nullptr, RT_ERROR_NONE, "taskResMang_ is null");

    return static_cast<uint32_t>(taskResMang_->GetResTail());
}

bool DavidStream::SynchronizeDelayTime(const uint16_t finishedId, const uint16_t taskId, bool* recycleConfirmed)
{
    constexpr uint16_t LARGER_THRESHOLD = 10U;
    constexpr uint16_t SLEEP_UNIT = 5U;
    constexpr uint16_t perSchedYield = 100U;
    uint16_t exeTaskId = (finishedId == MAX_UINT16_NUM) ? GetExecuteEndTaskId() : finishedId;

    COND_RETURN_DEBUG(taskResMang_ == nullptr, false, "taskResMang_ is null");
    uint16_t taskPoolNum = this->taskResMang_->GetTaskPoolNum();
    uint16_t distance = static_cast<uint16_t>((static_cast<uint32_t>(taskPoolNum) + taskId - exeTaskId) % taskPoolNum);

    if (distance >= LARGER_THRESHOLD) { // if more than 10 tasks are not yet executed complete, sleep 50us.
        std::this_thread::sleep_for(std::chrono::microseconds(LARGER_THRESHOLD * SLEEP_UNIT));
    } else if (distance >= 1U) {
        uint32_t count = 0U;
        const uint64_t beginTime = GetWallUs();
        while (GetWallUs() - beginTime < SLEEP_UNIT) { // within 10 tasks, yield 5us at most
            if (IsTaskExcuted(GetExecuteEndTaskId(), taskId, recycleConfirmed)) {
                return true;
            }
            count++;
            if (count % perSchedYield == 0) {
                std::this_thread::yield();
            }
        }
    }

    return false;
}

void DavidStream::EraseCacheStream()
{
    Profiler* const profilerPtr = Runtime::Instance()->Profiler_();
    if (profilerPtr != nullptr) {
        profilerPtr->EraseStream(this);
    }
}

void DavidStream::ExpandStreamRecycleModelBindStreamAllTask(const bool cleanFlag)
{
    TaskFactory* factory = device_->GetTaskFactory();
    NULL_PTR_RETURN_DIRECTLY(factory);

    StreamSyncLock();
    for (const uint16_t taskId : delayRecycleTaskid_) {
        TaskInfo* recycleTask = factory->GetTask(streamId_, taskId);
        if (recycleTask == nullptr) {
            RT_LOG(RT_LOG_WARNING, "can't find task from factory, stream_id=%d task_id=%u", streamId_, taskId);
            continue;
        }
        if (cleanFlag && (recycleTask->type == TS_TASK_TYPE_LABEL_SET)) {
            RecycleLabelInfoWithModel(recycleTask);
        }
        (void)factory->Recycle(recycleTask);
    }

    delayRecycleTaskid_.clear();
    taskPersistentHead_.Set(0U);
    taskPersistentTail_.Set(0U);
    StreamSyncUnLock();
    posToTaskIdMapLock_.lock();
    (void)memset_s(
        posToTaskIdMap_, posToTaskIdMapSize_ * sizeof(uint16_t), 0xFFU, posToTaskIdMapSize_ * sizeof(uint16_t));
    posToTaskIdMapLock_.unlock();
    SetLastTaskId(0);

    return;
}

void DavidStream::GetTaskQueueHeadTail(uint16_t& head, uint16_t& tail) const
{
    if (IsSoftwareSqEnable() || IsAutoSplitSq()) {
        if (!delayRecycleTaskid_.empty()) {
            head = *delayRecycleTaskid_.begin();
            tail = *(delayRecycleTaskid_.end() - 1);
            tail++;
        }
    } else {
        if (taskResMang_ == nullptr) {
            RT_LOG(RT_LOG_WARNING, " taskResMang_ is null, device_id=%u, stream_id=%d.", device_->Id_(), Id_());
            return;
        }
        taskResMang_->GetHeadTail(head, tail);
    }
}

rtError_t DavidStream::ReAllocStreamId()
{
    if (!IsIdAllocByRuntime()) {
        const uint32_t remoteFlag = ((flags_ & static_cast<uint32_t>(RT_STREAM_CP_PROCESS_USE)) != 0U) ?
                                        static_cast<uint32_t>(TSDRV_FLAG_REMOTE_ID) :
                                        0U;
        const rtError_t error = device_->Driver_()->ReAllocResourceId(
            device_->Id_(), device_->DevGetTsId(), priority_, static_cast<uint32_t>(streamId_), DRV_STREAM_ID,
            remoteFlag);
        ERROR_RETURN_MSG_INNER(
            error, "Realloc stream_id failed, stream_id=%d, device_id=%u, ret=%d.", streamId_, device_->Id_(), error);
    }

    StreamSqCqManage* stmSqCqManage = device_->GetStreamSqCqManage();
    rtError_t error = stmSqCqManage->ReAllocDavidSqCqId(this);
    ERROR_RETURN_MSG_INNER(
        error, "Realloc sqcq_id failed, stream_id=%d, device_id=%u, sq_id=%u, ret=%d.", streamId_, device_->Id_(),
        sqId_, error);

    uint32_t addrLen = 0U;
    if ((flags_ & RT_STREAM_PERSISTENT) != 0U) {
        error = device_->Driver_()->GetSqRegVirtualAddrBySqid(
            static_cast<int32_t>(device_->Id_()), device_->DevGetTsId(), sqId_, &sqRegVirtualAddr_, &addrLen);
        ERROR_RETURN_MSG_INNER(
            error, "Fail to get sq reg virtual addr, device_id=%u, sq_id=%u, ret=%d.", device_->Id_(), sqId_, error);

        error = SetSqRegVirtualAddrToDevice(sqRegVirtualAddr_);
        ERROR_RETURN_MSG_INNER(error, "Fail to copy sq_id=%u virtual addr to device, ret=%d.", sqId_, error);
    }

    return RT_ERROR_NONE;
}

rtError_t DavidStream::Restore()
{
    rtError_t error = ReAllocStreamId();
    ERROR_RETURN(
        error, "Stream restore failed, stream_id=%d, device_id=%u, ret=%#x.", streamId_, device_->Id_(), error);
    if (GetExecutedTimesSvm() != nullptr) {
        error = device_->Driver_()->MemSetSync(GetExecutedTimesSvm(), sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "MemSetSync stream executed times SVM failed, ret=%#x.",
            static_cast<uint32_t>(error));
    }

    {
        const std::lock_guard<std::mutex> notifyLock(cntNotifyInfoLock_);
        if (cntNotifyRes_ != nullptr) {
            const uint32_t deviceId = device_->Id_();
            const uint32_t tsId = device_->DevGetTsId();
            const uint32_t cntNotifyId = cntNotifyRes_->GetNotifyId();
            error = device_->Driver_()->ReAllocResourceId(deviceId, tsId, 0U, cntNotifyId, DRV_CNT_NOTIFY_ID);
            ERROR_RETURN(
                error, "Realloc cnt_notify_id failed, cnt_notify_id=%u, device_id=%u, ret=%#x.", cntNotifyId, deviceId,
                static_cast<uint32_t>(error));
        }
        recordVersion_.Set(0);
    }

    // 更新stream ub args pool
    if ((argManage_ != nullptr) && GetIsHasArgPool()) {
        error = argManage_->RestoreArgRes();
        ERROR_RETURN(error, "Failed to restore stream arg pool, stream_id=%d, ret=%#x.", streamId_, error);
    }
    return RT_ERROR_NONE;
}

rtError_t DavidStream::UpdateSnapShotSqe()
{
    Context* ctx = Context_();
    if (ctx == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Context is nullptr, stream_id=%d.", Id_());
        return RT_ERROR_INVALID_VALUE;
    }
    Device* dev = Device_();
    Stream* const ctrlStream = ctx->GetCtrlSQStream();

    // 获取任务队列的头尾指针
    uint16_t head = 0U;
    uint16_t tail = 0U;
    GetTaskQueueHeadTail(head, tail);

    RT_LOG(
        RT_LOG_DEBUG, "UpdateSnapShotSqe, device_id=%u, stream_id=%d, head=%hu, tail=%hu.", dev->Id_(), Id_(), head,
        tail);

    std::vector<std::pair<TaskInfo*, std::shared_ptr<void>>> normalSqeUpdates;
    TaskInfo* nextTask = nullptr;
    for (uint32_t i = head; i < tail;) {
        nextTask = GetTaskInfo(this->Device_(), Id_(), i);
        if (nextTask == nullptr) {
            i++;
            continue;
        }
        i = IsSoftwareSqEnable() || IsAutoSplitSq() ? (static_cast<uint32_t>(nextTask->id) + 1U) :
                                                      (static_cast<uint32_t>(nextTask->id) + nextTask->sqeNum);

        RT_LOG(
            RT_LOG_DEBUG, "Stream_id=%d, pos=%u, type=" RT_ENUM_LOG_FORMAT("%d") ".", Id_(), i,
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(nextTask->type), RT_ENUM_LOG_NAME(nextTask->typeName)));
        if (nextTask->type != TS_TASK_TYPE_MEMCPY) {
            continue;
        }
        const auto& memcpyInfo = nextTask->u.memcpyAsyncTaskInfo;
        const bool cachedEmptyTail = (nextTask->updateInfo != nullptr) &&
                                     (memcpyInfo.copyMethod == static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY)) &&
                                     (memcpyInfo.size == 0U) && (memcpyInfo.copySize == 0U);
        if (cachedEmptyTail || NeedUpdateMemcpyTaskInfoForSnapshot(nextTask)) {
            std::shared_ptr<void> normalSqes;
            const rtError_t error = UpdateMemcpyTaskAndSqe(nextTask, ctrlStream, normalSqes);
            ERROR_RETURN(error, "Failed to update task, stream_id=%d, pos=%u, retCode=%d.", Id_(), i, error);
            if (normalSqes != nullptr) {
                normalSqeUpdates.emplace_back(nextTask, std::move(normalSqes));
            }
        }
    }

    constexpr int32_t waitTimeout = 1000 * 60 * 10;
    const rtError_t error = ctrlStream->Synchronize(false, waitTimeout);
    ERROR_RETURN(error, "Synchronize failed, stream_id=%u, ret=%#x.", ctrlStream->Id_(), error);
    for (auto& update : normalSqeUpdates) {
        const std::lock_guard<std::mutex> lock(update.first->updateInfo->updateMutex);
        update.first->updateInfo->latestValidSqe = std::move(update.second);
    }
    return RT_ERROR_NONE;
}

rtError_t DavidStream::HandleTaskUpdate(TaskInfo* workTask, Model* model, uint8_t* sqeBufferBackup, uint32_t sendSqeNum)
{
    RT_LOG(
        RT_LOG_INFO, "update task begin, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_, workTask->id,
        workTask->type, workTask->typeName);
    // TaskClearForUpdate has already released the old task-owned args.
    model->SetKernelTaskId(static_cast<uint32_t>(workTask->id), streamId_);
    TaskSqeBuffer sqeBuffer = {};
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(workTask, static_cast<void*>(sqeBuffer.data), sqeInfo);
    SetExpectedTaskReportNum(workTask, sendSqeNum);

    // Update the host-side head and tail
    // 这里的pending num再发生错误的时候不需要减1
    const rtError_t error = StarsAddTaskToStreamForModelUpdate(workTask, sendSqeNum);
    ERROR_RETURN_MSG_INNER(error, "Add task to stream failed, stream_id=%d, task_id=%u.", streamId_, workTask->id);

    const uint64_t sqeSize = GetTaskSqeBytes(sendSqeNum);
    uint8_t* const dstSqeAddr = GetSqeAddr(sqeBufferBackup, workTask->pos);
    const auto ret = memcpy_s(dstSqeAddr, sqeSize, static_cast<void*>(sqeBuffer.data), sqeSize);
    COND_RETURN_ERROR_MSG_INNER(
        ret != EOK, RT_ERROR_INVALID_VALUE,
        "Failed to call memcpy_s, dest=%p, dest_max=%" PRIu64
        ", src=%p, sqe_num=%u, retCode=%d, device_id=%u, stream_id=%d, "
        "task_id=%hu, task_type=%d(%s).",
        dstSqeAddr, sqeSize, sqeBuffer.data, sendSqeNum, ret, device_->Id_(), streamId_, workTask->id, workTask->type,
        workTask->typeName);

    RT_LOG(
        RT_LOG_INFO, "update task finish, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_, workTask->id,
        workTask->type, workTask->typeName);
    return RT_ERROR_NONE;
}

rtError_t DavidStream::HandleTaskDisable(TaskInfo* workTask, Model* model)
{
    UNUSED(model);
    RT_LOG(
        RT_LOG_INFO, "disable task, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_, workTask->id,
        workTask->type, workTask->typeName);
    // 释放老的taskInfo 释放mix任务的subContext
    (void)device_->GetTaskFactory()->Recycle(workTask);
    return RT_ERROR_NONE;
}

rtError_t DavidStream::HandleTaskDefault(
    TaskInfo* workTask, Model* model, uint8_t* sqeBufferBackup, uint32_t sendSqeNum)
{
    model->SetKernelTaskId(static_cast<uint32_t>(workTask->id), streamId_);
    uint8_t* oldhostSqeAddr = GetHostSqeAddrByPos(workTask->pos);
    TaskSqeBuffer sqeBuffer = {};
    if (NeedReBuildSqe(workTask)) {
        const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
        ToConstructSqe(workTask, static_cast<void*>(sqeBuffer.data), sqeInfo);
        SetExpectedTaskReportNum(workTask, sendSqeNum);
        oldhostSqeAddr = sqeBuffer.data;
    }
    COND_PROC((oldhostSqeAddr == nullptr), return RT_ERROR_INVALID_VALUE);

    // Update the host-side head and tail
    rtError_t error = StarsAddTaskToStreamForModelUpdate(workTask, sendSqeNum);
    ERROR_RETURN_MSG_INNER(error, "Add task to stream failed, stream_id=%d, task_id=%u.", streamId_, workTask->id);

    const uint64_t sqeSize = GetTaskSqeBytes(sendSqeNum);
    uint8_t* const dstSqeAddr = GetSqeAddr(sqeBufferBackup, workTask->pos);
    const auto ret = memcpy_s(dstSqeAddr, sqeSize, RtPtrToPtr<void*>(oldhostSqeAddr), sqeSize);
    COND_RETURN_ERROR_MSG_INNER(
        ret != EOK, RT_ERROR_INVALID_VALUE,
        "Failed to call memcpy_s, dest=%p, dest_max=%" PRIu64
        ", src=%p, sqe_num=%u, retCode=%d, device_id=%u, stream_id=%d, "
        "task_id=%hu, task_type=%d(%s).",
        dstSqeAddr, sqeSize, oldhostSqeAddr, sendSqeNum, ret, device_->Id_(), streamId_, workTask->id, workTask->type,
        workTask->typeName);
    RT_LOG(
        RT_LOG_INFO, "handle default task finish, stream_id=%d, task_id=%hu, task_type=%d(%s).", streamId_,
        workTask->id, workTask->type, workTask->typeName);
    return RT_ERROR_NONE;
}

rtError_t DavidStream::UpdateMemcpyTaskAndSqe(
    TaskInfo* task, Stream* const stream, std::shared_ptr<void>& normalSqes) const
{
    const auto& memcpyInfo = task->u.memcpyAsyncTaskInfo;
    const bool refreshCache = IsSoftwareSqEnable() && (task->updateInfo != nullptr) &&
                              (memcpyInfo.copyMethod == static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY));
    const bool emptyTail = refreshCache && (memcpyInfo.size == 0U) && (memcpyInfo.copySize == 0U);
    rtError_t error = emptyTail ? RT_ERROR_NONE : UpdateMemcpyTaskInfoForSnapshot(task);
    ERROR_RETURN(error, "Failed to update memcpy dma for snapshot, ret=%#x.", error);

    stream->StreamLock();
    const ScopeGuard streamLockGuard([stream]() { stream->StreamUnLock(); });

    std::shared_ptr<void> normalBuffer;
    error = refreshCache ? UpdateDavidKernelTaskSubmit(task, stream, task->sqeNum, &normalBuffer) :
                           UpdateDavidKernelTaskSubmit(task, stream);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to update the kernel task (task_id=%hu) on stream (stream_id=%d), retCode=%#x.", task->id,
        stream->Id_(), static_cast<uint32_t>(error));
    normalSqes = std::move(normalBuffer);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
