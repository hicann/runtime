/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "kernel_utils.hpp"
#include "capture_model_utils.hpp"
#include "capture_session.hpp"
#include "stream_capture.hpp"
#include "capture_model_enum_desc.hpp"
#include "enum_desc.hpp"
#include "inner_thread_local.hpp"
#include "raw_device.hpp"
#include "context.hpp"
#include <sstream>
#include "notify.hpp"
#include "capture_model.hpp"
#include "common_task.h"
#include "event_task.h"
#include "memory_task.h"
#include "memcpy_c.hpp"
#include "task.hpp"
#include "stream_sqcq_manage.hpp"
#include "drv/driver.hpp"

namespace cce {
namespace runtime {

// 返回当前源流段参与平铺的 SQE 数量。
// 若尾部是连接 childStream 的级联 Active，将其标记为 isFlattenedOut 并从计数中排除。
uint32_t GetStreamSqeNumForFlattening(Stream* const stream, const Stream* const childStream)
{
    const uint32_t tail = stream->GetDelayRecycleTaskSqeNum();
    if ((childStream == nullptr) || (tail == 0U)) {
        return tail;
    }
    TaskInfo* const lastTask = GetTaskByPos(stream, tail - 1U);
    if ((lastTask != nullptr) && (lastTask->type == TS_TASK_TYPE_STREAM_ACTIVE) &&
        (lastTask->u.streamactiveTask.activeStream == childStream) &&
        (lastTask->pos + GetSendSqeNum(lastTask) == tail)) {
        lastTask->u.streamactiveTask.isFlattenedOut = true;
        RT_LOG(
            RT_LOG_INFO,
            "Exclude cascade StreamActive from flattened SQEs, device_id=%u, stream_id=%d, "
            "task_id=%hu, task_pos=%u, child_stream_id=%d.",
            stream->Device_()->Id_(), stream->Id_(), lastTask->id, lastTask->pos, childStream->Id_());
        return lastTask->pos;
    }
    // 其他业务 Active 保留。
    return tail;
}

// 插入子模型主流并记录分支入口。
rtError_t AppendConditionBranchRanges(
    const Device* const dev, const Model* const model, const TaskInfo* const emptyBranchEntry,
    CaptureTaskRef& branchTaskRef, std::vector<StreamRange>& ranges)
{
    const CaptureModel* const subModel = dynamic_cast<const CaptureModel*>(model);
    NULL_PTR_RETURN(subModel, RT_ERROR_MODEL_NULL);
    const auto& childRanges = subModel->GetFlattenedMainRanges();
    // emptyBranchEntry 是子模型主流为空时直接跳到的控制任务，由调用方传入 GOTO、JumpBack 或 PH。
    const TaskInfo* branchEntry = emptyBranchEntry;
    if (!childRanges.empty()) {
        const auto& firstRange = childRanges.front();
        Stream* stream = nullptr;
        (void)dev->GetStreamSqCqManage()->GetStreamById(firstRange.streamId, &stream);
        branchEntry = GetTaskByPos(stream, firstRange.beginPos);
    }
    NULL_PTR_RETURN(branchEntry, RT_ERROR_TASK_NULL);
    branchTaskRef = {static_cast<uint32_t>(branchEntry->stream->Id_()), branchEntry->id};
    ranges.insert(ranges.end(), childRanges.begin(), childRanges.end());
    RT_LOG(
        RT_LOG_DEBUG,
        "Append condition branch ranges, sub_model_id=%u, entry_stream_id=%u, entry_task_id=%u, "
        "range_count=%zu.",
        subModel->Id_(), branchTaskRef.streamId, branchTaskRef.taskId, childRanges.size());
    for (const StreamRange& range : childRanges) {
        RT_LOG(
            RT_LOG_DEBUG, "Append condition branch range, sub_model_id=%u, stream_id=%u, begin_pos=%u, sqe_num=%u.",
            subModel->Id_(), range.streamId, range.beginPos, range.num);
    }
    return RT_ERROR_NONE;
}

void TaskClearForUpdate(TaskInfo* taskInfo)
{
    if (taskInfo->type >= TS_TASK_TYPE_RESERVED) {
        return;
    }
    Stream* const stream = taskInfo->stream;
    const uint16_t taskId = taskInfo->id;

    if (Runtime::Instance()->GetNpuCollectFlag()) {
        stream->DelTaskTag(taskId);
    }
    if (g_taskUnInitFunc[taskInfo->type] != nullptr) {
        g_taskUnInitFunc[taskInfo->type](taskInfo);
    }
}

rtError_t AppendTaskUpdateCopy(
    const TaskInfo* const taskInfo, void* const hostSqeAddr, std::vector<void*>& dsts, std::vector<void*>& srcs,
    std::vector<size_t>& sizes)
{
    void* const deviceSqe = taskInfo->stream->GetDeviceSqeAddrByPos(taskInfo->pos);
    NULL_PTR_RETURN_MSG(deviceSqe, RT_ERROR_INVALID_VALUE);
    dsts.push_back(deviceSqe);
    srcs.push_back(hostSqeAddr);
    sizes.push_back(static_cast<size_t>(GetTaskSqeBytes(taskInfo->sqeNum)));
    return RT_ERROR_NONE;
}

rtError_t EnqueueTaskUpdate(TaskInfo* const taskInfo, const TaskUpdateItem& updateItem)
{
    NULL_PTR_RETURN_MSG(taskInfo->updateInfo, RT_ERROR_INVALID_VALUE);
    const std::lock_guard<std::mutex> queueLock(taskInfo->updateInfo->updateMutex);
    taskInfo->updateInfo->updateQueue.push(updateItem);
    // Parameter updates publish new normal SQEs; state-only updates retain the existing cache.
    if (updateItem.hasParams && (updateItem.hostSqeBuffer != nullptr)) {
        taskInfo->updateInfo->latestValidSqe = updateItem.hostSqeBuffer;
    }
    return RT_ERROR_NONE;
}

void TaskUpdateItemPostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem)
{
    if (updateItem.enabledUpdate != TaskEnabledUpdate::NONE) {
        const bool enabled = updateItem.enabledUpdate == TaskEnabledUpdate::ENABLE;
        RT_LOG(
            RT_LOG_INFO,
            "Capture task state update, stream_id=%d, task_id=%hu, launch_no=%u, enabled=%u, "
            "replaced_with_nop=%u.",
            taskInfo->stream->Id_(), taskInfo->id, updateItem.launchNo, static_cast<uint32_t>(enabled),
            static_cast<uint32_t>(!enabled));
    }
    // State-only items carry no union payload.
    if (!updateItem.hasParams) {
        return;
    }
    switch (taskInfo->type) {
        case TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL:
            if (updateItem.u.eventRecordInfo.event != nullptr) {
                taskInfo->u.writeValTask.event = updateItem.u.eventRecordInfo.event;
            }
            break;
        case TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL:
            if (updateItem.u.eventWaitInfo.event != nullptr) {
                taskInfo->u.memWaitValueTask.event = updateItem.u.eventWaitInfo.event;
            }
            break;
        case TS_TASK_TYPE_HOSTFUNC_CALLBACK:
            taskInfo->u.callbackLaunchTask.callBackFunc = updateItem.u.hostInfo.params.fn;
            taskInfo->u.callbackLaunchTask.fnData = updateItem.u.hostInfo.params.userData;
            break;
        case TS_TASK_TYPE_MEMSET:
            MemsetTaskUpdatePostProc(taskInfo, updateItem);
            break;
        case TS_TASK_TYPE_MEMCPY:
            MemcpyTaskUpdatePostProc(taskInfo, updateItem);
            break;
        case TS_TASK_TYPE_KERNEL_AICORE:
        case TS_TASK_TYPE_KERNEL_AIVEC:
            KernelTaskUpdatePostProc(taskInfo, updateItem);
            break;
        default:
            break;
    }
}

void PopCompletedUpdateItems(TaskInfo* const taskInfo, const uint32_t launchNo)
{
    if ((taskInfo == nullptr) || (taskInfo->updateInfo == nullptr)) {
        return;
    }

    TaskUpdateInfo* const taskUpdate = taskInfo->updateInfo;
    const std::lock_guard<std::mutex> taskUpdateLock(taskUpdate->updateMutex);
    std::queue<TaskUpdateItem>& updateQueue = taskUpdate->updateQueue;
    while (!updateQueue.empty()) {
        TaskUpdateItem& item = updateQueue.front();
        if (item.launchNo > launchNo) {
            break;
        }
        TaskUpdateItemPostProc(taskInfo, item);
        updateQueue.pop();
    }
}

void PopCompletedTaskGroupUpdateItems(TaskInfo* const taskInfo, const uint32_t launchNo)
{
    if (taskInfo == nullptr) {
        return;
    }
    for (TaskInfo* const member : GetTaskEnabledUpdateGroup(taskInfo)) {
        PopCompletedUpdateItems(member, launchNo);
    }
}

void PopTaskUpdateItemsOnCqe(TaskInfo* const taskInfo)
{
    Model* const model = taskInfo->stream->Model_();
    if ((model == nullptr) || (taskInfo->updateInfo == nullptr) || (model->GetExecutedTimesSvm() == nullptr)) {
        return;
    }

    uint64_t executedTimes = 0ULL;
    const rtError_t error = taskInfo->stream->Device_()->Driver_()->MemCopySync(
        &executedTimes, sizeof(executedTimes), model->GetExecutedTimesSvm(), sizeof(executedTimes),
        RT_MEMCPY_DEVICE_TO_HOST);
    COND_RETURN_VOID(
        error != RT_ERROR_NONE, "Read model executed times failed, model_id=%u, retCode=%#x.", model->Id_(),
        static_cast<uint32_t>(error));
    PopCompletedUpdateItems(taskInfo, static_cast<uint32_t>(executedTimes + 1ULL));
}

static void CommitPreparedExternalRecordToEvent(const EventResource& record)
{
    if ((record.event == nullptr) || (record.eventAddr == 0U) || (record.eventId == INVALID_EVENT_ID)) {
        RT_LOG(
            RT_LOG_ERROR, "Invalid event record resource, event addr=%lu, event id=%d.", record.eventAddr,
            record.eventId);
        return;
    }
    record.event->PublishSoftwareRecordResource(
        RtValueToPtr<void*>(record.eventAddr), record.eventId, record.streamId, record.taskId, record.expectCqeNo);
}

constexpr uint32_t HARD_EVENT_RESVERD_MAX = 8U * 1024U;

bool NeedReBuildSqe(const TaskInfo* const task)
{
    const tsTaskType_t type = task->type;
    // wait类function-call SQE会固化stream SQ位置，切到目标下发流时需要重建。
    // external record只在launch时刷新record entry地址，capture阶段保存的SQE字节可复用。
    if ((type == TS_TASK_TYPE_MEM_WAIT_VALUE) || (type == TS_TASK_TYPE_CAPTURE_WAIT) ||
        (type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL) || (type == TS_TASK_TYPE_IPC_WAIT) ||
        (type == TS_TASK_TYPE_CAPTURE_CONDITION)) {
        return true;
    }
    // 旧级联 Active 已被平铺剥离，更新时需重建源 SQE，后续重新布局时再剥离。
    if ((type == TS_TASK_TYPE_STREAM_ACTIVE) && task->u.streamactiveTask.isFlattenedOut) {
        return true;
    }
    return false;
}

bool NeedRefreshLogicSqWaitSqe(const TaskInfo* const task)
{
    if (task == nullptr) {
        return false;
    }
    const tsTaskType_t type = task->type;
    return (type == TS_TASK_TYPE_MEM_WAIT_VALUE) || (type == TS_TASK_TYPE_CAPTURE_WAIT) ||
           (type == TS_TASK_TYPE_IPC_WAIT);
}

bool IsUseHardwareEvent(Device* const dev)
{
    const Runtime* const rt = Runtime::Instance();
    const rtChipType_t chipType = rt->GetChipType();
    uint32_t eventCount = 0U;

    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_VALUE_WAIT)) {
        return true;
    }

    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_DEVICE_GET_RESOURCE_NUM_DYNAMIC)) {
        return false;
    }

    (void)dev->Driver_()->GetAvailEventNum(dev->Id_(), dev->DevGetTsId(), &eventCount);
    if (eventCount > HARD_EVENT_RESVERD_MAX) {
        return true;
    }

    return false;
}

rtError_t BindSqPrepare(const uint32_t sqId, Device* const dev)
{
    const uint32_t deviceId = dev->Id_();
    const uint32_t tsId = dev->DevGetTsId();
    Driver* const driver = dev->Driver_();
    rtError_t error = driver->DisableSq(deviceId, tsId, sqId);
    ERROR_RETURN(
        error, "Disable sq failed, device_id=%u, sq_id=%u, retCode=%#x.", deviceId, sqId, static_cast<uint32_t>(error));

    return RT_ERROR_NONE;
}

rtError_t CheckCaptureStreamThreadIsMatch(const Stream* const stm)
{
    const StreamCapture* const capture = StreamCapture::Get(stm);
    const rtStreamCaptureMode streamCaptureMode =
        (capture == nullptr) ? RT_STREAM_CAPTURE_MODE_MAX : capture->GetCaptureMode();
    const uint32_t threadId = (capture == nullptr) ? UINT32_MAX : capture->GetBeginCaptureThreadId();
    if (threadId == runtime::GetCurrentTid()) {
        return RT_ERROR_NONE;
    }
    COND_RETURN_AND_MSG_OUTER(
        streamCaptureMode != RT_STREAM_CAPTURE_MODE_RELAXED, RT_ERROR_STREAM_CAPTURE_WRONG_THREAD, ErrorCode::EE1016,
        "Stream end capture",
        RtFmtMsg(
            "Cross-thread stream end capture is not supported in %s mode (stream_id=%d, beginThreadId=%u, "
            "currentThreadId=%u). Call aclmdlRICaptureEnd in the same thread as aclmdlRICaptureBegin, "
            "or call aclmdlRICaptureBegin with the RELAXED(2) mode",
            StreamCaptureModeToString(streamCaptureMode).c_str(), stm->Id_(), threadId, runtime::GetCurrentTid()));
    return RT_ERROR_NONE;
}

bool IsEventCapturing(const Event* const evt, const Stream* const stm)
{
    if (evt->GetEventFlag() == RT_EVENT_EXTERNAL) {
        return false;
    }
    CaptureModel* mdl = nullptr;
    const Event* captureEvt = evt->GetCaptureEvent();
    if (captureEvt != nullptr) {
        const Stream* captureEvtStm = captureEvt->GetCaptureStream();
        if (captureEvtStm != nullptr) {
            mdl = dynamic_cast<CaptureModel*>(captureEvtStm->Model_());
            if ((mdl != nullptr) && (mdl->IsCapturing())) {
                return true;
            }
        }
    }
    const Stream* captureStm = stm->GetCaptureStream();
    if (captureStm != nullptr) {
        mdl = dynamic_cast<CaptureModel*>(captureStm->Model_());
        if ((mdl != nullptr) && (mdl->IsCapturing())) {
            return true;
        }
    }
    return false;
}
bool IsCrossCaptureModel(const Event* const evt, const Stream* const stm)
{
    CaptureModel* evtMdl = nullptr;
    const Stream* const captureStm = evt->GetCaptureStream();
    if (captureStm != nullptr) {
        evtMdl = dynamic_cast<CaptureModel*>(captureStm->Model_());
    }
    CaptureModel* stmMdl = dynamic_cast<CaptureModel*>(stm->Model_());
    // stmMdl and evtMdl must not be nullptr at this time.
    return (stmMdl != evtMdl);
}

static CaptureModel* GetCaptureModelFromEvent(const Event* const evt)
{
    const Event* const captureEvt = evt->GetCaptureEvent();
    if (captureEvt == nullptr) {
        return nullptr;
    }
    const Stream* const captureStm = captureEvt->GetCaptureStream();
    return (captureStm == nullptr) ? nullptr : dynamic_cast<CaptureModel*>(captureStm->Model_());
}

void DetachCaptureEvent(Event* const evt)
{
    if (evt == nullptr) {
        return;
    }
    CaptureModel* const captureMdl = GetCaptureModelFromEvent(evt);
    if (captureMdl != nullptr) {
        captureMdl->DeleteSingleOperEvent(evt);
    }
    evt->SetCaptureEvent(nullptr);
}

void TerminateCapture(const Event* const evt, const Stream* const stm)
{
    CaptureModel* stmMdl = nullptr;
    const Stream* captureStm = stm->GetCaptureStream();
    if (captureStm != nullptr) {
        stmMdl = dynamic_cast<CaptureModel*>(captureStm->Model_());
    }
    CaptureModel* evtMdl = GetCaptureModelFromEvent(evt);
    if (evtMdl != nullptr) {
        evtMdl->TerminateCapture();
    }
    if ((stmMdl != nullptr) && (stmMdl != evtMdl)) {
        stmMdl->TerminateCapture();
    }
}
rtError_t GetCaptureStream(Context* const ctx, Stream* const stm, const Event* const evt, Stream** const captureStm)
{
    Stream* curStm = stm->GetCaptureStream();
    if (curStm != nullptr) {
        *captureStm = curStm;
        RT_LOG(RT_LOG_INFO, "Capture stream has been created, stream_id=[%d->%d].", stm->Id_(), curStm->Id_());
        return RT_ERROR_NONE;
    }

    Event* captureEvt = evt->GetCaptureEvent();
    COND_RETURN_ERROR_MSG_INNER(
        (captureEvt == nullptr), RT_ERROR_EVENT_NULL, "Capture event is invalid, stream_id=%d, event_id=%d.",
        stm->Id_(), evt->EventId_());

    Stream* evtCaptureStm = captureEvt->GetCaptureStream();
    COND_RETURN_ERROR_MSG_INNER(
        evtCaptureStm == nullptr, RT_ERROR_MODEL_NULL,
        "Event capture stream is invalid, stream_id=%d, event_id=[%d->%d].", stm->Id_(), evt->EventId_(),
        captureEvt->EventId_());

    CaptureModel* captureMdl = dynamic_cast<CaptureModel*>(evtCaptureStm->Model_());
    COND_RETURN_ERROR_MSG_INNER(
        captureMdl == nullptr, RT_ERROR_MODEL_NULL, "Capture model is invalid, stream_id=%d, event_id=[%d->%d].",
        stm->Id_(), evt->EventId_(), captureEvt->EventId_());

    CaptureSession* const captureSession = GetCaptureSession(ctx);
    NULL_PTR_RETURN_MSG(captureSession, RT_ERROR_CONTEXT_BASE);
    const rtError_t error = captureSession->StreamAddToCaptureModelProc(stm, captureMdl);
    ERROR_RETURN_MSG_INNER(
        error, "New capture stream failed, stream_id=%d, event_id=[%d->%d], retCode=%#x.", stm->Id_(), evt->EventId_(),
        captureEvt->EventId_(), static_cast<uint32_t>(error));

    curStm = stm->GetCaptureStream();
    COND_RETURN_ERROR_MSG_INNER(
        curStm == nullptr, RT_ERROR_STREAM_NULL, "Capture stream is invalid, stream_id=%d, event_id=[%d->%d].",
        stm->Id_(), evt->EventId_(), captureEvt->EventId_());

    RT_LOG(
        RT_LOG_INFO, "Capture event_id=%d, stream_id=[%d->%d] bound to model_id=%u.", captureEvt->EventId_(),
        stm->Id_(), curStm->Id_(), captureMdl->Id_());
    *captureStm = curStm;
    return RT_ERROR_NONE;
}
bool IsCapturedTask(const Stream* const launchStm, const TaskInfo* submitTask)
{
    return (launchStm != submitTask->stream);
}
bool IsSoftwareSqCaptureModel(const Model* const mdl)
{
    if (mdl->GetModelType() != ModelType::RT_MODEL_CAPTURE_MODEL) {
        return false;
    }
    const CaptureModel* capMdl = dynamic_cast<const CaptureModel*>(mdl);
    return capMdl != nullptr && capMdl->IsSoftwareSqEnable();
}
static rtError_t CheckCaptureModelSupportValueWaitTask(const bool isRecord)
{
    const Runtime* const rt = Runtime::Instance();
    NULL_PTR_RETURN(rt, RT_ERROR_INVALID_VALUE);
    const rtChipType_t chipType = rt->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_VALUE_WAIT)) {
        if (isRecord) {
            RT_LOG(
                RT_LOG_WARNING,
                "Current chip does not support value write task which is required by external event record.");
        } else {
            RT_LOG(
                RT_LOG_WARNING,
                "Current chip does not support value wait task, which is required by external event wait.");
        }
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    return RT_ERROR_NONE;
}
rtError_t CheckCaptureModelSupportExternalEvent(const Device* const dev, const bool isRecord)
{
    const rtError_t ret = CheckCaptureModelSupportValueWaitTask(isRecord);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }
    return CheckCaptureModelSupportSoftwareSq(dev);
}
rtError_t CheckCaptureModelSupportSoftwareSq(const Device* const dev)
{
    NULL_PTR_RETURN(dev, RT_ERROR_DEVICE_NULL);
    if (!(dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_ACL_GRAPH_SOFTWARE_ENABLE))) {
        const rtChipType_t chipType = Runtime::Instance()->GetChipType();
        RT_LOG(RT_LOG_WARNING, "chipType=%d does not support ACL Graph software SQ.", chipType);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    if (!(dev->CheckFeatureSupport(TS_FEATURE_SOFTWARE_SQ_ENABLE))) {
        RT_LOG(RT_LOG_WARNING, "TS firmware does not support software SQ.");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    if (!(NpuDriver::CheckIsSupportFeature(dev->Id_(), FEATURE_TRSDRV_SQ_SUPPORT_DYNAMIC_BIND))) {
        RT_LOG(RT_LOG_WARNING, "drv does not support");
        return RT_ERROR_DRV_NOT_SUPPORT;
    }

    return RT_ERROR_NONE;
}
rtError_t CheckCaptureModelForUpdate(const Stream* stm)
{
    Device* dev = stm->Device_();
    const rtError_t isSupportResult = CheckCaptureModelSupportSoftwareSq(dev);
    COND_RETURN_WITH_NOLOG((isSupportResult != RT_ERROR_NONE), isSupportResult);

    Model* const mdl = stm->Model_();
    COND_RETURN_AND_MSG_OUTER(
        mdl == nullptr, RT_ERROR_MODEL_NULL, ErrorCode::EE1017, "Checking whether the capture model is updatable",
        "task", RtFmtMsg("The stream (stream_id=%d) to which the task belongs is not bound to a model", stm->Id_()));
    COND_RETURN_AND_MSG_OUTER(
        mdl->GetModelType() != RT_MODEL_CAPTURE_MODEL, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1016,
        "Checking whether the capture model is updatable", "Non ACL Graph mode is not supported");
    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(mdl);
    COND_RETURN_WARN(
        ((captureModel != nullptr) && captureModel->IsSubCaptureModel()), RT_ERROR_FEATURE_NOT_SUPPORT,
        "stream belongs to sub ACL Graph, does not support update operations");
    return RT_ERROR_NONE;
}

rtError_t CheckCaptureModelSupportCondOp(Device* const dev)
{
    NULL_PTR_RETURN(dev, RT_ERROR_DEVICE_NULL);

    const rtError_t ret = CheckCaptureModelSupportSoftwareSq(dev);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "aclgraph condition operator depends on software sq, device_id=%u, retCode=%#x.",
            dev->Id_(), static_cast<uint32_t>(ret));
        return ret;
    }

    if (!(dev->CheckFeatureSupport(TS_FEATURE_ACLGRAPH_COND_OP))) {
        RT_LOG(RT_LOG_WARNING, "TS firmware does not support aclgraph condition operator, device_id=%u.", dev->Id_());
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    return RT_ERROR_NONE;
}

static void ReportCaptureModeError(const CaptureSession* captureSession, const char* funcName)
{
    const rtStreamCaptureMode threadCaptureMode = InnerThreadLocalContainer::GetThreadCaptureMode();
    const rtStreamCaptureMode contextCaptureMode = captureSession->GetContextCaptureMode();
    const uint32_t threadId = PidTidFetcher::GetCurrentTid();

    std::ostringstream oss;

    if (threadCaptureMode == RT_STREAM_CAPTURE_MODE_RELAXED) {
        oss << "Other threads of the current context are in the capture state. "
            << "As a result, the current operation cannot be performed on thread " << threadId << ". "
            << "To perform this operation in the current thread, call aclmdlRICaptureThreadExchangeMode to change the "
               "capture mode of the current thread. "
            << "The mode set using the aclmdlRICaptureBegin API is " << StreamCaptureModeToString(contextCaptureMode)
            << ", "
            << "and the capture mode of the current thread is " << StreamCaptureModeToString(threadCaptureMode);
    } else {
        oss << "The current thread " << threadId
            << " is in the capture state and the current operation cannot be performed. "
            << "Check whether the mode set by the aclmdlRICaptureBegin API supports the current operation. "
            << "This operation is supported only in the RELAXED mode. "
            << "The mode set using the aclmdlRICaptureBegin API is " << StreamCaptureModeToString(contextCaptureMode)
            << ", "
            << "and the capture mode of the current thread is " << StreamCaptureModeToString(threadCaptureMode);
    }

    RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1016, funcName, oss.str());
}

bool CheckCaptureModeSupport(const Context* ctx, const char* funcName)
{
    if (ctx == nullptr) {
        return true;
    }

    const CaptureSession* const captureSession = dynamic_cast<CaptureSession*>(ctx->GetExtension());
    if ((captureSession != nullptr) && (!captureSession->IsCaptureModeSupport())) {
        ReportCaptureModeError(captureSession, funcName);
        return false;
    }
    return true;
}

rtError_t AllocNotifyIdForSubModel(Model* const mdl, Notify* notify)
{
    if ((mdl->GetModelType() != RT_MODEL_CAPTURE_MODEL) || (notify->GetNotifyId() != MAX_UINT32_NUM)) {
        return RT_ERROR_NONE;
    }

    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(mdl);
    if (captureModel->IsSubCaptureModel()) {
        rtError_t error = notify->AllocId();
        COND_RETURN_WARN(error != RT_ERROR_NONE, error, "Alloc notify Id, retCode=%#x", error);
    }

    return RT_ERROR_NONE;
}

rtError_t ReleaseNotify(Model* const mdl, Notify* notify)
{
    /* 非aclgraph的，走老流程 */
    if (mdl->GetModelType() != RT_MODEL_CAPTURE_MODEL) {
        DELETE_O(notify);
        mdl->SetEndGraphNotify(nullptr);
        return RT_ERROR_NONE;
    }

    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(mdl);
    COND_PROC(captureModel == nullptr, DELETE_O(notify); mdl->SetEndGraphNotify(nullptr); return RT_ERROR_NONE;);

    /* 非sub aclgraph的，释放notify句柄，下次重新申请 */
    if (!captureModel->IsSubCaptureModel()) {
        DELETE_O(notify);
        mdl->SetEndGraphNotify(nullptr);
        return RT_ERROR_NONE;
    }

    /* sub aclgraph的，不能释放notify句柄，因为其他sub graph还存的是当前这个notify句柄 */
    rtError_t error = notify->FreeId();
    COND_RETURN_WARN(error != RT_ERROR_NONE, error, "free notify id=%u, retCode=%#x", notify->GetNotifyId(), error);

    return RT_ERROR_NONE;
}

uint32_t FindStreamIdInSubModels(CaptureModel* const parentModel, const uint16_t sqId)
{
    if (parentModel == nullptr) {
        return UINT32_MAX;
    }
    return parentModel->GetSubModelStreamIdBySqId(sqId);
}

bool IsTaskBelongToSubCaptureMdl(const TaskInfo* const task)
{
    Stream* stm = task->stream;
    COND_PROC((stm == nullptr), return false);

    Model* const mdl = stm->Model_();
    COND_PROC(mdl == nullptr, return false;);

    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(mdl);
    COND_PROC(captureModel == nullptr, return false;);

    COND_RETURN_WARN(
        captureModel->IsSubCaptureModel(), true, "model is sub ACL Graph, does not support current operation.");

    return false;
}

bool IsStreamBindWithSubModel(const Stream* const stream)
{
    COND_PROC(stream == nullptr, return false;);

    Stream* captureStream = stream->GetCaptureStream();
    COND_PROC(captureStream == nullptr, return false;);

    Model* mdl = captureStream->Model_();
    COND_PROC(mdl == nullptr, return false;);

    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(mdl);
    COND_PROC(captureModel == nullptr, return false;);

    COND_RETURN_WARN(
        captureModel->IsSubCaptureModel(), true,
        "stream_id=%d, capture stream_id=%d, model_id=%u, stream belongs to sub ACL Graph, does not support current "
        "operation.",
        stream->Id_(), captureStream->Id_(), captureModel->Id_());

    return false;
}

bool IsUbDma(Stream* const stm, const uint32_t kind, const void* const srcAddr, const void* const desAddr)
{
    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    const rtError_t error = ConvertCpyType(&taskInfo, kind, srcAddr, RtPtrToUnConstPtr<void*>(desAddr));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, false, "Failed to convert copy type, kind=%s.",
        MemcpyKindToStr(static_cast<rtMemcpyKind_t>(kind)));

    MemcpyAsyncTaskInfo memcpyAsyncTaskInfo = taskInfo.u.memcpyAsyncTaskInfo;
    if (IsDavidUbDma(memcpyAsyncTaskInfo.copyType)) {
        return true;
    }

    return false;
}

bool IsUbDmaWithSubModel(
    const Stream* const stm, const uint32_t kind, const void* const srcAddr, const void* const desAddr)
{
    COND_PROC(stm == nullptr, return false;);
    bool flag = IsUbDma(RtPtrToUnConstPtr<Stream*>(stm), kind, srcAddr, desAddr);
    COND_PROC(!flag, return false;);

    flag = IsStreamBindWithSubModel(stm);
    COND_PROC(!flag, return false;);

    return true;
}

rtError_t CalculateExternalEventRefreshLayout(size_t recordCount, size_t waitCount, ExternalEventRefreshLayout* layout)
{
    NULL_PTR_RETURN_MSG(layout, RT_ERROR_INVALID_VALUE);
    const uint64_t recordEntrySize = static_cast<uint64_t>(GetExternalRecordRefreshEntrySize());
    layout->recordOffset = 0U;
    layout->waitOffset = static_cast<uint64_t>(recordCount) * recordEntrySize;
    const uint64_t waitSize = static_cast<uint64_t>(waitCount) * EXTERNAL_WAIT_REFRESH_ENTRY_SIZE;
    layout->totalSize = layout->waitOffset + waitSize;
    return RT_ERROR_NONE;
}

void ReleaseRetainedEventResources(std::vector<EventResource>* resources)
{
    COND_PROC(resources == nullptr, return;);
    for (const auto& resource : *resources) {
        if ((resource.event != nullptr) && (resource.eventId != INVALID_EVENT_ID) && (resource.eventAddr != 0U)) {
            Event* event = resource.event;
            TryToFreeEventIdAndDestroyEvent(&event, resource.eventId, false);
        }
    }
    resources->clear();
}

void RollbackExternalEventRefreshInfo(ExternalEventRefreshInfo* refreshInfo)
{
    COND_PROC(refreshInfo == nullptr, return;);
    for (const auto& record : refreshInfo->preparedRecords) {
        if ((record.event != nullptr) && (record.event->Device_() != nullptr) && (record.eventId != INVALID_EVENT_ID)) {
            record.event->Device_()->FreeExpandingPoolEvent(record.eventId);
        }
    }
    refreshInfo->preparedRecords.clear();
    ReleaseRetainedEventResources(&refreshInfo->retainedEventResources);
    refreshInfo->hostRefresh.reset();
}

rtError_t InitExternalEventHostRefresh(
    ExternalEventRefreshInfo* refreshInfo, const uint8_t* hostTemplate, uint64_t totalSize, uint32_t modelId)
{
    NULL_PTR_RETURN_MSG(refreshInfo, RT_ERROR_INVALID_VALUE);
    COND_RETURN_ERROR_MSG_INNER(
        hostTemplate == nullptr, RT_ERROR_INVALID_VALUE, "External refresh host template is null, model_id=%u.",
        modelId);

    refreshInfo->hostRefresh =
        std::shared_ptr<uint8_t[]>(new (std::nothrow) uint8_t[totalSize](), std::default_delete<uint8_t[]>());
    COND_RETURN_AND_MSG_OUTER(
        refreshInfo->hostRefresh == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, totalSize, "new");
    const errno_t ret = memcpy_s(refreshInfo->hostRefresh.get(), totalSize, hostTemplate, totalSize);
    COND_RETURN_ERROR_MSG_INNER(
        ret != EOK, RT_ERROR_SEC_HANDLE, "Copy external refresh host template failed, model_id=%u, retCode=%d.",
        modelId, ret);
    return RT_ERROR_NONE;
}

rtError_t SubmitExternalEventRefreshInfo(
    Stream* launchStream, ExternalEventRefreshInfo* refreshInfo, void* deviceBase, uint64_t totalSize, uint32_t modelId)
{
    if (totalSize == 0U) {
        return RT_ERROR_NONE;
    }
    NULL_STREAM_PTR_RETURN_MSG(launchStream);
    NULL_PTR_RETURN_MSG(refreshInfo, RT_ERROR_INVALID_VALUE);
    COND_RETURN_ERROR_MSG_INNER(
        deviceBase == nullptr, RT_ERROR_INVALID_VALUE, "External refresh device table is null, model_id=%u.", modelId);
    COND_RETURN_ERROR_MSG_INNER(
        refreshInfo->hostRefresh == nullptr, RT_ERROR_INVALID_VALUE,
        "External refresh host buffer is null, model_id=%u.", modelId);
    uint64_t realSize = 0U;
    return MemcopyAsync(
        deviceBase, totalSize, refreshInfo->hostRefresh.get(), totalSize, RT_MEMCPY_HOST_TO_DEVICE_EX, launchStream,
        &realSize, refreshInfo->hostRefresh);
}

void CommitExternalEventRecords(ExternalEventRefreshInfo* refreshInfo)
{
    COND_PROC(refreshInfo == nullptr, return;);
    for (const auto& record : refreshInfo->preparedRecords) {
        if ((record.event != nullptr) && (record.eventAddr != 0U) && (record.eventId != INVALID_EVENT_ID)) {
            record.event->EventIdCountAdd(record.eventId);
            refreshInfo->retainedEventResources.push_back(record);
            CommitPreparedExternalRecordToEvent(record);
        }
    }
    refreshInfo->preparedRecords.clear();
}

static rtError_t CreateExternalWaitPlaceholder(
    Stream* const stm, ExternalPlaceholderSubmitter submitPlaceholder, TaskInfo** const placeholderTask)
{
    NULL_PTR_RETURN_MSG(placeholderTask, RT_ERROR_INVALID_VALUE);
    Device* const dev = stm->Device_();

    TaskInfo phTask = {};
    phTask.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    auto sqeNum = GetSendSqeNum(&phTask);

    rtError_t errorReason = RT_ERROR_NONE;
    TaskInfo* tsk = stm->AllocTask(&phTask, TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL, errorReason, sqeNum);
    COND_RETURN_ERROR_MSG_INNER(
        tsk == nullptr, errorReason, "Failed to alloc placeholder task for external wait, stream_id=%d, retCode=%#x.",
        stm->Id_(), errorReason);
    std::function<void()> const errRecycle = [&dev, &tsk]() { (void)dev->GetTaskFactory()->Recycle(tsk); };
    ScopeGuard tskErrRecycle(errRecycle);
    tsk->typeName = "CAPTURE_WAIT_EXTERNAL_PLACEHOLDER";
    tsk->sqeNum = static_cast<uint8_t>(sqeNum);
    const rtError_t error = submitPlaceholder(dev, tsk);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit placeholder task for  external wait, stream_id=%d, task_id=%hu, retCode=%#x.",
        stm->Id_(), tsk->id, static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    GET_THREAD_TASKID_AND_STREAMID(tsk, stm->AllocTaskStreamId());
    *placeholderTask = tsk;
    return RT_ERROR_NONE;
}

static rtError_t CreateExternalRecordPlaceholder(
    Stream* const stm, ExternalPlaceholderSubmitter submitPlaceholder, TaskInfo** const placeholderTask)
{
    NULL_PTR_RETURN_MSG(placeholderTask, RT_ERROR_INVALID_VALUE);
    Device* const dev = stm->Device_();

    TaskInfo phTask = {};
    phTask.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    auto sqeNum = GetSendSqeNum(&phTask);

    rtError_t errorReason = RT_ERROR_NONE;
    TaskInfo* tsk = stm->AllocTask(&phTask, TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL, errorReason, sqeNum);
    COND_RETURN_ERROR_MSG_INNER(
        tsk == nullptr, errorReason, "Failed to alloc placeholder task for external record, stream_id=%d, retCode=%#x.",
        stm->Id_(), errorReason);
    std::function<void()> const errRecycle = [&dev, &tsk]() { (void)dev->GetTaskFactory()->Recycle(tsk); };
    ScopeGuard tskErrRecycle(errRecycle);
    tsk->typeName = "CAPTURE_RECORD_EXTERNAL_PLACEHOLDER";
    tsk->sqeNum = static_cast<uint8_t>(sqeNum);
    rtError_t error = submitPlaceholder(dev, tsk);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit placeholder task for external record, stream_id=%d, task_id=%hu, retCode=%#x.",
        stm->Id_(), tsk->id, static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    GET_THREAD_TASKID_AND_STREAMID(tsk, stm->AllocTaskStreamId());
    *placeholderTask = tsk;
    return RT_ERROR_NONE;
}

rtError_t SubmitExternalEventTaskCommon(
    Event* evt, Stream* stm, bool isRecord, ExternalPlaceholderSubmitter submitPlaceholder)
{
    NULL_PTR_RETURN_MSG(evt, RT_ERROR_EVENT_NULL);
    NULL_STREAM_PTR_RETURN_MSG(stm);
    NULL_PTR_RETURN_MSG(submitPlaceholder, RT_ERROR_INVALID_VALUE);

    Stream* const captureStm = stm->GetCaptureStream();
    NULL_STREAM_PTR_RETURN_MSG(captureStm);
    Model* const mdl = captureStm->Model_();
    NULL_PTR_RETURN_MSG(mdl, RT_ERROR_MODEL_NULL);
    CaptureModel* const captureMdl = dynamic_cast<CaptureModel*>(mdl);
    NULL_PTR_RETURN_MSG(captureMdl, RT_ERROR_MODEL_NULL);

    rtError_t error = captureMdl->CheckExternalEventConstraints(evt, isRecord);
    if (error != RT_ERROR_NONE) {
        return error;
    }

    error = evt->TrySwitchToSoftwareMode();
    ERROR_RETURN(error, "Switch event to software mode failed, retCode=%#x.", error);
    TaskInfo* placeholderTask = nullptr;
    error = isRecord ? CreateExternalRecordPlaceholder(stm, submitPlaceholder, &placeholderTask) :
                       CreateExternalWaitPlaceholder(stm, submitPlaceholder, &placeholderTask);
    ERROR_RETURN(error, "Create external event placeholder failed, retCode=%#x.", error);
    NULL_PTR_RETURN_MSG(placeholderTask, RT_ERROR_TASK_NULL);

    const uint32_t actualStreamId = static_cast<uint32_t>(placeholderTask->stream->Id_());
    const uint32_t taskId = static_cast<uint32_t>(placeholderTask->id);
    error = isRecord ? captureMdl->AddExternalRecordEvent(evt, actualStreamId, taskId) :
                       captureMdl->AddExternalWaitEvent(evt, actualStreamId, taskId);
    ERROR_RETURN(error, "Submit external event task failed, retCode=%#x.", error);
    return RT_ERROR_NONE;
}

rtError_t AllocateTaskSqeBuffer(const TaskInfo* const task, std::shared_ptr<void>& hostCopyBuffer)
{
    const size_t sqeSize = GetTaskSqeBytes(task->sqeNum);
    Device* const device = task->stream->Device_();
    Driver* const driver = device->Driver_();
    void* hostAddr = nullptr;
    const rtError_t error = driver->HostMemAlloc(&hostAddr, sqeSize, device->Id_());
    COND_PROC((error != RT_ERROR_NONE), return error;);
    NULL_PTR_RETURN_MSG(hostAddr, RT_ERROR_MEMORY_ALLOCATION);
    hostCopyBuffer = std::shared_ptr<void>(hostAddr, [driver](void* addr) {
        if (!Runtime::IsProcessExiting(Runtime::Instance())) {
            (void)driver->HostMemFree(addr);
        }
    });
    return RT_ERROR_NONE;
}

rtError_t UpdateSqeBufferAndInitCopyBuffer(TaskInfo* const task, std::shared_ptr<void>& hostCopyBuffer)
{
    const rtError_t error = UpdateHostSqeBufferByTask(task);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    std::shared_ptr<void> copyBuffer;
    const rtError_t allocError = AllocateTaskSqeBuffer(task, copyBuffer);
    COND_RETURN_WITH_NOLOG(allocError != RT_ERROR_NONE, allocError);
    const size_t sqeSize = GetTaskSqeBytes(task->sqeNum);
    uint8_t* const hostSqeBuffer = task->stream->GetHostSqeAddrByPos(task->pos);
    const errno_t ret = memcpy_s(copyBuffer.get(), sqeSize, hostSqeBuffer, sqeSize);
    COND_RETURN_ERROR(
        ret != EOK, RT_ERROR_INVALID_VALUE,
        "Failed to copy the host SQE buffer, retCode=%d, sqe_size=%zu, "
        "stream_id=%d, task_id=%hu, src=%p, dst=%p.",
        ret, sqeSize, task->stream->Id_(), GetTaskId(task), static_cast<void*>(hostSqeBuffer), copyBuffer.get());
    hostCopyBuffer = std::move(copyBuffer);
    return RT_ERROR_NONE;
}

rtError_t GetActiveStreamSqId(TaskInfo* const task, uint32_t& activeStreamSqId)
{
    uint32_t logicSqId = UINT32_MAX;
    uint32_t activeSqeHwPos = UINT32_MAX;
    COND_RETURN_ERROR(
        !task->stream->GetHwPosByPos(task->pos, logicSqId, activeSqeHwPos), RT_ERROR_INVALID_VALUE,
        "No logic sq mapping for stream active task, stream_id=%d, task_id=%hu, task_pos=%u.", task->stream->Id_(),
        task->id, task->pos);

    LogicSqManage* mgr = task->stream->Context_()->Device_()->GetLogicSqManage();
    LogicSq* logicSq = nullptr;
    COND_RETURN_ERROR(
        (mgr->GetLogicSqById(logicSqId, logicSq) != RT_ERROR_NONE) || (logicSq == nullptr), RT_ERROR_INVALID_VALUE,
        "Get logic sq failed, stream_id=%d, task_id=%hu, task_pos=%u, logic_sq_id=%u.", task->stream->Id_(), task->id,
        task->pos, logicSqId);

    COND_RETURN_ERROR(
        !logicSq->HasActiveSqe(), RT_ERROR_INVALID_VALUE,
        "Check stream active task failed, stream_id=%d, task_id=%hu, task_pos=%u, logic_sq_id=%u, "
        "next logic_sq_id=%u, hw_pos=%u.",
        task->stream->Id_(), task->id, task->pos, logicSqId, logicSq->GetNextLogicSqId(), activeSqeHwPos);

    LogicSq* nextLogicSq = nullptr;
    const uint32_t nextLogicSqId = logicSq->GetNextLogicSqId();
    COND_RETURN_ERROR(
        (mgr->GetLogicSqById(nextLogicSqId, nextLogicSq) != RT_ERROR_NONE) || (nextLogicSq == nullptr) ||
            (nextLogicSq->GetRtsqId() == UINT16_MAX),
        RT_ERROR_INVALID_VALUE, "Get next logic sq failed, logic_sq_id=%u, next_logic_sq_id=%u.", logicSqId,
        nextLogicSqId);
    activeStreamSqId = nextLogicSq->GetRtsqId();
    task->u.streamactiveTask.activeLogicSqId = nextLogicSqId;

    return RT_ERROR_NONE;
}

rtError_t SetupEndGraphNotifyWithoutAllocNtyId(Notify* const notify)
{
    NULL_PTR_RETURN_MSG(notify, RT_ERROR_NOTIFY_NULL);
    return notify->SetupWithoutAllocNtyId();
}

} // namespace runtime
} // namespace cce
