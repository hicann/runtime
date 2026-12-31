/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "model.hpp"
#if (!defined(CFG_VECTOR_CAST))
#include <algorithm>
#endif
#include <functional>
#include "context.hpp"
#include "model_c.hpp"

namespace cce {
namespace runtime {
void Model::ResetForRestore(void)
{
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    const uint32_t deviceId = dev->Id_();
    const uint32_t tsId = dev->DevGetTsId();

    if (streamInfoPtr_ != nullptr) {
        (void)deviceDrv->DevMemFree(streamInfoPtr_, deviceId);
        streamInfoPtr_ = nullptr;
    }
    if (aicpuTaskInfoPtr_ != nullptr) {
        (void)deviceDrv->DevMemFree(aicpuTaskInfoPtr_, deviceId);
        aicpuTaskInfoPtr_ = nullptr;
    }
    if (queueInfoPtr_ != nullptr) {
        (void)deviceDrv->DevMemFree(queueInfoPtr_, deviceId);
        queueInfoPtr_ = nullptr;
    }
    ResetFuncCallMem(dev);
    RT_LOG(RT_LOG_INFO, "Success to reInit, devId=%u, tsId=%u, modelId=%u.", deviceId, tsId, id_);
}

void Model::ResetFuncCallMem(const Device* const dev)
{
    Driver* const deviceDrv = dev->Driver_();
    const uint32_t deviceId = dev->Id_();

    if (funcCallHostMem_ != nullptr) {
        free(funcCallHostMem_);
        funcCallHostMem_ = nullptr;
    }
    if (baseFuncCallSvmMem_ != nullptr) {
        (void)deviceDrv->DevMemFree(baseFuncCallSvmMem_, deviceId);
        baseFuncCallSvmMem_ = nullptr;
        dfxPtr_ = nullptr;
        funcCallSvmMem_ = 0ULL;
    }
    if (funcCallDfxBaseSvmMem_ != nullptr) {
        (void)deviceDrv->DevMemFree(funcCallDfxBaseSvmMem_, deviceId);
        funcCallDfxBaseSvmMem_ = nullptr;
        dfxPtr_ = nullptr;
    }
    if (executedTimesSvm_ != nullptr) {
        (void)deviceDrv->MemSetSync(executedTimesSvm_, sizeof(uint64_t), 0xFFU, sizeof(uint64_t));
    }

    if (!dwqePiInfoDeviceAddr_.empty()) {
        (void)deviceDrv->DevMemFree(dwqePiInfoDeviceAddr_.front(), deviceId);
        dwqePiInfoDeviceAddr_.clear();
    }

    funCallMemSize_ = 0ULL;
    funcCallSvmMem_ = 0ULL;
    funcCallInstrSize_ = 0U;
    RT_LOG(RT_LOG_DEBUG, "Success to reset func call memory.");
}

rtError_t Model::ReAllocStreamId(void)
{
    for (Stream* s : streams_) {
        const int32_t streamId = s->Id_();
        const uint32_t sqId = s->GetSqId();
        const rtError_t ret = s->ReAllocStreamId();
        ERROR_RETURN(ret, "Realloc stream_id %d->%u failed, retCode=%#x.", streamId, sqId, static_cast<uint32_t>(ret));
    }
    return RT_ERROR_NONE;
}

rtError_t Model::CheckRestoredSqStatus(void)
{
    Device* const dev = context_->Device_();
    const uint32_t tsId = dev->DevGetTsId();
    const uint32_t deviceId = dev->Id_();

    for (Stream* s : streams_) {
        bool enable = false;
        uint16_t sqHead = 0U;
        const int32_t streamId = s->Id_();
        const uint32_t sqId = s->GetSqId();
        rtError_t ret = dev->Driver_()->GetSqEnable(deviceId, tsId, sqId, enable);
        ERROR_RETURN(ret, "Get SQ %u status failed, retCode=%#x.", sqId, static_cast<uint32_t>(ret));
        COND_RETURN_AND_MSG_INNER(
            enable, RT_ERROR_STREAM_INVALID,
            "The status of the restored SQ (stream_id=%d, sq_id=%u, model_id=%d) is abnormal: expected enable is "
            "false, "
            "but actual enable is true.",
            streamId, sqId, id_);
        ret = dev->Driver_()->GetSqHead(deviceId, tsId, sqId, sqHead);
        ERROR_RETURN(ret, "Get SQ %u head failed, retCode=%#x.", sqId, static_cast<uint32_t>(ret));
        COND_RETURN_AND_MSG_INNER(
            (sqHead != 0U), RT_ERROR_STREAM_INVALID,
            "The head of the restored SQ (stream_id=%d, sq_id=%u, model_id=%d) is abnormal: expected 0, actual %hu.",
            streamId, sqId, id_, sqHead);
        // 当前驱动二级SQ队列的任务可能仍处于异步恢复过程中，此时查询得到的tail值可能仅为中间状态，其最终正确性将在后续的
        // LoadCompleteByStreamPostp流程中进行最终校验。
    }
    return RT_ERROR_NONE;
}

rtError_t Model::ReSetup(void)
{
    Device* const dev = context_->Device_();
    const uint32_t deviceId = dev->Id_();
    const uint32_t tsId = dev->DevGetTsId();

    if (!IsIdAllocByRuntime()) {
        rtError_t err = dev->Driver_()->ReAllocResourceId(deviceId, tsId, 0U, Id_(), DRV_MODEL_ID);
        ERROR_RETURN(
            err, "Realloc modelId failed, devId=%u, tsId=%u, retCode=%#x!", deviceId, tsId, static_cast<uint32_t>(err));
    }

    rtError_t err = dev->WriteDevValue(modeID_, sizeof(int32_t), &id_);
    ERROR_RETURN(
        err, "Write modelId failed, devId=%u, tsId=%u, retCode=%#x!", deviceId, tsId, static_cast<uint32_t>(err));

    err = dev->WriteDevString(endGraphName_, MALLOC_DEV_NAME_STRING_MAX, "endGraph");
    ERROR_RETURN(
        err, "Write EndGraph failed, devId=%u, tsId=%u, retCode=%#x!", deviceId, tsId, static_cast<uint32_t>(err));

    err = dev->WriteDevString(activeStreamName_, MALLOC_DEV_NAME_STRING_MAX, "activeEntryStream");
    ERROR_RETURN(
        err, "Write ActiveEntryStream failed, devId=%u, tsId=%u, retCode=%#x!", deviceId, tsId,
        static_cast<uint32_t>(err));

    err = ReAllocStreamId();
    ERROR_RETURN(err, "Realloc streamId failed, error=%#x.", static_cast<uint32_t>(err));

    return RT_ERROR_NONE;
}

rtError_t Model::ReBindStreams(void)
{
    for (Stream* const streamObj : streams_) {
        if ((streamObj->Flags() & RT_STREAM_AICPU) != 0U) {
            continue;
        }
        const uint32_t flag = (IsModelHeadStream(streamObj)) ? static_cast<uint32_t>(RT_HEAD_STREAM) :
                                                               static_cast<uint32_t>(RT_INVALID_FLAG);
        const rtError_t error = EnterBindStream(streamObj, flag);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }
    return RT_ERROR_NONE;
}

rtError_t Model::SinkSqTasksBackup(void)
{
    const size_t stmCnt = streams_.size();
    auto sqIdGrp = std::make_unique<uint32_t[]>(stmCnt);
    NULL_PTR_RETURN(sqIdGrp, RT_ERROR_MEMORY_ALLOCATION);
    (void)std::transform(streams_.begin(), streams_.end(), sqIdGrp.get(), [](const Stream* const stream) -> uint32_t {
        return static_cast<uint32_t>(stream->GetSqId());
    });
    return NpuDriver::SqBackup(context_->Device_()->Id_(), sqIdGrp.get(), stmCnt);
}

rtError_t Model::SinkSqTasksRestore(void)
{
    const size_t stmCnt = streams_.size();
    auto sqIdGrp = std::make_unique<uint32_t[]>(stmCnt);
    NULL_PTR_RETURN(sqIdGrp, RT_ERROR_MEMORY_ALLOCATION);
    (void)std::transform(streams_.begin(), streams_.end(), sqIdGrp.get(), [](const Stream* const stream) -> uint32_t {
        return static_cast<uint32_t>(stream->GetSqId());
    });
    return NpuDriver::SqRestore(context_->Device_()->Id_(), sqIdGrp.get(), stmCnt);
}

rtError_t Model::ReBuild(void)
{
    RT_LOG(RT_LOG_DEBUG, "Begin to rebuild model, id=%d.", id_);

    rtError_t error = ReSetup();
    ERROR_RETURN_MSG_INNER(
        error, "Failed to set up model (model_id=%d) again, retCode=%#x.", id_, static_cast<uint32_t>(error));

    ResetForRestore();

    error = ReBindStreams();
    ERROR_RETURN_MSG_INNER(
        error, "Failed to rebind streams (model_id=%d), retCode=%#x.", id_, static_cast<uint32_t>(error));

    error = SinkSqTasksRestore();
    ERROR_RETURN_MSG_INNER(error, "Failed to restore tasks, retCode=%#x.", static_cast<uint32_t>(error));

    error = CheckRestoredSqStatus();
    ERROR_RETURN_MSG_INNER(error, "Failed to check SQ status, retCode=%#x.", static_cast<uint32_t>(error));

    if (context_->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        error = ModelLoadCompleteByStream(this);
    } else {
        error = LoadCompleteByStream();
    }

    ERROR_RETURN_MSG_INNER(
        error, "Failed to complete model (model_id=%d) load by stream, retCode=%#x.", id_,
        static_cast<uint32_t>(error));

    error = UpdateSnapShotSqe();
    ERROR_RETURN_MSG_INNER(error, "Failed to update SQE, retCode=%#x.", static_cast<uint32_t>(error));

    RT_LOG(RT_LOG_DEBUG, "Success to rebuild model, id=%d.", id_);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
