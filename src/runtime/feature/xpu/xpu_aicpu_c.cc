/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "common/api_enum_log.hpp"
#include "runtime/kernel.h"
#include "xpu_aicpu_c.hpp"
#include "davinci_kernel_task.h"
#include "task_xpu.hpp"
#include "stream_xpu.hpp"
#include "error_message_manage.hpp"
#include "kernel.hpp"
#include "inner_thread_local.hpp"
#include "stream_xpu_c.hpp"
#include "para_convertor.hpp"

namespace cce {
namespace runtime {

rtError_t XpuLaunchKernel(
    const Kernel* const kernel, const uint32_t coreDim, const rtAicpuArgsEx_t* const argsInfo, Stream* const stm,
    const TaskCfg* const taskCfg)
{
    COND_RETURN_AND_MSG_OUTER(
        kernel->GetKernelRegisterType() == RT_KERNEL_REG_TYPE_NON_CPU, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Launching XPU kernel", "kernel", "XPU kernel launch only supports AICPU operators");
    COND_RETURN_AND_MSG_OUTER(
        taskCfg->base.dumpflag != 0, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Launching XPU kernel", "taskCfg",
        "XPU kernel launch does not support dump");

    RT_LOG(
        RT_LOG_DEBUG, "xpu launch kernel, device_id=%u, stream_id=%d, blockDim=%u.", stm->Device_()->Id_(), stm->Id_(),
        coreDim);

    constexpr uint32_t flag = RT_KERNEL_DEFAULT;
    const int32_t streamId = stm->Id_();
    StarsArgLoaderResult result = {nullptr, nullptr, nullptr, UINT32_MAX, nullptr, nullptr};
    TaskInfo* kernelTask = nullptr;
    rtError_t error = XpuCheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Check task can send failed, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    XpuStream* xpuStm = static_cast<XpuStream*>(stm);
    Kernel* newKernel =
        new (std::nothrow) Kernel(kernel->GetCpuKernelSo(), kernel->GetCpuFuncName(), kernel->GetCpuOpType());
    COND_RETURN_AND_MSG_OUTER(
        newKernel == nullptr, RT_ERROR_KERNEL_NEW, ErrorCode::EE1013, std::to_string(sizeof(Kernel)), "new");
    newKernel->SetKernelLiteralNameDevAddr(
        nullptr, kernel->GetFuncNameDevAddr(stm->Device_()->Id_()), stm->Device_()->Id_());

    bool useArgPool = true;
    if ((!xpuStm->GetIsHasArgPool()) || (argsInfo->argsSize > XPU_ARG_POOL_COPY_SIZE)) {
        useArgPool = false;
    }
    uint32_t pos = 0xFFFFU;
    std::function<void()> const errRecycle = [&result, &kernelTask, &stm, &pos]() {
        XpuStreamLaunchKernelRecycleAicpu(result, kernelTask, stm);
        XpuTaskRollBack(stm, pos);
        stm->StreamUnLock();
    };
    stm->StreamLock();
    error = XpuAllocTaskInfo(&kernelTask, stm, pos);
    ScopeGuard tskErrRecycle(errRecycle);
    ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(newKernel);, "stream_id=%d alloc task failed, retCode=%#x.", stm->Id_(),
                                                           static_cast<uint32_t>(error));
    XpuSaveTaskCommonInfo(kernelTask, stm, pos);
    AicpuTaskInit(kernelTask, static_cast<uint16_t>(coreDim), flag);
    error = xpuStm->LoadArgsInfo(argsInfo, useArgPool, &result);
    ERROR_PROC_RETURN_MSG_INNER(error, DELETE_O(newKernel);
                                , "Failed to load args, stream_id=%d, useArgPool=%u, retCode=%#x.", streamId,
                                useArgPool, static_cast<uint32_t>(error));

    XpuSetArgsAicpu(argsInfo, kernelTask, &result);
    // new kernel need post proc
    kernelTask->needPostProc = true;
    AicpuTaskInfo* aicpuTask = &(kernelTask->u.aicpuTaskInfo);
    aicpuTask->kernel = newKernel;
    aicpuTask->aicpuFlags = flag;
    aicpuTask->aicpuKernelType = static_cast<uint8_t>(kernel->GetAicpuKernelType_());
    aicpuTask->timeout = ConvertAicpuTimeout(stm->Device_(), argsInfo, taskCfg, flag);
    RT_LOG(
        RT_LOG_INFO,
        "kernel type=" RT_ENUM_LOG_FORMAT("%u") ", flag=0x%x, timeout=%hus, kernelFlag=0x%x, blkdim=%u, argsSize=%u.",
        RT_ENUM_LOG_VALUE(
            static_cast<uint32_t>(kernel->GetAicpuKernelType_()),
            (kernel->GetAicpuKernelType_() < KERNEL_TYPE_RESERVED ?
                 ExecutableKernelTypeToString(static_cast<rtKernelType_t>(kernel->GetAicpuKernelType_())) :
                 "UNKNOWN")),
        flag, aicpuTask->timeout, aicpuTask->comm.kernelFlag, aicpuTask->comm.dim, argsInfo->argsSize);
    error = XpuSendTask(kernelTask, stm);
    ERROR_RETURN_MSG_INNER(
        error, "stream_id=%d submit task failed, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(stm->Id_(), kernelTask->drvErr);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
