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
#include "memory_task.h"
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
#include "capture_adapt.hpp"
#include <algorithm>
#include <iterator>
#include <numeric>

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

rtError_t StreamJettyHandler::PrepareModelMemcpyWqe(Stream* stm, PreparedMemcpyWqe& wqe, uint32_t& sqeNum)
{
    if (!IsUbDmaCopyType(wqe.copyType)) {
        return RT_ERROR_NONE;
    }
    wqe.jettyType = ConvertCopyTypeToJettyType(wqe.copyType, wqe.isD2dCross8P);
    AsyncWqeInputPara& input = wqe.input;
    AsyncWqeOutputPara& output = wqe.output;

    Stream* curLaunchMdlStm = nullptr;
    if (stm->IsAutoSplitSq()) {
        const AutoSplitSqContext* const masterSplitCtx = stm->GetAutoSplitCtx();
        NULL_PTR_RETURN(masterSplitCtx, RT_ERROR_INVALID_VALUE);
        curLaunchMdlStm = masterSplitCtx->slaveStreams.empty() ? stm : masterSplitCtx->slaveStreams.back();
    } else {
        curLaunchMdlStm = stm->GetCaptureStream();
    }
    NULL_PTR_RETURN(curLaunchMdlStm, RT_ERROR_INVALID_VALUE);

    // 若一个 SQE 就会触发级联，直接按新流从位置 0 开始编排。
    const bool needsStreamExpansion = NeedCascadeExpandStream(curLaunchMdlStm, 1U);
    JettyManager* const manager = curLaunchMdlStm->Device_()->GetJettyManager();
    NULL_PTR_RETURN(manager, RT_ERROR_INVALID_VALUE);
    StreamJettyContext* const jettyCtx = manager->GetStreamJettyContext(curLaunchMdlStm->Id_(), wqe.jettyType);
    const uint32_t firstWqePos = (needsStreamExpansion || jettyCtx == nullptr) ? 0U : jettyCtx->filledWqeCount;
    COND_RETURN_AND_MSG_OUTER(
        firstWqePos >= StreamJettyContext::JETTY_DEPTH_MAX, RT_ERROR_JETTY_LIMIT, ErrorCode::EE1023,
        "Preparing asynchronous copy tasks",
        RtFmtMsg(
            "The asynchronous copy queue cannot expand from %u to %u WQE slots because the limit is %u slots "
            "(used=%u). Reduce the number of asynchronous copy tasks on the stream. For batch or 2D copies, "
            "reduce numBatches for aclrtMemcpyBatchAsync or height for aclrtMemcpy2dAsync",
            jettyCtx->capacity, jettyCtx->capacity + StreamJettyContext::WQE_BUFFER_DEPTH,
            StreamJettyContext::JETTY_DEPTH_MAX, firstWqePos));
    input.size = (StreamJettyContext::WQE_BUFFER_DEPTH - firstWqePos % StreamJettyContext::WQE_BUFFER_DEPTH) *
                 StreamJettyContext::WQE_SIZE;
    Driver* const driver = curLaunchMdlStm->Device_()->Driver_();

    // 1.申请临时内存，计算wqecount并填充到临时内存中
    void* buffer = nullptr;
    rtError_t error = driver->HostMemAlloc(&buffer, input.size, 0U);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "Failed to alloc host memory, retCode=%#x.", error);
    input.wqeBuffer = RtPtrToPtr<uint8_t*>(buffer);
    error = driver->AsyncDmaWqeConvert(curLaunchMdlStm->Device_()->Id_(), &input, &output);
    ERROR_RETURN_MSG_INNER(error, "Convert model memcpy WQE failed, stream_id=%d, retCode=%#x.", stm->Id_(), error);

    // 2.把每一个异步拷贝任务当作图中最后一个，根据累计WQE数，计算Jetty分片情况，以预留SQE
    std::vector<uint32_t> jettyDepths;
    error = StreamJettyContext::OrchestrateJetty(firstWqePos + output.wqeCnt, jettyDepths);
    ERROR_RETURN_MSG_INNER(
        error, "Orchestrate model memcpy jetty failed during asynchronous copy task submission, retCode=%#x.", error);
    TaskWqeRecord record;
    record.hostWqeBufferFirstPos = firstWqePos;
    record.wqeCount = output.wqeCnt;

    // 3.计算当前任务跨Jetty数量，即sqeNum
    uint32_t sliceBegin = 0U;
    sqeNum = 0U;
    for (const uint32_t depth : jettyDepths) {
        if (StreamJettyContext::CalcTaskWqeCountInJetty(record, sliceBegin, depth) != 0U) {
            ++sqeNum;
        }
        sliceBegin += depth;
    }
    // 多 SQE 任务触发级联时，既要保证 AllocTask 仍会切流，也要容纳新流的全部分片。
    if (firstWqePos != 0U && sqeNum > 1U && NeedCascadeExpandStream(curLaunchMdlStm, sqeNum)) {
        error = StreamJettyContext::OrchestrateJetty(output.wqeCnt, jettyDepths);
        ERROR_RETURN_MSG_INNER(error, "Orchestrate jetty for new stream failed, retCode=%#x.", error);
        sqeNum = std::max(sqeNum, static_cast<uint32_t>(jettyDepths.size()));
    }
    COND_RETURN_AND_MSG_INNER(
        sqeNum == 0U || sqeNum > SQE_NUM_PER_DAVID_TASK_MAX, RT_ERROR_INVALID_VALUE,
        "Invalid memcpy SQE count, sqe_num=%u, wqe_count=%u.", sqeNum, output.wqeCnt);
    RT_LOG(
        RT_LOG_INFO,
        "PrepareModelMemcpyWqe success, stream_id=%d, active_stream_id=%d, jetty_type=" RT_ENUM_LOG_FORMAT(
            "%d") ", first_wqe_pos=%u, wqe_count=%u, sqe_num=%u, buffer_size=%u, initial_stream_expansion=%u.",
        stm->Id_(), curLaunchMdlStm->Id_(),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(wqe.jettyType), JettyTypeToString(wqe.jettyType)), firstWqePos,
        output.wqeCnt, sqeNum, input.size, static_cast<uint32_t>(needsStreamExpansion));
    return RT_ERROR_NONE;
}

// for normal/2d/batch copy
rtError_t StreamJettyHandler::CreateAndAppendWqe(
    TaskInfo* task, StreamJettyContext* jettyCtx, AsyncWqeInputPara* input, AsyncWqeOutputPara* output)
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
        RT_LOG(
            RT_LOG_DEBUG, "ExpandCapacity success, capacity=%u, wqe count=%u.", jettyCtx->capacity,
            jettyCtx->filledWqeCount);
    }

    const MemcpyAsyncTaskInfo* memcpyInfo = &(task->u.memcpyAsyncTaskInfo);
    const uint32_t availableSize =
        (StreamJettyContext::WQE_BUFFER_DEPTH - (jettyCtx->filledWqeCount % StreamJettyContext::WQE_BUFFER_DEPTH)) *
        StreamJettyContext::WQE_SIZE;
    if (input->wqeBuffer != nullptr) {
        const size_t wqeSize = static_cast<size_t>(output->wqeCnt) * StreamJettyContext::WQE_SIZE;
        COND_RETURN_AND_MSG_INNER(
            wqeSize > availableSize || wqeSize > input->size, RT_ERROR_INVALID_VALUE,
            "Prepared WQEs exceed buffer capacity, stream_id=%d, size=%zu, available=%u.", stream->Id_(), wqeSize,
            availableSize);
        if (wqeSize != 0U) {
            const errno_t rc = memcpy_s(jettyCtx->GetNextWqeBuffer(), availableSize, input->wqeBuffer, wqeSize);
            COND_RETURN_AND_MSG_INNER(
                rc != EOK, RT_ERROR_SEC_HANDLE, "Append prepared WQE failed, stream_id=%d, size=%zu, rc=%d.",
                stream->Id_(), wqeSize, static_cast<int32_t>(rc));
        }
    } else {
        input->wqeBuffer = jettyCtx->GetNextWqeBuffer();
        input->size = availableSize;
        error = driver->AsyncDmaWqeConvert(deviceId, input, output);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "AsyncDmaWqeConvert failed, device_id=%u, size=%" PRIu64 ", retCode=%#x.",
            deviceId, memcpyInfo->size, error);
    }

    TaskWqeRecord taskWqeRecord;
    taskWqeRecord.wqeCount = output->wqeCnt;
    taskWqeRecord.hostWqeBufferFirstPos = jettyCtx->filledWqeCount;
    jettyCtx->taskWqeRecords.push_back({task, taskWqeRecord});
    jettyCtx->filledWqeCount += output->wqeCnt;
    RT_LOG(
        RT_LOG_DEBUG, "Create and append wqe success, stream_id=%d, task_id=%u, size=%" PRIu64 " bytes, wqeCount=%u.",
        stream->Id_(), task->id, memcpyInfo->size, output->wqeCnt);
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::HandleUbDmaTask(
    TaskInfo* task, JettyType jettyType, AsyncWqeInputPara* input, AsyncWqeOutputPara* output)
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
rtError_t StreamJettyHandler::FillNopWqeForWqeBuffer(
    const Stream* stream, const StreamJettyContext* jettyCtx, uint32_t nopCount)
{
    if (stream == nullptr || jettyCtx == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (jettyCtx->filledWqeCount == 0U || nopCount == 0U) {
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

    const uint32_t bufferSize = nopCount * StreamJettyContext::WQE_SIZE;

    AsyncWqeInputPara input = {};
    input.wqeBuffer = jettyCtx->GetNextWqeBuffer();
    input.wqeType = static_cast<uint32_t>(DRV_ASYNC_DMA_TYPE_NOP);
    input.size = bufferSize;
    input.nop.nopCnt = nopCount;

    AsyncWqeOutputPara output = {};
    error = driver->AsyncDmaWqeConvert(deviceId, &input, &output);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "AsyncDmaWqeConvert failed, device_id=%u, bufferSize=%u, retCode=%#x.", deviceId,
        bufferSize, error);
    // 这里不可能触发wqe buffer扩容 不需要判断
    RT_LOG(
        RT_LOG_INFO, "Fill nop wqe success, stream_id=%d, count=%u, wqe_count=%u.", stream->Id_(), nopCount,
        jettyCtx->filledWqeCount);

    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::PrepareJettyOnModelEnd(const Stream* stream, JettyType jettyType)
{
    if (stream == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (stream->Device_() == nullptr || stream->Device_()->GetJettyManager() == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    const int32_t streamId = static_cast<int32_t>(stream->Id_());
    JettyManager* jettyMgr = stream->Device_()->GetJettyManager();
    StreamJettyContext* jettyCtx = jettyMgr->GetStreamJettyContext(streamId, jettyType);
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

    std::vector<uint32_t> jettyDepths;
    rtError_t error = RT_ERROR_NONE;

    // 如果未分配过，则先编排Jetty队列深度并初始化jettyhandlelist；如果jettyhandlelist不为空，则只预分配没分配过的Jetty
    if (jettyCtx->jettyHandleList.empty()) {
        error = jettyCtx->OrchestrateJetty(jettyDepths);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to orchestrate jetty, stream_id=%d, jettyType=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.",
            streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(jettyType), JettyTypeToString(jettyType)), error);
        jettyCtx->jettyHandleList.reserve(jettyDepths.size());
        for (const uint32_t depth : jettyDepths) {
            jettyCtx->jettyHandleList.emplace_back(depth, 0ULL);
        }
    } else {
        for (const auto& jetty : jettyCtx->jettyHandleList) {
            if (jetty.second == 0ULL) {
                jettyDepths.push_back(jetty.first);
            }
        }
    }
    // 统计Jetty队列总深度时要累加JettyHandleList的所有深度
    const uint32_t allJettyDepthSum = std::accumulate(
        jettyCtx->jettyHandleList.begin(), jettyCtx->jettyHandleList.end(), 0U,
        [](uint32_t sum, const auto& jetty) { return sum + jetty.first; });

    // 每张图按自己的最终需求创建实际资源，放入 pool
    error = jettyMgr->PreAllocJetty(jettyType, jettyDepths);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to preAlloc Jetty, stream_id=%d, jettyType=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.", streamId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(jettyType), JettyTypeToString(jettyType)), error);

    // 填充NOP WQE
    const uint32_t nopCount = allJettyDepthSum - jettyCtx->filledWqeCount;
    error = FillNopWqeForWqeBuffer(stream, jettyCtx, nopCount);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "FillNopWqeForWqeBuffer failed, stream_id=%d, retCode=%#x.", stream->Id_(),
        error);

    RT_LOG(
        RT_LOG_INFO, "PrepareJettyOnModelEnd success, stream_id=%d, totalValidWqeCount=%u.", streamId,
        jettyCtx->filledWqeCount);
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::FillWqeToDevice(const Stream* stream, const StreamJettyContext* jettyCtx)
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

    uint32_t hostWqeBufferPos = 0U;
    for (const auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
        COND_RETURN_ERROR(
            jettyHandleInfo.second == 0ULL, RT_ERROR_INVALID_VALUE,
            "Missing jetty handle during WQE fill, stream_id=%d, depth=%u.", stream->Id_(), jettyHandleInfo.first);
        uint32_t offset = 0U;
        uint32_t remainingWqeCount = jettyHandleInfo.first; // 指定深度jetty待拷贝wqe数，包含nop wqe
        while (remainingWqeCount != 0U) {
            const uint32_t copyWqeCount = std::min(
                remainingWqeCount,
                StreamJettyContext::WQE_BUFFER_DEPTH - hostWqeBufferPos % StreamJettyContext::WQE_BUFFER_DEPTH);
            AsyncWqeFillInfo fillInfo = {};
            fillInfo.jettyHandle.handle = jettyHandleInfo.second;
            fillInfo.offset = offset;
            fillInfo.srcWqe = jettyCtx->GetWqeBufferByPos(hostWqeBufferPos);
            fillInfo.size = copyWqeCount * StreamJettyContext::WQE_SIZE;
            error = driver->AsyncDmaWqeFill(deviceId, &fillInfo);
            if (error != RT_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_ERROR,
                    "Failed to fill WQE to device, stream_id=%d, "
                    "handle=%" PRIu64 ", offset=%u, retCode=%#x.",
                    stream->Id_(), jettyHandleInfo.second, offset, error);
                return error;
            }
            hostWqeBufferPos += copyWqeCount;
            remainingWqeCount -= copyWqeCount;
            offset += fillInfo.size;
        }
    }

    RT_LOG(RT_LOG_DEBUG, "Sync wqe buffer to device success, stream_id=%d.", stream->Id_());
    return RT_ERROR_NONE;
}

static rtError_t UpdateUbdmaTaskHostSqe(TaskInfo* task, uint32_t sqeIndex, const rtDavidSqe_t& davidSqe)
{
    Stream* const stream = task->stream;
    const uint32_t sqePos = task->pos + sqeIndex;
    uint8_t* const hostSqeBase = stream->GetHostSqeAddrByPos(task->pos);
    COND_RETURN_ERROR(
        hostSqeBase == nullptr, RT_ERROR_INVALID_VALUE, "Get host SQE address failed, stream_id=%d, task_pos=%u.",
        stream->Id_(), sqePos);
    uint8_t* const hostSqeAddr = hostSqeBase + static_cast<size_t>(sqeIndex) * SQE_SIZE_UNIT;

    // 更新 Host SQE
    const errno_t rc = memcpy_s(hostSqeAddr, SQE_SIZE_UNIT, &davidSqe, SQE_SIZE_UNIT);
    COND_RETURN_ERROR(
        rc != EOK, RT_ERROR_SEC_HANDLE, "Update host SQE failed, stream_id=%d, task_pos=%u, rc=%d.", stream->Id_(),
        sqePos, static_cast<int32_t>(rc));
    return RT_ERROR_NONE;
}

static rtError_t UpdateUbdmaTaskDeviceSqe(const TaskInfo* task)
{
    Stream* const stream = task->stream;

    // 尚未下沉 Device 时，后续原流程会发送更新后的 Host SQE
    if (stream->Model_() == nullptr || !stream->Model_()->IsSendSqe()) {
        return RT_ERROR_NONE;
    }

    // 已经下沉 Device，需要同步更新 Device 上的同一个位置
    NULL_PTR_RETURN(stream->Device_(), RT_ERROR_INVALID_VALUE);
    Driver* const driver = stream->Device_()->Driver_();
    NULL_PTR_RETURN(driver, RT_ERROR_INVALID_VALUE);

    uint8_t* const hostSqeBase = stream->GetHostSqeAddrByPos(task->pos);
    COND_RETURN_ERROR(
        hostSqeBase == nullptr, RT_ERROR_INVALID_VALUE, "Get host SQE address failed, stream_id=%d, task_pos=%u.",
        stream->Id_(), task->pos);

    void* const deviceSqeBase = stream->GetDeviceSqeAddrByPos(task->pos);
    NULL_PTR_RETURN(deviceSqeBase, RT_ERROR_INVALID_VALUE);

    // 同一任务的全部 SQE 连续存放，包含预留的 placeholder。
    const uint64_t sqeBytes = GetTaskSqeBytes(task->sqeNum);
    const rtError_t error =
        driver->MemCopySync(deviceSqeBase, sqeBytes, hostSqeBase, sqeBytes, RT_MEMCPY_HOST_TO_DEVICE);
    ERROR_RETURN_MSG_INNER(
        error,
        "Sync task SQEs to device failed, stream_id=%d, task_id=%u, "
        "task_pos=%u, sqe_count=%u, retCode=%#x.",
        stream->Id_(), task->id, task->pos, task->sqeNum, error);
    return RT_ERROR_NONE;
}

rtError_t StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(const Stream* stream, const StreamJettyContext* jettyCtx)
{
    if (stream == nullptr || jettyCtx == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (jettyCtx->taskWqeRecords.empty()) {
        RT_LOG(RT_LOG_INFO, "No SQE positions to update, stream_id=%d.", stream->Id_());
        return RT_ERROR_NONE;
    }

    const int32_t streamId = stream->Id_();
    rtError_t error = RT_ERROR_NONE;
    NULL_PTR_RETURN(stream->Device_(), RT_ERROR_INVALID_VALUE);
    JettyManager* const jettyMgr = stream->Device_()->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);
    for (const auto& entry : jettyCtx->taskWqeRecords) {
        TaskInfo* taskInfo = entry.first;
        const TaskWqeRecord& taskWqeRecord = entry.second;
        const auto& slices = taskWqeRecord.jettySlices;

        if (taskInfo == nullptr) {
            continue;
        }

        COND_RETURN_AND_MSG_INNER(
            slices.empty() || slices.size() > taskInfo->sqeNum, RT_ERROR_INVALID_VALUE,
            "Invalid memcpy SQE reservation, stream_id=%d, task_id=%u, reserved_sqe_count=%u, slice_count=%zu.",
            streamId, taskInfo->id, taskInfo->sqeNum, slices.size());
        for (uint32_t i = 0U; i < slices.size(); ++i) {
            rtDavidSqe_t davidSqe = {};
            // 针对需要更新的预留 SQE，更新为UB DMA
            const TaskJettySlice& slice = slices[i];
            JettyInfo jettyInfo = {};
            error = jettyMgr->GetJettyInfoByHandle(slice.jettyHandle, jettyInfo);
            ERROR_RETURN_MSG_INNER(
                error, "GetJettyInfoByHandle failed, stream_id=%d, handle=%" PRIu64 ", retCode=%#x.", streamId,
                slice.jettyHandle, error);
            if (i == 0U) {
                auto& ubDma = taskInfo->u.memcpyAsyncTaskInfo.ubDma;
                ubDma.jettyId = jettyInfo.jettyId;
                ubDma.dieId = jettyInfo.dieId;
                ubDma.functionId = jettyInfo.functionId;
                ubDma.pi = slice.wqeCount;
                taskInfo->bindFlag = taskInfo->stream->GetBindFlag();
                taskInfo->isNoRingbuffer = 1U;
                ConstructDavidAsyncUbDbSqe(taskInfo, &davidSqe);
                davidSqe.phSqe.header.headUpdate = 0U;
            } else {
                ConstructDavidAsyncUbDbSqe(taskInfo, &davidSqe);
                davidSqe.davidUbdmaDbSqe.jettyId1 = jettyInfo.jettyId;
                davidSqe.davidUbdmaDbSqe.funcId1 = jettyInfo.functionId;
                davidSqe.davidUbdmaDbSqe.dieId1 = jettyInfo.dieId;
                davidSqe.davidUbdmaDbSqe.piValue1 = slice.wqeCount;
                davidSqe.davidUbdmaDbSqe.header.headUpdate = 0U;
            }
            const rtError_t updateError = UpdateUbdmaTaskHostSqe(taskInfo, i, davidSqe);
            ERROR_RETURN_MSG_INNER(
                updateError,
                "UpdateUbdmaTaskHostSqe failed, stream_id=%d, sqe_index=%u, depth=%u, jetty_id=%u, "
                "retCode=%#x.",
                streamId, i, jettyInfo.depth, jettyInfo.jettyId, updateError);
            RT_LOG(
                RT_LOG_DEBUG,
                "Update async memcpy SQEs with jetty information, stream_id=%d, task_id=%u, task_sn=%u, "
                "first_wqe_pos=%u, wqe_count=%u, jetty_count=%zu, reserved_sqe_count=%u.",
                streamId, taskInfo->id, taskInfo->taskSn, taskWqeRecord.hostWqeBufferFirstPos, taskWqeRecord.wqeCount,
                slices.size(), taskInfo->sqeNum);
        }
        error = UpdateUbdmaTaskDeviceSqe(taskInfo);
        ERROR_RETURN_MSG_INNER(
            error,
            "UpdateUbdmaTaskDeviceSqe failed, stream_id=%d, "
            "task_id=%u, retCode=%#x.",
            streamId, taskInfo->id, error);
        RT_LOG(RT_LOG_DEBUG, "Update Ubdma sqe, stream_id=%d, wqeCount=%u.", streamId, jettyCtx->filledWqeCount);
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

static void RollbackJetty(JettyManager* jettyMgr, int32_t streamId, JettyType type, StreamJettyContext* jettyCtx)
{
    // GE 已取得的队列继续由模型独占，加载重试时复用原句柄。
    if (jettyCtx->modelType == ModelType::RT_MODEL_NORMAL) {
        return;
    }
    for (auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
        const uint64_t jettyHandle = jettyHandleInfo.second;
        if (jettyHandle == 0ULL) {
            continue;
        }
        const rtError_t rollbackError = jettyMgr->UnbindJettyForStream(streamId, type, jettyHandleInfo);
        if (rollbackError != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Rollback jetty failed, stream_id=%d, type=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.",
                streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), rollbackError);
        }
    }
}

static rtError_t UpdateSliceEndWqe(const StreamJettyContext* jettyCtx, uint32_t lastWqePos)
{
    uint8_t* const wqe = jettyCtx->GetWqeBufferByPos(lastWqePos);
    if (wqe == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    const uint16_t sqeBbIdx = 1U;
    errno_t rc = memcpy_s(wqe, StreamJettyContext::WQE_SIZE, &sqeBbIdx, sizeof(sqeBbIdx));
    COND_RETURN_ERROR(
        rc != EOK, RT_ERROR_SEC_HANDLE, "Update WQE sqe_bb_idx failed, wqe_pos=%u, rc=%d.", lastWqePos,
        static_cast<int32_t>(rc));

    constexpr uint8_t CQE_MASK = 0x20U;
    const uint8_t cqeValue = static_cast<uint8_t>(wqe[2] | CQE_MASK);
    rc = memcpy_s(&wqe[2], sizeof(cqeValue), &cqeValue, sizeof(cqeValue));
    COND_RETURN_ERROR(
        rc != EOK, RT_ERROR_SEC_HANDLE, "Update WQE CQE failed, wqe_pos=%u, rc=%d.", lastWqePos,
        static_cast<int32_t>(rc));
    return RT_ERROR_NONE;
}

void StreamJettyHandler::RollbackDwqeJetty(Model* const mdl)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    JettyManager* const jettyMgr = mdl->Context_()->Device_()->GetJettyManager();

    for (Stream* const stream : mdl->StreamList_()) {
        const int32_t streamId = stream->Id_();
        auto* const ctx = jettyMgr->GetStreamJettyContext(streamId, type);
        if (ctx == nullptr || ctx->jettyHandleList.empty()) {
            continue;
        }
        RollbackJetty(jettyMgr, streamId, type, ctx);
    }
}

static rtError_t UpdateTaskWqeRecordsAndUpdateWqe(StreamJettyContext* jettyCtx)
{
    if (jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE) {
        RT_LOG(RT_LOG_DEBUG, "Skip updating task wqe records and updating wqe.");
        return RT_ERROR_NONE;
    }

    for (auto& entry : jettyCtx->taskWqeRecords) {
        TaskWqeRecord& taskWqeRecord = entry.second;
        taskWqeRecord.jettySlices.clear();
        if (entry.first == nullptr || taskWqeRecord.wqeCount == 0U) {
            continue;
        }

        uint64_t sliceBegin = 0U;
        uint64_t accumulatedWqeCount = 0U;
        for (const auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
            const uint32_t wqeCountInJetty =
                StreamJettyContext::CalcTaskWqeCountInJetty(taskWqeRecord, sliceBegin, jettyHandleInfo.first);
            sliceBegin += jettyHandleInfo.first;
            if (wqeCountInJetty == 0U) {
                continue;
            }
            TaskJettySlice slice;
            slice.jettyHandle = jettyHandleInfo.second;
            slice.wqeCount = wqeCountInJetty;
            taskWqeRecord.jettySlices.push_back(slice);
            accumulatedWqeCount += wqeCountInJetty;

            // jettyHandleList中按照深度从大到小排序，由优化算法保证
            if (accumulatedWqeCount < taskWqeRecord.wqeCount) {
                // 当前切片最后一个 WQE 在 host wqe buffer中的位置
                const uint32_t lastWqePos =
                    taskWqeRecord.hostWqeBufferFirstPos + static_cast<uint32_t>(accumulatedWqeCount) - 1U;
                const rtError_t error = UpdateSliceEndWqe(jettyCtx, lastWqePos);
                ERROR_RETURN_MSG_INNER(error, "UpdateSliceEndWqe failed, wqe_pos=%u, retCode=%#x.", lastWqePos, error);
            }
        }

        // 当前任务的最终分片，是否有足够的预留 SQE 完成 Jetty 衔接
        const auto& slices = taskWqeRecord.jettySlices;
        COND_RETURN_AND_MSG_INNER(
            slices.empty() || slices.size() > entry.first->sqeNum, RT_ERROR_INVALID_VALUE,
            "Invalid UB DB task reservation, first_wqe_pos=%u, "
            "reserved_sqe_count=%u, required_sqe_count=%zu.",
            taskWqeRecord.hostWqeBufferFirstPos, entry.first->sqeNum, slices.size());
    }
    return RT_ERROR_NONE;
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

    rtError_t error = jettyMgr->BindJettyForStream(streamId, excludeMdl, type);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackJetty(jettyMgr, streamId, type, jettyCtx),
        "BindJettyForStream failed, stream_id=%d, retCode=%#x.", streamId, error);

    error = UpdateTaskWqeRecordsAndUpdateWqe(jettyCtx);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackJetty(jettyMgr, streamId, type, jettyCtx),
        "UpdateTaskWqeRecordsAndUpdateWqe failed, stream_id=%d, type=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.",
        streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), error);

    error = FillWqeToDevice(stream, jettyCtx);
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackJetty(jettyMgr, streamId, type, jettyCtx),
        "FillWqeToDevice failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId, JettyTypeName(type),
        static_cast<int32_t>(type), error);

    if (jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE) {
        // 每条 DWQE 拷贝流只绑定一个 Jetty。
        JettyInfo jettyInfo = {};
        const uint64_t handle = jettyCtx->jettyHandleList.front().second;
        error = jettyMgr->GetJettyInfoByHandle(handle, jettyInfo);
        ERROR_PROC_RETURN_MSG_INNER(
            error, RollbackJetty(jettyMgr, streamId, type, jettyCtx),
            "GetJettyInfoByHandle failed, stream_id=%d, handle=%" PRIu64 ", retCode=%#x.", streamId, handle, error);
        error = UpdateDwqeSqeWithJettyInfo(stream, jettyCtx, jettyInfo);
    } else {
        error = UpdateUbdmaSqeWithJettyInfo(stream, jettyCtx);
    }
    ERROR_PROC_RETURN_MSG_INNER(
        error, RollbackJetty(jettyMgr, streamId, type, jettyCtx),
        "Update DWQE or UBDMA SQE failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId, JettyTypeName(type),
        static_cast<int32_t>(type), error);
    return RT_ERROR_NONE;
}

// 回收 Jetty 前，推进尾部剩余的 NOP，让队列位置回绕到起点，便于下一次复用
rtError_t StreamJettyHandler::ResetJettyCi(
    JettyManager* jettyMgr, Stream* stream, JettyType type, uint64_t handle, uint32_t nopCount)
{
    if (jettyMgr == nullptr || stream == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    if (nopCount == 0U) {
        return RT_ERROR_NONE;
    }

    const int32_t streamId = stream->Id_();
    JettyInfo jettyInfo = {};
    rtError_t error = jettyMgr->GetJettyInfoByHandle(handle, jettyInfo);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error,
        "GetJettyInfoByHandle failed, stream_id=%d, type=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.", streamId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), error);

    rtUbDbInfo_t dbInfo = {};
    dbInfo.wrCqe = 0U;
    dbInfo.dbNum = static_cast<uint8_t>(UB_DOORBELL_NUM_MIN);
    dbInfo.info[0].dieId = static_cast<uint16_t>(std::min(jettyInfo.dieId, static_cast<uint32_t>(UINT16_MAX)));
    dbInfo.info[0].jettyId = static_cast<uint16_t>(std::min(jettyInfo.jettyId, static_cast<uint32_t>(UINT16_MAX)));
    dbInfo.info[0].functionId =
        static_cast<uint16_t>(std::min(jettyInfo.functionId, static_cast<uint32_t>(UINT16_MAX)));
    dbInfo.info[0].piValue = static_cast<uint16_t>(nopCount);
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
    if (jettyCtx == nullptr || jettyCtx->jettyHandleList.empty()) {
        return RT_ERROR_NONE;
    }

    if (jettyCtx->modelType == ModelType::RT_MODEL_NORMAL) {
        return RT_ERROR_NONE;
    }
    if (jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE) {
        for (auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
            if (jettyHandleInfo.second == 0ULL) {
                continue;
            }
            const rtError_t error = jettyMgr->UnbindJettyForStream(streamId, type, jettyHandleInfo);
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error, "UnbindJettyForStream failed, stream_id=%d, type=%s(%d), retCode=%#x.",
                streamId, JettyTypeName(type), static_cast<int32_t>(type), error);
            count++;
        }
        return RT_ERROR_NONE;
    }

    uint32_t remainingValidWqeCount = jettyCtx->filledWqeCount;
    for (auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
        const uint32_t curJettyValidWqeCount = std::min(remainingValidWqeCount, jettyHandleInfo.first);
        remainingValidWqeCount -= curJettyValidWqeCount;
        const uint32_t nopCount = jettyHandleInfo.first - curJettyValidWqeCount;
        const uint64_t jettyHandle = jettyHandleInfo.second;
        if (jettyHandle == 0ULL) {
            continue;
        }
        rtError_t error = ResetJettyCi(jettyMgr, stream, type, jettyHandle, nopCount);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "ResetJettyCi failed, stream_id=%d, type=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.", streamId,
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), error);

        error = jettyMgr->UnbindJettyForStream(streamId, type, jettyHandleInfo);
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

    rtError_t finalError = RT_ERROR_NONE;
    for (auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
        const uint64_t jettyHandle = jettyHandleInfo.second;
        if (jettyHandle == 0ULL) {
            continue;
        }
        const rtError_t error = jettyMgr->FreeJettyByHandle(jettyHandleInfo.second, type);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Failed to release jetty, stream_id=%d, handle=%" PRIu64 ", depth=%u, retCode=%#x.",
                streamId, jettyHandle, jettyHandleInfo.first, error);
            if (finalError == RT_ERROR_NONE) {
                finalError = error;
            }
            continue;
        }
        jettyHandleInfo.second = 0ULL;
    }

    for (auto& entry : jettyCtx->taskWqeRecords) {
        entry.second.jettySlices.clear();
    }

    if (finalError != RT_ERROR_NONE && jettyCtx->HasBoundJetty()) {
        return finalError;
    }

    if (deleteContext) {
        Driver* driver = stream->Device_()->Driver_();
        if (!jettyCtx->wqeBuffers.empty() && driver != nullptr) {
            jettyCtx->ReleaseBuffers(driver);
        }
        jettyMgr->DeleteStreamJettyContext(streamId, type);
    }
    return finalError;
}

static rtError_t AppendTailJettyInfo(Model* const mdl, JettyManager* const jettyMgr, int32_t streamId, JettyType type)
{
    StreamJettyContext* const jettyCtx = jettyMgr->GetStreamJettyContext(streamId, type);
    if (jettyCtx == nullptr || jettyCtx->filledWqeCount == 0U || !jettyCtx->HasBoundJetty()) {
        return RT_ERROR_NONE;
    }

    // 前面的 Jetty 均已填满，只有最后一个 Jetty 可能包含 NOP。
    const auto& handles = jettyCtx->jettyHandleList;
    const auto& lastJetty = handles.back();
    const uint32_t fullJettyDepthSum = std::accumulate(
        handles.cbegin(), std::prev(handles.cend()), 0U,
        [](uint32_t sum, const auto& jetty) { return sum + jetty.first; });
    const uint32_t filledWqeCount = jettyCtx->filledWqeCount;
    COND_RETURN_ERROR_MSG_INNER(
        filledWqeCount < fullJettyDepthSum || filledWqeCount > fullJettyDepthSum + lastJetty.first,
        RT_ERROR_INVALID_VALUE, "Invalid jetty layout, stream_id=%d, wqe_count=%u, full_depth=%u, last_depth=%u.",
        streamId, filledWqeCount, fullJettyDepthSum, lastJetty.first);
    const uint32_t lastJettyWqeCount = filledWqeCount - fullJettyDepthSum;
    if (lastJettyWqeCount == 0U || lastJettyWqeCount == lastJetty.first) {
        return RT_ERROR_NONE;
    }

    const uint32_t nopWqeCount = lastJetty.first - lastJettyWqeCount;
    JettyInfo jettyInfo = {};
    const rtError_t ret = jettyMgr->GetJettyInfoByHandle(lastJetty.second, jettyInfo);
    ERROR_RETURN_MSG_INNER(
        ret, "GetJettyInfoByHandle failed, stream_id=%d, handle=%" PRIu64 ", retCode=%#x.", streamId, lastJetty.second,
        ret);

    UbAsyncJettyInfo info = {};
    info.dieId = static_cast<uint16_t>(std::min(jettyInfo.dieId, static_cast<uint32_t>(UINT16_MAX)));
    info.functionId = static_cast<uint16_t>(std::min(jettyInfo.functionId, static_cast<uint32_t>(UINT16_MAX)));
    info.jettyId = static_cast<uint16_t>(std::min(jettyInfo.jettyId, static_cast<uint32_t>(UINT16_MAX)));
    info.piValue = static_cast<uint16_t>(nopWqeCount);
    mdl->SetJettyInfo(info);
    RT_LOG(
        RT_LOG_DEBUG,
        "Refresh jetty info, stream_id=%d, type=" RT_ENUM_LOG_FORMAT(
            "%d") ", jetty_id=%u, die_id=%u, func_id=%u, pi_value=%u.",
        streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), info.jettyId, info.dieId,
        info.functionId, info.piValue);
    return RT_ERROR_NONE;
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
        auto* const ctx = entry.second;
        COND_RETURN_ERROR_MSG_INNER(
            ctx->wqeBuffers.empty() || ctx->wqeBuffers.front() == nullptr, RT_ERROR_INVALID_VALUE,
            "Host WQE buffer is empty, stream_id=%d.", entry.first->Id_());

        const rtError_t error = jettyMgr->PreAllocJetty(JettyType::JETTY_TYPE_H2D_DWQE, {JETTY_DEPTH_DWQE});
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
        copyCtx->jettyHandleList.emplace_back(JETTY_DEPTH_DWQE, 0ULL);
        RT_LOG(
            RT_LOG_INFO, "Prepare DWQE Jetty success, model_id=%u, stream_id=%d, task_count=%zu.", mdl->Id_(),
            copyStream->Id_(), copyCtx->taskWqeRecords.size());
    }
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
            const rtError_t error = AppendTailJettyInfo(mdl, jettyMgr, streamId, type);
            ERROR_PROC_RETURN_MSG_INNER(
                error, mdl->ClearJettyInfoList(),
                "Refresh jetty info failed, model_id=%u, stream_id=%d, type=%s, retCode=%#x.", mdl->Id_(), streamId,
                JettyTypeName(type), error);
        }
    }

    RT_LOG(RT_LOG_DEBUG, "RefreshModelJettyInfoList success, model_id=%u.", mdl->Id_());
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
