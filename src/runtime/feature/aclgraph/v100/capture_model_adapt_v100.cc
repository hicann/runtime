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
#include "context.hpp"
#include "capture_model_utils.hpp"
#include "internal_error_define.hpp"
#include "runtime_task_manager.h"
#include "stars.hpp"
#include "logic_sq.hpp"
#include "task_info_v100.h"
#include "ffts_task.h"
#include "kernel.h"
#include "memory_task.h"
#include "logic_sq_manage.hpp"
#include <cstring>

namespace cce {
namespace runtime {

bool NeedReadNormalTaskSqeFromDevice(const TaskInfo* const task)
{
    if ((task->type != TS_TASK_TYPE_MEMCPY) || !IsPcieDma(task->u.memcpyAsyncTaskInfo.copyType)) {
        return false;
    }
    const auto* const host = reinterpret_cast<const rtStarsSqe_t*>(task->stream->GetHostSqeAddrByPos(task->pos));
    return (host->phSqe.type == RT_STARS_SQE_TYPE_PCIE_DMA) && (host->pcieDmaSqe.isConverted == 0U);
}

bool CaptureModel::SupportsFixedTask(const TaskInfo* task) const
{
    if ((task == nullptr) || (task->stream == nullptr)) {
        return false;
    }
    switch (task->type) {
        case TS_TASK_TYPE_KERNEL_AICORE:
        case TS_TASK_TYPE_KERNEL_AIVEC:
        case TS_TASK_TYPE_EVENT_RECORD:
        case TS_TASK_TYPE_STREAM_WAIT_EVENT:
        case TS_TASK_TYPE_EVENT_RESET:
        case TS_TASK_TYPE_CAPTURE_RECORD:
        case TS_TASK_TYPE_CAPTURE_WAIT:
        case TS_TASK_TYPE_MEMCPY:
        case TS_TASK_TYPE_HOSTFUNC_CALLBACK:
            return true;
        case TS_TASK_TYPE_MEM_WRITE_VALUE:
            return (task->typeName != nullptr) && (strcmp(task->typeName, "EVENT_RESET") == 0);
        default:
            return false;
    }
}

rtError_t CaptureModel::BindSqCqAndSendSqe(void)
{
    rtError_t error = RebuildAllExternalTaskSqes();
    ERROR_RETURN_MSG_INNER(
        error, "Rebuild external task SQE failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    error = SendSqe();
    ERROR_RETURN_MSG_INNER(error, "Send sqe failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    error = BindSqCq();
    ERROR_RETURN_MSG_INNER(error, "Bind sq cq failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    if (!IsSupportDecoupling()) {
        error = BindStreamToModel();
        ERROR_RETURN_MSG_INNER(
            error, "Bind stream to model failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));
    }

    error = ConfigLogicSqTail();
    ERROR_RETURN_MSG_INNER(
        error, "Config sq tail failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));
    return error;
}

rtError_t UpdateHostSqeBufferByTask(TaskInfo* const task)
{
    if ((task == nullptr) || (task->stream == nullptr)) {
        return RT_ERROR_INVALID_VALUE;
    }
    if ((task->sqeNum == 0U) || (task->sqeNum > SQE_NUM_PER_STARS_TASK_MAX)) {
        RT_LOG(
            RT_LOG_ERROR, "Invalid sqe num, sqe_num=%u, max_sqe_num=%u, stream_id=%d, task_id=%u, task_pos=%u.",
            task->sqeNum, SQE_NUM_PER_STARS_TASK_MAX, task->stream->Id_(), task->id, task->pos);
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
    if ((task->type == TS_TASK_TYPE_KERNEL_AICORE) || (task->type == TS_TASK_TYPE_KERNEL_AIVEC)) {
        const auto* const sqe = RtPtrToPtr<const rtStarsSqe_t*>(sqeAddr);
        COND_RETURN_ERROR(
            sqe->fftsPlusSqe.sqeHeader.type == RT_STARS_SQE_TYPE_INVALID, RT_ERROR_MODEL_UPDATE_FAILED,
            "Construct kernel update SQE failed, stream_id=%d, task_id=%hu.", task->stream->Id_(), task->id);
    }
    SetExpectedTaskReportNum(task, task->sqeNum);
    return RT_ERROR_NONE;
}

size_t GetExternalRecordRefreshEntrySize(void) { return sizeof(RtStarsWriteValuePtrDst); }

rtError_t FillExternalRecordRefreshEntry(void* const entry, uint64_t eventAddr)
{
    if (entry == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    auto* const recordEntry = RtPtrToPtr<RtStarsWriteValuePtrDst*>(entry);
    *recordEntry = {};
    recordEntry->snoop = 0U;
    recordEntry->awcache = 2U;
    recordEntry->awprot = 0U;
    recordEntry->va = 1U;
    recordEntry->write_addr_low = static_cast<uint32_t>(eventAddr & MASK_32_BIT);
    recordEntry->write_addr_high = static_cast<uint32_t>((eventAddr >> UINT32_BIT_NUM) & MASK_17_BIT);
    recordEntry->awsize = RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT;
    recordEntry->write_value_part[0] = 1U;
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::BindJettyForUbdma() { return RT_ERROR_NONE; }

rtError_t CaptureModel::RecycleJettyByType(
    const uint32_t jettyTypeBitmap, const JettyType requiredType, uint32_t& releaseNum)
{
    UNUSED(jettyTypeBitmap);
    UNUSED(requiredType);
    releaseNum = 0U;
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::ReleaseAllJetty() { return RT_ERROR_NONE; }

rtError_t CaptureModel::PrepareDwqeJetty() { return RT_ERROR_NONE; }

} // namespace runtime
} // namespace cce
