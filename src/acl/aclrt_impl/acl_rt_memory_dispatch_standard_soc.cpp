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
#include "api_c.h"
#include "api.hpp"
#include "api_handle_guard.h"
#include "api_host_memory.hpp"
#include "base.hpp"
#include "global_state_manager.hpp"
#include "runtime.hpp"

namespace cce::runtime {
TIMESTAMP_EXTERN(aclrtMallocWithCfg);
TIMESTAMP_EXTERN(aclrtMallocHost);
TIMESTAMP_EXTERN(aclrtMallocHostWithCfg);
TIMESTAMP_EXTERN(aclrtHostRegister);
TIMESTAMP_EXTERN(aclrtHostRegisterV2);
TIMESTAMP_EXTERN(aclrtHostGetDevicePointer);
TIMESTAMP_EXTERN(aclrtHostUnregister);
TIMESTAMP_EXTERN(aclrtHostMemMapCapabilities);

aclError AclMemAlloc(
    void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, rtMallocAdvise advise, const aclrtMallocConfig* cfg)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMallocWithCfg);
    const rtError_t error = apiInstance->DevMalloc(devPtr, size, policy, advise, cfg);
    TIMESTAMP_END(aclrtMallocWithCfg);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMallocHost(void** hostPtr, uint64_t size, uint16_t moduleId)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMallocHost);
    const rtError_t error = apiInstance->HostMalloc(hostPtr, size, moduleId);
    TIMESTAMP_END(aclrtMallocHost);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMallocHostWithCfg(void** ptr, uint64_t size, const aclrtMallocConfig* cfg)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMallocHostWithCfg);
    const rtError_t error = apiInstance->HostMallocWithCfg(ptr, size, reinterpret_cast<const rtMallocConfig_t*>(cfg));
    TIMESTAMP_END(aclrtMallocHostWithCfg);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclHostRegister(void* ptr, uint64_t size, aclrtHostRegisterType type, void** devPtr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtHostRegister);
    const rtError_t error = apiInstance->HostRegister(ptr, size, static_cast<rtHostRegisterType>(type), devPtr);
    TIMESTAMP_END(aclrtHostRegister);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclHostRegisterV2(void* ptr, uint64_t size, uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtHostRegisterV2);
    const rtError_t error = apiInstance->HostRegisterV2(ptr, size, flag);
    TIMESTAMP_END(aclrtHostRegisterV2);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclHostGetDevicePointer(void* pHost, void** pDevice, uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtHostGetDevicePointer);
    const rtError_t error = apiInstance->HostGetDevicePointer(pHost, pDevice, flag);
    TIMESTAMP_END(aclrtHostGetDevicePointer);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclHostGetDevicePointerAddrRange(aclrtAddrRange* addrRange, uint32_t* count)
{
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error =
        apiInstance->HostGetDevicePointerAddrRange(reinterpret_cast<rtAddrRange*>(addrRange), count);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclHostUnregister(void* ptr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtHostUnregister);
    const rtError_t error = apiInstance->HostUnregister(ptr);
    TIMESTAMP_END(aclrtHostUnregister);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclHostMemMapCapabilities(uint32_t deviceId, aclrtHacType hacType, aclrtHostMemMapCapability* capabilities)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiHostMemory* const apiInstance = ApiHostMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtHostMemMapCapabilities);
    const rtError_t error = apiInstance->HostMemMapCapabilities(
        deviceId, static_cast<rtHacType>(hacType), reinterpret_cast<rtHostMemMapCapability*>(capabilities));
    TIMESTAMP_END(aclrtHostMemMapCapabilities);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclFreeHostWithDevSync(void* hostPtr)
{
    const aclError error = AclDeviceSynchronize();
    if (error != ACL_SUCCESS) {
        RT_LOG(RT_LOG_ERROR, "Device synchronize failed, result=%d", error);
        return error;
    }
    return AclFreeHost(hostPtr);
}

aclError AclMemcpyAsyncWithOffset(
    void** dst, uint64_t destMax, uint64_t dstDataOffset, const void** src, uint64_t count, uint64_t srcDataOffset,
    aclrtMemcpyKind kind, rtMemcpyKind executionKind, aclrtStream stream)
{
    if (count == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to copy memory async with offset, just return success.");
        return ACL_SUCCESS;
    }
    constexpr const char_t* apiName = "aclrtMemcpyAsyncWithOffset";
    [[maybe_unused]] constexpr aclrtMemcpyKind expectedKind = ACL_MEMCPY_INNER_DEVICE_TO_DEVICE;
    if (unlikely(executionKind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, apiName,
            RtFmtMsg(
                RT_ENUM_LOG_FORMAT("%d"),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), AclApiMemcpyKindToString(kind))),
            "kind",
            RtFmtMsg(
                RT_ENUM_LOG_FORMAT("%d"),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(expectedKind), AclApiMemcpyKindToString(expectedKind))));
        const std::string& errorStr = RT_GET_ERRDESC(RT_ERROR_INVALID_VALUE);
        RT_LOG(RT_LOG_ERROR, "%s", errorStr.c_str());
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_MEMCPY_D2D_BY_OFFSET)) {
        RT_LOG(
            RT_LOG_WARNING,
            "chip type(%d) does not support device-to-device offset copies for aclrtMemcpyAsyncWithOffset.",
            static_cast<int32_t>(chipType));
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    Stream* exeStream = nullptr;
    const rtError_t ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    rtD2DAddrCfgInfo_t addrCfgInfo = {};
    addrCfgInfo.dstOffset = dstDataOffset;
    addrCfgInfo.srcOffset = srcDataOffset;
    const rtError_t error = apiInstance->MemcpyAsync(
        RtPtrToPtr<void*>(dst), destMax, RtPtrToPtr<void*>(src), count, kind, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE,
        exeStream, &addrCfgInfo);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, ReportAclMemcpyError(error, apiName));
    return ACL_SUCCESS;
}
} // namespace cce::runtime
