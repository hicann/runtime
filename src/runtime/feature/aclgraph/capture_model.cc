/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "capture_model.hpp"
#include "model_c.hpp"
#include "resource_id_allocator.hpp"
#include "capture_model_enum_desc.hpp"
#include "capture_model_utils.hpp"
#include "cond_handle.hpp"
#include "logic_sq.hpp"
#include "logic_sq_utils.hpp"
#include "logic_sq_manage.hpp"
#include "capture_session.hpp"
#include "stream_capture.hpp"
#include "jetty_pool.h"
#include "context.hpp"
#include "stream_sqcq_manage.hpp"
#include "stream_factory.hpp"
#include "event.hpp"
#include "event_task.h"
#include "notify.hpp"
#include "notify_task.h"
#include "profiler.hpp"
#include "api_impl.hpp"
#include "api.hpp"
#include "runtime.hpp"
#include "capture_adapt.hpp"
#include "thread_local_container.hpp"
#include "stream_task.h"
#include "device_sq_cq_pool.hpp"
#include "sq_addr_memory_pool.hpp"
#include "inner_thread_local.hpp"
#include "drv/driver.hpp"
#include "ctrl_sq.hpp"
#include "task_recycle.hpp"
#include "aclgraph_cond_task.h"
#include "common_task.h"
#include "memory_task.h"
#include "model_maintaince_task.h"
#include "memcpy_c.hpp"
#include "notify_c.hpp"
#include "event_c.hpp"
#include "raw_device.hpp"
#include <securec.h>
#include <new>
#include <algorithm>
#include <cstring>
#include "task.hpp"
#include "task_enum_desc.hpp"
#include "raw_device.hpp"
#include "kernel_utils.hpp"
#include "runtime_task_manager.h"

namespace cce {
namespace runtime {

namespace {
constexpr int32_t MAX_WAIT_TIME = 5000;

bool IsFixedKernelTask(const TaskInfo* task)
{
    return (task->type == TS_TASK_TYPE_KERNEL_AICORE) || (task->type == TS_TASK_TYPE_KERNEL_AIVEC);
}

bool IsFixedEventRecord(const TaskInfo* task)
{
    return (task->type == TS_TASK_TYPE_EVENT_RECORD) || (task->type == TS_TASK_TYPE_DAVID_EVENT_RECORD) ||
           (task->type == TS_TASK_TYPE_CAPTURE_RECORD);
}

bool IsFixedEventWait(const TaskInfo* task)
{
    return (task->type == TS_TASK_TYPE_STREAM_WAIT_EVENT) || (task->type == TS_TASK_TYPE_DAVID_EVENT_WAIT) ||
           (task->type == TS_TASK_TYPE_CAPTURE_WAIT);
}

bool IsFixedEventReset(const TaskInfo* task)
{
    return (task->type == TS_TASK_TYPE_EVENT_RESET) || (task->type == TS_TASK_TYPE_DAVID_EVENT_RESET) ||
           ((task->type == TS_TASK_TYPE_MEM_WRITE_VALUE) && (task->typeName != nullptr) &&
            (strcmp(task->typeName, "EVENT_RESET") == 0));
}

bool IsFixedEventTask(const TaskInfo* task)
{
    return IsFixedEventRecord(task) || IsFixedEventWait(task) || IsFixedEventReset(task);
}

bool CanReuseNormalTaskSqes(const TaskInfo* task)
{
    if (task->updateInfo == nullptr) {
        return false;
    }
    const std::lock_guard<std::mutex> queueLock(task->updateInfo->updateMutex);
    return task->updateInfo->latestValidSqe != nullptr;
}

rtError_t AllocateTaskUpdates(const std::vector<TaskInfo*>& members)
{
    std::vector<std::pair<TaskInfo*, std::unique_ptr<TaskUpdateInfo>>> allocated;
    for (TaskInfo* member : members) {
        NULL_PTR_RETURN(member, RT_ERROR_INVALID_VALUE);
        if (member->updateInfo != nullptr) {
            continue;
        }
        std::unique_ptr<TaskUpdateInfo> update(new (std::nothrow) TaskUpdateInfo{});
        COND_RETURN_AND_MSG_OUTER(
            update == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(TaskUpdateInfo), "new");
        allocated.emplace_back(member, std::move(update));
    }
    for (auto& entry : allocated) {
        entry.first->updateInfo = entry.second.release();
    }
    return RT_ERROR_NONE;
}

rtError_t CheckMemcpyTaskForStateUpdate(const TaskInfo* task, const char_t* operation, const uint32_t modelId)
{
    if (task->type != TS_TASK_TYPE_MEMCPY) {
        return RT_ERROR_NONE;
    }
    const MemcpyAsyncTaskInfo& memcpyInfo = task->u.memcpyAsyncTaskInfo;
    const bool isUb = IsDavidUbDma(memcpyInfo.copyType) || (memcpyInfo.copyType == RT_MEMCPY_DIR_D2D_UB);
    COND_RETURN_AND_MSG_OUTER(
        (memcpyInfo.copyMethod != static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY)) || isUb, RT_ERROR_INVALID_VALUE,
        ErrorCode::EE1017, operation, "task",
        RtFmtMsg(
            "The task (task_id=%hu) on stream (stream_id=%d) in model (model_id=%u) cannot be changed because "
            "%s, copy_type=%u",
            task->id, task->stream->Id_(), modelId,
            isUb ? "it uses the UB transfer channel. Use an aclrtMemcpyAsync task with a PCIe or SDMA "
                   "transfer channel" :
                   "only memcpy tasks created by aclrtMemcpyAsync are supported",
            memcpyInfo.copyType));
    return RT_ERROR_NONE;
}

rtError_t ConstructFixedNopSqe(TaskInfo* task, rtStarsSqe_t& sqe)
{
    sqe = {};
    const TaskSqeInfo info = {};
    return ToConstructNopSqe(task, &sqe, info);
}

} // namespace

std::string GetUserTaskTypeDescription(const TaskInfo* task)
{
    rtTaskType taskType = RT_TASK_DEFAULT;
    (void)ConvertTaskType(task, &taskType);
    return TaskTypeToString(taskType);
}

constexpr uint8_t RT_MODEL_CAPTURE_EXECUTE_DEFAULT = 0U; /* async and with timeout */
constexpr uint8_t RT_MODEL_CAPTURE_EXECUTE_ASYNC = 1U;   /* async */

static rtError_t RetainRecordedEventForExternalWait(Event* event, uint64_t* eventAddr, EventResource* resource)
{
    NULL_PTR_RETURN(eventAddr, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(resource, RT_ERROR_INVALID_VALUE);
    *eventAddr = 0U;
    resource->event = nullptr;
    resource->eventId = INVALID_EVENT_ID;
    resource->eventAddr = 0U;
    if (event == nullptr) {
        return RT_ERROR_EVENT_NULL;
    }

    void* const addr = event->GetEventAddr();
    const int32_t eventId = event->EventId_();
    if ((addr != nullptr) && (eventId != INVALID_EVENT_ID) && event->HasRecord() && !event->HasReset()) {
        event->EventIdCountAdd(eventId);
        *eventAddr = RtPtrToValue(addr);
        resource->event = event;
        resource->eventId = eventId;
        resource->eventAddr = *eventAddr;
    }
    return RT_ERROR_NONE;
}

static rtError_t InitExternalRecordTask(TaskInfo* taskInfo, Event* event, const void* const entryAddr)
{
    TaskUpdateInfo* const updateInfo = new (std::nothrow) TaskUpdateInfo{};
    COND_RETURN_AND_MSG_OUTER(
        updateInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(TaskUpdateInfo), "new");
    updateInfo->latestParams.isValid = 0U;
    const TaskWrCqeFlag cqeFlag = event->IsEventWithTimeline() ? TASK_WR_CQE_ALWAYS : TASK_WR_CQE_NEVER;
    const rtError_t ret = WriteValuePtrTaskInit(taskInfo, event, entryAddr, cqeFlag);
    if (ret != RT_ERROR_NONE) {
        delete updateInfo;
        return ret;
    }
    taskInfo->typeName = "CAPTURE_RECORD_EXTERNAL";
    taskInfo->type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo->sqeNum = static_cast<uint8_t>(GetSendSqeNum(taskInfo));
    taskInfo->updateInfo = updateInfo;
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::ModelIdAlloc()
{
    Device* const dev = Context_()->Device_();
    Driver* const deviceDrv = dev->Driver_();

    /* 只有A5/A6支持id由runtime分配 */
    if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID)) {
        return deviceDrv->ModelIdAlloc(&id_, dev->Id_(), dev->DevGetTsId());
    }

    /* 场景：
     * 支持解耦的场景: 新2包 + 物理机 + 支持pcie bar, runtime自己分配id
     * 不支持解耦的场景: 虚拟机/老2包/新2包 + 物理机 + 不支持pcie bar，走老的GE流程，id需要全局唯一，由驱动分配
     */

    /* modelId的创建早于IsSupportDecoupling的更新 */
    uint32_t val = RT_CAPABILITY_NOT_SUPPORT;
    (void)deviceDrv->CheckSupportPcieBarCopy(dev->Id_(), val, false);
    const bool isPcieBarSupport = (val == RT_CAPABILITY_SUPPORT);
    if ((dev->CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING)) &&
        (dev->GetSplitMode() == RT_NO_SPLIT_MODE) && isPcieBarSupport) {
        ResourceIdAllocator* const allocator = dev->GetResourceIdAllocator();
        id_ = (allocator != nullptr) ? allocator->AllocModelId() : -1;
    } else {
        return deviceDrv->ModelIdAlloc(&id_, dev->Id_(), dev->DevGetTsId());
    }

    if (id_ < 0) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1023, "Alloc Model resource", "Too many capture models are created");
        RT_LOG(RT_LOG_ERROR, "Alloc capture model id failed, device_id=%u.", dev->Id_());
        return RT_ERROR_MODEL_NO_RESOURCES;
    }

    SetIdAllocByRuntimeFlag(true);
    RT_LOG(RT_LOG_DEBUG, "Alloc capture model id by runtime success, device_id=%u, model_id=%d.", dev->Id_(), id_);
    return RT_ERROR_NONE;
}

bool CaptureModel::IsExecuteException() const { return isExecuteException_; }

void CaptureModel::SetExecuteExceptionFlagForAllModels(bool flag)
{
    /* 先清理所有的子模型 */
    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        subModel->SetExecuteExceptionFlag(flag);
    }

    /* 清理父模型 */
    SetExecuteExceptionFlag(flag);
    return;
}

void CaptureModel::ClearExecuteExceptionFlagForAllModels()
{
    if (!isExecuteException_) {
        return;
    }

    SetExecuteExceptionFlagForAllModels(false);
    return;
}

CaptureModel* CaptureModel::GetRootModel()
{
    if (!isSubCaptureModel_) {
        return this;
    }

    rtCondHandle_t curCondHandle = GetCondHandle();
    CaptureModel* fartherModel = nullptr;

    while (curCondHandle != nullptr) {
        CondHandle* condHandle = nullptr;
        const rtError_t ret = GetValidatedObject<CondHandle>(curCondHandle, condHandle);
        COND_PROC((ret != RT_ERROR_NONE), return nullptr;);
        fartherModel = dynamic_cast<CaptureModel*>(condHandle->GetParentModel());
        COND_PROC((fartherModel == nullptr), break;);
        curCondHandle = fartherModel->GetCondHandle();
    }

    return fartherModel;
}

CaptureModel::CaptureModel(ModelType type) : Model(type) { beginCaptureTimeStamp_ = MsprofSysCycleTime(); }

void CaptureModel::InsertGraphUpdateTask(TaskInfo* const taskInfo) { (void)updateInfo_.updateTask.insert(taskInfo); }

rtError_t CaptureModel::RequestTaskEnabled(TaskInfo* task, bool enabled)
{
    const char_t* const operation = enabled ? "Enabling a captured task" : "Disabling a captured task";
    COND_RETURN_AND_MSG_OUTER(
        !CanUpdate(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, operation, "task",
        RtFmtMsg(
            "The task (task_id=%hu) on stream (stream_id=%d) cannot be changed because the model "
            "(model_id=%u) in which the task is located is not in the READY or UPDATING state, status=%s. "
            "Ensure aclmdlRICaptureEnd has completed successfully before changing task states. "
            "If the model is in the FAULT or CAPTURE_INVALIDATED state, recreate the model and obtain a new task "
            "handle before retrying",
            task->id, task->stream->Id_(), Id_(), CaptureModelStatusToString(GetCaptureModelStatus()).c_str()));
    // Captured implementation tasks are controlled through their user-visible owner.
    if (task->taskOwner == static_cast<uint8_t>(TaskOwner::RT_TASK_INNER)) {
        SetCaptureModelStatus(RtCaptureModelStatus::FAULT);
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, operation, "task",
            RtFmtMsg(
                "Change the state of task (task_id=%hu) on stream (stream_id=%d) in model (model_id=%u) "
                "through its user-visible owner task",
                task->id, task->stream->Id_(), Id_()));
        return RT_ERROR_INVALID_VALUE;
    }
    if (!IsFixedKernelTask(task) && !IsFixedEventTask(task) && (task->type != TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL) &&
        (task->type != TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL) && (task->type != TS_TASK_TYPE_MEMCPY) &&
        (task->type != TS_TASK_TYPE_HOSTFUNC_CALLBACK) && (task->type != TS_TASK_TYPE_MEMSET) &&
        (task->type != TS_TASK_TYPE_MEM_WAIT_VALUE) && (task->type != TS_TASK_TYPE_MEM_WRITE_VALUE)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, operation, "task",
            RtFmtMsg(
                "The task (task_id=%hu) on stream (stream_id=%d) in model (model_id=%u) cannot be changed, "
                "task_type=%s. Supported task types are TASK_KERNEL(1), TASK_SIMT_KERNEL(15), "
                "TASK_EVENT_RECORD(2), TASK_EVENT_WAIT(3), TASK_EVENT_RESET(4), TASK_VALUE_WRITE(5), "
                "TASK_VALUE_WAIT(6), TASK_MEMCPY(7), TASK_MEMSET(9), and TASK_HOST(11)",
                task->id, task->stream->Id_(), Id_(), GetUserTaskTypeDescription(task).c_str()));
        return RT_ERROR_INVALID_VALUE;
    }
    if (enabled && (updateLayout_ == CaptureUpdateLayout::STATIC)) {
        SetCaptureModelStatus(RtCaptureModelStatus::FAULT);
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, operation, "task",
            RtFmtMsg(
                "The task (task_id=%hu) on stream (stream_id=%d) cannot be enabled because the model "
                "(model_id=%u) in which the task is located already uses static update mode. "
                "Recreate the model and use aclmdlRIExecuteAsync to apply dynamic updates without calling "
                "aclmdlRIUpdate",
                task->id, task->stream->Id_(), Id_()));
        return RT_ERROR_INVALID_VALUE;
    }
    const rtError_t checkError = CheckMemcpyTaskForStateUpdate(task, operation, Id_());
    COND_RETURN_WITH_NOLOG(checkError != RT_ERROR_NONE, checkError);
    const bool paramsPending = task->updateFlag == static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    if ((GetLatestTaskEnabled(task) != static_cast<uint8_t>(enabled)) || (enabled && paramsPending)) {
        const rtError_t error = AllocateTaskUpdates({task});
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        InsertGraphUpdateTask(task);
    }
    if (task->updateInfo != nullptr) {
        task->updateInfo->latestEnabled = enabled;
    }
    SetCaptureModelStatus(RtCaptureModelStatus::UPDATING);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PrepareCompactTaskUpdates(bool& hasWork)
{
    hasWork = false;
    COND_RETURN_AND_MSG_OUTER(
        updateLayout_ == CaptureUpdateLayout::DYNAMIC, RT_ERROR_MODEL_UPDATE_FAILED, ErrorCode::EE1018, "Model update",
        RtFmtMsg(
            "The model (model_id=%u) uses dynamic updates and cannot be updated through aclmdlRIUpdate. "
            "Recreate the model and use aclmdlRIExecuteAsync to submit dynamic updates",
            Id_()));
    for (TaskInfo* const task : updateInfo_.updateTask) {
        NULL_PTR_RETURN(task, RT_ERROR_TASK_NULL);
        hasWork = hasWork || !task->updateInfo->latestEnabled ||
                  (task->updateFlag != static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
        if (!task->updateInfo->latestEnabled) {
            rtTaskType taskType = RT_TASK_DEFAULT;
            const rtError_t error = ConvertTaskType(task, &taskType);
            ERROR_PROC_RETURN_MSG_INNER(
                error, SetCaptureModelStatus(RtCaptureModelStatus::FAULT), "get task type failed, retCode=%#x.", error);
            const bool isSupportedTaskType = (taskType == RT_TASK_KERNEL) || (taskType == RT_TASK_SIMT_KERNEL) ||
                                             (taskType == RT_TASK_EVENT_RECORD) || (taskType == RT_TASK_EVENT_WAIT) ||
                                             (taskType == RT_TASK_EVENT_RESET) || (taskType == RT_TASK_VALUE_WRITE) ||
                                             (taskType == RT_TASK_VALUE_WAIT);
            const bool cannotDisable = !isSupportedTaskType || (task->type == TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL);
            COND_PROC(cannotDisable, SetCaptureModelStatus(RtCaptureModelStatus::FAULT));
            COND_RETURN_AND_MSG_OUTER(
                cannotDisable, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Updating the capture model", "task",
                RtFmtMsg(
                    "The task (task_id=%hu) on stream (stream_id=%d) in model (model_id=%u) cannot be disabled "
                    "in static update mode, task_type=%s%s. Supported task types are "
                    "TASK_KERNEL(1), TASK_SIMT_KERNEL(15), TASK_EVENT_RECORD(2) (excluding external event record), "
                    "TASK_EVENT_WAIT(3), TASK_EVENT_RESET(4), TASK_VALUE_WRITE(5), and TASK_VALUE_WAIT(6)",
                    task->id, task->stream->Id_(), Id_(), TaskTypeToString(taskType).c_str(),
                    task->type == TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL ? " (external event record)" : ""));
        }
    }
    return RT_ERROR_NONE;
}

void CaptureModel::ClearGraphUpdateTask() { updateInfo_.updateTask.clear(); }
// 写到capture_utils 里面
bool CaptureModel::IsCaptureModelRunningAfterPoll() const
{
    if (!IsCaptureModelRunning()) {
        return false;
    }
    RawDevice* const rawDev = dynamic_cast<RawDevice*>(Context_()->Device_());
    if (rawDev != nullptr) {
        rawDev->PollEndGraphNotifyInfoByModelId(Id_());
    }
    return IsCaptureModelRunning();
}

CaptureModel::~CaptureModel() noexcept
{
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        FinalizeHostStateOnExit();
        return;
    }
    ReleaseExternalRefreshTable();

    ReleaseLogicSqActiveTaskStream();

    if (executionOrderEvent_ != nullptr) {
        TryToFreeEventIdAndDestroyEvent(&executionOrderEvent_, executionOrderEvent_->EventId_(), true);
    }
    if (streamSyncEvent_ != nullptr) {
        TryToFreeEventIdAndDestroyEvent(&streamSyncEvent_, streamSyncEvent_->EventId_(), true);
    }

    // 清空capturestream和单算子流关系
    singleOperStmIdAndCaptureStmIdMap_.clear();

    for (Event* const evt : singleOperEvents_) {
        evt->SetCaptureEvent(nullptr);
    }
    singleOperEvents_.clear();

    for (Event* evt : captureEvents_) {
        evt->SetCaptureStream(nullptr);
        TryToFreeEventIdAndDestroyEvent(&evt, evt->EventId_(), true, true);
    }
    captureEvents_.clear();
    refCount_ = 0U;
    (void)ReleaseAllJetty();
    DeconstructSqCq();
    ClearStreamActiveTask();
    DELETE_A(switchInfo_);
    SetIsSendSqe(false);

    const std::list<Stream*> streamsCpy(StreamList_());
    // all stream need unbind first
    for (Stream* const streamObj : streamsCpy) {
        if (!IsSupportDecoupling()) {
            (void)UnBindSqPerStream(streamObj);
        }
        (void)DelStream(streamObj);
        Context_()->InsertStreamList(streamObj);
    }

    // model bind with no stream, then destroy stream.
    for (Stream* const streamObj : streamsCpy) {
        (void)Context_()->StreamDestroy(streamObj, true);
    }
    (void)Context_()->Device_()->ClearEndGraphNotifyInfoByModel(this);

    ReleaseArgsDeviceBufferBackups(true);
    for (auto condHandle : condHandles_) {
        DELETE_O(condHandle);
    }
    condHandles_.clear();

    cachedAllSubModels_.clear();

    LogicSqManage* mgr = Context_()->Device_()->GetLogicSqManage();
    headLogicSqs_.clear();
    for (LogicSq* sq : logicSqs_) {
        mgr->FreeLogicSq(sq->Id_());
    }
    logicSqs_.clear();

    updateInfo_.updateTask.clear();
    updateInfo_.curApplyUpdateTask.clear();
}

rtError_t CaptureModel::LoadCompleteByStreamPrep(Stream*& stream)
{
    Device* const dev = Context_()->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        stream = Context_()->GetCtrlSQStream();
    } else {
        stream = Context_()->DefaultStream_();
    }

    const rtError_t error = UpdateLabelCountPtr();
    if (error != RT_ERROR_NONE) {
        ERROR_RETURN_MSG_INNER(error, "Failed to copy label count, retCode=%#x.", static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::LoadCompleteByStreamPostp(Stream* const stream)
{
    stream->isModelComplete = true;
    const rtError_t error = stream->Synchronize();
    ERROR_RETURN_MSG_INNER(error, "Failed to synchronize default stream, retCode=%#x.", static_cast<uint32_t>(error));
    SetModelLoadComplete(true);
    SetFirstExecute(true);
    for (Stream* const sinkStream : StreamList_()) {
        if (!CheckSqQuery(sinkStream)) {
            break;
        }
        const uint32_t sqId = sinkStream->GetSqId();
        const uint32_t tsId = sinkStream->Device_()->DevGetTsId();
        const uint32_t devId = sinkStream->Device_()->Id_();
        const uint32_t flags = sinkStream->Flags();
        Driver* driver = sinkStream->Device_()->Driver_();
        uint16_t devTail = 0;
        const uint32_t totalTask = sinkStream->GetCurSqPos();
        if ((flags & RT_STREAM_AICPU) != 0U) {
            continue;
        }
        mmTimespec timeBegin = mmGetTickCount();
        uint64_t diff = 0ULL;
        do {
            COND_PROC(driver->GetSqTail(devId, tsId, sqId, devTail) != RT_ERROR_NONE, break);
            diff = GetTimeInterval(timeBegin);
        } while ((devTail < static_cast<uint16_t>(totalTask)) && (diff <= MAX_WAIT_TIME)); // Max wait time is 5000 ms
        COND_PROC(
            (diff > MAX_WAIT_TIME),
            RT_LOG(
                RT_LOG_EVENT,
                "refresh SqTail time is more than 5s, model_id=%u, stream_id=%d, devTail=%hu, totalTask=%u", Id_(),
                sinkStream->Id_(), devTail, totalTask));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::LoadCompleteByStream(void)
{
    Stream* stream = nullptr;
    rtError_t error = LoadCompleteByStreamPrep(stream);
    ERROR_RETURN_MSG_INNER(error, "Preprocess of load completion failed, retCode=%#x.", static_cast<uint32_t>(error));

    TaskInfo* maintainceTask = nullptr;
    Device* const dev = Context_()->Device_();

    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        error = dev->GetCtrlSQ().SendModelLoadCompleteMsg(this, GetFirstTaskId());
        ERROR_RETURN_MSG_INNER(error, "SendModelLoadCompleteMsg failed, retCode=%#x.", static_cast<uint32_t>(error));
    } else {
        TaskInfo submitTaskInfo = {};
        rtError_t errorReason;
        maintainceTask = stream->AllocTask(&submitTaskInfo, TS_TASK_TYPE_MODEL_MAINTAINCE, errorReason);
        NULL_PTR_RETURN_MSG(maintainceTask, errorReason);

        (void)ModelMaintainceTaskInit(
            maintainceTask, MMT_MODEL_PRE_PROC, this, stream, RT_MODEL_HEAD_STREAM, GetFirstTaskId());

        error = dev->SubmitTask(maintainceTask);
        ERROR_GOTO_MSG_INNER(
            error, ERROR_TASK, "Failed to submit model pre proc task, retCode=%#x.", static_cast<uint32_t>(error));
    }
    SetNeedSubmitTask(true);

    error = LoadCompleteByStreamPostp(stream);
    ERROR_RETURN_MSG_INNER(error, "Postprocess of load completion failed, retCode=%#x.", static_cast<uint32_t>(error));

    return error;
ERROR_TASK:
    (void)dev->GetTaskFactory()->Recycle(maintainceTask);
    return error;
}

rtError_t CaptureModel::LoadComplete()
{
    Device* const dev = Context_()->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        return ModelLoadCompleteByStream(this);
    }

    return LoadCompleteByStream();
}

rtError_t CaptureModel::SetEventBeforeExecute(Stream* const exeStm, CaptureModel* const captureMdl)
{
    rtError_t error = RT_ERROR_NONE;
    auto& addStreams = captureMdl->GetAddStreamMap();
    if (addStreams.empty()) {
        return RT_ERROR_NONE;
    }
    if (streamSyncEvent_ == nullptr) {
        error = CreateExecutionSyncEvent(Context_(), &streamSyncEvent_);
        ERROR_RETURN(error, "Create added stream synchronization event failed, model_id=%u.", Id_());
    }
    for (const auto& streamObj : addStreams) {
        error = RecordStreamSyncEvent(streamSyncEvent_, streamObj.first);
        ERROR_RETURN(error, "Record added stream event failed, stream_id=%d.", streamObj.first->Id_());
        error = WaitStreamSyncEvent(streamSyncEvent_, exeStm);
        ERROR_RETURN(error, "Wait added stream event failed, stream_id=%d.", exeStm->Id_());
    }
    return error;
}

rtError_t CaptureModel::SetEventAfterExecute(Stream* const exeStm, CaptureModel* const captureMdl)
{
    rtError_t error = RT_ERROR_NONE;
    auto& addStreams = captureMdl->GetAddStreamMap();
    if (addStreams.empty()) {
        return RT_ERROR_NONE;
    }
    NULL_PTR_RETURN_MSG(streamSyncEvent_, RT_ERROR_EVENT_NULL);
    for (const auto& streamObj : addStreams) {
        error = RecordStreamSyncEvent(streamSyncEvent_, exeStm);
        ERROR_RETURN(error, "Record execution stream event failed, stream_id=%d.", exeStm->Id_());
        error = WaitStreamSyncEvent(streamSyncEvent_, streamObj.first);
        ERROR_RETURN(error, "Wait execution stream event failed, stream_id=%d.", streamObj.first->Id_());
    }
    return error;
}
bool CaptureModel::IsAddStream(const Stream* stm) const
{
    for (auto& addStreams : addStreamMap_) {
        for (auto& addStream : addStreams.second) {
            if (addStream == stm) {
                return true;
            }
        }
    }
    return false;
}

void CaptureModel::ReportTrackData(Profiler* profiler)
{
    for (const auto& s : StreamList_()) {
        if (s == nullptr) {
            continue;
        }

        const StreamCapture* const capture = StreamCapture::Get(s);
        if (capture == nullptr) {
            continue;
        }
        for (const auto& taskId : capture->GetCachedTaskIds()) {
            profiler->ReportTrackData(s, taskId);
        }
    }

    // 调用方持有trackDataReportMutex_，后续replay无需重复上报当前Track采集的Graph任务元数据。
    trackDataReportFlag_ = true;
}

void CaptureModel::ReportTrackDataForAllModels(Profiler* profiler)
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        if (curMdl != this) {
            // 当前Model的锁由ReportCacheTrackData持有，子Model需要获取各自的锁保护flag写入。
            const std::lock_guard<std::mutex> lock(curMdl->trackDataReportMutex_);
            curMdl->ReportTrackData(profiler);
            continue;
        }
        curMdl->ReportTrackData(profiler);
    }

    return;
}

void CaptureModel::ReportCacheTrackData()
{
    // 加锁与Stop复位串行；true表示当前Track采集已完成元数据上报，无需再次上报。
    const std::lock_guard<std::mutex> lock(trackDataReportMutex_);
    if (trackDataReportFlag_) {
        return;
    }
    Profiler* profilerPtr = Runtime::Instance()->Profiler_();
    if ((profilerPtr == nullptr) || !(profilerPtr->GetTrackProfEnable())) {
        return;
    }
    ReportTrackDataForAllModels(profilerPtr);
    ReportedStreamInfoForProfilingForAllModels();
    ReportShapeInfoForProfilingForAllModels();
}

void CaptureModel::ResetTrackDataReportFlag()
{
    // 等待正在进行的元数据上报结束，再把flag设置为false，下一轮Track采集重新上报。
    const std::lock_guard<std::mutex> lock(trackDataReportMutex_);
    trackDataReportFlag_ = false;
}

std::vector<CaptureModel*>& CaptureModel::GetAllSubCaptureModels()
{
    if (!cachedAllSubModels_.empty()) {
        return cachedAllSubModels_;
    }

    std::vector<CaptureModel*> stack;
    stack.push_back(this);

    do {
        CaptureModel* cur = stack.back();
        stack.pop_back();
        if (cur != this) {
            cachedAllSubModels_.push_back(cur);
        }

        for (const auto& it : cur->condHandleTaskMap_) {
            for (auto* mdl : it.second->GetSubCaptureModels()) {
                CaptureModel* subModel = dynamic_cast<CaptureModel*>(mdl);
                if (subModel != nullptr) {
                    stack.push_back(subModel);
                }
            }
        }
    } while (!stack.empty());

    return cachedAllSubModels_;
}

uint32_t CaptureModel::GetSubModelStreamIdBySqId(const uint16_t sqId)
{
    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        const uint32_t subStreamId = subModel->GetStreamIdBySqId(sqId);
        if (subStreamId != UINT32_MAX) {
            RT_LOG(
                RT_LOG_DEBUG,
                "Found stream id in submodel, parent_model_id=%u, sub_model_id=%u, sq_id=%hu, stream_id=%u", Id_(),
                subModel->Id_(), sqId, subStreamId);
            return subStreamId;
        }
    }
    return UINT32_MAX;
}

void CaptureModel::ClearCachedAllSubModels() { cachedAllSubModels_.clear(); }

rtError_t CaptureModel::InitAllSubCaptureModelCondTaskByDefValue(Stream* const stm)
{
    rtError_t error = RT_ERROR_NONE;
    for (const auto& it : condHandleTaskMap_) {
        error = it.second->InitCondTaskByDefValue(stm);
        ERROR_RETURN(
            error, "Init cond task default value failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
    }

    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        for (const auto& it : subModel->condHandleTaskMap_) {
            error = it.second->InitCondTaskByDefValue(stm);
            ERROR_RETURN(
                error, "Sub model init cond task default value failed, root model_id=%u, sub model_id=%u, retCode=%#x.",
                Id_(), subModel->Id_(), static_cast<uint32_t>(error));
        }
    }

    return RT_ERROR_NONE;
}

rtError_t CaptureModel::CheckExecuteReady(void) const
{
    if (IsCapturing()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Checking whether the capture model is ready", "modelRI",
            RtFmtMsg("ModelRI (model_id=%u) is in capturing state, status=CAPTURING", Id_()));
        return RT_ERROR_MODEL_CAPTURED;
    }

    if (IsExecuteException()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Checking whether the capture model is ready", "modelRI",
            RtFmtMsg("ModelRI (model_id=%u) is not ready, status=EXECUTION_FAILED", Id_()));
        return RT_ERROR_MODEL_EXE_FAILED;
    }

    if ((captureModelStatus_ != RtCaptureModelStatus::READY) &&
        (captureModelStatus_ != RtCaptureModelStatus::UPDATING)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Checking whether the capture model is ready", "modelRI",
            RtFmtMsg(
                "ModelRI (model_id=%u) is not ready, status=%s", Id_(),
                CaptureModelStatusToString(captureModelStatus_).c_str()));
        return RT_ERROR_MODEL_EXE_FAILED;
    }

    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PreModelExecute(
    Stream* const stm, ExternalEventRefreshInfo* refreshInfo, bool& executeRefAcquired)
{
    executeRefAcquired = false;
    rtError_t error = AddPreviousExecutionDependency(stm);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error,
        "Failed to wait for previous model execution, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(), Id_(),
        static_cast<uint32_t>(error));

    error = SetEventBeforeExecute(stm, this);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Set event before model execute failed, stream_id=%d, model_id=%u, retCode=%#x.",
        stm->Id_(), Id_(), static_cast<uint32_t>(error));
    error = BuildSqCq(stm);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Build SQ/CQ failed, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(), Id_(),
        static_cast<uint32_t>(error));
    executeRefAcquired = IsSoftwareSqEnable();

    error = InitAllSubCaptureModelCondTaskByDefValue(stm);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error,
        "Failed to initialize sub acl graph condition value, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(),
        Id_(), static_cast<uint32_t>(error));

    error = PrepareGraphUpdateProc(stm);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_MODEL_EXE_FAILED, error);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Prepare graph update failed, stream_id=%d, model_id=%u, retCode=%#x.",
        stm->Id_(), Id_(), static_cast<uint32_t>(error));

    error = PrepareExternalEventRefreshInfo(refreshInfo);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error,
        "Prepare external launch refresh failed, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(), Id_(),
        static_cast<uint32_t>(error));

    error = SubmitExternalEventRefreshInfo(
        stm, refreshInfo, externalEventRefreshDeviceBase_, externalEventRefreshLayout_.totalSize, Id_());
    if (error != RT_ERROR_NONE) {
        RollbackExternalEventRefreshInfo(refreshInfo);
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Submit external launch refresh failed, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(),
            Id_(), static_cast<uint32_t>(error));
        return error;
    }
    CommitExternalEventRecords(refreshInfo);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::ExecuteModel(
    Stream* const stm, int32_t timeout, const uint8_t executeMode, ExternalEventRefreshInfo* refreshInfo)
{
    ReportCacheTrackData();
    curReplayExternalEventsRes_ = &refreshInfo->retainedEventResources;
    ScopeGuard clearRetainedResources([this]() { curReplayExternalEventsRes_ = nullptr; });
    rtError_t error =
        (executeMode == RT_MODEL_CAPTURE_EXECUTE_DEFAULT) ? Model::Execute(stm, timeout) : Model::ExecuteAsync(stm);
    if (error != RT_ERROR_NONE) {
        RollbackExternalEventRefreshInfo(refreshInfo);
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Model execute failed, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(), Id_(),
            static_cast<uint32_t>(error));
        return error;
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PostModelExecute(Stream* const stm, ExternalEventRefreshInfo* refreshInfo)
{
    UNUSED(refreshInfo);
    rtError_t error = SetEventAfterExecute(stm, this);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Set event after model execute failed, stream_id=%d, model_id=%u, retCode=%#x.",
        stm->Id_(), Id_(), static_cast<uint32_t>(error));

    error = EvtRecord(executionOrderEvent_, stm);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error,
        "Failed to record model execution order event, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(), Id_(),
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::ExecuteCommon(Stream* const stm, int32_t timeout, const uint8_t executeMode)
{
    COND_RETURN_AND_MSG_INVALID_CONTEXT_STREAM_WITH_FUNC_DESC(
        stm, Context_(), RT_ERROR_STREAM_CONTEXT, "Executing the capture model running instance");
    RT_LOG(RT_LOG_INFO, "capture model execute, model_id=%u!", Id_());
    const std::lock_guard<std::mutex> executeLock(executionOrderMutex_);
    rtError_t error = CheckExecuteReady();
    if (error != RT_ERROR_NONE) {
        return error;
    }

    ExternalEventRefreshInfo refreshInfo = {};
    bool executeRefAcquired = false;
    ScopeGuard executeRefGuard([this, &executeRefAcquired]() {
        if (executeRefAcquired) {
            CaptureModelExecuteFinish(RT_ERROR_NONE);
        }
    });
    error = PreModelExecute(stm, &refreshInfo, executeRefAcquired);
    if (error != RT_ERROR_NONE) {
        return error;
    }
    isEndGraphNotifyWaitSubmitted_ = false;
    error = ExecuteModel(stm, timeout, executeMode, &refreshInfo);
    if ((error == RT_ERROR_NONE) || isEndGraphNotifyWaitSubmitted_) {
        executeRefGuard.ReleaseGuard();
    }
    if (error != RT_ERROR_NONE) {
        return error;
    }
    return PostModelExecute(stm, &refreshInfo);
}

rtError_t CaptureModel::AddPreviousExecutionDependency(Stream* const stm) const
{
    const Stream* const previousStream = GetExeStream();
    if ((previousStream == nullptr) || (previousStream == stm)) {
        return RT_ERROR_NONE;
    }

    return EvtWait(executionOrderEvent_, stm, MAX_UINT32_NUM);
}
rtError_t CaptureModel::Execute(Stream* const stm, int32_t timeout)
{
    Context* const context = Context_();
    NULL_PTR_RETURN_MSG(context, RT_ERROR_CONTEXT_NULL);
    Stream* const executeStream = (stm == nullptr) ? context->DefaultStream_() : stm;
    NULL_STREAM_PTR_RETURN_MSG(executeStream);

    return ExecuteCommon(executeStream, timeout, RT_MODEL_CAPTURE_EXECUTE_DEFAULT);
}

rtError_t CaptureModel::ExecuteAsync(Stream* const stm)
{
    Context* const context = Context_();
    NULL_PTR_RETURN_MSG(context, RT_ERROR_CONTEXT_NULL);
    Stream* const executeStream = (stm == nullptr) ? context->DefaultStream_() : stm;
    NULL_STREAM_PTR_RETURN_MSG(executeStream);

    return ExecuteCommon(executeStream, -1, RT_MODEL_CAPTURE_EXECUTE_ASYNC);
}

rtError_t CaptureModel::TearDown()
{
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        return Model::TearDown();
    }

    Profiler* profilerPtr = Runtime::Instance()->Profiler_();
    if (profilerPtr != nullptr) {
        if (profilerPtr->GetTrackProfEnable()) {
            EraseStreamInfoForProfiling();
        }
    }
    return Model::TearDown();
}

void CaptureModel::FinalizeHostStateOnExit() noexcept
{
    ReleaseArgsDeviceBufferBackups(false);
    singleOperStmIdAndCaptureStmIdMap_.clear();
    singleOperEvents_.clear();
    captureEvents_.clear();
    addStreamMap_.clear();
    streamSyncEvent_ = nullptr;
    externalRecordEventItems_.clear();
    externalWaitEventItems_.clear();
    externalEventRefreshHostTemplate_.reset();
    externalEventRefreshDeviceBase_ = nullptr;
    externalEventRefreshLayout_ = {};
    taskGroupStmIds_.clear();
    {
        const std::lock_guard<std::mutex> lock(rdmaPiValueModifyTaskInfoMutex_);
        rdmaPiValueModifyTaskInfoMap_.clear();
    }
    isNeedUpdateEndGraph_ = false;
    // 进程退出时模型不再参与replay，避免在硬退出清理路径中额外加锁。
    trackDataReportFlag_ = false;
}

rtError_t CaptureModel::ResetCaptureEvents(Stream* const stm) const { return ResetCaptureEventsProc(this, stm); }

static bool HasExternalEventItem(
    const std::map<std::tuple<uint32_t, uint32_t>, Event*>& items, const Event* const event)
{
    return std::any_of(items.begin(), items.end(), [event](const auto& item) { return item.second == event; });
}

rtError_t CaptureModel::CheckExternalEventConstraints(const Event* const event, bool isRecord) const
{
    NULL_PTR_RETURN_MSG(event, RT_ERROR_EVENT_NULL);
    const auto& sameTypeItems = isRecord ? externalRecordEventItems_ : externalWaitEventItems_;
    // 检查同一Event是否已登记相同类型的external操作。
    if (isRecord) {
        COND_RETURN_AND_MSG_OUTER(
            HasExternalEventItem(sameTypeItems, event), RT_ERROR_INVALID_VALUE, ErrorCode::EE1018,
            "Recording an external event",
            "The same event can be used with ACL_EVENT_RECORD_EXTERNAL only once in the same graph. Use different "
            "events for multiple external record operations in one graph");
    } else {
        COND_RETURN_AND_MSG_OUTER(
            HasExternalEventItem(sameTypeItems, event), RT_ERROR_INVALID_VALUE, ErrorCode::EE1018,
            "Stream waiting for an external event",
            "The same event can be used with ACL_EVENT_WAIT_EXTERNAL only once in the same graph. Use different "
            "events for multiple external wait operations in one graph");
    }
    // 检查同一Event是否同时登记了record和wait两种external操作。
    // 同一Event分别下发一次record external和wait external并不涉及record的flag切换或者wait的flag切换，在api层不拦截。
    const auto& otherTypeItems = isRecord ? externalWaitEventItems_ : externalRecordEventItems_;
    COND_RETURN_AND_MSG_OUTER(
        HasExternalEventItem(otherTypeItems, event), RT_ERROR_INVALID_VALUE, ErrorCode::EE1018,
        "Capturing external event synchronization",
        "The same event cannot be used for both ACL_EVENT_RECORD_EXTERNAL and ACL_EVENT_WAIT_EXTERNAL in the same "
        "graph. Use normal capture record/wait inside one graph, or use different graphs for external graph-to-graph "
        "synchronization");
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::AddExternalRecordEvent(Event* event, uint32_t captureStreamId, uint32_t taskId)
{
    auto key = std::make_tuple(captureStreamId, taskId);
    (void)externalRecordEventItems_.emplace(key, event);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::AddExternalWaitEvent(Event* event, uint32_t captureStreamId, uint32_t taskId)
{
    auto key = std::make_tuple(captureStreamId, taskId);
    (void)externalWaitEventItems_.emplace(key, event);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::AllocateExternalRefreshTable()
{
    externalEventRefreshHostTemplate_ = std::shared_ptr<uint8_t[]>(
        new (std::nothrow) uint8_t[externalEventRefreshLayout_.totalSize](), std::default_delete<uint8_t[]>());
    COND_RETURN_AND_MSG_OUTER(
        externalEventRefreshHostTemplate_ == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        externalEventRefreshLayout_.totalSize, "new");
    Device* const dev = Context_()->Device_();
    NULL_PTR_RETURN_MSG(dev, RT_ERROR_DEVICE_NULL);
    Driver* const driver = dev->Driver_();
    NULL_PTR_RETURN_MSG(driver, RT_ERROR_DRV_NULL);
    const rtError_t error = driver->DevMemAllocWithBackupFlag(
        &externalEventRefreshDeviceBase_, externalEventRefreshLayout_.totalSize, RT_MEMORY_DEFAULT, dev->Id_(),
        DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        const uint64_t totalSize = externalEventRefreshLayout_.totalSize;
        externalEventRefreshHostTemplate_.reset();
        externalEventRefreshDeviceBase_ = nullptr;
        externalEventRefreshLayout_ = {};
        ERROR_RETURN_MSG_INNER(
            error, "Allocate external refresh device table failed, model_id=%u, size=%" PRIu64 "(bytes), retCode=%#x.",
            Id_(), totalSize, error);
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::BuildActualExternalRecordTasks()
{
    const uint64_t recordEntrySize = static_cast<uint64_t>(GetExternalRecordRefreshEntrySize());
    size_t index = 0U;
    for (const auto& taskRef : externalRecordEventItems_) {
        const uint32_t captureStreamId = std::get<0>(taskRef.first);
        const uint32_t taskId = std::get<1>(taskRef.first);
        TaskInfo* const taskInfo = GetTaskInfo(Context_()->Device_(), captureStreamId, taskId);
        const auto entryAddr = RtValueToPtr<const void*>(
            RtPtrToValue(externalEventRefreshDeviceBase_) + externalEventRefreshLayout_.recordOffset +
            index * recordEntrySize);
        const rtError_t error = InitExternalRecordTask(taskInfo, taskRef.second, entryAddr);
        if (error != RT_ERROR_NONE) {
            ReleaseExternalRefreshTable();
            ERROR_RETURN(error, "Build actual external record tasks failed, model_id=%u, retCode=%#x.", Id_(), error);
        }
        index++;
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::BuildActualExternalWaitTasks()
{
    size_t index = 0U;
    for (const auto& taskRef : externalWaitEventItems_) {
        const uint32_t captureStreamId = std::get<0>(taskRef.first);
        const uint32_t taskId = std::get<1>(taskRef.first);
        TaskInfo* taskInfo = GetTaskInfo(Context_()->Device_(), captureStreamId, taskId);
        const auto entryAddr = RtValueToPtr<const void*>(
            RtPtrToValue(externalEventRefreshDeviceBase_) + externalEventRefreshLayout_.waitOffset +
            index * EXTERNAL_WAIT_REFRESH_ENTRY_SIZE);
        const rtError_t error = CaptureWaitExternalTaskInit(taskInfo, taskRef.second, entryAddr);
        if (error != RT_ERROR_NONE) {
            ReleaseExternalRefreshTable();
            ERROR_RETURN(error, "Build actual external wait tasks failed, model_id=%u, retCode=%#x.", Id_(), error);
        }
        index++;
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::RebuildAllExternalTaskSqes() const
{
    for (const auto& taskRef : externalRecordEventItems_) {
        const uint32_t captureStreamId = std::get<0>(taskRef.first);
        const uint32_t taskId = std::get<1>(taskRef.first);
        TaskInfo* const taskInfo = GetTaskInfo(Context_()->Device_(), captureStreamId, taskId);
        COND_RETURN_ERROR_MSG_INNER(
            (taskInfo == nullptr) || (taskInfo->type != TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL), RT_ERROR_INVALID_VALUE,
            "External record task is invalid, model_id=%u, stream_id=%u, task_id=%u.", Id_(), captureStreamId, taskId);
        const rtError_t error = UpdateHostSqeBufferByTask(taskInfo);
        ERROR_RETURN(
            error, "Failed to rebuild external record SQE, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
    }
    for (const auto& taskRef : externalWaitEventItems_) {
        const uint32_t captureStreamId = std::get<0>(taskRef.first);
        const uint32_t taskId = std::get<1>(taskRef.first);
        TaskInfo* const taskInfo = GetTaskInfo(Context_()->Device_(), captureStreamId, taskId);
        COND_RETURN_ERROR_MSG_INNER(
            (taskInfo == nullptr) || (taskInfo->type != TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL), RT_ERROR_INVALID_VALUE,
            "External wait task is invalid, model_id=%u, stream_id=%u, task_id=%u.", Id_(), captureStreamId, taskId);
        const rtError_t error = UpdateHostSqeBufferByTask(taskInfo);
        ERROR_RETURN(
            error, "Failed to rebuild external wait SQE, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::FinalizeExternalRefreshTable()
{
    rtError_t error = CalculateExternalEventRefreshLayout(
        externalRecordEventItems_.size(), externalWaitEventItems_.size(), &externalEventRefreshLayout_);
    ERROR_RETURN(error, "Calculate external refresh table failed, model_id=%u, retCode=%#x.", Id_(), error);
    if (externalEventRefreshLayout_.totalSize == 0U) {
        return RT_ERROR_NONE;
    }

    error = AllocateExternalRefreshTable();
    ERROR_RETURN(error, "Allocate external refresh table failed, model_id=%u, retCode=%#x.", Id_(), error);
    error = BuildActualExternalRecordTasks();
    ERROR_RETURN(error, "Build actual external record tasks failed, model_id=%u, retCode=%#x.", Id_(), error);
    error = BuildActualExternalWaitTasks();
    ERROR_RETURN(error, "Build actual external wait tasks failed, model_id=%u, retCode=%#x.", Id_(), error);
    return RT_ERROR_NONE;
}

void CaptureModel::ReleaseExternalRefreshTable()
{
    if (externalEventRefreshDeviceBase_ != nullptr) {
        Device* const dev = Context_()->Device_();
        if ((dev != nullptr) && (dev->Driver_() != nullptr)) {
            (void)dev->Driver_()->DevMemFree(externalEventRefreshDeviceBase_, dev->Id_());
        }
    }
    externalEventRefreshHostTemplate_.reset();
    externalEventRefreshDeviceBase_ = nullptr;
    externalEventRefreshLayout_ = {};
}

rtError_t CaptureModel::PrepareExternalRecordsForReplay(ExternalEventRefreshInfo* refreshInfo)
{
    NULL_PTR_RETURN_MSG(refreshInfo, RT_ERROR_INVALID_VALUE);
    rtError_t error = RT_ERROR_NONE;
    const uint64_t recordEntrySize = static_cast<uint64_t>(GetExternalRecordRefreshEntrySize());
    ScopeGuard rollbackGuard([refreshInfo]() { RollbackExternalEventRefreshInfo(refreshInfo); });
    size_t index = 0U;
    for (const auto& item : externalRecordEventItems_) {
        const uint32_t streamId = std::get<0>(item.first);
        const uint32_t taskId = std::get<1>(item.first);
        TaskInfo* const taskInfo = GetTaskInfo(Context_()->Device_(), streamId, taskId);
        COND_RETURN_ERROR_MSG_INNER(
            (taskInfo == nullptr) || (taskInfo->updateInfo == nullptr), RT_ERROR_INVALID_VALUE,
            "External record task is invalid, model_id=%u, stream_id=%u, task_id=%u.", Id_(), streamId, taskId);
        EventResource record = {item.second,      0U,
                                INVALID_EVENT_ID, static_cast<int32_t>(streamId),
                                taskId,           taskInfo->u.writeValTask.expectCqeCnt};
        void* eventAddr = nullptr;
        if ((record.event == nullptr) || (record.event->Device_() == nullptr)) {
            error = RT_ERROR_EVENT_NULL;
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "External record event is invalid, model_id=%u.", Id_());
            return error;
        }
        error = record.event->Device_()->AllocExpandingPoolEvent(&eventAddr, &record.eventId);
        ERROR_RETURN_MSG_INNER(error, "Allocate external record event failed, model_id=%u, retCode=%#x.", Id_(), error);
        record.eventAddr = RtPtrToValue(eventAddr);
        refreshInfo->preparedRecords.push_back(record);
        void* recordEntry = RtValueToPtr<void*>(
            RtPtrToValue(refreshInfo->hostRefresh.get()) + externalEventRefreshLayout_.recordOffset +
            index * recordEntrySize);
        error = FillExternalRecordRefreshEntry(recordEntry, record.eventAddr);
        ERROR_RETURN_MSG_INNER(
            error, "Fill external record refresh entry failed, model_id=%u, retCode=%#x.", Id_(), error);
        RT_LOG(
            RT_LOG_INFO, "Prepare external record, model_id=%u, index=%zu, event_id=%d, event_addr=0x%" PRIx64 ".",
            Id_(), index, record.eventId, record.eventAddr);
        index++;
    }
    rollbackGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PrepareExternalWaitsForReplay(ExternalEventRefreshInfo* refreshInfo)
{
    NULL_PTR_RETURN_MSG(refreshInfo, RT_ERROR_INVALID_VALUE);
    rtError_t error = RT_ERROR_NONE;
    ScopeGuard rollbackGuard([refreshInfo]() { RollbackExternalEventRefreshInfo(refreshInfo); });
    size_t index = 0U;
    for (const auto& item : externalWaitEventItems_) {
        uint64_t eventAddr = 0U;
        EventResource resource = {};
        if (item.second == nullptr) {
            error = RT_ERROR_EVENT_NULL;
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "External wait event is null, model_id=%u.", Id_());
            return error;
        }
        error = RetainRecordedEventForExternalWait(item.second, &eventAddr, &resource);
        ERROR_RETURN_MSG_INNER(error, "Retain external wait producer failed, model_id=%u, retCode=%#x.", Id_(), error);
        uint64_t* waitEntry = RtValueToPtr<uint64_t*>(
            RtPtrToValue(refreshInfo->hostRefresh.get()) + externalEventRefreshLayout_.waitOffset +
            index * EXTERNAL_WAIT_REFRESH_ENTRY_SIZE);
        *waitEntry = eventAddr;
        RT_LOG(
            RT_LOG_INFO, "Prepare external wait, model_id=%u, index=%zu, event_id=%d, event_addr=0x%" PRIx64 ".", Id_(),
            index, resource.eventId, eventAddr);
        if (resource.event != nullptr) {
            refreshInfo->retainedEventResources.push_back(resource);
        }
        index++;
    }
    rollbackGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PrepareExternalEventRefreshInfo(ExternalEventRefreshInfo* refreshInfo)
{
    NULL_PTR_RETURN_MSG(refreshInfo, RT_ERROR_INVALID_VALUE);
    if (externalEventRefreshLayout_.totalSize == 0U) {
        return RT_ERROR_NONE;
    }

    ScopeGuard rollbackGuard([refreshInfo]() { RollbackExternalEventRefreshInfo(refreshInfo); });
    rtError_t error = InitExternalEventHostRefresh(
        refreshInfo, externalEventRefreshHostTemplate_.get(), externalEventRefreshLayout_.totalSize, Id_());
    ERROR_RETURN(error, "Init external refresh host buffer failed, model_id=%u, retCode=%#x.", Id_(), error);
    error = PrepareExternalRecordsForReplay(refreshInfo);
    ERROR_RETURN(error, "Prepare external refresh records failed, model_id=%u, retCode=%#x.", Id_(), error);
    error = PrepareExternalWaitsForReplay(refreshInfo);
    ERROR_RETURN(error, "Prepare external refresh waits failed, model_id=%u, retCode=%#x.", Id_(), error);
    rollbackGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

static bool HasPendingTaskEnabledUpdate(const TaskInfo* task) { return GetLatestTaskEnabled(task) != task->isEnabled; }

static void AdoptTaskEnabledState(TaskInfo* const taskInfo)
{
    const uint8_t enabled = GetLatestTaskEnabled(taskInfo);
    taskInfo->isEnabled = enabled;

    const MemcpyCaptureInfo* const captureInfo = GetMemoryCaptureInfo(*taskInfo);
    if (captureInfo == nullptr) {
        return;
    }

    for (TaskInfo* const fragment : captureInfo->splitTasks) {
        fragment->isEnabled = enabled;
    }
}

static bool HasPendingTaskParams(const TaskInfo* task)
{
    // Capture caches parameters for GetParams too; only UPDATE publishes a parameter request.
    return (task->updateInfo != nullptr) && (task->updateInfo->latestParams.isValid != 0U) &&
           (task->updateFlag == static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
}

static bool NeedsTaskEnabledSqes(const TaskInfo* task)
{
    // Disable, Enable without parameters, or a blocking callback.
    return HasPendingTaskEnabledUpdate(task) &&
           (!task->updateInfo->latestEnabled || !HasPendingTaskParams(task) ||
            ((task->type == TS_TASK_TYPE_HOSTFUNC_CALLBACK) && task->u.callbackLaunchTask.isBlock));
}

rtError_t CaptureModel::CheckUpdateTask() const
{
    for (const auto& taskInfo : updateInfo_.updateTask) {
        const bool enabledChanged = HasPendingTaskEnabledUpdate(taskInfo);
        // Disable may have registered a static-only value task before the mode was selected.
        COND_RETURN_AND_MSG_OUTER(
            enabledChanged &&
                ((taskInfo->type == TS_TASK_TYPE_MEM_WAIT_VALUE) || ((taskInfo->type == TS_TASK_TYPE_MEM_WRITE_VALUE) &&
                                                                     (strcmp(taskInfo->typeName, "EVENT_RESET") != 0))),
            RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Updating task state", "task",
            RtFmtMsg(
                "Tasks created by aclrtValueWait or aclrtValueWrite cannot be enabled or disabled through "
                "dynamic updates. "
                "Call aclmdlRIUpdate to submit task state changes in static update mode. "
                "If the model already uses dynamic updates, recreate it first. "
                "model_id=%u, stream_id=%d, task_id=%hu, task_type=%s",
                Id_(), taskInfo->stream->Id_(), taskInfo->id, GetUserTaskTypeDescription(taskInfo).c_str()));
        if (enabledChanged && !SupportsFixedTask(taskInfo)) {
            const char_t* const externalEvent =
                taskInfo->type == TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL ? " for external event record" :
                taskInfo->type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL   ? " for external event wait" :
                                                                         "";
            const std::string reason = RtFmtMsg(
                "Current task type is %s%s and cannot be dynamically updated. Supported task types are "
                "TASK_KERNEL(1), TASK_SIMT_KERNEL(15), TASK_EVENT_RECORD(2) (excluding external event record), "
                "TASK_EVENT_WAIT(3) (excluding external event wait), TASK_EVENT_RESET(4), "
                "TASK_MEMCPY(7), TASK_MEMSET(9), and TASK_HOST(11)",
                GetUserTaskTypeDescription(taskInfo).c_str(), externalEvent);
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1017, "Updating captured task states", "task",
                RtFmtMsg(
                    "%s. The operation targets task (task_id=%hu) on stream (stream_id=%d) "
                    "in model (model_id=%u), task_type=%s",
                    reason.c_str(), taskInfo->id, taskInfo->stream->Id_(), Id_(),
                    GetUserTaskTypeDescription(taskInfo).c_str()));
            return RT_ERROR_INVALID_VALUE;
        }
        // Keep parameter admission before requests are consumed; disabled tasks defer their parameters.
        if (!HasPendingTaskParams(taskInfo) || (GetLatestTaskEnabled(taskInfo) == 0U)) {
            continue;
        }
        if (((taskInfo->type == TS_TASK_TYPE_MEMSET) &&
             (taskInfo->u.memsetAsyncTaskInfo.memsetCaptureInfo != nullptr)) ||
            (taskInfo->type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL) ||
            (taskInfo->type == TS_TASK_TYPE_HOSTFUNC_CALLBACK) ||
            ((taskInfo->type == TS_TASK_TYPE_MEMCPY) &&
             (taskInfo->u.memcpyAsyncTaskInfo.copyMethod == static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY)))) {
            continue;
        }
        if ((taskInfo->type == TS_TASK_TYPE_KERNEL_AICORE) || (taskInfo->type == TS_TASK_TYPE_KERNEL_AIVEC)) {
            continue;
        }
        COND_RETURN_AND_MSG_OUTER(
            taskInfo->type != TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL, RT_ERROR_MODEL_EXE_FAILED, ErrorCode::EE1017,
            "Updating task parameters", "modelRI",
            RtFmtMsg(
                "ModelRI (model_id=%u) contains a task that cannot be updated during execution. "
                "Please try calling aclmdlRIUpdate first",
                Id_()));
    }
    return RT_ERROR_NONE;
}

void CaptureModel::SwapUpdateTask()
{
    updateInfo_.curApplyUpdateTask.clear();
    updateInfo_.curApplyUpdateTask.swap(updateInfo_.updateTask);

    return;
}

rtError_t ConstructTaskDisabledSqes(TaskInfo* task, void* buffer)
{
    auto* const sqes = static_cast<rtStarsSqe_t*>(buffer);
    for (uint32_t index = 0U; index < task->sqeNum; ++index) {
        const rtError_t error = ConstructFixedNopSqe(task, sqes[index]);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }
    return RT_ERROR_NONE;
}

static rtError_t GetNormalTaskSqeBuffer(const TaskInfo* task, std::shared_ptr<void>& buffer)
{
    const auto* const host = reinterpret_cast<const rtStarsSqe_t*>(task->stream->GetHostSqeAddrByPos(task->pos));
    std::shared_ptr<void> normalBuffer;
    rtError_t error = AllocateTaskSqeBuffer(task, normalBuffer);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    const size_t bytes = GetTaskSqeBytes(task->sqeNum);
    if (NeedReadNormalTaskSqeFromDevice(task)) {
        const void* deviceSqe = task->stream->GetDeviceSqeAddrByPos(task->pos);
        NULL_PTR_RETURN_MSG(deviceSqe, RT_ERROR_INVALID_VALUE);
        error = task->stream->Device_()->Driver_()->MemCopySync(
            normalBuffer.get(), bytes, deviceSqe, bytes, RT_MEMCPY_DEVICE_TO_HOST);
        ERROR_RETURN(error, "Read converted PCIe SQE for task (task_id=%hu) failed.", task->id);
    } else {
        const errno_t ret = memcpy_s(normalBuffer.get(), bytes, host, bytes);
        COND_RETURN_ERROR(
            ret != EOK, RT_ERROR_INVALID_VALUE, "Save normal SQEs for task (task_id=%hu) failed, retCode=%d.", task->id,
            ret);
    }
    buffer = std::move(normalBuffer);
    return RT_ERROR_NONE;
}

static rtError_t PrepareDisabledTaskSqes(TaskInfo* task, void* output)
{
    const uint32_t sqeNum = task->sqeNum;
    const size_t bytes = GetTaskSqeBytes(sqeNum);
    uint8_t* const host = task->stream->GetHostSqeAddrByPos(task->pos);
    const errno_t initRet = memset_s(output, bytes, 0, bytes);
    COND_RETURN_WARN(initRet != EOK, RT_ERROR_INVALID_VALUE, "Initialize task SQEs failed.");
    const rtError_t error = ConstructTaskDisabledSqes(task, output);
    ERROR_RETURN(
        error,
        "Construct disabled task SQEs failed for task (task_id=%hu) on stream (stream_id=%d) "
        "in model (model_id=%u), "
        "internal_task_type=%s(%d), "
        "pos=%u, sqe_num=%u, retCode=%#x.",
        task->id, task->stream->Id_(), task->stream->Model_()->Id_(), GetTaskDescByType(task->type),
        static_cast<int32_t>(task->type), task->pos, sqeNum, static_cast<uint32_t>(error));
    const errno_t ret = memcpy_s(host, bytes, output, bytes);
    COND_RETURN_WARN(
        ret != EOK, RT_ERROR_INVALID_VALUE,
        "Save disabled task Host SQEs failed for task (task_id=%hu) on stream (stream_id=%d) "
        "in model (model_id=%u), "
        "internal_task_type=%s(%d), "
        "pos=%u, sqe_num=%u, copy_size=%zu, retCode=%d.",
        task->id, task->stream->Id_(), task->stream->Model_()->Id_(), GetTaskDescByType(task->type),
        static_cast<int32_t>(task->type), task->pos, sqeNum, bytes, ret);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PrepareTaskEnabledUpdate(
    TaskInfo* const taskInfo, const bool enabled, std::vector<void*>& dsts, std::vector<void*>& srcs,
    std::vector<size_t>& sizes) const
{
    const uint32_t count = taskInfo->sqeNum;
    void* const hostAddress = taskInfo->stream->GetHostSqeAddrByPos(taskInfo->pos);
    COND_RETURN_WARN(
        !taskInfo->stream->IsSoftwareSqEnable() || (count == 0U) || (count > SQE_NUM_PER_TASK_MAX) ||
            (hostAddress == nullptr) || (taskInfo->stream->GetDeviceSqeAddrByPos(taskInfo->pos) == nullptr),
        RT_ERROR_INVALID_VALUE,
        "Invalid task SQE mapping for dynamic update of task (task_id=%hu) on stream (stream_id=%d) "
        "in model (model_id=%u), "
        "internal_task_type=%s(%d), "
        "pos=%u, sqe_num=%u, enabled=%u.",
        taskInfo->id, taskInfo->stream->Id_(), Id_(), GetTaskDescByType(taskInfo->type),
        static_cast<int32_t>(taskInfo->type), taskInfo->pos, count, static_cast<uint32_t>(enabled));
    const size_t bytes = GetTaskSqeBytes(count);
    TaskUpdateItem item = {};
    std::shared_ptr<void> hostBuffer;
    rtError_t error = RT_ERROR_NONE;
    if (enabled) {
        COND_RETURN_WARN(
            !CanReuseNormalTaskSqes(taskInfo), RT_ERROR_INVALID_VALUE,
            "Enable requires cached normal SQEs for task (task_id=%hu).", taskInfo->id);
        {
            const std::lock_guard<std::mutex> queueLock(taskInfo->updateInfo->updateMutex);
            hostBuffer = taskInfo->updateInfo->latestValidSqe;
        }
        NULL_PTR_RETURN(hostBuffer, RT_ERROR_INVALID_VALUE);
        // The cache is never modified after publishing, so upload it directly; only the Host SQE copy needs refreshing.
        const errno_t ret = memcpy_s(hostAddress, bytes, hostBuffer.get(), bytes);
        COND_RETURN_WARN(
            ret != EOK, RT_ERROR_INVALID_VALUE,
            "Restore task Host SQEs failed for task (task_id=%hu) on stream (stream_id=%d) "
            "in model (model_id=%u), copy_size=%zu, retCode=%d.",
            taskInfo->id, taskInfo->stream->Id_(), Id_(), bytes, ret);
    } else {
        error = AllocateTaskSqeBuffer(taskInfo, hostBuffer);
        ERROR_RETURN(
            error,
            "Allocate task state SQE buffer failed for task (task_id=%hu) on stream (stream_id=%d) "
            "in model (model_id=%u), "
            "internal_task_type=%s(%d), "
            "pos=%u, sqe_num=%u, enabled=%u, copy_size=%zu, retCode=%#x.",
            taskInfo->id, taskInfo->stream->Id_(), Id_(), GetTaskDescByType(taskInfo->type),
            static_cast<int32_t>(taskInfo->type), taskInfo->pos, count, static_cast<uint32_t>(enabled), bytes,
            static_cast<uint32_t>(error));
        {
            const std::lock_guard<std::mutex> queueLock(taskInfo->updateInfo->updateMutex);
            if (taskInfo->updateInfo->latestValidSqe == nullptr) {
                error = GetNormalTaskSqeBuffer(taskInfo, taskInfo->updateInfo->latestValidSqe);
                COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
            }
        }
        error = PrepareDisabledTaskSqes(taskInfo, hostBuffer.get());
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }
    error = AppendTaskUpdateCopy(taskInfo, hostBuffer.get(), dsts, srcs, sizes);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    item.launchNo = updateInfo_.launchCnt + 1U;
    item.enabledUpdate = enabled ? TaskEnabledUpdate::ENABLE : TaskEnabledUpdate::DISABLE;
    item.hostSqeBuffer = hostBuffer;
    error = EnqueueTaskUpdate(taskInfo, item);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PrepareTaskUpdate(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    rtError_t error = RT_ERROR_NONE;
    switch (taskInfo->type) {
        case TS_TASK_TYPE_HOSTFUNC_CALLBACK:
            error = PrepareHostFuncTaskUpdateInfo(taskInfo, dsts, srcs, sizes);
            break;
        case TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL:
            error = PrepareExternalRecordTaskUpdate(taskInfo, dsts, srcs, sizes);
            break;
        case TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL:
            return PrepareExternalWaitTaskUpdateInfo(taskInfo);
        case TS_TASK_TYPE_MEMSET:
            return PrepareMemsetTaskUpdate(*taskInfo, dsts, srcs, sizes);
        case TS_TASK_TYPE_MEMCPY:
            error = PrepareMemcpyTaskUpdate(taskInfo, dsts, srcs, sizes);
            break;
        case TS_TASK_TYPE_KERNEL_AICORE:
        case TS_TASK_TYPE_KERNEL_AIVEC:
            return PrepareKernelTaskUpdateInfo(taskInfo, dsts, srcs, sizes);
        default:
            error = RT_ERROR_MODEL_EXE_FAILED;
            break;
    }
    return error;
}

rtError_t CaptureModel::PrepareExternalWaitTaskUpdateInfo(TaskInfo* const taskInfo)
{
    const auto key = std::make_tuple(static_cast<uint32_t>(taskInfo->stream->Id_()), taskInfo->id);
    const auto eventItem = externalWaitEventItems_.find(key);
    COND_RETURN_ERROR(
        eventItem == externalWaitEventItems_.end(), RT_ERROR_INVALID_VALUE,
        "External wait task is missing, model_id=%u, stream_id=%d, task_id=%hu.", Id_(), taskInfo->stream->Id_(),
        taskInfo->id);
    NULL_PTR_RETURN_MSG(taskInfo->updateInfo, RT_ERROR_INVALID_VALUE);
    eventItem->second = taskInfo->updateInfo->latestParams.u.eventWaitUpdateParams.event;
    TaskUpdateItem item = {};
    item.launchNo = updateInfo_.launchCnt + 1U;
    item.hasParams = true;
    item.u.eventWaitInfo.event = eventItem->second;
    return EnqueueTaskUpdate(taskInfo, item);
}

rtError_t CaptureModel::PrepareHostFuncTaskUpdateInfo(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    TaskUpdateInfo* const taskUpdate = taskInfo->updateInfo;
    NULL_PTR_RETURN_MSG(taskUpdate, RT_ERROR_INVALID_VALUE);
    TaskUpdateItem updateItem{};
    updateItem.launchNo = updateInfo_.launchCnt + 1U;
    updateItem.hasParams = true;
    updateItem.enabledUpdate =
        HasPendingTaskEnabledUpdate(taskInfo) ? TaskEnabledUpdate::ENABLE : TaskEnabledUpdate::NONE;
    updateItem.u.hostInfo = taskUpdate->latestParams.u.hostUpdateParams;
    TaskInfo temporaryTask = *taskInfo;
    temporaryTask.u.callbackLaunchTask.callBackFunc = updateItem.u.hostInfo.fn;
    temporaryTask.u.callbackLaunchTask.fnData = updateItem.u.hostInfo.userData;
    rtError_t error = UpdateSqeBufferAndInitCopyBuffer(&temporaryTask, updateItem.hostSqeBuffer);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = AppendTaskUpdateCopy(taskInfo, updateItem.hostSqeBuffer.get(), dsts, srcs, sizes);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    return EnqueueTaskUpdate(taskInfo, updateItem);
}

rtError_t CaptureModel::PrepareKernelTaskUpdateInfo(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes) const
{
    // The caller holds the model update mutex while reading latestParams.
    TaskUpdateItem item = {};
    item.launchNo = updateInfo_.launchCnt + 1U;
    TaskInfo temporaryTask = {};
    ScopeGuard taskGuard([&temporaryTask]() { ReleaseKernelUpdateTask(temporaryTask); });
    rtError_t error = PrepareDynamicKernelUpdate(taskInfo, taskInfo->updateInfo->latestParams, item, temporaryTask);
    COND_PROC((error != RT_ERROR_NONE), return error;);
    item.enabledUpdate = HasPendingTaskEnabledUpdate(taskInfo) ? TaskEnabledUpdate::ENABLE : TaskEnabledUpdate::NONE;
    error = AppendTaskUpdateCopy(taskInfo, item.hostSqeBuffer.get(), dsts, srcs, sizes);
    COND_PROC((error != RT_ERROR_NONE), return error;);
    error = EnqueueTaskUpdate(taskInfo, item);
    COND_PROC((error != RT_ERROR_NONE), return error;);
    taskGuard.ReleaseGuard();
    RT_LOG(
        RT_LOG_DEBUG,
        "Queue kernel update, model_id=%u, stream_id=%d, task_id=%hu, launch_no=%u, args=%p, args_size=%u.", Id_(),
        taskInfo->stream->Id_(), taskInfo->id, item.launchNo, item.u.kernelInfo.args, item.u.kernelInfo.argsSize);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PrepareExternalRecordTaskUpdate(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    const auto key =
        std::make_tuple(static_cast<uint32_t>(taskInfo->stream->Id_()), static_cast<uint32_t>(taskInfo->id));
    const auto eventItem = externalRecordEventItems_.find(key);
    COND_RETURN_ERROR(
        (eventItem == externalRecordEventItems_.end()), RT_ERROR_INVALID_VALUE,
        "task does not match, model_id=%u, stream_id=%d, task_id=%hu.", Id_(), taskInfo->stream->Id_(), taskInfo->id);
    Event* const event = taskInfo->updateInfo->latestParams.u.eventRecordUpdateParams.event;
    eventItem->second = event;
    const TaskWrCqeFlag lastCqeFlag = taskInfo->u.writeValTask.cqeFlag;
    const TaskWrCqeFlag newCqeFlag = event->IsEventWithTimeline() ? TASK_WR_CQE_ALWAYS : TASK_WR_CQE_NEVER;
    TaskUpdateItem updateItem = {};
    updateItem.launchNo = updateInfo_.launchCnt + 1U;
    updateItem.hasParams = true;
    updateItem.u.eventRecordInfo.event = event;
    updateItem.u.eventRecordInfo.expectCqeNo =
        (newCqeFlag == TASK_WR_CQE_ALWAYS) ? taskInfo->u.writeValTask.expectCqeCnt + 1ULL : 0ULL;
    if (lastCqeFlag != newCqeFlag) {
        taskInfo->u.writeValTask.cqeFlag = newCqeFlag;
        rtError_t error = UpdateSqeBufferAndInitCopyBuffer(taskInfo, updateItem.hostSqeBuffer);
        COND_PROC((error != RT_ERROR_NONE), return error;);

        error = AppendTaskUpdateCopy(taskInfo, updateItem.hostSqeBuffer.get(), dsts, srcs, sizes);
        COND_PROC((error != RT_ERROR_NONE), return error;);
    }
    return EnqueueTaskUpdate(taskInfo, updateItem);
}

rtError_t CaptureModel::PrepareExternalRecordReplayInfo()
{
    GraphUpdateInfo& updateInfo = GetGraphUpdateInfo();
    updateInfo.isCurExecuteNeedCqe = 0;
    for (const auto& taskRef : externalRecordEventItems_) {
        Event* event = taskRef.second;
        const uint32_t streamId = std::get<0>(taskRef.first);
        const uint32_t taskId = std::get<1>(taskRef.first);
        TaskInfo* const taskInfo = GetTaskInfo(Context_()->Device_(), streamId, taskId);
        COND_PROC((taskInfo == nullptr), return RT_ERROR_INVALID_VALUE;);
        TaskWrCqeFlag newCqeFlag = TASK_WR_CQE_NEVER;
        uint64_t expectCqeNo = 0U;
        const bool isTimelineEvent = event->IsEventWithTimeline();
        if (isTimelineEvent) {
            taskInfo->u.writeValTask.expectCqeCnt++;
            updateInfo.totalNeedCqeCnt++;
            taskInfo->stream->AddCqePendingCnt();
            expectCqeNo = taskInfo->u.writeValTask.expectCqeCnt;
            newCqeFlag = TASK_WR_CQE_ALWAYS;
            updateInfo.isCurExecuteNeedCqe = 1U;
        }

        taskInfo->u.writeValTask.cqeFlag = newCqeFlag;
        //  没有在updateTask 里面， 但是本身带了timeline 还是需要入队的。
        if ((updateInfo.curApplyUpdateTask.count(taskInfo) == 0U) && isTimelineEvent) {
            TaskUpdateItem updateItem = {};
            updateItem.launchNo = updateInfo.launchCnt + 1U;
            updateItem.hasParams = true;
            updateItem.u.eventRecordInfo.event = event;
            updateItem.u.eventRecordInfo.expectCqeNo = expectCqeNo;
            /** 如果在taskupdate里面，已经入队并更新sqe了。
             * event发生改变，flag没变，不带time， 需要刷新event指针 ，所以要入queue
             * event发生改变，flag改变，不带timeline 到 带timeline，肯定要入queue
             * event发生改变，flag改变，带timeline 到 不带timeline，肯定要入queue
             * event未发生改变，flag 自身带timeline， 肯定要入queue
             */
            (void)EnqueueTaskUpdate(taskInfo, updateItem);
        }
    }

    return RT_ERROR_NONE;
}

rtError_t AttachGraphUpdateRes(TaskInfo* const taskInfo, CaptureModel* const captureModel)
{
    EndGraphNotifyWaitTaskInfo* const endGraphWaitTask = &(taskInfo->u.endGraphNotifyWaitTask);
    GraphUpdateInfo& updateInfo = captureModel->GetGraphUpdateInfo();
    endGraphWaitTask->launchNo = updateInfo.launchCnt;
    endGraphWaitTask->expectTotalRecvCqeCnt = updateInfo.totalNeedCqeCnt;
    endGraphWaitTask->isCurExecuteNeedCqe = updateInfo.isCurExecuteNeedCqe;
    if (!updateInfo.curApplyUpdateTask.empty()) {
        endGraphWaitTask->updateTask = new (std::nothrow) std::set<TaskInfo*>();
        COND_RETURN_AND_MSG_OUTER(
            endGraphWaitTask->updateTask == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
            sizeof(std::set<TaskInfo*>), "new");
        endGraphWaitTask->updateTask->swap(updateInfo.curApplyUpdateTask);
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::PrepareGraphUpdateProc(Stream* const exeStm)
{
    GraphUpdateInfo& updateInfo = GetGraphUpdateInfo();
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    rtError_t error = RT_ERROR_NONE;
    std::unique_lock<std::mutex> graphUpdateLock(updateInfo.updateMutex);
    COND_RETURN_AND_MSG_OUTER(
        (updateLayout_ == CaptureUpdateLayout::STATIC) && !updateInfo.updateTask.empty(), RT_ERROR_MODEL_EXE_FAILED,
        ErrorCode::EE1018, "Executing the capture model",
        RtFmtMsg(
            "The model (model_id=%u) cannot be executed because it has pending task updates in static update mode. "
            "Call aclmdlRIUpdate to submit the pending updates before executing the model",
            Id_()));
    error = CheckUpdateTask();
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    ScopeGuard updateFailure([this]() {
        SetCaptureModelStatus(RtCaptureModelStatus::FAULT);
        RT_LOG(RT_LOG_ERROR, "Graph update failed; model (model_id=%u) state changed to FAULT.", Id_());
    });
    SwapUpdateTask();

    for (TaskInfo* const taskInfo : updateInfo.curApplyUpdateTask) {
        if (NeedsTaskEnabledSqes(taskInfo)) {
            // Blocking callbacks restore associated tasks here; parameters rebuild the owner SQE.
            const uint8_t enabled = taskInfo->updateInfo->latestEnabled;
            const auto tasks = GetTaskEnabledUpdateGroup(taskInfo, (enabled != 0U) && HasPendingTaskParams(taskInfo));
            COND_RETURN_ERROR_MSG_INNER(
                tasks.empty(), RT_ERROR_MODEL_EXE_FAILED,
                "No associated tasks were found for enabling or disabling task (task_id=%hu) "
                "on stream (stream_id=%d) in model (model_id=%u).",
                taskInfo->id, taskInfo->stream->Id_(), Id_());
            const MemcpyCaptureInfo* const captureInfo = GetMemoryCaptureInfo(*taskInfo);
            error = captureInfo != nullptr ? CreateUpdateInfoForSplitTask(captureInfo) : AllocateTaskUpdates(tasks);
            ERROR_RETURN(
                error,
                "Failed to prepare resources for the Enable/Disable operation on task (task_id=%hu) "
                "on stream (stream_id=%d) in model (model_id=%u).",
                taskInfo->id, taskInfo->stream->Id_(), Id_());
            for (TaskInfo* const member : tasks) {
                NULL_PTR_RETURN(member->stream, RT_ERROR_INVALID_VALUE);
                error = PrepareTaskEnabledUpdate(member, enabled != 0U, dsts, srcs, sizes);
                ERROR_RETURN(
                    error,
                    "Failed to prepare the Enable/Disable operation for associated task (member_task_id=%hu) "
                    "on stream (member_stream_id=%d) in model (model_id=%u) for owner task "
                    "(owner_task_id=%hu, owner_task_type=%s) on stream (owner_stream_id=%d), "
                    "enabled=%u, retCode=%#x.",
                    member->id, member->stream->Id_(), Id_(), taskInfo->id,
                    GetUserTaskTypeDescription(taskInfo).c_str(), taskInfo->stream->Id_(),
                    static_cast<uint32_t>(enabled), static_cast<uint32_t>(error));
            }
        }
        ScopeGuard adoptState([taskInfo]() { AdoptTaskEnabledState(taskInfo); });
        if (!HasPendingTaskParams(taskInfo)) {
            continue;
        }
        if (!taskInfo->updateInfo->latestEnabled) {
            // Defer parameter updates until the task is enabled again.
            updateInfo.updateTask.insert(taskInfo);
            continue;
        }
        error = PrepareTaskUpdate(taskInfo, dsts, srcs, sizes);
        ERROR_RETURN(
            error,
            "Failed to prepare task parameters for task (task_id=%hu) on stream (stream_id=%d) "
            "in model (model_id=%u), "
            "task_type=%s, "
            "internal_task_type=%s(%d), retCode=%#x.",
            taskInfo->id, taskInfo->stream->Id_(), Id_(), GetUserTaskTypeDescription(taskInfo).c_str(),
            GetTaskDescByType(taskInfo->type), static_cast<int32_t>(taskInfo->type), static_cast<uint32_t>(error));
        taskInfo->updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP);
    }
    if (!updateInfo.curApplyUpdateTask.empty()) {
        updateLayout_ = CaptureUpdateLayout::DYNAMIC;
    }
    graphUpdateLock.unlock();

    if (!srcs.empty()) {
        error = BatchSendH2DAsyncTask(dsts.data(), sizes.data(), srcs.data(), sizes.data(), srcs.size(), exeStm);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "SQE batch update async failed for model (model_id=%u) on execute stream (execute_stream_id=%d), "
            "launch_no=%u, "
            "count=%zu, retCode=%#x.",
            Id_(), exeStm->Id_(), updateInfo.launchCnt + 1U, srcs.size(), static_cast<uint32_t>(error));
    }

    error = PrepareExternalRecordReplayInfo();
    COND_PROC((error != RT_ERROR_NONE), return error;);
    updateInfo.launchCnt++;
    updateFailure.ReleaseGuard();

    return RT_ERROR_NONE;
}

void CaptureModel::ProcessExternalRecordNormalCqe(TaskInfo* const taskInfo, const rtCqReport_t& logicCq)
{
    if ((taskInfo == nullptr) || (taskInfo->type != TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL) ||
        ((logicCq.errorType & (RT_STARS_EXIST_ERROR | RT_STARS_EXIST_WARNING)) != 0U) ||
        (taskInfo->updateInfo == nullptr)) {
        return;
    }

    uint64_t lastCqeNo = taskInfo->u.writeValTask.recvCqeNo;
    uint64_t expectCqeCnt = taskInfo->u.writeValTask.expectCqeCnt;

    TaskUpdateInfo* const taskUpdate = taskInfo->updateInfo;
    if (lastCqeNo >= expectCqeCnt) {
        return;
    }
    taskInfo->stream->SubCqePendingCnt();
    {
        const std::lock_guard<std::mutex> taskUpdateLock(taskUpdate->updateMutex);
        const uint64_t curCqeNo = lastCqeNo + 1ULL;
        bool isFindItem = false;
        while (!taskUpdate->updateQueue.empty() && !isFindItem) {
            TaskUpdateItem& item = taskUpdate->updateQueue.front();
            Event* const updateEvent = item.u.eventRecordInfo.event;
            if (item.u.eventRecordInfo.expectCqeNo == curCqeNo) {
                isFindItem = true;
            }
            if (isFindItem && (updateEvent->ExpectCqeNo_() == curCqeNo)) {
                updateEvent->RecordComplete(taskInfo, logicCq.u.timeStamp, UINT64_MAX, curCqeNo);
            }

            TaskUpdateItemPostProc(taskInfo, item);
            taskUpdate->updateQueue.pop();
        }

        taskInfo->u.writeValTask.recvCqeNo = curCqeNo;
    }
    updateInfo_.totalRecvCqeCnt.Add(1U);
}

rtError_t CaptureModel::CollectHcclStreams(std::vector<Stream*>& streams) const
{
    const std::lock_guard<std::mutex> guard(Context_()->GetCaptureLock());
    streams.clear();
    streams.reserve(addStreamMap_.size());
    for (const auto& entry : addStreamMap_) {
        streams.push_back(entry.first);
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::AddStreamToCaptureModel(Stream* const stm)
{
    int32_t streamId = stm->Id_();
    auto it = addStreamMap_.find(stm);
    if (it == addStreamMap_.end()) {
        CaptureSession* const captureSession = GetCaptureSession(Context_());
        NULL_PTR_RETURN_MSG(captureSession, RT_ERROR_CONTEXT_BASE);
        const rtError_t error = captureSession->StreamAddToCaptureModelProc(stm, this);
        if ((error != RT_ERROR_NONE) || (stm->GetCaptureStream() == nullptr)) {
            RT_LOG(
                RT_LOG_ERROR,
                "add stream to capture model failed, model_id=%u, device_id=%u, add stream_id=%d, retCode=%#x.", Id_(),
                Context_()->Device_()->Id_(), streamId, error);
            TerminateCapture();
            return error;
        }
        SetAddStreamMap(stm, stm->GetCaptureStream());
        RT_LOG(
            RT_LOG_INFO,
            "add stream to capture model, device_id=%u, model_id=%u, "
            "add stream_id=%d, stream_status=%s, capture stream_id=%d, retCode=%#x.",
            Context_()->Device_()->Id_(), Id_(), streamId, StreamCaptureStatusToString(stm->GetCaptureStatus()).c_str(),
            stm->GetCaptureStream()->Id_(), error);
    } else {
        RT_LOG(
            RT_LOG_WARNING, "already add stream_id=%d to capture model, device_id=%u, model_id=%u.", streamId,
            Context_()->Device_()->Id_(), Id_());
    }
    return RT_ERROR_NONE;
}

void CaptureModel::EnterCaptureNotify(const int32_t singleOperStmId, const int32_t captureStmId)
{
    SetCaptureModelStatus(RtCaptureModelStatus::CAPTURE_ACTIVE);
    InsertSingleOperStmIdAndCaptureStmId(singleOperStmId, captureStmId);
}

void CaptureModel::ExitCaptureNotifyForSingleModel()
{
    SetCaptureModelStatus(RtCaptureModelStatus::READY);

    Device* const dev = Context_()->Device_();
    for (const auto& iter : singleOperStmIdAndCaptureStmIdMap_) {
        Stream* oriStm = nullptr;
        (void)dev->GetStreamSqCqManage()->GetStreamById(static_cast<uint32_t>(iter.first), &oriStm);
        if (oriStm != nullptr) {
            oriStm->ResetCaptureInfo();
        }
    }

    for (Stream* const streamObj : StreamList_()) {
        StreamCapture* const capture = StreamCapture::Get(streamObj);
        if (capture != nullptr) {
            capture->ResetTaskGroup();
        }
    }
    for (Event* const evt : singleOperEvents_) {
        evt->SetCaptureEvent(nullptr);
    }
    singleOperEvents_.clear();
}

void CaptureModel::ExitCaptureNotify()
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        COND_PROC(curMdl->GetCaptureModelStatus() == RtCaptureModelStatus::READY, continue;)
        curMdl->ExitCaptureNotifyForSingleModel();
        curMdl->SetModelCacheOpInfoSwitch(0U);
    }
}

const TaskGroup* CaptureModel::GetTaskGroup(uint16_t streamId, uint16_t taskId)
{
    const std::unique_lock<std::mutex> lk(taskGroupListMutex_);
    for (const auto& taskGroup : taskGroupList_) {
        for (const auto& streamIdAndTaskId : taskGroup->taskIds) {
            if (streamIdAndTaskId.first == streamId && streamIdAndTaskId.second == taskId) {
                return taskGroup.get();
            }
        }
    }
    return nullptr;
}
void CaptureModel::DebugDotPrintTaskGroups(const uint32_t deviceId) const
{
    uint16_t taskGroupId = 0U;

    for (const auto& taskGroup : taskGroupList_) {
        uint16_t preTaskId = UINT16_MAX;
        uint16_t preStreamId = UINT16_MAX;
        uint16_t curTaskId = UINT16_MAX;
        uint16_t curStreamId = UINT16_MAX;

        const auto& taskVec = taskGroup->taskIds;
        if (taskVec.empty()) {
            RT_LOG_MODEL_DOT("device_id=%u, model_id=%u, taskGroupId=%u is empty.", deviceId, Id_(), taskGroupId);
            taskGroupId++;
            continue;
        }

        for (const auto& task : taskVec) {
            curStreamId = task.first;
            curTaskId = task.second;
            if ((task == (*(taskVec.cbegin()))) || (task == (*(taskVec.crbegin())))) {
                RT_LOG_MODEL_DOT(
                    "device_id=%u, model_id=%u, taskGroupId=%u, stream_id=%hu, task_id=%hu.", deviceId, Id_(),
                    taskGroupId, curStreamId, curTaskId);
                preTaskId = curTaskId;
                preStreamId = curStreamId;
                continue;
            }

            if (curStreamId != preStreamId) {
                RT_LOG_MODEL_DOT(
                    "device_id=%u, model_id=%u, taskGroupId=%u, stream_id=%hu, task_id=%hu.", deviceId, Id_(),
                    taskGroupId, preStreamId, preTaskId);
                RT_LOG_MODEL_DOT(
                    "device_id=%u, model_id=%u, taskGroupId=%u, stream_id=%hu, task_id=%hu.", deviceId, Id_(),
                    taskGroupId, curStreamId, curTaskId);
            }
            preTaskId = curTaskId;
            preStreamId = curStreamId;
        }
        taskGroupId++;
    }
}
bool CaptureModel::ReportSingleCaptureStreamInfo(
    uint16_t captureStatus, uint32_t captureStmId, uint32_t singleOperStmId, uint64_t timeStamp) const
{
    const uint16_t deviceId = static_cast<uint16_t>(Context_()->Device_()->Id_());

    MsprofCompactInfo compactInfoV1{};
    compactInfoV1.level = MSPROF_REPORT_RUNTIME_LEVEL;
    compactInfoV1.type = RT_PROFILE_TYPE_CAPTURE_STREAM_INFO;
    compactInfoV1.timeStamp = timeStamp;
    compactInfoV1.threadId = GetCurrentTid();
    compactInfoV1.dataLen = static_cast<uint32_t>(sizeof(MsprofCaptureStreamInfo));
    compactInfoV1.data.captureStreamInfo.captureStatus = captureStatus;
    compactInfoV1.data.captureStreamInfo.modelStreamId = static_cast<uint16_t>(captureStmId);
    compactInfoV1.data.captureStreamInfo.originalStreamId = static_cast<uint16_t>(singleOperStmId);
    compactInfoV1.data.captureStreamInfo.modelId = static_cast<uint16_t>(Id_());
    compactInfoV1.data.captureStreamInfo.deviceId = deviceId;

    const int32_t v1Error =
        MsprofReportCompactInfo(0, &compactInfoV1, static_cast<uint32_t>(sizeof(MsprofCompactInfo)));
    if (v1Error != MSPROF_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Reported capture stream info for profiling failed, retCode=%#x.", v1Error);
    }

    MsprofCompactInfo compactInfoV2{};
    compactInfoV2.level = compactInfoV1.level;
    compactInfoV2.type = RT_PROFILE_TYPE_CAPTURE_STREAM_INFO_V2;
    compactInfoV2.timeStamp = compactInfoV1.timeStamp;
    compactInfoV2.threadId = compactInfoV1.threadId;
    compactInfoV2.dataLen = static_cast<uint32_t>(sizeof(MsprofCaptureStreamInfoV2));
    compactInfoV2.data.captureStreamInfoV2.captureStatus = static_cast<uint8_t>(captureStatus);
    compactInfoV2.data.captureStreamInfoV2.streamId = captureStmId;
    compactInfoV2.data.captureStreamInfoV2.originalStreamId = singleOperStmId;
    compactInfoV2.data.captureStreamInfoV2.modelId = Id_();
    compactInfoV2.data.captureStreamInfoV2.deviceId = deviceId;

    const int32_t v2Error =
        MsprofReportCompactInfo(0, &compactInfoV2, static_cast<uint32_t>(sizeof(MsprofCompactInfo)));
    if (v2Error != MSPROF_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Reported capture stream info v2 for profiling failed, retCode=%#x.", v2Error);
    }

    return (v1Error == MSPROF_ERROR_NONE);
}

void CaptureModel::ReportedStreamInfoForProfiling() const
{
    for (const auto& iter : singleOperStmIdAndCaptureStmIdMap_) {
        for (const int32_t captureStmId : iter.second) {
            if (!ReportSingleCaptureStreamInfo(
                    0U, static_cast<uint32_t>(captureStmId), static_cast<uint32_t>(iter.first),
                    beginCaptureTimeStamp_)) {
                return;
            }
        }
    }
}

void CaptureModel::ReportedStreamInfoForProfilingForAllModels()
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        curMdl->ReportedStreamInfoForProfiling();
    }

    return;
}

void CaptureModel::EraseStreamInfoForProfiling() const
{
    (void)ReportSingleCaptureStreamInfo(1U, 0xFFFFFFFFU, 0xFFFFFFFFU, MsprofSysCycleTime());
}
Stream* CaptureModel::GetOriginalCaptureStream(void) const
{
    for (auto stm : StreamList_()) {
        const StreamCapture* const capture = StreamCapture::Get(stm);
        if ((capture != nullptr) && capture->IsOrigCaptureStream() && capture->IsLastLevelCaptureStream()) {
            return stm;
        }
    }

    return nullptr;
}
rtError_t CaptureModel::ReleaseNotifyId(uint32_t& releaseNum)
{
    rtError_t error = RT_ERROR_NOTIFY_NOT_COMPLETE;
    if ((GetEndGraphNotify() != nullptr) && (refCount_ == 0U)) {
        RT_LOG(RT_LOG_WARNING, "model_id=%u free endgraph notify_id=%u", Id_(), GetEndGraphNotify()->GetNotifyId());
        error = GetEndGraphNotify()->FreeId();
        COND_PROC(
            error != RT_ERROR_NONE,
            RT_LOG(RT_LOG_WARNING, "Free notify %u failed", GetEndGraphNotify()->GetNotifyId()));
        COND_PROC(error == RT_ERROR_NONE, isNeedUpdateEndGraph_ = true; releaseNum++;);
    }

    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        if (subModel->GetEndGraphNotify() != nullptr) {
            rtError_t subError = subModel->GetEndGraphNotify()->FreeId();
            subModel->isNeedUpdateEndGraph_ = true;
            COND_PROC(
                subError != RT_ERROR_NONE, RT_LOG(
                                               RT_LOG_DEBUG, "Model model_id=%u, free notify %u failed",
                                               subModel->Id_(), subModel->GetEndGraphNotify()->GetNotifyId()));
            COND_PROC(subError == RT_ERROR_NONE, releaseNum++;);
        }
    }

    return error;
}
rtError_t CaptureModel::AllocSqCqProc(const uint32_t logicSqNum) const
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t totalResNum = 0U;
    rtError_t errorTmp = RT_ERROR_NONE;

    do {
        error = Context_()->CheckStatus();
        ERROR_RETURN(error, "context is aborted, status=%#x.", static_cast<uint32_t>(error));
        error = Context_()->Device_()->GetDeviceSqCqManage()->AllocSqCq(logicSqNum, sqCqArray_);
        if ((error == RT_ERROR_DRV_NO_RESOURCES) || (error == RT_ERROR_DEVICE_SQCQ_POOL_RESOURCE_FULL)) {
            Context_()->Device_()->WakeUpRecycleThread();
            RT_LOG(RT_LOG_WARNING, "Try to recycle sqcq and alloc sqcq.");
            while (Context_()->Device_()->GetIsDoingRecycling()) {
                (void)mmSleep(1U);
            }
            error = Context_()->Device_()->GetDeviceSqCqManage()->AllocSqCq(logicSqNum, sqCqArray_);
        }
        totalResNum = Context_()->Device_()->GetDeviceSqCqManage()->GetSqCqPoolTotalResNum();
        COND_PROC(error != RT_ERROR_NONE, errorTmp = Context_()->TryRecycleModelResource(logicSqNum, 0U, this));
        COND_RETURN_ERROR(
            (errorTmp != RT_ERROR_NONE), errorTmp, "release resource failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(errorTmp));
        COND_PROC(error != RT_ERROR_NONE, (void)mmSleep(1U)); // sleep 1ms
    } while (((error != RT_ERROR_NONE) && (logicSqNum <= totalResNum)));

    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error,
        "sq cq res alloc failed, model_id=%u, alloc num=%u, total res num=%u, retCode=%#x.", Id_(), logicSqNum,
        totalResNum, static_cast<uint32_t>(error));

    return RT_ERROR_NONE;
}
rtError_t CaptureModel::UpdateNotifyId(Stream* const exeStream)
{
    Stream* origCaptureStream = GetOriginalCaptureStream();
    Notify* ntf = GetEndGraphNotify();
    COND_RETURN_ERROR_MSG_INNER(
        (origCaptureStream == nullptr || ntf == nullptr), RT_ERROR_STREAM_NULL,
        "Origin capture stream and end graph notify cannot be NULL pointers, model_id=%u.", Id_());

    rtError_t error = RT_ERROR_NONE;
    rtError_t errorTmp = RT_ERROR_NONE;
    const mmTimespec beginTime = mmGetTickCount();
    constexpr int32_t REPORT_TIME_UINT = 180 * 1000; // report timeout every 3 min.
    int32_t reportTime = REPORT_TIME_UINT;
    do {
        COND_PROC(IsProcessTimeout(beginTime, reportTime), reportTime += REPORT_TIME_UINT; RT_LOG(
                      RT_LOG_EVENT, "Alloc notify id three minutes! device_id=%u, model_id=%u, exec stream_id=%d.",
                      exeStream->Device_()->Id_(), Id_(), exeStream->Id_()));

        // 所有子模型共用一个notify，其中一个申请，其他的就不用再申请了
        COND_PROC(ntf->GetNotifyId() != MAX_UINT32_NUM, break;);
        error = Context_()->CheckStatus();
        ERROR_RETURN(error, "context is aborted, status=%#x.", static_cast<uint32_t>(error));
        error = ntf->AllocId();
        COND_PROC(error != RT_ERROR_NONE, errorTmp = Context_()->TryRecycleModelResource(0U, 1U, this));
        COND_PROC(errorTmp != RT_ERROR_NONE, mmSleep(1U));
    } while (error != RT_ERROR_NONE);

    if (!this->IsSubCaptureModel()) { // 只有根模型才刷新，其他各层级子模型发给ts的notify
                                      // id均为根模型的id，异常时直接解执行流的endgraph wait
        loadCompleteNotifyId_ = ntf->GetNotifyId();
    }

    CaptureSession* const captureSession = GetCaptureSession(origCaptureStream->Context_());
    NULL_PTR_RETURN_MSG(captureSession, RT_ERROR_CONTEXT_BASE);
    return captureSession->UpdateEndGraphTask(origCaptureStream, exeStream, ntf);
}

void CaptureModel::GetSqCqTotalNum(uint32_t& logicSqNum)
{
    logicSqNum = static_cast<uint32_t>(GetLogicSqs().size());

    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        logicSqNum += static_cast<uint32_t>(subModel->GetLogicSqs().size());
    }

    return;
}

// 为最终 LogicSq 分配物理资源，并刷新依赖这些资源的控制任务。
rtError_t CaptureModel::BuildSqCq(Stream* const exeStream)
{
    COND_PROC(!IsSoftwareSqEnable(), return RT_ERROR_NONE);
    const std::unique_lock<std::mutex> lk(sqBindMutex_);

    SetRootExeStreamIdAll(static_cast<uint32_t>(exeStream->Id_()));
    rtError_t error = BindJettyForUbdma();
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "bind jetties for streams failed, stream_id=%d, model_id=%u, retCode=%#x.",
        exeStream->Id_(), Id_(), static_cast<uint32_t>(error));

    COND_PROC_RETURN_WARN(
        (sqCqArray_ != nullptr) && (sqCqNum_ != 0U), RT_ERROR_NONE, refCount_++, "sqCqNum_=%u", sqCqNum_);

    uint32_t totalSqcqNum = 0;
    const uint32_t sqcqPoolResNum = Context_()->Device_()->GetDeviceSqCqManage()->GetSqCqPoolTotalResNum();
    GetSqCqTotalNum(totalSqcqNum);
    COND_RETURN_AND_MSG_OUTER(
        totalSqcqNum == 0U, RT_ERROR_INVALID_VALUE, ErrorCode::EE1009, std::to_string(Id_()),
        RtFmtMsg(
            "The current aclgraph model (model_id=%u) running instance neither contains any executable task nor "
            "contains any executable stream",
            Id_()));
    COND_PROC_RETURN_AND_MSG_OUTER(
        (totalSqcqNum > RT_DEVICE_SQCQ_RES_MAX_NUM), RT_ERROR_DRV_NO_RESOURCES, ErrorCode::EE1023,
        RT_LOG(
            RT_LOG_ERROR,
            "exec stream_id=%d, model_id=%u, totalSqcqNum=%u, sqcqPoolResNum=%u, maxResNum=%u, device_id=%u.",
            exeStream->Id_(), Id_(), totalSqcqNum, sqcqPoolResNum, RT_DEVICE_SQCQ_RES_MAX_NUM,
            Context_()->Device_()->Id_()),
        "Check Stream resource capacity",
        RtFmtMsg(
            "The ACL Graph requires %u SQ/CQ resources, exceeding the maximum of %u. Reduce the number of captured "
            "streams",
            totalSqcqNum, RT_DEVICE_SQCQ_RES_MAX_NUM));

    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0U;
    error = AllocAllSqCq();
    if (error != RT_ERROR_NONE) {
        RollbackAllSqCq();
        RT_LOG(
            RT_LOG_ERROR, "alloc all sqcq failed, stream_id=%d, model_id=%u, retCode=%#x.", exeStream->Id_(), Id_(),
            static_cast<uint32_t>(error));
        return error;
    }

    error = UpdateNotifyIdAll(exeStream);
    if (error != RT_ERROR_NONE) {
        ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum, false);
        RT_LOG(
            RT_LOG_ERROR, "update all notify id failed, stream_id=%d, model_id=%u, retCode=%#x.", exeStream->Id_(),
            Id_(), static_cast<uint32_t>(error));
        return error;
    }

    if (IsSupportDecoupling()) {
        // alcGraph decouped with TFSW: load compltete is not needed for model
        Stream* stream = nullptr;
        error = LoadCompleteByStreamPrep(stream);
    } else {
        // traditionnal aclGraph: endGraph and load compltete is needed for model
        error = LoadCompleteAll(loadCompleteNotifyId_);
    }
    if (error != RT_ERROR_NONE) {
        ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum, false);
        RT_LOG(
            RT_LOG_ERROR, "load complete all failed, stream_id=%d, model_id=%u, retCode=%#x.", exeStream->Id_(), Id_(),
            static_cast<uint32_t>(error));
        return error;
    }

    SetModelLoadCompleteFlag(true);
    UpdateIsNeedUpdateEndGraphFlagAll();
    // 刷新 Active 的目标 SQ ID、执行计数和寄存器地址。
    error = UpdateStreamActiveTaskFuncCallMemAll();
    if (error != RT_ERROR_NONE) {
        ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum, false);
        RT_LOG(
            RT_LOG_ERROR, "update all stream active task failed, stream_id=%d, model_id=%u, retCode=%#x.",
            exeStream->Id_(), Id_(), static_cast<uint32_t>(error));
        return error;
    }

    // 将 Condition、GOTO、JumpBack 的逻辑目标解析为物理跳转参数。
    error = UpdateCondTaskFuncCallMemAll();
    if (error != RT_ERROR_NONE) {
        ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum, false);
        RT_LOG(
            RT_LOG_ERROR, "update all cond task failed, stream_id=%d, model_id=%u, retCode=%#x.", exeStream->Id_(),
            Id_(), static_cast<uint32_t>(error));
        return error;
    }

    refCount_++;

    return RT_ERROR_NONE;
}

void CaptureModel::DeconstructSqCq(void)
{
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0U;
    const std::unique_lock<std::mutex> lk(sqBindMutex_);

    (void)ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum, true);
    return;
}

rtError_t CaptureModel::TryRecycleResource(uint32_t& releaseSqNum, uint32_t& releaseNtyNum)
{
    releaseSqNum = 0U;
    releaseNtyNum = 0U;
    if (!IsSoftwareSqEnable() || IsCaptureModelRunning() || !ModelSqOperTryLock()) {
        return RT_ERROR_NONE;
    }

    const rtError_t error = ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);
    ModelSqOperUnLock();
    return error;
}

rtError_t CaptureModel::TryRecycleResource(const JettyType type, uint32_t& releaseNum)
{
    releaseNum = 0U;
    if (!IsSoftwareSqEnable() || IsCaptureModelRunning() || !ModelSqOperTryLock()) {
        return RT_ERROR_NONE;
    }

    constexpr uint32_t normalJettyBitmap = (1U << static_cast<uint32_t>(JettyType::JETTY_TYPE_H2D)) |
                                           (1U << static_cast<uint32_t>(JettyType::JETTY_TYPE_D2D_IN_BOARD)) |
                                           (1U << static_cast<uint32_t>(JettyType::JETTY_TYPE_D2D_CROSS_BOARD));
    constexpr uint32_t dwqeJettyBitmap = 1U << static_cast<uint32_t>(JettyType::JETTY_TYPE_H2D_DWQE);
    const uint32_t jettyTypeBitmap = (type == JettyType::JETTY_TYPE_H2D_DWQE) ? dwqeJettyBitmap : normalJettyBitmap;
    const rtError_t error = RecycleJettyByType(jettyTypeBitmap, type, releaseNum);

    ModelSqOperUnLock();
    return error;
}

rtError_t CaptureModel::ReleaseSqCqAndNotifyId(uint32_t& releaseSqNum, uint32_t& releaseNtyNum, bool isDeconstruct)
{
    releaseSqNum = 0U;
    releaseNtyNum = 0U;
    if (refCount_ != 0U) {
        RT_LOG(
            RT_LOG_DEBUG, "model cannot be released, model_id=%u, sqCqNum=%u, refCount=%u.", Id_(), sqCqNum_,
            refCount_);
        return RT_ERROR_NONE;
    }

    if (sqCqNum_ == 0U) {
        // 析构未绑定SQ/CQ的Software SQ模型时，回收对应Stream预申请的SQ/CQ
        if (isDeconstruct && isSoftwareSqEnable_) {
            (void)Context_()->Device_()->GetDeviceSqCqManage()->FreeSqCq(
                nullptr, logicSqs_.size(), FreePolicy::DEFAULT);
        }
        return RT_ERROR_NONE;
    }

    // 先递归释放子模型资源
    rtError_t error = ReleaseAllSubModelSqCq(releaseSqNum);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "release all sub models sqcq failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
        return error;
    }

    error = UnBindSqCq();
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "unbind sq cq failed, model_id=%u, retCode=%#x.", Id_(),
        static_cast<uint32_t>(error));

    if (isDeconstruct) {
        const FreePolicy policy = IsExecuteException() ? (FreePolicy::FAULT) : (FreePolicy::DEFAULT);
        error = Context_()->Device_()->GetDeviceSqCqManage()->FreeSqCq(sqCqArray_, sqCqNum_, policy);
    } else {
        const FreePolicy policy = IsExecuteException() ? (FreePolicy::FAULT) : (FreePolicy::LAZY);
        error = Context_()->Device_()->GetDeviceSqCqManage()->FreeSqCq(sqCqArray_, sqCqNum_, policy);
    }
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "free sq cq failed, model_id=%u, retCode=%#x.", Id_(),
        static_cast<uint32_t>(error));

    releaseSqNum += sqCqNum_;
    DELETE_A(sqCqArray_);
    sqCqNum_ = 0U;

    (void)ReleaseNotifyId(releaseNtyNum);

    return RT_ERROR_NONE;
}

rtError_t CaptureModel::UnBindStreamToModel(void)
{
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = Context_()->Device_();
    /* unbind stream to model */
    for (auto stm : StreamList_()) {
        error = UnBindSqPerStream(stm);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "model unbind stream failed, device_id=%u, model_id=%u, stream_id=%d, retCode=%#x.", dev->Id_(), Id_(),
            stm->Id_(), static_cast<uint32_t>(error));
    }

    return RT_ERROR_NONE;
}

rtError_t CaptureModel::BindStreamToModel(void)
{
    rtError_t error = RT_ERROR_NONE;
    /* bind stream to model */
    for (auto stm : StreamList_()) {
        uint32_t streamFlag = static_cast<uint32_t>(RT_INVALID_FLAG);
        COND_PROC(IsModelHeadStream(stm), streamFlag = RT_HEAD_STREAM);

        error = BindSqPerStream(stm, streamFlag);
        COND_PROC(error != RT_ERROR_NONE, break);
    }
    return error;
}

// 将已申请的 SQ/CQ 绑定到 LogicSq，并登记物理 SQ 反查映射。
rtError_t CaptureModel::BindSqCq(void)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t index = 0U;
    const uint32_t logicSqNum = static_cast<uint32_t>(logicSqs_.size());
    Device* const dev = Context_()->Device_();

    COND_RETURN_ERROR_MSG_INNER(
        (sqCqNum_ != logicSqNum), RT_ERROR_INVALID_VALUE,
        "SQ/CQ numbers must be equal to logic sq numbers, sq num=%u, logic sq num=%u.", sqCqNum_, logicSqNum);

    if ((switchInfo_ == nullptr) && (sqCqNum_ != 0U)) {
        switchInfo_ = new (std::nothrow) struct sq_switch_stream_info[sqCqNum_]();
        COND_RETURN_AND_MSG_OUTER(
            switchInfo_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(sq_switch_stream_info) * sqCqNum_,
            "new");
    }

    /* bind sq to logic sq */
    for (LogicSq* logicSq : logicSqs_) {
        COND_RETURN_ERROR(
            logicSq == nullptr, RT_ERROR_INVALID_VALUE, "logic sq is null, device_id=%u, model_id=%u.", dev->Id_(),
            Id_());

        if (logicSq->GetStreamId() != UINT32_MAX) {
            Stream* stm = nullptr;
            error = dev->GetStreamSqCqManage()->GetStreamById(logicSq->GetStreamId(), &stm);
            COND_RETURN_ERROR(
                (error != RT_ERROR_NONE) || (stm == nullptr), RT_ERROR_STREAM_NULL,
                "Get stream by logic sq failed, device_id=%u, model_id=%u, stream_id=%u, logic_sq_id=%u, retCode=%#x.",
                dev->Id_(), Id_(), logicSq->GetStreamId(), logicSq->Id_(), static_cast<uint32_t>(error));
            stm->UpdateSqCq(&(sqCqArray_[index]));
        }

        if (IsSupportDecoupling()) {
            error = BindSqPrepare(sqCqArray_[index].sqId, dev);
            COND_RETURN_ERROR(
                (error != RT_ERROR_NONE), error,
                "check sq status failed, device_id=%u, model_id=%u, logic_sq_id=%u, sq_id=%u, cq_id=%u, "
                "retCode=%#x.",
                dev->Id_(), Id_(), logicSq->Id_(), sqCqArray_[index].sqId, sqCqArray_[index].cqId,
                static_cast<uint32_t>(error));
            // 新 2 包通过物理 SQ 配置资源，不使用源 Stream 身份。
            uint32_t streamId = UINT32_MAX;
            uint32_t pos = UINT32_MAX;
            logicSq->GetStreamIdAndPosByHwPos(0U, streamId, pos);
            switchInfo_[index].stream_id = streamId;
            switchInfo_[index].ts_agent_flag = true;
            switchInfo_[index].by_pass_stream_id_flag = true;
        } else {
            switchInfo_[index].stream_id = logicSq->GetStreamId();
            switchInfo_[index].ts_agent_flag = false;
            switchInfo_[index].by_pass_stream_id_flag = false;
        }

        logicSq->SetRtsqId(static_cast<uint16_t>(sqCqArray_[index].sqId));
        logicSq->SetCqId(sqCqArray_[index].cqId);
        // SQ/CQ 资源池分配时已完成物理 SQ 与寄存器虚拟地址的绑定及设备地址表同步。
        logicSq->SetSqRegVirtualAddr(sqCqArray_[index].sqRegVirtualAddr);
        uint64_t sqIdTmp = logicSq->GetRtsqId();

        switchInfo_[index].sq_id = logicSq->GetRtsqId();
        switchInfo_[index].sq_depth = logicSq->GetLogicSqDepth();
        // only for A5
        switchInfo_[index].stream_mem = logicSq->GetDeviceSqeAddr();
        LogicSqManage* mgr = dev->GetLogicSqManage();
        // rtsqId_ 已设置，绑定到 logicSqId（供 CQE 回收路径经 report.sqId 查 logicSq）
        (void)mgr->BindRtsqToLogicSq(logicSq->GetRtsqId(), logicSq->Id_());
        error = dev->Driver_()->MemCopySync(
            RtValueToPtr<void*>(logicSq->GetSqIdMemAddr()), sizeof(uint64_t), RtPtrToPtr<void*>(&(sqIdTmp)),
            sizeof(uint64_t), RT_MEMCPY_HOST_TO_DEVICE);
        if (error == RT_ERROR_DRV_NOT_SUPPORT) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1016, "Binding the streams to the SQ/CQ of the ACL Graph",
                "The driver does not support synchronous host-to-device memory copy");
        }
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "set logic sq id failed, device_id=%u, model_id=%u, logic_sq_id=%u, sq_id=%u, cq_id=%u, retCode=%#x.",
            dev->Id_(), Id_(), logicSq->Id_(), logicSq->GetRtsqId(), logicSq->GetCqId(), static_cast<uint32_t>(error));

        index++;
        RT_LOG(
            RT_LOG_DEBUG,
            "logic sq bind sq, device_id=%u, model_id=%u, logic_sq_id=%u, sq_id=%u, cq_id=%u, sqe_num=%u, "
            "sqDepth=%u.",
            dev->Id_(), Id_(), logicSq->Id_(), logicSq->GetRtsqId(), logicSq->GetCqId(), logicSq->GetSqeNum(),
            logicSq->GetLogicSqDepth());
    }

    error = dev->Driver_()->SqSwitchStreamBatch(dev->Id_(), switchInfo_, sqCqNum_);
    if (error == RT_ERROR_DRV_NOT_SUPPORT) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1016, "Binding the streams to the SQ/CQ of the ACL Graph",
            "The driver does not support binding streams to the SQ/CQ");
    }
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "logic sq bind sq failed, device_id=%u, model_id=%u, sqNum=%u, retCode=%#x.",
        dev->Id_(), Id_(), sqCqNum_, static_cast<uint32_t>(error));

    RT_LOG(RT_LOG_INFO, "logic sq bind sq success, device_id=%u, model_id=%u, num=%u.", dev->Id_(), Id_(), sqCqNum_);

    return error;
}

rtError_t CaptureModel::ConfigLogicSqTail(void) const
{
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = Context_()->Device_();
    for (LogicSq* logicSq : logicSqs_) {
        COND_RETURN_ERROR(
            logicSq->GetRtsqId() == MAX_UINT16_NUM, RT_ERROR_INVALID_VALUE,
            "Invalid logic sq rtsq id, device_id=%u, model_id=%u, logic_sq_id=%u.", dev->Id_(), Id_(), logicSq->Id_());
        error = dev->Driver_()->SetSqTail(dev->Id_(), dev->DevGetTsId(), logicSq->GetRtsqId(), logicSq->GetSqeNum());
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "set logic sq tail failed, device_id=%u, model_id=%u, logic_sq_id=%u, sq_id=%u, sq_tail=%u, "
            "retCode=%#x.",
            dev->Id_(), Id_(), logicSq->Id_(), logicSq->GetRtsqId(), logicSq->GetSqeNum(),
            static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::UnBindSqCq(void)
{
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = Context_()->Device_();

    if (!IsSupportDecoupling()) {
        COND_RETURN_WARN((switchInfo_ == nullptr), RT_ERROR_NONE, "switch info is null");
        error = UnBindStreamToModel();
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "model unbind stream failed, device_id=%u, model_id=%u, retCode=%#x.",
            dev->Id_(), Id_(), static_cast<uint32_t>(error));

        for (uint32_t index = 0U; index < sqCqNum_; index++) {
            RT_LOG(
                RT_LOG_DEBUG, "stream unbind sq, device_id=%u, model_id=%u, stream_id=%d, sqId=%u.", dev->Id_(), Id_(),
                switchInfo_[index].stream_id, switchInfo_[index].sq_id);
            switchInfo_[index].stream_id = UINT32_MAX;
            switchInfo_[index].ts_agent_flag = false;
            switchInfo_[index].by_pass_stream_id_flag = false;
        }

        /* stream unbind sq */
        error = dev->Driver_()->SqSwitchStreamBatch(dev->Id_(), switchInfo_, sqCqNum_);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "stream unbind sq failed, device_id=%u, model_id=%u, retCode=%#x.",
            dev->Id_(), Id_(), static_cast<uint32_t>(error));
    }

    LogicSqManage* mgr = dev->GetLogicSqManage();
    for (LogicSq* logicSq : logicSqs_) {
        COND_PROC(logicSq == nullptr, continue);
        const uint16_t sqId = logicSq->GetRtsqId();
        const uint32_t cqId = logicSq->GetCqId();
        if (sqId != UINT16_MAX) {
            mgr->UnbindRtsqFromLogicSq(sqId);
        }
        logicSq->SetCqId(UINT32_MAX);
        logicSq->SetRtsqId(UINT16_MAX);
        logicSq->SetSqRegVirtualAddr(0ULL);
        RT_LOG(
            RT_LOG_DEBUG, "logic sq unbind sq, device_id=%u, model_id=%u, logic_sq_id=%u, sq_id=%u, cq_id=%u.",
            dev->Id_(), Id_(), logicSq->Id_(), sqId, cqId);
    }

    for (auto stm : StreamList_()) {
        if (stm->GetSqId() != UINT32_MAX) {
            stm->ResetSqCq();
        }
    }

    RT_LOG(RT_LOG_INFO, "logic sq unbind sq success, device_id=%u, model_id=%u, num=%u.", dev->Id_(), Id_(), sqCqNum_);
    return error;
}
rtError_t CaptureModel::MarkStreamActiveTask(TaskInfo* streamActiveTask)
{
    const std::unique_lock<std::mutex> lk(streamActiveTaskListMutex_);
    streamActiveTaskList_.push_back(streamActiveTask);

    return RT_ERROR_NONE;
}

void CaptureModel::MarkLogicSqSqeRefreshTask(TaskInfo* const task)
{
    if (task == nullptr) {
        return;
    }
    const std::lock_guard<std::mutex> lock(logicSqSqeRefreshTaskMutex_);
    (void)logicSqSqeRefreshTasks_.insert(task);
}

void CaptureModel::ClearLogicSqSqeRefreshTasks()
{
    const std::lock_guard<std::mutex> lock(logicSqSqeRefreshTaskMutex_);
    logicSqSqeRefreshTasks_.clear();
}

rtError_t CaptureModel::RefreshLogicSqTaskSqes()
{
    // 避免持锁执行 SQE 构造及 Device 内存更新，刷新期间登记集合保持只读。
    std::vector<TaskInfo*> tasks;
    {
        const std::lock_guard<std::mutex> lock(logicSqSqeRefreshTaskMutex_);
        COND_PROC(logicSqSqeRefreshTasks_.empty(), return RT_ERROR_NONE);
        tasks.assign(logicSqSqeRefreshTasks_.begin(), logicSqSqeRefreshTasks_.end());
    }

    LogicSqManage* const manager = Context_()->Device_()->GetLogicSqManage();
    NULL_PTR_RETURN(manager, RT_ERROR_INVALID_VALUE);
    for (TaskInfo* const task : tasks) {
        COND_RETURN_ERROR(
            (task == nullptr) || (task->stream == nullptr), RT_ERROR_INVALID_VALUE,
            "Invalid logic sq refresh task, model_id=%u.", Id_());

        uint32_t logicSqId = 0U;
        uint32_t hwPos = 0U;
        COND_RETURN_ERROR(
            !task->stream->GetHwPosByPos(task->pos, logicSqId, hwPos), RT_ERROR_INVALID_VALUE,
            "Get logic sq refresh position failed, model_id=%u, stream_id=%d, task_id=%u, task_pos=%u.", Id_(),
            task->stream->Id_(), task->id, task->pos);

        RT_LOG(
            RT_LOG_DEBUG,
            "logic sq task, model_id=%u, logic_sq_id=%u, stream_id=%d, task_id=%u, task_pos=%u, "
            "task_type=%u, hw_pos=%u, task_sqe_num=%u.",
            Id_(), logicSqId, task->stream->Id_(), task->id, task->pos, task->type, hwPos, GetSendSqeNum(task));

        const rtError_t error = UpdateHostSqeBufferByTask(task);
        ERROR_RETURN(
            error,
            "Refresh logic sq task failed, model_id=%u, logic_sq_id=%u, stream_id=%d, task_id=%u, "
            "retCode=%#x.",
            Id_(), logicSqId, task->stream->Id_(), task->id, static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::RefreshLogicSqTaskSqesAll()
{
    rtError_t error = RefreshLogicSqTaskSqes();
    ERROR_RETURN(
        error, "Refresh logic sq tasks failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));
    auto& subModels = GetAllSubCaptureModels();
    for (CaptureModel* const subModel : subModels) {
        NULL_PTR_RETURN(subModel, RT_ERROR_MODEL_NULL);
        error = subModel->RefreshLogicSqTaskSqes();
        ERROR_RETURN(
            error, "Refresh submodel logic sq tasks failed, model_id=%u, sub_model_id=%u, retCode=%#x.", Id_(),
            subModel->Id_(), static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::UpdateStreamActiveTaskFuncCallMem(void)
{
    rtError_t error = RT_ERROR_NONE;
    const std::unique_lock<std::mutex> lk(streamActiveTaskListMutex_);

    for (auto task : streamActiveTaskList_) {
        if (task == nullptr) {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Task cannot be a NULL pointer, device_id=%u, model_id=%u.", Context_()->Device_()->Id_(),
                Id_());
            return RT_ERROR_TASK_NULL;
        }

        COND_PROC((task->type != TS_TASK_TYPE_STREAM_ACTIVE), return RT_ERROR_TASK_BASE);
        StreamActiveTaskInfo* streamActiveTask = &(task->u.streamactiveTask);
        // 已剥离的旧级联 Active 只保留 TaskInfo，不再刷新 FC。
        if (streamActiveTask->isFlattenedOut) {
            continue;
        }
        // 旧 Active 按 activeStream 解析目标，新 Active 直接使用 activeLogicSqId。
        if (streamActiveTask->activeLogicSqId == UINT32_MAX) {
            COND_PROC((streamActiveTask->activeStream == nullptr), continue;);
            error = GetActiveStreamSqId(task, streamActiveTask->activeStreamSqId);
            COND_PROC(error != RT_ERROR_NONE, break);
        }
        error = ReConstructStreamActiveTaskFc(task);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Failed to reconstruct stream active task, device_id=%u, model_id=%u, retCode=%#x.",
                Context_()->Device_()->Id_(), Id_(), static_cast<uint32_t>(error));
            break;
        }
    }

    return error;
}

// 任务仍归原模型登记，遍历整个模型树刷新 Condition 及其控制任务 FC。
rtError_t CaptureModel::UpdateCondTaskFuncCallMemAll(void)
{
    rtError_t error = RT_ERROR_NONE;

    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* cur : models) {
        const std::lock_guard<std::mutex> lk(cur->condHandleTaskMapLock_);
        for (const auto& entry : cur->condHandleTaskMap_) {
            CondHandle* condHandle = entry.second;
            const int32_t streamId = std::get<0>(entry.first);
            const uint16_t taskId = std::get<1>(entry.first);

            RT_LOG(RT_LOG_DEBUG, "stream_id=%d, task_id=%hu, model_id=%u.", streamId, taskId, cur->Id_());
            if (condHandle == nullptr) {
                RT_LOG(RT_LOG_WARNING, "CondHandle is null, stream_id=%d, task_id=%hu.", streamId, taskId);
                continue;
            }

            TaskInfo* taskInfo = GetTaskInfo(cur->Context_()->Device_(), static_cast<uint32_t>(streamId), taskId);
            if (taskInfo == nullptr) {
                RT_LOG(
                    RT_LOG_WARNING, "TaskInfo not found for cond task, stream_id=%d, task_id=%hu.", streamId, taskId);
                continue;
            }

            error = ReConstructCaptureConditionTaskFc(taskInfo, condHandle);
            if (error != RT_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_ERROR, "Construct capture condition task fc failed, stream_id=%d, task_id=%hu, retCode=%#x.",
                    streamId, taskId, static_cast<uint32_t>(error));
                return error;
            }
            // 控制组末项是 PH，无需重建 FC；其余 GOTO/JumpBack 按保存的引用刷新。
            const auto& conditionInfo = taskInfo->u.captureConditionTask;
            for (uint32_t i = 0U; i + 1U < conditionInfo.controlTaskCount; ++i) {
                TaskInfo* const controlTask =
                    GetCaptureConditionControlTask(cur->Context_()->Device_(), conditionInfo, i);
                COND_RETURN_ERROR(
                    controlTask == nullptr, RT_ERROR_INVALID_VALUE,
                    "capture condition control task is incomplete, stream_id=%d, task_id=%hu, control_task_index=%u, "
                    "control_task_count=%u.",
                    streamId, taskId, i, conditionInfo.controlTaskCount);
                error = ReConstructCaptureConditionControlTaskFc(controlTask);
                COND_RETURN_ERROR(
                    error != RT_ERROR_NONE, error,
                    "reconstruct capture condition control task failed, stream_id=%d, task_id=%u, retCode=%#x.",
                    controlTask->stream->Id_(), controlTask->id, static_cast<uint32_t>(error));
            }
        }
    }

    return error;
}

void CaptureModel::ClearStreamActiveTask(void)
{
    const std::unique_lock<std::mutex> lk(streamActiveTaskListMutex_);
    streamActiveTaskList_.clear();
}

void CaptureModel::ReleaseLogicSqActiveTaskStream(void)
{
    if (logicSqActiveTaskStream_ == nullptr) {
        return;
    }
    {
        const std::unique_lock<std::mutex> lk(streamActiveTaskListMutex_);
        const Stream* const activeTaskStream = logicSqActiveTaskStream_;
        // 专用流释放时会回收其 TaskInfo，先从模型的重建列表中移除悬空引用。
        streamActiveTaskList_.erase(
            std::remove_if(
                streamActiveTaskList_.begin(), streamActiveTaskList_.end(),
                [activeTaskStream](const TaskInfo* const task) {
                    return (task != nullptr) && (task->stream == activeTaskStream);
                }),
            streamActiveTaskList_.end());
    }
    // 专用流由 CaptureModel 单独管理，解除归属后直接释放，不操作 Context 流列表。
    logicSqActiveTaskStream_->SetModel(nullptr);
    (void)Context_()->TearDownStream(logicSqActiveTaskStream_, true);
    logicSqActiveTaskStream_ = nullptr;
}

void CaptureModel::ResetStreamActiveTaskLogicSq(void)
{
    // Update 会重建 LogicSq，旧的目标 LogicSq ID 和物理 SQ ID 均不可继续使用。
    const std::unique_lock<std::mutex> lk(streamActiveTaskListMutex_);
    for (TaskInfo* const task : streamActiveTaskList_) {
        if ((task == nullptr) || (task->type != TS_TASK_TYPE_STREAM_ACTIVE)) {
            continue;
        }
        StreamActiveTaskInfo* const activeInfo = &(task->u.streamactiveTask);
        if (activeInfo->activeStream != nullptr) {
            activeInfo->activeLogicSqId = UINT32_MAX;
            activeInfo->activeStreamSqId = UINT32_MAX;
        }
    }
}

void CaptureModel::CaptureModelExecuteFinish(const uint32_t errCode)
{
    const std::unique_lock<std::mutex> lk(sqBindMutex_);
    if (refCount_ >= 1U) {
        refCount_--;
    }
    // 模型执行出现异常,要释放所有jetty
    if (refCount_ == 0 && errCode != RT_ERROR_NONE) {
        (void)ReleaseAllJetty();
    }
    return;
}

void CaptureModel::ReleaseTaskArgHandle(const uint16_t streamId, const uint16_t taskId)
{
    void* const argHandle = GetAndEraseArgHandle(streamId, taskId);
    if (argHandle != nullptr) {
        (void)Context_()->Device_()->ArgLoader_()->Release(argHandle);
    }
}

rtError_t CaptureModel::Update(void)
{
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0U;
    if (IsCaptureModelRunning()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Checking whether the capture model is updatable", "modelRI",
            RtFmtMsg("ModelRI (model_id=%u) is in running state", Id_()));
        return RT_ERROR_MODEL_UPDATE_FAILED;
    }

    rtError_t error = ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);
    ERROR_RETURN(error, "release sq cq failed, model_id=%d.", Id_());
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subModels = GetAllSubCaptureModels();
    models.insert(models.end(), subModels.begin(), subModels.end());
    LogicSqManage* const mgr = Context_()->Device_()->GetLogicSqManage();
    for (CaptureModel* model : models) {
        // 入口引用随旧 LogicSq 失效；各层 BuildLogicSqs 完成后重新登记。
        model->headLogicSqs_.clear();
        model->ReleaseLogicSqActiveTaskStream();
        model->ResetStreamActiveTaskLogicSq();
        for (Stream* stm : model->StreamList_()) {
            error = stm->ReBuildDriverStreamResource();
            ERROR_RETURN(
                error, "free stream id and realloc stream id failed, stream_id=%d, model_id=%d.", stm->Id_(),
                model->Id_());
            error = stm->UpdateAllPersistentTask();
            ERROR_RETURN(error, "stream update failed, stream_id=%d, model_id=%d.", stm->Id_(), model->Id_());
            stm->ClearPosToHwPos();
            stm->ClearLogicSqId();
        }
    }
    // 子图任务可能位于父模型的 LogicSq，所有源流更新完成后才能释放旧 SQE。
    for (CaptureModel* model : models) {
        for (LogicSq* logicSq : model->logicSqs_) {
            COND_PROC(logicSq == nullptr, continue);
            mgr->FreeLogicSq(logicSq->Id_());
        }
        model->logicSqs_.clear();
        model->SetIsSendSqe(false);
        model->flattenedMainRanges_.clear();
    }

    // GetAllSubCaptureModels 按父到子缓存，反向重建保证父模型平铺时子模型 Range 已准备好。
    for (auto it = subModels.rbegin(); it != subModels.rend(); ++it) {
        CaptureModel* const subModel = *it;
        error = subModel->BuildLogicSqs();
        ERROR_RETURN(error, "rebuild submodel logic sq failed, model_id=%u.", subModel->Id_());
    }
    error = BuildLogicSqs();
    ERROR_RETURN(error, "rebuild logic sq failed, device_id=%u, model_id=%d.", Context_()->Device_()->Id_(), Id_());

    SetIsSendSqe(false);
    updateLayout_ = CaptureUpdateLayout::STATIC;
    error = RefreshLogicSqTaskSqesAll();
    ERROR_RETURN(
        error, "refresh rebuilt logic sq tasks failed, device_id=%u, model_id=%u, retCode=%#x.",
        Context_()->Device_()->Id_(), Id_(), static_cast<uint32_t>(error));

    RT_LOG(
        RT_LOG_INFO, "update finish, model_id=%u, releaseSqNum=%u, releaseNtyNum=%u.", Id_(), releaseSqNum,
        releaseNtyNum);
    return RT_ERROR_NONE;
}

void CaptureModel::SetModelCacheOpInfoSwitch(const uint32_t status) const
{
    RT_LOG(
        RT_LOG_INFO, "Set model cache op info switch status, model_id=%u, status=(%u -> %u).", Id_(),
        cacheOpInfoSwitch_, status);

    if (cacheOpInfoSwitch_ != status) {
        cacheOpInfoSwitch_ = status;
        StreamSqCqManage* const streamSqCqManagePtr = Context_()->Device_()->GetStreamSqCqManage();
        for (const auto& iter : singleOperStmIdAndCaptureStmIdMap_) {
            Stream* stm = nullptr;
            (void)streamSqCqManagePtr->GetStreamById(static_cast<uint32_t>(iter.first), &stm);
            if (stm != nullptr) {
                StreamCapture* const capture = StreamCapture::GetOrCreate(stm);
                if (capture != nullptr) {
                    capture->SetCacheOpInfoSwitch(status);
                }
            }
        }
    }
}
void CaptureModel::ClearShapeInfo(const int32_t streamId, const uint32_t taskId)
{
    const auto& it = shapeInfos_.find(streamId);
    if (it != shapeInfos_.end()) {
        const auto& it2 = it->second.find(taskId);
        if (it2 != it->second.end()) {
            (void)it->second.erase(it2);
        }
    }
}
rtError_t CaptureModel::SetShapeInfo(
    const Stream* const stm, const uint32_t taskId, const void* const infoPtr, const size_t infoSize)
{
    const size_t totalSize = MS_PROF_SHAPE_INFO_SIZE + MS_PROF_SHAPE_HEADER_SIZE + infoSize;
    auto rawMemPtr = std::make_unique<uint8_t[]>(totalSize);
    if (unlikely(rawMemPtr == nullptr)) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, totalSize, "new");
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    MsprofShapeInfo* shapeInfo = RtPtrToPtr<MsprofShapeInfo*, uint8_t*>(rawMemPtr.get());

    MsprofShapeHeader header;
    header.modelId = stm->Model_()->Id_();
    header.deviceId = Context_()->Device_()->Id_();
    header.streamId = stm->Id_();
    header.taskId = taskId;

    MsprofShapeInfo tempShape;
    shapeInfo->magicNumber = tempShape.magicNumber;
    shapeInfo->level = MSPROF_REPORT_RUNTIME_LEVEL;
    shapeInfo->type = RT_PROFILE_TYPE_SHAPE_INFO;
    shapeInfo->threadId = stm->GetCurrentTid();
    shapeInfo->timeStamp = MsprofSysCycleTime();

    uint8_t* headerCursor = shapeInfo->data;
    auto err = memcpy_s(headerCursor, MS_PROF_SHAPE_HEADER_SIZE, &header, MS_PROF_SHAPE_HEADER_SIZE);
    COND_RETURN_ERROR_MSG_INNER(
        err != EOK, RT_ERROR_SEC_HANDLE,
        "Failed to call memcpy_s to copy header, dest=%p, dest_max=%u, src=%p, count=%u, retCode=%d.", headerCursor,
        MS_PROF_SHAPE_HEADER_SIZE, &header, MS_PROF_SHAPE_HEADER_SIZE, err);

    const uint64_t offset = RtPtrToValue(shapeInfo->data) + MS_PROF_SHAPE_HEADER_SIZE;
    err = memcpy_s(RtValueToPtr<void*>(offset), infoSize, infoPtr, infoSize);
    if (err != EOK) {
        std::stringstream ss;
        ss << std::hex << "dest=0x" << RtPtrToValue(RtValueToPtr<void*>(offset)) << ", src=0x" << RtPtrToValue(infoPtr)
           << std::dec << ", destMax=" << infoSize << ", count=" << infoSize << ".";
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1020, "Setting shape information", "memcpy_s", std::to_string(err).c_str(), strerror(err),
            ss.str().c_str());
        return RT_ERROR_SEC_HANDLE;
    }

    shapeInfo->dataLen = static_cast<uint32_t>(MS_PROF_SHAPE_HEADER_SIZE + infoSize);

    shapeInfos_[stm->Id_()][taskId] = std::move(rawMemPtr);
    return RT_ERROR_NONE;
}
void* CaptureModel::GetShapeInfo(const int32_t streamId, const uint32_t taskId, size_t& infoSize) const
{
    void* infoPtr = nullptr;
    infoSize = 0;
    const auto& it = shapeInfos_.find(streamId);
    if (it != shapeInfos_.end()) {
        const auto& it2 = it->second.find(taskId);
        if (it2 != it->second.end()) {
            MsprofShapeInfo* shapeInfo = RtPtrToPtr<MsprofShapeInfo*, uint8_t*>(it2->second.get());
            if (shapeInfo != nullptr) {
                uint8_t* headerCursor = shapeInfo->data;
                infoPtr = RtPtrToPtr<void*, uint8_t*>(headerCursor + MS_PROF_SHAPE_HEADER_SIZE);
                infoSize = static_cast<size_t>(shapeInfo->dataLen - MS_PROF_SHAPE_HEADER_SIZE);
            }
        }
    }

    return infoPtr;
}

void CaptureModel::RestoreJettyForSnapshot()
{
    COND_PROC((!IsSoftwareSqEnable()) || (!Runtime::Instance()->GetConnectUbFlag()), return);
    ClearJettyInfoList();
    SetNeedUpdateUBPi(false);
    SetJettyBindFlag(false);
}

rtError_t CaptureModel::CacheLastTaskOpInfo(const void* const infoPtr, const size_t infoSize, const Stream* const stm)
{
    if (GetModelCacheOpInfoSwitch() == 0U) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "Caching the operator information of the latest task",
            RtFmtMsg(
                "The operator information cache is disabled for the stream (stream_id=%d, model_id=%u). "
                "Call the aclrtSetStreamAttribute API to enable the operator information cache function first",
                stm->Id_(), Id_()));
        return RT_ERROR_MODEL_OP_CACHE_CLOSED;
    }

    const uint32_t lastTaskId = InnerThreadLocalContainer::GetLastTaskId();
    const rtError_t ret = SetShapeInfo(stm, lastTaskId, infoPtr, infoSize);
    ERROR_RETURN(ret, "SetShapeInfo failed, streamId=%d, taskId=%u.", stm->Id_(), lastTaskId);
    return RT_ERROR_NONE;
}
void CaptureModel::ReportShapeInfoForProfiling() const
{
    for (const auto& it1 : shapeInfos_) {
        for (const auto& it2 : it1.second) {
            if (it2.second == nullptr) {
                continue;
            }
            MsprofShapeInfo* shapeInfo = RtPtrToPtr<MsprofShapeInfo*, uint8_t*>(it2.second.get());

            if (shapeInfo->dataLen < MS_PROF_SHAPE_HEADER_SIZE) {
                RT_LOG(
                    RT_LOG_ERROR, "Report capture shape info for profiling failed, data length = %u, header size = %u",
                    shapeInfo->dataLen, MS_PROF_SHAPE_HEADER_SIZE);
                continue;
            }

            MsprofShapeHeader header = {};
            auto err = memcpy_s(&header, MS_PROF_SHAPE_HEADER_SIZE, shapeInfo->data, MS_PROF_SHAPE_HEADER_SIZE);
            if (err != EOK) {
                RT_LOG(RT_LOG_ERROR, "Memcpy shape header failed, retCode=%d.", err);
                continue;
            }
            const uint32_t shapeSize = shapeInfo->dataLen - MS_PROF_SHAPE_HEADER_SIZE;

            const uint32_t totalSize = MS_PROF_SHAPE_INFO_SIZE + shapeInfo->dataLen;
            err = MsprofReportAdditionalInfo(0, shapeInfo, totalSize);
            if (err != MSPROF_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_ERROR,
                    "Report capture shape info for profiling failed, stream_id=%u, task_id=%u, "
                    "model_id=%u, device_id=%u, thread_id=%u, total_len=%u, shape_len=%u, retCode=%#x.",
                    header.streamId, header.taskId, header.modelId, header.deviceId, shapeInfo->threadId,
                    shapeInfo->dataLen, shapeSize, err);
                continue;
            }

            RT_LOG(
                RT_LOG_DEBUG,
                "Report capture shape info for profiling successfully, stream_id=%u, task_id=%u, "
                "model_id=%u, device_id=%u, thread_id=%u, total_len=%u, shape_len=%u.",
                header.streamId, header.taskId, header.modelId, header.deviceId, shapeInfo->threadId,
                shapeInfo->dataLen, shapeSize);
        }
    }
}

void CaptureModel::ReportShapeInfoForProfilingForAllModels()
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subModels = GetAllSubCaptureModels();
    models.insert(models.end(), subModels.begin(), subModels.end());

    for (CaptureModel* curMdl : models) {
        curMdl->ReportShapeInfoForProfiling();
    }

    return;
}

rtError_t CaptureModel::RestoreForSoftwareSqForOneModels(Device* const dev)
{
    RT_LOG(RT_LOG_INFO, "Begin restore capture model, modelId=%u, deviceId=%u.", Id_(), dev->Id_());
    ResetFuncCallMem(dev);
    SetIsSendSqe(false);
    for (auto& stream : StreamList_()) {
        rtError_t error = stream->RestoreForSoftwareSq();
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Restore capture stream failed, streamId=%d, deviceId=%u, retCode=%#x.",
            stream->Id_(), dev->Id_(), error);
        error = stream->UpdateSnapShotSqe();
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Stream UpdateSnapShotSqe failed, streamId=%d, deviceId=%u, retCode=%#x.",
            stream->Id_(), dev->Id_(), error);
    }
    if (logicSqActiveTaskStream_ != nullptr) {
        const rtError_t error = logicSqActiveTaskStream_->RestoreForSoftwareSq();
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "Restore main logic sq active task stream failed, streamId=%d, deviceId=%u, retCode=%#x.",
            logicSqActiveTaskStream_->Id_(), dev->Id_(), static_cast<uint32_t>(error));
    }

    SqAddrMemoryOrder* sqAddrMemoryManage = dev->GetSqAddrMemoryManage();
    LogicSqManage* mgr = dev->GetLogicSqManage();
    for (LogicSq* logicSq : logicSqs_) {
        const uint64_t sqIdMemAddr = logicSq->GetSqIdMemAddr();
        if (sqIdMemAddr != 0UL) {
            const rtError_t error =
                dev->Driver_()->MemSetSync(RtValueToPtr<void*>(sqIdMemAddr), sizeof(uint64_t), 0U, sizeof(uint64_t));
            COND_RETURN_ERROR(
                (error != RT_ERROR_NONE), error,
                "Set logic sq id to invalid value failed, modelId=%u, logicSqId=%u, device_id=%u, retCode=%#x.", Id_(),
                logicSq->Id_(), dev->Id_(), static_cast<uint32_t>(error));
        }
        if (logicSq->GetExecutedTimesSvm() != nullptr) {
            const rtError_t error =
                dev->Driver_()->MemSetSync(logicSq->GetExecutedTimesSvm(), sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error,
                "Set logic sq executed times to invalid value failed, modelId=%u, logicSqId=%u, device_id=%u, "
                "retCode=%#x.",
                Id_(), logicSq->Id_(), dev->Id_(), static_cast<uint32_t>(error));
        }
        logicSq->SetSqRegVirtualAddr(0ULL);
        if (logicSq->GetRtsqId() != UINT16_MAX) {
            mgr->UnbindRtsqFromLogicSq(logicSq->GetRtsqId());
            logicSq->SetRtsqId(UINT16_MAX);
        }
        logicSq->SetCqId(UINT32_MAX);
        if (logicSq->GetDeviceSqeAddr() != nullptr) {
            const rtError_t error = sqAddrMemoryManage->FreeSqAddr(
                RtPtrToPtr<uint64_t*>(logicSq->GetDeviceSqeAddr()), logicSq->GetSqMemOrderType());
            COND_RETURN_ERROR(
                (error != RT_ERROR_NONE), error,
                "Free logic sq device sqe addr failed, modelId=%u, logicSqId=%u, device_id=%u, retCode=%#x.", Id_(),
                logicSq->Id_(), dev->Id_(), static_cast<uint32_t>(error));
            logicSq->SetDeviceSqeAddr(nullptr);
            logicSq->SetSqMemOrderType(UINT32_MAX);
        }
    }

    DELETE_A(sqCqArray_);
    sqCqNum_ = 0U;
    DELETE_A(switchInfo_);
    refCount_ = 0;
    RestoreJettyForSnapshot();
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::RestoreForSoftwareSq(Device* const dev)
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        rtError_t error = curMdl->RestoreForSoftwareSqForOneModels(dev);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Restore capture stream failed, model_Id=%u, ret=%d.", curMdl->Id_(),
            error);
    }

    uint32_t releaseNtyNum = 0;
    (void)ReleaseNotifyId(releaseNtyNum);

    return RT_ERROR_NONE;
}

bool CaptureModel::CheckSubModelsIsEndCapture()
{
    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        if (subModel->GetCaptureModelStatus() != RtCaptureModelStatus::READY) {
            RT_LOG(
                RT_LOG_ERROR, "sub ACL Graph has not ended capture, root model_id=%u, sub model_id=%u.", Id_(),
                subModel->Id_());
            return false;
        }
    }

    return true;
}

rtError_t CaptureModel::StoreCondHandleTaskInfo(const int32_t streamId, const uint16_t taskId, CondHandle* condHandle)
{
    auto key = std::make_tuple(streamId, taskId);
    const std::lock_guard<std::mutex> lk(condHandleTaskMapLock_);

    auto it = condHandleTaskMap_.find(key);
    if (it == condHandleTaskMap_.end()) {
        (void)condHandleTaskMap_.emplace(key, condHandle);
    } else {
        RT_LOG(
            RT_LOG_ERROR, "Repeat store stream_id=%d, task_Id=%u, capture model_id=%u, device_id=%u.", streamId, taskId,
            Id_(), Context_()->Device_()->Id_());
        return RT_ERROR_INVALID_VALUE;
    }

    RT_LOG(RT_LOG_INFO, "Store stream_id=%d task_Id=%u capture model_id=%u.", streamId, taskId, Id_());
    return RT_ERROR_NONE;
}

// ========== 子模型资源管理相关方法实现 ==========

rtError_t CaptureModel::ModelEndGraph()
{
    Stream* origCaptureStream = GetOriginalCaptureStream();
    COND_RETURN_ERROR_MSG_INNER(
        (origCaptureStream == nullptr), RT_ERROR_STREAM_NULL, "Original capture stream is a NULL pointer, model_id=%u.",
        Id_());

    Api* apiObj = Runtime::Instance()->ApiImpl_();
    rtError_t error = RT_ERROR_NONE;
    uint32_t loopCnt = 0U;

    do {
        error = Context_()->CheckStatus();
        ERROR_RETURN(error, "context is aborted, status=%#x.", static_cast<uint32_t>(error));
        loopCnt++;
        error = apiObj->ModelEndGraph(this, origCaptureStream, 0U);
        COND_PROC(
            error == RT_ERROR_DRV_NO_NOTIFY_RESOURCES && loopCnt == 1U,
            RT_LOG(RT_LOG_EVENT, "Begin for trying free Notify, model_id=%u", Id_()));
        COND_PROC(error == RT_ERROR_DRV_NO_NOTIFY_RESOURCES, mmSleep(1U));
        COND_PROC(error == RT_ERROR_DRV_NO_NOTIFY_RESOURCES, Context_()->TryRecycleModelResource(0U, 1U, this));
    } while (error == RT_ERROR_DRV_NO_NOTIFY_RESOURCES && loopCnt < 3000U);

    COND_PROC(loopCnt > 1U, RT_LOG(RT_LOG_EVENT, "End for trying free Notify, model_id=%u", Id_()));
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "capture model end graph failed, device_id=%u, capture model_id=%u, original capture stream_id=%d, "
            "retCode=%#x.",
            Context_()->Device_()->Id_(), Id_(), origCaptureStream->Id_(), static_cast<uint32_t>(error));
        if ((error == RT_ERROR_DRV_NO_NOTIFY_RESOURCES) || (error == RT_ERROR_DRV_NO_RESOURCES)) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1023, "Alloc Notify resource",
                RtFmtMsg(
                    "Insufficient Notify resources for ACL Graph (model_id=%u, device_id=%u). Reduce concurrent graph "
                    "executions, wait for running graphs to complete, or release unused graphs before retrying",
                    Id_(), Context_()->Device_()->Id_()));
        }
        return error;
    }

    if (!this->IsSubCaptureModel()) { // 只有根模型才刷新，其他各层级子模型发给ts的notify
                                      // id均为根模型的id，异常时直接解执行流的endgraph wait
        loadCompleteNotifyId_ = this->GetEndGraphNotify()->GetNotifyId();
    }

    return RT_ERROR_NONE;
}

rtError_t CaptureModel::SendLoadCompleteEndGraph()
{
    if (IsModelLoadComplete()) {
        return RT_ERROR_NONE;
    }

    rtError_t error = ModelEndGraph();
    if (error != RT_ERROR_NONE) {
        return error;
    }

    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        if (!subModel->IsModelLoadComplete()) {
            rtError_t subError = subModel->ModelEndGraph();
            if (subError != RT_ERROR_NONE) {
                return subError;
            }
        }
    }

    return RT_ERROR_NONE;
}

void CaptureModel::RollbackSqCqArray()
{
    if (sqCqNum_ == 0U) {
        return;
    }

    (void)Context_()->Device_()->GetDeviceSqCqManage()->FreeSqCq(sqCqArray_, sqCqNum_, FreePolicy::LAZY);

    DELETE_A(sqCqArray_);
    sqCqNum_ = 0U;
    return;
}

void CaptureModel::RollbackAllSqCq()
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        uint32_t releaseNum = 0U;
        (void)curMdl->ReleaseSqCqInternal(releaseNum);
    }
}

rtError_t CaptureModel::AllocSqCqAndBindInternal()
{
    const uint32_t logicSqNum = static_cast<uint32_t>(GetLogicSqs().size());
    if (logicSqNum == 0U) {
        sqCqNum_ = 0U;
        return RT_ERROR_NONE;
    }

    COND_RETURN_INFO(
        (sqCqArray_ != nullptr) && (sqCqNum_ != 0U), RT_ERROR_NONE, "model_id=%u, sqCqNum_=%u, logic sq num=%u", Id_(),
        sqCqNum_, logicSqNum);

    sqCqArray_ = new (std::nothrow) rtDeviceSqCqInfo_t[logicSqNum];
    COND_RETURN_AND_MSG_OUTER(
        sqCqArray_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013,
        std::to_string(sizeof(rtDeviceSqCqInfo_t) * logicSqNum), "new");

    rtError_t error = AllocSqCqProc(logicSqNum);
    if (error != RT_ERROR_NONE) {
        const uint32_t freeResNum = Context_()->Device_()->GetDeviceSqCqManage()->GetSqCqPoolFreeResNum();
        const uint32_t totalResNum = Context_()->Device_()->GetDeviceSqCqManage()->GetSqCqPoolTotalResNum();
        RT_LOG(
            RT_LOG_ERROR,
            "alloc sq resource failed, model_id=%u, required number=%u, current available number=%u, "
            "pool capacity=%u, retCode=%#x.",
            Id_(), logicSqNum, freeResNum, totalResNum, static_cast<uint32_t>(error));
        if ((error == RT_ERROR_DRV_NO_RESOURCES) || (error == RT_ERROR_DEVICE_SQCQ_POOL_RESOURCE_FULL)) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1023, "Alloc Stream resource",
                RtFmtMsg(
                    "Insufficient SQ/CQ resources for ACL Graph (model_id=%u): required=%u, available=%u, pool "
                    "capacity=%u, maximum=%u. Reduce the number of captured streams or release unused graphs before "
                    "retrying",
                    Id_(), logicSqNum, freeResNum, totalResNum, RT_DEVICE_SQCQ_RES_MAX_NUM));
        }
        DELETE_A(sqCqArray_);
        return error;
    }

    sqCqNum_ = logicSqNum;
    // 走到这里必然是 software-sq（BuildSqCq 入口已过滤），用 AllocAllLogicSqDeviceAddr 替代原 AllocSqAddr
    // 原 AllocSqAddr 为 stream 级别分配 sqAddr_；software-sq 场景 sqe 在 LogicSq 中，改为给 LogicSq 分配 deviceSqeAddr_
    error = AllocAllLogicSqDeviceAddr(Context_()->Device_()->GetDevProperties().expandStreamAdditionalSqeNum);
    ERROR_PROC_RETURN_MSG_INNER(error, RollbackSqCqArray();, "alloc sq addr failed, model_id=%u, retCode=%#x.", Id_(),
                                                           static_cast<uint32_t>(error));

    error = BindSqCqAndSendSqe();
    ERROR_RETURN(error, "bind sq cq failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    SetFirstExecute(true);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::AllocAllSqCq()
{
    rtError_t error = AllocSqCqAndBindInternal();
    if (error != RT_ERROR_NONE) {
        return error;
    }

    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        error = subModel->AllocSqCqAndBindInternal();
        if (error != RT_ERROR_NONE) {
            return error;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::ReleaseSqCqInternal(uint32_t& releaseNum)
{
    if (refCount_ > 0U) {
        refCount_--;
        return RT_ERROR_NONE;
    }

    if ((sqCqNum_ == 0U) || (sqCqArray_ == nullptr)) {
        return RT_ERROR_NONE;
    }

    rtError_t error = UnBindSqCq();
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "unbind sq cq failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));
        return error;
    }

    const FreePolicy policy = IsExecuteException() ? (FreePolicy::FAULT) : (FreePolicy::LAZY);
    error = Context_()->Device_()->GetDeviceSqCqManage()->FreeSqCq(sqCqArray_, sqCqNum_, policy);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "free sq cq failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));
        return error;
    }

    releaseNum += sqCqNum_;
    DELETE_A(sqCqArray_);
    sqCqNum_ = 0U;

    return RT_ERROR_NONE;
}

rtError_t CaptureModel::ReleaseAllSubModelSqCq(uint32_t& releaseNum)
{
    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        rtError_t error = subModel->ReleaseSqCqInternal(releaseNum);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "release all sqcq failed. root model_id=%u, sub model_id=%u, sqCqNum=%u, releaseNum=%u, retCode=%#x.",
            Id_(), subModel->Id_(), subModel->sqCqNum_, releaseNum, static_cast<uint32_t>(error));
    }

    return RT_ERROR_NONE;
}

void CaptureModel::UpdateIsNeedUpdateEndGraphFlagAll()
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        curMdl->isNeedUpdateEndGraph_ = false;
    }

    return;
}

rtError_t CaptureModel::LoadCompleteAll(uint32_t loadCompltetNotifyId)
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        // 主流已拼入父层且没有独立 LogicSq 的子模型不再单独加载。
        if (curMdl->GetLogicSqs().empty()) {
            continue;
        }
        if (!curMdl->IsModelLoadComplete() || curMdl->isNeedUpdateEndGraph_) {
            curMdl->loadCompleteNotifyId_ = loadCompltetNotifyId;
            rtError_t error = curMdl->LoadComplete();
            if (error != RT_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_ERROR, "load complete failed, model_id=%u, retCode=%#x.", curMdl->Id_(),
                    static_cast<uint32_t>(error));
                return error;
            }
        }
    }

    return RT_ERROR_NONE;
}

rtError_t CaptureModel::UpdateNotifyIdAll(Stream* const exeStream)
{
    /* 更新所有图的endgraph notify record sqe */
    rtError_t error = UpdateNotifyIdForAllModels(exeStream);
    ERROR_RETURN(
        error, "Failed to update notify id for each model, model_id=%u, retCode=%#x.", Id_(),
        static_cast<uint32_t>(error));

    // 1:1 布局保留条件算子后的 NotifyWait，平铺布局不生成该 SQE。
    if (!IsSupportDecoupling()) {
        error = UpdateCondTaskNotifyWaitSqe(exeStream);
        ERROR_RETURN_MSG_INNER(
            error, "update cond task notify wait sqe failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::UpdateNotifyIdForAllModels(Stream* const exeStream)
{
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    rtError_t error = RT_ERROR_NONE;
    for (CaptureModel* curMdl : models) {
        // 解耦后的子图其实不下发endgraph，不用更新，标记是false，兼容老2包还是要下发
        if (curMdl->isNeedUpdateEndGraph_) {
            error = curMdl->UpdateNotifyId(exeStream);
            ERROR_RETURN_MSG_INNER(
                error, "capture model update notify failed, model_id=%u, retCode=%#x.", curMdl->Id_(),
                static_cast<uint32_t>(error));
            RT_LOG(
                RT_LOG_DEBUG, "model_id=%u Alloc endgraph notify_id=%u", curMdl->Id_(),
                curMdl->GetEndGraphNotify()->GetNotifyId());
        }
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::UpdateCondTaskNotifyWaitSqe(Stream* const exeStream)
{
    CaptureSession* const captureSession = GetCaptureSession(Context_());
    NULL_PTR_RETURN_MSG(captureSession, RT_ERROR_CONTEXT_BASE);
    std::vector<CaptureModel*> models;
    models.push_back(this);
    auto& subs = GetAllSubCaptureModels();
    models.insert(models.end(), subs.begin(), subs.end());

    for (CaptureModel* curMdl : models) {
        for (const auto& it : curMdl->condHandleTaskMap_) {
            CondHandle* condHandle = it.second;
            const auto& [streamId, taskId] = it.first;
            TaskInfo* taskInfo = curMdl->Context_()->Device_()->GetTaskFactory()->GetTask(streamId, taskId);
            COND_RETURN_ERROR(
                taskInfo == nullptr, RT_ERROR_TASK_NULL, "stream_id=%d, submodel task_id=%u.", streamId, taskId);
            COND_RETURN_ERROR(
                taskInfo->type != TS_TASK_TYPE_CAPTURE_CONDITION, RT_ERROR_INVALID_VALUE,
                "task type is not capture condition, stream_id=%d, task_id=%u.", streamId, taskId);

            taskInfo->u.captureConditionTask.notifyId = condHandle->GetSubModelNotify()->GetNotifyId();
            const rtError_t error = captureSession->UpdateSuModelExeStreamNotifyWaitSqe(taskInfo, exeStream);
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error,
                "update cond task notify wait sqe failed, stream_id=%d, task_id=%u, retCode=%#x.", streamId, taskId,
                static_cast<uint32_t>(error));
        }
    }
    return RT_ERROR_NONE;
}

void CaptureModel::SetRootExeStreamIdAll(uint16_t rootExeStreamId)
{
    SetRootExeStreamId(rootExeStreamId);
    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        subModel->SetRootExeStreamId(rootExeStreamId);
    }
}

rtError_t CaptureModel::UpdateStreamActiveTaskFuncCallMemAll()
{
    rtError_t error = UpdateStreamActiveTaskFuncCallMem();
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "update stream active task failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
        return error;
    }

    auto& allSubModels = GetAllSubCaptureModels();
    for (CaptureModel* subModel : allSubModels) {
        error = subModel->UpdateStreamActiveTaskFuncCallMem();
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "update stream active task failed, model_id=%u, retCode=%#x.", subModel->Id_(),
                static_cast<uint32_t>(error));
            return error;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::EndCaptureAdapterProc()
{
    rtError_t error = PrepareDwqeJetty();
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to prepare DWQE SQEs, retCode=%#x.", static_cast<uint32_t>(error));
    // 先完成外部 Event 源 SQE 的刷新，再参与 Range 收集和复制。
    error = FinalizeExternalRefreshTable();
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to finalize external refresh table, retCode=%#x.",
        static_cast<uint32_t>(error));
    const rtError_t logicSqError = BuildLogicSqs();
    COND_RETURN_ERROR(
        logicSqError != RT_ERROR_NONE, logicSqError, "Failed to build logic sqs, retCode=%#x.",
        static_cast<uint32_t>(logicSqError));

    return RT_ERROR_NONE;
}

// 在 Condition 处插入子模型主流 Range 和控制任务，剥离源流旧级联 Active。
rtError_t CaptureModel::BuildFlattenedStreamRanges(Stream* const headStream, std::vector<StreamRange>& ranges)
{
    NULL_PTR_RETURN(headStream, RT_ERROR_STREAM_NULL);
    ranges.clear();
    // 每段只遍历已登记的条件 taskId；nextPos 是源流下一段 Range 的 SQE 起点。
    Stream* currentStream = headStream;
    uint32_t nextPos = 0U;
    while (currentStream != nullptr) {
        Stream* const sourceStream = currentStream;
        const StreamCapture* const captureInfo = StreamCapture::Get(sourceStream);
        Stream* const childStream = (captureInfo == nullptr) ? nullptr : captureInfo->GetChildCaptureStream();
        const uint32_t streamSqeNum = GetStreamSqeNumForFlattening(sourceStream, childStream);
        for (const uint16_t taskId : sourceStream->GetConditionTaskIds()) {
            TaskInfo* const conditionTask =
                Context_()->Device_()->GetTaskFactory()->GetTask(sourceStream->Id_(), taskId);
            NULL_PTR_RETURN(conditionTask, RT_ERROR_TASK_NULL);
            COND_RETURN_ERROR(
                (conditionTask->pos < nextPos) || (conditionTask->pos >= streamSqeNum), RT_ERROR_INVALID_VALUE,
                "invalid indexed condition position, model_id=%u, stream_id=%d, task_id=%u, pos=%u, next_pos=%u, "
                "stream_sqe_num=%u.",
                Id_(), sourceStream->Id_(), taskId, conditionTask->pos, nextPos, streamSqeNum);

            // 普通前缀与单 SQE Condition 合为一段。
            ranges.push_back({static_cast<uint32_t>(sourceStream->Id_()), nextPos, conditionTask->pos + 1U - nextPos});

            CaptureConditionTaskInfo* const conditionInfo = &(conditionTask->u.captureConditionTask);
            CondHandle* const condHandle = conditionInfo->condHandle;
            NULL_PTR_RETURN(condHandle, RT_ERROR_INVALID_VALUE);
            const rtCondTaskType_t condType = condHandle->GetCondType();
            const std::vector<Model*>& subModels = condHandle->GetSubCaptureModels();
            // IF-ELSE/SWITCH：每个分支为 [子模型主流][GOTO]。
            if (((condType == RT_COND_TASK_TYPE_IF) && (subModels.size() > 1U)) ||
                (condType == RT_COND_TASK_TYPE_SWITCH)) {
                for (uint32_t branchIndex = 0U; branchIndex < subModels.size(); ++branchIndex) {
                    TaskInfo* const gotoTask =
                        GetCaptureConditionControlTask(Context_()->Device_(), *conditionInfo, branchIndex);
                    NULL_PTR_RETURN(gotoTask, RT_ERROR_TASK_NULL);
                    const rtError_t error = AppendConditionBranchRanges(
                        Context_()->Device_(), subModels[branchIndex], gotoTask,
                        conditionInfo->branchTargets[branchIndex], ranges);
                    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
                    ranges.push_back(
                        {static_cast<uint32_t>(gotoTask->stream->Id_()), gotoTask->pos, GetSendSqeNum(gotoTask)});
                }
            } else {
                // 单分支 IF/WHILE：空主流分别以 PH/JumpBack 为入口。
                TaskInfo* const firstControlTask =
                    GetCaptureConditionControlTask(Context_()->Device_(), *conditionInfo, 0U);
                NULL_PTR_RETURN(firstControlTask, RT_ERROR_TASK_NULL);
                const rtError_t error = AppendConditionBranchRanges(
                    Context_()->Device_(), subModels[0], firstControlTask, conditionInfo->branchTargets[0], ranges);
                COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
                if (condType == RT_COND_TASK_TYPE_WHILE) {
                    ranges.push_back(
                        {static_cast<uint32_t>(firstControlTask->stream->Id_()), firstControlTask->pos,
                         GetSendSqeNum(firstControlTask)});
                }
            }
            // 公共 PH 放在所有分支之后。
            TaskInfo* const phTask = GetCaptureConditionControlTask(
                Context_()->Device_(), *conditionInfo, conditionInfo->controlTaskCount - 1U);
            NULL_PTR_RETURN(phTask, RT_ERROR_TASK_NULL);
            ranges.push_back({static_cast<uint32_t>(phTask->stream->Id_()), phTask->pos, GetSendSqeNum(phTask)});
            conditionInfo->defaultTarget = {static_cast<uint32_t>(phTask->stream->Id_()), phTask->id};
            // 从 PH 后继续；控制任务组跨段时切换到 PH 所属源流。
            currentStream = phTask->stream;
            nextPos = phTask->pos + GetSendSqeNum(phTask);
        }
        if (currentStream != sourceStream) {
            continue;
        }
        // 补齐当前源流的剩余区间，再处理旧级联后继。
        COND_RETURN_ERROR(
            nextPos > streamSqeNum, RT_ERROR_INVALID_VALUE,
            "flatten condition end exceeds stream sqe count, model_id=%u, stream_id=%d, next_pos=%u, "
            "stream_sqe_num=%u.",
            Id_(), sourceStream->Id_(), nextPos, streamSqeNum);
        if (nextPos < streamSqeNum) {
            ranges.push_back({static_cast<uint32_t>(sourceStream->Id_()), nextPos, streamSqeNum - nextPos});
        }
        currentStream = childStream;
        nextPos = 0U;
    }
    return RT_ERROR_NONE;
}

// 专用 Stream 管理 Active 的任务身份，SQE 直接写入 currentLogicSq[hwPos]。
rtError_t CaptureModel::CreateLogicSqActiveTask(
    LogicSq* const currentLogicSq, const LogicSq* const nextLogicSq, const uint32_t hwPos)
{
    NULL_PTR_RETURN(currentLogicSq, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(nextLogicSq, RT_ERROR_INVALID_VALUE);
    Device* const dev = Context_()->Device_();
    // 按需创建专用 Bind Stream，不登记为模型入口，也不单独构建 LogicSq。
    // 由 CaptureModel 恢复和释放，不加入 Context 流列表。
    if (logicSqActiveTaskStream_ == nullptr) {
        Stream* stream = StreamFactory::CreateStream(dev, 0U, RT_STREAM_PERSISTENT);
        COND_RETURN_AND_MSG_OUTER(stream == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(Stream), "new");
        stream->SetContext(Context_());
        stream->SetSoftWareSqEnable();
        const rtError_t error = stream->SetupWithoutBindSq();
        ERROR_PROC_RETURN_MSG_INNER(error, DeleteStream(stream);
                                    , "create main logic sq active task stream failed, model_id=%u, retCode=%d.", Id_(),
                                    error);
        logicSqActiveTaskStream_ = stream;
        logicSqActiveTaskStream_->SetModel(this);
        logicSqActiveTaskStream_->SetBindFlag(true);
        Context_()->RemoveStream(logicSqActiveTaskStream_);
    }

    rtError_t error = RT_ERROR_NONE;
    TaskInfo* activeTask = dev->GetTaskFactory()->Alloc(logicSqActiveTaskStream_, TS_TASK_TYPE_STREAM_ACTIVE, error);
    NULL_PTR_RETURN_MSG(activeTask, error);
    std::function<void()> const errRecycle = [dev, &activeTask]() { (void)dev->GetTaskFactory()->Recycle(activeTask); };
    ScopeGuard taskErrRecycle(errRecycle);
    Runtime::Instance()->AllocTaskSn(activeTask, activeTask->taskSn);
    error = StreamActiveTaskInitForLogicSq(activeTask, nextLogicSq->Id_());
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    dev->GetTaskFactory()->SetSerialId(logicSqActiveTaskStream_, activeTask);
    error = logicSqActiveTaskStream_->StarsAddTaskToStream(activeTask, 1U);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    uint8_t* const sqeAddr = RtPtrToPtr<uint8_t*>(currentLogicSq->GetHostSqeAddr()) + hwPos * SQE_SIZE_UNIT;
    TaskSqeInfo sqeInfo = {};
    ToConstructSqe(activeTask, sqeAddr, sqeInfo);
    currentLogicSq->SetHwPosMapping(hwPos, static_cast<uint32_t>(logicSqActiveTaskStream_->Id_()), activeTask->pos);
    logicSqActiveTaskStream_->SetPosToHwPos(activeTask->pos, currentLogicSq->Id_(), hwPos);
    logicSqActiveTaskStream_->InsertLogicSqId(currentLogicSq->Id_());
    RT_LOG(
        RT_LOG_DEBUG,
        "fill hwpos mapping, device_id=%u, stream_id=%d, taskId=%u, pos=%u, hwPos=%u, logicSqId=%u, SqeNum=1, "
        "streamPosStart + i=%u, next_logic_sq_id=%u.",
        dev->Id_(), logicSqActiveTaskStream_->Id_(), static_cast<uint32_t>(activeTask->id), activeTask->pos, hwPos,
        currentLogicSq->Id_(), activeTask->pos, nextLogicSq->Id_());
    // 物理 SQ 分配后按 activeLogicSqId 刷新 FC。
    (void)MarkStreamActiveTask(activeTask);
    taskErrRecycle.ReleaseGuard();
    return RT_ERROR_NONE;
}

// 子模型主流供父层拼接时，stripCascadeActive 为 true，剥离尾部旧级联 Active。
void CaptureModel::CollectSourceStreamRanges(
    Stream* const headStream, std::vector<StreamRange>& ranges, const bool stripCascadeActive) const
{
    ranges.clear();
    Stream* stream = headStream;
    while (stream != nullptr) {
        const StreamCapture* const captureInfo = StreamCapture::Get(stream);
        Stream* const childStream = (captureInfo == nullptr) ? nullptr : captureInfo->GetChildCaptureStream();
        const uint32_t sqeNum = stripCascadeActive ? GetStreamSqeNumForFlattening(stream, childStream) :
                                                     stream->GetDelayRecycleTaskSqeNum();
        if (sqeNum != 0U) {
            ranges.push_back({static_cast<uint32_t>(stream->Id_()), 0U, sqeNum});
        }
        stream = childStream;
    }
}

rtError_t CaptureModel::BuildLogicSqs()
{
    flattenedMainRanges_.clear();
    ClearLogicSqSqeRefreshTasks();
    COND_PROC(!IsSoftwareSqEnable(), return RT_ERROR_NONE);
    Device* const dev = Context_()->Device_();
    const size_t logicSqCount = logicSqs_.size();
    const size_t headCount = headLogicSqs_.size();
    ScopeGuard rollback([&]() {
        headLogicSqs_.resize(headCount);
        while (logicSqs_.size() > logicSqCount) {
            dev->GetLogicSqManage()->FreeLogicSq(logicSqs_.back()->Id_());
            logicSqs_.pop_back();
        }
        ReleaseLogicSqActiveTaskStream();
        ClearLogicSqSqeRefreshTasks();
        flattenedMainRanges_.clear();
    });
    // 支持 SQ 解耦时按条件节点平铺，否则按源流与 LogicSq 的 1:1 布局构建。
    const rtError_t error = IsSupportDecoupling() ? BuildFlattenedCaptureLogicSqs() : BuildOneToOneCaptureLogicSqs();
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    rollback.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::BuildOneToOneCaptureLogicSqs()
{
    Device* const dev = Context_()->Device_();
    for (Stream* const headStream : GetHeadStreamList_()) {
        const StreamCapture* const captureInfo = StreamCapture::Get(headStream);
        std::vector<StreamRange> localRanges;
        auto& ranges =
            (captureInfo != nullptr && captureInfo->IsOrigCaptureStream()) ? flattenedMainRanges_ : localRanges;
        CollectSourceStreamRanges(headStream, ranges, false);
        const rtError_t error = BuildOneLogicSq(ranges, this, dev, false);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "build one-to-one logic sq failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

/*
 * 按捕获头流检查整条级联链。平铺时在每个 Condition 后拼入分支子模型的主流区间和控制任务。
 *
 * | 流类型     | 条件节点 | 区间顺序 | 旧级联 Active | LogicSq 构建   |
 * | ---------- | -------- | -------- | ------------- | -------------- |
 * | 子模型主流 | 有       | 平铺     | 剥离          | 交给父模型拼接 |
 * | 子模型主流 | 无       | 源流顺序 | 剥离          | 交给父模型拼接 |
 * | 其他流     | 有       | 平铺     | 剥离          | 所属模型平铺   |
 * | 其他流     | 无       | 源流顺序 | 保留          | 所属模型 1:1   |
 *
 * 其他流包括根模型主流和各模型的非主流。子模型主流的区间保存在 flattenedMainRanges_，供父模型拼接。
 */
rtError_t CaptureModel::BuildFlattenedCaptureLogicSqs()
{
    Device* const dev = Context_()->Device_();
    for (Stream* const headStream : GetHeadStreamList_()) {
        const StreamCapture* const captureInfo = StreamCapture::Get(headStream);
        const bool isOrigStream = (captureInfo != nullptr) && captureInfo->IsOrigCaptureStream();
        const bool hasCondition = StreamCapture::HasConditionNode(headStream);
        // 主流区间保存在 flattenedMainRanges_，其他流使用本轮的局部区间。
        std::vector<StreamRange> localRanges;
        auto& ranges = isOrigStream ? flattenedMainRanges_ : localRanges;
        if (hasCondition) {
            const rtError_t error = BuildFlattenedStreamRanges(headStream, ranges);
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error, "flatten stream failed, model_id=%u, stream_id=%d, retCode=%#x.", Id_(),
                headStream->Id_(), static_cast<uint32_t>(error));
        } else {
            CollectSourceStreamRanges(headStream, ranges, isOrigStream && IsSubCaptureModel());
        }
        COND_PROC(isOrigStream && IsSubCaptureModel(), continue);
        const rtError_t error = BuildOneLogicSq(ranges, this, dev, hasCondition);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "build logic sq failed, model_id=%u, is_flattened=%d, retCode=%#x.", Id_(),
            hasCondition, static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::AllocAllLogicSqDeviceAddr(const uint32_t additionalSqeNum)
{
    for (LogicSq* sq : logicSqs_) {
        if (sq == nullptr) {
            continue;
        }
        const rtError_t ret = sq->AllocDeviceSqeAddr(additionalSqeNum);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Alloc logic sq device sqe addr failed, device_id=%u, logic_sq_id=%u, retCode=%#x.",
                Context_()->Device_()->Id_(), sq->Id_(), static_cast<uint32_t>(ret));
            return ret;
        }
    }

    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
