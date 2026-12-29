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

#include <algorithm>
#include "acl/acl_api.hpp"
#include "acl/acl_api_enum_log.hpp"
#include "api_c.h"
#include "api.hpp"
#include "api_ipc_memory.hpp"
#include "api_vmm.hpp"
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
TIMESTAMP_EXTERN(aclrtMemRegisterUbSegment);
TIMESTAMP_EXTERN(aclrtMemcpyBatch);
TIMESTAMP_EXTERN(aclrtMemcpyBatchAsync);
TIMESTAMP_EXTERN(aclrtMemsetD32);
TIMESTAMP_EXTERN(aclrtMemsetD32Async);
TIMESTAMP_EXTERN(aclrtSetMemcpyDesc);
TIMESTAMP_EXTERN(aclrtMemcpyAsyncWithDesc);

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

aclError AclMemcpyAsyncWithDesc(void* desc, aclrtMemcpyKind kind, rtMemcpyKind executionKind, aclrtStream stream)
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
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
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

aclError AclDeviceGetBareTgid(uint32_t* pid)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->DeviceGetBareTgid(pid);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclIpcMemGetExportKey(const void* devPtr, size_t size, char* key, uint32_t len, uint64_t flags)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiIpcMemory* const apiInstance = ApiIpcMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->IpcSetMemoryName(devPtr, static_cast<uint64_t>(size), key, len, flags);
    COND_RETURN_WITH_NOLOG(
        (error == RT_ERROR_FEATURE_NOT_SUPPORT) || (error == RT_ERROR_DRV_NOT_SUPPORT),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclIpcMemClose(const char* key)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_IPC_MEMORY)) {
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support aclrtIpcMemClose.", static_cast<int32_t>(chipType));
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }

    ApiIpcMemory* const apiInstance = ApiIpcMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->IpcCloseMemoryByName(key);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclIpcMemImportByKey(void** devPtr, const char* key, uint64_t flags)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiIpcMemory* const apiInstance = ApiIpcMemory::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->IpcOpenMemory(devPtr, key, flags);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}
aclError AclReserveMemAddress(void** virPtr, size_t size, size_t alignment, void* expectPtr, uint64_t flags)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->ReserveMemAddress(virPtr, size, alignment, expectPtr, flags);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclReleaseMemAddress(void* virPtr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->ReleaseMemAddress(virPtr);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMallocPhysical(rtDrvMemHandle* handle, size_t size, rtDrvMemProp_t* prop, uint64_t flags)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MallocPhysical(handle, size, prop, flags);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, GetRtExtErrCodeAndSetGlobalErr(error));
    return ACL_SUCCESS;
}

aclError AclFreePhysical(rtDrvMemHandle handle)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->FreePhysical(handle);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMapMem(void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MapMem(virPtr, size, offset, handle, flags);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclUnmapMem(void* virPtr)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->UnmapMem(virPtr);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemMapNoAccess(void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemMapNoAccess(virPtr, size, offset, handle, flags);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemSetAccess(void* virPtr, size_t size, rtMemAccessDesc* desc, size_t count)
{
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemSetAccess(virPtr, size, desc, count);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemGetAccess(void* virPtr, rtMemLocation* location, uint64_t* flag)
{
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemGetAccess(virPtr, location, flag);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemRetainAllocationHandle(void* virPtr, rtDrvMemHandle* handle)
{
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemRetainAllocationHandle(virPtr, handle);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemGetAllocationPropertiesFromHandle(rtDrvMemHandle handle, rtDrvMemProp_t* prop)
{
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemGetAllocationPropertiesFromHandle(handle, prop);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemGetAddressRange(void* ptr, void** pbase, size_t* psize)
{
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemGetAddressRange(ptr, pbase, psize);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemGetAllocationGranularity(rtDrvMemProp_t* prop, rtDrvMemGranularityOptions option, size_t* granularity)
{
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->GetAllocationGranularity(prop, option, granularity);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemExportToShareableHandle(
    rtDrvMemHandle handle, rtDrvMemHandleType handleType, uint64_t flags, uint64_t* shareableHandle)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->ExportToShareableHandle(handle, handleType, flags, shareableHandle);
    COND_RETURN_WITH_NOLOG(
        error == RT_ERROR_FEATURE_NOT_SUPPORT || error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemExportToShareableHandleV2(
    rtDrvMemHandle handle, aclrtMemSharedHandleType shareType, uint64_t flags, void* shareableHandle)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->ExportToShareableHandleV2(
        handle, static_cast<rtMemSharedHandleType>(shareType), flags, shareableHandle);
    COND_RETURN_WITH_NOLOG(
        error == RT_ERROR_FEATURE_NOT_SUPPORT || error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemImportFromShareableHandle(uint64_t shareableHandle, int32_t deviceId, rtDrvMemHandle* handle)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->ImportFromShareableHandle(shareableHandle, deviceId, handle);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemImportFromShareableHandleV2(
    const void* shareableHandle, aclrtMemSharedHandleType shareType, uint64_t flags, int32_t deviceId,
    rtDrvMemHandle* handle)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->ImportFromShareableHandleV2(
        shareableHandle, static_cast<rtMemSharedHandleType>(shareType), flags, deviceId, handle);
    COND_RETURN_WITH_NOLOG(
        error == RT_ERROR_FEATURE_NOT_SUPPORT || error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemSetPidToShareableHandle(uint64_t shareableHandle, int32_t* pid, uint32_t pidNum)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->SetPidToShareableHandle(shareableHandle, pid, pidNum);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemSetPidToShareableHandleV2(
    const void* shareableHandle, aclrtMemSharedHandleType shareType, int32_t* pid, uint32_t pidNum)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->SetPidToShareableHandleV2(
        shareableHandle, static_cast<rtMemSharedHandleType>(shareType), pid, pidNum);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemMapSelectedLink(void* virPtrDst, size_t size, void* virPtrSrc, uint32_t linkIdx)
{
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemMapSelectedLink(virPtrDst, size, virPtrSrc, linkIdx);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_LINK_TYPE_NOT_SUPPORTED, ACL_ERROR_RT_LINK_TYPE_NOT_SUPPORTED);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemMapSetLink(rtDrvMemHandle handle, aclrtMemLinkType adviceLink)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    ApiVmm* const apiInstance = ApiVmm::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemMapSetLink(handle, static_cast<rtMemLinkType>(adviceLink));
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_LINK_TYPE_NOT_SUPPORTED, ACL_ERROR_RT_LINK_TYPE_NOT_SUPPORTED);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemRegisterUbSegment(void* addr, size_t size)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemRegisterUbSegment);
    const rtError_t error = apiInstance->MemRegisterUbSegment(addr, size);
    TIMESTAMP_END(aclrtMemRegisterUbSegment);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemGetHandleForAddressRange(
    void* ptr, size_t size, aclrtMemRangeHandleType handleType, uint64_t flags, void* handle)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemGetHandleForAddressRange(ptr, size, handleType, flags, handle);
    COND_RETURN_WITH_NOLOG(
        error == RT_ERROR_FEATURE_NOT_SUPPORT || error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemcpyBatch(
    void** dsts, void** srcs, size_t* sizes, size_t numBatches, rtMemcpyBatchAttr* attrs, size_t* attrsIndexes,
    size_t numAttrs, size_t* failIndex, const char_t* apiName)
{
    if (unlikely(sizes == nullptr)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1004, apiName, "sizes");
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    if (unlikely(numBatches == 0U)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1003, apiName, numBatches, "numBatches", "greater than 0");
        const std::string& errorStr = RT_GET_ERRDESC(RT_ERROR_INVALID_VALUE);
        RT_LOG(RT_LOG_ERROR, "%s", errorStr.c_str());
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    if (std::all_of(sizes, sizes + numBatches, [](const size_t size) { return size == 0U; })) {
        RT_LOG(RT_LOG_INFO, "All sizes are 0, no need to copy memory batch, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_MEMORY_BATCH_COPY)) {
        RT_LOG(RT_LOG_WARNING, "Chip type(%d) does not support %s.", chipType, apiName);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemcpyBatch);
    const rtError_t error =
        apiInstance->MemcpyBatch(dsts, srcs, sizes, numBatches, attrs, attrsIndexes, numAttrs, failIndex);
    TIMESTAMP_END(aclrtMemcpyBatch);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemcpyBatchAsync(
    void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t numBatches,
    const rtMemcpyBatchAttr* attrs, const size_t* attrsIndexes, size_t numAttrs, size_t* failIndex, aclrtStream stream,
    const char_t* apiName)
{
    if (unlikely(sizes == nullptr)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1004, apiName, "sizes");
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    if (unlikely(numBatches == 0U)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1003, apiName, numBatches, "numBatches", "greater than 0");
        const std::string& errorStr = RT_GET_ERRDESC(RT_ERROR_INVALID_VALUE);
        RT_LOG(RT_LOG_ERROR, "%s", errorStr.c_str());
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    if (std::all_of(sizes, sizes + numBatches, [](const size_t size) { return size == 0U; })) {
        RT_LOG(RT_LOG_INFO, "All sizes are 0, no need to copy memory batch async, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_TASK_MEMORY_BATCH_COPY)) {
        RT_LOG(RT_LOG_WARNING, "Chip type(%d) does not support %s.", chipType, apiName);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    Stream* exeStream = nullptr;
    const rtError_t ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    TIMESTAMP_BEGIN(aclrtMemcpyBatchAsync);
    const rtError_t error = apiInstance->MemcpyBatchAsync(
        dsts, destMaxs, srcs, sizes, numBatches, attrs, attrsIndexes, numAttrs, failIndex, exeStream);
    TIMESTAMP_END(aclrtMemcpyBatchAsync);
    COND_RETURN_WITH_NOLOG(
        (error == RT_ERROR_DRV_NOT_SUPPORT) || (error == RT_ERROR_FEATURE_NOT_SUPPORT),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemsetD32(void* ptr, uint64_t memSize, uint32_t value, uint64_t N)
{
    if (N == 0U) {
        RT_LOG(RT_LOG_INFO, "N is 0, no need to set memory, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemsetD32);
    const rtError_t error = apiInstance->MemsetD32(ptr, memSize, value, N);
    TIMESTAMP_END(aclrtMemsetD32);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclMemsetD32Async(void* ptr, uint64_t memSize, uint32_t value, uint64_t N, aclrtStream stream)
{
    if (N == 0U) {
        RT_LOG(RT_LOG_INFO, "N is 0, no need to set memory async, just return success.");
        return ACL_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    constexpr const char_t* apiName = "aclrtMemsetD32Async";
    Stream* exeStream = nullptr;
    const rtError_t ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMemsetD32Async);
    const rtError_t error = apiInstance->MemsetD32Async(ptr, memSize, value, N, exeStream);
    TIMESTAMP_END(aclrtMemsetD32Async);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclLaunchReduceAsyncTask(
    const rtReduceInfo_t* reduceInfo, aclrtReduceKind aclKind, aclDataType aclType, aclrtStream stream,
    const void* reserve)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    constexpr const char_t* apiName = "aclrtReduceAsync";
    if (unlikely(reserve != nullptr)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1003, apiName, reserve, "reserve", "nullptr");
        const std::string& errorStr = RT_GET_ERRDESC(RT_ERROR_INVALID_VALUE);
        RT_LOG(RT_LOG_ERROR, "%s", errorStr.c_str());
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    if (unlikely(reduceInfo == nullptr)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1004, apiName, "reduceInfo");
        RT_LOG_FLUSH();
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    DevProperties properties;
    const rtError_t error = GET_DEV_PROPERTIES(rtInstance->GetChipType(), properties);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "GetDevProperties failed, chip type=%d.",
        static_cast<int32_t>(rtInstance->GetChipType()));
    Stream* exeStream = nullptr;
    if (properties.reduceOverflow == ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCE_V2_ID ||
        properties.reduceOverflow == ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCV2_SUPPORT_DC) {
        void* overflowAddr = nullptr;
        rtError_t ret = apiInstance->CtxGetOverflowAddr(&overflowAddr);
        ERROR_RETURN_WITH_EXT_ERRCODE(ret);
        ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
        COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
        ret = apiInstance->ReduceAsyncV2(
            reduceInfo->dst, reduceInfo->src, reduceInfo->count, aclKind, aclType, reduceInfo->kind, reduceInfo->type,
            exeStream, overflowAddr);
        ERROR_RETURN_WITH_EXT_ERRCODE(ret);
        return ACL_SUCCESS;
    }

    const rtError_t ret = ValidateStreamHandleForApi(stream, exeStream, apiName);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    const rtError_t reduceRet = apiInstance->ReduceAsync(
        reduceInfo->dst, reduceInfo->src, reduceInfo->count, aclKind, aclType, reduceInfo->kind, reduceInfo->type,
        exeStream);
    ERROR_RETURN_WITH_EXT_ERRCODE(reduceRet);
    return ACL_SUCCESS;
}

aclError AclSetMemcpyDesc(
    void* desc, aclrtMemcpyKind aclKind, rtMemcpyKind executionKind, const void* srcAddr, const void* dstAddr,
    size_t count, rtMemcpyConfig_t* config)
{
    constexpr const char_t* apiName = "aclrtSetMemcpyDesc";
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    if (!rtInstance->ChipIsHaveStars()) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support %s.", static_cast<int32_t>(rtInstance->GetChipType()),
            apiName);
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_FEATURE_NOT_SUPPORT);
    }
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtSetMemcpyDesc);
    const rtError_t error = apiInstance->SetMemcpyDesc(desc, srcAddr, dstAddr, count, aclKind, executionKind, config);
    TIMESTAMP_END(aclrtSetMemcpyDesc);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

} // namespace cce::runtime
