/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl_rt_memory_dispatch.h"
#include "acl/acl_api.hpp"
#include "acl/acl_api_enum_log.hpp"
#include "api.hpp"
#include "api_c.h"
#include "api_handle_guard.h"
#include "api_host_memory.hpp"
#include "global_state_manager.hpp"
#include "runtime.hpp"

namespace cce::runtime {
namespace {
bool IsZeroSizeMemcpy2d(const uint64_t width, const uint64_t height) { return (width == 0U) || (height == 0U); }
} // namespace

TIMESTAMP_EXTERN(aclrtMalloc);
TIMESTAMP_EXTERN(aclrtPointerGetAttributes);
TIMESTAMP_EXTERN(aclrtMemFlush);
TIMESTAMP_EXTERN(aclrtMemInvalidate);
TIMESTAMP_EXTERN(aclrtFree);
TIMESTAMP_EXTERN(aclrtFreeHost);
TIMESTAMP_EXTERN(aclrtGetMemInfo);
TIMESTAMP_EXTERN(aclrtMemcpy);
TIMESTAMP_EXTERN(aclrtMemset);
TIMESTAMP_EXTERN(aclrtMemcpyAsync);
TIMESTAMP_EXTERN(aclrtMemcpyAsyncWithCondition);
TIMESTAMP_EXTERN(aclrtMemcpyAsyncWithDesc);

aclError AclMalloc(
    void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, uint64_t alignedSize, rtMemType_t type,
    uint16_t moduleId)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMalloc);
    const rtError_t error = apiInstance->DevMalloc(devPtr, size, policy, alignedSize, type, moduleId);
    TIMESTAMP_END(aclrtMalloc);
    if (unlikely(error != RT_ERROR_NONE)) {
        return GetRtExtErrCodeAndSetGlobalErr(error);
    }
    return ACL_SUCCESS;
}

aclError AclPointerGetAttributes(const void* ptr, aclrtPtrAttributes* attributes)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtPointerGetAttributes);
    const rtError_t error = apiInstance->PtrGetAttributes(ptr, attributes);
    TIMESTAMP_END(aclrtPointerGetAttributes);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclFlushCache(void* devPtr, size_t size)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemFlush);
    const rtError_t error = apiInstance->FlushCache(RtPtrToValue(devPtr), size);
    TIMESTAMP_END(aclrtMemFlush);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclInvalidCache(void* devPtr, size_t size)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemInvalidate);
    const rtError_t error = apiInstance->InvalidCache(RtPtrToValue(devPtr), size);
    TIMESTAMP_END(aclrtMemInvalidate);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclFree(void* devPtr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtFree);
    const rtError_t error = apiInstance->DevFree(devPtr);
    TIMESTAMP_END(aclrtFree);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclFreeHost(void* hostPtr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtFreeHost);
    const rtError_t error = apiInstance->HostFree(hostPtr);
    TIMESTAMP_END(aclrtFreeHost);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceSynchronize()
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->DeviceSynchronize();
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclFreeWithDevSync(void* devPtr)
{
    const aclError error = AclDeviceSynchronize();
    if (error != ACL_SUCCESS) {
        RT_LOG(RT_LOG_ERROR, "Device synchronize failed, result=%d", error);
        return error;
    }
    return AclFree(devPtr);
}

aclError AclMemGetInfoEx(aclrtMemAttr attr, rtMemInfoType_t executionType, size_t* free, size_t* total)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtGetMemInfo);
    const rtError_t error = apiInstance->MemGetInfoEx(attr, executionType, free, total);
    TIMESTAMP_END(aclrtGetMemInfo);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclGetMemUsageInfo(int32_t deviceId, rtMemUsageInfo_t* memUsageInfo, size_t inputNum, size_t* outputNum)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->GetMemUsageInfo(deviceId, memUsageInfo, inputNum, outputNum);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclCheckMemType(void** addrList, uint32_t size, uint32_t memType, uint32_t* checkResult, uint32_t reserve)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->CheckMemType(addrList, size, memType, checkResult, reserve);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemcpy(
    void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind kind, rtMemcpyKind_t executionKind)
{
    if (count == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to copy memory, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemcpy);
    const rtError_t error = apiInstance->MemCopySync(dst, destMax, src, count, kind, executionKind, INVALID_CHECK_KIND);
    TIMESTAMP_END(aclrtMemcpy);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemset(void* devPtr, uint64_t maxCount, int32_t value, uint64_t count)
{
    if (count == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to set memory, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemset);
    const rtError_t error = apiInstance->MemSetSync(devPtr, maxCount, value, count);
    TIMESTAMP_END(aclrtMemset);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemcpy2d(
    void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
    aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind)
{
    if (IsZeroSizeMemcpy2d(width, height)) {
        RT_LOG(RT_LOG_INFO, "width or height is 0, no need to copy memory 2d, just return success.");
        return ACL_SUCCESS;
    }

    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    const rtError_t error = apiInstance->MemCopy2DSync(dst, dpitch, src, spitch, width, height, aclKind, executionKind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemcpy2dAsync(
    void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
    aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind, aclrtStream stream)
{
    if (IsZeroSizeMemcpy2d(width, height)) {
        return ACL_SUCCESS;
    }

    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtStream_t stm = stream;
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);

    const rtError_t error =
        apiInstance->MemCopy2DAsync(dst, dpitch, src, spitch, width, height, aclKind, executionKind, exeStream);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError ReportAclMemcpyError(const rtError_t error, const char_t* const apiName)
{
    const std::string errorStr = RT_GET_ERRDESC(error);
    RT_LOG(RT_LOG_ERROR, "%s", errorStr.c_str());
    ErrorMessageUtils::FuncErrorReason(error, apiName);
    RT_LOG_FLUSH();
    return GetRtExtErrCodeAndSetGlobalErr(error);
}

aclError AclMemcpyAsync(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t count, const aclrtMemcpyKind kind,
    const rtMemcpyKind_t executionKind, const aclrtStream stream)
{
    if (count == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to copy memory async, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    constexpr const char_t* apiName = "aclrtMemcpyAsync";
    Stream* exeStream = nullptr;
    const rtError_t ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    TIMESTAMP_BEGIN(aclrtMemcpyAsync);
    const rtError_t error = apiInstance->MemcpyAsync(dst, destMax, src, count, kind, executionKind, exeStream);
    TIMESTAMP_END(aclrtMemcpyAsync);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, ReportAclMemcpyError(error, apiName));
    return ACL_SUCCESS;
}

aclError AclMemcpyAsyncEx(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t count, const aclrtMemcpyKind kind,
    const rtMemcpyKind_t executionKind, const aclrtStream stream, rtMemcpyConfig_t* const config)
{
    if (count == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to copy memory async ex, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    constexpr const char_t* apiName = "aclrtMemcpyAsyncWithCondition";
    Stream* exeStream = nullptr;
    const rtError_t ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    TIMESTAMP_BEGIN(aclrtMemcpyAsyncWithCondition);
    const rtError_t error =
        apiInstance->MemcpyAsync(dst, destMax, src, count, kind, executionKind, exeStream, nullptr, config);
    TIMESTAMP_END(aclrtMemcpyAsyncWithCondition);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, ReportAclMemcpyError(error, apiName));
    return ACL_SUCCESS;
}

aclError AclGetMemcpyDescSize(const aclrtMemcpyKind kind, const rtMemcpyKind executionKind, size_t* const descSize)
{
    constexpr const char_t* apiName = "aclrtGetMemcpyDescSize";
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    if (!rtInstance->ChipIsHaveStars()) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support %s.", static_cast<int32_t>(rtInstance->GetChipType()),
            apiName);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    if (executionKind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE) {
        RT_LOG(
            RT_LOG_WARNING, "Kind should be " RT_ENUM_LOG_FORMAT("%d") ", but now is " RT_ENUM_LOG_FORMAT("%d") ".",
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE),
                AclApiMemcpyKindToString(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), AclApiMemcpyKindToString(kind)));
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    if (unlikely(descSize == nullptr)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1004, apiName, "descSize");
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    DevProperties properties;
    const rtError_t error = GET_DEV_PROPERTIES(rtInstance->GetChipType(), properties);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, ReportAclMemcpyError(error, apiName));
    *descSize = properties.memcpyDescriptorSize;
    return ACL_SUCCESS;
}

aclError AclMemcpyAsyncWithDesc(
    void* const desc, const aclrtMemcpyKind kind, const rtMemcpyKind executionKind, const aclrtStream stream)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    constexpr const char_t* apiName = "aclrtMemcpyAsyncWithDesc";
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    if (!rtInstance->ChipIsHaveStars()) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support %s.", static_cast<int32_t>(rtInstance->GetChipType()),
            apiName);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    AclApi* const api = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(api);
    Stream* exeStream = nullptr;
    const rtError_t ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    TIMESTAMP_BEGIN(aclrtMemcpyAsyncWithDesc);
    const rtError_t error = api->MemcpyAsyncWithDesc(desc, exeStream, kind, executionKind);
    TIMESTAMP_END(aclrtMemcpyAsyncWithDesc);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, ReportAclMemcpyError(error, apiName));
    return ACL_SUCCESS;
}
} // namespace cce::runtime
