/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "context.hpp"
#include "model.hpp"
#include "memcpy_c.hpp"
#include "onlineprof.hpp"
#include "securec.h"
#include "stream_task_c.hpp"

namespace cce {
namespace runtime {

rtError_t Context::ModelGetNodes(const Model* const mdl, uint32_t* const num)
{
    /* model can not bind or unbind while get nodes */
    std::unique_lock<std::mutex> taskLock(streamLock_);
    *num = mdl->ModelGetNodes();
    return RT_ERROR_NONE;
}

rtError_t Context::ModelDebugDotPrint(const Model* const mdl)
{
    std::unique_lock<std::mutex> taskLock(streamLock_);
    return mdl->ModelDebugDotPrint();
}

rtError_t Context::ModelDebugJsonPrint(const Model* const mdl, const char* path, const uint32_t flags)
{
    std::unique_lock<std::mutex> taskLock(streamLock_);
    return mdl->ModelDebugJsonPrint(path, flags);
}

rtError_t Context::GetOnlineProfData(
    const Stream* const stm, rtProfDataInfo_t* const pProfData, const uint32_t profDataNum) const
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (profDataNum == 0U) || (profDataNum > MAX_ONLINEPROF_NUM), RT_ERROR_INVALID_VALUE,
        "Obtaining online profile data from a specified stream", profDataNum,
        "(0, " + std::to_string(MAX_ONLINEPROF_NUM) + "]");
    const rtError_t error = OnlineProf::GetOnlineProfilingData(stm, pProfData, profDataNum);
    ERROR_RETURN_MSG_INNER(error, "Failed to get online profiling data, retCode=%#x.", error);

    return error;
}

rtError_t Context::GetSatStatusForStars(const uint64_t outputSize, Stream* const curStm)
{
    rtError_t error = RT_ERROR_NONE;
    uint64_t realSize = 0U;
    void* hostPtr = nullptr;
    std::shared_ptr<void> hostPtrGuard;
    // H2D copy
    hostPtr = AlignedMalloc(Context::MEM_ALIGN_SIZE, sizeof(uint64_t));
    COND_RETURN_AND_MSG_OUTER(
        hostPtr == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(uint64_t), "malloc");
    hostPtrGuard.reset(hostPtr, &AlignedFree);
    const errno_t ret = memset_s(hostPtr, sizeof(uint64_t), 0, sizeof(uint64_t));
    COND_PROC_RETURN_ERROR_MSG_INNER(
        ret != EOK, RT_ERROR_SEC_HANDLE, hostPtr = nullptr,
        "Failed to call memset_s to set hostPtr, dest=%p, dest_max=%zu, c=0, count=%zu, retCode=%d.", hostPtr,
        sizeof(uint64_t), sizeof(uint64_t), ret);
    *(RtPtrToPtr<uint64_t*, void*>(hostPtr)) = RtPtrToValue(CtxGetOverflowAddr());
    if (curStm->GetMemContainOverflowAddr() == nullptr) {
        void* memAddr = nullptr;
        Device* dev = Device_();
        error = dev->Driver_()->DevMemAllocWithBackupFlag(
            &memAddr, sizeof(uint64_t), RT_MEMORY_DEFAULT, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
        ERROR_RETURN(error, "memAddr DevMemAlloc failed, retCode=%#x.", static_cast<uint32_t>(error));
        curStm->SetMemContainOverflowAddr(memAddr);
    }

    error = MemcopyAsync(
        curStm->GetMemContainOverflowAddr(), sizeof(uint64_t), hostPtr, sizeof(uint64_t), RT_MEMCPY_HOST_TO_DEVICE_EX,
        curStm, &realSize, hostPtrGuard);
    ERROR_RETURN(error, "MemcpyAsync failed, retCode=%#x.", static_cast<uint32_t>(error));

    error = StreamNpuGetFloatStatus(curStm->GetMemContainOverflowAddr(), outputSize, 0U, curStm);

    ERROR_RETURN(error, "NpuGetFloatStatus failed, retCode=%#x.", static_cast<uint32_t>(error));

    return error;
}

} // namespace runtime
} // namespace cce
