/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "memory_task.h"
#include "memset_common.h"

#include "common/api_enum_log.hpp"
#include "enum_desc.hpp"
#include "stars_cond_isa_helper.hpp"
#include "memcpy_c.hpp"
#include "stream.hpp"
#include "runtime.hpp"
#include "context.hpp"
#include "task_info.hpp"
#include "runtime_task_manager.h"
#include "error_code.h"
#include "task_execute_time.h"
#include "inner_thread_local.hpp"
#include "model_update_task.h"
#include "event.hpp"
#include "event_task.h"
#include "kernel_utils.hpp"
#include "stream_jetty_handler.h"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "rt_inner_event.h"
#include "runtime_handle_guard.h"
#include "task.hpp"
#include "npu_driver.hpp"
#include <algorithm>

namespace cce {
namespace runtime {

TIMESTAMP_EXTERN(rtMemcpyAsync_drvDeviceGetTransWay);
TIMESTAMP_EXTERN(rtMemcpyAsync_drvMemConvertAddr);

#if F_DESC("MemcpyAsyncTask")

void FillMemcpy2DWqeInput(
    void* const dst, const uint64_t dstPitch, const void* const src, const uint64_t srcPitch, const uint64_t width,
    const uint64_t height, const uint64_t fixedSize, AsyncWqeInputPara& input)
{
    input.wqeType = static_cast<uint32_t>(DRV_ASYNC_DMA_TYPE_2D);
    input.matrix2d.src = RtPtrToPtr<uint64_t*>(RtPtrToPtr<uintptr_t>(src));
    input.matrix2d.dst = RtPtrToPtr<uint64_t*>(RtPtrToPtr<uintptr_t>(dst));
    input.matrix2d.dpitch = dstPitch;
    input.matrix2d.spitch = srcPitch;
    input.matrix2d.width = width;
    input.matrix2d.height = height;
    input.matrix2d.fixedSize = fixedSize;
}

static rtError_t ConvertUBDma2DForModel(
    TaskInfo* const taskInfo2D, void* const dst, const void* const src, const uint64_t dstPitch,
    const uint64_t srcPitch, const uint64_t width, const uint64_t height, const uint64_t fixedSize)
{
    Stream* const stream = taskInfo2D->stream;
    const uint32_t devId = stream->Device_()->Id_();
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo2D->u.memcpyAsyncTaskInfo);

    const JettyType jettyType = StreamJettyHandler::GetJettyTypeFromTask(taskInfo2D);
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    FillMemcpy2DWqeInput(dst, dstPitch, src, srcPitch, width, height, fixedSize, input);
    const rtError_t error = StreamJettyHandler::HandleUbDmaTask(taskInfo2D, jettyType, &input, &output);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "HandleUbDmaTask failed, device_id=%u, stream_id=%d, retCode=%#x.", devId, stream->Id_(),
            error);
        return error;
    }
    const uint64_t size = (output.fixedCnt == 1U) ? width * height : output.fixedSize;
    memcpyAsyncTaskInfo->ubDma.fixedSize = size;
    memcpyAsyncTaskInfo->size = size;
    return RT_ERROR_NONE;
}

rtError_t ConvertAsyncDma2D(
    TaskInfo* const taskInfo2D, void* const dst, const uint64_t dstPitch, const void* const src,
    const uint64_t srcPitch, const uint64_t width, const uint64_t height, const uint64_t fixedSize)
{
    const bool isUbMode = Runtime::Instance()->GetConnectUbFlag() ? true : false;
    if (!isUbMode) {
        RT_LOG(RT_LOG_ERROR, "Failed to convert 2D UB DMA parameters because UB connection mode is disabled.");
        return RT_ERROR_INVALID_VALUE;
    }
    Stream* const stream = taskInfo2D->stream;
    const uint32_t devId = stream->Device_()->Id_();
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo2D->u.memcpyAsyncTaskInfo);

    if (stream->GetBindFlag() || stream->IsSoftwareSqEnable()) {
        return ConvertUBDma2DForModel(taskInfo2D, dst, src, dstPitch, srcPitch, width, height, fixedSize);
    }

    Driver* const driver = stream->Device_()->Driver_();
    AsyncDmaWqeInputInfo2D input;
    (void)memset_s(&input, sizeof(AsyncDmaWqeInputInfo2D), 0, sizeof(AsyncDmaWqeInputInfo2D));

    input.tsId = stream->Device_()->DevGetTsId();
    input.sqId = stream->GetSqId();
    input.dst = dst;
    input.dpitch = dstPitch;
    input.src = const_cast<void*>(src);
    input.spitch = srcPitch;
    input.width = width;
    input.height = height;
    input.fixedSize = fixedSize;
    AsyncDmaWqeOutputInfo output;
    (void)memset_s(&output, sizeof(AsyncDmaWqeOutputInfo), 0, sizeof(AsyncDmaWqeOutputInfo));
    const rtError_t error = driver->CreateAsyncDmaWqe2D(devId, input, &output);
    ERROR_RETURN(error, "drv create asyncDmaWqe2D failed, retCode=%#x.", static_cast<uint32_t>(error));

    memcpyAsyncTaskInfo->ubDma.jettyId = output.jettyId;
    memcpyAsyncTaskInfo->ubDma.functionId = output.functionId;
    memcpyAsyncTaskInfo->ubDma.dieId = output.dieId;
    memcpyAsyncTaskInfo->ubDma.pi = output.pi;
    memcpyAsyncTaskInfo->ubDma.fixedSize = output.fixedSize;
    memcpyAsyncTaskInfo->ubDma.wqePtr = output.wqe;
    memcpyAsyncTaskInfo->ubDma.wqeLen = output.wqeLen;
    memcpyAsyncTaskInfo->size = output.fixedSize;

    return RT_ERROR_NONE;
}

uint8_t ReduceOpcodeHigh(TaskInfo* const taskInfo)
{
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
    uint8_t opcode;
    const int32_t switchFlag = static_cast<int32_t>(memcpyAsyncTaskInfo->copyDataType);
    switch (switchFlag) {
        case RT_DATA_TYPE_INT8: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_DATA_TYPE_INT8);
            break;
        }
        case RT_DATA_TYPE_INT16: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_DATA_TYPE_INT16);
            break;
        }
        case RT_DATA_TYPE_INT32: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_DATA_TYPE_INT32);
            break;
        }
        case RT_DATA_TYPE_FP16: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_DATA_TYPE_FP16);
            break;
        }
        case RT_DATA_TYPE_FP32: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_DATA_TYPE_FP32);
            break;
        }
        case RT_DATA_TYPE_BFP16: {
            if (Runtime::Instance()->ChipIsHaveStars()) {
                opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_DATA_TYPE_BFP16);
            } else {
                RT_LOG(
                    RT_LOG_WARNING, "DataType=%u is not supported on the current device.",
                    static_cast<uint32_t>(memcpyAsyncTaskInfo->copyDataType));
                opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_RESERVED);
            }
            break;
        }
        case RT_DATA_TYPE_UINT32: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_DATA_TYPE_UINT32);
            break;
        }
        default: {
            // Should not run here.
            // if not support, it will return RT_ERROR_FEATURE_NOT_SUPPORT at context.cc's reduce ability check.
            // Only for code style, 0x80 is reserved value of STRAS opcode.
            RT_LOG(
                RT_LOG_WARNING, "Unsupported DataType=%u.", static_cast<uint32_t>(memcpyAsyncTaskInfo->copyDataType));
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_RESERVED);
            break;
        }
    }
    return opcode;
}

uint8_t ReduceOpcodeLow(TaskInfo* const taskInfo)
{
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
    uint8_t opcode;
    switch (memcpyAsyncTaskInfo->copyKind) {
        case RT_MEMCPY_SDMA_AUTOMATIC_ADD: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_KIND_ADD);
            break;
        }
        case RT_MEMCPY_SDMA_AUTOMATIC_MAX: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_KIND_MAX);
            break;
        }
        case RT_MEMCPY_SDMA_AUTOMATIC_MIN: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_KIND_MIN);
            break;
        }
        case RT_MEMCPY_SDMA_AUTOMATIC_EQUAL: {
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_KIND_EQUAL);
            break;
        }
        default: {
            RT_LOG(RT_LOG_WARNING, "Invalid copyKind=%u. Expected range: [10, 13].", memcpyAsyncTaskInfo->copyKind);
            opcode = static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_RESERVED);
            break;
        }
    }
    return opcode;
}

uint8_t GetOpcodeForReduce(TaskInfo* const taskInfo)
{
    const uint8_t opcodeHigh = ReduceOpcodeHigh(taskInfo);
    const uint8_t opcodeLow = ReduceOpcodeLow(taskInfo);
    if ((static_cast<int32_t>(opcodeHigh) == RT_STARS_MEMCPY_ASYNC_OP_RESERVED) ||
        (static_cast<int32_t>(opcodeLow) == RT_STARS_MEMCPY_ASYNC_OP_RESERVED)) {
        // Should not run here. 0x80 is reserved value of STARS opcode
        return static_cast<uint8_t>(RT_STARS_MEMCPY_ASYNC_OP_RESERVED);
    } else {
        return opcodeHigh | opcodeLow;
    }
}

#endif

#if F_DESC("SqeUpdateH2DTask")
rtError_t SqeUpdateH2DTaskInit(
    TaskInfo* const taskInfo, void* srcAddr, void* dstAddr, const uint64_t cpySize, void* releaseArgHandle,
    void* const updateArgHandle)
{
    NULL_PTR_RETURN(srcAddr, RT_ERROR_MEMORY_ALLOCATION);
    NULL_PTR_RETURN(dstAddr, RT_ERROR_MEMORY_ALLOCATION);
    const rtError_t error = MemcpyAsyncTaskCommonInit(taskInfo);
    ERROR_RETURN_MSG_INNER(error, "SqeUpdateH2DTaskInit failed, retCode=%#x.", static_cast<uint32_t>(error));

    MemcpyAsyncTaskInfo* memcpyAsyncTask = &(taskInfo->u.memcpyAsyncTaskInfo);
    Stream* const stream = taskInfo->stream;
    taskInfo->typeName = "MEMCPY_ASYNC_SQE_UPDATE_H2D";

    const int32_t devId = static_cast<int32_t>(stream->Device_()->Id_());
    memcpyAsyncTask->dmaAddr.offsetAddr.devid = static_cast<uint32_t>(devId);
    memcpyAsyncTask->copyKind = static_cast<uint32_t>(RT_MEMCPY_HOST_TO_DEVICE);
    memcpyAsyncTask->copyType = static_cast<uint32_t>(RT_MEMCPY_DIR_H2D);
    memcpyAsyncTask->size = cpySize;
    memcpyAsyncTask->src = srcAddr;
    memcpyAsyncTask->destPtr = dstAddr;
    memcpyAsyncTask->isSqeUpdateH2D = true;
    memcpyAsyncTask->dmaKernelConvertFlag = true;
    memcpyAsyncTask->releaseArgHandle = releaseArgHandle;
    memcpyAsyncTask->updateArgHandle = updateArgHandle;

    RT_LOG(RT_LOG_INFO, "device_id=%d, stream_id=%u", devId, stream->Id_());

    return RT_ERROR_NONE;
}
#endif

/* D2H copy, src = sqeBaseAddr + sqeOffset, dst info = sqId + pos + sqeOffset, convert dst addr by ts-agent */
rtError_t UpdateD2HTaskInit(
    TaskInfo* const taskInfo, const void* sqeBaseAddr, const uint64_t cpySize, const uint32_t sqId, const uint32_t pos,
    const uint8_t sqeOffset)
{
    NULL_PTR_RETURN(sqeBaseAddr, RT_ERROR_MEMORY_ALLOCATION);
    const rtError_t error = MemcpyAsyncTaskCommonInit(taskInfo);
    ERROR_RETURN_MSG_INNER(error, "UpdateD2HTaskInit failed, retCode=%#x.", static_cast<uint32_t>(error));

    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
    Stream* const stream = taskInfo->stream;
    taskInfo->typeName = "MEMCPY_ASYNC_SQE_UPDATE";

    const int32_t devId = static_cast<int32_t>(stream->Device_()->Id_());
    memcpyAsyncTaskInfo->dmaAddr.offsetAddr.devid = static_cast<uint32_t>(devId);
    memcpyAsyncTaskInfo->copyKind = static_cast<uint32_t>(RT_MEMCPY_DEVICE_TO_HOST);
    memcpyAsyncTaskInfo->copyType = static_cast<uint32_t>(RT_MEMCPY_DIR_D2H);
    memcpyAsyncTaskInfo->size = cpySize;
    memcpyAsyncTaskInfo->qos = 0U;
    memcpyAsyncTaskInfo->partId = 0U;
    memcpyAsyncTaskInfo->src = RtValueToPtr<void*>(RtPtrToValue(sqeBaseAddr) + sqeOffset);
    memcpyAsyncTaskInfo->sqId = sqId;
    memcpyAsyncTaskInfo->taskPos = pos;
    memcpyAsyncTaskInfo->sqeOffset = sqeOffset;
    memcpyAsyncTaskInfo->isSqeUpdateD2H = true;

    RT_LOG(
        RT_LOG_INFO, "device_id=%d, stream_id=%d, sqId=%u, pos=%u, sqeOffset=%u", devId, stream->Id_(),
        memcpyAsyncTaskInfo->sqId, memcpyAsyncTaskInfo->taskPos, sqeOffset);

    return RT_ERROR_NONE;
}

bool IsSoftwareEventRecordTask(const TaskInfo* taskInfo)
{
    if (taskInfo->type != TS_TASK_TYPE_MEM_WRITE_VALUE) {
        return false;
    }

    const MemWriteValueTaskInfo& task = taskInfo->u.memWriteValueTask;
    return (task.event != nullptr) && (task.ownedEventId != INVALID_EVENT_ID);
}

bool IsTimeLineSoftwareEventRecordTask(const TaskInfo* taskInfo)
{
    return IsSoftwareEventRecordTask(taskInfo) && (taskInfo->u.memWriteValueTask.hasTimestamp != 0U);
}

bool IsTimestampRequired(const Event* event, const Stream* stream)
{
    if ((stream->GetCaptureStream() != nullptr) || stream->GetBindFlag()) {
        return false;
    }
    return (event->GetEventFlag() & RT_EVENT_TIME_LINE) != 0U;
}

#if F_DESC("WriteTimestampTask")
rtError_t GetTimestampRegisterInfo(const Device* const device, TimestampRegisterInfo& registerInfo)
{
    const auto& props = device->GetDevProperties();
    const auto& config = props.syscntConfig;
    uint64_t baseAddr = 0ULL;
    // 叠加当前设备的chip、die偏移
    if (props.starsResourceAddrCalculateMethod ==
        StarsResourceAddrCalculateMethod::STARS_RESOURCE_ADDR_CALCULATE_BY_DEVICE_INFO) {
        const uint64_t chipBase = device->GetChipAddr();
        const uint64_t chipOffset = device->GetChipOffset();
        const uint64_t dieOffset = device->GetDieOffset();
        baseAddr = chipBase + chipOffset * static_cast<uint64_t>(device->GetPhyChipId()) +
                   dieOffset * static_cast<uint64_t>(device->GetPhyDieId());
    }
    if (props.starsBaseMethod == StarsBaseMethod::STARS_BASE_CALCULATE_BY_DRIVER) {
        baseAddr = device->GetStarsRegBaseAddr();
        COND_RETURN_AND_MSG_OUTER(
            baseAddr == 0ULL, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006, "Writing a device timestamp and count",
            "Timestamp register mapping",
            RtFmtMsg("The STARS register base is unavailable, device_id=%u", device->Id_()));
    }
    registerInfo = {baseAddr + config.offset, config.ticksPerUs};
    return RT_ERROR_NONE;
}

void WriteTimestampTaskUnInit(TaskInfo* const taskInfo)
{
    WriteTimestampTaskInfo& info = taskInfo->u.writeTimestampTask;
    if (info.baseFuncCallSvmMem != nullptr) {
        const auto device = taskInfo->stream->Device_();
        // 释放原始分配地址；对齐后的入口只用于设备执行
        (void)device->Driver_()->DevMemFree(info.baseFuncCallSvmMem, device->Id_());
        info.baseFuncCallSvmMem = nullptr;
        info.funcCallSvmMem = nullptr;
        info.funCallMemSize = 0U;
    }
}

rtError_t WriteTimestampTaskInit(
    TaskInfo* const taskInfo, void* const memPtr, const uint32_t memSize, void* const counterPtr,
    const TimestampRegisterInfo& registerInfo)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_WRITE_TIMESTAMP;
    taskInfo->typeName = "WRITE_TIMESTAMP";
    taskInfo->u.writeTimestampTask = {};
    // 生成时间戳打点指令
    RtStarsTimestampTaskFc fc = {};
    RtStarsTimestampFcPara fcPara = {};
    fcPara.memAddr = RtPtrToValue(memPtr);
    fcPara.counterAddr = RtPtrToValue(counterPtr);
    fcPara.syscntAddr = registerInfo.syscntAddr;
    fcPara.ticksPerUs = registerInfo.ticksPerUs;
    // 每条记录包含8字节时间戳和8字节count，容量=memSize/16
    fcPara.recordCapacity = memSize / 16U;
    uint32_t fcSize = 0U;
    rtError_t error = ConstructTimestampTaskFc(fc, fcPara, fcSize);
    ERROR_RETURN(error, "Failed to construct timestamp program.");
    // 申请device内存，存放打点指令
    WriteTimestampTaskInfo& info = taskInfo->u.writeTimestampTask;
    const auto device = taskInfo->stream->Device_();
    const uint64_t allocSize = fcSize + FUNC_CALL_INSTR_ALIGN_SIZE;
    void* devMem = nullptr;
    error = device->Driver_()->DevMemAllocWithBackupFlag(&devMem, allocSize, RT_MEMORY_DDR, device->Id_());
    if (error != RT_ERROR_NONE) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1023, "Allocating timestamp program memory",
            RtFmtMsg(
                "Device memory allocation failed, device_id=%u, requested_bytes=%" PRIu64 ", retCode=%#x",
                device->Id_(), allocSize, static_cast<uint32_t>(error)));
        return error;
    }
    info.baseFuncCallSvmMem = devMem;
    // 预留对齐空间，程序入口向上调整到 256 字节边界
    if ((RtPtrToValue(devMem) & 0xFFULL) != 0ULL) {
        const uint64_t devMemAlign = (((RtPtrToValue(devMem)) >> 8U) + 1UL) << 8U;
        devMem = RtValueToPtr<void*>(devMemAlign);
    }
    info.funcCallSvmMem = devMem;
    info.funCallMemSize = fcSize;
    // 将指令拷贝到device内存，SQE后续通过这个内存地址入口调用打点程序
    error = device->Driver_()->MemCopySync(info.funcCallSvmMem, fcSize, &fc, fcSize, RT_MEMCPY_HOST_TO_DEVICE);
    if (error != RT_ERROR_NONE) {
        RT_LOG_CALL_MSG(
            ERR_MODULE_DRV, "Failed to copy timestamp program, device_id=%u, bytes=%" PRIu64 ", retCode=%#x.",
            device->Id_(), static_cast<uint64_t>(fcSize), static_cast<uint32_t>(error));
        // 拷贝失败释放已经申请的内存
        WriteTimestampTaskUnInit(taskInfo);
    }
    return error;
}

#endif

#if F_DESC("MemWriteValueTask")
rtError_t MemWriteValueTaskInit(TaskInfo* taskInfo, const void* const devAddr, const uint64_t value)
{
    TaskCommonInfoInit(taskInfo);
    MemWriteValueTaskInfo* memWriteValueTask = &taskInfo->u.memWriteValueTask;
    memWriteValueTask->event = nullptr;
    memWriteValueTask->ownedEventId = INVALID_EVENT_ID;
    memWriteValueTask->devAddr = RtPtrToValue(devAddr);
    memWriteValueTask->value = value;
    memWriteValueTask->timestamp = UINT64_MAX;
    memWriteValueTask->hasTimestamp = 0U;

    return RT_ERROR_NONE;
}

void MemWriteTaskUnInit(TaskInfo* taskInfo)
{
    MemWriteValueTaskInfo* memWriteValueTask = &taskInfo->u.memWriteValueTask;
    const int32_t eventId = memWriteValueTask->ownedEventId;
    memWriteValueTask->ownedEventId = INVALID_EVENT_ID;
    if ((memWriteValueTask->event != nullptr) && (eventId != INVALID_EVENT_ID)) {
        TryToFreeEventIdAndDestroyEvent(&memWriteValueTask->event, eventId, false);
    }
}

void DoCompleteSuccessForMemWriteValueTask(TaskInfo* taskInfo, const uint32_t devId)
{
    DoCompleteSuccess(taskInfo, devId);
    const MemWriteValueTaskInfo& task = taskInfo->u.memWriteValueTask;
    if ((taskInfo->errorCode == static_cast<uint32_t>(RT_ERROR_NONE)) && (task.event != nullptr) &&
        (task.ownedEventId != INVALID_EVENT_ID)) {
        RT_LOG(
            RT_LOG_INFO, "device_id=%u, stream_id=%d, task_id=%hu, event_id=%d, timestamp=%#" PRIx64, devId,
            taskInfo->stream->Id_(), taskInfo->id, task.ownedEventId, task.timestamp);
        task.event->RecordComplete(taskInfo, task.timestamp, UINT64_MAX);
    }

    MemWriteValueTaskInfo* const memWriteValueTask = &taskInfo->u.memWriteValueTask;
    const int32_t eventId = memWriteValueTask->ownedEventId;
    memWriteValueTask->ownedEventId = INVALID_EVENT_ID;
    if ((memWriteValueTask->event != nullptr) && (eventId != INVALID_EVENT_ID)) {
        TryToFreeEventIdAndDestroyEvent(&memWriteValueTask->event, eventId, false);
    }
}
#endif

#if F_DESC("MemWaitValueTask")
void MemWaitTaskUnInit(TaskInfo* taskInfo)
{
    MemWaitValueTaskInfo* memWaitValueTask = &taskInfo->u.memWaitValueTask;
    if (memWaitValueTask->baseFuncCallSvmMem != nullptr) {
        const auto dev = taskInfo->stream->Device_();
        if ((taskInfo->type != TS_TASK_TYPE_CAPTURE_WAIT) && (taskInfo->type != TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL)) {
            (void)dev->Driver_()->DevMemFree(memWaitValueTask->baseFuncCallSvmMem, dev->Id_());
        }
        memWaitValueTask->baseFuncCallSvmMem = nullptr;
        memWaitValueTask->funcCallSvmMem2 = nullptr;
        memWaitValueTask->writeValueAddr = nullptr;
    }

    memWaitValueTask->profDisableStatusAddr = 0UL;

    const int32_t eventId = memWaitValueTask->ownedEventId;
    memWaitValueTask->ownedEventId = INVALID_EVENT_ID;
    if ((memWaitValueTask->event != nullptr) && (eventId != INVALID_EVENT_ID)) {
        TryToFreeEventIdAndDestroyEvent(&memWaitValueTask->event, eventId, false);
    }

    memWaitValueTask->funCallMemSize2 = 0UL;
}

static rtError_t AllocFuncCallMemForMemWaitTask(TaskInfo* taskInfo)
{
    MemWaitValueTaskInfo* memWaitValueTask = &taskInfo->u.memWaitValueTask;
    if (taskInfo->type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL) {
        memWaitValueTask->funCallMemSize2 = static_cast<uint64_t>(sizeof(RtStarsExternalWaitFuncCall));
    } else if (taskInfo->stream->IsSoftwareSqEnable()) {
        if (taskInfo->stream->Device_()->GetDevProperties().sqSwapShift == 0U) {
            memWaitValueTask->funCallMemSize2 = static_cast<uint64_t>(sizeof(RtStarsMemWaitValueLastInstrFcEx));
        } else {
            memWaitValueTask->funCallMemSize2 =
                static_cast<uint64_t>(sizeof(RtStarsMemWaitValueLastInstrFcExWithDynamicProf));
        }
    } else {
        if (taskInfo->stream->Device_()->GetDevProperties().sqSwapShift == 0U) {
            memWaitValueTask->funCallMemSize2 = static_cast<uint64_t>(sizeof(RtStarsMemWaitValueLastInstrFc));
        } else {
            memWaitValueTask->funCallMemSize2 =
                static_cast<uint64_t>(sizeof(RtStarsMemWaitValueLastInstrFcWithDynamicProf));
        }
    }

    void* devMem = nullptr;
    const auto dev = taskInfo->stream->Device_();
    const uint64_t allocSize = memWaitValueTask->funCallMemSize2 + MEM_WAIT_WRITE_VALUE_ADDRESS_LEN +
                               FUNC_CALL_INSTR_ALIGN_SIZE + sizeof(uint64_t);
    rtError_t ret = RT_ERROR_NONE;
    if ((taskInfo->type == TS_TASK_TYPE_CAPTURE_WAIT) || (taskInfo->type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL)) {
        if (taskInfo->stream->Model_() == nullptr || allocSize > MEM_WAIT_SPLIT_SIZE) {
            RT_LOG(
                RT_LOG_ERROR, "Model is null or capture wait alloc size=%llu exceeds the limit %u.", allocSize,
                MEM_WAIT_SPLIT_SIZE);
            return RT_ERROR_MODEL_NULL;
        }
        ret = taskInfo->stream->Model_()->MemWaitDevAlloc(&devMem, taskInfo->stream->Device_());
    } else {
        ret = dev->Driver_()->DevMemAllocWithBackupFlag(&devMem, allocSize, RT_MEMORY_DDR, dev->Id_());
    }
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, ret, "alloc func call memory failed, retCode=%#x, size=%" PRIu64 "(bytes), dev_id=%u.",
        ret, allocSize, dev->Id_());

    memWaitValueTask->baseFuncCallSvmMem = devMem;
    // instr addr should align to 256b
    if ((RtPtrToValue(devMem) & 0xFFULL) != 0ULL) {
        // 2 ^ 8 is 256 align
        const uint64_t devMemAlign2 = (((RtPtrToValue(devMem)) >> 8U) + 1UL) << 8U;
        memWaitValueTask->funcCallSvmMem2 = RtValueToPtr<void*>(devMemAlign2);
    } else {
        memWaitValueTask->funcCallSvmMem2 = devMem;
    }

    void* devMem3 =
        RtValueToPtr<void*>(RtPtrToValue(memWaitValueTask->funcCallSvmMem2) + memWaitValueTask->funCallMemSize2);
    if ((RtPtrToValue(devMem3) & 0x1FULL) != 0ULL) {
        // 2 ^ 5 is 32 align
        const uint64_t devMemAlign3 = (((RtPtrToValue(devMem3)) >> 5U) + 1UL) << 5U;
        memWaitValueTask->writeValueAddr = RtValueToPtr<void*>(devMemAlign3);
    } else {
        memWaitValueTask->writeValueAddr = devMem3;
    }

    void* addr = RtValueToPtr<void*>(RtPtrToValue(memWaitValueTask->writeValueAddr) + MEM_WAIT_WRITE_VALUE_ADDRESS_LEN);
    uint64_t initValue = 0UL;
    (void)taskInfo->stream->Device_()->Driver_()->MemCopySync(
        addr, sizeof(uint64_t), static_cast<const void*>(&initValue), sizeof(uint64_t), RT_MEMCPY_HOST_TO_DEVICE);
    memWaitValueTask->profDisableStatusAddr = RtPtrToValue(addr);

    return RT_ERROR_NONE;
}

rtError_t MemWaitValueTaskInit(TaskInfo* taskInfo, const void* const devAddr, const uint64_t value, const uint32_t flag)
{
    TaskCommonInfoInit(taskInfo);

    MemWaitValueTaskInfo* memWaitValueTask = &taskInfo->u.memWaitValueTask;

    memWaitValueTask->event = nullptr;
    memWaitValueTask->devAddr = RtPtrToValue(devAddr);
    memWaitValueTask->value = value;
    memWaitValueTask->flag = flag;
    memWaitValueTask->baseFuncCallSvmMem = nullptr;
    memWaitValueTask->funcCallSvmMem2 = nullptr;
    memWaitValueTask->writeValueAddr = nullptr;
    memWaitValueTask->funCallMemSize2 = 0ULL;
    memWaitValueTask->ownedEventId = INVALID_EVENT_ID;
    memWaitValueTask->crossDeviceWaitInfo = {};
    memWaitValueTask->awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_64BIT;

    rtError_t ret = AllocFuncCallMemForMemWaitTask(taskInfo);
    ERROR_RETURN(ret, "Alloc func call svm failed, retCode=%#x.", ret);

    return RT_ERROR_NONE;
}

rtError_t CaptureWaitExternalTaskInit(TaskInfo* taskInfo, Event* event, const void* const waitRefreshAddr)
{
    taskInfo->typeName = "CAPTURE_WAIT_EXTERNAL";
    taskInfo->type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    const rtError_t ret = MemWaitValueTaskInit(taskInfo, waitRefreshAddr, 1U, 0U);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }
    taskInfo->u.memWaitValueTask.awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT;
    taskInfo->u.memWaitValueTask.event = event;
    taskInfo->sqeNum = static_cast<uint8_t>(GetSendSqeNum(taskInfo));
    return RT_ERROR_NONE;
}

rtError_t MemcpyAsyncTaskPrepare(TaskInfo* const updateTask, void** const hostAddr)
{
    Stream* const stream = updateTask->stream;
    const uint32_t devId = static_cast<uint32_t>(stream->Device_()->Id_());
    Driver* const driver = updateTask->stream->Device_()->Driver_();
    constexpr uint64_t allocSize = SQE_SIZE_UNIT;
    rtTsCmdSqBuf_t sqe = {};

    rtError_t error = driver->HostMemAlloc(hostAddr, allocSize, devId);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "Failed to alloc host memory, retCode=%#x.", error);

    /* construct new sqe */
    RT_LOG(RT_LOG_INFO, "update task, device_id=%u, stream_id=%d, task_id=%hu", devId, stream->Id_(), updateTask->id);

    const uint32_t sendSqeNum = GetSendSqeNum(updateTask);
    updateTask->sqeNum = static_cast<uint8_t>(sendSqeNum);
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(updateTask, static_cast<void*>(sqe.sqe), sqeInfo);
    SetExpectedTaskReportNum(updateTask, sendSqeNum);
    error =
        driver->MemCopySync(*hostAddr, allocSize, static_cast<const void*>(sqe.sqe), allocSize, RT_MEMCPY_HOST_TO_HOST);
    COND_PROC_RETURN_ERROR(
        error != RT_ERROR_NONE, error, (void)driver->HostMemFree(*hostAddr), "MemCopySync failed, retCode=%#x.",
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t UpdateLabelSwitchTask(TaskInfo* const updateTask)
{
    uint64_t physicPtr = 0UL;
    StreamSwitchTaskInfo* streamSwitchTask = &(updateTask->u.streamswitchTask);
    const int32_t devId = static_cast<int32_t>(updateTask->stream->Device_()->Id_());
    rtError_t error =
        updateTask->stream->Device_()->Driver_()->MemAddressTranslate(devId, streamSwitchTask->ptr, &physicPtr);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error,
        "Convert memory address to DMA physical address failed, retCode=%#x, ptr=%#" PRIx64 ".", error,
        streamSwitchTask->ptr);

    uint64_t physicValuePtr = 0UL;
    error = updateTask->stream->Device_()->Driver_()->MemAddressTranslate(
        devId, streamSwitchTask->valuePtr, &physicValuePtr);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error,
        "Convert memory address to DMA physical address failed, retCode=%#x, valuePtr=%#" PRIx64 ".", error,
        streamSwitchTask->valuePtr);

    streamSwitchTask->phyPtr = physicPtr;
    streamSwitchTask->phyValuePtr = physicValuePtr;
    return error;
}

rtError_t UpdateTaskD2HSubmit(const TaskInfo* const updateTask, void* sqeAddr, Stream* const stm)
{
    TaskInfo submitTask = {};
    rtError_t errorReason;
    constexpr size_t allocSize = static_cast<size_t>(GetTaskSqeBytes(1U));
    const uint32_t sqId = updateTask->stream->GetSqIdByPos(updateTask->pos);
    uint32_t pos = updateTask->stream->GetHwPosByPos(updateTask->pos);

    TaskInfo* rtMemcpyAsyncTask = stm->AllocTask(&submitTask, TS_TASK_TYPE_MEMCPY, errorReason);
    NULL_PTR_RETURN_MSG(rtMemcpyAsyncTask, errorReason);

    std::function<void()> const rtMemcpyAsyncTaskRecycle = [&stm, &rtMemcpyAsyncTask]() {
        (void)stm->Device_()->GetTaskFactory()->Recycle(rtMemcpyAsyncTask);
    };
    ScopeGuard taskGuard(rtMemcpyAsyncTaskRecycle);

    rtError_t error = UpdateD2HTaskInit(rtMemcpyAsyncTask, sqeAddr, allocSize, sqId, pos, 0U);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "device_id=%u, stream_id=%d, allocSize=%u, retCode=%#x.", stm->Device_()->Id_(), stm->Id_(),
            allocSize, error);
        return error;
    }

    error = stm->Device_()->SubmitTask(rtMemcpyAsyncTask);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "device_id=%u, stream_id=%d, allocSize=%u, retCode=%#x.",
            updateTask->stream->Device_()->Id_(), stm->Id_(), allocSize, error);
        return error;
    }

    GET_THREAD_TASKID_AND_STREAMID(rtMemcpyAsyncTask, stm->AllocTaskStreamId());
    RT_LOG(
        RT_LOG_DEBUG, "device_id=%u, stream_id=%d, task_id=%hu, retCode=%#x.", stm->Device_()->Id_(), stm->Id_(),
        updateTask->id, error);

    taskGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

static rtError_t UpdateModelUpdateTask(TaskInfo* const taskInfo)
{
    MdlUpdateTaskInfo* mdlUpdateTaskInfo = &(taskInfo->u.mdlUpdateTask);
    uint64_t tilingTaboffset = 0ULL;
    uint64_t tilingKeyOffset = 0ULL;
    uint64_t blockDimOffset = 0ULL;
    uint64_t descBufOffset = MAX_UINT64_NUM;
    void* devCopyMem = mdlUpdateTaskInfo->tilingTabAddr;

    rtError_t error = taskInfo->stream->Device_()->Driver_()->MemAddressTranslate(
        static_cast<int32_t>(taskInfo->stream->Device_()->Id_()),
        RtPtrToPtr<uintptr_t>(mdlUpdateTaskInfo->tilingKeyAddr), &tilingKeyOffset);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "tilingKeyAddr MemAddressTranslate retCode=%#x.", error);

    error = taskInfo->stream->Device_()->Driver_()->MemAddressTranslate(
        static_cast<int32_t>(taskInfo->stream->Device_()->Id_()),
        RtPtrToPtr<uintptr_t>(mdlUpdateTaskInfo->blockDimAddr), &blockDimOffset);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "blockDimAddr MemAddressTranslate retCode=%#x", error);

    error = taskInfo->stream->Device_()->Driver_()->MemAddressTranslate(
        static_cast<int32_t>(taskInfo->stream->Device_()->Id_()), RtPtrToPtr<uintptr_t>(devCopyMem), &tilingTaboffset);
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "devCopyMem MemAddressTranslate retCode=%#x.", error);

    if (mdlUpdateTaskInfo->fftsPlusTaskDescBuf != nullptr) {
        error = taskInfo->stream->Device_()->Driver_()->MemAddressTranslate(
            static_cast<int32_t>(taskInfo->stream->Device_()->Id_()),
            RtPtrToPtr<uintptr_t>(mdlUpdateTaskInfo->fftsPlusTaskDescBuf), &descBufOffset);
    } else {
        error =
            SetMixDescBufOffset(taskInfo, mdlUpdateTaskInfo->desStreamId, mdlUpdateTaskInfo->destaskId, &descBufOffset);
    }
    COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "descBuf MemAddressTranslate retCode=%#x.", error);

    mdlUpdateTaskInfo->descBufOffset = descBufOffset;
    mdlUpdateTaskInfo->tilingKeyOffset = tilingKeyOffset;
    mdlUpdateTaskInfo->blockDimOffset = blockDimOffset;
    mdlUpdateTaskInfo->tilingTabOffset = tilingTaboffset;
    RT_LOG(
        RT_LOG_DEBUG, "descBufOffset=%lu, tilingKeyOffset=%lu, blockDimOffset=%u, tilingTabOffset=%u, prgHandle=%p.",
        descBufOffset, tilingKeyOffset, blockDimOffset, tilingTaboffset, mdlUpdateTaskInfo->prgHandle);
    return RT_ERROR_NONE;
}

rtError_t UpdateTaskH2DSubmit(TaskInfo* const updateTask, Stream* const stm, void* sqeDeviceAddr)
{
    TaskInfo submitTask = {};
    rtError_t errorReason;
    rtError_t error = RT_ERROR_NONE;
    constexpr uint64_t copySize = GetTaskSqeBytes(1U);
    Driver* const curDrv = stm->Device_()->Driver_();

    if (updateTask->type == TS_TASK_TYPE_MODEL_TASK_UPDATE) {
        error = UpdateModelUpdateTask(updateTask);
    } else if (updateTask->type == TS_TASK_TYPE_STREAM_SWITCH) {
        error = UpdateLabelSwitchTask(updateTask);
    } else {
        // do nothing
    }
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "update dma or offset failed, retCode=%#x", error);
    TaskInfo* rtMemcpyAsyncTask = stm->AllocTask(&submitTask, TS_TASK_TYPE_MEMCPY, errorReason);
    NULL_PTR_RETURN_MSG(rtMemcpyAsyncTask, errorReason);
    std::function<void()> const rtMemcpyAsyncTaskRecycle = [&stm, &rtMemcpyAsyncTask]() {
        (void)stm->Device_()->GetTaskFactory()->Recycle(rtMemcpyAsyncTask);
    };
    ScopeGuard taskGuard(rtMemcpyAsyncTaskRecycle);

    /* hostAddr is new sqe info */
    void* hostAddr = nullptr;
    error = MemcpyAsyncTaskPrepare(updateTask, &hostAddr);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to prepare memcpy async task, device_id=%u, stream_id=%d, retCode=%#x.",
            stm->Device_()->Id_(), stm->Id_(), error);
        return error;
    }

    error = SqeUpdateH2DTaskInit(rtMemcpyAsyncTask, hostAddr, sqeDeviceAddr, copySize, nullptr, nullptr);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "Failed to init SQE update H2D task, device_id=%u, stream_id=%d, allocSize=%" PRIu64 ", retCode=%#x.",
            stm->Device_()->Id_(), stm->Id_(), copySize, error);
        (void)curDrv->HostMemFree(hostAddr);
        return error;
    }

    error = stm->Device_()->SubmitTask(rtMemcpyAsyncTask);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to submit memcpy async task, device_id=%u, stream_id=%d, retCode=%#x.",
            stm->Device_()->Id_(), stm->Id_(), error);
        return error;
    }
    GET_THREAD_TASKID_AND_STREAMID(rtMemcpyAsyncTask, stm->AllocTaskStreamId());
    RT_LOG(
        RT_LOG_DEBUG, "device_id=%u, stream_id=%d, task_id=%hu, retCode=%#x.", stm->Device_()->Id_(), stm->Id_(),
        rtMemcpyAsyncTask->id, error);
    taskGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

void IpcEventDestroy(IpcEvent** eventPtr, int32_t freeId, bool isNeedDestroy)
{
    COND_RETURN_VOID(*eventPtr == nullptr, "event is nullptr");
    bool canEventbeDelete = (*eventPtr)->TryFreeEventIdAndCheckCanBeDelete(freeId, isNeedDestroy);
    if (canEventbeDelete) {
        (void)(*eventPtr)->ReleaseDrvResource();
        if ((*eventPtr)->Device_() != nullptr) {
            (*eventPtr)->Device_()->RemoveEvent(*eventPtr);
        }
        delete *eventPtr;
        (*eventPtr) = nullptr;
    }
}

rtError_t RegisterMemsetCaptureTask(TaskInfo& taskInfo, MemsetCaptureArgs* const captureArgs)
{
    if (captureArgs == nullptr) {
        return RT_ERROR_NONE;
    }
    if (captureArgs->firstTask == nullptr) {
        auto* const info = new (std::nothrow) MemcpyCaptureInfo{};
        NULL_PTR_RETURN(info, RT_ERROR_MEMORY_ALLOCATION);
        if (taskInfo.type == TS_TASK_TYPE_MEMCPY) {
            auto& memcpyInfo = taskInfo.u.memcpyAsyncTaskInfo;
            info->singleMaxSize = captureArgs->singleMaxSize != 0U ? captureArgs->singleMaxSize : MEM_BLOCK_SIZE;
            info->capturedUb = IsDavidUbDma(memcpyInfo.copyType) || (memcpyInfo.copyType == RT_MEMCPY_DIR_D2D_UB);
            memcpyInfo.memcpyCaptureInfo = info;
        } else {
            taskInfo.u.memsetAsyncTaskInfo.memsetCaptureInfo = info;
        }
        info->type = RT_TASK_MEMSET;
        info->originalMemsetParams = captureArgs->originalParams;
        info->originalDstAttributes = captureArgs->originalDstAttributes;
        captureArgs->firstTask = &taskInfo;
    } else {
        if (taskInfo.type == TS_TASK_TYPE_MEMCPY) {
            taskInfo.u.memcpyAsyncTaskInfo.isFirstUserTask = false;
        }
        taskInfo.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    }
    GetMemoryCaptureInfo(*captureArgs->firstTask)->splitTasks.push_back(&taskInfo);
    return RT_ERROR_NONE;
}

rtError_t RegisterMemcpyCaptureTask(TaskInfo* const taskInfo, MemcpyCaptureArgs* const captureArgs)
{
    COND_PROC((captureArgs == nullptr), return RT_ERROR_NONE);
    if (captureArgs->memsetArgs != nullptr) {
        return RegisterMemsetCaptureTask(*taskInfo, captureArgs->memsetArgs);
    }
    MemcpyAsyncTaskInfo& memcpyInfo = taskInfo->u.memcpyAsyncTaskInfo;
    if (captureArgs->firstTask == nullptr) {
        std::unique_ptr<MemcpyCaptureInfo> captureInfo(new (std::nothrow) MemcpyCaptureInfo{});
        NULL_PTR_RETURN(captureInfo, RT_ERROR_MEMORY_ALLOCATION);
        Driver* const driver = taskInfo->stream->Device_()->Driver_();
        rtError_t error =
            driver->PtrGetAttributes(captureArgs->originalParams.src, &captureInfo->originalSrcAttributes);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        error = driver->PtrGetAttributes(captureArgs->originalParams.dst, &captureInfo->originalDstAttributes);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        captureInfo->originalParams = captureArgs->originalParams;
        captureInfo->singleMaxSize = captureArgs->singleMaxSize;
        captureInfo->splitTasks.push_back(taskInfo);
        memcpyInfo.memcpyCaptureInfo = captureInfo.release();
        captureArgs->firstTask = taskInfo;
    } else {
        MemcpyCaptureInfo* const captureInfo = captureArgs->firstTask->u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
        captureInfo->splitTasks.push_back(taskInfo);
        memcpyInfo.isFirstUserTask = false;
        taskInfo->taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    }
    return RT_ERROR_NONE;
}

static rtError_t CheckUpdateAddressAttributes(
    Driver* const driver, const void* const address, const rtPtrAttributes_t& originalAttributes,
    const char_t* const paramName, const char_t* const operation)
{
    UNUSED(paramName);
    UNUSED(operation);
    rtPtrAttributes_t attributes = {};
    const rtError_t error = driver->PtrGetAttributes(address, &attributes);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (originalAttributes.location.type != attributes.location.type) ||
            (originalAttributes.location.id != attributes.location.id) ||
            (originalAttributes.pageSize != attributes.pageSize),
        RT_ERROR_INVALID_VALUE, operation,
        RtFmtMsg(
            "address=%p, location.type=" RT_ENUM_LOG_FORMAT("%d") ", location.id=%u, pageSize=%u", address,
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(attributes.location.type), RtMemLocationTypeToString(attributes.location.type)),
            attributes.location.id, attributes.pageSize),
        paramName,
        RtFmtMsg(
            "address attributes unchanged from the initial capture: location.type=" RT_ENUM_LOG_FORMAT(
                "%d") ", location.id=%u, pageSize=%u",
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(originalAttributes.location.type),
                RtMemLocationTypeToString(originalAttributes.location.type)),
            originalAttributes.location.id, originalAttributes.pageSize));
    return RT_ERROR_NONE;
}

rtError_t CreateUpdateInfoForSplitTask(const MemcpyCaptureInfo* const captureInfo)
{
    for (TaskInfo* const fragment : captureInfo->splitTasks) {
        COND_PROC(fragment->updateInfo != nullptr, continue;);
        fragment->updateInfo = new (std::nothrow) TaskUpdateInfo{};
        COND_RETURN_AND_MSG_OUTER(
            fragment->updateInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(TaskUpdateInfo),
            "new");
        fragment->updateInfo->latestParams.type = captureInfo->type;
    }
    return RT_ERROR_NONE;
}

rtError_t CacheMemsetTaskParams(TaskInfo& taskInfo, const rtTaskParams& params)
{
    // The registered memcpy callback identifies CC mode, including for native memset tasks.
    COND_RETURN_WITH_NOLOG(
        taskInfo.stream->Device_()->GetCachedDevInfoProcFunc().memProcFunc.memcpyAsync != nullptr,
        RT_ERROR_FEATURE_NOT_SUPPORT);
    auto* const captureInfo = GetMemoryCaptureInfo(taskInfo);
    COND_RETURN_AND_MSG_OUTER(
        (captureInfo == nullptr) || (captureInfo->type != RT_TASK_MEMSET), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Setting memset task parameters", "task",
        "Only the first captured task of aclrtMemsetAsync supports setting memset parameters");
    const rtMemsetTaskParams& memsetParams = params.memsetTaskParams;
    COND_RETURN_AND_MSG_OUTER(
        (params.taskGrp != nullptr) || (params.opInfoPtr != nullptr) || (params.opInfoSize != 0U),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Setting memset task parameters", "params",
        "taskGrp and opInfoPtr must be nullptr and opInfoSize must be 0");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memsetParams.devPtr, RT_ERROR_INVALID_VALUE, "Setting memset task parameters");
    const uint32_t originalElementSize = captureInfo->originalMemsetParams.elementSize;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (memsetParams.elementSize != 1U) && (memsetParams.elementSize != sizeof(uint32_t)), RT_ERROR_INVALID_VALUE,
        "Setting memset task parameters", memsetParams.elementSize, "params->memsetTaskParams.elementSize", "1 or 4");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        memsetParams.elementSize != originalElementSize, RT_ERROR_INVALID_VALUE, "Setting memset task parameters",
        memsetParams.elementSize, "params->memsetTaskParams.elementSize", originalElementSize);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        memsetParams.count > (UINT64_MAX / memsetParams.elementSize), RT_ERROR_INVALID_VALUE,
        "Setting memset task parameters", memsetParams.count, "params->memsetTaskParams.count",
        RtFmtMsg("less than or equal to UINT64_MAX / %u", memsetParams.elementSize));
    if (memsetParams.elementSize == sizeof(uint32_t)) {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            (RtPtrToValue(memsetParams.devPtr) % sizeof(uint32_t)) != 0U, RT_ERROR_MEMORY_ADDRESS_UNALIGNED,
            "Setting memset task parameters", memsetParams.devPtr, "params->memsetTaskParams.devPtr", "4-byte aligned");
    }

    Driver* const driver = taskInfo.stream->Device_()->Driver_();
    const bool isMemcpy = taskInfo.type == TS_TASK_TYPE_MEMCPY;
    COND_RETURN_AND_MSG_OUTER(
        isMemcpy && (captureInfo->capturedUb || Runtime::Instance()->GetConnectUbFlag()), RT_ERROR_FEATURE_NOT_SUPPORT,
        ErrorCode::EE1016, "Setting memset task parameters",
        "Updating a memcpy-backed memset task on UB is not supported");
    rtError_t error = CheckUpdateAddressAttributes(
        driver, memsetParams.devPtr, captureInfo->originalDstAttributes, "params->memsetTaskParams.devPtr",
        "Setting memset task parameters");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = CreateUpdateInfoForSplitTask(captureInfo);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    auto& latest = taskInfo.updateInfo->latestParams;
    if (isMemcpy) {
        const uint64_t byteCount = memsetParams.count * memsetParams.elementSize;
        const uint64_t h2dSize = std::min<uint64_t>(byteCount, captureInfo->singleMaxSize);
        std::shared_ptr<void> source;
        if (h2dSize != 0U) {
            if (memsetParams.elementSize == sizeof(uint32_t)) {
                error = CreateMemsetD32HostBuffer(
                    *taskInfo.stream->Device_(), h2dSize / sizeof(uint32_t), static_cast<uint32_t>(memsetParams.value),
                    source);
            } else {
                error = CreateMemsetHostBuffer(
                    *taskInfo.stream->Device_(), h2dSize, static_cast<uint32_t>(memsetParams.value), source);
            }
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        }
        captureInfo->pendingMemsetSource = std::move(source);
    }
    latest.u.memsetUpdateParams = memsetParams;
    latest.type = RT_TASK_MEMSET;
    return RT_ERROR_NONE;
}

rtError_t CacheMemcpyTaskParams(TaskInfo* const taskInfo, const rtTaskParams* const params)
{
    COND_RETURN_AND_MSG_OUTER(
        (taskInfo->type != TS_TASK_TYPE_MEMCPY) ||
            (taskInfo->u.memcpyAsyncTaskInfo.copyMethod != static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY)),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Setting memcpy task parameters", "task",
        "Only tasks created by aclrtMemcpyAsync support setting memcpy parameters; "
        "tasks created by aclrtMemcpy2dAsync or aclrtMemcpyBatchAsync are not supported");
    const MemcpyCaptureInfo* const captureInfo = taskInfo->u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
    COND_RETURN_ERROR(
        (captureInfo == nullptr) || (captureInfo->type != RT_TASK_MEMCPY), RT_ERROR_INVALID_VALUE,
        "Expected a captured memcpy task.");
    Driver* const driver = taskInfo->stream->Device_()->Driver_();
    const uint32_t copyType = taskInfo->u.memcpyAsyncTaskInfo.copyType;
    COND_RETURN_AND_MSG_OUTER(
        (driver->GetRunMode() == RT_RUN_MODE_ONLINE) && (IsDavidUbDma(copyType) || (copyType == RT_MEMCPY_DIR_D2D_UB)),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1016, "Setting memcpy task parameters",
        "Parameter updates are not supported for asynchronous memory copies "
        "that use the UB transfer channel in ACL Graph");
    const rtMemcpyTaskParams& memcpyParams = params->memcpyTaskParams;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params->taskGrp != nullptr, RT_ERROR_INVALID_VALUE, "Setting memcpy task parameters", params->taskGrp,
        "params->taskGrp", "nullptr");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params->opInfoPtr != nullptr, RT_ERROR_INVALID_VALUE, "Setting memcpy task parameters", params->opInfoPtr,
        "params->opInfoPtr", "nullptr");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params->opInfoSize != 0U, RT_ERROR_INVALID_VALUE, "Setting memcpy task parameters", params->opInfoSize,
        "params->opInfoSize", "0");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        params->memcpyTaskParams.src, RT_ERROR_INVALID_VALUE, "Setting memcpy task parameters");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        params->memcpyTaskParams.dst, RT_ERROR_INVALID_VALUE, "Setting memcpy task parameters");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        memcpyParams.kind != captureInfo->originalParams.kind, RT_ERROR_INVALID_VALUE, "Setting memcpy task parameters",
        MemcpyNewKindToString(memcpyParams.kind), "params->memcpyTaskParams.kind",
        MemcpyNewKindToString(captureInfo->originalParams.kind));
    rtError_t error = CheckUpdateAddressAttributes(
        driver, memcpyParams.src, captureInfo->originalSrcAttributes, "params->memcpyTaskParams.src",
        "Setting memcpy task parameters");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = CheckUpdateAddressAttributes(
        driver, memcpyParams.dst, captureInfo->originalDstAttributes, "params->memcpyTaskParams.dst",
        "Setting memcpy task parameters");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = CreateUpdateInfoForSplitTask(captureInfo);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    taskInfo->updateInfo->latestParams.u.memcpyUpdateParams = memcpyParams;
    taskInfo->updateInfo->latestParams.type = RT_TASK_MEMCPY;
    return RT_ERROR_NONE;
}

void MemsetAsyncTaskInit(
    TaskInfo* const taskInfo, void* const ptr, const uint64_t destMax, const uint32_t val, const uint64_t cnt,
    const uint32_t elementSize)
{
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_MEMSET;
    taskInfo->typeName = const_cast<char_t*>("MEMSET_ASYNC");

    auto& info = taskInfo->u.memsetAsyncTaskInfo;
    info.memsetCaptureInfo = nullptr;
    info.targetPtr = ptr;
    info.targetSize = destMax;
    info.fillCount = cnt;
    info.fillValue = (elementSize == 1U) ? ExpandByteToU32(val) : val;
    info.originalValue = static_cast<int32_t>(val);
    info.elementSize = elementSize;
}

static void InitUpdateBaseInfo(TaskInfo& task, const TaskInfo& fragment)
{
    task.type = TS_TASK_TYPE_NOP;
    task.stream = fragment.stream;
    task.id = fragment.id;
    task.taskSn = fragment.taskSn;
    task.pos = fragment.pos;
    task.flipNum = fragment.flipNum;
    task.sqeNum = fragment.sqeNum;
}

static rtError_t PrepareDmaMemcpyTaskUpdate(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes,
    const rtMemcpyTaskParams& params)
{
    CaptureModel* const model = static_cast<CaptureModel*>(taskInfo->stream->Model_());
    const GraphUpdateInfo& graphUpdate = model->GetGraphUpdateInfo();
    auto& capture = *taskInfo->u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
    const bool isMemset = capture.type == RT_TASK_MEMSET;
    auto source = std::move(capture.pendingMemsetSource);
    COND_RETURN_ERROR(
        isMemset && params.count != 0U && !source, RT_ERROR_INVALID_VALUE, "Missing cached memset source.");

    uint64_t offset = 0U;
    void* srcBase = params.src;
    if (!isMemset && (taskInfo->u.memcpyAsyncTaskInfo.copyKind == RT_MEMCPY_DEVICE_TO_DEVICE) &&
        (capture.originalSrcAttributes.location.type == RT_MEMORY_LOC_HOST)) {
        rtMemcpyKind_t kind = RT_MEMCPY_HOST_TO_DEVICE;
        ConvertMappedAddrToDevice(taskInfo->stream->Device_(), srcBase, kind);
    }
    for (TaskInfo* const fragment : capture.splitTasks) {
        TaskUpdateItem updateItem = {};
        updateItem.hasParams = true;
        updateItem.enabledUpdate = (!taskInfo->isEnabled && taskInfo->updateInfo->latestEnabled) ?
                                       TaskEnabledUpdate::ENABLE :
                                       TaskEnabledUpdate::NONE;
        TaskInfo temporaryTask = {};
        temporaryTask.u.memcpyAsyncTaskInfo = {};
        InitUpdateBaseInfo(temporaryTask, *fragment);
        ScopeGuard releaseTask([&temporaryTask]() {
            if (temporaryTask.type == TS_TASK_TYPE_MEMCPY) {
                ReleaseMemcpyUpdateDma(&temporaryTask, &temporaryTask.u.memcpyAsyncTaskInfo.dmaAddr);
                g_taskUnInitFunc[TS_TASK_TYPE_MEMCPY](&temporaryTask);
            }
        });
        const auto& fragmentInfo = fragment->u.memcpyAsyncTaskInfo;
        const bool fromDevice = isMemset && (fragmentInfo.copyKind == RT_MEMCPY_DEVICE_TO_DEVICE);
        const bool useHostTemplate = isMemset && !fromDevice;
        // A short H2D transfer resumes inside the same memset template.
        const uint64_t srcOffset = useHostTemplate ? offset % capture.singleMaxSize : offset;
        void* const src = fromDevice ? params.dst : RtValueToPtr<void*>(RtPtrToValue(srcBase) + srcOffset);
        const uint64_t available = useHostTemplate ? capture.singleMaxSize - srcOffset : capture.singleMaxSize;
        const uint64_t requestedSize = std::min<uint64_t>(available, params.count - offset);
        rtError_t error = RT_ERROR_NONE;
        void* const dst = RtValueToPtr<void*>(RtPtrToValue(params.dst) + offset);
        auto& update = updateItem.memcpyInfo;
        if (requestedSize != 0U) {
            error = MemcpyAsyncTaskInitV3(
                &temporaryTask, fragmentInfo.copyKind, src, dst, requestedSize, nullptr, nullptr, true);
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
            if (isMemset) {
                update.copyType = temporaryTask.u.memcpyAsyncTaskInfo.copyType;
            }
        }
        error = UpdateSqeBufferAndInitCopyBuffer(&temporaryTask, updateItem.hostSqeBuffer);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        update.src = src;
        update.dst = dst;
        update.count = temporaryTask.u.memcpyAsyncTaskInfo.size;
        update.dmaAddr = temporaryTask.u.memcpyAsyncTaskInfo.dmaAddr;
        updateItem.launchNo = graphUpdate.launchCnt + 1U;

        error = AppendTaskUpdateCopy(fragment, updateItem.hostSqeBuffer.get(), dsts, srcs, sizes);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        update.isMemsetH2D = useHostTemplate;
        if (useHostTemplate && (requestedSize != 0U)) {
            update.memsetSource = source;
        }
        error = EnqueueTaskUpdate(fragment, updateItem);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        offset += update.count;
        temporaryTask.u.memcpyAsyncTaskInfo.dmaAddr = {};
    }
    const char_t* const operation =
        isMemset ? "Updating an asynchronous memory set task" : "Updating an asynchronous memory copy task";
    const char_t* const paramName = isMemset ? "params->memsetTaskParams.count" : "params->memcpyTaskParams.count";
    UNUSED(operation);
    UNUSED(paramName);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        offset != params.count, RT_ERROR_INVALID_VALUE, operation, params.count, paramName,
        RtFmtMsg(
            "a copy size in bytes that does not exceed the buffer capacity available to the captured tasks "
            "(prepared size=%" PRIu64 " bytes, captured task count=%zu, stream_id=%d, task_id=%hu)",
            offset, capture.splitTasks.size(), taskInfo->stream->Id_(), taskInfo->id));
    return RT_ERROR_NONE;
}

rtError_t PrepareMemsetTaskUpdate(
    TaskInfo& taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    const auto& params = taskInfo.updateInfo->latestParams.u.memsetUpdateParams;
    const auto& fragments = GetMemoryCaptureInfo(taskInfo)->splitTasks;
    const uint64_t totalBytes = params.count * params.elementSize;
    uint64_t requiredCells = totalBytes / MEMSET_SQE_MAX_LEN;
    if (totalBytes % MEMSET_SQE_MAX_LEN != 0U) {
        ++requiredCells;
    }
    COND_RETURN_ERROR(
        requiredCells > fragments.size(), RT_ERROR_INVALID_VALUE,
        "Memset update requires more task cells than captured, requested=%" PRIu64 " bytes, captured cells=%zu.",
        totalBytes, fragments.size());
    auto* const model = static_cast<CaptureModel*>(taskInfo.stream->Model_());
    const uint32_t launchNo = model->GetGraphUpdateInfo().launchCnt + 1U;
    const TaskEnabledUpdate enabledUpdate = (!taskInfo.isEnabled && taskInfo.updateInfo->latestEnabled) ?
                                                TaskEnabledUpdate::ENABLE :
                                                TaskEnabledUpdate::NONE;
    uint64_t offset = 0U;
    for (TaskInfo* const fragment : fragments) {
        TaskInfo temporaryTask = {};
        TaskUpdateItem item = {};
        InitUpdateBaseInfo(temporaryTask, *fragment);
        item.launchNo = launchNo;
        item.hasParams = true;
        item.enabledUpdate = enabledUpdate;
        void* const dst = RtValueToPtr<void*>(RtPtrToValue(params.devPtr) + offset);
        const uint64_t size = std::min<uint64_t>(totalBytes - offset, MEMSET_SQE_MAX_LEN);
        if (size != 0U) {
            MemsetAsyncTaskInit(
                &temporaryTask, dst, size, static_cast<uint32_t>(params.value), size, params.elementSize);
        }
        item.u.memsetParams = {dst, params.value, static_cast<size_t>(size / params.elementSize), params.elementSize};
        rtError_t error = UpdateSqeBufferAndInitCopyBuffer(&temporaryTask, item.hostSqeBuffer);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        error = AppendTaskUpdateCopy(fragment, item.hostSqeBuffer.get(), dsts, srcs, sizes);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        error = EnqueueTaskUpdate(fragment, item);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        offset += size;
    }
    return RT_ERROR_NONE;
}

static void ApplyMemsetTaskUpdate(TaskInfo& taskInfo, TaskUpdateItem& updateItem)
{
    const auto& params = updateItem.u.memsetParams;
    auto& info = taskInfo.u.memsetAsyncTaskInfo;
    const uint32_t value = static_cast<uint32_t>(params.value);
    info.targetPtr = params.devPtr;
    info.targetSize = params.count * params.elementSize;
    info.fillCount = params.count * params.elementSize;
    info.fillValue = (params.elementSize == 1U) ? ExpandByteToU32(value) : value;
    info.originalValue = params.value;
    info.elementSize = params.elementSize;
}

void MemsetTaskUpdatePostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem)
{
    ApplyMemsetTaskUpdate(*taskInfo, updateItem);
    const auto* const capture = taskInfo->u.memsetAsyncTaskInfo.memsetCaptureInfo;
    if (capture == nullptr) {
        return;
    }
    // Capture registers the head first. Its queue is already locked by the caller.
    for (size_t i = 1U; i < capture->splitTasks.size(); ++i) {
        TaskInfo* const fragment = capture->splitTasks[i];
        auto& taskUpdate = *fragment->updateInfo;
        const std::lock_guard<std::mutex> queueLock(taskUpdate.updateMutex);
        auto& updateQueue = taskUpdate.updateQueue;
        if (!updateQueue.empty() && (updateQueue.front().launchNo == updateItem.launchNo)) {
            ApplyMemsetTaskUpdate(*fragment, updateQueue.front());
            updateQueue.pop();
        }
    }
}

static void MemcpyTaskUpdateItemPostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem)
{
    auto& memcpyInfo = taskInfo->u.memcpyAsyncTaskInfo;
    MemcpyTaskUpdateInfo& update = updateItem.memcpyInfo;
    RT_LOG(
        RT_LOG_INFO,
        "stream_id=%d, task_id=%hu, launchNo=%u, oldSrc=%p, oldDst=%p, "
        "oldCount=%" PRIu64 ", newSrc=%p, newDst=%p, newCount=%" PRIu64 ".",
        taskInfo->stream->Id_(), taskInfo->id, updateItem.launchNo, memcpyInfo.src, memcpyInfo.destPtr, memcpyInfo.size,
        update.src, update.dst, update.count);
    ReleaseMemcpyUpdateDma(taskInfo, &memcpyInfo.dmaAddr);
    memcpyInfo.dmaAddr = update.dmaAddr;
    update.dmaAddr = {};
    memcpyInfo.src = update.src;
    memcpyInfo.destPtr = update.dst;
    memcpyInfo.size = update.count;
    memcpyInfo.copySize = update.count;
    if (update.copyType.has_value()) {
        memcpyInfo.copyType = *update.copyType;
    }
    // Release the previous H2D buffer only after its DMA mapping has been released.
    if (update.isMemsetH2D && (memcpyInfo.guardMemVec != nullptr) && !memcpyInfo.guardMemVec->empty()) {
        auto& hostBuffer = memcpyInfo.guardMemVec->front();
        if (update.count == 0U) {
            hostBuffer.reset();
        } else {
            hostBuffer = std::move(update.memsetSource);
        }
    }
}

void MemcpyTaskUpdatePostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem)
{
    MemcpyTaskUpdateItemPostProc(taskInfo, updateItem);
    const auto& memcpyInfo = taskInfo->u.memcpyAsyncTaskInfo;
    // 子任务是从ERROR 过来，只处理自己就可以了。
    COND_PROC(!memcpyInfo.isFirstUserTask || (memcpyInfo.memcpyCaptureInfo == nullptr), return;);
    const MemcpyCaptureInfo& capture = *memcpyInfo.memcpyCaptureInfo;
    // Ordinary memcpy fragments keep the PR's per-task completion handling.
    COND_PROC(capture.type != RT_TASK_MEMSET, return;);
    // 父任务，要pop处理每一个子任务。
    for (TaskInfo* const fragment : capture.splitTasks) {
        COND_PROC(fragment == taskInfo, continue;);
        TaskUpdateInfo* const taskUpdate = fragment->updateInfo;
        const std::lock_guard<std::mutex> queueLock(taskUpdate->updateMutex);
        std::queue<TaskUpdateItem>& updateQueue = taskUpdate->updateQueue;
        if (!updateQueue.empty() && (updateQueue.front().launchNo == updateItem.launchNo)) {
            MemcpyTaskUpdateItemPostProc(fragment, updateQueue.front());
            updateQueue.pop();
        }
    }
}

rtError_t PrepareMemcpyTaskUpdate(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    const auto& memcpyInfo = taskInfo->u.memcpyAsyncTaskInfo;
    auto* const capture = memcpyInfo.memcpyCaptureInfo;
    NULL_PTR_RETURN(capture, RT_ERROR_INVALID_VALUE);
    const bool isMemset = capture->type == RT_TASK_MEMSET;
    const uint32_t copyType = memcpyInfo.copyType;
    const bool isUb = isMemset ? (capture->capturedUb || Runtime::Instance()->GetConnectUbFlag()) :
                                 ((taskInfo->stream->Device_()->Driver_()->GetRunMode() == RT_RUN_MODE_ONLINE) &&
                                  (IsDavidUbDma(copyType) || (copyType == RT_MEMCPY_DIR_D2D_UB)));
    COND_RETURN_ERROR(
        isUb, isMemset ? RT_ERROR_FEATURE_NOT_SUPPORT : RT_ERROR_MODEL_EXE_FAILED,
        "UB graph update is not supported, isMemset=%d, copyType=%u.", isMemset, copyType);
    if (isMemset) {
        const auto& fill = taskInfo->updateInfo->latestParams.u.memsetUpdateParams;
        const rtMemcpyTaskParams params = {
            fill.devPtr, capture->pendingMemsetSource.get(), fill.count * fill.elementSize,
            RT_MEMCPY_KIND_HOST_TO_DEVICE};
        return PrepareDmaMemcpyTaskUpdate(taskInfo, dsts, srcs, sizes, params);
    }
    const auto& params = taskInfo->updateInfo->latestParams.u.memcpyUpdateParams;
    return PrepareDmaMemcpyTaskUpdate(taskInfo, dsts, srcs, sizes, params);
}

static rtError_t GetMemcpyAsyncTaskParams(const MemcpyAsyncTaskInfo* const taskInfo, rtTaskParams* const params)
{
    SetCommonTaskParams(params);
    if (taskInfo->memcpyCaptureInfo != nullptr) {
        params->type = RT_TASK_MEMCPY;
        params->memcpyTaskParams = taskInfo->memcpyCaptureInfo->originalParams;
        return RT_ERROR_NONE;
    }
    params->type = RT_TASK_MEMCPY;
    params->memcpyTaskParams.dst = taskInfo->destPtr;
    params->memcpyTaskParams.src = taskInfo->src;
    params->memcpyTaskParams.count = taskInfo->size;
    params->memcpyTaskParams.kind = static_cast<rtMemcpyKind>(taskInfo->copyKind);
    return RT_ERROR_NONE;
}

static rtError_t GetMemcpy2DTaskParams(const MemcpyAsyncTaskInfo* const taskInfo, rtTaskParams* const params)
{
    COND_RETURN_ERROR(
        taskInfo->copyKind > RT_MEMCPY_DEVICE_TO_DEVICE, RT_ERROR_INVALID_VALUE, "Unsupported memcpy2D kind=%u.",
        taskInfo->copyKind);
    params->type = RT_TASK_MEMCPY_2D;
    params->memcpy2DTaskParams.dst = taskInfo->destPtr;
    params->memcpy2DTaskParams.src = taskInfo->src;
    params->memcpy2DTaskParams.dpitch = taskInfo->dstPitch;
    params->memcpy2DTaskParams.spitch = taskInfo->srcPitch;
    params->memcpy2DTaskParams.width = taskInfo->width;
    params->memcpy2DTaskParams.height = taskInfo->height;
    params->memcpy2DTaskParams.kind = static_cast<rtMemcpyKind>(taskInfo->copyKind);
    return RT_ERROR_NONE;
}

static rtError_t GetMemcpyBatchTaskParams(const MemcpyAsyncTaskInfo* const taskInfo, rtTaskParams* const params)
{
    const MemcpyBatchTaskParamsInfo* const batchParams = taskInfo->batchParams;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        batchParams, RT_ERROR_INVALID_VALUE, "Obtaining the Memcpy Batch task parameters");
    params->type = RT_TASK_MEMCPY_BATCH;
    params->memcpyBatchTaskParams.dsts = batchParams->dsts;
    params->memcpyBatchTaskParams.destMaxs = batchParams->destMaxs;
    params->memcpyBatchTaskParams.srcs = batchParams->srcs;
    params->memcpyBatchTaskParams.sizes = batchParams->sizes;
    params->memcpyBatchTaskParams.numBatches = batchParams->numBatches;
    params->memcpyBatchTaskParams.attrs = batchParams->attrs;
    params->memcpyBatchTaskParams.attrsIndexes = batchParams->attrsIndexes;
    params->memcpyBatchTaskParams.numAttrs = batchParams->numAttrs;
    return RT_ERROR_NONE;
}

rtError_t GetMemcpyTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    SetCommonTaskParams(params);
    const MemcpyAsyncTaskInfo* const memcpyTaskInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
    rtError_t error = RT_ERROR_NONE;
    switch (static_cast<rtAsyncCpyMethod>(memcpyTaskInfo->copyMethod)) {
        case rtAsyncCpyMethod::RT_ASYNC_CPY:
            error = GetMemcpyAsyncTaskParams(memcpyTaskInfo, params);
            break;
        case rtAsyncCpyMethod::RT_ASYNC_CPY_2D:
            error = GetMemcpy2DTaskParams(memcpyTaskInfo, params);
            break;
        case rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH:
            error = GetMemcpyBatchTaskParams(memcpyTaskInfo, params);
            break;
        default:
            error = RT_ERROR_INVALID_VALUE;
            break;
    }
    return error;
}

rtError_t GetMemsetTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    const auto* const captureInfo = GetMemoryCaptureInfo(*taskInfo);
    if ((captureInfo != nullptr) && (captureInfo->type == RT_TASK_MEMSET)) {
        params->type = RT_TASK_MEMSET;
        SetCommonTaskParams(params);
        const bool updated = (taskInfo->updateInfo != nullptr) && (taskInfo->updateInfo->latestParams.isValid == 1U);
        params->memsetTaskParams =
            updated ? taskInfo->updateInfo->latestParams.u.memsetUpdateParams : captureInfo->originalMemsetParams;
        return RT_ERROR_NONE;
    }
    const MemsetAsyncTaskInfo* const memsetTaskInfo = &(taskInfo->u.memsetAsyncTaskInfo);
    COND_RETURN_ERROR(
        (memsetTaskInfo->elementSize != 1U) && (memsetTaskInfo->elementSize != sizeof(uint32_t)),
        RT_ERROR_INVALID_VALUE, "Unsupported memset element size=%u.", memsetTaskInfo->elementSize);
    params->type = RT_TASK_MEMSET;
    SetCommonTaskParams(params);
    params->memsetTaskParams.devPtr = memsetTaskInfo->targetPtr;
    params->memsetTaskParams.value = memsetTaskInfo->originalValue;
    params->memsetTaskParams.count = memsetTaskInfo->fillCount / memsetTaskInfo->elementSize;
    params->memsetTaskParams.elementSize = memsetTaskInfo->elementSize;
    return RT_ERROR_NONE;
}

rtError_t GetCaptureRecordTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    params->type = RT_TASK_EVENT_RECORD;
    SetCommonTaskParams(params);

    Event* event = taskInfo->u.memWriteValueTask.event;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        event, RT_ERROR_INVALID_VALUE, "Obtaining the Event Record task parameters in capture mode");
    params->eventRecordTaskParams.event = static_cast<rtEvent_t>(event->GetInnerHandle());
    params->eventRecordTaskParams.eventFlag = static_cast<uint32_t>(event->GetEventFlag());
    params->eventRecordTaskParams.recordFlag = RT_EVENT_RECORD_DEFAULT;

    return RT_ERROR_NONE;
}

rtError_t GetCaptureExternalRecordTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    params->type = RT_TASK_EVENT_RECORD;
    SetCommonTaskParams(params);

    Event* event = taskInfo->u.writeValTask.event;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        event, RT_ERROR_INVALID_VALUE, "Obtaining the Event Record task parameters in capture mode");
    params->eventRecordTaskParams.event = static_cast<rtEvent_t>(event->GetInnerHandle());
    params->eventRecordTaskParams.eventFlag = static_cast<uint32_t>(event->GetEventFlag());
    params->eventRecordTaskParams.recordFlag = RT_EVENT_RECORD_EXTERNAL;

    return RT_ERROR_NONE;
}

rtError_t GetCaptureWaitTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    params->type = RT_TASK_EVENT_WAIT;
    SetCommonTaskParams(params);

    Event* const event = taskInfo->u.memWaitValueTask.event;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        event, RT_ERROR_INVALID_VALUE, "Obtaining the Event Wait task parameters in capture mode");
    params->eventWaitTaskParams.event = static_cast<rtEvent_t>(event->GetInnerHandle());
    params->eventWaitTaskParams.eventFlag = static_cast<uint32_t>(event->GetEventFlag());
    params->eventWaitTaskParams.waitFlag =
        (taskInfo->type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL) ? RT_EVENT_WAIT_EXTERNAL : RT_EVENT_WAIT_DEFAULT;

    return RT_ERROR_NONE;
}

rtError_t GetCaptureResetTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    params->type = RT_TASK_EVENT_RESET;
    SetCommonTaskParams(params);

    Event* event = taskInfo->u.memWriteValueTask.event;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        event, RT_ERROR_INVALID_VALUE, "Obtaining the Event Reset task parameters in capture mode");
    params->eventResetTaskParams.event = static_cast<rtEvent_t>(event->GetInnerHandle());
    params->eventResetTaskParams.eventFlag = static_cast<uint32_t>(event->GetEventFlag());
    params->eventResetTaskParams.resetFlag = RT_EVENT_WAIT_DEFAULT;

    return RT_ERROR_NONE;
}

rtError_t GetWriteValueTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    params->type = RT_TASK_VALUE_WRITE;
    SetCommonTaskParams(params);

    params->valueWriteTaskParams.devAddr = RtValueToPtr<void*>(taskInfo->u.memWriteValueTask.devAddr);
    params->valueWriteTaskParams.value = taskInfo->u.memWriteValueTask.value;

    return RT_ERROR_NONE;
}

rtError_t GetWaitValueTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    params->type = RT_TASK_VALUE_WAIT;
    SetCommonTaskParams(params);

    params->valueWaitTaskParams.devAddr = RtValueToPtr<void*>(taskInfo->u.memWaitValueTask.devAddr);
    params->valueWaitTaskParams.value = taskInfo->u.memWaitValueTask.value;
    params->valueWaitTaskParams.flag = taskInfo->u.memWaitValueTask.flag;

    return RT_ERROR_NONE;
}

rtError_t GetEventRecordLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    const TaskUpdateParams& latestParams = taskInfo->updateInfo->latestParams;
    params->type = RT_TASK_EVENT_RECORD;
    SetCommonTaskParams(params);
    params->eventRecordTaskParams.event =
        static_cast<rtEvent_t>(latestParams.u.eventRecordUpdateParams.event->GetInnerHandle());
    params->eventRecordTaskParams.eventFlag = latestParams.u.eventRecordUpdateParams.eventFlag;
    params->eventRecordTaskParams.recordFlag = latestParams.u.eventRecordUpdateParams.recordFlag;
    return RT_ERROR_NONE;
}

rtError_t GetEventWaitLastestParams(const TaskInfo& taskInfo, rtTaskParams& params)
{
    const TaskUpdateParams& latestParams = taskInfo.updateInfo->latestParams;
    params.type = RT_TASK_EVENT_WAIT;
    SetCommonTaskParams(&params);
    params.eventWaitTaskParams.event =
        static_cast<rtEvent_t>(latestParams.u.eventWaitUpdateParams.event->GetInnerHandle());
    params.eventWaitTaskParams.eventFlag = latestParams.u.eventWaitUpdateParams.eventFlag;
    params.eventWaitTaskParams.waitFlag = latestParams.u.eventWaitUpdateParams.waitFlag;
    return RT_ERROR_NONE;
}

rtError_t GetWriteValueTaskLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    const TaskUpdateParams& latestParams = taskInfo->updateInfo->latestParams;
    params->type = RT_TASK_VALUE_WRITE;
    SetCommonTaskParams(params);
    params->valueWriteTaskParams = latestParams.u.valueWriteUpdateParams;
    return RT_ERROR_NONE;
}

rtError_t GetWaitValueTaskLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    const TaskUpdateParams& latestParams = taskInfo->updateInfo->latestParams;
    params->type = RT_TASK_VALUE_WAIT;
    SetCommonTaskParams(params);
    params->valueWaitTaskParams = latestParams.u.valueWaitUpdateParams;
    return RT_ERROR_NONE;
}

rtError_t GetMemcpyTaskLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    const TaskUpdateParams& latestParams = taskInfo->updateInfo->latestParams;
    params->type = RT_TASK_MEMCPY;
    SetCommonTaskParams(params);
    params->memcpyTaskParams = latestParams.u.memcpyUpdateParams;
    return RT_ERROR_NONE;
}

static rtError_t CheckUpdatingTaskParams(TaskInfo* const taskInfo, rtTaskParams* const params)
{
    rtTaskType taskType;
    const rtError_t error = ConvertTaskType(taskInfo, &taskType);
    ERROR_RETURN(error, "get task type failed, retCode=%#x.", error);
    const bool isSupportedTaskType = (taskType == RT_TASK_KERNEL) || (taskType == RT_TASK_EVENT_RECORD) ||
                                     (taskType == RT_TASK_EVENT_WAIT) || (taskType == RT_TASK_EVENT_RESET) ||
                                     (taskType == RT_TASK_VALUE_WRITE) || (taskType == RT_TASK_VALUE_WAIT);
    COND_RETURN_AND_MSG_RESERVED_PARAM_WITH_FUNC_DESC(
        !isSupportedTaskType, RT_ERROR_INVALID_VALUE, "task",
        "Only the existing kernel, event, value write and value wait task types support "
        "updating task parameters to TASK_VALUE_WRITE(5) or TASK_VALUE_WAIT(6)",
        "Updating value write or value wait task parameters");

    COND_RETURN_AND_MSG_OUTER(
        (taskInfo->type == TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL) ||
            (taskInfo->type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Setting task parameters", "task",
        RtFmtMsg(
            "External event record or wait tasks cannot be changed to TASK_VALUE_WRITE(5) or TASK_VALUE_WAIT(6) "
            "(stream_id=%d, task_id=%hu)",
            taskInfo->stream->Id_(), GetTaskId(taskInfo)));

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params->taskGrp != nullptr, RT_ERROR_INVALID_VALUE, "Updating value write or value wait task parameters",
        params->taskGrp, "params->taskGrp", "nullptr");

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params->opInfoPtr != nullptr, RT_ERROR_INVALID_VALUE, "Updating value write or value wait task parameters",
        params->opInfoPtr, "params->opInfoPtr", "nullptr");

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params->opInfoSize != 0U, RT_ERROR_INVALID_VALUE, "Updating value write or value wait task parameters",
        params->opInfoSize, "params->opInfoSize", "0");

    COND_RETURN_WARN(
        IsTaskBelongToSubCaptureMdl(taskInfo), RT_ERROR_FEATURE_NOT_SUPPORT,
        "task belongs to sub ACL Graph, does not support updating task parameters");

    return RT_ERROR_NONE;
}

static rtError_t CheckTaskGroupAndOpInfoParams(const rtTaskParams& params)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params.taskGrp != nullptr, RT_ERROR_INVALID_VALUE, "Setting task parameters", params.taskGrp, "params->taskGrp",
        "NULL pointer");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params.opInfoPtr != nullptr, RT_ERROR_INVALID_VALUE, "Setting task parameters", params.opInfoPtr,
        "params->opInfoPtr", "NULL pointer");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        params.opInfoSize != 0U, RT_ERROR_INVALID_VALUE, "Setting task parameters", params.opInfoSize,
        "params->opInfoSize", "0");
    return RT_ERROR_NONE;
}

rtError_t CacheEventRecordTaskParams(TaskInfo* taskInfo, const rtTaskParams* params)
{
    COND_RETURN_AND_MSG_OUTER(
        taskInfo->type != TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Setting task parameters", "task",
        RtFmtMsg(
            "TASK_EVENT_RECORD(2) updates require an external event record task "
            "(stream_id=%d, task_id=%hu). Select an external event record task",
            taskInfo->stream->Id_(), GetTaskId(taskInfo)));
    const rtError_t paramsError = CheckTaskGroupAndOpInfoParams(*params);
    ERROR_RETURN(
        paramsError, "Invalid task group or op info parameters, retCode=%#x.", static_cast<uint32_t>(paramsError));

    const rtEventRecordTaskParams& recordParams = params->eventRecordTaskParams;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        recordParams.recordFlag != RT_EVENT_RECORD_EXTERNAL, RT_ERROR_INVALID_VALUE, "Setting task parameters",
        RtEventRecordFlagToString(recordParams.recordFlag), "params->eventRecordTaskParams.recordFlag",
        RtFmtMsg("RT_EVENT_RECORD_EXTERNAL(0x%X)", static_cast<uint32_t>(RT_EVENT_RECORD_EXTERNAL)));

    Event* newEvent = nullptr;
    rtError_t error = GetValidatedObject<Event>(recordParams.event, newEvent);
    ERROR_RETURN(error, "Failed to validate event handle, retCode=%#x.", error);
    COND_RETURN_AND_MSG_OUTER(
        newEvent == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1004, "Setting task parameters",
        "params->eventRecordTaskParams.event");
    COND_RETURN_AND_MSG_OUTER(
        newEvent->Context_() != taskInfo->stream->Context_(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1010,
        "Setting task parameters", RtFmtMsg("event (event_id=%d)", newEvent->EventId_()),
        RtFmtMsg(
            "The specified event belongs to context %p, but the task being updated belongs to context %p",
            newEvent->Context_(), taskInfo->stream->Context_()));

    Event* const oldEvent = taskInfo->u.writeValTask.event;
    NULL_PTR_RETURN(oldEvent, RT_ERROR_INVALID_VALUE);
    const uint64_t oldEventFlag = oldEvent->GetEventFlag();
    const uint64_t newEventFlag = newEvent->GetEventFlag();
    constexpr uint64_t allowedDiff = static_cast<uint64_t>(RT_EVENT_TIME_LINE);
    const uint64_t eventFlagDiff = oldEventFlag ^ newEventFlag;

    COND_RETURN_AND_MSG_OUTER(
        (eventFlagDiff & ~allowedDiff) != 0U, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Setting task parameters",
        recordParams.event, "params->eventRecordTaskParams.event",
        RtFmtMsg(
            "Event flags may differ only in RT_EVENT_TIME_LINE(0x08), old_flag=%#llx, new_flag=%#llx",
            static_cast<uint64_t>(oldEventFlag), static_cast<uint64_t>(newEventFlag)));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        static_cast<uint64_t>(recordParams.eventFlag) != newEventFlag, RT_ERROR_INVALID_VALUE,
        "Setting task parameters", RtFmtMsg("%#x", recordParams.eventFlag), "params->eventRecordTaskParams.eventFlag",
        RtFmtMsg(
            "%#llx, matching the flags of event (event_id=%d)", static_cast<uint64_t>(newEventFlag),
            newEvent->EventId_()));

    if (newEvent->IsEventWithTimeline()) {
        const Device* const dev = taskInfo->stream->Device_();
        COND_RETURN_WARN(
            !dev->CheckFeatureSupport(TS_FEATURE_SQ_DYNAMIC_ENABLE_CQE), RT_ERROR_FEATURE_NOT_SUPPORT,
            "current device does not support changing external record timeline mode");
    }

    const CaptureModel* const captureModel = static_cast<CaptureModel*>(taskInfo->stream->Model_());
    NULL_PTR_RETURN(captureModel, RT_ERROR_MODEL_NULL);
    error = captureModel->CheckExternalEventConstraints(newEvent, true);
    ERROR_RETURN(error, "External event constraints check failed, retCode=%#x.", static_cast<uint32_t>(error));

    error = newEvent->TrySwitchToSoftwareMode();
    ERROR_RETURN(error, "Failed to switch event to software mode, retCode=%#x.", static_cast<uint32_t>(error));

    TaskUpdateParams& latestParams = taskInfo->updateInfo->latestParams;
    latestParams.type = RT_TASK_EVENT_RECORD;
    latestParams.u.eventRecordUpdateParams.event = newEvent;
    latestParams.u.eventRecordUpdateParams.eventFlag = static_cast<uint32_t>(newEventFlag);
    latestParams.u.eventRecordUpdateParams.recordFlag = RT_EVENT_RECORD_EXTERNAL;
    newEvent->SetRecordFlag(RT_EVENT_RECORD_EXTERNAL);
    return RT_ERROR_NONE;
}

static rtError_t ResolveExternalWaitUpdateEvent(const TaskInfo& taskInfo, const rtTaskParams& params, Event*& newEvent)
{
    COND_RETURN_AND_MSG_OUTER(
        taskInfo.type != TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Setting task parameters", "task",
        RtFmtMsg(
            "TASK_EVENT_WAIT(3) updates require an external event wait task "
            "(stream_id=%d, task_id=%u). Select an external event wait task",
            taskInfo.stream->Id_(), GetTaskId(&taskInfo)));
    const rtError_t paramsError = CheckTaskGroupAndOpInfoParams(params);
    if (paramsError != RT_ERROR_NONE) {
        return paramsError;
    }

    const rtEventWaitTaskParams& waitParams = params.eventWaitTaskParams;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        waitParams.waitFlag != RT_EVENT_WAIT_EXTERNAL, RT_ERROR_INVALID_VALUE, "Setting task parameters",
        AclEventWaitFlagToString(waitParams.waitFlag), "params->eventWaitTaskParams.waitFlag",
        RtFmtMsg("RT_EVENT_WAIT_EXTERNAL(0x%X)", static_cast<uint32_t>(RT_EVENT_WAIT_EXTERNAL)));

    const rtError_t error = GetValidatedObject<Event>(waitParams.event, newEvent);
    ERROR_RETURN(error, "Failed to validate event handle, retCode=%#x.", static_cast<uint32_t>(error));
    COND_RETURN_AND_MSG_OUTER(
        newEvent == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1004, "Setting task parameters",
        "params->eventWaitTaskParams.event");
    return RT_ERROR_NONE;
}

static rtError_t CheckExternalWaitEventCompatibility(
    const TaskInfo& taskInfo, const rtEventWaitTaskParams& waitParams, const Event& newEvent, uint64_t oldEventFlag,
    uint64_t newEventFlag)
{
    const uint32_t currentFlag = newEvent.GetWaitFlag();
    COND_RETURN_AND_MSG_OUTER(
        (currentFlag != UINT32_MAX) && (currentFlag != RT_EVENT_WAIT_EXTERNAL), RT_ERROR_INVALID_VALUE,
        ErrorCode::EE1018, "Setting task parameters",
        RtFmtMsg(
            "The event wait flag must remain EXTERNAL for external wait task updates, "
            "currentFlag=0x%X, expected=RT_EVENT_WAIT_EXTERNAL(0x%X)",
            currentFlag, static_cast<uint32_t>(RT_EVENT_WAIT_EXTERNAL)));
    constexpr uint64_t allowedDiff = static_cast<uint64_t>(RT_EVENT_TIME_LINE);
    const uint64_t eventFlagDiff = oldEventFlag ^ newEventFlag;

    COND_RETURN_AND_MSG_OUTER(
        (eventFlagDiff & ~allowedDiff) != 0U, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Setting task parameters",
        waitParams.event, "params->eventWaitTaskParams.event",
        RtFmtMsg(
            "Event flags may differ only in RT_EVENT_TIME_LINE(0x08), old_flag=%#llx, new_flag=%#llx",
            static_cast<uint64_t>(oldEventFlag), static_cast<uint64_t>(newEventFlag)));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        static_cast<uint64_t>(waitParams.eventFlag) != newEventFlag, RT_ERROR_INVALID_VALUE, "Setting task parameters",
        RtFmtMsg("%#x", waitParams.eventFlag), "params->eventWaitTaskParams.eventFlag",
        RtFmtMsg(
            "%#llx, matching the flags of event (event_id=%d)", static_cast<uint64_t>(newEventFlag),
            newEvent.EventId_()));

    COND_RETURN_AND_MSG_OUTER(
        newEvent.Context_() != taskInfo.stream->Context_(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1010,
        "Setting task parameters", RtFmtMsg("event (event_id=%d)", newEvent.EventId_()),
        RtFmtMsg(
            "The specified event belongs to context %p, but the task being updated belongs to context %p",
            newEvent.Context_(), taskInfo.stream->Context_()));
    COND_RETURN_AND_MSG_OUTER(
        !newEvent.IsNewMode() ||
            ((newEventFlag != RT_EVENT_DDSYNC_NS) && (newEventFlag != (RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE))),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::WE0001, "Setting task parameters",
        "External wait updates require events created with RT_EVENT_DDSYNC_NS or RT_EVENT_DDSYNC_NS | "
        "RT_EVENT_TIME_LINE");
    return RT_ERROR_NONE;
}

rtError_t CacheEventWaitTaskParams(TaskInfo& taskInfo, const rtTaskParams& params)
{
    Event* newEvent = nullptr;
    rtError_t error = ResolveExternalWaitUpdateEvent(taskInfo, params, newEvent);
    if (error != RT_ERROR_NONE) {
        return error;
    }
    Event* oldEvent = nullptr;
    {
        const std::lock_guard<std::mutex> taskUpdateLock(taskInfo.updateInfo->updateMutex);
        oldEvent = taskInfo.u.memWaitValueTask.event;
    }
    NULL_PTR_RETURN(oldEvent, RT_ERROR_INVALID_VALUE);
    const uint64_t oldEventFlag = oldEvent->GetEventFlag();
    const uint64_t newEventFlag = newEvent->GetEventFlag();
    error = CheckExternalWaitEventCompatibility(
        taskInfo, params.eventWaitTaskParams, *newEvent, oldEventFlag, newEventFlag);
    if (error != RT_ERROR_NONE) {
        return error;
    }
    auto* const captureModel = static_cast<CaptureModel*>(taskInfo.stream->Model_());
    error = captureModel->CheckExternalEventConstraints(newEvent, false);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = newEvent->TrySwitchToSoftwareMode();
    ERROR_RETURN(error, "Failed to switch event to software mode, retCode=%#x.", static_cast<uint32_t>(error));

    TaskUpdateParams& latestParams = taskInfo.updateInfo->latestParams;
    latestParams.type = RT_TASK_EVENT_WAIT;
    latestParams.u.eventWaitUpdateParams.event = newEvent;
    latestParams.u.eventWaitUpdateParams.eventFlag = static_cast<uint32_t>(newEventFlag);
    latestParams.u.eventWaitUpdateParams.waitFlag = RT_EVENT_WAIT_EXTERNAL;
    newEvent->SetWaitFlag(RT_EVENT_WAIT_EXTERNAL);
    return RT_ERROR_NONE;
}

rtError_t CacheWriteValueTaskParams(TaskInfo* taskInfo, rtTaskParams* params)
{
    ERROR_RETURN(CheckUpdatingTaskParams(taskInfo, params), "task type or input params is invalid");

    TaskUpdateParams& latestParams = taskInfo->updateInfo->latestParams;
    latestParams.type = RT_TASK_VALUE_WRITE;
    latestParams.u.valueWriteUpdateParams = params->valueWriteTaskParams;
    return RT_ERROR_NONE;
}

rtError_t CacheWaitValueTaskParams(TaskInfo* taskInfo, rtTaskParams* params)
{
    ERROR_RETURN(CheckUpdatingTaskParams(taskInfo, params), "task type or input params is invalid");

    TaskUpdateParams& latestParams = taskInfo->updateInfo->latestParams;
    latestParams.type = RT_TASK_VALUE_WAIT;
    latestParams.u.valueWaitUpdateParams = params->valueWaitTaskParams;
    return RT_ERROR_NONE;
}

rtError_t UpdateWriteValueTaskParams(TaskInfo* const taskInfo, const TaskUpdateParams* const params)
{
    TaskClearForUpdate(taskInfo);
    (void)MemWriteValueTaskInit(
        taskInfo, params->u.valueWriteUpdateParams.devAddr, params->u.valueWriteUpdateParams.value);
    taskInfo->u.memWriteValueTask.awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_64BIT;
    taskInfo->type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    taskInfo->typeName = "MEM_WRITE_VALUE";
    taskInfo->sqeNum = 1U;

    Stream* stm = taskInfo->stream;
    Device* dev = stm->Device_();
    RT_LOG(
        RT_LOG_INFO,
        "update or convert to ValueWriteTask succ: device_id=%u, stream_id=%d, task_id=%hu, "
        "taskType=" RT_ENUM_LOG_FORMAT("%d") ", devAddr=%#llx, value=%llu",
        dev->Id_(), stm->Id_(), taskInfo->id,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(taskInfo->type), RT_ENUM_LOG_NAME(taskInfo->typeName)),
        taskInfo->u.memWriteValueTask.devAddr, taskInfo->u.memWriteValueTask.value);
    return RT_ERROR_NONE;
}

rtError_t UpdateWaitValueTaskParams(TaskInfo* const taskInfo, const TaskUpdateParams* const params)
{
    TaskClearForUpdate(taskInfo);
    // 需要先赋值类型，此类型会影响Init中的内存申请方式
    taskInfo->type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    taskInfo->typeName = "MEM_WAIT_VALUE";
    const rtError_t error = MemWaitValueTaskInit(
        taskInfo, params->u.valueWaitUpdateParams.devAddr, params->u.valueWaitUpdateParams.value,
        params->u.valueWaitUpdateParams.flag);
    ERROR_RETURN_MSG_INNER(error, "mem wait value init failed, retCode=%#x.", error);
    taskInfo->u.memWaitValueTask.awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_64BIT;
    taskInfo->sqeNum = GetSendSqeNum(taskInfo);

    Stream* stm = taskInfo->stream;
    Device* dev = stm->Device_();
    RT_LOG(
        RT_LOG_INFO,
        "update or convert to ValueWaitTask succ: device_id=%u, stream_id=%d, task_id=%hu, "
        "taskType=" RT_ENUM_LOG_FORMAT("%d") ", devAddr=%#llx, value=%llu, flag=%u",
        dev->Id_(), stm->Id_(), taskInfo->id,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(taskInfo->type), RT_ENUM_LOG_NAME(taskInfo->typeName)),
        taskInfo->u.memWaitValueTask.devAddr, taskInfo->u.memWaitValueTask.value, taskInfo->u.memWaitValueTask.flag);
    return RT_ERROR_NONE;
}
#endif

#if F_DESC("CreateL2AddrTask")
rtError_t CreateL2AddrTaskInit(TaskInfo* const taskInfo, const uint64_t ptePtrAddr)
{
    CreateL2AddrTaskInfo* createL2AddrTaskInfo = &(taskInfo->u.createL2AddrTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_CREATE_L2_ADDR;
    taskInfo->typeName = "CREATE_L2_ADDR";
    createL2AddrTaskInfo->ptePA = ptePtrAddr;
    return RT_ERROR_NONE;
}

void ToCommandBodyForCreateL2AddrTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    CreateL2AddrTaskInfo* createL2AddrTaskInfo = &(taskInfo->u.createL2AddrTaskInfo);
    Stream* const stream = taskInfo->stream;

    command->u.createL2Addr.l2BaseVaddrForsdma = RtPtrToValue<void*>(stream->Device_()->GetL2Buffer_());
    RT_LOG(RT_LOG_DEBUG, "l2BaseVaddrForsdma=%#" PRIx64, command->u.createL2Addr.l2BaseVaddrForsdma);
    command->u.createL2Addr.ptePA = createL2AddrTaskInfo->ptePA;
    RT_LOG(RT_LOG_DEBUG, "ptePA=%#" PRIx64, command->u.createL2Addr.ptePA);
    command->u.createL2Addr.pid = PidTidFetcher::GetCurrentPid();
    command->u.createL2Addr.virAddr = MAX_UINT32_NUM;
}
#endif

#if F_DESC("UpdateAddressTask")
rtError_t UpdateAddressTaskInit(TaskInfo* taskInfo, uint64_t devAddr, uint64_t len)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->typeName = "Update_Address";
    taskInfo->type = TS_TASK_TYPE_UPDATE_ADDRESS;
    taskInfo->u.updateAddrTask.devAddr = devAddr;
    taskInfo->u.updateAddrTask.len = len;
    return RT_ERROR_NONE;
}
#endif

} // namespace runtime
} // namespace cce
