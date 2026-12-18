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
#include "stream_david.hpp"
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
#include "runtime_tsch_defines.h"
#include "profiler.hpp"
#include "stars.hpp"
#include "stars_david.hpp"
#include "hwts.hpp"
#include "device.hpp"
#include "davinci_kernel_task.h"
#include "davinci_multiple_task.h"
#include "task_recycle.hpp"
#include "cq_adapter.hpp"
#include "engine.hpp"
#include "task_res_da.hpp"
#include "stream_sqcq_manage.hpp"
#include "inner_thread_local.hpp"
#include "task.hpp"
#include "model_execute_task.h"
#include "aicpu_timeout_manager.h"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"

#include <array>

namespace cce {
namespace runtime {

static const std::vector<std::string> DavidCqeErrorDesc_ = {
    "task exception",          "bus error",          "task timeout", "sqe error",
    "resource conflict error", "sq sw status error", "warning"};

static const std::array<const char_t*, 21U> g_davidSqeTypeStr = {
    "aic",         "aiv",         "fusion", "place holder", "aicpu_h", "aicpu_d", "notify record",
    "notify wait", "write value", "ubdma",  "asyncdma",     "sdma",    "vpc",     "jpege",
    "jpegd",       "cmo",         "ccu",    "rsv",          "nsc",     "dss",     "condition",
};

// =================================================== static 函数区 ======================================== //
static const char_t* GetDavidSqeDescByType(const uint8_t sqeType)
{
    const uint8_t arraySize = static_cast<uint8_t>(g_davidSqeTypeStr.size());
    if (sqeType >= arraySize) {
        return "unknown";
    }

    return g_davidSqeTypeStr[sqeType];
}

static void PrintTaskErrorMsg(
    const uint16_t streamId, const uint16_t pos, rtCqReport_t& logicCq, const TaskInfo* const reportTask,
    std::string& errMsg)
{
    const uint32_t reportTaskSn =
        (static_cast<uint32_t>(logicCq.taskId) << UINT16_BIT_NUM) | static_cast<uint32_t>(logicCq.streamId);
    if ((IsDvppTask(static_cast<uint16_t>(logicCq.sqeType)) || (logicCq.sqeType == RT_DAVID_SQE_TYPE_PLACE_HOLDER) ||
         (logicCq.sqeType == RT_DAVID_SQE_TYPE_AICPU_D) || (logicCq.sqeType == RT_DAVID_SQE_TYPE_FUSION) ||
         (logicCq.sqeType == RT_DAVID_SQE_TYPE_CCU)) &&
        (logicCq.errorCode == TS_ERROR_TASK_TIMEOUT) &&
        ((logicCq.errorType & static_cast<uint8_t>(RT_STARS_CQE_ERR_TYPE_SW_STATUS)) != 0U) &&
        (reportTask != nullptr)) {
        logicCq.errorType = static_cast<uint8_t>(RT_STARS_CQE_ERR_TYPE_TASK_TIMEOUT);
        errMsg = DavidCqeErrorDesc_[static_cast<uint32_t>(CTZ(logicCq.errorType))];
        RT_LOG(
            RT_LOG_ERROR,
            "Task run timeout, stream_id=%hu, pos=%hu, task_sn=%u, task_type=%u(%s), "
            "errType=%#x(%s), sqSwStatus=%#x.",
            streamId, pos, reportTaskSn, static_cast<uint32_t>(reportTask->type), GetTaskDescByType(reportTask->type),
            logicCq.errorType, errMsg.c_str(), logicCq.errorCode);
    } else {
        RT_LOG(
            RT_LOG_ERROR,
            "Task run failed, stream_id=%hu, pos=%hu, task_sn=%u, sqe_type=%u(%s), "
            "errType=%#x(%s), sqSwStatus=%#x.",
            streamId, pos, reportTaskSn, static_cast<uint32_t>(logicCq.sqeType), GetDavidSqeDescByType(logicCq.sqeType),
            logicCq.errorType, errMsg.c_str(), logicCq.errorCode);
    }
}

static bool IsNeedMoveMultipleSteps(tsTaskType_t type)
{
    return (type == TS_TASK_TYPE_DIRECT_SEND) || (type == TS_TASK_TYPE_MEMCPY) || (type == TS_TASK_TYPE_CCU_LAUNCH) ||
           (type == TS_TASK_TYPE_FUSION_KERNEL) || (type == TS_TASK_TYPE_IPC_WAIT);
}

static rtError_t PollingSqDisable(const rtCqReport_t* logicCq, Stream* const failStm)
{
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = failStm->Device_();
    const uint32_t devId = dev->Id_();
    Driver* const devDrv = dev->Driver_();
    const uint32_t tsId = dev->DevGetTsId();
    uint32_t pollingCycleCnt = dev->GetDevProperties().sqDisableStatPollingCycleNum;
    pollingCycleCnt = (pollingCycleCnt == 0U) ? SQ_DISABLE_POLLING_CYCLE_COMMON_CNT : pollingCycleCnt;
    mmTimespec beginTimeSpec = mmGetTickCount();
    const uint64_t beginCnt = static_cast<uint64_t>(beginTimeSpec.tv_sec) * RT_MS_PER_S +
                              static_cast<uint64_t>(beginTimeSpec.tv_nsec) / RT_MS_TO_NS;
    const int32_t getSqTimeout =
        (failStm->GetSyncRemainTime() == -1) ? RT_GET_SQ_STATUS_TIMEOUT_TIME : (failStm->GetSyncRemainTime() * 1000);
    uint64_t cnt = 0U;
    uint32_t queryCnt = 0U;
    bool enable = true;
    while (true) {
        if ((cnt++ % pollingCycleCnt) == 0U) {
            queryCnt++;
            error = devDrv->GetSqEnable(devId, tsId, logicCq->sqId, enable);
            COND_PROC_RETURN_ERROR(
                error != RT_ERROR_NONE, error, failStm->SetStreamStatus(StreamStatus::ABNORMAL),
                "Failed to get sq enable, device_id=%u, stream_id=%d, retCode=%#x.", dev->Id_(), failStm->Id_(),
                static_cast<uint32_t>(error));
            if ((cnt % RT_QUERY_CNT_NUM) == 0U) {
                RT_LOG(RT_LOG_EVENT, "dev_id=%u, ts_id=%u, sq_id=%d, enable=%u", devId, tsId, logicCq->sqId, enable);
            }
            if (!enable) {
                RT_LOG(RT_LOG_WARNING, "sq is already disabled, stream_id=%d, queryCnt=%u.", failStm->Id_(), queryCnt);
                break;
            }
            COND_RETURN_ERROR(
                (dev->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT), RT_ERROR_DEVICE_TASK_ABORT,
                "stream is in device task abort status, device_id=%u, stream_id=%d", devId, failStm->Id_());
            COND_RETURN_ERROR(
                (failStm->GetAbortStatus() == RT_ERROR_STREAM_ABORT), RT_ERROR_STREAM_ABORT,
                "stream is in stream abort status, device_id=%u, stream_id=%d", devId, failStm->Id_());
            mmTimespec endTimeSpec = mmGetTickCount();
            const uint64_t endCnt = static_cast<uint64_t>(endTimeSpec.tv_sec) * 1000UL +
                                    static_cast<uint64_t>(endTimeSpec.tv_nsec) / RT_MS_TO_NS;
            const uint64_t count = (endCnt > beginCnt) ? (endCnt - beginCnt) : 0ULL;
            const int32_t spendTime = static_cast<int32_t>(count);
            if (spendTime > getSqTimeout) {
                failStm->SetStreamStatus(StreamStatus::ABNORMAL);
                RT_LOG(
                    RT_LOG_ERROR, "sq disable timeout, stream_id=%d, sync remainTime=%dms.", failStm->Id_(),
                    failStm->GetSyncRemainTime());
                return RT_ERROR_REPORT_TIMEOUT;
            }
        }
    }
    return RT_ERROR_NONE;
}

rtError_t StarsResumeRtsq(const rtCqReport_t* logicCq, const TaskInfo* const taskInfo)
{
    uint32_t offset = 1U; // skip the error sqe
    uint32_t head = 0U;
    Stream* const failStm = taskInfo->stream;

    if (((failStm->Flags() & RT_STREAM_DQS_CTRL) != 0U) || ((failStm->Flags() & RT_STREAM_DQS_INTER_CHIP) != 0U)) {
        return RT_ERROR_NONE;
    }

    // No error exists.
    if ((logicCq->errorType & RT_STARS_EXIST_ERROR) == 0U) {
        return RT_ERROR_NONE;
    }

    // Resume scheduling
    if (taskInfo->type == static_cast<uint16_t>(TS_TASK_TYPE_MODEL_EXECUTE)) {
        offset = 2U; // if model execute sqe, need skip model_execute and wait_end_graph sqe
    } else if (taskInfo->type == static_cast<uint16_t>(TS_TASK_TYPE_MODEL_SERIAL_SCHED_PREPROC)) {
        offset = 5U;
    } else if (taskInfo->type == static_cast<uint16_t>(TS_TASK_TYPE_MODEL_SERIAL_SCHED_NOTIFY_WAIT)) {
        offset = 4U;
    } else if (IsNeedMoveMultipleSteps(taskInfo->type)) {
        offset = taskInfo->sqeNum;
    } else {
        // no operation
    }

    rtError_t error = RT_ERROR_NONE;
    Device* const dev = failStm->Device_();
    const uint32_t devId = dev->Id_();
    Driver* const devDrv = dev->Driver_();
    const uint32_t tsId = dev->DevGetTsId();

    RT_LOG(RT_LOG_WARNING, "Begin to query sq status, stream_id=%d.", failStm->Id_());
    error = PollingSqDisable(logicCq, failStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to query the SQ disabled status in polling mode, retCode=%#x.", static_cast<uint32_t>(error));

    if (taskInfo->type == static_cast<uint16_t>(TS_TASK_TYPE_MULTIPLE_TASK)) {
        head = ((taskInfo->pos + taskInfo->sqeNum) % failStm->GetSqDepth());
    } else {
        head = ((static_cast<uint32_t>(logicCq->sqHead) + offset) % failStm->GetSqDepth());
    }
    COND_RETURN_ERROR(
        (dev->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT), RT_ERROR_DEVICE_TASK_ABORT,
        "stream is in device task abort status, device_id=%u, stream_id=%d", devId, failStm->Id_());
    COND_RETURN_ERROR(
        (failStm->GetAbortStatus() == RT_ERROR_STREAM_ABORT), RT_ERROR_STREAM_ABORT,
        "stream is in stream abort status, device_id=%u, stream_id=%d", devId, failStm->Id_());

    if (failStm->GetFailureMode() == ABORT_ON_FAILURE) {
        RT_LOG(
            RT_LOG_ERROR,
            "stop scheduling in abort failure mode: stream_id=%d, sq_id=%hu, sq_head=%hu"
            ", task_id=%hu, taskType=%s(%hu).",
            failStm->Id_(), logicCq->sqId, logicCq->sqHead, logicCq->sqHead, GetTaskDescByType(taskInfo->type),
            taskInfo->type);
        return RT_ERROR_NONE;
    }

    error = devDrv->SetSqHead(devId, tsId, static_cast<uint32_t>(logicCq->sqId), head);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "Failed to set sq head, stream_id=%d, sq_id=%hu, device_id=%u, retCode=%#x.",
        failStm->Id_(), logicCq->sqId, devId, static_cast<uint32_t>(error));

    error = devDrv->EnableSq(devId, tsId, static_cast<uint32_t>(logicCq->sqId));
    COND_PROC_RETURN_ERROR(
        error != RT_ERROR_NONE, error, failStm->SetStreamStatus(StreamStatus::ABNORMAL),
        "Failed to enable sq, stream_id=%d, sq_id=%hu, device_id=%u, retCode=%#x.", failStm->Id_(), logicCq->sqId,
        devId, static_cast<uint32_t>(error));

    RT_LOG(
        RT_LOG_WARNING, "Resume stream_id=%d, sq_id=%hu, sq_head=%hu, task_id=%hu, taskType=%hu, head=%u.",
        failStm->Id_(), logicCq->sqId, logicCq->sqHead, logicCq->sqHead, taskInfo->type, head);

    return RT_ERROR_NONE;
}

static bool ProcReportIsException(const rtCqReport_t& logicCq)
{
    if (static_cast<uint8_t>(logicCq.errorType & RT_STARS_EXIST_ERROR) == 0U) {
        return false;
    }

    rtStarsCqeSwStatus_t swStatus;
    swStatus.value = logicCq.errorCode;

    /* when error is  NOTIFY_WAIT, need check model_exec result */
    if (logicCq.sqeType == static_cast<uint8_t>(RT_DAVID_SQE_TYPE_NOTIFY_WAIT)) {
        if ((swStatus.modelExec.result == static_cast<uint16_t>(TS_STARS_MODEL_END_OF_SEQ)) ||
            (swStatus.modelExec.result == static_cast<uint16_t>(TS_STARS_MODEL_EXE_ABORT)) ||
            (swStatus.modelExec.result == static_cast<uint16_t>(TS_STARS_MODEL_AICPU_TIMEOUT)) ||
            (logicCq.errorCode == static_cast<uint32_t>(TS_ERROR_END_OF_SEQUENCE))) {
            return false;
        }
    }

    if (logicCq.sqeType == static_cast<uint8_t>(RT_DAVID_SQE_TYPE_AICPU_D)) {
        if ((swStatus.value >> RT_AICPU_ERROR_CODE_BIT_MOVE) == AE_END_OF_SEQUENCE) {
            return false;
        }
    }

    if ((logicCq.errorCode == static_cast<uint32_t>(TS_ERROR_AICORE_OVERFLOW)) ||
        (logicCq.errorCode == static_cast<uint32_t>(TS_ERROR_AIVEC_OVERFLOW)) ||
        (logicCq.errorCode == static_cast<uint32_t>(TS_ERROR_SDMA_OVERFLOW))) {
        return false;
    }

    return true;
}

static void ClearcMulTaskCqeNum(const uint8_t mulTaskCqeNum, TaskInfo* const repTask)
{
    TaskInfo* reportTask = repTask;
    if (mulTaskCqeNum == 0) {
        return;
    }
    for (uint8_t idx = 0; idx < (mulTaskCqeNum - static_cast<uint8_t>(1)); idx++) {
        reportTask->pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].receivePackage++;
    }

    const uint8_t cqeNum = GetMultipleTaskCqeNum(reportTask);
    for (uint8_t idx = 0; idx < cqeNum; idx++) {
        DecMultipleTaskCqeNum(reportTask);
    }
}

void ProcCqReportException(
    Device* const dev, rtCqReport_t& logicCq, TaskInfo* reportTask, uint16_t streamId, TaskInfo** outFaultTaskPtr)
{
    if (Runtime::Instance()->IsRuntimeExiting()) {
        RT_LOG(RT_LOG_WARNING, "Runtime is exiting, skip cqe processing.");
        return;
    }
    const uint16_t pos = logicCq.sqHead;
    const uint8_t errType = logicCq.errorType;
    const uint32_t errBit = (errType == 0U) ? UINT32_BIT_NUM : static_cast<uint32_t>(CTZ(errType));
    std::string errMsg = errBit < DavidCqeErrorDesc_.size() ? DavidCqeErrorDesc_[errBit] : "unknown";
    if (ProcReportIsException(logicCq)) {
        const uint32_t swStatus = logicCq.errorCode;
        PrintTaskErrorMsg(streamId, pos, logicCq, reportTask, errMsg);
        (void)dev->PrintStreamTimeoutSnapshotInfo();
        if (reportTask != nullptr) {
            TaskInfo* const faultTaskPtr = GetRealReportFaultTask(reportTask, static_cast<const void*>(&swStatus));
            if (outFaultTaskPtr != nullptr) {
                *outFaultTaskPtr = faultTaskPtr;
            }
            (void)dev->ProcDeviceErrorInfo(faultTaskPtr);
            Stream* const stm = reportTask->stream;
            const bool isSupportDecoupling = ((stm->Model_() != nullptr) && (stm->Model_()->IsSupportDecoupling()));
            if ((!reportTask->stream->IsSeparateSendAndRecycle()) && (!isSupportDecoupling)) {
                reportTask->stream->EnterFailureAbort();
            }
        } else {
            (void)dev->ProcDeviceErrorInfo();
        }
    } else if ((errType & (RT_STARS_EXIST_ERROR | RT_STARS_EXIST_WARNING)) != static_cast<uint8_t>(0U)) {
        // error bit indicates overflow of debug model or endofsquence here
        RT_LOG(
            RT_LOG_WARNING,
            "CQE warning, device_id=%u, stream_id=%u, pos=%hu, sqe_type=%u(%s), errType=%#x(%s), sqSwStatus=%#x.",
            dev->Id_(), streamId, pos, static_cast<uint32_t>(logicCq.sqeType), GetDavidSqeDescByType(logicCq.sqeType),
            errType, errMsg.c_str(), logicCq.errorCode);
    } else {
        // no operation
    }
}

static void SaveCurrCtxForRecycleThread(Device* const dev, uint32_t streamId)
{
    Stream* stm = nullptr;
    (void)dev->GetStreamSqCqManage()->GetStreamById(streamId, &stm);
    if ((stm != nullptr) && (stm->IsSeparateSendAndRecycle())) {
        Runtime::Instance()->SetInternalThreadContext(stm->Context_());
    }

    return;
}
// =================================================== static 函数区 ======================================== //

// ================================================== 对外出口区 ======================================== //
rtError_t ProcReport(
    Device* const dev, uint32_t streamId, const uint32_t syncPos, const uint32_t cnt, rtCqReport_t* const logicReport,
    bool& isFinished, bool& hasCqeReportErr, const LogicSq* const logicSq)
{
    bool isResumeRtsq = true;
    TaskInfo* reclaimTask = nullptr;
    rtCqReport_t reclaimCqReport = {};
    uint32_t targetTaskSn = 0xFFFFFFFFU; /* invalid value */
    for (uint32_t idx = 0U; idx < cnt; ++idx) {
        isResumeRtsq = true;
        rtCqReport_t& report = logicReport[idx];
        if (syncPos != UINT32_MAX) {
            TaskInfo* targetTask = GetTaskInfo(dev, streamId, syncPos);
            if (targetTask != nullptr) {
                targetTaskSn = targetTask->taskSn;
            }
        }
        const uint32_t pos = static_cast<uint32_t>(report.sqHead);
        // A5 CQE 的这两个字段拼成 taskSn，不是源 streamId/taskId；定位使用 sqId/sqHead。
        const uint32_t reportTaskSn =
            (static_cast<uint32_t>(report.taskId) << UINT16_BIT_NUM) | static_cast<uint32_t>(report.streamId);
        RT_LOG(
            RT_LOG_INFO,
            "Get logic report: cnt=%u, idx=%u, stream_id=%hu, report_pos=%u, sync_pos=%u,"
            " sqe_type=%u, sq_head=%u, target_task_sn=%u, report_task_sn=%u, retCode=%#x, errType=%#x.",
            cnt, idx, streamId, pos, syncPos, static_cast<uint32_t>(report.sqeType), report.sqHead, targetTaskSn,
            reportTaskSn, report.errorCode, report.errorType);

        SaveCurrCtxForRecycleThread(dev, streamId);
        if (static_cast<uint8_t>(report.errorType & RT_STARS_EXIST_ERROR) != 0U) {
            hasCqeReportErr = true;
        }

        TaskInfo* reportTask = nullptr;
        if (logicSq != nullptr) {
            (void)GetTaskInfoByRtsq(dev, report.sqId, pos, reportTask);
        } else {
            reportTask = GetTaskInfo(dev, streamId, pos, true);
        }
        if (unlikely(reportTask == nullptr)) {
            RT_LOG(
                RT_LOG_WARNING, "GetTask error, device_id=%u, stream_id=%u, sq_id=%hu, sq_head=%hu.", dev->Id_(),
                streamId, report.sqId, report.sqHead);
            ProcCqReportException(dev, report, nullptr, streamId);
            isFinished = ((report.sqHead == syncPos) && (targetTaskSn == reportTaskSn)) ? true : isFinished;
            continue;
        }

        RT_LOG(
            RT_LOG_INFO, "taskType=" RT_ENUM_LOG_FORMAT("%u") ".",
            RT_ENUM_LOG_VALUE(static_cast<uint32_t>(reportTask->type), RT_ENUM_LOG_NAME(reportTask->typeName)));
        CaptureModel* const captureModel = dynamic_cast<CaptureModel*>(reportTask->stream->Model_());
        const bool isExceptionFlag = ProcReportIsException(report);
        if ((captureModel != nullptr) && (!isExceptionFlag)) {
            [[maybe_unused]] const uint8_t sqeType = report.sqeType;
            RT_LOG(
                RT_LOG_INFO,
                "Receive capture model CQE, device_id=%u, model_id=%u, stream_id=%d, task_id=%hu, "
                "task_type=" RT_ENUM_LOG_FORMAT("%u") ", sq_head=%hu, sqe_type=" RT_ENUM_LOG_FORMAT(
                    "%u") ", err_type=%#x, err_code=%#x.",
                dev->Id_(), captureModel->Id_(), reportTask->stream->Id_(), reportTask->id,
                RT_ENUM_LOG_VALUE(static_cast<uint32_t>(reportTask->type), RT_ENUM_LOG_NAME(reportTask->typeName)),
                report.sqHead, RT_ENUM_LOG_VALUE(static_cast<uint32_t>(sqeType), DavidSqeTypeToString(sqeType)),
                report.errorType, report.errorCode);
            captureModel->ProcessExternalRecordNormalCqe(reportTask, report);
            isFinished = false;
            hasCqeReportErr = false;
            continue;
        }
        if (isExceptionFlag) {
            PopTaskUpdateItemsOnCqe(reportTask);
        }
        if ((reportTask->type == TS_TASK_TYPE_MULTIPLE_TASK) && (reportTask->sqeNum > 1U)) {
            if (CompleteProcMultipleTaskReport(reportTask, report)) {
                rtCqReport_t cqReport = report;
                GetMultipleTaskCqeErrorInfo(reportTask, cqReport.sqeType, cqReport.errorType, cqReport.errorCode);
                ProcLogicCqReport(dev, cqReport, reportTask);
                reclaimCqReport = cqReport;
                reclaimTask = reportTask;
                isFinished = ((report.sqHead == syncPos) && (targetTaskSn == reportTaskSn)) ? true : isFinished;
            } else if (report.sqeType == RT_DAVID_SQE_TYPE_JPEGD) {
                DavinciMultiTaskInfo* davinciMultiTaskInfo = &(reportTask->u.davinciMultiTaskInfo);
                isResumeRtsq = !(davinciMultiTaskInfo->hasUnderstudyTask);
            }
        } else {
            if (!ProcReportIsDvppErrorAndRetry(report, reportTask)) {
                ProcLogicCqReport(dev, report, reportTask);
                reclaimCqReport = report;
                reclaimTask = reportTask;
                isFinished = ((report.sqHead == syncPos) && (targetTaskSn == reportTaskSn)) ? true : isFinished;
            }
        }
    }

    Stream* const stream = (reclaimTask != nullptr) ? reclaimTask->stream : nullptr;
    if ((stream != nullptr) && stream->GetBindFlag() && (stream->Model_() != nullptr) &&
        (stream->Model_()->IsSupportDecoupling())) {
        return RT_ERROR_NONE;
    }

    // must confirm that the cq reply is order-preserving. confirmed with ts-drv
    if ((reclaimTask != nullptr) && (isResumeRtsq)) {
        (void)StarsResumeRtsq(&reclaimCqReport, reclaimTask); // resume rtsq when error happens
    }
    if (dev->GetHasTaskError()) {
        dev->SetHasTaskError(false);
        dev->SetMonitorExitFlag(false);
    }
    return RT_ERROR_NONE;
}

static void StarsCqeReceive(const Device* const dev, const rtCqReport_t& logicCq, TaskInfo* const runTask)
{
    runTask->pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].receivePackage++;
    SetStarsResult(runTask, logicCq);
    Complete(runTask, dev->Id_());

    if ((ProcReportIsException(logicCq)) && (runTask->stream->IsSeparateSendAndRecycle())) {
        runTask->stream->EnterFailureAbort();
    }

    runTask->isCqeNeedConcern = false;
    runTask->stream->SetNeedRecvCqeFlag(false);
}

void ProcLogicCqReport(Device* const dev, rtCqReport_t& logicCq, TaskInfo* reportTask)
{
    if (unlikely(reportTask == nullptr)) {
        RT_LOG(RT_LOG_WARNING, "task is null, sq_id=%hu, sq_head=%hu.", logicCq.sqId, logicCq.sqHead);
        return;
    }
    Stream* const stream = reportTask->stream;
    const uint16_t streamId = stream->Id_();
    const uint16_t pos = logicCq.sqHead;
    const uint16_t sqId = logicCq.sqId;

    TaskInfo* faultTaskPtr = nullptr;
    ProcCqReportException(dev, logicCq, reportTask, streamId, &faultTaskPtr);
    const tsTaskType_t taskType = reportTask->type;
    RT_LOG(
        RT_LOG_DEBUG,
        "RTS_DRIVER: report receive, stream_id=%hu, pos=%hu, sq_id=%hu, sq_head=%hu, "
        "task_type=%hu(%s).",
        streamId, pos, sqId, logicCq.sqHead, static_cast<uint16_t>(taskType), reportTask->typeName);

    // Record timeout before StarsCqeReceive overwrites the fault task error code.
    AicpuTimeoutManager::UpdateAicpuTimeoutStateOnCqeReport(dev, logicCq, reportTask, faultTaskPtr);
    if (stream->GetBindFlag() && (stream->Model_() != nullptr) && (stream->Model_()->IsSupportDecoupling())) {
        return ProcErrorInfoForModelTask(logicCq, ProcReportIsException(logicCq), reportTask);
    }

    reportTask->error = 0U;
    StarsCqeReceive(dev, logicCq, reportTask);

    // Set error device status
    if (dev->GetHasTaskError()) {
        dev->SetMonitorExitFlag(true);
        (void)Runtime::Instance()->SetWatchDogDevStatus(dev, RT_DEVICE_STATUS_ABNORMAL);
    }

    return;
}

bool CompleteProcMultipleTaskReport(TaskInfo* const workTask, const rtCqReport_t& report)
{
    TaskInfo* const reportTask = workTask;
    const uint8_t mulTaskCqeNum = GetMultipleTaskCqeNum(reportTask);
    DecMultipleTaskCqeNum(reportTask);

    const uint8_t ret = GetStarsDefinedErrCode(report.errorType);
    RT_LOG(
        RT_LOG_DEBUG, "Get stars defined retCode=%hhu, sqe_type=%hhu, stream_id=%d, task_id=%u.", ret, report.sqeType,
        workTask->stream->Id_(), report.sqHead);
    SetMultipleTaskCqeErrorInfo(reportTask, report.sqeType, report.errorType, report.errorCode);

    constexpr uint8_t targetType = RT_DAVID_SQE_TYPE_AICPU_D;
    /* Terminate the subsequent CQ execution when the aicpu task fails. */
    if ((GetMultipleTaskCqeNum(reportTask) > 0U) && (report.sqeType == targetType) && (ret != 0)) {
        RT_LOG(
            RT_LOG_WARNING, "RT_STARS_SQE_TYPE_AICPU ERROR DecMultipleTaskCqeNum = %u.",
            GetMultipleTaskCqeNum(reportTask));
        ClearcMulTaskCqeNum(mulTaskCqeNum, workTask);
    }

    if (GetMultipleTaskCqeNum(reportTask) > 0U) {
        RT_LOG(
            RT_LOG_WARNING, "GetMultipleTaskCqeNum = %u, then incRecvPkg.",
            static_cast<uint32_t>(GetMultipleTaskCqeNum(reportTask)));
        reportTask->pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].receivePackage++;
        return false;
    }

    return true;
}

// ================================================== 对外出口区 ======================================== //
} // namespace runtime
} // namespace cce
