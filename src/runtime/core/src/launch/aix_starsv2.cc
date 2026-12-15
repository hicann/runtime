/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "kernel.hpp"
#include "common/api_enum_log.hpp"
#include "runtime/base.h"
#include "aix_c.hpp"
#include "davinci_kernel_task.h"
#include "stream_c.hpp"
#include "task_david.hpp"
#include "context.hpp"
#include "error_message_manage.hpp"
#include "task_submit.hpp"
#include "stream.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "profiler_c.hpp"
#include "stars_david.hpp"
#include "memory_task.h"
#include "kernel_utils.hpp"
#include "enum_desc.hpp"

namespace cce {
namespace runtime {
TIMESTAMP_EXTERN(rtKernelLaunch_ArgLoad);
TIMESTAMP_EXTERN(rtKernelLaunchWithHandle_SubMit);
TIMESTAMP_EXTERN(rtLaunchKernel_SubMit);

rtError_t CheckAndGetTotalShareMemorySize(
    const Kernel* const kernel, const Stream* const stm, uint32_t dynamicShareMemSize, uint32_t& simtDcuSmSize)
{
    /*
        aic only - 1982:      校验dynamicSmSize必须是0, sqe中dcuSmSize=ubSize
        simd     - 1982&1952: 校验compilerAllocUbSize+dynamicSmSize<=ubSize, sqe中dcuSmSize=ubSize
        simt     - 1982&1952: 校验compilerAllocUbSize+dynamicSmSize+dcache(32K)<=ubSize,
       sqe中dcuSmSize=compilerAllocUbSize+dynamicSmSize
        ubSize由dev properties中simtUbSize配置, 默认形态为256K, arch9201形态为384K
    */
    const uint32_t kernelVfType = kernel->KernelVfType_();
    const bool canUseSimt = (kernelVfType != 0);
    const bool simtFlag = (kernelVfType == static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY)) ||
                          (kernelVfType == static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMD_SIMT_MIX_VF));
    const uint32_t simtUbSize = stm->Device_()->GetDevProperties().simtUbSize;
    const uint32_t ubSize = (simtUbSize != 0U) ? simtUbSize : RT_SIMT_UB_SIZE;
    uint32_t totalSmSize = kernel->ShareMemSize_() + dynamicShareMemSize;
    uint32_t maxSmSize = simtFlag ? (ubSize - RT_SIMT_DCACHE_MIN_SIZE) : ubSize;
    maxSmSize = canUseSimt ? maxSmSize : 0U;
    /* simt dcu_size should 128 Byte align */
    totalSmSize = simtFlag ? ((totalSmSize + RT_SIMT_SHARE_MEM_ALIGN_LEN - 1) / RT_SIMT_SHARE_MEM_ALIGN_LEN *
                              RT_SIMT_SHARE_MEM_ALIGN_LEN) :
                             totalSmSize;
    if (totalSmSize > maxSmSize) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1017, "Checking whether the size of the dynamic shared memory exceeds the limit",
            "dynamicShareMemSize",
            RtFmtMsg(
                "the sum (%u) of dynamic shared memory and kernel shared memory exceeds the maximum limit %u",
                totalSmSize, maxSmSize));
        RT_LOG(
            RT_LOG_ERROR, "kernelName=%s, kernelVfType=%u, dynamicShareMemSize=%u, shareMemSize=%u, maxSmSize=%u",
            kernel->Name_().c_str(), kernelVfType, dynamicShareMemSize, kernel->ShareMemSize_(), maxSmSize);
        return RT_ERROR_INVALID_VALUE;
    }

    simtDcuSmSize = simtFlag ? totalSmSize : ubSize;
    return RT_ERROR_NONE;
}

rtError_t CheckDynSizeValid(TaskInfo* const taskInfo, const Kernel* const kernel)
{
    if ((taskInfo == nullptr) || (kernel == nullptr)) {
        return RT_ERROR_NONE;
    }

    AicTaskInfo* aicTaskInfo = &(taskInfo->u.aicTaskInfo);
    return CheckAndGetTotalShareMemorySize(
        kernel, taskInfo->stream, aicTaskInfo->dynamicShareMemSize, aicTaskInfo->simtDcuSmSize);
}

static rtError_t SetArgsAix(
    const Stream* const stm, const rtArgsEx_t* const argsInfo, TaskInfo* const taskInfo,
    StarsArgLoaderResult* const result, const rtStreamLaunchKernelV2ExtendArgs_t* extendArgs)
{
    const rtError_t error = SetKernelLaunchParams(stm, argsInfo, *taskInfo, extendArgs);
    ERROR_RETURN(
        error, "Failed to cache kernel launch params, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    AicTaskInfo* aicTask = &(taskInfo->u.aicTaskInfo);
    aicTask->comm.argsSize = argsInfo->argsSize;
    aicTask->comm.args = result->kerArgs;
    // only for aclgraph
    aicTask->oldArgHandle = aicTask->comm.argHandle;
    if (result->handle != nullptr) {
        aicTask->comm.argHandle = result->handle;
        taskInfo->needPostProc = true;
    }
    taskInfo->stmArgPos = static_cast<DavidStream*>(taskInfo->stream)->GetArgPos();
    result->stmArgPos = UINT32_MAX;
    result->handle = nullptr;
    return RT_ERROR_NONE;
}

static void SetSimtTaskParams(AicTaskInfo* aicTask, const rtStreamLaunchKernelV2ExtendArgs_t* extendArgs)
{
    if ((extendArgs->simtArgsArray != nullptr) || (extendArgs->simtArgsHost != nullptr)) {
        aicTask->simtParamOffset = SIMT_IMPLICIT_PARAM_SIZE;
        if (extendArgs->simtArgsArray != nullptr) {
            aicTask->gridDim = extendArgs->simtArgsArray->gridDim;
            aicTask->blockDim = extendArgs->simtArgsArray->blockDim;
        } else {
            aicTask->gridDim = extendArgs->simtArgsHost->gridDim;
            aicTask->blockDim = extendArgs->simtArgsHost->blockDim;
        }
    }
}

rtError_t StreamLaunchArgsArray(
    Kernel* kernel, const uint32_t coreDim, Stream* stm, ArgsArrayInfo* argsArrayInfo, TaskCfg& taskCfg)
{
    rtArgsEx_t nonCpuArgsInfo = {};
    nonCpuArgsInfo.argsSize = static_cast<uint32_t>(kernel->GetParamTotalSize());
    rtStreamLaunchKernelV2ExtendArgs_t launchKernelExtendArgs = {};
    launchKernelExtendArgs.argsInfo = &nonCpuArgsInfo;
    launchKernelExtendArgs.taskCfg = &taskCfg;
    launchKernelExtendArgs.argsArrayInfo = argsArrayInfo;
    launchKernelExtendArgs.argsType = RT_ARGS_ARRAY;
    return StreamLaunchKernelV2(kernel, coreDim, stm, &launchKernelExtendArgs);
}

rtError_t StreamLaunchSimtArgsArray(
    Kernel* kernel, const uint32_t coreDim, Stream* stm, SimtArgsArray* simtArgsArray, TaskCfg& taskCfg)
{
    RT_LOG(
        RT_LOG_INFO, "stream_id=%d, coreDim=%u, gridDim=[%u,%u,%u], blockDim=[%u,%u,%u], dynUbufSize=%zu.", stm->Id_(),
        coreDim, simtArgsArray->gridDim.x, simtArgsArray->gridDim.y, simtArgsArray->gridDim.z,
        simtArgsArray->blockDim.x, simtArgsArray->blockDim.y, simtArgsArray->blockDim.z, simtArgsArray->dynUbufSize);
    taskCfg.base.localMemorySize = static_cast<uint32_t>(simtArgsArray->dynUbufSize);
    rtArgsEx_t nonCpuArgsInfo = {};
    // argsSize都共用nonCpuArgsInfo.argsSize,
    nonCpuArgsInfo.argsSize = static_cast<uint32_t>(kernel->GetParamTotalSize()) + SIMT_IMPLICIT_PARAM_SIZE;
    rtStreamLaunchKernelV2ExtendArgs_t launchKernelExtendArgs = {};
    launchKernelExtendArgs.argsInfo = &nonCpuArgsInfo;
    launchKernelExtendArgs.taskCfg = &taskCfg;
    launchKernelExtendArgs.simtArgsArray = simtArgsArray;
    launchKernelExtendArgs.argsType = RT_SIMT_ARGS_ARRAY;
    return StreamLaunchKernelV2(kernel, coreDim, stm, &launchKernelExtendArgs);
}

rtError_t StreamLaunchSimtArgsHost(
    Kernel* kernel, const uint32_t coreDim, Stream* stm, SimtArgsHost* simtArgsHost, TaskCfg& taskCfg)
{
    RT_LOG(
        RT_LOG_INFO, "stream_id=%d, coreDim=%u, gridDim=[%u,%u,%u], blockDim=[%u,%u,%u], dynUbufSize=%zu, argsSize=%u.",
        stm->Id_(), coreDim, simtArgsHost->gridDim.x, simtArgsHost->gridDim.y, simtArgsHost->gridDim.z,
        simtArgsHost->blockDim.x, simtArgsHost->blockDim.y, simtArgsHost->blockDim.z, simtArgsHost->dynUbufSize,
        simtArgsHost->argsSize);
    taskCfg.base.localMemorySize = static_cast<uint32_t>(simtArgsHost->dynUbufSize);
    const uint32_t combinedSize =
        simtArgsHost->argsSize + SIMT_IMPLICIT_PARAM_SIZE; // argsSize都共用 nonCpuArgsInfo.argsSize,
    rtArgsEx_t nonCpuArgsInfo = {};
    nonCpuArgsInfo.argsSize = combinedSize;
    rtStreamLaunchKernelV2ExtendArgs_t launchKernelExtendArgs = {};
    launchKernelExtendArgs.argsInfo = &nonCpuArgsInfo;
    launchKernelExtendArgs.taskCfg = &taskCfg;
    launchKernelExtendArgs.simtArgsHost = simtArgsHost;
    launchKernelExtendArgs.argsType = RT_SIMT_ARGS_HOST;
    return StreamLaunchKernelV2(kernel, coreDim, stm, &launchKernelExtendArgs);
}

static rtError_t UpdateDavidKernelPrepare(
    TaskInfo* const updateTask, void** const hostAddr, const uint64_t allocSize,
    std::shared_ptr<void>* const normalSqes)
{
    Stream* const dstStream = updateTask->stream;
    const uint32_t devId = static_cast<uint32_t>(dstStream->Device_()->Id_());
    Driver* const driver = dstStream->Device_()->Driver_();
    TaskSqeBuffer sqeBuffer = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    COND_RETURN_WARN(
        (normalSqes != nullptr) && ((updateTask->sqeNum == 0U) || (updateTask->sqeNum > SQE_NUM_PER_TASK_MAX)),
        RT_ERROR_INVALID_VALUE, "Invalid snapshot task SQE count, task_id=%hu, sqe_num=%u, valid range: [1, %u].",
        updateTask->id, updateTask->sqeNum, SQE_NUM_PER_TASK_MAX);
    /* alloc host memory */
    rtError_t error = driver->HostMemAlloc(hostAddr, allocSize, devId);
    ERROR_RETURN_MSG_INNER(error, "Failed to allocate host memory, retCode=%#x.", static_cast<uint32_t>(error));
    ScopeGuard hostGuard([driver, hostAddr]() {
        (void)driver->HostMemFree(*hostAddr);
        *hostAddr = nullptr;
    });

    /* construct new sqe */
    RT_LOG(
        RT_LOG_INFO, "update normal kernel, device_id=%u, stream_id=%d, task_id=%hu", devId, dstStream->Id_(),
        updateTask->id);

    /* 同时适用于AIC、AIV、MIX(AIC + AIV) kernel */
    sqeInfo.sqBaseAddr = 0ULL;
    if ((normalSqes != nullptr) && (updateTask->u.memcpyAsyncTaskInfo.size == 0U)) {
        error = ConstructTaskDisabledSqes(updateTask, sqeBuffer.data);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    } else {
        ToConstructSqe(updateTask, static_cast<void*>(sqeBuffer.data), sqeInfo);
    }
    if (normalSqes != nullptr) {
        error = AllocateTaskSqeBuffer(updateTask, *normalSqes);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        const errno_t ret = memcpy_s(normalSqes->get(), allocSize, sqeBuffer.data, allocSize);
        COND_RETURN_ERROR_MSG_INNER(
            ret != EOK, RT_ERROR_SEC_HANDLE, "Failed to cache snapshot SQEs, task_id=%hu, retCode=%d.", updateTask->id,
            ret);
        const MemcpyCaptureInfo* const captureInfo = updateTask->u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
        const TaskInfo* const owner =
            (captureInfo != nullptr) && !captureInfo->splitTasks.empty() ? captureInfo->splitTasks.front() : updateTask;
        NULL_PTR_RETURN(owner, RT_ERROR_INVALID_VALUE);
        if (!owner->isEnabled && (updateTask->u.memcpyAsyncTaskInfo.size != 0U)) {
            error = ConstructTaskDisabledSqes(updateTask, sqeBuffer.data);
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        }
    }
    SetExpectedTaskReportNum(updateTask, updateTask->sqeNum);
    error = driver->MemCopySync(*hostAddr, allocSize, sqeBuffer.data, allocSize, RT_MEMCPY_HOST_TO_HOST);
    ERROR_RETURN(error, "Failed to copy memory synchronously, retCode=%#x.", static_cast<uint32_t>(error));

    if (dstStream->IsSoftwareSqEnable()) {
        CaptureModel* captureModel = dynamic_cast<CaptureModel*>(dstStream->Model_());
        if ((captureModel != nullptr)) {
            uint8_t* hostSqeAddr = dstStream->GetHostSqeAddrByPos(updateTask->pos);
            COND_RETURN_ERROR(
                (hostSqeAddr == nullptr), RT_ERROR_INVALID_VALUE,
                "Failed to get host sqe addr, stream_id=%d, task_pos=%u.", dstStream->Id_(), updateTask->pos);

            error = memcpy_s(RtPtrToPtr<void*>(hostSqeAddr), allocSize, *hostAddr, allocSize);
            COND_RETURN_ERROR_MSG_INNER(
                error != EOK, RT_ERROR_SEC_HANDLE, "Failed to call memcpy_s, size=%" PRIu64 ", retCode=%#x.", allocSize,
                static_cast<uint32_t>(error));
        }
    }

    hostGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t UpdateDavidKernelTaskSubmit(
    TaskInfo* const updateTask, Stream* const stm, uint32_t sqeLen, std::shared_ptr<void>* const normalSqes)
{
    void* srcHostAddr = nullptr;
    const uint64_t allocSize = GetTaskSqeBytes(sqeLen);
    std::shared_ptr<void> normalBuffer;

    // 将updateTask转成sqe，并拷贝放到host svm内存中
    rtError_t error =
        UpdateDavidKernelPrepare(updateTask, &srcHostAddr, allocSize, normalSqes == nullptr ? nullptr : &normalBuffer);
    ERROR_RETURN(
        error, "Failed to prepare kernel update, device_id=%u, stream_id=%d, allocSize=%llu, retCode=%#x.",
        stm->Device_()->Id_(), stm->Id_(), static_cast<uint64_t>(allocSize), static_cast<uint32_t>(error));

    TaskInfo* rtMemcpyAsyncTask = nullptr;
    uint32_t pos = 0xFFFFU;
    std::function<void()> const errRecycle = [&rtMemcpyAsyncTask, &stm, &pos]() {
        TaskUnInitProc(rtMemcpyAsyncTask);
        TaskRollBack(stm, pos);
    };

    // 申请memcpyAsync task
    const uint32_t sqeNum = GetSqeNumForMemcopyAsync(RT_MEMCPY_HOST_TO_DEVICE);
    rtMemcpyAsyncTask =
        stm->AllocTask(nullptr, TS_TASK_TYPE_MEMCPY, error, sqeNum, UpdateTaskFlag::NOT_SUPPORT_AND_SKIP);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        rtMemcpyAsyncTask == nullptr, error, (void)stm->Device_()->Driver_()->HostMemFree(srcHostAddr);
        , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    pos = rtMemcpyAsyncTask->id;

    ScopeGuard tskErrRecycle(errRecycle);
    // 赋值memcpyAsync task
    // 初始化memcpyAsyncTask
    (void)MemcpyAsyncTaskCommonInit(rtMemcpyAsyncTask);
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(rtMemcpyAsyncTask->u.memcpyAsyncTaskInfo);
    memcpyAsyncTaskInfo->copyType = static_cast<uint32_t>(RT_MEMCPY_DIR_H2D);
    memcpyAsyncTaskInfo->copyKind = static_cast<uint32_t>(RT_MEMCPY_HOST_TO_DEVICE);
    memcpyAsyncTaskInfo->size = allocSize;
    memcpyAsyncTaskInfo->src = srcHostAddr;
    memcpyAsyncTaskInfo->isSqeUpdateH2D = true;
    memcpyAsyncTaskInfo->dmaKernelConvertFlag = true;
    error = ConvertAsyncDmaForTaskUpdate(rtMemcpyAsyncTask, updateTask);
    ERROR_RETURN_MSG_INNER(error, "Failed to convert async DMA, retCode=%#x.", static_cast<uint32_t>(error));

    rtMemcpyAsyncTask->needPostProc = true;
    if (updateTask->type == TS_TASK_TYPE_FUSION_KERNEL) {
        memcpyAsyncTaskInfo->releaseArgHandle = updateTask->u.fusionKernelTask.oldArgHandle;
        updateTask->u.fusionKernelTask.oldArgHandle = nullptr;
    } else {
        memcpyAsyncTaskInfo->releaseArgHandle = updateTask->u.aicTaskInfo.oldArgHandle;
        updateTask->u.aicTaskInfo.oldArgHandle = nullptr;
    }
    error = DavidSendTask(rtMemcpyAsyncTask, stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit task, stream_id=%d, pos=%u, retCode=%#x.", stm->Id_(), pos,
        static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    if (normalSqes != nullptr) {
        *normalSqes = std::move(normalBuffer);
    }

    return RT_ERROR_NONE;
}

static rtError_t CheckUpdateDavidTaskInfo(
    const TaskInfo* const updateTask, const Kernel* const kernel, const Stream* const stm)
{
    if (updateTask->stream->Model_() == nullptr) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "The update task must be a sinked task, stream_id=%d, task_id=%hu.",
            updateTask->stream->Id_(), updateTask->id);
        return RT_ERROR_MODEL_NULL;
    }

    if (stm->Model_() != nullptr) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR,
            "The update stream must be a single operator stream, "
            "stream_id=%d, task_id=%hu.",
            updateTask->stream->Id_(), updateTask->id);
        return RT_ERROR_STREAM_MODEL;
    }

    COND_RETURN_AND_MSG_OUTER(
        updateTask->u.aicTaskInfo.kernel->GetMixType() != kernel->GetMixType(), RT_ERROR_KERNEL_TYPE, ErrorCode::EE1012,
        "Updating the captured kernel task", KernelMixTypeToString(kernel->GetMixType()), "MixType of kernel",
        RtFmtMsg(
            "MixType of the new kernel must be equal to MixType %s of the kernel in the original task. task_id=%hu, "
            "stream_id=%d",
            KernelMixTypeToString(updateTask->u.aicTaskInfo.kernel->GetMixType()).c_str(), updateTask->id,
            updateTask->stream->Id_()));
    COND_RETURN_AND_MSG_OUTER(
        updateTask->u.aicTaskInfo.kernel->GetFuncType() != kernel->GetFuncType(), RT_ERROR_KERNEL_TYPE,
        ErrorCode::EE1012, "Updating the captured kernel task", KernelFuncTypeToString(kernel->GetFuncType()),
        "FuncType of kernel",
        RtFmtMsg(
            "FuncType of the new kernel must be equal to FuncType %s of the kernel in the original task. task_id=%hu, "
            "stream_id=%d",
            KernelFuncTypeToString(updateTask->u.aicTaskInfo.kernel->GetFuncType()).c_str(), updateTask->id,
            updateTask->stream->Id_()));
    COND_RETURN_AND_MSG_OUTER(
        updateTask->u.aicTaskInfo.kernel->GetKernelAttrType() != kernel->GetKernelAttrType(), RT_ERROR_KERNEL_TYPE,
        ErrorCode::EE1012, "Updating the captured kernel task", KernelAttrTypeToString(kernel->GetKernelAttrType()),
        "KernelAttrType of kernel",
        RtFmtMsg(
            "KernelAttrType of the new kernel must be equal to KernelAttrType %s of the kernel in the original task. "
            "task_id=%hu, stream_id=%d",
            KernelAttrTypeToString(updateTask->u.aicTaskInfo.kernel->GetKernelAttrType()).c_str(), updateTask->id,
            updateTask->stream->Id_()));

    return RT_ERROR_NONE;
}

rtError_t StreamLaunchKernelV1(
    const void* const stubFunc, const uint32_t coreDim, const rtArgsEx_t* argsInfo, Stream* stm,
    const TaskCfg* const taskCfg, const bool isLaunchVec)
{
    UNUSED(isLaunchVec);

    rtKernelAttrType kernelAttrType = RT_KERNEL_ATTR_TYPE_AICORE;
    StarsArgLoaderResult result = {nullptr, nullptr, nullptr, UINT32_MAX, nullptr, nullptr};
    uint64_t addr1 = 0ULL;
    uint64_t addr2 = 0ULL;
    uint8_t mixType = NO_MIX;
    Program* prog = nullptr;
    Module* launchMdl = nullptr;
    Kernel* registeredKernel = nullptr;
    Runtime* const rt = Runtime::Instance();
    TaskInfo* kernelTask = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check task send status, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    DeviceSchedGate* gate = stm->Device_()->GetSchedGate();
    if (gate != nullptr) {
        error = gate->TryInsertGateWait(stm, TS_TASK_TYPE_KERNEL_AICORE);
        ERROR_RETURN(
            error, "Failed to prepare the scheduling gate wait for stream (stream_id=%d), retCode=%#x.", stm->Id_(),
            static_cast<uint32_t>(error));
    }
    error = StreamLaunchKernelPrepare(
        stm, registeredKernel, prog, kernelAttrType, launchMdl, stubFunc, addr1, addr2, nullptr, 0);
    COND_RETURN_ERROR_MSG_INNER(
        (error == RT_ERROR_KERNEL_NULL) || (error == RT_ERROR_PROGRAM_NULL), error, "Failed to prepare kernel launch.");
    ERROR_PROC_RETURN_MSG_INNER(error, rt->PutProgram(prog);, "Failed to prepare kernel launch.");
    mixType = registeredKernel->GetMixType();
    error = CheckMixKernelValid(mixType, addr2);
    ERROR_PROC_RETURN_MSG_INNER(error, rt->PutProgram(prog);
                                , "Failed to check mix kernel, stream_id=%d, kernelAttrType=%s, retCode=%#x.",
                                stm->Id_(), KernelAttrTypeToString(kernelAttrType).c_str(),
                                static_cast<uint32_t>(error));

    DavidStream* davidStm = static_cast<DavidStream*>(stm);
    bool useArgPool = UseArgsPool(davidStm, argsInfo, stm->IsTaskGroupUpdate());
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    std::function<void()> const errRecycle = [&result, &kernelTask, &prog, &stm, &pos, &dstStm]() {
        StreamLaunchKernelRecycle(result, kernelTask, prog, stm);
        TaskRollBack(dstStm, pos);
        stm->StreamUnLock();
    };

    stm->StreamLock();
    kernelTask = stm->AllocTask(nullptr, TS_TASK_TYPE_KERNEL_AICORE, error, 1U, UpdateTaskFlag::SUPPORT);
    ScopeGuard tskErrRecycle(errRecycle);
    COND_RETURN_ERROR(
        (kernelTask == nullptr) && (error == RT_ERROR_STREAM_TASKGRP_UPDATE), error,
        "Failed to allocate task during task group update, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    COND_RETURN_ERROR_MSG_INNER(
        kernelTask == nullptr, error, "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));

    if (kernelTask->isUpdateSinkSqe == 1U) { // 此处失败，仅本次任务不更新，但继续保留老任务
        error = CheckUpdateDavidTaskInfo(kernelTask, registeredKernel, stm);
        ERROR_RETURN(
            error, "Failed to check update task info, stream_id=%d, kernelAttrType=%s, retCode=%#x.", stm->Id_(),
            KernelAttrTypeToString(kernelAttrType).c_str(), static_cast<uint32_t>(error));
    } else {
        pos = kernelTask->id;
        dstStm = kernelTask->stream;
    }

    uint16_t launchBlockDim = static_cast<uint16_t>(coreDim);
    if ((registeredKernel != nullptr) && (registeredKernel->GetCompatMode() == 1U)) {
        error = GetLaunchBlockDim(coreDim, launchBlockDim);
        ERROR_RETURN_MSG_INNER(error, "Failed to calculate launch blockDim, blockDim=%u.", coreDim);
    }
    AicTaskInit(kernelTask, registeredKernel, kernelAttrType, launchBlockDim, taskCfg, false);
    // for simt
    error = CheckDynSizeValid(kernelTask, registeredKernel);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to check SIMT shared memory size, stream_id=%d, retCode=%#x.",
        stm->Id_(), static_cast<uint32_t>(error));
    error = static_cast<DavidStream*>(dstStm)->LoadArgsInfo(argsInfo, useArgPool, &result);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to load args, stream_id=%d, useArgPool=%u, retCode=%#x.", stm->Id_(), useArgPool,
        static_cast<uint32_t>(error));
    AicTaskInfo* aicTask = &(kernelTask->u.aicTaskInfo);
    // SetArgsAix -> SetKernelLaunchParams reads aicTaskInfo.kernel in capture mode, so it must be assigned first
    aicTask->kernel = const_cast<Kernel*>(registeredKernel);
    error = SetArgsAix(stm, argsInfo, kernelTask, &result, nullptr);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to set launch args, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    aicTask->funcAddr = addr1;
    aicTask->funcAddr1 = addr2;
    aicTask->progHandle = prog;
    RT_LOG(
        RT_LOG_INFO,
        // clang-format off
        "stream_id=%d, kernel_name=%s, kernelAttrType=%s, funcType=" RT_ENUM_LOG_FORMAT("%u") ", "
        "arg_size=%u, taskRation=%u, mixType=" RT_ENUM_LOG_FORMAT("%u") ", "
        "kernelVfType=%u, dynamicSmSize=%u, addr1=0x%llx, addr2=0x%llx, "
        "kernelFlag=0x%x, qos=%u, partId=%u, schemMode=" RT_ENUM_LOG_FORMAT("%u") ", "
        "infoAddr=%p, atomicIndex=%u.",
        // clang-format on
        stm->Id_(), registeredKernel->Name_().c_str(), KernelAttrTypeToString(kernelAttrType).c_str(),
        RT_ENUM_LOG_VALUE(registeredKernel->GetFuncType(), KernelFunctionTypeToString(registeredKernel->GetFuncType())),
        argsInfo->argsSize, registeredKernel->GetTaskRation(),
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(mixType), RtMixTypeToString(static_cast<RtMixType>(mixType))),
        registeredKernel->KernelVfType_(), aicTask->dynamicShareMemSize, addr1, addr2, aicTask->comm.kernelFlag,
        aicTask->qos, aicTask->partId,
        RT_ENUM_LOG_VALUE(aicTask->schemMode, RtSchemModeTypeToString(aicTask->schemMode)),
        aicTask->inputArgsSize.infoAddr, aicTask->inputArgsSize.atomicIndex);

    if (kernelTask->isUpdateSinkSqe == 1U) {
        error = UpdateDavidKernelTaskSubmit(kernelTask, stm);
        if ((error != RT_ERROR_NONE) && (kernelTask->u.aicTaskInfo.oldArgHandle != nullptr)) {
            if (davidStm->ArgManagePtr() != nullptr) {
                davidStm->ArgManagePtr()->RecycleDevLoader(kernelTask->u.aicTaskInfo.oldArgHandle);
            }
        }
        kernelTask->u.aicTaskInfo.oldArgHandle = nullptr;
        kernelTask->isUpdateSinkSqe = 0U;
    } else {
        error = DavidSendTask(kernelTask, dstStm);
    }
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), kernelTask->taskSn);
    rt->PutProgram(prog);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit kernel launch task, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t StreamLaunchKernelWithHandle(
    void* const progHandle, const uint64_t tilingKey, const uint32_t coreDim, const rtArgsEx_t* argsInfo, Stream* stm,
    const TaskCfg* const taskCfg, const bool isLaunchVec)
{
    UNUSED(isLaunchVec);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        progHandle, RT_ERROR_PROGRAM_NULL, "Delivering a kernel task based on BinHandle");

    rtKernelAttrType kernelAttrType = RT_KERNEL_ATTR_TYPE_AICORE;
    StarsArgLoaderResult result = {nullptr, nullptr, nullptr, UINT32_MAX, nullptr, nullptr};
    uint8_t mixType = static_cast<uint8_t>(NO_MIX);
    uint64_t addr1 = 0ULL;
    uint64_t addr2 = 0ULL;
    Program* prog = nullptr;
    Module* launchMdl = nullptr;
    uint32_t taskRation = 0U;
    uint32_t funcType = 0U;
    std::string name = "";
    uint32_t kernelVfType = 0U;
    Kernel* registeredKernel = nullptr;
    Runtime* const rt = Runtime::Instance();
    TaskInfo* kernelTask = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check task send status, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    DeviceSchedGate* gate = stm->Device_()->GetSchedGate();
    if (gate != nullptr) {
        error = gate->TryInsertGateWait(stm, TS_TASK_TYPE_KERNEL_AICORE);
        ERROR_RETURN(
            error, "Failed to prepare the scheduling gate wait for stream (stream_id=%d), retCode=%#x.", stm->Id_(),
            static_cast<uint32_t>(error));
    }
    error = StreamLaunchKernelPrepare(
        stm, registeredKernel, prog, kernelAttrType, launchMdl, nullptr, addr1, addr2, progHandle, tilingKey);
    COND_RETURN_ERROR_MSG_INNER(
        (error == RT_ERROR_KERNEL_NULL) || (error == RT_ERROR_PROGRAM_NULL), error, "Failed to prepare kernel launch.");
    ERROR_PROC_RETURN_MSG_INNER(error, rt->PutProgram(prog);, "Failed to prepare kernel launch.");
    if (tilingKey != DEFAULT_TILING_KEY) {
        mixType = registeredKernel->GetMixType();
        taskRation = registeredKernel->GetTaskRation();
        funcType = registeredKernel->GetFuncType();
        name = registeredKernel->Name_();
        kernelVfType = registeredKernel->KernelVfType_();
    }
    error = CheckMixKernelValid(mixType, addr2);
    ERROR_PROC_RETURN_MSG_INNER(error, rt->PutProgram(prog);
                                , "Failed to check mix kernel, stream_id=%d, kernelAttrType=%s, retCode=%#x.",
                                stm->Id_(), KernelAttrTypeToString(kernelAttrType).c_str(),
                                static_cast<uint32_t>(error));
    DavidStream* davidStm = static_cast<DavidStream*>(stm);
    const bool useArgPool = UseArgsPool(davidStm, argsInfo, stm->IsTaskGroupUpdate());
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    std::function<void()> const errRecycle = [&result, &kernelTask, &prog, &stm, &pos, &dstStm]() {
        StreamLaunchKernelRecycle(result, kernelTask, prog, stm);
        TaskRollBack(dstStm, pos);
        stm->StreamUnLock();
    };
    stm->StreamLock();
    kernelTask = stm->AllocTask(nullptr, TS_TASK_TYPE_KERNEL_AICORE, error, 1U, UpdateTaskFlag::SUPPORT);
    ScopeGuard tskErrRecycle(errRecycle);
    COND_RETURN_ERROR(
        (kernelTask == nullptr) && (error == RT_ERROR_STREAM_TASKGRP_UPDATE), error,
        "Failed to allocate task during task group update, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    COND_RETURN_ERROR_MSG_INNER(
        kernelTask == nullptr, error, "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));

    if (kernelTask->isUpdateSinkSqe == 1U) {
        error = CheckUpdateDavidTaskInfo(kernelTask, registeredKernel, stm);
        ERROR_RETURN(
            error, "Failed to check update task info, stream_id=%d, retCode=%#x.", stm->Id_(),
            static_cast<uint32_t>(error));
    } else {
        pos = kernelTask->id;
        dstStm = kernelTask->stream;
    }

    uint16_t launchBlockDim = static_cast<uint16_t>(coreDim);
    if ((registeredKernel != nullptr) && (registeredKernel->GetCompatMode() == 1U)) {
        error = GetLaunchBlockDim(coreDim, launchBlockDim);
        ERROR_RETURN_MSG_INNER(error, "Failed to calculate launch blockDim, blockDim=%u.", coreDim);
    }
    AicTaskInit(kernelTask, registeredKernel, kernelAttrType, launchBlockDim, taskCfg, false);
    error = CheckDynSizeValid(kernelTask, registeredKernel);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to check SIMT shared memory size, stream_id=%d, retCode=%#x.",
        stm->Id_(), static_cast<uint32_t>(error));
    error = static_cast<DavidStream*>(dstStm)->LoadArgsInfo(argsInfo, useArgPool, &result);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to load args, stream_id=%d, useArgPool=%u, retCode=%#x.", stm->Id_(), useArgPool,
        static_cast<uint32_t>(error));
    AicTaskInfo* aicTask = &(kernelTask->u.aicTaskInfo);
    aicTask->kernel = const_cast<Kernel*>(registeredKernel);
    aicTask->progHandle = (prog != nullptr) ? prog : RtPtrToPtr<Program*>(progHandle);
    aicTask->tilingKey = tilingKey;
    error = SetArgsAix(stm, argsInfo, kernelTask, &result, nullptr);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to set launch args, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    aicTask->funcAddr = addr1;
    aicTask->funcAddr1 = addr2;
    RT_LOG(
        RT_LOG_INFO,
        // clang-format off
        "stream_id=%d, kernel_name=%s, kernelAttrType=%s, funcType=" RT_ENUM_LOG_FORMAT("%u") ", "
        "arg_size=%u, mixType=" RT_ENUM_LOG_FORMAT("%u") ", taskRation=%u, "
        "kernelVfType=%u, dynamicSmSize=%u, addr1=0x%llx, addr2=0x%llx, "
        "kernelFlag=0x%x, qos=%u, partId=%u, schemMode=" RT_ENUM_LOG_FORMAT("%u") ", "
        "infoAddr=%p, atomicIndex=%u.",
        // clang-format on
        stm->Id_(), name.c_str(), KernelAttrTypeToString(kernelAttrType).c_str(),
        RT_ENUM_LOG_VALUE(funcType, KernelFunctionTypeToString(funcType)), argsInfo->argsSize,
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(mixType), RtMixTypeToString(static_cast<RtMixType>(mixType))),
        taskRation, kernelVfType, aicTask->dynamicShareMemSize, addr1, addr2, aicTask->comm.kernelFlag, aicTask->qos,
        aicTask->partId, RT_ENUM_LOG_VALUE(aicTask->schemMode, RtSchemModeTypeToString(aicTask->schemMode)),
        aicTask->inputArgsSize.infoAddr, aicTask->inputArgsSize.atomicIndex);
    if (kernelTask->isUpdateSinkSqe == 1U) {
        error = UpdateDavidKernelTaskSubmit(kernelTask, stm);
        if ((error != RT_ERROR_NONE) && (kernelTask->u.aicTaskInfo.oldArgHandle != nullptr)) {
            if (davidStm->ArgManagePtr() != nullptr) {
                davidStm->ArgManagePtr()->RecycleDevLoader(kernelTask->u.aicTaskInfo.oldArgHandle);
            }
        }
        kernelTask->u.aicTaskInfo.oldArgHandle = nullptr;
    } else {
        error = DavidSendTask(kernelTask, dstStm);
    }
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), kernelTask->taskSn);
    rt->PutProgram(prog);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit kernel launch task, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

static rtError_t LoadArgsForStreamLaunchV2(
    const rtStreamLaunchKernelV2ExtendArgs_t* extendAgrs, const Kernel* kernel, Stream* dstStm,
    const rtArgsEx_t* argsInfo, bool useArgPool, StarsArgLoaderResult& result)
{
    rtError_t error = RT_ERROR_NONE;
    if (extendAgrs->simtArgsArray != nullptr) {
        error = static_cast<DavidStream*>(dstStm)->LoadSimtArgsFromArray(
            useArgPool, kernel, extendAgrs->simtArgsArray, &result);
    } else if (extendAgrs->simtArgsHost != nullptr) {
        error = static_cast<DavidStream*>(dstStm)->LoadSimtHostArgs(useArgPool, extendAgrs->simtArgsHost, &result);
    } else if (extendAgrs->argsType == RT_ARGS_ARRAY) {
        error = static_cast<DavidStream*>(dstStm)->LoadArgsFromArray(
            useArgPool, kernel, extendAgrs->argsArrayInfo->argsArray, &result);
    } else {
        error = static_cast<DavidStream*>(dstStm)->LoadArgsInfo(argsInfo, useArgPool, &result);
    }
    return error;
}

rtError_t StreamLaunchKernelV2(
    Kernel* kernel, const uint32_t coreDim, Stream* stm, const rtStreamLaunchKernelV2ExtendArgs_t* extendAgrs,
    const bool isLaunchVec)
{
    UNUSED(isLaunchVec);

    Program* const prog = kernel->Program_();
    NULL_PTR_RETURN_MSG(prog, RT_ERROR_PROGRAM_NULL);

    uint64_t kernelPc1 = 0ULL;
    uint64_t kernelPc2 = 0ULL;
    const uint8_t mixType = kernel->GetMixType();
    const rtKernelAttrType kernelAttrType = kernel->GetKernelAttrType();
    StarsArgLoaderResult result = {nullptr, nullptr, nullptr, UINT32_MAX, nullptr, nullptr};
    TaskInfo* kernelTask = nullptr;

    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        extendAgrs, RT_ERROR_INVALID_VALUE, "Starting the compute task of the corresponding operator");
    const rtArgsEx_t* argsInfo = extendAgrs->argsInfo;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        argsInfo, RT_ERROR_INVALID_VALUE, "Starting the compute task of the corresponding operator");

    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check task send status, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    DeviceSchedGate* gate = stm->Device_()->GetSchedGate();
    if (gate != nullptr) {
        error = gate->TryInsertGateWait(stm, TS_TASK_TYPE_KERNEL_AICORE);
        ERROR_RETURN(
            error, "Failed to prepare the scheduling gate wait for stream (stream_id=%d), retCode=%#x.", stm->Id_(),
            static_cast<uint32_t>(error));
    }

    error = kernel->GetFunctionDevAddr(kernelPc1, kernelPc2);
    ERROR_RETURN_MSG_INNER(error, "Failed to get kernel function address.");

    error = CheckMixKernelValid(mixType, kernelPc2);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check mix kernel, stream_id=%d, kernelAttrType=%s, retCode=%#x.", stm->Id_(),
        KernelAttrTypeToString(kernelAttrType).c_str(), static_cast<uint32_t>(error));
    DavidStream* davidStm = static_cast<DavidStream*>(stm);
    bool useArgPool = UseArgsPool(davidStm, argsInfo, stm->IsTaskGroupUpdate());

    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    std::function<void()> const errRecycle = [&result, &kernelTask, &stm, &pos, &dstStm]() {
        StreamLaunchKernelRecycle(result, kernelTask, nullptr, stm);
        TaskRollBack(dstStm, pos);
        stm->StreamUnLock();
    };
    stm->StreamLock();
    kernelTask = stm->AllocTask(nullptr, TS_TASK_TYPE_KERNEL_AICORE, error, 1U, UpdateTaskFlag::SUPPORT);
    ScopeGuard tskErrRecycle(errRecycle);
    COND_RETURN_ERROR(
        (kernelTask == nullptr) && (error == RT_ERROR_STREAM_TASKGRP_UPDATE), error,
        "Failed to allocate task during task group update, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    COND_RETURN_ERROR_MSG_INNER(
        kernelTask == nullptr, error, "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    if (kernelTask->isUpdateSinkSqe == 1U) {
        error = CheckUpdateDavidTaskInfo(kernelTask, kernel, stm);
        ERROR_RETURN(
            error, "Failed to check update task info, stream_id=%d, kernelAttrType=%s, retCode=%#x.", stm->Id_(),
            KernelAttrTypeToString(kernelAttrType).c_str(), static_cast<uint32_t>(error));
    } else {
        pos = kernelTask->id;
        dstStm = kernelTask->stream;
    }
    uint16_t launchBlockDim = static_cast<uint16_t>(coreDim);
    if ((kernel != nullptr) && (kernel->GetCompatMode() == 1U)) {
        error = GetLaunchBlockDim(coreDim, launchBlockDim);
        ERROR_RETURN_MSG_INNER(error, "Failed to calculate launch blockDim, blockDim=%u.", coreDim);
    }
    AicTaskInit(kernelTask, kernel, kernelAttrType, launchBlockDim, extendAgrs->taskCfg, false);

    error = CheckDynSizeValid(kernelTask, kernel);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error,
        "Failed to check SIMT shared memory size, stream_id=%d, kernel_name=%s, retCode=%#x.", stm->Id_(),
        kernel->Name_().c_str(), static_cast<uint32_t>(error));
    error = LoadArgsForStreamLaunchV2(extendAgrs, kernel, dstStm, argsInfo, useArgPool, result);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to load args, stream_id=%d, useArgPool=%u, retCode=%#x.", stm->Id_(), useArgPool,
        static_cast<uint32_t>(error));
    AicTaskInfo* aicTask = &(kernelTask->u.aicTaskInfo);
    aicTask->kernel = const_cast<Kernel*>(kernel);
    aicTask->tilingKey = kernel->TilingKey();
    aicTask->progHandle = prog;
    aicTask->funcAddr = kernelPc1;
    aicTask->funcAddr1 = kernelPc2;
    error = SetArgsAix(stm, argsInfo, kernelTask, &result, extendAgrs);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to set launch args, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    aicTask->comm.argsSize = argsInfo->argsSize;
    SetSimtTaskParams(aicTask, extendAgrs);
    RT_LOG(
        RT_LOG_INFO,
        // clang-format off
        "stream_id=%d, kernel_name=%s, kernelAttrType=%s, funcType=" RT_ENUM_LOG_FORMAT("%u") ", "
        "arg_size=%u, mixType=" RT_ENUM_LOG_FORMAT("%u") ", coreDim=%u, taskRation=%u, "
        "kernelVfType=%u, dynamicSmSize=%u, addr1=0x%llx, addr2=0x%llx, "
        "kernelFlag=0x%x, qos=%u, partId=%u, schemMode=" RT_ENUM_LOG_FORMAT("%u") ", "
        "infoAddr=%p, atomicIndex=%u, groupDim=%u, groupBlockDim=%u.",
        // clang-format on
        stm->Id_(), kernel->Name_().c_str(), KernelAttrTypeToString(kernelAttrType).c_str(),
        RT_ENUM_LOG_VALUE(kernel->GetFuncType(), KernelFunctionTypeToString(kernel->GetFuncType())), argsInfo->argsSize,
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(mixType), RtMixTypeToString(static_cast<RtMixType>(mixType))), coreDim,
        kernel->GetTaskRation(), kernel->KernelVfType_(), aicTask->dynamicShareMemSize, kernelPc1, kernelPc2,
        aicTask->comm.kernelFlag, aicTask->qos, aicTask->partId,
        RT_ENUM_LOG_VALUE(aicTask->schemMode, RtSchemModeTypeToString(aicTask->schemMode)),
        aicTask->inputArgsSize.infoAddr, aicTask->inputArgsSize.atomicIndex, aicTask->groupDim, aicTask->groupBlockDim);

    if (kernelTask->isUpdateSinkSqe == 1U) {
        error = UpdateDavidKernelTaskSubmit(kernelTask, stm);
        if ((error != RT_ERROR_NONE) && (kernelTask->u.aicTaskInfo.oldArgHandle != nullptr)) {
            if (davidStm->ArgManagePtr() != nullptr) {
                davidStm->ArgManagePtr()->RecycleDevLoader(kernelTask->u.aicTaskInfo.oldArgHandle);
            }
        }
        kernelTask->u.aicTaskInfo.oldArgHandle = nullptr;
    } else {
        error = DavidSendTask(kernelTask, dstStm);
    }
    ERROR_RETURN_MSG_INNER(
        error, "Submit task failed, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), kernelTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit kernel launch task, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
