/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "capture_model.hpp"
#include "stars_david.hpp"
#include "context.hpp"
#include "capture_model_utils.hpp"
#include "internal_error_define.hpp"
#include "stream_david.hpp"
#include "memory_task.h"
#include "task.hpp"
#include "stream_c.hpp"
#include "stream_jetty_handler.h"
#include "drv/driver.hpp"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include <cstring>
#include "david_sqe_adapter.hpp"
#include "model_c.hpp"
#include "securec.h"
#include <algorithm>

namespace cce {
namespace runtime {

bool NeedReadNormalTaskSqeFromDevice(const TaskInfo* const task)
{
    UNUSED(task);
    return false;
}

bool CaptureModel::SupportsFixedTask(const TaskInfo* task) const
{
    if ((task == nullptr) || (task->stream == nullptr)) {
        return false;
    }
    switch (task->type) {
        case TS_TASK_TYPE_KERNEL_AICORE:
        case TS_TASK_TYPE_KERNEL_AIVEC:
        case TS_TASK_TYPE_DAVID_EVENT_RECORD:
        case TS_TASK_TYPE_DAVID_EVENT_WAIT:
        case TS_TASK_TYPE_DAVID_EVENT_RESET:
        case TS_TASK_TYPE_CAPTURE_RECORD:
        case TS_TASK_TYPE_CAPTURE_WAIT:
        case TS_TASK_TYPE_MEMCPY:
        case TS_TASK_TYPE_HOSTFUNC_CALLBACK:
        case TS_TASK_TYPE_MEMSET:
            return true;
        case TS_TASK_TYPE_MEM_WRITE_VALUE:
            return (task->typeName != nullptr) && (strcmp(task->typeName, "EVENT_RESET") == 0);
        default:
            return false;
    }
}

rtError_t CaptureModel::BindSqCqAndSendSqe(void)
{
    rtError_t error = BindSqCq();
    ERROR_RETURN(error, "Failed to bind SQ and CQ, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    error = RebuildAllExternalTaskSqes();
    ERROR_RETURN(
        error, "Failed to rebuild external task SQE, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    // 首次graph launch在此处创建PI表
    if (IsUseDwqe()) {
        error = PrepareDwqePiInfo(this);
        ERROR_PROC_RETURN_MSG_INNER(
            error, SetJettyBindFlag(false), "Prepare DWQE PI info failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(error));
    }

    error = SendSqe();
    ERROR_RETURN(error, "Failed to send SQE, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    if (!IsSupportDecoupling()) {
        error = BindStreamToModel();
        ERROR_RETURN(
            error, "Failed to bind stream to model, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));
    }

    error = ConfigLogicSqTail();
    ERROR_RETURN(error, "Failed to configure SQ tail, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    return error;
}

rtError_t CaptureModel::RefreshJettyInfoList()
{
    JettyManager* jettyMgr = Context_()->Device_()->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);
    ClearJettyInfoList();
    for (Stream* stm : StreamList_()) {
        const int32_t streamId = stm->Id_();
        for (const JettyType type :
             {JettyType::JETTY_TYPE_H2D, JettyType::JETTY_TYPE_D2D_IN_BOARD, JettyType::JETTY_TYPE_D2D_CROSS_BOARD}) {
            StreamJettyContext* jettyCtx = jettyMgr->GetStreamJettyContext(streamId, type);
            if (jettyCtx == nullptr || jettyCtx->jettyHandle == 0U || jettyCtx->filledWqeCount == 0U) {
                continue;
            }
            JettyInfo jettyInfo = {};
            const rtError_t ret = jettyMgr->GetJettyInfoForStream(streamId, type, jettyInfo);
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret, "GetJettyInfoForStream failed, stream_id=%d, type=%s(%d), retCode=%#x.",
                streamId, JettyTypeName(type), static_cast<int32_t>(type), ret);

            UbAsyncJettyInfo info = {};
            info.dieId = static_cast<uint16_t>(std::min(jettyInfo.dieId, static_cast<uint32_t>(UINT16_MAX)));
            info.functionId = static_cast<uint16_t>(std::min(jettyInfo.functionId, static_cast<uint32_t>(UINT16_MAX)));
            info.jettyId = static_cast<uint16_t>(std::min(jettyInfo.jettyId, static_cast<uint32_t>(UINT16_MAX)));
            const uint32_t piVal = jettyCtx->capacity - jettyCtx->filledWqeCount;
            if ((piVal == 0U) || (piVal == jettyCtx->capacity)) {
                continue;
            }
            info.piValue = static_cast<uint16_t>(piVal);
            info.sqId = stm->GetSqId();
            SetJettyInfo(info);
        }
    }
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::BindJettyForUbdma()
{
    COND_PROC((!IsSoftwareSqEnable()) || (!Runtime::Instance()->GetConnectUbFlag()), return RT_ERROR_NONE);
    RT_LOG(RT_LOG_DEBUG, "BindJettyForUbdma, model_id=%u.", Id_());
    const std::unique_lock<std::mutex> lk(jettyMutex_);
    if (GetJettyBindFlag()) {
        SetNeedUpdateUBPi(true);
        RT_LOG(RT_LOG_DEBUG, "Jetty already bound, skip, model_id=%u.", Id_());
        return RT_ERROR_NONE;
    }

    for (Stream* stm : StreamList_()) {
        rtError_t error = StreamJettyHandler::BindJetty(stm, JettyType::JETTY_TYPE_H2D, this);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "BindJetty H2D failed, stream_id=%d, retCode=%#x.", stm->Id_(), error);
        error = StreamJettyHandler::BindJetty(stm, JettyType::JETTY_TYPE_D2D_IN_BOARD, this);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "BindJetty D2D in board failed, stream_id=%d, retCode=%#x.", stm->Id_(),
            error);
        error = StreamJettyHandler::BindJetty(stm, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, this);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "BindJetty D2D cross board failed, stream_id=%d, retCode=%#x.", stm->Id_(),
            error);
        error = StreamJettyHandler::BindJetty(stm, JettyType::JETTY_TYPE_H2D_DWQE, this);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "BindJetty H2D DWQE failed, stream_id=%d, retCode=%#x.", stm->Id_(), error);
    }

    // jetty 可能因回收而更换，清空旧 info 列表,重新添加
    rtError_t error = RefreshJettyInfoList();
    ERROR_RETURN_MSG_INNER(error, "RefreshJettyInfoList failed, model_id=%u, retCode=%#x.", Id_(), error);

    // graph replay 走这里更新PI表，首次 launch 在 alloc sq 后创建PI表
    if (IsUseDwqe() && IsSendSqe()) {
        const rtError_t piError = PrepareDwqePiInfo(this);
        ERROR_PROC_RETURN_MSG_INNER(
            piError, SetJettyBindFlag(false), "Refresh DWQE PI info failed, model_id=%u, retCode=%#x.", Id_(),
            static_cast<uint32_t>(piError));
    }
    SetJettyBindFlag(true);
    SetNeedUpdateUBPi(false);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::RecycleJettyByType(
    const uint32_t jettyTypeBitmap, const JettyType requiredType, uint32_t& releaseNum)
{
    const std::unique_lock<std::mutex> lk(jettyMutex_);
    releaseNum = 0U;

    const JettyType jettyTypes[] = {
        JettyType::JETTY_TYPE_H2D, JettyType::JETTY_TYPE_D2D_IN_BOARD, JettyType::JETTY_TYPE_D2D_CROSS_BOARD,
        JettyType::JETTY_TYPE_H2D_DWQE};

    for (const JettyType jettyType : jettyTypes) {
        const uint32_t jettyBit = 1U << static_cast<uint32_t>(jettyType);
        if ((jettyTypeBitmap & jettyBit) == 0U) {
            continue;
        }

        uint32_t currentCount = 0U;
        for (Stream* const stream : StreamList_()) {
            const int32_t streamId = stream->Id_();
            const rtError_t error = StreamJettyHandler::RecycleJetty(stream, jettyType, currentCount);
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error, "RecycleJetty failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId,
                JettyTypeName(jettyType), static_cast<int32_t>(jettyType), error);
        }

        if (jettyType == requiredType) {
            releaseNum = currentCount;
        }
    }

    SetNeedUpdateUBPi(false);
    ClearJettyInfoList();
    SetJettyBindFlag(false);
    RT_LOG(
        RT_LOG_DEBUG, "Recycle jetty by type completed, model_id=%u, bitmap=%#x, release_num=%u.", Id_(),
        jettyTypeBitmap, releaseNum);
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::ReleaseAllJetty()
{
    COND_PROC((!IsSoftwareSqEnable()) || (!Runtime::Instance()->GetConnectUbFlag()), return RT_ERROR_NONE);
    RT_LOG(RT_LOG_DEBUG, "ReleaseAllJetty, model_id=%u.", Id_());
    const std::unique_lock<std::mutex> lk(jettyMutex_);
    rtError_t finalError = RT_ERROR_NONE;
    for (Stream* stm : StreamList_()) {
        const int32_t streamId = stm->Id_();
        rtError_t ret = StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_H2D);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "ReleaseJetty H2D failed, stream_id=%d, retCode=%#x.", streamId, ret);
            finalError = ret;
        }
        ret = StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_D2D_IN_BOARD);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "ReleaseJetty D2D in board failed, stream_id=%d, retCode=%#x.", streamId, ret);
            finalError = ret;
        }
        ret = StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "ReleaseJetty D2D cross board failed, stream_id=%d, retCode=%#x.", streamId, ret);
            finalError = ret;
        }
        ret = StreamJettyHandler::ReleaseJetty(stm, JettyType::JETTY_TYPE_H2D_DWQE);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "ReleaseJetty H2D DWQE failed, stream_id=%d, retCode=%#x.", streamId, ret);
            finalError = ret;
        }
    }

    SetJettyBindFlag(false);
    RT_LOG(RT_LOG_DEBUG, "ReleaseAllJetty completed, model_id=%u.", Id_());
    return finalError;
}

rtError_t CaptureModel::PrepareDwqeJetty() { return StreamJettyHandler::PrepareDwqeJetty(this); }

rtError_t UpdateHostSqeBufferByTask(TaskInfo* const task)
{
    if ((task == nullptr) || (task->stream == nullptr)) {
        return RT_ERROR_INVALID_VALUE;
    }
    if ((task->sqeNum == 0U) || (task->sqeNum > SQE_NUM_PER_TASK_MAX)) {
        RT_LOG(
            RT_LOG_ERROR, "Invalid sqe num, sqe_num=%u, max_sqe_num=%u, stream_id=%d, task_id=%u, task_pos=%u.",
            task->sqeNum, SQE_NUM_PER_TASK_MAX, task->stream->Id_(), task->id, task->pos);
        return RT_ERROR_INVALID_VALUE;
    }
    uint8_t* const sqeAddr = task->stream->GetHostSqeAddrByPos(task->pos);
    if (sqeAddr == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "Get host sqe addr failed, stream_id=%d, task_id=%u, task_pos=%u", task->stream->Id_(),
            task->id, task->pos);
        return RT_ERROR_INVALID_VALUE;
    }
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(task, sqeAddr, sqeInfo);
    SetExpectedTaskReportNum(task, task->sqeNum);
    return RT_ERROR_NONE;
}

size_t GetExternalRecordRefreshEntrySize(void) { return sizeof(rtDavidSqe_t); }

rtError_t FillExternalRecordRefreshEntry(void* const entry, uint64_t eventAddr)
{
    if (entry == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    auto* const sqe = RtPtrToPtr<rtDavidSqe_t*>(entry);
    *sqe = {};
    sqe->writeValueSqe.header.type = RT_DAVID_SQE_TYPE_WRITE_VALUE;
    sqe->writeValueSqe.header.ptrMode = 0U;
    sqe->writeValueSqe.awsize = RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT;
    sqe->writeValueSqe.snoop = 0U;
    sqe->writeValueSqe.awcache = 2U;
    sqe->writeValueSqe.awprot = 0U;
    sqe->writeValueSqe.va = 1U;
    sqe->writeValueSqe.writeAddrLow = static_cast<uint32_t>(eventAddr & MASK_32_BIT);
    sqe->writeValueSqe.writeAddrHigh = static_cast<uint32_t>((eventAddr >> UINT32_BIT_NUM) & MASK_17_BIT);
    sqe->writeValueSqe.writeValuePart[0] = 1U;
    return RT_ERROR_NONE;
}
} // namespace runtime
} // namespace cce
