/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <algorithm>
#include "api_c.h"
#include "api.hpp"
#include "api_handle_guard.h"
#include "api_host_memory.hpp"
#include "global_state_manager.hpp"
#include "dev_info_manage.h"
#include "enum_desc.hpp"
#include "device_properties.h"
#include "runtime.hpp"

using namespace cce::runtime;

namespace cce {
namespace runtime {
TIMESTAMP_EXTERN(rtMalloc);
TIMESTAMP_EXTERN(rtMallocCached);
TIMESTAMP_EXTERN(rtMallocHost);
TIMESTAMP_EXTERN(rtsMallocHost);
TIMESTAMP_EXTERN(rtsPointerGetAttributes);
TIMESTAMP_EXTERN(rtFlushCache);
TIMESTAMP_EXTERN(rtInvalidCache);
TIMESTAMP_EXTERN(rtFree_drvMemUnLock_drvMemFreeManaged);
TIMESTAMP_EXTERN(rtFreeHost);
TIMESTAMP_EXTERN(rtMemGetInfoEx);
TIMESTAMP_EXTERN(rtMemset);
TIMESTAMP_EXTERN(rtMemcpyAsync);
TIMESTAMP_EXTERN(rtMemcpyAsyncEx);
TIMESTAMP_EXTERN(rtsMemcpyAsyncWithDesc);
TIMESTAMP_EXTERN(rtMemsetD32);
TIMESTAMP_EXTERN(rtMemsetD32Async);
TIMESTAMP_EXTERN(rtMemRegisterUbSegment);
TIMESTAMP_EXTERN(rtsMemcpyBatch);
TIMESTAMP_EXTERN(rtsMemcpyBatchAsync);
TIMESTAMP_EXTERN(rtsSetMemcpyDesc);
} // namespace runtime
} // namespace cce

namespace {
bool IsZeroSizeMemcpy2d(const uint64_t width, const uint64_t height) { return (width == 0U) || (height == 0U); }
bool IsAllZeroSizeBatch(const size_t* const sizes, const size_t count)
{
    return std::all_of(sizes, sizes + count, [](const size_t size) { return size == 0UL; });
}
} // namespace

extern "C" {
VISIBILITY_DEFAULT
rtError_t rtsMemFlushCache(void* base, size_t len) { return rtFlushCache(base, len); }

VISIBILITY_DEFAULT
rtError_t rtsMemInvalidCache(void* base, size_t len) { return rtInvalidCache(base, len); }

VISIBILITY_DEFAULT
rtError_t rtFlushCache(void* base, size_t len)
{
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtFlushCache);
    const rtError_t error = apiInstance->FlushCache(RtPtrToValue(base), len);
    TIMESTAMP_END(rtFlushCache);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtInvalidCache(void* base, size_t len)
{
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtInvalidCache);
    const rtError_t error = apiInstance->InvalidCache(RtPtrToValue(base), len);
    TIMESTAMP_END(rtInvalidCache);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMalloc(void** devPtr, uint64_t size, rtMemType_t type, const uint16_t moduleId)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    TIMESTAMP_BEGIN(rtMalloc);
    const rtError_t error = apiInstance->DevMalloc(devPtr, size, type, moduleId);
    TIMESTAMP_END(rtMalloc);
    if (unlikely(error != RT_ERROR_NONE)) {
        return GetRtExtErrCodeAndSetGlobalErr(error);
    }
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMallocCached(void** devPtr, uint64_t size, rtMemType_t type, const uint16_t moduleId)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    TIMESTAMP_BEGIN(rtMallocCached);
    const rtError_t error = apiInstance->DevMalloc(devPtr, size, type, moduleId);
    TIMESTAMP_END(rtMallocCached);
    if (unlikely(error != RT_ERROR_NONE)) {
        return GetRtExtErrCodeAndSetGlobalErr(error);
    }
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMalloc(void** devPtr, uint64_t size, rtMallocPolicy policy, rtMallocAdvise advise, rtMallocConfig_t* cfg)
{
    return rtMemAlloc(devPtr, size, policy, advise, cfg);
}

VISIBILITY_DEFAULT
rtError_t rtMallocHost(void** hostPtr, uint64_t size, const uint16_t moduleId)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtMallocHost);

    const rtError_t error = apiInstance->HostMalloc(hostPtr, size, moduleId);
    TIMESTAMP_END(rtMallocHost);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMallocHost(void** hostPtr, uint64_t size, const rtMallocConfig_t* cfg)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtsMallocHost);

    const rtError_t error = apiInstance->HostMallocWithCfg(hostPtr, size, cfg);
    TIMESTAMP_END(rtsMallocHost);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsPointerGetAttributes(const void* ptr, rtPtrAttributes_t* attributes)
{
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtsPointerGetAttributes);
    const rtError_t error = apiInstance->PtrGetAttributes(ptr, attributes);
    TIMESTAMP_END(rtsPointerGetAttributes);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtFree(void* devPtr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtFree_drvMemUnLock_drvMemFreeManaged);
    const rtError_t error = apiInstance->DevFree(devPtr);
    TIMESTAMP_END(rtFree_drvMemUnLock_drvMemFreeManaged);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsFreeHost(void* hostPtr) { return rtFreeHost(hostPtr); }

VISIBILITY_DEFAULT
rtError_t rtFreeHost(void* hostPtr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtFreeHost);
    const rtError_t error = apiInstance->HostFree(hostPtr);
    TIMESTAMP_END(rtFreeHost);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtFreeWithDevSync(void* devPtr)
{
    const rtError_t error = rtDeviceSynchronize();
    if (error != ACL_RT_SUCCESS) {
        RT_LOG(RT_LOG_ERROR, "Device synchronize failed, result=%d", static_cast<int32_t>(error));
        return error;
    }
    return rtFree(devPtr);
}

VISIBILITY_DEFAULT
rtError_t rtFreeHostWithDevSync(void* hostPtr)
{
    const rtError_t error = rtDeviceSynchronize();
    if (error != ACL_RT_SUCCESS) {
        RT_LOG(RT_LOG_ERROR, "Device synchronize failed, result=%d", static_cast<int32_t>(error));
        return error;
    }
    return rtFreeHost(hostPtr);
}

VISIBILITY_DEFAULT
rtError_t rtMemGetInfoEx(rtMemInfoType_t memInfoType, size_t* freeSize, size_t* totalSize)
{
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtMemGetInfoEx);
    const rtError_t error = apiInstance->MemGetInfoEx(memInfoType, freeSize, totalSize);
    TIMESTAMP_END(rtMemGetInfoEx);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemGetInfo(rtMemInfoType memInfoType, size_t* freeSize, size_t* totalSize)
{
    return rtMemGetInfoEx(memInfoType, freeSize, totalSize);
}

VISIBILITY_DEFAULT
rtError_t rtsCheckMemType(void** addrs, uint32_t size, uint32_t memType, uint32_t* checkResult, uint32_t reserve)
{
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->CheckMemType(addrs, size, memType, checkResult, reserve);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtGetMemUsageInfo(uint32_t deviceId, rtMemUsageInfo_t* memUsageInfo, size_t inputNum, size_t* outputNum)
{
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->GetMemUsageInfo(deviceId, memUsageInfo, inputNum, outputNum);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemset(void* devPtr, uint64_t destMax, uint32_t val, uint64_t cnt)
{
    if (cnt == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to set memory, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtMemset);
    const rtError_t error = apiInstance->MemSetSync(devPtr, destMax, val, cnt);
    TIMESTAMP_END(rtMemset);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemset(void* devPtr, uint64_t destMax, uint32_t val, uint64_t cnt)
{
    return rtMemset(devPtr, destMax, val, cnt);
}

VISIBILITY_DEFAULT
rtError_t rtMemcpy2d(
    void* dst, uint64_t dstPitch, const void* src, uint64_t srcPitch, uint64_t width, uint64_t height,
    rtMemcpyKind_t kind)
{
    if (IsZeroSizeMemcpy2d(width, height)) {
        RT_LOG(RT_LOG_INFO, "width or height is 0, no need to copy memory 2d, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemCopy2DSync(dst, dstPitch, src, srcPitch, width, height, kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemcpy2dAsync(
    void* dst, uint64_t dstPitch, const void* src, uint64_t srcPitch, uint64_t width, uint64_t height,
    rtMemcpyKind_t kind, rtStream_t stm)
{
    if (IsZeroSizeMemcpy2d(width, height)) {
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);

    const rtError_t error = apiInstance->MemCopy2DAsync(dst, dstPitch, src, srcPitch, width, height, exeStream, kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);

    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemcpy2D(rtMemcpy2DParams_t* params, rtMemcpyConfig_t* config)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(params, RT_ERROR_INVALID_VALUE);
    if (IsZeroSizeMemcpy2d(params->width, params->height)) {
        RT_LOG(RT_LOG_INFO, "width or height is 0, no need to copy memory 2d, just return success.");
        return ACL_RT_SUCCESS;
    }
    if (config != nullptr) {
        RT_LOG_OUTER_MSG_INVALID_PARAM(config, "nullptr");
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemCopy2DSync(
        params->dst, params->dstPitch, params->src, params->srcPitch, params->width, params->height, RT_MEMCPY_RESERVED,
        params->kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemcpy2DAsync(rtMemcpy2DParams_t* params, rtMemcpyConfig_t* config, rtStream_t stm)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(params, RT_ERROR_INVALID_VALUE);
    if (IsZeroSizeMemcpy2d(params->width, params->height)) {
        RT_LOG(RT_LOG_INFO, "width or height is 0, no need to copy memory 2d async, just return success.");
        return ACL_RT_SUCCESS;
    }
    if (config != nullptr) {
        RT_LOG_OUTER_MSG_INVALID_PARAM(config, "nullptr");
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }

    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);

    const rtError_t error = apiInstance->MemCopy2DAsync(
        params->dst, params->dstPitch, params->src, params->srcPitch, params->width, params->height, exeStream,
        RT_MEMCPY_RESERVED, params->kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemcpyAsync(void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtMemcpyKind_t kind, rtStream_t stm)
{
    if (cnt == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to copy memory async, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    TIMESTAMP_BEGIN(rtMemcpyAsync);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    const rtError_t error = apiInstance->MemcpyAsync(dst, destMax, src, cnt, kind, exeStream, nullptr);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    TIMESTAMP_END(rtMemcpyAsync);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemcpyAsyncEx(
    void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtMemcpyKind_t kind, rtStream_t stm,
    rtMemcpyConfig_t* memcpyConfig)
{
    if (cnt == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to copy memory async ex, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    TIMESTAMP_BEGIN(rtMemcpyAsyncEx);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    const rtError_t error =
        apiInstance->MemcpyAsync(dst, destMax, src, cnt, kind, exeStream, nullptr, nullptr, true, memcpyConfig);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    TIMESTAMP_END(rtMemcpyAsyncEx);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsGetMemcpyDescSize(rtMemcpyKind kind, size_t* descSize)
{
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    if (!rtInstance->ChipIsHaveStars()) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support rtsGetMemcpyDescSize.",
            static_cast<int32_t>(rtInstance->GetChipType()));
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    if (kind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE) {
        RT_LOG(
            RT_LOG_WARNING, "Kind should be %s, but now is %s.", "MEMCPY_KIND_INNER_DEVICE_TO_DEVICE(6)",
            MemcpyNewKindToString(kind).c_str());
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(descSize, RT_ERROR_INVALID_VALUE);
    DevProperties properties;
    (void)GET_DEV_PROPERTIES(rtInstance->GetChipType(), properties);
    *descSize = properties.memcpyDescriptorSize;
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemcpyAsyncWithDesc(rtMemcpyDesc_t desc, rtMemcpyKind kind, rtMemcpyConfig_t* config, rtStream_t stream)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    if (!rtInstance->ChipIsHaveStars()) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support rtsMemcpyAsyncWithDesc.",
            static_cast<int32_t>(rtInstance->GetChipType()));
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    Api* const api = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(api);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stream, Stream, exeStream);
    TIMESTAMP_BEGIN(rtsMemcpyAsyncWithDesc);
    const rtError_t error = api->MemcpyAsyncWithDesc(desc, exeStream, kind, config);
    TIMESTAMP_END(rtsMemcpyAsyncWithDesc);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemcpyAsyncWithOffset(
    void** dst, uint64_t dstMax, uint64_t dstDataOffset, const void** src, uint64_t cnt, uint64_t srcDataOffset,
    rtMemcpyKind kind, rtStream_t stm)
{
    if (cnt == 0U) {
        RT_LOG(RT_LOG_INFO, "cnt is 0, no need to copy memory async with offset, just return success.");
        return ACL_RT_SUCCESS;
    }
    COND_RETURN_EXT_ERRCODE_AND_MSG_OUTER_WITH_PARAM_NAME(
        (kind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE), RT_ERROR_INVALID_VALUE, MemcpyNewKindToString(kind), "kind",
        "MEMCPY_KIND_INNER_DEVICE_TO_DEVICE(6)");
    return rtMemcpyD2DAddrAsync(
        RtPtrToPtr<void*>(dst), dstMax, dstDataOffset, RtPtrToPtr<void*>(src), cnt, srcDataOffset, stm);
}

VISIBILITY_DEFAULT
rtError_t rtMemcpyD2DAddrAsync(
    void* dst, uint64_t dstMax, uint64_t dstOffset, const void* src, uint64_t cnt, uint64_t srcOffset, rtStream_t stm)
{
    if (cnt == 0U) {
        RT_LOG(RT_LOG_INFO, "cnt is 0, no need to copy memory async by offset, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_MEMCPY_D2D_BY_OFFSET)) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support device-to-device offset copy.",
            static_cast<int32_t>(chipType));
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }

    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);

    rtD2DAddrCfgInfo_t addrCfgInfo = {};
    addrCfgInfo.dstOffset = dstOffset;
    addrCfgInfo.srcOffset = srcOffset;
    const rtError_t error = apiInstance->MemcpyAsync(
        dst, dstMax, src, cnt, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, exeStream, nullptr, &addrCfgInfo);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsLaunchReduceAsyncTask(const rtReduceInfo_t* reduceInfo, const rtStream_t stm, const void* reserve)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    COND_RETURN_EXT_ERRCODE_AND_MSG_OUTER_WITH_PARAM((reserve != nullptr), RT_ERROR_INVALID_VALUE, reserve, "nullptr");
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(reduceInfo, RT_ERROR_INVALID_VALUE);
    const auto rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    rtError_t ret = RT_ERROR_NONE;
    DevProperties properties;
    const auto error = GET_DEV_PROPERTIES(rtInstance->GetChipType(), properties);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "GetDevProperties failed, chip type=%d.",
        static_cast<int32_t>(rtInstance->GetChipType()));
    if (properties.reduceOverflow == ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCE_V2_ID ||
        properties.reduceOverflow == ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCV2_SUPPORT_DC) {
        void* overflowAddr = nullptr;
        ret = apiInstance->CtxGetOverflowAddr(&overflowAddr);
        ERROR_RETURN_WITH_EXT_ERRCODE(ret);
        RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
        ret = apiInstance->ReduceAsyncV2(
            reduceInfo->dst, reduceInfo->src, reduceInfo->count, reduceInfo->kind, reduceInfo->type, exeStream,
            overflowAddr);
        ERROR_RETURN_WITH_EXT_ERRCODE(ret);

        return ACL_RT_SUCCESS;
    }

    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    ret = apiInstance->ReduceAsync(
        reduceInfo->dst, reduceInfo->src, reduceInfo->count, reduceInfo->kind, reduceInfo->type, exeStream, nullptr);
    ERROR_RETURN_WITH_EXT_ERRCODE(ret);

    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtReduceAsyncV2(
    void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtRecudeKind_t kind, rtDataType_t type, rtStream_t stm,
    void* overflowAddr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    UNUSED(destMax);
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    DevProperties properties;
    auto error = GET_DEV_PROPERTIES(rtInstance->GetChipType(), properties);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "GetDevProperties failed, chip type=%d.",
        static_cast<int32_t>(rtInstance->GetChipType()));
    if (properties.reduceOverflow != ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCE_V2_ID &&
        properties.reduceOverflow != ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCV2_SUPPORT_DC) {
        RT_LOG_OUTER_MSG_WITH_FUNC(ErrorCode::EE1005);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    error = apiInstance->ReduceAsyncV2(dst, src, cnt, kind, type, exeStream, overflowAddr);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtReduceAsync(
    void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtRecudeKind_t kind, rtDataType_t type, rtStream_t stm)
{
    UNUSED(destMax);
    GLOBAL_STATE_WAIT_IF_LOCKED();
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    const rtError_t error = apiInstance->ReduceAsync(dst, src, cnt, kind, type, exeStream, nullptr);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtReduceAsyncWithCfg(
    void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtRecudeKind_t kind, rtDataType_t type, rtStream_t stm,
    uint32_t qosCfg)
{
    UNUSED(destMax);
    GLOBAL_STATE_WAIT_IF_LOCKED();
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    rtTaskCfgInfo_t cfgInfo = {};
    cfgInfo.qos = static_cast<uint8_t>(qosCfg & 0xFU);              // 0xf is value mask, and move right 8 bits
    cfgInfo.partId = static_cast<uint8_t>((qosCfg & 0xFF0U) >> 4U); // 0xff0 is value mask, and move right 4 bits

    const rtError_t error = apiInstance->ReduceAsync(dst, src, cnt, kind, type, exeStream, &cfgInfo);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtReduceAsyncWithCfgV2(
    void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtRecudeKind_t kind, rtDataType_t type, rtStream_t stm,
    const rtTaskCfgInfo_t* cfgInfo)
{
    UNUSED(destMax);
    GLOBAL_STATE_WAIT_IF_LOCKED();
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    const rtError_t error = apiInstance->ReduceAsync(dst, src, cnt, kind, type, exeStream, cfgInfo);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemsetD32(void* dst, uint64_t destMax, uint32_t value, uint64_t count)
{
    if (count == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to set memory, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtMemsetD32);
    const rtError_t error = apiInstance->MemsetD32(dst, destMax, value, count);
    TIMESTAMP_END(rtMemsetD32);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemsetD32Async(void* dst, uint64_t destMax, uint32_t value, uint64_t count, rtStream_t stm)
{
    if (count == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to set memory async, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    TIMESTAMP_BEGIN(rtMemsetD32Async);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemsetD32Async(dst, destMax, value, count, exeStream);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    TIMESTAMP_END(rtMemsetD32Async);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemGetHandleForAddressRange(
    void* ptr, size_t size, rtMemRangeHandleType handleType, uint64_t flags, void* handle)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemGetHandleForAddressRange(ptr, size, handleType, flags, handle);
    COND_RETURN_WITH_NOLOG(
        (error == RT_ERROR_FEATURE_NOT_SUPPORT || error == RT_ERROR_DRV_NOT_SUPPORT), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsSetMemcpyDesc(
    rtMemcpyDesc_t desc, rtMemcpyKind kind, void* srcAddr, void* dstAddr, size_t count, rtMemcpyConfig_t* config)
{
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    if (!rtInstance->ChipIsHaveStars()) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support rtsSetMemcpyDesc.",
            static_cast<int32_t>(rtInstance->GetChipType()));
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    Api* const api = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(api);
    TIMESTAMP_BEGIN(rtsSetMemcpyDesc);
    const rtError_t error = api->SetMemcpyDesc(desc, srcAddr, dstAddr, count, kind, config);
    TIMESTAMP_END(rtsSetMemcpyDesc);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemcpyBatch(
    void** dsts, void** srcs, size_t* sizes, size_t count, rtMemcpyBatchAttr* attrs, size_t* attrsIdxs, size_t numAttrs,
    size_t* failIdx)
{
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(sizes, RT_ERROR_INVALID_VALUE);
    COND_RETURN_EXT_ERRCODE_AND_MSG_OUTER_WITH_PARAM((count == 0U), RT_ERROR_INVALID_VALUE, count, "greater than 0");
    if (IsAllZeroSizeBatch(sizes, count)) {
        RT_LOG(RT_LOG_INFO, "All sizes are 0, no need to copy memory batch, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_MEMORY_BATCH_COPY)) {
        RT_LOG(RT_LOG_WARNING, "Chip type(%d) does not support MemcpyBatch.", chipType);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtsMemcpyBatch);
    const rtError_t error = apiInstance->MemcpyBatch(dsts, srcs, sizes, count, attrs, attrsIdxs, numAttrs, failIdx);
    TIMESTAMP_END(rtsMemcpyBatch);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemcpyBatchAsync(
    void** dsts, size_t* destMaxs, void** srcs, size_t* sizes, size_t count, rtMemcpyBatchAttr* attrs,
    size_t* attrsIdxs, size_t numAttrs, size_t* failIdx, rtStream_t stream)
{
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(sizes, RT_ERROR_INVALID_VALUE);
    COND_RETURN_EXT_ERRCODE_AND_MSG_OUTER_WITH_PARAM((count == 0), RT_ERROR_INVALID_VALUE, count, "greater than 0");
    if (IsAllZeroSizeBatch(sizes, count)) {
        RT_LOG(RT_LOG_INFO, "All sizes are 0, no need to copy memory batch async, just return success.");
        return ACL_RT_SUCCESS;
    }

    GLOBAL_STATE_WAIT_IF_LOCKED();
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_MEMORY_BATCH_COPY)) {
        RT_LOG(RT_LOG_WARNING, "Chip type(%d) does not support MemcpyBatchAsync.", chipType);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stream, Stream, streamPtr);
    TIMESTAMP_BEGIN(rtsMemcpyBatchAsync);
    const rtError_t error = apiInstance->MemcpyBatchAsync(
        dsts, destMaxs, srcs, sizes, count, attrs, attrsIdxs, numAttrs, failIdx, streamPtr);
    TIMESTAMP_END(rtsMemcpyBatchAsync);
    COND_RETURN_WITH_NOLOG(
        (error == RT_ERROR_DRV_NOT_SUPPORT) || (error == RT_ERROR_FEATURE_NOT_SUPPORT),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemRegisterUbSegment(void* const addr, const size_t size)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtMemRegisterUbSegment);
    const rtError_t error = apiInstance->MemRegisterUbSegment(addr, size);
    TIMESTAMP_END(rtMemRegisterUbSegment);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemsetAsync(void* ptr, uint64_t destMax, uint32_t val, uint64_t cnt, rtStream_t stm)
{
    return rtMemsetAsync(ptr, destMax, val, cnt, stm);
}
}
