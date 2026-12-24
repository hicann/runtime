/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "stream_david.hpp"
#include "runtime.hpp"
#include "dfx_api.hpp"
#include "thread_local_container.hpp"
#include "fwk_adpt_struct.h"
#include "rt_stars_define.h"
#include "context.hpp"
#include "event.hpp"
#include "notify.hpp"
#include "count_notify.hpp"
#include "device/device_error_proc.hpp"
#include "aicpu_sched/common/aicpu_task_struct.h"
#include "runtime_tsch_defines.h"
#include "profiler.hpp"
#include "stars.hpp"
#include "stars_david.hpp"
#include "hwts.hpp"
#include "device.hpp"
#include "davinci_kernel_task.h"
#include "task_recycle.hpp"
#include "engine.hpp"
#include "task_res_da.hpp"
#include "cq_adapter.hpp"

namespace cce {
namespace runtime {

// =================================================== static 函数区 ======================================== //
static void ReportTimeoutProc(
    const rtError_t error, int32_t& timeoutCnt, Stream* const stm, const uint32_t taskResPos, bool& isFinished)
{
    if (error != RT_ERROR_REPORT_TIMEOUT) {
        timeoutCnt = 0;
        return;
    }

    (void)stm->JudgeTaskFinish(taskResPos, isFinished);

    timeoutCnt++;
    if (timeoutCnt >= stm->Device_()->GetDevProperties().maxReportTimeoutCnt) {
        timeoutCnt = 0;
        const mmTimespec curTimeSpec = mmGetTickCount();
        RT_LOG(
            RT_LOG_EVENT, "report timeout! streamId=%u, pos=%u, curMs=%llu.", stm->Id_(), taskResPos,
            ((static_cast<uint64_t>(curTimeSpec.tv_sec) * RT_MS_PER_S) +
             (static_cast<uint64_t>(curTimeSpec.tv_nsec) / RT_MS_TO_NS)));
        if (Runtime::Instance()->excptCallBack_ != nullptr) {
            Runtime::Instance()->excptCallBack_(RT_EXCEPTION_TASK_TIMEOUT);
        } else {
            RT_LOG(RT_LOG_INFO, "excptCallBack_ is null.");
        }
    }
}

static void StreamSyncTaskFinishReport(void)
{
    Profiler* profilerPtr = Runtime::Instance()->Profiler_();
    if (profilerPtr != nullptr) {
        profilerPtr->ReportStreamSynctaskFinish(RT_PROF_API_STREAM_SYNC_TASK_FINISH);
    }
}

static void IsSyncTaskFinish(const Stream* const stm, const uint32_t cqePos)
{
    uint16_t sqHead = 0U;
    const rtError_t error = GetDrvSqHead(stm, sqHead);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "GetDrvSqHead failed, retCode=%#x.", error);
        return;
    }
    const uint16_t pos = (sqHead == 0U) ? (stm->GetSqDepth() - 1U) : (sqHead - 1U);
    if (cqePos == pos) {
        RT_LOG(RT_LOG_INFO, "Sync task finished, sqHead=%hu pos=%u cqePos=%u.", sqHead, pos, cqePos);
        StreamSyncTaskFinishReport();
    }
}

// =================================================== static 函数区 ======================================== //

// ================================================== 对外出口区 ======================================== //
static rtError_t SyncTaskEarlyBreak(const Stream* const stm, bool& breakFlag)
{
    rtError_t error = RT_ERROR_NONE;
    Device* dev = stm->Device_();
    const uint32_t streamId = static_cast<uint32_t>(stm->Id_());

    COND_PROC_RETURN_ERROR(
        stm->GetFailureMode() == ABORT_ON_FAILURE, RT_ERROR_NONE,
        (void)FinishedTaskReclaim(stm, false, stm->taskResMang_->GetResHead(), stm->taskResMang_->GetResTail()),
        "stream is in failure abort and need to reclaim all, device_id=%u, stream_id=%u.", dev->Id_(), streamId);
    error = stm->CheckContextStatus(false);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "context is abort, status=%#x.", static_cast<uint32_t>(error));

    COND_RETURN_ERROR(
        (stm->GetAbortStatus() == RT_ERROR_STREAM_ABORT), RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL,
        "stream is in stream abort status, sync task fail, device_id=%u, stream_id=%d", dev->Id_(), streamId);

    breakFlag = false;
    return RT_ERROR_NONE;
}

static void SetSyncCqWaitInfo(CqWaitInfo& cqWaitInfo, Stream* const stm, const uint32_t streamId, const uint32_t taskId)
{
    Device* const dev = stm->Device_();
    const uint32_t logicCqId = stm->GetLogicalCqId();
    cqWaitInfo.isFastCq = false;
    cqWaitInfo.isLogicCq = (logicCqId != MAX_UINT32_NUM);
    cqWaitInfo.devId = dev->Id_();
    cqWaitInfo.tsId = dev->DevGetTsId();
    cqWaitInfo.cqId = (logicCqId != MAX_UINT32_NUM) ? logicCqId : stm->GetCqId();
    cqWaitInfo.streamId = streamId;
    cqWaitInfo.taskId = taskId;
}

static int32_t GetSyncRemainTime(const mmTimespec& beginTime, int32_t timeout)
{
    const uint64_t spendTime = GetTimeInterval(beginTime);
    return (spendTime < static_cast<uint64_t>(timeout)) ? (timeout - static_cast<int32_t>(spendTime)) : 0;
}

static rtError_t SyncTaskProcCqReport(
    Stream* const stm, const uint32_t taskResPos, int32_t timeout, const mmTimespec& beginTime, int32_t& remainTime,
    int32_t& rptTimeoutCnt, bool& isFinished)
{
    Device* dev = stm->Device_();
    const uint32_t streamId = static_cast<uint32_t>(stm->Id_());
    uint32_t cnt = 0U;
    rtCqReport_t logicReport = {};
    int32_t irqWait = RT_REPORT_TIMEOUT_TIME; // default 5000ms
    if (unlikely(remainTime > 0)) {
        irqWait = remainTime >= RT_REPORT_TIMEOUT_TIME ? RT_REPORT_TIMEOUT_TIME : remainTime;
    }
    CqWaitInfo cqWaitInfo = {};
    // A targeted sync record must be received by its taskId; other tasks receive any CQE.
    const TaskInfo* const waitTask = stm->GetSyncRecordTaskAt(taskResPos);
    if (waitTask != nullptr) {
        const uint32_t cqStreamId = static_cast<uint16_t>(waitTask->taskSn) & ~static_cast<uint32_t>(RT_SYNC_TASK_FLAG);
        SetSyncCqWaitInfo(cqWaitInfo, stm, cqStreamId, waitTask->taskSn >> UINT16_BIT_NUM);
    } else {
        SetSyncCqWaitInfo(cqWaitInfo, stm, streamId, MAX_UINT32_NUM);
    }
    cqWaitInfo.timeout = irqWait;
    const rtError_t error = RtCqRecv(cqWaitInfo, &logicReport, 1U, cnt, dev);
    ReportTimeoutProc(error, rptTimeoutCnt, stm, taskResPos, isFinished);
    if (timeout > 0) {
        remainTime = GetSyncRemainTime(beginTime, timeout);
    }
    RT_LOG(
        RT_LOG_DEBUG, "Task Wait: sync task judge, timeout=%dms, remainTime=%dms, cnt=%u, irqWait=%dms.", timeout,
        remainTime, cnt, irqWait);
    COND_RETURN_WARN(
        (timeout > 0) && (remainTime == 0) && (cnt == 0U) && (!isFinished), RT_ERROR_STREAM_SYNC_TIMEOUT,
        "Task Wait: sync task timeout! timeout=%dms, remainTime=%dms, cnt=%u.", timeout, remainTime, cnt);

    if (((error != RT_ERROR_NONE) && (error != RT_ERROR_SOCKET_CLOSE)) || (cnt == 0U)) {
        // get sqHead to process finish task when can not get logic CQ report
        (void)RecycleTaskBySqHead(stm);
        RT_LOG(
            RT_LOG_INFO, "No logic report: stream_id=%d, pos=%u, logicCqId=%u, ret=%#x.", streamId, taskResPos,
            stm->GetLogicalCqId(), static_cast<uint32_t>(error));
    }
    COND_RETURN_ERROR(
        ((error != RT_ERROR_NONE) && (error != RT_ERROR_SOCKET_CLOSE) && (error != RT_ERROR_REPORT_TIMEOUT)), error,
        "Task Wait: error=%u.", error);

    IsSyncTaskFinish(stm, taskResPos);
    // process logic cq report
    isFinished = (stm->isForceRecycle_ && (error == RT_ERROR_REPORT_TIMEOUT)) ? true : isFinished;
    bool hasCqeReportErr = false;
    (void)ProcReport(dev, streamId, taskResPos, cnt, &logicReport, isFinished, hasCqeReportErr);
    (void)RecycleTaskBySqHead(stm);
    COND_RETURN_WARN(
        (stm->isForceRecycle_) && (error == RT_ERROR_REPORT_TIMEOUT) && (isFinished), RT_ERROR_NONE,
        "The stream %d is forcibly reclaimed. Resources may not be completely reclaimed.", stm->Id_());
    return RT_ERROR_NONE;
}

rtError_t SyncTaskForSeparateSendAndRecycle(Stream* const stm, const uint32_t taskResPos, int32_t timeout)
{
    Device* dev = stm->Device_();
    const uint32_t streamId = static_cast<uint32_t>(stm->Id_());
    Driver* const devDrv = dev->Driver_();
    COND_RETURN_ERROR(
        (devDrv == nullptr), RT_ERROR_NONE, "dev drv is null, device_id=%u, stream_id=%u.", dev->Id_(), streamId);
    COND_RETURN_ERROR_MSG_INNER(
        (dev->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT), RT_ERROR_DEVICE_TASK_ABORT,
        "Device is in the abort state.");
    RT_LOG(
        RT_LOG_INFO, "device_id=%d, stream_id=%d, taskResPos=%u timeout=%dms.", stm->Device_()->Id_(), stm->Id_(),
        taskResPos, timeout);

    rtError_t error;
    error = stm->SynchronizeImpl(taskResPos, taskResPos, timeout);
    COND_PROC((error == RT_ERROR_STREAM_ABORT), return RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL);
    COND_PROC((error == RT_ERROR_DEVICE_TASK_ABORT), return RT_ERROR_DEVICE_ABORT_SYNC_TASK_FAIL);
    // ctx error, task already submit, return success.
    Context* const ctx = stm->Context_();
    const bool isReturnNoError =
        (error != RT_ERROR_NONE) && (ctx != nullptr) && (ctx->GetFailureError() != RT_ERROR_NONE);
    return isReturnNoError ? RT_ERROR_NONE : error;
}

rtError_t SyncTask(Stream* const stm, const uint32_t taskResPos, int32_t timeout)
{
    if (stm->IsSeparateSendAndRecycle()) {
        return SyncTaskForSeparateSendAndRecycle(stm, taskResPos, timeout);
    }

    Device* dev = stm->Device_();
    const uint32_t logicCqId = stm->GetLogicalCqId();
    const uint32_t streamId = static_cast<uint32_t>(stm->Id_());
    Driver* const devDrv = dev->Driver_();
    COND_RETURN_ERROR(
        (devDrv == nullptr), RT_ERROR_NONE, "dev drv is null, device_id=%u, stream_id=%u.", dev->Id_(), streamId);
    COND_RETURN_ERROR_MSG_INNER(
        (dev->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT), RT_ERROR_DEVICE_TASK_ABORT,
        "The stream is in device task abort state, SyncTask failed, device_id=%u, stream_id=%d.", dev->Id_(), streamId);
    COND_RETURN_ERROR_MSG_INNER(
        (stm->GetAbortStatus() == RT_ERROR_STREAM_ABORT), RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL,
        "The stream is in stream abort state, SyncTask failed, device_id=%u, stream_id=%d.", dev->Id_(), streamId);
    const mmTimespec beginTime = mmGetTickCount();

    RT_LOG(
        RT_LOG_INFO, "Task Wait: device_id=%u, stream_id=%u, taskResPos=%u, logicCqId=%u.", dev->Id_(), streamId,
        taskResPos, logicCqId);

    rtError_t error = RT_ERROR_NONE;
    bool isFinished = false;
    int32_t rptTimeoutCnt = 0;
    int32_t remainTime = timeout;
    while (!isFinished) {
        bool breakFlag = true;
        error = SyncTaskEarlyBreak(stm, breakFlag);
        COND_RETURN_WITH_NOLOG(breakFlag, error);

        error = SyncTaskProcCqReport(stm, taskResPos, timeout, beginTime, remainTime, rptTimeoutCnt, isFinished);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }
    return RT_ERROR_NONE;
}
// ================================================== 对外出口区 ======================================== //

static rtError_t SyncRecordProcCqReport(
    Stream* const stm, const SyncRecordInfo& recordId, int32_t timeout, const mmTimespec& beginTime,
    int32_t& remainTime, int32_t& rptTimeoutCnt, int32_t& idleTime, bool& isFinished, bool& isCqeReceived,
    const bool isCleanup)
{
    Device* dev = stm->Device_();
    const uint32_t streamId = static_cast<uint32_t>(stm->Id_());

    uint32_t cnt = 0U;
    rtCqReport_t logicReport = {};
    int32_t irqWait = RT_REPORT_TIMEOUT_TIME; // default 5000ms
    if (timeout < 0) {
        irqWait = -1;                         // Never time out.
    } else if (unlikely(remainTime > 0)) {
        irqWait = remainTime >= RT_REPORT_TIMEOUT_TIME ? RT_REPORT_TIMEOUT_TIME : remainTime;
    } else if (timeout > 0) {
        return isCleanup ? RT_ERROR_NONE : RT_ERROR_STREAM_SYNC_TIMEOUT;
    } else if (isCleanup) {
        irqWait = RT_REPORT_WITHOUT_TIMEOUT;
    }
    CqWaitInfo cqWaitInfo = {};
    SetSyncCqWaitInfo(cqWaitInfo, stm, static_cast<uint16_t>(recordId.taskSn), recordId.taskSn >> UINT16_BIT_NUM);
    cqWaitInfo.timeout = irqWait;
    const rtError_t error = RtCqRecv(cqWaitInfo, &logicReport, 1U, cnt, dev);
    const bool isRecvError =
        ((error != RT_ERROR_NONE) && (error != RT_ERROR_SOCKET_CLOSE) && (error != RT_ERROR_REPORT_TIMEOUT));
    const bool hasValidReport = (cnt > 0U) && !isRecvError;
    bool isIdleTimeout = false;
    if (!isCleanup) {
        if (cnt > 0U) {
            idleTime = 0;
            rptTimeoutCnt = 0;
        } else if (!isRecvError && (irqWait > 0)) {
            idleTime += irqWait;
            if (idleTime >= RT_REPORT_TIMEOUT_TIME) {
                idleTime = 0;
                isIdleTimeout = true;
            }
        }
    }
    if (timeout > 0) {
        remainTime = GetSyncRemainTime(beginTime, timeout);
    }
    if (!isCleanup) {
        COND_RETURN_WARN(
            (timeout > 0) && (remainTime == 0) && (cnt == 0U), RT_ERROR_STREAM_SYNC_TIMEOUT,
            "Wait sync record timeout! stream_id=%d, pos=%u, timeout=%dms, remainTime=%dms.", stm->Id_(),
            recordId.taskPos, timeout, remainTime);

        // REPORT_TIMEOUT means an empty receive; take the slow path only on a real receive error or 5s idle.
        if ((cnt == 0U) && (!isIdleTimeout) && (!isRecvError)) {
            RT_LOG(
                RT_LOG_DEBUG, "No logic report for sync record: stream_id=%d, pos=%u, logicCqId=%u, ret=%#x.", streamId,
                recordId.taskPos, stm->GetLogicalCqId(), static_cast<uint32_t>(error));
            return RT_ERROR_NONE;
        }
    } else if (!hasValidReport) {
        // Cleanup only processes valid CQEs; return directly on empty receive or receive error.
        return isRecvError ? error : RT_ERROR_NONE;
    }

    // Do not hold StreamSyncLock while receiving from the driver, to avoid blocking task recycling.
    stm->StreamSyncLock();
    const ScopeGuard unlock([stm]() { stm->StreamSyncUnLock(); });
    // Reclaim tasks by SQ head on receive error or idle timeout during normal wait.
    if (!hasValidReport) {
        if (isIdleTimeout) {
            ReportTimeoutProc(RT_ERROR_REPORT_TIMEOUT, rptTimeoutCnt, stm, recordId.taskPos, isFinished);
        }
        (void)RecycleTaskBySqHead(stm);
        RT_LOG(
            RT_LOG_DEBUG, "No logic report for sync record: stream_id=%d, pos=%u, logicCqId=%u, ret=%#x.", streamId,
            recordId.taskPos, stm->GetLogicalCqId(), static_cast<uint32_t>(error));
        COND_RETURN_ERROR(
            isRecvError, error, "Wait sync record cqe failed, stream_id=%d, retCode=%u.", stm->Id_(),
            static_cast<uint32_t>(error));
        if (stm->isForceRecycle_) {
            isFinished = true;
            RT_LOG(
                RT_LOG_WARNING, "The stream %d is forcibly reclaimed. Resources may not be completely reclaimed.",
                stm->Id_());
        }
        return RT_ERROR_NONE;
    }

    const uint32_t reportPos = logicReport.sqHead;
    bool isModelGroupTaskErr = false;
    // Normal record reports do not query task info, avoiding stream-table locking on the hot path.
    if ((reportPos != recordId.taskPos) && ((logicReport.errorType & RT_STARS_EXIST_ERROR) != 0U)) {
        const TaskInfo* const reportTask = GetTaskInfo(dev, streamId, reportPos, true);
        isModelGroupTaskErr = GetModelGroupSyncRecordOffset(stm, reportTask, reportPos, &recordId) != 0U;
    }
    IsSyncTaskFinish(stm, recordId.taskPos);
    bool hasCqeReportErr = false;
    (void)ProcReport(dev, streamId, recordId.taskPos, cnt, &logicReport, isFinished, hasCqeReportErr);
    if (isCleanup && ((logicReport.errorType & RT_STARS_EXIST_ERROR) != 0U) && (stm->GetErrCode() != 0U)) {
        (void)stm->GetError();
    }
    if (reportPos == recordId.taskPos) {
        isFinished = true;
        isCqeReceived = true;
    }
    if (isModelGroupTaskErr) {
        // Model group task exception: SQ resume skips the trailing sync record, so owner stops waiting;
        // isCqeNeedConcern is cleared when WaitTaskFinished completes.
        RT_LOG(
            RT_LOG_ERROR,
            "Model group task exception, skip waiting sync record, device_id=%u, stream_id=%d, record_pos=%u, "
            "record_task_sn=%u, error_pos=%u.",
            dev->Id_(), streamId, recordId.taskPos, recordId.taskSn, reportPos);
        isFinished = true;
    }
    (void)RecycleTaskBySqHead(stm);
    return RT_ERROR_NONE;
}

static rtError_t ReceiveSyncRecordCqe(
    Stream* const stm, const SyncRecordInfo& recordId, int32_t timeout, bool& isFinished, bool& isCqeReceived,
    const bool isCleanup)
{
    isFinished = false;
    isCqeReceived = false;
    Device* const dev = stm->Device_();
    Driver* const devDrv = dev->Driver_();
    COND_RETURN_ERROR(
        (devDrv == nullptr), RT_ERROR_DRV_ERR, "dev drv is null, device_id=%u, stream_id=%d.", dev->Id_(), stm->Id_());
    const mmTimespec beginTime = mmGetTickCount();
    int32_t remainTime = timeout;
    int32_t rptTimeoutCnt = 0;
    int32_t idleTime = 0;
    while (!isFinished) {
        if (!isCleanup) {
            stm->StreamSyncLock();
            bool breakFlag = true;
            const rtError_t error = SyncTaskEarlyBreak(stm, breakFlag);
            stm->StreamSyncUnLock();
            COND_RETURN_WITH_NOLOG(breakFlag, error);
        }
        const rtError_t error = SyncRecordProcCqReport(
            stm, recordId, timeout, beginTime, remainTime, rptTimeoutCnt, idleTime, isFinished, isCqeReceived,
            isCleanup);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        if (isCleanup && ((timeout == 0) || ((timeout > 0) && (remainTime == 0)))) {
            break;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t DrainSyncRecordCqe(
    Stream* const stm, const SyncRecordInfo& recordId, int32_t timeout, bool& isFinished, bool& isCqeReceived)
{
    return ReceiveSyncRecordCqe(stm, recordId, timeout, isFinished, isCqeReceived, true);
}

rtError_t WaitSyncRecordCqe(Stream* const stm, const SyncRecordInfo& recordId, int32_t timeout, bool& isCqeReceived)
{
    RT_LOG(
        RT_LOG_INFO, "Wait sync record cqe: device_id=%u, stream_id=%d, pos=%u, task_sn=%u, timeout=%dms.",
        stm->Device_()->Id_(), stm->Id_(), recordId.taskPos, recordId.taskSn, timeout);
    bool isFinished = false;
    return ReceiveSyncRecordCqe(stm, recordId, timeout, isFinished, isCqeReceived, false);
}
} // namespace runtime
} // namespace cce
