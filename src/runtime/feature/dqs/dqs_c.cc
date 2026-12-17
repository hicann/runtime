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
#include "enum_desc.hpp"
#include "dqs_c.hpp"

#include "task_david.hpp"
#include "error_message_manage.hpp"
#include "inner_thread_local.hpp"
#include "stream_with_dqs.hpp"
#include "dqs_task_info.hpp"
#include "tsch_cmd.h"
#include "ioctl_utils.hpp"

namespace cce {
namespace runtime {

constexpr uint8_t ADSPC_CQE_SIZE = 32U;
constexpr uint8_t ADSPC_CQ_DEPTH = 8U;

using DqsTaskInitFunc = rtError_t (*)(TaskInfo* taskInfo, const Stream* const stream, const DqsTaskConfig* const cfg);
using DqsInterChipTaskInitFunc = rtError_t (*)(TaskInfo*, const uint32_t, const DqsInterChipTaskType);
using DqsLaunchTaskFunc = rtError_t (*)(Stream* const, const rtDqsTaskCfg_t* const);

struct DqsTaskInitInfo {
    const char_t* taskDesc;
    DqsTaskInitFunc taskInitFunc;
};

struct DqsInterChipTaskInitInfo {
    const char_t* taskDesc;
    DqsInterChipTaskInitFunc taskInitFunc;
};

static std::map<rtDqsTaskType, DqsTaskInitInfo> DQS_TASK_INIT_FUNC = {
    {RT_DQS_TASK_DEQUEUE, {"dqs dequeue task", &DqsDequeueTaskInit}},
    {RT_DQS_TASK_ENQUEUE, {"dqs enqueue task ", &DqsEnqueueTaskInit}},
    {RT_DQS_TASK_ZERO_COPY, {"dqs zero copy task", &DqsZeroCopyTaskInit}},
    {RT_DQS_TASK_FREE, {"dqs mbuf free task", &DqsMbufFreeTaskInit}},
    {RT_DQS_TASK_SCHED_END, {"dqs sched end task", &DqsSchedEndTaskInit}},
    {RT_DQS_TASK_PREPARE_OUT, {"dqs prepare out task", &DqsPrepareTaskInit}},
    {RT_DQS_TASK_ADSPC, {"dqs adspc task", &DqsAdspcTaskInit}},
    {RT_DQS_TASK_CONDITION_COPY, {"dqs condition copy task", &DqsConditionCopyTaskInit}},
    {RT_DQS_TASK_FRAME_ALIGN, {"dqs frame align task", &DqsFrameAlignTaskInit}},
};

static std::map<DqsInterChipTaskType, DqsInterChipTaskInitInfo> DQS_INTER_CHIP_TASK_INIT_FUNC = {
    {DqsInterChipTaskType::DQS_INTER_CHIP_TASK_PREPROC, {"dqs inter-chip pre-proc task", &DqsInterChipPreProcTaskInit}},
    {DqsInterChipTaskType::DQS_INTER_CHIP_TASK_MEMCPY_MBUF_HEAD,
     {"dqs inter-chip memcpy mbuf head task", &DqsInterChipMemcpyTaskInit}},
    {DqsInterChipTaskType::DQS_INTER_CHIP_TASK_MEMCPY_MBUF_DATA,
     {"dqs inter-chip memcpy mbuf data task", &DqsInterChipMemcpyTaskInit}},
    {DqsInterChipTaskType::DQS_INTER_CHIP_TASK_POSTPROC,
     {"dqs inter-chip post-proc task", &DqsInterChipPostProcTaskInit}},
    {DqsInterChipTaskType::DQS_INTER_CHIP_TASK_NOP, {"dqs inter-chip nop task", &DqsInterChipNopTaskInit}},
};

static inline rtError_t GetDqsTaskInitInfo(const rtDqsTaskType type, DqsTaskInitInfo** taskInitInfo)
{
    const auto iter = DQS_TASK_INIT_FUNC.find(type);
    COND_RETURN_ERROR_MSG_INNER(
        iter == DQS_TASK_INIT_FUNC.end(), RT_ERROR_INVALID_VALUE, "type=UNKNOWN(%d) is invalid", type);

    *taskInitInfo = &(iter->second);

    return RT_ERROR_NONE;
}

static inline rtError_t GetDqsInterChipTaskInitInfo(
    const DqsInterChipTaskType type, DqsInterChipTaskInitInfo** taskInitInfo)
{
    const auto iter = DQS_INTER_CHIP_TASK_INIT_FUNC.find(type);
    COND_RETURN_ERROR_MSG_INNER(
        iter == DQS_INTER_CHIP_TASK_INIT_FUNC.end(), RT_ERROR_INVALID_VALUE, "type=UNKNOWN(%d) is invalid",
        static_cast<int32_t>(type));

    *taskInitInfo = &(iter->second);

    return RT_ERROR_NONE;
}

void RollbackAndRecycle(TaskInfo* task, Stream* const stm, uint32_t pos)
{
    TaskUnInitProc(task);
    TaskRollBack(stm, pos);
    stm->StreamUnLock();

    return;
}

static rtError_t SendAccSubscribeInfo(
    StreamWithDqs* const streamWithDqs, const uint8_t queNum, uint32_t notifyId, const uint16_t* queIdArray,
    bool isCntNotify)
{
    stars_ioctl_cmd_args_t args = {};
    stars_queue_subscribe_acc_param_t param = {};
    param.op_type = 0U; // create
    param.ts_id = static_cast<uint8_t>(streamWithDqs->Device_()->DevGetTsId());
    param.stream_id = static_cast<uint8_t>(streamWithDqs->Id_());
    param.count = queNum;
    if (isCntNotify) {
        for (uint32_t i = 0U; i < queNum; i++) {
            param.notify_list[i].queue_id = *(queIdArray + i);
            param.notify_list[i].notify_id = static_cast<uint16_t>(notifyId);
        }
    } else {
        param.notify_list[0].queue_id = *queIdArray;
        param.notify_list[0].notify_id = static_cast<uint16_t>(notifyId);
    }

    args.input_ptr = &param;
    args.input_len = sizeof(stars_queue_subscribe_acc_param_t);
    args.output_len = 0U;

    const rtError_t error = IoctlUtil::GetInstance().IoctlByCmd(STARS_IOCTL_CMD_ACC_SUBSCRIBE_QUEUE, &args);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "ioctl failed, cmd=%#x, retCode=%#x", STARS_IOCTL_CMD_ACC_SUBSCRIBE_QUEUE,
        static_cast<uint32_t>(error));
    streamWithDqs->SetAccSubInfo(param);
    RT_LOG(
        RT_LOG_INFO, "ioctl success, cmd=" RT_ENUM_LOG_FORMAT("%u"),
        RT_ENUM_LOG_VALUE(
            static_cast<uint32_t>(STARS_IOCTL_CMD_ACC_SUBSCRIBE_QUEUE), "STARS_IOCTL_CMD_ACC_SUBSCRIBE_QUEUE"));

    return RT_ERROR_NONE;
}

static rtError_t DqsNotifyWaitCreate(StreamWithDqs* const streamWithDqs, bool& createdFlag)
{
    rtError_t error = RT_ERROR_NONE;
    NULL_PTR_RETURN(streamWithDqs, RT_ERROR_INVALID_VALUE);

    Notify* notify = RtPtrToUnConstPtr<Notify*>(streamWithDqs->GetDqsNotify());
    if (notify == nullptr) {
        notify = new (std::nothrow) Notify(streamWithDqs->Device_()->Id_(), streamWithDqs->Device_()->DevGetTsId());
        COND_RETURN_ERROR_MSG_CALL(
            ERR_MODULE_SYSTEM, notify == nullptr, RT_ERROR_NOTIFY_NEW, "Notify create failed, new notify failed.");

        notify->SetNotifyFlag(RT_NOTIFY_DEFAULT);
        error = notify->Setup();
        ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(notify);
                                    , "Notify setup failed, retCode=%#x.", static_cast<uint32_t>(error));

        error = NtyWait(notify, streamWithDqs, MAX_UINT32_NUM);
        ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(notify); streamWithDqs->SetDqsNotify(nullptr);
                                    , "Notify wait failed, retCode=%#x.", static_cast<uint32_t>(error));

        streamWithDqs->SetDqsNotify(notify);
    } else {
        createdFlag = true;
    }

    return error;
}

static rtError_t DqsCountNotifyWaitCreate(StreamWithDqs* const streamWithDqs, bool& createdFlag)
{
    rtError_t error = RT_ERROR_NONE;
    NULL_PTR_RETURN(streamWithDqs, RT_ERROR_INVALID_VALUE);

    CountNotify* cntNotify = RtPtrToUnConstPtr<CountNotify*>(streamWithDqs->GetDqsCountNotify());
    if (cntNotify == nullptr) {
        cntNotify =
            new (std::nothrow) CountNotify(streamWithDqs->Device_()->Id_(), streamWithDqs->Device_()->DevGetTsId());
        COND_RETURN_ERROR_MSG_CALL(
            ERR_MODULE_SYSTEM, cntNotify == nullptr, RT_ERROR_NOTIFY_NEW,
            "Count Notify create failed, new Count Notify failed.");

        cntNotify->SetNotifyFlag(RT_NOTIFY_DEFAULT);
        error = cntNotify->Setup();
        ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(cntNotify);
                                    , "Count Notify setup failed, retCode=%#x.", static_cast<uint32_t>(error));

        rtCntNtyWaitInfo_t winfo = {WAIT_BIGGER_MODE, 0U, UINT32_MAX, false, {0U, 0U, 0U}};
        error = cntNotify->Wait(streamWithDqs, &winfo);
        ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(cntNotify); streamWithDqs->SetDqsCountNotify(nullptr);
                                    , "Count Notify wait failed, retCode=%#x.", static_cast<uint32_t>(error));

        streamWithDqs->SetDqsCountNotify(cntNotify);
    } else {
        createdFlag = true;
    }

    return error;
}

static rtError_t DqsNotifyWait(Stream* const stm)
{
    rtError_t error;
    StreamWithDqs* streamWithDqs = dynamic_cast<StreamWithDqs*>(stm);
    NULL_PTR_RETURN(streamWithDqs, RT_ERROR_INVALID_VALUE);

    stars_dqs_ctrl_space_t* ctrlSpacePtr = streamWithDqs->GetDqsCtrlSpace();
    NULL_PTR_RETURN_MSG(ctrlSpacePtr, RT_ERROR_INVALID_VALUE);
    const uint8_t queNum = ctrlSpacePtr->input_queue_num;
    if ((queNum == 0U) || (queNum > RT_DQS_MAX_INPUT_QUEUE_NUM)) {
        RT_LOG(RT_LOG_ERROR, "invalid acc subscribe count(%u), should be (0, %u]", queNum, RT_DQS_MAX_INPUT_QUEUE_NUM);
        return RT_ERROR_INVALID_VALUE;
    }

    CountNotify* cntNotify = nullptr;
    Notify* notify = nullptr;
    uint32_t notifyId = 0U;
    bool isCntNotify = false;
    bool createdFlag = false;

    if (queNum > 1U) {
        isCntNotify = true;
        error = DqsCountNotifyWaitCreate(streamWithDqs, createdFlag);
        ERROR_RETURN(error, "Dqs cnt notify wait failed, retCode=%#x.", static_cast<uint32_t>(error));
        cntNotify = RtPtrToUnConstPtr<CountNotify*>(streamWithDqs->GetDqsCountNotify());
        notifyId = cntNotify->GetCntNotifyId();
    } else {
        error = DqsNotifyWaitCreate(streamWithDqs, createdFlag);
        ERROR_RETURN(error, "Dqs notify wait failed, retCode=%#x.", static_cast<uint32_t>(error));
        notify = RtPtrToUnConstPtr<Notify*>(streamWithDqs->GetDqsNotify());
        notifyId = notify->GetNotifyId();
    }

    if (createdFlag == false) {
        // send notifyId and queId to kernel space
        error = SendAccSubscribeInfo(streamWithDqs, queNum, notifyId, ctrlSpacePtr->input_queue_ids, isCntNotify);
        if (isCntNotify) {
            ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(cntNotify); streamWithDqs->SetDqsCountNotify(nullptr);
                                        , "Send stars ioctl failed, retCode=%#x.", static_cast<uint32_t>(error));
        } else {
            ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(notify); streamWithDqs->SetDqsNotify(nullptr);
                                        , "Send stars ioctl failed, retCode=%#x.", static_cast<uint32_t>(error));
        }
    }

    return RT_ERROR_NONE;
}

static rtError_t LaunchDqsTaskByType(
    const rtDqsTaskType type, Stream* const stm, const DqsTaskConfig* const cfg = nullptr)
{
    DqsTaskInitInfo* taskInitInfo = nullptr;
    rtError_t error = GetDqsTaskInitInfo(type, &taskInitInfo);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) || (taskInitInfo == nullptr), error, "get dqs task init info failed, retCode=%#x",
        static_cast<uint32_t>(error));

    const int32_t streamId = stm->Id_();
    RT_LOG(RT_LOG_INFO, "taskDesc=%s, streamId=%d.", taskInitInfo->taskDesc, streamId);
    TaskInfo* task = nullptr;
    error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check if task can be sent, streamId=%d, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    uint32_t pos = RT_DEFAULT_POS;
    Stream* dstStm = stm;
    stm->StreamLock();
    task = stm->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        task == nullptr, error, stm->StreamUnLock(), "streamId=%d alloc taskDesc=%s failed, retCode=%#x.", streamId,
        taskInitInfo->taskDesc, static_cast<uint32_t>(error));
    pos = task->id;
    dstStm = task->stream;

    error = taskInitInfo->taskInitFunc(task, stm, cfg);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackAndRecycle(task, dstStm, pos), "taskDesc=%s init failed, streamId=%d, retCode=%#x.",
        taskInitInfo->taskDesc, streamId, static_cast<uint32_t>(error));

    error = DavidSendTask(task, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackAndRecycle(task, dstStm, pos), "taskDesc=%s submit failed, streamId=%d, retCode=%#x.",
        taskInitInfo->taskDesc, streamId, static_cast<uint32_t>(error));
    stm->StreamUnLock();

    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), task->taskSn);

    return error;
}

static rtError_t LaunchDqsInterChipTaskByType(
    Stream* const stm, const uint32_t blockIdx, const DqsInterChipTaskType type)
{
    DqsInterChipTaskInitInfo* taskInitInfo = nullptr;
    rtError_t error = GetDqsInterChipTaskInitInfo(type, &taskInitInfo);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) || (taskInitInfo == nullptr), error, "get dqs task init info failed, retCode=%#x",
        static_cast<uint32_t>(error));

    const int32_t streamId = stm->Id_();
    RT_LOG(RT_LOG_INFO, "taskDesc=%s, streamId=%d.", taskInitInfo->taskDesc, streamId);
    TaskInfo* task = nullptr;
    error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check if task can be sent, streamId=%d, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    uint32_t pos = RT_DEFAULT_POS;
    Stream* dstStm = stm;
    stm->StreamLock();
    task = stm->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        task == nullptr, error, stm->StreamUnLock(), "streamId=%d alloc taskDesc=%s failed, retCode=%#x.", streamId,
        taskInitInfo->taskDesc, static_cast<uint32_t>(error));
    pos = task->id;
    dstStm = task->stream;

    error = taskInitInfo->taskInitFunc(task, blockIdx, type);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackAndRecycle(task, dstStm, pos), "taskDesc=%s init failed, streamId=%d, retCode=%#x.",
        taskInitInfo->taskDesc, streamId, static_cast<uint32_t>(error));

    error = DavidSendTask(task, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackAndRecycle(task, dstStm, pos), "taskDesc=%s submit failed, streamId=%d, retCode=%#x.",
        taskInitInfo->taskDesc, streamId, static_cast<uint32_t>(error));
    stm->StreamUnLock();

    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), task->taskSn);

    return error;
}

static rtError_t InterChipDqsTaskInit(Stream* const stream)
{
    rtError_t result = RT_ERROR_NONE;
    // 8: inter chip rtsq drops 8 tasks to sink all needed task. 4: 4 task in one group
    const uint32_t grpCnt = ((stream->Device_()->GetDevProperties().rtsqDepth - 8U) / 4U);
    RT_LOG(RT_LOG_INFO, "Init inter-chip dqs tasks for streamId: %d, grpCnt=%u", stream->Id_(), grpCnt);

    for (uint32_t groupIdx = 0U; groupIdx < grpCnt; groupIdx++) {
        result = LaunchDqsInterChipTaskByType(stream, groupIdx, DqsInterChipTaskType::DQS_INTER_CHIP_TASK_PREPROC);
        ERROR_RETURN(
            result, "Init pre-proc task failed for groupIdx=%u, ret=%#x", groupIdx, static_cast<uint32_t>(result));

        result =
            LaunchDqsInterChipTaskByType(stream, groupIdx, DqsInterChipTaskType::DQS_INTER_CHIP_TASK_MEMCPY_MBUF_HEAD);
        ERROR_RETURN(
            result, "Init memcpy head task failed for groupIdx=%u, ret=%#x", groupIdx, static_cast<uint32_t>(result));

        result =
            LaunchDqsInterChipTaskByType(stream, groupIdx, DqsInterChipTaskType::DQS_INTER_CHIP_TASK_MEMCPY_MBUF_DATA);
        ERROR_RETURN(
            result, "Init memcpy data task failed for groupIdx=%u, ret=%#x", groupIdx, static_cast<uint32_t>(result));

        result = LaunchDqsInterChipTaskByType(stream, groupIdx, DqsInterChipTaskType::DQS_INTER_CHIP_TASK_POSTPROC);
        ERROR_RETURN(
            result, "Init post-proc task failed for groupIdx=%u, ret=%#x", groupIdx, static_cast<uint32_t>(result));
    }

    // add nop task
    result = LaunchDqsInterChipTaskByType(stream, 0U, DqsInterChipTaskType::DQS_INTER_CHIP_TASK_NOP);
    ERROR_RETURN(result, "Init nop task failed, ret=%#x", static_cast<uint32_t>(result));

    RT_LOG(RT_LOG_INFO, "Init inter-chip dqs tasks successfully for streamId: %d, grpCnt=%u", stream->Id_(), grpCnt);
    return RT_ERROR_NONE;
}

static rtError_t DqsTaskSchedConfig(const rtDqsSchedCfg_t* const cfg, Stream* const stm)
{
    StreamWithDqs* streamWithDqs = dynamic_cast<StreamWithDqs*>(stm);
    NULL_PTR_RETURN(streamWithDqs, RT_ERROR_INVALID_VALUE);
    const rtError_t ret = streamWithDqs->SetDqsSchedCfg(cfg);
    ERROR_RETURN(ret, "set stream ctrl space info failed, ret=%#x.", static_cast<uint32_t>(ret));

    return RT_ERROR_NONE;
}

// task cfg check
static rtError_t DqsSchedConfigCheck(const rtDqsSchedCfg_t* const cfg)
{
    // type check
    const uint8_t type = cfg->type;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (type != RT_DQS_SCHED_TYPE_DSS) && (type != RT_DQS_SCHED_TYPE_NN) && (type != RT_DQS_SCHED_TYPE_VPC),
        RT_ERROR_INVALID_VALUE, "Verifying the validity of the task scheduling configuration",
        DqsSchedTypeToString(type), "type",
        RtFmtMsg(
            "[%u, %u]", static_cast<uint32_t>(RT_DQS_SCHED_TYPE_NN), static_cast<uint32_t>(RT_DQS_SCHED_TYPE_DSS)));

    // inputQueueNum check
    const uint8_t inQueNum = cfg->inputQueueNum;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (inQueNum <= 0U) || (inQueNum > RT_DQS_MAX_INPUT_QUEUE_NUM), RT_ERROR_INVALID_VALUE,
        "Verifying the validity of the task scheduling configuration", inQueNum, "inputQueueNum",
        RtFmtMsg("(0, %u]", static_cast<uint32_t>(RT_DQS_MAX_INPUT_QUEUE_NUM)));

    // outputQueueNum check
    const uint8_t outQueNum = cfg->outputQueueNum;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (type != RT_DQS_SCHED_TYPE_DSS) && ((outQueNum <= 0U) || (outQueNum > RT_DQS_MAX_OUTPUT_QUEUE_NUM)),
        RT_ERROR_INVALID_VALUE, "Verifying the validity of the task scheduling configuration", outQueNum,
        "outputQueueNum", RtFmtMsg("(0, %u]", static_cast<uint32_t>(RT_DQS_MAX_OUTPUT_QUEUE_NUM)));

    return RT_ERROR_NONE;
}

static rtError_t DqsZeroCopyTaskCfgCheck(const rtDqsZeroCopyCfg_t* const cfg)
{
    const rtDqsZeroCopyType copyType = cfg->copyType;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (copyType != RT_DQS_ZERO_COPY_INPUT) && (copyType != RT_DQS_ZERO_COPY_OUTPUT), RT_ERROR_INVALID_VALUE,
        "Checking the configuration validity of the DQS zero-copy task",
        RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(copyType)), "copyType", "[0, 1]");

    const rtDqsZeroCopyAddrOrderType copyOrderType = cfg->cpyAddrOrder;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (copyOrderType != RT_DQS_ZERO_COPY_ADDR_ORDER_LOW32_FIRST) &&
            (copyOrderType != RT_DQS_ZERO_COPY_ADDR_ORDER_HIGH32_FIRST),
        RT_ERROR_INVALID_VALUE, "Checking the configuration validity of the DQS zero-copy task",
        RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(copyOrderType)), "copyOrderType", "[0, 1]");

    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        cfg->count, "Checking the configuration validity of the DQS zero-copy task")
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        cfg->dest, RT_ERROR_INVALID_VALUE, "Checking the configuration validity of the DQS zero-copy task");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        cfg->offset, RT_ERROR_INVALID_VALUE, "Checking the configuration validity of the DQS zero-copy task");

    return RT_ERROR_NONE;
}

static rtError_t DqsAdspcTaskCfgCheck(const rtDqsAdspcTaskCfg_t* const cfg)
{
    constexpr const char_t* funcDesc = "Checking the configuration validity of the DQS cross-chip solver (ADSPC) task";
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(cfg, RT_ERROR_INVALID_VALUE, funcDesc);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        cfg->cqeSize != ADSPC_CQE_SIZE, RT_ERROR_INVALID_VALUE, funcDesc, cfg->cqeSize, std::to_string(ADSPC_CQE_SIZE));

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        cfg->cqDepth != ADSPC_CQ_DEPTH, RT_ERROR_INVALID_VALUE, funcDesc, cfg->cqDepth, std::to_string(ADSPC_CQ_DEPTH));

    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(cfg->cqeBaseAddr, funcDesc);
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(cfg->cqeCopyAddr, funcDesc);

    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(cfg->cqHeadRegAddr, funcDesc);
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(cfg->cqTailRegAddr, funcDesc);

    return RT_ERROR_NONE;
}

static rtError_t DqsConditionCopyTaskCfgCheck(const rtDqsConditionCopyCfg_t* const cfg)
{
    [[maybe_unused]] constexpr const char_t* funcDesc =
        "Checking the configuration validity of the DQS conditional copy task";
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(cfg, RT_ERROR_INVALID_VALUE, funcDesc);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(cfg->condition, RT_ERROR_INVALID_VALUE, funcDesc);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(cfg->dst, RT_ERROR_INVALID_VALUE, funcDesc);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(cfg->src, RT_ERROR_INVALID_VALUE, funcDesc);
    COND_PROC_RETURN_AND_MSG_OUTER(
        cfg->cnt == 0U, RT_ERROR_INVALID_VALUE, ErrorCode::EE1003,
        RT_LOG(RT_LOG_ERROR, "cnt is 0 bytes, but it must be a positive multiple of 8 bytes."), funcDesc, cfg->cnt,
        "cnt", "a positive multiple of 8 bytes");

    COND_PROC_RETURN_AND_MSG_OUTER(
        (RtPtrToValue(cfg->dst) % 8ULL) != 0ULL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1003,
        RT_LOG(RT_LOG_ERROR, "dstAddr must be 8-byte aligned, but the actual address is %p.", cfg->dst), funcDesc,
        RtFmtMsg("%#" PRIx64, RtPtrToValue(cfg->dst)), "dst", "an 8-byte-aligned address");
    COND_PROC_RETURN_AND_MSG_OUTER(
        (RtPtrToValue(cfg->src) % 8ULL) != 0ULL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1003,
        RT_LOG(RT_LOG_ERROR, "srcAddr must be 8-byte aligned, but the actual address is %p.", cfg->src), funcDesc,
        RtFmtMsg("%#" PRIx64, RtPtrToValue(cfg->src)), "src", "an 8-byte-aligned address");
    COND_PROC_RETURN_AND_MSG_OUTER(
        (cfg->cnt % 8ULL) != 0ULL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1003,
        RT_LOG(RT_LOG_ERROR, "cnt must be a multiple of 8 bytes, but the actual value is %" PRIu64 " bytes.", cfg->cnt),
        funcDesc, RtFmtMsg("%" PRIu64 " bytes", cfg->cnt), "cnt", "a multiple of 8 bytes");
    COND_PROC_RETURN_AND_MSG_OUTER(
        (cfg->cnt > cfg->destMax), RT_ERROR_INVALID_VALUE, ErrorCode::EE1003,
        RT_LOG(
            RT_LOG_ERROR, "cnt (%" PRIu64 " bytes) exceeds destination buffer capacity (%" PRIu64 " bytes)", cfg->cnt,
            cfg->destMax),
        funcDesc, RtFmtMsg("%" PRIu64 " bytes", cfg->cnt), "cnt",
        RtFmtMsg("at most %" PRIu64 " bytes, as specified by destMax", cfg->destMax));
    COND_PROC_RETURN_AND_MSG_OUTER(
        (cfg->cnt > DQS_CONDITION_COPY_SIZE_MAX), RT_ERROR_INVALID_VALUE, ErrorCode::EE1003,
        RT_LOG(
            RT_LOG_ERROR, "cnt (%" PRIu64 " bytes) exceeds maximum limit (%" PRIu64 " bytes)", cfg->cnt,
            DQS_CONDITION_COPY_SIZE_MAX),
        funcDesc, RtFmtMsg("%" PRIu64 " bytes", cfg->cnt), "cnt",
        RtFmtMsg("at most %" PRIu64 " bytes", DQS_CONDITION_COPY_SIZE_MAX));

    return RT_ERROR_NONE;
}

static rtError_t DqsLaunchSchedConfig(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        taskCfg->cfg, RT_ERROR_INVALID_VALUE, "Starting a DQS scheduling configuration task");
    const rtError_t ret = DqsSchedConfigCheck(RtPtrToPtr<rtDqsSchedCfg_t*>(taskCfg->cfg));
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    return DqsTaskSchedConfig(RtPtrToPtr<const rtDqsSchedCfg_t*>(taskCfg->cfg), stm);
}

static rtError_t DqsLaunchZeroCopyTask(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(taskCfg->cfg, RT_ERROR_INVALID_VALUE, "Starting a DQS zero-copy task");
    const DqsTaskConfig dqsTaskCfg = {.zeroCopyCfg = RtPtrToPtr<rtDqsZeroCopyCfg_t*>(taskCfg->cfg)};
    const rtError_t ret = DqsZeroCopyTaskCfgCheck(dqsTaskCfg.zeroCopyCfg);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    return LaunchDqsTaskByType(taskCfg->type, stm, &dqsTaskCfg);
}

static rtError_t DqsLaunchAdspcTask(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        taskCfg->cfg, RT_ERROR_INVALID_VALUE, "Starting a DQS cross-chip solver (ADSPC) task");
    const DqsTaskConfig dqsTaskCfg = {.adspcCfg = RtPtrToPtr<rtDqsAdspcTaskCfg_t*>(taskCfg->cfg)};
    const rtError_t ret = DqsAdspcTaskCfgCheck(dqsTaskCfg.adspcCfg);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    return LaunchDqsTaskByType(taskCfg->type, stm, &dqsTaskCfg);
}

static rtError_t DqsLaunchConditionCopyTask(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        taskCfg->cfg, RT_ERROR_INVALID_VALUE, "Starting a DQS conditional copy task");
    const DqsTaskConfig dqsTaskCfg = {.condCopyCfg = RtPtrToPtr<rtDqsConditionCopyCfg_t*>(taskCfg->cfg)};
    const rtError_t ret = DqsConditionCopyTaskCfgCheck(dqsTaskCfg.condCopyCfg);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    return LaunchDqsTaskByType(taskCfg->type, stm, &dqsTaskCfg);
}

static rtError_t DqsLaunchNotifyWaitTask(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    UNUSED(taskCfg);
    return DqsNotifyWait(stm);
}

static rtError_t DqsLaunchCommonTask(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    UNUSED(taskCfg);
    return LaunchDqsTaskByType(taskCfg->type, stm);
}

static rtError_t DqsLaunchInterChipInit(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    UNUSED(taskCfg);
    return InterChipDqsTaskInit(stm);
}

static std::map<rtDqsTaskType, DqsLaunchTaskFunc> DQS_LAUNCH_TASK_FUNC_MAP = {
    {RT_DQS_TASK_SCHED_CONFIG, &DqsLaunchSchedConfig},
    {RT_DQS_TASK_NOTIFY_WAIT, &DqsLaunchNotifyWaitTask},
    {RT_DQS_TASK_DEQUEUE, &DqsLaunchCommonTask},
    {RT_DQS_TASK_ZERO_COPY, &DqsLaunchZeroCopyTask},
    {RT_DQS_TASK_CONDITION_COPY, &DqsLaunchConditionCopyTask},
    {RT_DQS_TASK_PREPARE_OUT, &DqsLaunchCommonTask},
    {RT_DQS_TASK_ENQUEUE, &DqsLaunchCommonTask},
    {RT_DQS_TASK_FREE, &DqsLaunchCommonTask},
    {RT_DQS_TASK_FRAME_ALIGN, &DqsLaunchCommonTask},
    {RT_DQS_TASK_SCHED_END, &DqsLaunchCommonTask},
    {RT_DQS_TASK_INTER_CHIP_INIT, &DqsLaunchInterChipInit},
    {RT_DQS_TASK_ADSPC, &DqsLaunchAdspcTask},
};

rtError_t DqsLaunchTask(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "DQS task delivery");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(taskCfg, RT_ERROR_INVALID_VALUE, "DQS task delivery");

    const auto dqsLaunchTaskFuncIter = DQS_LAUNCH_TASK_FUNC_MAP.find(taskCfg->type);
    if (dqsLaunchTaskFuncIter == DQS_LAUNCH_TASK_FUNC_MAP.end()) {
        RT_LOG(RT_LOG_ERROR, "Unsupported dqs task type: UNKNOWN(%u)", static_cast<uint32_t>(taskCfg->type));
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Launching a DQS task", RtFmtMsg("UNKNOWN(%u)", static_cast<uint32_t>(taskCfg->type)),
            "taskCfg->type",
            RtFmtMsg(
                "[%u, %u)", static_cast<uint32_t>(RT_DQS_TASK_SCHED_CONFIG), static_cast<uint32_t>(RT_DQS_TASK_MAX)));
        return RT_ERROR_INVALID_VALUE;
    }

    return dqsLaunchTaskFuncIter->second(stm, taskCfg);
}
} // namespace runtime
} // namespace cce
