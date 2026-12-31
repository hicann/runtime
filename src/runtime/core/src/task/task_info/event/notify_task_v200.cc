/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "common/enum_log.hpp"
#include "runtime/base.h"
#include "stars_david.hpp"
#include "david_sqe_adapter.hpp"
#include "stars.hpp"
#include "device.hpp"
#include "notify_task.h"
#include "runtime_task_manager.h"
#include "error_code.h"
#include "jetty_pool.h"
#include "stream_jetty_handler.h"
#include "notify.hpp"
namespace cce {
namespace runtime {

void ConstructSqeForIpcNotifyRecordTask(TaskInfo* taskInfo, rtDavidSqe_t* const command)
{
    ConstructDavidSqeForHeadCommon(taskInfo, command);
    NotifyRecordTaskInfo* notifyRecord = &taskInfo->u.notifyrecordTask;
    Stream* const stream = taskInfo->stream;
    const uint32_t devId = stream->Device_()->Id_();
    RtDavidStarsWriteValueSqe* const sqe = &(command->writeValueSqe);

    sqe->header.type = RT_STARS_SQE_TYPE_WRITE_VALUE;
    sqe->kernelCredit = RT_STARS_DEFAULT_KERNEL_CREDIT_DAVID;
    sqe->awsize = RT_STARS_WRITE_VALUE_SIZE_TYPE_32BIT;
    sqe->va = 1U;
    sqe->writeValuePart[0] = 1U;                                              // write 1

    uint64_t notifyAddr = notifyRecord->uInfo.singleBitNtfyInfo.lastBaseAddr; // ipc notify用这个参数保存notify va地址
    sqe->writeAddrLow = static_cast<uint32_t>(notifyAddr & MASK_32_BIT);
    sqe->writeAddrHigh = static_cast<uint32_t>((notifyAddr >> UINT32_BIT_NUM) & MASK_17_BIT);
    sqe->subType = RT_STARS_WRITE_VALUE_SUB_TYPE_NOTIFY_RECORD_IPC_PCIE;
    sqe->notifyId = notifyRecord->notifyId;
    PrintDavidSqe(command, "IpcNotifyRecordTask");
    RT_LOG(
        RT_LOG_INFO,
        "ipc_notify_record: device_id=%u, stream_id=%d, task_id=%hu, task_sn=%u, sq_id=%u, writeAddrLow=0x%x, "
        "writeAddrHigh=0x%x, subType=" RT_ENUM_LOG_FORMAT("%u") ".",
        devId, stream->Id_(), taskInfo->id, taskInfo->taskSn, stream->GetSqId(), sqe->writeAddrLow, sqe->writeAddrHigh,
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(sqe->subType), "STARS_WRITE_VALUE_SUB_TYPE_NOTIFY_RECORD_IPC_PCIE"));
}

void ReleaseResourceForEndGraphNotifyWaitTaskOnlModel(const TaskInfo* taskInfo)
{
    if (!Runtime::Instance()->GetConnectUbFlag()) {
        return;
    }

    Model* model = taskInfo->u.endGraphNotifyWaitTask.endGraphModel;
    if (model == nullptr || model->GetModelType() != ModelType::RT_MODEL_NORMAL) {
        return;
    }
    for (Stream* stm : model->StreamList_()) {
        if (stm == nullptr) {
            continue;
        }
        (void)StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_H2D, false);
        (void)StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_D2D_IN_BOARD, false);
        (void)StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, false);
        (void)StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_H2D_DWQE, false);
    }
    model->ClearJettyInfoList();
    model->SetNeedUpdateUBPi(false);
    model->SetNeedRebindJetty(true);
    RT_LOG(
        RT_LOG_ERROR, "Release jetty for normal model after execution failure, model_id=%u, error_code=%u.",
        model->Id_(), taskInfo->errorCode);
}

static bool NotifyTaskRegister()
{
    TaskFuncSingle notifyRecordFuncs = {
        .toCommandFunc = &ToCommandBodyForNotifyRecordTask,
        .toSqeFunc = &ConstructDavidSqeForNotifyRecordTask,
        .doCompleteSuccFunc = &DoCompleteSuccessForNotifyRecordTask,
        .taskUnInitFunc = nullptr,
        .waitAsyncCpCompleteFunc = nullptr,
        .printErrorInfoFunc = &PrintErrorInfoCommon,
        .setResultFunc = nullptr,
        .setStarsResultFunc = &SetStarsResultCommonForDavid,
    };
    TaskFuncSingle notifyWaitFuncs = {
        .toCommandFunc = &ToCommandBodyForNotifyWaitTask,
        .toSqeFunc = &ConstructDavidSqeForNotifyWaitTask,
        .doCompleteSuccFunc = &DoCompleteSuccessForNotifyWaitTask,
        .taskUnInitFunc = nullptr,
        .waitAsyncCpCompleteFunc = nullptr,
        .printErrorInfoFunc = &PrintErrorInfoForNotifyWaitTask,
        .setResultFunc = nullptr,
        .setStarsResultFunc = &SetStarsResultCommonForDavid,
    };
    TaskFuncSingle endGraphNotifyWaitFuncs = {
        .toCommandFunc = &ToCommandBodyForEndGraphNotifyWaitTask,
        .toSqeFunc = &ConstructDavidSqeForNotifyWaitTask,
        .doCompleteSuccFunc = &DoCompleteSuccessForEndGraphNotifyWaitTask,
        .taskUnInitFunc = &EndGraphNotifyWaitTaskUnInit,
        .waitAsyncCpCompleteFunc = nullptr,
        .printErrorInfoFunc = &PrintErrorInfoForEndGraphNotifyWaitTask,
        .setResultFunc = nullptr,
        .setStarsResultFunc = &SetStarsResultCommonForDavid,
    };

    const auto& chips = GetDavidChips();
    for (const auto chip : chips) {
        RegTaskFunc(chip, TS_TASK_TYPE_NOTIFY_RECORD, notifyRecordFuncs);
        RegTaskFunc(chip, TS_TASK_TYPE_NOTIFY_WAIT, notifyWaitFuncs);
        RegTaskFunc(chip, TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT, endGraphNotifyWaitFuncs);
    }
    return true;
}

static bool g_notifyTaskRegister = NotifyTaskRegister();

} // namespace runtime
} // namespace cce
