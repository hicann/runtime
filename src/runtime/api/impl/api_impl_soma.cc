/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "api_impl.hpp"
#include "api_impl_soma.hpp"
#include "api_impl_creator.hpp"
#include "base.hpp"
#include "stream.hpp"
#include "thread_local_container.hpp"
#include "dvpp_grp.hpp"
#include "inner_thread_local.hpp"
#include "soma.hpp"
#include "aicpu_c.hpp"
#include "enum_desc.hpp"
#include "context.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {

bool IsImplSomaSupported() { return true; }

ApiSoma* CreateImplSomaAndGet()
{
    ApiSoma* const impl = new (std::nothrow) ApiImplSoma();
    if (impl == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ApiImplSoma), "new");
        RT_LOG(RT_LOG_ERROR, "create ApiImplSoma failed.");
        return nullptr;
    }
    RT_LOG(RT_LOG_INFO, "ApiImplSoma:Runtime_alloc_size %zu bytes", sizeof(ApiImplSoma));
    return impl;
}

void DestroyImplSoma(ApiSoma*& impl) { DELETE_O(impl); }

rtError_t ApiImplSoma::StreamMemPoolCreate(rtMemPool_t* memPool, const rtMemPoolProps* poolProps)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(memPool, RT_ERROR_INVALID_VALUE, "Memory pool creation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(poolProps, RT_ERROR_INVALID_VALUE, "Memory pool creation");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    RT_LOG(RT_LOG_DEBUG, "Stream memory pool create.");
    return SomaApi::StreamMemPoolCreate(memPool, poolProps);
}

rtError_t ApiImplSoma::StreamMemPoolDestroy(rtMemPool_t const memPool)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(memPool, RT_ERROR_INVALID_VALUE, "Memory pool destruction");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    RT_LOG(RT_LOG_DEBUG, "Stream memory pool destroy, poolId=%#" PRIx64 ".", RtPtrToValue(memPool));
    return SomaApi::StreamMemPoolDestroy(memPool);
}

rtError_t ApiImplSoma::StreamMemPoolSetAttr(rtMemPool_t memPool, rtMemPoolAttr attr, void* value)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memPool, RT_ERROR_INVALID_VALUE, "Setting the attribute value of a memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        value, RT_ERROR_INVALID_VALUE, "Setting the attribute value of a memory pool");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    RT_LOG(
        RT_LOG_DEBUG, "Stream memory pool set attribute, poolId=%#" PRIx64 ", attr=%s.", RtPtrToValue(memPool),
        MemPoolAttrToString(attr).c_str());
    return SomaApi::StreamMemPoolSetAttr(memPool, attr, value);
}

rtError_t ApiImplSoma::StreamMemPoolGetAttr(rtMemPool_t memPool, rtMemPoolAttr attr, void* value)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memPool, RT_ERROR_INVALID_VALUE, "Obtaining the specified attribute value of a memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        value, RT_ERROR_INVALID_VALUE, "Obtaining the specified attribute value of a memory pool");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    RT_LOG(
        RT_LOG_DEBUG, "Stream memory pool get attribute, poolId=%#" PRIx64 ", attr=%s.", RtPtrToValue(memPool),
        MemPoolAttrToString(attr).c_str());
    return SomaApi::StreamMemPoolGetAttr(memPool, attr, value);
}

rtError_t ApiImplSoma::StreamMemPoolSetAccess(rtMemPool_t const memPool, const rtMemAccessDesc* descList, size_t count)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memPool, RT_ERROR_INVALID_VALUE, "Setting access permission of a memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        descList, RT_ERROR_INVALID_VALUE, "Setting access permission of a memory pool");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    RT_LOG(
        RT_LOG_DEBUG, "Stream memory pool set access, poolId=%#" PRIx64 ", count=%zu.", RtPtrToValue(memPool), count);
    return SomaApi::StreamMemPoolSetAccess(memPool, descList, count);
}

rtError_t ApiImplSoma::StreamMemPoolGetAccess(rtMemPool_t const memPool, const rtMemLocation* location, uint64_t* flags)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memPool, RT_ERROR_INVALID_VALUE, "Getting access permission of a memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        location, RT_ERROR_INVALID_VALUE, "Getting access permission of a memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        flags, RT_ERROR_INVALID_VALUE, "Getting access permission of a memory pool");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    RT_LOG(RT_LOG_DEBUG, "Stream memory pool get access, poolId=%#" PRIx64 ".", RtPtrToValue(memPool));
    return SomaApi::StreamMemPoolGetAccess(memPool, location, flags);
}

rtError_t ApiImplSoma::MemPoolMallocAsync(
    void** const ptr, const uint64_t size, rtMemPool_t const memPoolId, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        ptr, RT_ERROR_INVALID_VALUE, "Allocating memory of a specified size from the memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memPoolId, RT_ERROR_INVALID_VALUE, "Allocating memory of a specified size from the memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_STREAM_NULL, "Allocating memory of a specified size from the memory pool");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    COND_RETURN_AND_MSG_INVALID_CONTEXT_STREAM_WITH_FUNC_DESC(
        stm, curCtx, RT_ERROR_STREAM_CONTEXT, "Allocating memory of a specified size from the memory pool");
    COND_RETURN_WARN(
        stm->IsCapturing(), RT_ERROR_FEATURE_NOT_SUPPORT,
        "Asynchronous memory pool allocation is not supported on a capturing stream, stream_id=%d.", stm->Id_());

    const int32_t streamId = stm->Id_();
    RT_LOG(RT_LOG_DEBUG, "Memory allocation stream_id=%d.", streamId);

    // Align the allocation size to DEVICE_POOL_MIN_BLOCK_SIZE
    constexpr uint64_t alignMask = DEVICE_POOL_MIN_BLOCK_SIZE - 1;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        size > UINT64_MAX - alignMask, RT_ERROR_INVALID_VALUE, "Allocating memory from a memory pool", size,
        RtFmtMsg("Not greater than %" PRIu64 " bytes", UINT64_MAX - alignMask));
    const uint64_t alignedSize = (size + alignMask) & ~alignMask;
    const std::shared_ptr<SegmentManager> poolHolder = SomaApi::QueryMemPool(memPoolId);
    COND_RETURN_AND_MSG_OUTER(
        poolHolder == nullptr, RT_ERROR_MEM_POOL_NULL, ErrorCode::EE1011, "Allocating memory from a memory pool",
        RtFmtMsg("%p", memPoolId), "memPool", "Use a valid memory pool handle that has not been destroyed");
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    rtError_t error = SomaApi::AllocFromMemPool(ptr, alignedSize, memPoolId, streamId, flag);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to allocate memory from pool, stream_id=%d, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    RT_LOG(
        RT_LOG_INFO, "Memory allocated success! Start ptr=0x%llx, end ptr=0x%llx", RtPtrToValue(*ptr),
        (RtPtrToValue(*ptr) + static_cast<uint64_t>(size)));
    const uint64_t va = RtPtrToValue(*ptr);
    const SomaAsyncConfigType cfgType = (flag == ReuseFlag::REUSE_FLAG_INTERNAL) ?
                                            SomaAsyncConfigType::SOMA_ASYNC_CONFIG_INTERNAL :
                                            SomaAsyncConfigType::SOMA_ASYNC_CONFIG_MALLOC;
    SomaApi::MemPoolAsyncConfig(memPoolId, va, alignedSize, cfgType);
    constexpr AicpuOpType opType = AicpuOpType::MALLOC;
    error = SomaAicpuKernelLaunch(
        "SomaMemMng", alignedSize, va, memPoolId, stm, static_cast<int32_t>(opType), static_cast<int32_t>(flag));
    if (error != RT_ERROR_NONE) {
        (void)SomaApi::FreeToMemPool(RtValueToPtr<void*>(va));
        COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT);
        RT_LOG(
            RT_LOG_ERROR, "Soma malloc aicpu kernel launch failed, size=%" PRIu64 "(bytes), memPoolId=%#" PRIx64, size,
            RtPtrToValue<void*>(memPoolId));
    }
    return error;
}

rtError_t ApiImplSoma::MemPoolFreeAsync(void* const ptr, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        ptr, RT_ERROR_INVALID_VALUE, "Asynchronously releasing memory in the memory pool");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_STREAM_NULL, "Asynchronously releasing memory in the memory pool");
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    COND_RETURN_AND_MSG_INVALID_CONTEXT_STREAM_WITH_FUNC_DESC(
        stm, curCtx, RT_ERROR_STREAM_CONTEXT, "Asynchronously releasing memory in the memory pool");

    RT_LOG(RT_LOG_DEBUG, "Free memory ptr=%#" PRIx64 ", stream_id=%d.", RtPtrToValue(ptr), stm->Id_());

    if (SomaApi::InMemPoolRegion(ptr)) {
        const std::shared_ptr<SegmentManager> poolHolder = SomaApi::FindMemPoolByPtr(ptr);
        rtMemPool_t memPool = RtPtrToPtr<rtMemPool_t>(poolHolder.get());
        COND_RETURN_AND_MSG_OUTER(
            memPool == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Free memory from memory pool",
            RtFmtMsg("%p", ptr), "ptr",
            "The memory pool to which the input memory address belongs is not found, please check whether the input "
            "memory address is correct");
        const uint64_t va = RtPtrToValue(ptr);
        const uint64_t allocSize = SomaApi::GetAllocSize(ptr);
        COND_RETURN_AND_MSG_OUTER(
            allocSize == 0, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Freeing memory from a memory pool",
            RtFmtMsg("%p", ptr), "ptr", "Use the starting address of an allocated block that is still valid");
        SomaApi::MemPoolAsyncConfig(memPool, va, allocSize, SomaAsyncConfigType::SOMA_ASYNC_CONFIG_FREE);
        constexpr AicpuOpType opType = AicpuOpType::FREE;
        constexpr SomaAicpuSubCmd subCmd = SomaAicpuSubCmd::FREE;
        rtError_t error = SomaAicpuKernelLaunch(
            "SomaMemMng", allocSize, va, memPool, stm, static_cast<int32_t>(opType), static_cast<int32_t>(subCmd));
        if (error != RT_ERROR_NONE) {
            SomaApi::MemPoolAsyncConfig(memPool, va, allocSize, SomaAsyncConfigType::SOMA_ASYNC_CONFIG_MALLOC);
        }
        COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT);
        ERROR_RETURN(
            error, "Failed to launch soma free aicpu kernel, va=%" PRIu64 ", memPoolId=%#" PRIx64 ", retCode=%#x.", va,
            RtPtrToValue<void*>(memPool), static_cast<uint32_t>(error));
        error = SomaApi::FreeToMemPool(ptr);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to free memory to pool, ptr=%#" PRIx64 ", stream_id=%d, retCode=%#x.", va, stm->Id_(),
            static_cast<uint32_t>(error));
        RT_LOG(
            RT_LOG_INFO, "The va is successfully released to the memory pool, ptr=%#" PRIx64 ", stream_id=%d.",
            RtPtrToValue(ptr), stm->Id_());
        return error;
    }

    RT_LOG(
        RT_LOG_INFO, "Pointer %#" PRIx64 " is not in SOMA memory pool range, assuming it's allocated by sync api.",
        RtPtrToValue(ptr));
    uint8_t* memBuffer = new (std::nothrow) uint8_t[sizeof(MemPoolFreeAsyncCallbackData)];
    COND_RETURN_AND_MSG_OUTER(
        memBuffer == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        std::to_string(sizeof(MemPoolFreeAsyncCallbackData)), "new");
    MemPoolFreeAsyncCallbackData* params = RtPtrToPtr<MemPoolFreeAsyncCallbackData*>(memBuffer);
    params->ptr = ptr;
    params->stm = stm;
    RT_LOG(
        RT_LOG_DEBUG, "Register MemPoolFreeAsync callback with data ptr=%#" PRIx64 ", stream_id=%d.", RtPtrToValue(ptr),
        stm->Id_());
    const rtError_t error = Runtime::Instance()->ApiImpl_()->LaunchHostFunc(
        stm, &ApiImplSoma::MemPoolFreeAsyncCallback, RtPtrToPtr<void*>(memBuffer));
    if (error != RT_ERROR_NONE) {
        DELETE_A(memBuffer);
        RT_LOG(
            RT_LOG_ERROR, "Failed to register MemPoolFreeAsync callback, retCode=%#x.", static_cast<uint32_t>(error));
        return error;
    }
    return RT_ERROR_NONE;
}

void ApiImplSoma::MemPoolFreeAsyncCallback(void* fnData)
{
    COND_RETURN_VOID(fnData == nullptr, "MemPoolFreeAsync callback fn data is nullptr.");
    MemPoolFreeAsyncCallbackData* params = RtPtrToPtr<MemPoolFreeAsyncCallbackData*>(fnData);

    void* ptr = params->ptr;
    Stream* stm = params->stm;
    uint8_t* memBuffer = RtPtrToPtr<uint8_t*>(params);
    DELETE_A(memBuffer);
    RT_LOG(
        RT_LOG_INFO, "MemPoolFreeAsync callback with data ptr=%#" PRIx64 ", stream_id=%d.", RtPtrToValue(ptr),
        stm->Id_());

    Context* const ctx = stm->Context_();
    rtError_t error = ApiImpl::DevFreeStatic(ptr, ctx);
    COND_LOG_ERROR(
        error != RT_ERROR_NONE, "Failed to free physical memory, retCode=%#x ptr=%#" PRIx64 ".",
        static_cast<uint32_t>(error), RtPtrToValue(ptr));
}

rtError_t ApiImplSoma::SomaAicpuLaunchValidation(
    const rtKernelLaunchNames_t* const launchNames, const uint32_t blockDim, const rtArgsEx_t* const argsInfo,
    const Stream* const stm, const uint32_t flags) const
{
    NULL_PTR_RETURN(launchNames->kernelName, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(argsInfo, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN(argsInfo->args, RT_ERROR_INVALID_VALUE);
    COND_RETURN_ERROR(argsInfo->argsSize == 0U, RT_ERROR_INVALID_VALUE, "Internal kernel argument size is 0.");

    COND_RETURN_AND_MSG_OUTER(
        ((stm->Flags() & RT_STREAM_CP_PROCESS_USE) != 0U), RT_ERROR_STREAM_INVALID, ErrorCode::EE1006,
        "Checking the validity of kernel function startup parameters", RtFmtMsg("Stream flags value %u", stm->Flags()),
        RtFmtMsg(
            "Stream (stream_id=%d) with the flag RT_STREAM_CP_PROCESS_USE(0x800U) cannot be used for kernel launch",
            stm->Id_()));

    RT_LOG(
        RT_LOG_DEBUG,
        "Launch CPU kernel params: coreDim=%u, argsSize=%u, hostInputLen=%hu,"
        " flag=%u.",
        blockDim, argsInfo->argsSize, argsInfo->hostInputInfoNum, flags);
    ERROR_RETURN_MSG_INNER(
        Runtime::Instance()->StartAicpuSd(Runtime::Instance()->CurrentContext()->Device_()),
        "Failed to start the AI CPU service.");
    return RT_ERROR_NONE;
}

rtError_t ApiImplSoma::SomaAicpuKernelLaunch(
    const char* kernelName, const uint64_t size, const uint64_t va, rtMemPool_t const memPool, Stream* const stm,
    const int32_t opType, const int32_t subCmd)
{
    rtKernelLaunchNames_t launchNames;
    launchNames.kernelName = kernelName;
    launchNames.soName = nullptr;
    launchNames.opName = nullptr;

    SegmentManager* mempool = RtPtrToPtr<SegmentManager*>(memPool);

    AicpuPoolCtxArgs args;
    args.size = size;
    args.va = va;
    args.mempoolId = mempool->MemPoolId();
    args.deviceId = mempool->DeviceId();
    args.memAsyncOpType = opType;
    args.memAsyncSubCMD = subCmd;
    RT_LOG(
        RT_LOG_DEBUG,
        "AICPU arguments: Kernel Name: %s, Size: %" PRIu64 ", VA: %#" PRIx64 ", "
        "MemPool: %#" PRIx64 ", DeviceID: %u, MemAsyncOpType: %d, MemAsyncSubCMD: %d",
        launchNames.kernelName, args.size, args.va, args.mempoolId, args.deviceId, args.memAsyncOpType,
        args.memAsyncSubCMD);

    rtArgsEx_t rtArgs;
    (void)memset_s(&rtArgs, sizeof(rtArgs), 0, sizeof(rtArgs));
    rtArgs.args = &args;
    rtArgs.argsSize = sizeof(args);
    rtError_t error;
    error = SomaAicpuLaunchValidation(&launchNames, 1U, &rtArgs, stm, 0U);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT);
    ERROR_RETURN(error, "Failed to validate soma aicpu launch params, retCode=%#x.", static_cast<uint32_t>(error));

    error = StreamLaunchCpuKernel(&launchNames, 1U, &rtArgs, stm, 0U);
    ERROR_RETURN(error, "Failed to launch soma aicpu kernel, retCode=%#x.", static_cast<uint32_t>(error));

    return RT_ERROR_NONE;
}

rtError_t ApiImplSoma::MemPoolTrimTo(rtMemPool_t memPool, uint64_t minBytesToKeep)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    return SomaApi::MemPoolTrimTo(memPool, minBytesToKeep);
}

rtError_t ApiImplSoma::MemPoolTrimImplicit(Device* const device, bool includeGraphPool)
{
    return SomaApi::MemPoolTrimImplicit(device, includeGraphPool);
}

bool ApiImplSoma::InMemPoolRegion(void* const ptr) { return SomaApi::InMemPoolRegion(ptr); }

rtError_t ApiImplSoma::MemPoolFreeSync(void* const ptr) { return SomaApi::FreeToMemPool(ptr, true); }

} // namespace runtime
} // namespace cce
