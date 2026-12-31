/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "jetty_pool.h"
#include "runtime/base.h"
#include "stream_jetty_handler.h"
#include "stream.hpp"
#include "stream_c.hpp"
#include "driver.hpp"
#include "npu_driver.hpp"
#include "task_info.hpp"
#include "task_base.hpp"
#include "error_code.h"
#include "securec.h"
#include "runtime.hpp"
#include "error_message_manage.hpp"
#include "stars_david.hpp"
#include "task.hpp"
#include "model.hpp"
#include "context.hpp"
#include "capture_model.hpp"
#include "david_sqe_adapter.hpp"
#include "runtime/rt_model.h"
#include <algorithm>

namespace cce {
namespace runtime {
bool StreamJettyHandler::IsUbDmaCopyType(uint32_t copyType)
{
    if ((Runtime::Instance()->GetConnectUbFlag()) &&
        ((copyType == RT_MEMCPY_DIR_H2D) || (copyType == RT_MEMCPY_DIR_D2H) || (copyType == RT_MEMCPY_DIR_D2D_UB))) {
        return true;
    }
    return false;
}

bool StreamJettyHandler::IsUbDmaTaskType(tsTaskType_t taskType)
{
    if (!Runtime::Instance()->GetConnectUbFlag()) {
        return false;
    }
    return (taskType == TS_TASK_TYPE_MEMCPY);
}

JettyType StreamJettyHandler::GetJettyTypeFromTask(const TaskInfo* task)
{
    if (task == nullptr) {
        return JettyType::JETTY_TYPE_MAX;
    }

    return ConvertCopyTypeToJettyType(task->u.memcpyAsyncTaskInfo.copyType, task->u.memcpyAsyncTaskInfo.isD2dCross8P);
}

JettyType StreamJettyHandler::ConvertCopyTypeToJettyType(const uint32_t copyType, const bool isD2dCross8P)
{
    if (copyType == RT_MEMCPY_DIR_H2D || copyType == RT_MEMCPY_DIR_D2H) {
        return JettyType::JETTY_TYPE_H2D;
    } else if (copyType == RT_MEMCPY_DIR_D2D_UB && !isD2dCross8P) {
        return JettyType::JETTY_TYPE_D2D_IN_BOARD;
    }
    return JettyType::JETTY_TYPE_D2D_CROSS_BOARD;
}

rtError_t StreamJettyHandler::GetDriverAndDeviceId(const Stream* stream, Driver*& driver, uint32_t& deviceId)
{
    if (stream == nullptr || stream->Device_() == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Stream or device is null.");
        return RT_ERROR_INVALID_VALUE;
    }

    driver = stream->Device_()->Driver_();
    deviceId = stream->Device_()->Id_();

    if (driver == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Driver is null, device_id=%u.", deviceId);
        return RT_ERROR_INVALID_VALUE;
    }

    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::GetOrCreateStreamJettyContext(
    const Stream* stream, JettyType jettyType, StreamJettyContext*& jettyCtx)
{
    if (stream == nullptr || stream->Device_() == nullptr || stream->Device_()->GetJettyManager() == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    jettyCtx = stream->Device_()->GetJettyManager()->GetOrCreateStreamJettyContext(stream, jettyType);
    if (jettyCtx == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1023, "Alloc copy resource", "Too many streams with asynchronous copy tasks");
        return RT_ERROR_DRV_NO_RESOURCES;
    }

    return RT_ERROR_NONE;
}

// for normal/2d/batch copy
rtError_t StreamJettyHandler::CreateAndAppendWqe(
    const TaskInfo* task, StreamJettyContext* jettyCtx, AsyncWqeInputPara* input, AsyncWqeOutputPara* output)
{
    if (task == nullptr || task->stream == nullptr || jettyCtx == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    const Stream* stream = task->stream;
    Driver* driver = nullptr;
    uint32_t deviceId = 0U;
    rtError_t error = GetDriverAndDeviceId(stream, driver, deviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    if (jettyCtx->filledWqeCount >= jettyCtx->capacity) {
        error = jettyCtx->ExpandCapacity(driver);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "ExpandCapacity failed, capacity=%u, max_depth=%u, stream_id=%d, device_id=%u, retCode=%#x.",
            jettyCtx->capacity, StreamJettyContext::JETTY_DEPTH_MAX, stream->Id_(), stream->Device_()->Id_(), error);
        if (jettyCtx->capacity > JETTY_DEPTH_STANDARD) {
            jettyCtx->allocMode = JettyAllocMode::DIRECT;
        }
        RT_LOG(
            RT_LOG_DEBUG, "ExpandCapacity success, capacity=%u, wqe count=%u.", jettyCtx->capacity,
            jettyCtx->filledWqeCount);
    }

    const MemcpyAsyncTaskInfo* memcpyInfo = &(task->u.memcpyAsyncTaskInfo);
    // wqe buffer addr
    input->wqeBuffer = jettyCtx->GetNextWqeBuffer();
    // wqe buffer 可用大小
    input->size =
        (StreamJettyContext::WQE_BUFFER_DEPTH - (jettyCtx->filledWqeCount % StreamJettyContext::WQE_BUFFER_DEPTH)) *
        StreamJettyContext::WQE_SIZE;
    error = driver->AsyncDmaWqeConvert(deviceId, input, output);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "AsyncDmaWqeConvert failed, device_id=%u, size=%" PRIu64 " bytes, retCode=%#x.",
        deviceId, memcpyInfo->size, error);

    jettyCtx->filledWqeCount += output->wqeCnt;
    jettyCtx->taskWqeRecords.emplace_back(const_cast<TaskInfo*>(task), TaskWqeRecord{output->wqeCnt});

    RT_LOG(
        RT_LOG_DEBUG, "Create and append wqe success, stream_id=%d, task_id=%u, size=%" PRIu64 " bytes, wqeCount=%u.",
        stream->Id_(), task->id, memcpyInfo->size, output->wqeCnt);
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::HandleUbDmaTask(
    const TaskInfo* task, JettyType jettyType, AsyncWqeInputPara* input, AsyncWqeOutputPara* output)
{
    if (task == nullptr || task->stream == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    const Stream* stream = task->stream;

    if (!IsUbDmaCopyType(task->u.memcpyAsyncTaskInfo.copyType)) {
        return RT_ERROR_INVALID_VALUE;
    }
    RT_LOG(
        RT_LOG_DEBUG, "Handle UbDma task start, stream_id=%d, jettyType=" RT_ENUM_LOG_FORMAT("%d") ".", stream->Id_(),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(jettyType), JettyTypeToString(jettyType)));

    StreamJettyContext* jettyCtx = nullptr;
    // when jettyContext create, reserve jetty
    rtError_t error = GetOrCreateStreamJettyContext(stream, jettyType, jettyCtx);
    ERROR_RETURN_MSG_INNER(error, "Create jetty context failed, stream_id=%d, retCode=%#x.", stream->Id_(), error);
    error = CreateAndAppendWqe(task, jettyCtx, input, output);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Append wqe failed, stream_id=%d, retCode=%#x.", stream->Id_(), error);
    RT_LOG(
        RT_LOG_DEBUG,
        "Handle UbDma task success, stream_id=%d, jettyType=" RT_ENUM_LOG_FORMAT(
            "%d") ", filledWqeCount=%u, capacity=%u.",
        stream->Id_(), RT_ENUM_LOG_VALUE(static_cast<int32_t>(jettyType), JettyTypeToString(jettyType)),
        jettyCtx->filledWqeCount, jettyCtx->capacity);
    return RT_ERROR_NONE;
}

// NOP WQE创建接口, 批量添加NOP
rtError_t StreamJettyHandler::FillNopWqeForPartialBuffer(const Stream* stream, const StreamJettyContext* jettyCtx)
{
    if (stream == nullptr || jettyCtx == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (jettyCtx->filledWqeCount == 0U) {
        return RT_ERROR_NONE;
    }

    Driver* driver = nullptr;
    uint32_t deviceId = 0U;
    rtError_t error = GetDriverAndDeviceId(stream, driver, deviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    if (jettyCtx->wqeBuffers.empty()) {
        RT_LOG(RT_LOG_INFO, "No wqeBuffers to fill NOP, stream_id=%d.", stream->Id_());
        return RT_ERROR_NONE;
    }

    if (jettyCtx->filledWqeCount >= jettyCtx->capacity) {
        return RT_ERROR_NONE;
    }
    const uint32_t fillCount = jettyCtx->capacity - jettyCtx->filledWqeCount;
    const uint32_t bufferSize = fillCount * StreamJettyContext::WQE_SIZE;

    AsyncWqeInputPara input = {};
    input.wqeBuffer = jettyCtx->GetNextWqeBuffer();
    input.wqeType = static_cast<uint32_t>(DRV_ASYNC_DMA_TYPE_NOP);
    input.size = bufferSize;
    input.nop.nopCnt = fillCount;

    AsyncWqeOutputPara output = {};
    error = driver->AsyncDmaWqeConvert(deviceId, &input, &output);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "AsyncDmaWqeConvert failed, device_id=%u, bufferSize=%u, retCode=%#x.", deviceId,
        bufferSize, error);
    // 这里不可能触发wqe buffer扩容 不需要判断
    RT_LOG(
        RT_LOG_INFO, "Fill nop wqe success, stream_id=%d, count=%u, wqe_count=%u.", stream->Id_(), fillCount,
        jettyCtx->filledWqeCount);

    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::FillNopWqeOnCaptureEnd(const Stream* stream, JettyType jettyType)
{
    if (stream == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (stream->Device_() == nullptr || stream->Device_()->GetJettyManager() == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    const int32_t streamId = static_cast<int32_t>(stream->Id_());
    StreamJettyContext* jettyCtx = stream->Device_()->GetJettyManager()->GetStreamJettyContext(streamId, jettyType);
    if (jettyCtx == nullptr) {
        return RT_ERROR_NONE;
    }

    if (jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE) {
        RT_LOG(RT_LOG_INFO, "Skip filling NOP WQE for DWQE jetty, stream_id=%d.", streamId);
        return RT_ERROR_NONE;
    }

    if (jettyCtx->filledWqeCount == 0U) {
        RT_LOG(RT_LOG_INFO, "No WQE to fill NOP, stream_id=%d.", streamId);
        return RT_ERROR_NONE;
    }

    Driver* driver = nullptr;
    uint32_t deviceId = 0U;
    rtError_t error = GetDriverAndDeviceId(stream, driver, deviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    error = FillNopWqeForPartialBuffer(stream, jettyCtx);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "FillNopWqeForPartialBuffer failed, stream_id=%d, retCode=%#x.", stream->Id_(),
        error);

    error = jettyCtx->RoundUpCapacity(driver, deviceId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error,
        "RoundUpCapacity failed, capacity=%u, max_depth=%u, stream_id=%d, device_id=%u, retCode=%#x.",
        jettyCtx->capacity, StreamJettyContext::JETTY_DEPTH_MAX, stream->Id_(), stream->Device_()->Id_(), error);

    RT_LOG(
        RT_LOG_INFO, "FillNopWqeOnCaptureEnd success, stream_id=%d, totalValidWqeCount=%u.", streamId,
        jettyCtx->filledWqeCount);
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::FillWqeToDevice(
    const Stream* stream, const StreamJettyContext* jettyCtx, const JettyInfo& jettyInfo)
{
    if (stream == nullptr || jettyCtx == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE) {
        RT_LOG(RT_LOG_INFO, "Skip filling WQE to device for DWQE jetty, stream_id=%d.", stream->Id_());
        return RT_ERROR_NONE;
    }

    if (jettyCtx->wqeBuffers.empty() || jettyCtx->filledWqeCount == 0U) {
        RT_LOG(RT_LOG_INFO, "No WQE buffer to sync, stream_id=%d.", stream->Id_());
        return RT_ERROR_NONE;
    }

    Driver* driver = nullptr;
    uint32_t deviceId = 0U;
    rtError_t error = GetDriverAndDeviceId(stream, driver, deviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    AsyncWqeFillInfo fillInfo = {};
    fillInfo.jettyHandle.handle = jettyInfo.handle;
    uint32_t offset = 0U;
    for (size_t i = 0; i < jettyCtx->wqeBuffers.size(); ++i) {
        if (jettyCtx->wqeBuffers[i] == nullptr) {
            continue;
        }
        constexpr uint32_t size = StreamJettyContext::WQE_BUFFER_DEPTH * StreamJettyContext::WQE_SIZE;
        fillInfo.offset = offset;
        fillInfo.srcWqe = jettyCtx->wqeBuffers[i].get();
        fillInfo.size = size;

        error = driver->AsyncDmaWqeFill(deviceId, &fillInfo);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "AsyncDmaWqeFill failed, stream_id=%d, buf_idx=%zu, retCode=%#x.", stream->Id_(), i,
                error);
            return error;
        }
        offset += size;
    }

    RT_LOG(RT_LOG_DEBUG, "Sync wqe buffer to device success, stream_id=%d.", stream->Id_());
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(
    const Stream* stream, const StreamJettyContext* jettyCtx, const JettyInfo& jettyInfo)
{
    if (stream == nullptr || jettyCtx == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (jettyCtx->taskWqeRecords.empty()) {
        RT_LOG(RT_LOG_INFO, "No SQE positions to update, stream_id=%d.", stream->Id_());
        return RT_ERROR_NONE;
    }

    Driver* driver = nullptr;
    uint32_t deviceId = 0U;
    rtError_t error = GetDriverAndDeviceId(stream, driver, deviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    NULL_PTR_RETURN(stream->Device_()->GetTaskFactory(), RT_ERROR_INVALID_VALUE);

    for (const auto& record : jettyCtx->taskWqeRecords) {
        TaskInfo* taskInfo = record.first;
        const uint32_t wqeCount = record.second.wqeCount;
        if (taskInfo == nullptr) {
            continue;
        }

        const uint32_t taskId = taskInfo->id;
        MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
        memcpyAsyncTaskInfo->ubDma.jettyId = jettyInfo.jettyId;
        memcpyAsyncTaskInfo->ubDma.dieId = jettyInfo.dieId;
        memcpyAsyncTaskInfo->ubDma.functionId = jettyInfo.functionId;
        memcpyAsyncTaskInfo->ubDma.pi = wqeCount;

        TaskSqeBuffer sqeBuffer = {};
        rtDavidSqe_t* davidSqe = RtPtrToPtr<rtDavidSqe_t*>(sqeBuffer.data);
        taskInfo->bindFlag = taskInfo->stream->GetBindFlag();
        taskInfo->isNoRingbuffer = 1U;

        ConstructDavidAsyncUbDbSqe(taskInfo, davidSqe);
        davidSqe->phSqe.header.headUpdate = 0U;

        uint8_t* hostSqeAddr = stream->GetHostSqeAddrByPos(taskInfo->pos);
        COND_RETURN_ERROR(
            hostSqeAddr == nullptr, RT_ERROR_INVALID_VALUE,
            "Get host sqe addr failed, stream_id=%d, task_id=%u, task_pos=%u.", stream->Id_(), taskId, taskInfo->pos);

        const errno_t rc = memcpy_s(hostSqeAddr, SQE_SIZE_UNIT, RtPtrToPtr<void*>(davidSqe), SQE_SIZE_UNIT);
        COND_RETURN_ERROR(
            rc != EOK, RT_ERROR_SEC_HANDLE, "memcpy_s failed for SQE update, stream_id=%d, task_id=%u, rc=%d.",
            stream->Id_(), taskId, static_cast<int32_t>(rc));

        if (stream->Model_() != nullptr && stream->Model_()->IsSendSqe()) {
            void* deviceSqeAddr = stream->GetDeviceSqeAddrByPos(taskInfo->pos);
            COND_RETURN_ERROR(
                deviceSqeAddr == nullptr, RT_ERROR_INVALID_VALUE,
                "Get device sqe addr failed, stream_id=%d, task_id=%u, task_pos=%u.", stream->Id_(), taskId,
                taskInfo->pos);

            error = driver->MemCopySync(
                deviceSqeAddr, SQE_SIZE_UNIT, RtPtrToPtr<void*>(davidSqe), SQE_SIZE_UNIT, RT_MEMCPY_HOST_TO_DEVICE);
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error, "Copy sqe to device failed, stream_id=%d, retCode=%#x.", stream->Id_(),
                error);
        }

        RT_LOG(
            RT_LOG_DEBUG,
            "Update Ubdma sqe, stream_id=%d, task_id=%u, wqeCount=%u, jetty_id=%u, die_id=%u, func_id=%u.",
            stream->Id_(), taskId, wqeCount, jettyInfo.jettyId, jettyInfo.dieId, jettyInfo.functionId);
    }

    RT_LOG(
        RT_LOG_DEBUG, "Update Ubdma sqe success, stream_id=%d, posCount=%zu.", stream->Id_(),
        jettyCtx->taskWqeRecords.size());
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::ReConstructDwqeSqeForUbdma(
    const Stream* stream, const StreamJettyContext* jettyCtx, const TaskInfo* taskInfo, const uint32_t wqeStartIndex,
    const uint32_t wqeCount)
{
    uint8_t* const firstSqe = stream->GetHostSqeAddrByPos(taskInfo->pos);
    COND_RETURN_ERROR(
        firstSqe == nullptr, RT_ERROR_INVALID_VALUE,
        "Get first DWQE SQE addr failed, stream_id=%d, task_id=%u, task_pos=%u.", stream->Id_(), taskInfo->id,
        taskInfo->pos);

    ConstructDavidDwqeSqeHeader(taskInfo, RtPtrToPtr<rtDavidSqe_t*>(firstSqe));

    auto* const davidSqe = RtPtrToPtr<rtDavidSqe_t*>(firstSqe);
    auto& sqe = davidSqe->davidAsyncDmaDirectSqe;
    const auto& ubDma = taskInfo->u.memcpyAsyncTaskInfo.ubDma;
    sqe.jettyId = ubDma.jettyId;
    sqe.dieId = ubDma.dieId;
    sqe.funcId = ubDma.functionId;

    for (uint32_t wqeIndex = 0U; wqeIndex < wqeCount; ++wqeIndex) {
        const uint32_t globalWqeIndex = wqeStartIndex + wqeIndex;
        const uint32_t bufferIndex = globalWqeIndex / StreamJettyContext::WQE_BUFFER_DEPTH;
        const uint32_t bufferOffset =
            (globalWqeIndex % StreamJettyContext::WQE_BUFFER_DEPTH) * StreamJettyContext::WQE_SIZE;

        COND_RETURN_ERROR(
            bufferIndex >= jettyCtx->wqeBuffers.size() || jettyCtx->wqeBuffers[bufferIndex] == nullptr,
            RT_ERROR_INVALID_VALUE,
            "DWQE WQE buffer index out of range or buffer is null, stream_id=%d, task_id=%u, "
            "wqe_index=%u, buffer_index=%u, buffer_count=%zu.",
            stream->Id_(), taskInfo->id, globalWqeIndex, bufferIndex, jettyCtx->wqeBuffers.size());

        uint8_t* const wqeSqe = firstSqe + (wqeIndex + 1U) * SQE_SIZE_UNIT;
        const uint8_t* const wqe = jettyCtx->wqeBuffers[bufferIndex].get() + bufferOffset;

        const errno_t ret = memcpy_s(wqeSqe, SQE_SIZE_UNIT, wqe, StreamJettyContext::WQE_SIZE);
        COND_RETURN_ERROR(
            ret != EOK, RT_ERROR_SEC_HANDLE,
            "Copy DWQE WQE to host SQE failed, stream_id=%d, task_id=%u, "
            "task_pos=%u, wqe_index=%u, retCode=%d.",
            stream->Id_(), taskInfo->id, taskInfo->pos, wqeIndex, ret);
    }

    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::UpdateDwqeSqeWithJettyInfo(
    const Stream* stream, const StreamJettyContext* jettyCtx, const JettyInfo& jettyInfo)
{
    Driver* driver = nullptr;
    uint32_t deviceId = 0U;
    rtError_t error = GetDriverAndDeviceId(stream, driver, deviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    uint32_t processedWqeCount = 0U;
    for (const auto& record : jettyCtx->taskWqeRecords) {
        TaskInfo* const taskInfo = record.first;
        const uint32_t wqeCount = record.second.wqeCount;
        if (taskInfo == nullptr || wqeCount == 0U) {
            continue;
        }

        auto* const memcpyInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
        memcpyInfo->ubDma.jettyId = jettyInfo.jettyId;
        memcpyInfo->ubDma.dieId = jettyInfo.dieId;
        memcpyInfo->ubDma.functionId = jettyInfo.functionId;
        taskInfo->bindFlag = taskInfo->stream->GetBindFlag();
        taskInfo->isNoRingbuffer = 1U;

        error = ReConstructDwqeSqeForUbdma(stream, jettyCtx, taskInfo, processedWqeCount, wqeCount);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

        if (stream->Model_() != nullptr && stream->Model_()->IsSendSqe()) {
            void* const deviceSqeAddr = stream->GetDeviceSqeAddrByPos(taskInfo->pos);
            uint8_t* const hostSqeAddr = stream->GetHostSqeAddrByPos(taskInfo->pos);
            COND_RETURN_ERROR(
                deviceSqeAddr == nullptr || hostSqeAddr == nullptr, RT_ERROR_INVALID_VALUE,
                "Get DWQE SQE addr failed, stream_id=%d, task_id=%u, task_pos=%u.", stream->Id_(), taskInfo->id,
                taskInfo->pos);

            const uint64_t dwqeSqeBytes = (1U + wqeCount) * SQE_SIZE_UNIT;
            error =
                driver->MemCopySync(deviceSqeAddr, dwqeSqeBytes, hostSqeAddr, dwqeSqeBytes, RT_MEMCPY_HOST_TO_DEVICE);
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error,
                "Copy DWQE SQE to device failed, stream_id=%d, task_id=%u, task_pos=%u, retCode=%#x.", stream->Id_(),
                taskInfo->id, taskInfo->pos, error);
        }
        processedWqeCount += wqeCount;
    }

    return RT_ERROR_NONE;
}

static void RollbackJetty(JettyManager* jettyMgr, int32_t streamId, JettyType type)
{
    const rtError_t rollbackError = jettyMgr->UnbindJettyForStream(streamId, type);
    if (rollbackError != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Rollback jetty failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId,
            JettyTypeName(type), static_cast<int32_t>(type), rollbackError);
    }
}

void StreamJettyHandler::RollbackDwqeJetty(Model* const mdl)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    JettyManager* const jettyMgr = mdl->Context_()->Device_()->GetJettyManager();

    for (Stream* const stream : mdl->StreamList_()) {
        const int32_t streamId = stream->Id_();
        const auto* const ctx = jettyMgr->GetStreamJettyContext(streamId, type);
        if (ctx == nullptr || ctx->jettyHandle == 0ULL) {
            continue;
        }
        RollbackJetty(jettyMgr, streamId, type);
    }
}

rtError_t StreamJettyHandler::BindJetty(Stream* stream, JettyType type, const Model* excludeMdl)
{
    NULL_PTR_RETURN(stream, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(stream->Device_(), RT_ERROR_INVALID_VALUE);
    JettyManager* jettyMgr = stream->Device_()->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);
    const int32_t streamId = stream->Id_();
    StreamJettyContext* jettyCtx = jettyMgr->GetStreamJettyContext(streamId, type);
    if (jettyCtx == nullptr || jettyCtx->filledWqeCount == 0U) {
        RT_LOG(
            RT_LOG_DEBUG, "No ub dma task, stream_id=%d, jetty_type=" RT_ENUM_LOG_FORMAT("%d") ".", streamId,
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)));
        return RT_ERROR_NONE;
    }

    if (jettyCtx->jettyHandle != 0ULL) {
        RT_LOG(
            RT_LOG_DEBUG, "Jetty already bound, skip sync, stream_id=%d, jetty_type=" RT_ENUM_LOG_FORMAT("%d") ".",
            streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)));
        return RT_ERROR_NONE;
    }

    rtError_t error = jettyMgr->BindJettyForStream(streamId, excludeMdl, type);
    ERROR_RETURN_MSG_INNER(error, "BindJettyForStream failed, stream_id=%d, retCode=%#x.", streamId, error);

    JettyInfo jettyInfo = {};
    error = jettyMgr->GetJettyInfoForStream(streamId, type, jettyInfo);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackJetty(jettyMgr, streamId, type),
        "GetJettyInfoForStream failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId, JettyTypeName(type),
        static_cast<int32_t>(type), error);

    error = FillWqeToDevice(stream, jettyCtx, jettyInfo);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackJetty(jettyMgr, streamId, type),
        "FillWqeToDevice failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId, JettyTypeName(type),
        static_cast<int32_t>(type), error);

    error = jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE ?
                UpdateDwqeSqeWithJettyInfo(stream, jettyCtx, jettyInfo) :
                UpdateUbdmaSqeWithJettyInfo(stream, jettyCtx, jettyInfo);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackJetty(jettyMgr, streamId, type),
        "Update SQE with Jetty info failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId, JettyTypeName(type),
        static_cast<int32_t>(type), error);
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::ResetJettyCi(
    JettyManager* jettyMgr, Stream* stream, JettyType type, const StreamJettyContext* ctx)
{
    if (jettyMgr == nullptr || ctx == nullptr || stream == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    const int32_t streamId = stream->Id_();
    JettyInfo jettyInfo = {};
    rtError_t error = jettyMgr->GetJettyInfoForStream(streamId, type, jettyInfo);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "GetJettyInfoForStream failed, stream_id=%d, retCode=%#x.", streamId, error);

    rtUbDbInfo_t dbInfo = {};
    dbInfo.wrCqe = 0U;
    dbInfo.dbNum = static_cast<uint8_t>(UB_DOORBELL_NUM_MIN);
    dbInfo.info[0].dieId = static_cast<uint16_t>(std::min(jettyInfo.dieId, static_cast<uint32_t>(UINT16_MAX)));
    dbInfo.info[0].jettyId = static_cast<uint16_t>(std::min(jettyInfo.jettyId, static_cast<uint32_t>(UINT16_MAX)));
    dbInfo.info[0].functionId =
        static_cast<uint16_t>(std::min(jettyInfo.functionId, static_cast<uint32_t>(UINT16_MAX)));
    const uint32_t piVal = ctx->capacity - ctx->filledWqeCount;
    dbInfo.info[0].piValue = static_cast<uint16_t>(std::min(piVal, static_cast<uint32_t>(UINT16_MAX)));
    NULL_PTR_RETURN(stream->Context_(), RT_ERROR_INVALID_VALUE);
    Stream* ctrlStream = stream->Context_()->GetCtrlSQStream();
    NULL_PTR_RETURN(ctrlStream, RT_ERROR_INVALID_VALUE);
    error = StreamUbDbSend(&dbInfo, ctrlStream, static_cast<uint16_t>(UbDmaSqeSource::RT_UBDMA_SOURCE_MODEL_EXE));
    RT_LOG(
        RT_LOG_INFO, "ResetJettyCi: stream_id=%d, dieId=%u, functionId=%u, jettyId=%u, piValue=%u.", streamId,
        jettyInfo.dieId, jettyInfo.functionId, jettyInfo.jettyId, dbInfo.info[0].piValue);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "send ub doorbell failed, stream_id=%d, retCode=%#x.", streamId, error);

    error = ctrlStream->Synchronize();
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "ub doorbell sync failed, stream_id=%d, retCode=%#x.", streamId, error);

    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::RecycleJetty(Stream* stream, JettyType type, uint32_t& count)
{
    NULL_PTR_RETURN(stream, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(stream->Device_(), RT_ERROR_INVALID_VALUE);
    JettyManager* jettyMgr = stream->Device_()->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);
    const int32_t streamId = stream->Id_();
    StreamJettyContext* jettyCtx = jettyMgr->GetStreamJettyContext(streamId, type);
    if (jettyCtx == nullptr || jettyCtx->jettyHandle == 0ULL) {
        return RT_ERROR_NONE;
    }
    if (jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE) {
        const rtError_t error = jettyMgr->UnbindJettyForStream(streamId, type);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "UnbindJettyForStream failed, stream_id=%d, type=%s(%d), retCode=%#x.",
            streamId, JettyTypeName(type), static_cast<int32_t>(type), error);
        count++;
        return RT_ERROR_NONE;
    }
    rtError_t error = ResetJettyCi(jettyMgr, stream, type, jettyCtx);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "ResetJettyCi failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId,
        JettyTypeName(type), static_cast<int32_t>(type), error);

    if (jettyCtx->allocMode == JettyAllocMode::POOLED) {
        error = jettyMgr->UnbindJettyForStream(streamId, type);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "UnbindJettyForStream failed, stream_id=%d, type=%s(%d), retCode=%#x.",
            streamId, JettyTypeName(type), static_cast<int32_t>(type), error);
        count++;
    }
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::ReleaseJetty(Stream* const stream, JettyType type, bool deleteContext)
{
    NULL_PTR_RETURN(stream, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(stream->Device_(), RT_ERROR_INVALID_VALUE);
    JettyManager* jettyMgr = stream->Device_()->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);
    const int32_t streamId = stream->Id_();
    StreamJettyContext* jettyCtx = jettyMgr->GetStreamJettyContext(streamId, type);
    if (jettyCtx == nullptr) {
        return RT_ERROR_NONE;
    }

    const uint64_t savedHandle = jettyCtx->jettyHandle;
    rtError_t error = RT_ERROR_NONE;
    if (savedHandle != 0ULL) {
        error = jettyMgr->FreeJettyByHandle(savedHandle, jettyCtx->allocMode, type);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "FreeJettyByHandle failed, stream_id=%d, handle=%" PRIu64 ", retCode=%#x.",
            streamId, savedHandle, error);
    } else {
        // do nothing
    }

    jettyCtx->jettyHandle = 0ULL;
    if (deleteContext) {
        Driver* driver = stream->Device_()->Driver_();
        if (!jettyCtx->wqeBuffers.empty() && driver != nullptr) {
            jettyCtx->ReleaseBuffers(driver);
        }
        jettyMgr->DeleteStreamJettyContext(streamId, type);
    }
    return error;
}

rtError_t StreamJettyHandler::PrepareDwqeJetty(Model* const mdl)
{
    if (!mdl->IsUseDwqe()) {
        return RT_ERROR_NONE;
    }

    Device* const device = mdl->Context_()->Device_();
    JettyManager* const jettyMgr = device->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);

    std::vector<std::pair<Stream*, StreamJettyContext*>> copyStreams;
    for (Stream* const stream : mdl->StreamList_()) {
        StreamJettyContext* const ctx = jettyMgr->GetStreamJettyContext(stream->Id_(), JettyType::JETTY_TYPE_H2D);
        if (ctx == nullptr || ctx->taskWqeRecords.empty()) {
            continue;
        }
        copyStreams.emplace_back(stream, ctx);
    }

    if (copyStreams.empty()) {
        mdl->SetUseDwqe(false);
        return RT_ERROR_NONE;
    }

    // 每条实际拷贝流预留一个 DWQE Jetty。
    for (const auto& entry : copyStreams) {
        const auto* const ctx = entry.second;
        COND_RETURN_ERROR_MSG_INNER(
            ctx->wqeBuffers.empty() || ctx->wqeBuffers.front() == nullptr, RT_ERROR_INVALID_VALUE,
            "Host WQE buffer is empty, stream_id=%d.", entry.first->Id_());

        const rtError_t error = jettyMgr->PreAllocJetty(JettyType::JETTY_TYPE_H2D_DWQE);
        ERROR_RETURN_MSG_INNER(
            error, "PreAlloc DWQE jetty failed, stream_id=%d, retCode=%#x.", entry.first->Id_(),
            static_cast<uint32_t>(error));
    }

    for (const auto& entry : copyStreams) {
        Stream* const copyStream = entry.first;
        StreamJettyContext* const copyCtx = entry.second;

        const rtError_t error = jettyMgr->ChangeStreamJettyContextType(
            copyStream->Id_(), JettyType::JETTY_TYPE_H2D, JettyType::JETTY_TYPE_H2D_DWQE);
        ERROR_RETURN_MSG_INNER(
            error, "Change jetty context type failed, stream_id=%d, retCode=%#x.", copyStream->Id_(),
            static_cast<uint32_t>(error));
        copyCtx->allocMode = JettyAllocMode::POOLED;
    }
    RT_LOG(
        RT_LOG_INFO, "Prepare DWQE Jetty success, model_id=%u, copy_stream_count=%zu.", mdl->Id_(), copyStreams.size());
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::RefreshModelJettyInfoList(Model* const mdl)
{
    NULL_PTR_RETURN(mdl, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(mdl->Context_(), RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(mdl->Context_()->Device_(), RT_ERROR_INVALID_VALUE);
    JettyManager* jettyMgr = mdl->Context_()->Device_()->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);

    mdl->ClearJettyInfoList();

    for (Stream* stm : mdl->StreamList_()) {
        if (stm == nullptr) {
            continue;
        }
        const int32_t streamId = stm->Id_();
        for (const JettyType type :
             {JettyType::JETTY_TYPE_H2D, JettyType::JETTY_TYPE_D2D_IN_BOARD, JettyType::JETTY_TYPE_D2D_CROSS_BOARD}) {
            StreamJettyContext* jettyCtx = jettyMgr->GetStreamJettyContext(streamId, type);
            if (jettyCtx == nullptr || jettyCtx->jettyHandle == 0ULL || jettyCtx->filledWqeCount == 0U) {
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
            info.piValue = static_cast<uint16_t>(std::min(piVal, static_cast<uint32_t>(UINT16_MAX)));
            info.sqId = stm->GetSqId();

            mdl->SetJettyInfo(info);
            RT_LOG(
                RT_LOG_DEBUG,
                "Refresh jetty info, stream_id=%d, type=" RT_ENUM_LOG_FORMAT(
                    "%d") ", jetty_id=%u, die_id=%u, func_id=%u, pi_value=%u.",
                streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), info.jettyId,
                info.dieId, info.functionId, info.piValue);
        }
    }

    RT_LOG(RT_LOG_DEBUG, "RefreshModelJettyInfoList success, model_id=%u.", mdl->Id_());
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
