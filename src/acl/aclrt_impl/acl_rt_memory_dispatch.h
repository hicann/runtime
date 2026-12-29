/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCEND_RUNTIME_ACL_RT_MEMORY_DISPATCH_H_
#define ASCEND_RUNTIME_ACL_RT_MEMORY_DISPATCH_H_

#include <cstdint>
#include "acl/acl_rt.h"
#include "runtime/mem.h"

namespace cce::runtime {
inline bool IsAclMemcpyKindInRange(const aclrtMemcpyKind kind)
{
    return static_cast<uint32_t>(kind) <= static_cast<uint32_t>(ACL_MEMCPY_INTER_DEVICE_TO_DEVICE);
}

aclError AclMalloc(
    void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, uint64_t alignedSize, rtMemType_t type,
    uint16_t moduleId);
aclError AclMallocCached(
    void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, uint64_t alignedSize, rtMemType_t type,
    uint16_t moduleId);
aclError AclMemAlloc(
    void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, rtMallocAdvise advise, const aclrtMallocConfig* cfg);
aclError AclMallocHost(void** hostPtr, uint64_t size, uint16_t moduleId);
aclError AclMallocHostWithCfg(void** ptr, uint64_t size, const aclrtMallocConfig* cfg);
aclError AclPointerGetAttributes(const void* ptr, aclrtPtrAttributes* attributes);
aclError AclHostRegister(void* ptr, uint64_t size, aclrtHostRegisterType type, void** devPtr);
aclError AclHostRegisterV2(void* ptr, uint64_t size, uint32_t flag);
aclError AclHostGetDevicePointer(void* pHost, void** pDevice, uint32_t flag);
aclError AclHostGetDevicePointerAddrRange(aclrtAddrRange* addrRange, uint32_t* count);
aclError AclHostUnregister(void* ptr);
aclError AclHostMemMapCapabilities(uint32_t deviceId, aclrtHacType hacType, aclrtHostMemMapCapability* capabilities);
aclError AclFlushCache(void* devPtr, size_t size);
aclError AclInvalidCache(void* devPtr, size_t size);
aclError AclFree(void* devPtr);
aclError AclFreeHost(void* hostPtr);
aclError AclDeviceSynchronize();
aclError AclFreeWithDevSync(void* devPtr);
aclError AclFreeHostWithDevSync(void* hostPtr);
aclError AclMemGetInfoEx(aclrtMemAttr attr, rtMemInfoType_t executionType, size_t* free, size_t* total);
aclError AclGetMemUsageInfo(int32_t deviceId, rtMemUsageInfo_t* memUsageInfo, size_t inputNum, size_t* outputNum);
aclError AclCheckMemType(void** addrList, uint32_t size, uint32_t memType, uint32_t* checkResult, uint32_t reserve);
aclError AclMemsetAsync(void* devPtr, uint64_t maxCount, int32_t value, uint64_t count, aclrtStream stream);
aclError AclMemcpyBatch(
    void** dsts, void** srcs, size_t* sizes, size_t numBatches, rtMemcpyBatchAttr* attrs, size_t* attrsIndexes,
    size_t numAttrs, size_t* failIndex, const char_t* apiName);
aclError AclMemcpyBatchAsync(
    void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t numBatches,
    const rtMemcpyBatchAttr* attrs, const size_t* attrsIndexes, size_t numAttrs, size_t* failIndex, aclrtStream stream,
    const char_t* apiName);
aclError AclMemsetD32(void* ptr, uint64_t memSize, uint32_t value, uint64_t N);
aclError AclMemsetD32Async(void* ptr, uint64_t memSize, uint32_t value, uint64_t N, aclrtStream stream);
aclError AclLaunchReduceAsyncTask(
    const rtReduceInfo_t* reduceInfo, aclrtReduceKind aclKind, aclDataType aclType, aclrtStream stream,
    const void* reserve);
aclError AclSetMemcpyDesc(
    void* desc, aclrtMemcpyKind aclKind, rtMemcpyKind executionKind, const void* srcAddr, const void* dstAddr,
    size_t count, rtMemcpyConfig_t* config);

aclError AclMemcpy(
    void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind kind, rtMemcpyKind_t executionKind);
aclError AclMemset(void* devPtr, uint64_t maxCount, int32_t value, uint64_t count);
aclError AclMemcpy2d(
    void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
    aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind);
aclError AclMemcpy2dAsync(
    void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
    aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind, aclrtStream stream);
aclError ReportAclMemcpyError(rtError_t error, const char_t* apiName);
aclError AclMemcpyAsync(
    void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind kind, rtMemcpyKind_t executionKind,
    aclrtStream stream);
aclError AclMemcpyAsyncEx(
    void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind kind, rtMemcpyKind_t executionKind,
    aclrtStream stream, rtMemcpyConfig_t* config);
aclError AclGetMemcpyDescSize(aclrtMemcpyKind kind, rtMemcpyKind executionKind, size_t* descSize);
aclError AclMemcpyAsyncWithDesc(void* desc, aclrtMemcpyKind kind, rtMemcpyKind executionKind, aclrtStream stream);
aclError AclMemcpyAsyncWithOffset(
    void** dst, uint64_t destMax, uint64_t dstDataOffset, const void** src, uint64_t count, uint64_t srcDataOffset,
    aclrtMemcpyKind kind, rtMemcpyKind executionKind, aclrtStream stream);
aclError AclDeviceGetBareTgid(uint32_t* pid);
aclError AclIpcMemGetExportKey(const void* devPtr, size_t size, char* key, uint32_t len, uint64_t flags);
aclError AclIpcMemClose(const char* key);
aclError AclIpcMemImportByKey(void** devPtr, const char* key, uint64_t flags);
aclError AclGetDevice(int32_t* deviceId);
aclError AclReserveMemAddress(void** virPtr, size_t size, size_t alignment, void* expectPtr, uint64_t flags);
aclError AclReleaseMemAddress(void* virPtr);
aclError AclMallocPhysical(rtDrvMemHandle* handle, size_t size, rtDrvMemProp_t* prop, uint64_t flags);
aclError AclFreePhysical(rtDrvMemHandle handle);
aclError AclMapMem(void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags);
aclError AclUnmapMem(void* virPtr);
aclError AclMemMapNoAccess(void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags);
aclError AclMemSetAccess(void* virPtr, size_t size, rtMemAccessDesc* desc, size_t count);
aclError AclMemGetAccess(void* virPtr, rtMemLocation* location, uint64_t* flag);
aclError AclMemRetainAllocationHandle(void* virPtr, rtDrvMemHandle* handle);
aclError AclMemGetAllocationPropertiesFromHandle(rtDrvMemHandle handle, rtDrvMemProp_t* prop);
aclError AclMemGetAddressRange(void* ptr, void** pbase, size_t* psize);
aclError AclMemGetAllocationGranularity(rtDrvMemProp_t* prop, rtDrvMemGranularityOptions option, size_t* granularity);
aclError AclMemExportToShareableHandle(
    rtDrvMemHandle handle, rtDrvMemHandleType handleType, uint64_t flags, uint64_t* shareableHandle);
aclError AclMemExportToShareableHandleV2(
    rtDrvMemHandle handle, aclrtMemSharedHandleType shareType, uint64_t flags, void* shareableHandle);
aclError AclMemImportFromShareableHandle(uint64_t shareableHandle, int32_t deviceId, rtDrvMemHandle* handle);
aclError AclMemImportFromShareableHandleV2(
    const void* shareableHandle, aclrtMemSharedHandleType shareType, uint64_t flags, int32_t deviceId,
    rtDrvMemHandle* handle);
aclError AclMemSetPidToShareableHandle(uint64_t shareableHandle, int32_t* pid, uint32_t pidNum);
aclError AclMemSetPidToShareableHandleV2(
    const void* shareableHandle, aclrtMemSharedHandleType shareType, int32_t* pid, uint32_t pidNum);
aclError AclMemMapSelectedLink(void* virPtrDst, size_t size, void* virPtrSrc, uint32_t linkIdx);
aclError AclMemMapSetLink(rtDrvMemHandle handle, aclrtMemLinkType adviceLink);
aclError AclMemRegisterUbSegment(void* addr, size_t size);
aclError AclMemGetHandleForAddressRange(
    void* ptr, size_t size, aclrtMemRangeHandleType handleType, uint64_t flags, void* handle);

} // namespace cce::runtime

#endif
