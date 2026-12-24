/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "runtime.hpp"
#include "thread_local_container.hpp"
#include "fwk_adpt_struct.h"
#include "rt_stars_define.h"
#include "context.hpp"
#include "event.hpp"
#include "notify.hpp"
#include "count_notify.hpp"
#include "device/device_error_proc.hpp"
#include "aicpu_sched/common/aicpu_task_struct.h"
#include "context.hpp"
#include "runtime_tsch_defines.h"
#include "profiler.hpp"
#include "stars.hpp"
#include "stars_david.hpp"
#include "hwts.hpp"
#include "raw_device.hpp"
#include "davinci_kernel_task.h"
#include "event_task.h"
#include "memory_task.h"
#include "engine.hpp"
#include "task_res_da.hpp"
#include "task_recycle.hpp"
#include "device.hpp"
#include "stream_david.hpp"
#include "capture_model.hpp"
#include "cq_adapter.hpp"
#include "logic_sq.hpp"

namespace cce {
namespace runtime {
constexpr uint16_t TASK_QUERY_INTERVAL_NUM = 64U; // Shared memory query interval.

// =================================================== static 函数区 ======================================== //
void ProcLogicCqUntilEmpty(const Stream* const stm, const LogicSq* const logicSq)
{
    if (stm->IsCqeRecvReserved()) {
        return;
    }

    Device* const dev = stm->Device_();
    constexpr uint32_t allocCnt = RT_MILAN_MAX_QUERY_CQE_NUM; // want get cqe num
    const uint32_t logicCqId = stm->GetLogicalCqId();
    const uint32_t streamId = static_cast<uint32_t>(stm->Id_());
    uint32_t times = 0U;

    CqWaitInfo waitInfo = {};
    waitInfo.devId = dev->Id_();
    waitInfo.tsId = dev->DevGetTsId();
    if (logicCqId != MAX_UINT32_NUM) {
        waitInfo.cqId = logicCqId;
    } else if (logicSq != nullptr) {
        waitInfo.cqId = logicSq->GetCqId();
    } else {
        waitInfo.cqId = stm->GetCqId();
    }
    waitInfo.isFastCq = false;
    waitInfo.isLogicCq = (logicCqId != MAX_UINT32_NUM) ? true : false;
    waitInfo.timeout = RT_REPORT_WITHOUT_TIMEOUT; // get logic report without timeout
    waitInfo.streamId = streamId;                 // for camodel
    waitInfo.taskId = MAX_UINT32_NUM;             // get any logic report without specifying the task

    /* 支持stream和sq动态绑定 */
    if (waitInfo.cqId == MAX_UINT32_NUM) {
        return;
    }

    while (true) {
        uint32_t cnt = 0U;
        rtCqReport_t reportInfo[RT_MILAN_MAX_QUERY_CQE_NUM] = {};

        rtError_t error = ((RawDevice*)(dev))->Engine_()->ReportHeartBreakProcV2();
        COND_PROC_RETURN_ERROR_MSG_CALL(
            ERR_MODULE_DRV, error == RT_ERROR_LOST_HEARTBEAT, ,
            RT_LOG_INNER_DETAIL_MSG(RT_DRV_INNER_ERROR, {"device_id"}, {std::to_string(dev->Id_())});
            , "Device %u loses the heartbeat.", dev->Id_());

        error = RtCqRecv(waitInfo, reportInfo, allocCnt, cnt, dev);
        if (unlikely(((error != RT_ERROR_NONE) && (error != RT_ERROR_SOCKET_CLOSE)) || (cnt == 0U))) {
            RT_LOG(
                RT_LOG_INFO, "Task Wait: stream_id=%d, logicCqId=%u, retCode=%#x.", streamId, logicCqId,
                static_cast<uint32_t>(error));
            if (times == 0U) {
                return;
            }
            break;
        }

        times++;
        bool isFinished = false;
        bool hasCqeReportErr = false;
        (void)ProcReport(dev, streamId, UINT32_MAX, cnt, reportInfo, isFinished, hasCqeReportErr, logicSq);
        if (hasCqeReportErr) {
            break;
        }
    }

    return;
}

static rtError_t SendingProcReport(const Stream* const stm, const bool limited, uint16_t sqHead)
{
    if (!stm->IsCqeRecvReserved() && (stm->GetNeedRecvCqeFlag() || stm->IsExistCqe())) {
        ProcLogicCqUntilEmpty(stm);
    }
    // process finish task by sqHead
    const uint32_t taskHead = stm->taskResMang_->GetResHead();
    return FinishedTaskReclaim(stm, limited, static_cast<uint16_t>(taskHead), sqHead);
}

// =================================================== static 函数区 ======================================== //

// ================================================== 对外出口区 ======================================== //
// Do task recycling every 64 tasks send
rtError_t TryRecycleTask(Stream* const stm)
{
    TaskResManageDavid* const taskResMang = dynamic_cast<TaskResManageDavid*>(stm->taskResMang_);
    const rtError_t deviceStatus = stm->Device_()->GetDeviceStatus();
    const rtError_t streamAbortStatus = stm->GetAbortStatus();
    COND_RETURN_ERROR(
        (deviceStatus == RT_ERROR_DEVICE_TASK_ABORT), deviceStatus,
        "stream is in device task abort status, try recycle task fail, stream_id=%d, task_head=%u, "
        "task_tail=%u, pendingNum=%hu.",
        stm->Id_(), taskResMang->GetResHead(), taskResMang->GetResTail(), taskResMang->GetPendingNum());
    COND_RETURN_ERROR(
        (streamAbortStatus == RT_ERROR_STREAM_ABORT), streamAbortStatus,
        "stream is in stream abort status, try recycle task fail, stream_id=%d, task_head=%u, "
        "task_tail=%u, pendingNum=%hu.",
        stm->Id_(), taskResMang->GetResHead(), taskResMang->GetResTail(), taskResMang->GetPendingNum());

    // recycle every 64 task
    if (stm->GetBindFlag() || stm->IsBindDvppGrp() ||
        ((!stm->GetRecycleFlag()) && (((taskResMang->GetAllocNum()) % TASK_QUERY_INTERVAL_NUM) != 0U))) {
        return RT_ERROR_NONE;
    }
    // get device rtsq head by drv interface
    uint16_t sqHead = 0U;
    uint16_t head = 0U;
    uint16_t tail = 0U;
    if (stm->StreamSyncTryLock(3U)) { // 3ms
        const rtError_t error = GetDrvSqHead(stm, sqHead);
        COND_PROC_RETURN_ERROR(
            error != RT_ERROR_NONE, error, stm->StreamSyncUnLock(), "GetDrvSqHead failed, retCode=%#x.",
            static_cast<uint32_t>(error));
        // recycle per task, if recycleFlag is true
        if (stm->GetRecycleFlag()) {
            (void)SendingProcReport(stm, true, sqHead);
            RT_LOG(RT_LOG_INFO, "streamId=%d, sqHead=%hu.", stm->Id_(), sqHead);
            if (taskResMang->GetResHead() == sqHead) {
                stm->SetRecycleFlag(false);
            }
            stm->StreamSyncUnLock();
            return RT_ERROR_NONE;
        }
        taskResMang->GetHeadTail(head, tail);
        if (head != sqHead) {
            (void)SendingProcReport(stm, true, sqHead);
            RT_LOG(RT_LOG_INFO, "streamId=%d, tail=%hu, sqHead=%hu.", stm->Id_(), tail, sqHead);
            if (taskResMang->GetResHead() != sqHead) {
                stm->SetRecycleFlag(true);
            }
        }
        stm->StreamSyncUnLock();
    }
    return RT_ERROR_NONE;
}

rtError_t TaskReclaimByStream(const Stream* const stm, const bool limited, const bool needLog)
{
    if ((stm->Flags() & RT_STREAM_PERSISTENT) != 0U) {
        RT_LOG(RT_LOG_ERROR, "persistent stream can not call this func!");
        return RT_ERROR_STREAM_INVALID;
    }

    if (stm->IsSeparateSendAndRecycle()) {
        if (!stm->Device_()->GetIsDoingRecycling()) {
            stm->Device_()->WakeUpRecycleThread();
        }
        return RT_ERROR_NONE;
    }

    uint16_t head = 0U;
    uint16_t tail = 0U;
    stm->taskResMang_->GetHeadTail(head, tail);

    rtError_t error;
    if (unlikely(stm->GetFailureMode() == ABORT_ON_FAILURE) || stm->isForceRecycle_) {
        error = SendingProcReport(stm, false, tail);
        const uint64_t failureMode = stm->GetFailureMode();
        RT_LOG(
            RT_LOG_INFO,
            "stream is in failure abort or isForceRecycle and need to reclaim all, streamId=%d,"
            " posHead=%u, posTail=%u, failuremode=" RT_ENUM_LOG_FORMAT("%" PRIu64) ", isForceRecycle=%s.",
            stm->Id_(), head, tail, RT_ENUM_LOG_VALUE(failureMode, StreamFailureModeLogToString(failureMode)),
            stm->isForceRecycle_ ? "true" : "false");
        return error;
    }

    // get device rtsq head by drv interface
    uint16_t sqHead = 0U;
    error = GetDrvSqHead(stm, sqHead, needLog);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "GetDrvSqHead failed, retCode=%#x.", static_cast<uint32_t>(error));
    error = SendingProcReport(stm, limited, sqHead);
    return error;
}

rtError_t TaskReclaimAllStream(const Device* const dev)
{
    rtError_t error = RT_ERROR_NONE;
    std::vector<Stream*> allStreams;
    dev->GetStreamSqCqManage()->GetAllStream(allStreams);
    RT_LOG(RT_LOG_INFO, "Travel all streams, num=%zu.", allStreams.size());
    for (const auto streamLoop : allStreams) {
        error = TaskReclaimByStream(streamLoop, false);
        COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);
    }

    return RT_ERROR_NONE;
}

void RecycleLabelInfoWithModel(TaskInfo* labeltask)
{
    Stream* stm = labeltask->stream;
    COND_RETURN_NORMAL((stm == nullptr), "Stream is null");
    COND_RETURN_NORMAL((stm->labels_.empty() == true), "Labels are empty");
    Label* targetLabel = nullptr;
    for (Label* label : stm->labels_) {
        COND_RETURN_NORMAL((label == nullptr), "Label clean done");
        if (labeltask->u.labelSetTask.labelId == label->Id_()) {
            targetLabel = label;
            break;
        }
    }

    if (targetLabel != nullptr) {
        targetLabel->ResetLabelDevAddr();
        targetLabel->SetSetFlag(false);
        stm->labels_.remove(targetLabel);
    } else {
        RT_LOG(RT_LOG_WARNING, "Label with id %d is not found.", labeltask->u.labelSetTask.labelId);
    }
}

void RecycleModelBindStreamAllTask(Stream* const stm, const bool cleanFlag)
{
    if (stm->IsSoftwareSqEnable() || stm->IsAutoSplitSq()) {
        (static_cast<DavidStream*>(stm))->ExpandStreamRecycleModelBindStreamAllTask(cleanFlag);
        return;
    }

    if (stm->taskResMang_ == nullptr) {
        return;
    }

    uint16_t head = 0U;
    uint16_t tail = 0U;
    stm->StreamSyncLock();
    stm->taskResMang_->GetHeadTail(head, tail);
    RT_LOG(RT_LOG_INFO, "stream_id=%d, head=%hu, tail=%hu.", stm->Id_(), head, tail);
    TaskInfo* nextTask = nullptr;
    for (uint32_t i = head; i < tail;) {
        nextTask = stm->taskResMang_->GetTaskInfo(i);
        if (unlikely(nextTask == nullptr)) {
            i++;
            continue;
        }
        TaskUnInitProc(nextTask);
        if (cleanFlag && (nextTask->type == TS_TASK_TYPE_LABEL_SET)) {
            RecycleLabelInfoWithModel(nextTask);
        }
        i = static_cast<uint32_t>(nextTask->id) + nextTask->sqeNum;
    }

    stm->taskResMang_->ResetTaskRes();
    stm->StreamSyncUnLock();
}

rtError_t RecycleTaskBySqHead(Stream* const stm)
{
    uint16_t sqHead = static_cast<uint16_t>(MAX_UINT16_NUM);
    uint32_t endTaskId = MAX_UINT32_NUM;
    rtError_t error = stm->GetFinishedTaskIdBySqHead(sqHead, endTaskId);
    COND_PROC(error != RT_ERROR_NONE, return error);
    COND_PROC((endTaskId == MAX_UINT32_NUM), return RT_ERROR_NONE);
    stm->SetExecuteEndTaskId(endTaskId);
    return FinishedTaskReclaim(stm, false, stm->taskResMang_->GetResHead(), sqHead);
}

rtError_t RecycleTaskBySqHeadForRecycleThread(Stream* const stm)
{
    if (unlikely(stm->GetFailureMode() == ABORT_ON_FAILURE) || stm->isForceRecycle_) {
        const uint64_t failureMode = stm->GetFailureMode();
        RT_LOG(
            RT_LOG_INFO,
            "stream is in failure abort and need to reclaim all, device_id=%u, stream_id=%d, lastTaskId=%u, "
            "failuremode=" RT_ENUM_LOG_FORMAT("%" PRIu64),
            stm->Device_()->Id_(), stm->Id_(), stm->GetLastTaskId(),
            RT_ENUM_LOG_VALUE(failureMode, StreamFailureModeLogToString(failureMode)));
        const uint32_t lastTaskId = stm->GetLastTaskId();
        stm->SetExecuteEndTaskId(static_cast<uint16_t>(lastTaskId));
        return FinishedTaskReclaim(stm, false, stm->taskResMang_->GetResHead(), stm->taskResMang_->GetResTail());
    }

    return RecycleTaskBySqHead(stm);
}

rtError_t TaskReclaimForSeparatedStm(Stream* const stm)
{
    // Drain pending CQEs first, then reclaim tasks by SQ head. Do not receive CQEs while model execution reserves them.
    if ((stm->Device_()->GetDevStatus() == RT_ERROR_NONE) && (!stm->IsCqeRecvReserved()) &&
        ((stm->GetNeedRecvCqeFlag()) || (stm->IsExistCqe()))) {
        ProcLogicCqUntilEmpty(stm);
    }

    const rtError_t error = RecycleTaskBySqHeadForRecycleThread(stm);
    COND_LOG_DEBUG((error != RT_ERROR_NONE), "recycle task stream_id=%d, ret=%u", stm->Id_(), error);
    return error;
}

static void ProcCqeForOneLogicSq(Stream* const stm, uint32_t logicSqId)
{
    if ((!stm->Device_()->GetLogicSqManage()->IsExistCqe(logicSqId)) && (stm->GetCqePendingCnt() == 0U) &&
        !stm->GetNeedRecvCqeFlag()) {
        return;
    }

    LogicSq* logicSq = nullptr;
    const rtError_t ret = stm->Device_()->GetLogicSqManage()->GetLogicSqById(logicSqId, logicSq);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Get logic sq failed, logic_sq_id=%u, retCode=%#x.", logicSqId, static_cast<uint32_t>(ret));
        return;
    }
    ProcLogicCqUntilEmpty(stm, logicSq);
}

static void ProcCqeForOneStream(Stream* const stm)
{
    if (stm->IsCqeRecvReserved() ||
        ((!stm->IsExistCqe()) && (stm->GetCqePendingCnt() == 0U) && (stm->GetNeedRecvCqeFlag() == false))) {
        return;
    }

    stm->SetNeedRecvCqeFlag(false);
    ProcLogicCqUntilEmpty(stm);
}

static void ProcCqeForSinkStm(Stream* const stm)
{
    const std::set<uint32_t> logicSqIds = stm->GetLogicSqIds();
    // 非扩流场景或者没有logic sq，则仍然按照stream的方法收cqe
    if (!stm->IsSoftwareSqEnable() || logicSqIds.empty()) {
        ProcCqeForOneStream(stm);
        return;
    }

    // 一个stream可能分布到多个logic sq上，对应多个rtsq id，每个都遍历下
    for (uint32_t logicSqId : logicSqIds) {
        ProcCqeForOneLogicSq(stm, logicSqId);
    }
    stm->SetNeedRecvCqeFlag(false);
}

void RecycleThreadDoForStarsV2(Device* deviceInfo)
{
    rtError_t ret = RT_ERROR_NONE;
    std::vector<uint32_t> streamIdList;
    std::shared_ptr<Stream> stream = nullptr;
    (void)deviceInfo->GetStreamSqCqManage()->GetAllStreamId(streamIdList);

    for (const auto& id : streamIdList) {
        ret = deviceInfo->GetStreamSqCqManage()->GetStreamSharedPtrById(id, stream);
        COND_PROC(((ret != RT_ERROR_NONE) || (stream == nullptr)), continue);
        stream.get()->StreamRecycleLock();
        stream.get()->SetThreadProcFlag(true);
        stream.get()->ProcArgRecycleList();
        CaptureModel* const captureModel = dynamic_cast<CaptureModel*>(stream->Model_());
        if ((captureModel != nullptr) && deviceInfo->CheckFeatureSupport(TS_FEATURE_SQ_DYNAMIC_ENABLE_CQE)) {
            ProcCqeForSinkStm(stream.get());
            stream.get()->SetThreadProcFlag(false);
            stream.get()->StreamRecycleUnlock();
            stream.reset();
            continue;
        }
        const bool noProcessFlag =
            ((stream.get()->Flags() & (RT_STREAM_AICPU | RT_STREAM_CP_PROCESS_USE | RT_STREAM_PERSISTENT)) != 0);
        COND_PROC(noProcessFlag, stream.get()->SetThreadProcFlag(false); stream.get()->StreamRecycleUnlock();
                  stream.reset(); continue);

        COND_PROC(((stream.get()->taskResMang_->IsEmpty()) || (stream.get()->IsBindDvppGrp()) ||
                   (!stream.get()->IsSeparateSendAndRecycle())),
                  stream.get()->SetThreadProcFlag(false);
                  stream.get()->StreamRecycleUnlock(); stream.reset(); continue);
        ret = TaskReclaimForSeparatedStm(stream.get());
        stream.get()->SetThreadProcFlag(false);
        stream.get()->StreamRecycleUnlock();
        stream.reset();
        COND_PROC((ret != RT_ERROR_NONE), continue;);
    };

    if (deviceInfo->GetIsChipSupportEventThread()) {
        while (deviceInfo->PopNextPoolFreeEventId()) {
        }
    }
}

// ================================================== 对外出口区 ======================================== //
} // namespace runtime
} // namespace cce
