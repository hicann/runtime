/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef RUNTIME_MEMORY_TASK_H
#define RUNTIME_MEMORY_TASK_H

#include "driver.hpp"
#include "stars.hpp"
#include "rt_inner_task.h"
#include <vector>
#include "task_info_struct.hpp"

namespace cce {
namespace runtime {

class Device;
enum class JettyType : uint8_t;
struct TaskSqeInfo;
struct TaskUpdateParams;
struct TaskUpdateItem;
struct MemcpyCaptureArgs;
struct MemcpyCaptureInfo;

rtError_t RegisterMemsetCaptureTask(TaskInfo& taskInfo, MemsetCaptureArgs* const captureArgs);

rtError_t CreateUpdateInfoForSplitTask(const MemcpyCaptureInfo* const captureInfo);
rtError_t RegisterMemcpyCaptureTask(TaskInfo* const taskInfo, MemcpyCaptureArgs* const captureArgs);
rtError_t CacheMemsetTaskParams(TaskInfo& taskInfo, const rtTaskParams& params);
rtError_t CacheMemcpyTaskParams(TaskInfo* const taskInfo, const rtTaskParams* const params);
rtError_t PrepareMemsetTaskUpdate(
    TaskInfo& taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes);
rtError_t PrepareMemcpyTaskUpdate(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes);

struct PreparedMemcpyWqe {
    AsyncWqeInputPara input;
    AsyncWqeOutputPara output;
    JettyType jettyType;
    // 2D 拷贝在预转换时确定传输类型，初始化任务时复用。
    uint32_t copyType;
    bool isD2dCross8P;
};

struct MemcpyBatchTaskParamsInput {
    void** dsts;
    const size_t* destMaxs;
    void** srcs;
    const size_t* sizes;
    size_t numBatches;
    const rtMemcpyBatchAttr* attrs;
    const size_t* attrsIndexes;
    size_t numAttrs;
};

constexpr uint32_t MEM_WAIT_WRITE_VALUE_ADDRESS_LEN = 64U;

static inline const char_t* AsyncCpyMethodToString(const uint8_t copyMethod)
{
    switch (static_cast<rtAsyncCpyMethod>(copyMethod)) {
        case rtAsyncCpyMethod::RT_ASYNC_CPY_2D:
            return "RT_ASYNC_CPY_2D(1)";
        case rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH:
            return "RT_ASYNC_CPY_BATCH(2)";
        default:
            return "NA";
    }
}

rtError_t ConvertCpyType(
    TaskInfo* const taskInfo, const uint32_t cpyType, const void* const srcAddr, void* const desAddr);
rtError_t MemcpyAsyncTaskCommonInit(TaskInfo* const taskInfo);
void MemsetAsyncTaskInit(
    TaskInfo* const taskInfo, void* const ptr, const uint64_t destMax, const uint32_t val, const uint64_t cnt,
    const uint32_t elementSize = 1U);
rtError_t MemcpyAsyncTaskInitV1(TaskInfo* const taskInfo, void* memcpyAddrInfo, const uint64_t cpySize);
rtError_t MemcpyAsyncTaskInitV2(
    TaskInfo* const taskInfo, void* const dst, const uint64_t dstPitch, const void* const srcAddr,
    const uint64_t srcPitch, const uint64_t width, const uint64_t height, const uint32_t kind, const uint64_t fixedSize,
    PreparedMemcpyWqe* const preparedWqe = nullptr);
rtError_t MemcpyAsyncTaskInitV3(
    TaskInfo* const taskInfo, uint32_t cpyType, const void* srcAddr, void* desAddr, const uint64_t cpySize,
    const rtTaskCfgInfo_t* cfgInfo, const rtD2DAddrCfgInfo_t* const addrCfg, const bool isGraphDynamicUpdate = false);
bool NeedUpdateMemcpyTaskInfoForSnapshot(const TaskInfo* const taskInfo);
rtError_t UpdateMemcpyTaskInfoForSnapshot(TaskInfo* const taskInfo);

rtError_t MemcpyAsyncBatchTaskInit(
    TaskInfo* const taskInfo, AsyncDmaBatchInfo& batchInfo, const MemcpyBatchTaskParamsInput* const params = nullptr,
    PreparedMemcpyWqe* const preparedWqe = nullptr);
void FillMemcpy2DWqeInput(
    void* const dst, const uint64_t dstPitch, const void* const src, const uint64_t srcPitch, const uint64_t width,
    const uint64_t height, const uint64_t fixedSize, AsyncWqeInputPara& input);
rtError_t FillMemcpyBatchWqeInput(AsyncDmaBatchInfo& batchInfo, AsyncWqeInputPara& input);
rtError_t MemcpyAsyncD2HTaskInit(
    TaskInfo* const taskInfo, const void* srcAddr, const uint64_t cpySize, uint32_t sqId, uint32_t pos);
rtError_t ConvertAsyncDma(TaskInfo* const taskInfo);
rtError_t ConvertAsyncDma2D(
    TaskInfo* const taskInfo2D, void* const dst, const uint64_t dstPitch, const void* const src,
    const uint64_t srcPitch, const uint64_t width, const uint64_t height, const uint64_t fixedSize);
rtError_t ConvertAsyncDmaBatch(TaskInfo* const taskInfo, AsyncDmaBatchInfo& batchInfo);
void ToCommandBodyForMemcpyAsyncTask(TaskInfo* const taskInfo, rtCommand_t* const command);
void SetStarsResultForMemcpyAsyncTask(TaskInfo* const taskInfo, const rtCqReport_t& logicCq);
void PrintErrorInfoForMemcpyAsyncTask(TaskInfo* const taskInfo, const uint32_t devId);
bool GetModuleIdByMemcpyAddr(Driver const* const driver, void* memcpyAddr, uint32_t* moduleId);
void PrintModuleIdProc(Driver const* const driver, char_t* const errStr, void* src, void* dst, int32_t& countNum);
void PrintAsyncPtrProc(Driver* const driver, char_t* const errStr, void* memcpyAddrInfo, int32_t& countNum);
void ReleaseCpyTmpMemFor3588(TaskInfo* const taskInfo);
rtError_t AllocCpyTmpMemFor3588(
    TaskInfo* const taskInfo, uint32_t& cpyType, const void*& src, void*& des, uint64_t size);
rtError_t SqeUpdateH2DTaskInit(
    TaskInfo* const taskInfo, void* srcAddr, void* dstAddr, const uint64_t cpySize, void* releaseArgHandle,
    void* const updateArgHandle);
/* D2H copy, src = sqeBaseAddr + sqeOffset, dst info = sqId + pos + sqeOffset, convert dst addr by ts-agent */
rtError_t UpdateD2HTaskInit(
    TaskInfo* const taskInfo, const void* sqeBaseAddr, const uint64_t cpySize, const uint32_t sqId, const uint32_t pos,
    const uint8_t sqeOffset);
/* snapshot scene update task */
rtError_t MemcpyAsyncTaskPrepare(TaskInfo* const updateTask, void** const hostAddr);
rtError_t UpdateTaskD2HSubmit(const TaskInfo* const updateTask, void* sqeAddr, Stream* const stm);
rtError_t UpdateTaskH2DSubmit(TaskInfo* const updateTask, Stream* const stm, void* sqeDeviceAddr);

rtError_t GetTimestampRegisterInfo(const Device* const device, TimestampRegisterInfo& registerInfo);
rtError_t WriteTimestampTaskInit(
    TaskInfo* const taskInfo, void* const memPtr, const uint32_t memSize, void* const counterPtr,
    const TimestampRegisterInfo& registerInfo);
void WriteTimestampTaskUnInit(TaskInfo* const taskInfo);

rtError_t MemWriteValueTaskInit(TaskInfo* taskInfo, const void* const devAddr, const uint64_t value);
void MemWriteTaskUnInit(TaskInfo* taskInfo);
bool IsSoftwareEventRecordTask(const TaskInfo* taskInfo);
bool IsTimeLineSoftwareEventRecordTask(const TaskInfo* taskInfo);
bool IsTimestampRequired(const Event* event, const Stream* stream);
void SetStarsResultForMemWriteValueTask(TaskInfo* taskInfo, const rtCqReport_t& logicCq);
void SetStarsResultForDavidMemWriteValueTask(TaskInfo* taskInfo, const rtCqReport_t& logicCq);
void DoCompleteSuccessForMemWriteValueTask(TaskInfo* taskInfo, uint32_t devId);
rtError_t GetWriteValueTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t UpdateWriteValueTaskParams(TaskInfo* const taskInfo, const TaskUpdateParams* const params);

rtError_t MemWaitValueTaskInit(
    TaskInfo* taskInfo, const void* const devAddr, const uint64_t value, const uint32_t flag);
rtError_t CaptureWaitExternalTaskInit(TaskInfo* taskInfo, Event* event, const void* const waitRefreshAddr);
void MemWaitTaskUnInit(TaskInfo* taskInfo);
rtError_t GetWaitValueTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t UpdateWaitValueTaskParams(TaskInfo* const taskInfo, const TaskUpdateParams* const params);
rtError_t GetMemcpyTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
void MemsetTaskUpdatePostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem);
void MemcpyTaskUpdatePostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem);
void ReleaseMemcpyUpdateDma(const TaskInfo* const taskInfo, DMA_ADDR* const dmaAddr);
rtError_t GetMemsetTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);

// common
rtError_t GetCaptureRecordTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t GetCaptureWaitTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t GetCaptureResetTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t GetCaptureExternalRecordTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t GetEventRecordLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t GetWriteValueTaskLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t GetWaitValueTaskLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t GetMemcpyTaskLastestParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
rtError_t CacheEventRecordTaskParams(TaskInfo* taskInfo, const rtTaskParams* params);
rtError_t CacheEventWaitTaskParams(TaskInfo& taskInfo, const rtTaskParams& params);
rtError_t GetEventWaitLastestParams(const TaskInfo& taskInfo, rtTaskParams& params);
rtError_t CacheWriteValueTaskParams(TaskInfo* taskInfo, rtTaskParams* params);
rtError_t CacheWaitValueTaskParams(TaskInfo* taskInfo, rtTaskParams* params);
void IpcEventDestroy(IpcEvent** eventPtr, int32_t freeId, bool isNeedDestroy);
void FillMemWaitFunctionCallSqe(TaskInfo* taskInfo, RtStarsFunctionCallSqe& sqe, const uint64_t funcCallSize);
rtError_t ConstructLastSqeForExternalWaitTask(
    TaskInfo* taskInfo, const RtStarsMemWaitValueInstrFcPara& fcPara, uint64_t& funcCallSize);

rtError_t CreateL2AddrTaskInit(TaskInfo* const taskInfo, const uint64_t ptePtrAddr);
void ToCommandBodyForCreateL2AddrTask(TaskInfo* const taskInfo, rtCommand_t* const command);
rtError_t UpdateAddressTaskInit(TaskInfo* taskInfo, uint64_t devAddr, uint64_t len);

uint32_t GetSqeNumForMemcopyAsync(
    const rtMemcpyKind_t kind, bool isModelByUb = false, uint32_t cpyType = UINT32_MAX, uint32_t cpyMethod = UINT32_MAX,
    const Stream* stm = nullptr);
rtError_t ConvertD2DCpyType(
    const Stream* const stm, uint32_t& cpyType, const void* const srcAddr, void* const desAddr,
    bool* const isD2dCross8P = nullptr);
rtError_t GetD2dCrossType(
    const Stream* const stm, const void* const srcAddr, const void* const desAddr, bool* const isD2dCross8P);
void RecycleTaskResourceForMemcpyAsyncTask(TaskInfo* const taskInfo);

bool IsPcieDma(const uint32_t copyTypeFlag);
bool IsDavidUbDma(const uint32_t copyTypeFlag);

uint8_t ReduceOpcodeHigh(TaskInfo* const taskInfo);
uint8_t ReduceOpcodeLow(TaskInfo* const taskInfo);
uint8_t GetOpcodeForReduce(TaskInfo* const taskInfo);

} // namespace runtime
} // namespace cce
#endif // RUNTIME_MEMORY_TASK_H
