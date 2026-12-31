/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl/acl_api_error.hpp"
#include "base.hpp"

namespace cce {
namespace runtime {

rtError_t AclApiErrorDecorator::DevMalloc(
    void** const devPtr, const uint64_t size, const aclrtMemMallocPolicy policy, const rtMallocAdvise advise,
    const aclrtMallocConfig* const cfg)
{
    UNUSED(devPtr);
    UNUSED(size);
    UNUSED(policy);
    UNUSED(advise);
    UNUSED(cfg);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemCopy2DSync(
    void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
    const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind)
{
    UNUSED(dst);
    UNUSED(dpitch);
    UNUSED(src);
    UNUSED(spitch);
    UNUSED(width);
    UNUSED(height);
    UNUSED(aclKind);
    UNUSED(executionKind);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemCopy2DAsync(
    void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
    const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind, Stream* const stream)
{
    UNUSED(dst);
    UNUSED(dpitch);
    UNUSED(src);
    UNUSED(spitch);
    UNUSED(width);
    UNUSED(height);
    UNUSED(aclKind);
    UNUSED(executionKind);
    UNUSED(stream);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceGetBareTgid(uint32_t* pid)
{
    UNUSED(pid);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemRegisterUbSegment(void* addr, size_t size)
{
    UNUSED(addr);
    UNUSED(size);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemGetHandleForAddressRange(
    void* ptr, size_t size, aclrtMemRangeHandleType handleType, uint64_t flags, void* handle)
{
    UNUSED(ptr);
    UNUSED(size);
    UNUSED(handleType);
    UNUSED(flags);
    UNUSED(handle);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemcpyBatch(
    void** dsts, void** srcs, size_t* sizes, size_t numBatches, rtMemcpyBatchAttr* attrs, size_t* attrsIndexes,
    size_t numAttrs, size_t* failIndex)
{
    UNUSED(dsts);
    UNUSED(srcs);
    UNUSED(sizes);
    UNUSED(numBatches);
    UNUSED(attrs);
    UNUSED(attrsIndexes);
    UNUSED(numAttrs);
    UNUSED(failIndex);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemcpyBatchAsync(
    void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t numBatches,
    const rtMemcpyBatchAttr* attrs, const size_t* attrsIndexes, size_t numAttrs, size_t* failIndex, Stream* stm)
{
    UNUSED(dsts);
    UNUSED(destMaxs);
    UNUSED(srcs);
    UNUSED(sizes);
    UNUSED(numBatches);
    UNUSED(attrs);
    UNUSED(attrsIndexes);
    UNUSED(numAttrs);
    UNUSED(failIndex);
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemsetD32(void* ptr, uint64_t memSize, uint32_t value, uint64_t N)
{
    UNUSED(ptr);
    UNUSED(memSize);
    UNUSED(value);
    UNUSED(N);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemsetD32Async(void* ptr, uint64_t memSize, uint32_t value, uint64_t N, Stream* stm)
{
    UNUSED(ptr);
    UNUSED(memSize);
    UNUSED(value);
    UNUSED(N);
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::SetMemcpyDesc(
    void* desc, const void* srcAddr, const void* dstAddr, size_t count, aclrtMemcpyKind aclKind,
    rtMemcpyKind executionKind, rtMemcpyConfig_t* config)
{
    UNUSED(desc);
    UNUSED(srcAddr);
    UNUSED(dstAddr);
    UNUSED(count);
    UNUSED(aclKind);
    UNUSED(executionKind);
    UNUSED(config);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::MemcpyAsyncWithDesc(
    void* desc, Stream* stm, aclrtMemcpyKind aclKind, rtMemcpyKind executionKind)
{
    UNUSED(desc);
    UNUSED(stm);
    UNUSED(aclKind);
    UNUSED(executionKind);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::ReduceAsync(
    void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
    rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm)
{
    UNUSED(dst);
    UNUSED(src);
    UNUSED(count);
    UNUSED(aclKind);
    UNUSED(aclType);
    UNUSED(executionKind);
    UNUSED(executionType);
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::ReduceAsyncV2(
    void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
    rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm, void* overflowAddr)
{
    UNUSED(dst);
    UNUSED(src);
    UNUSED(count);
    UNUSED(aclKind);
    UNUSED(aclType);
    UNUSED(executionKind);
    UNUSED(executionType);
    UNUSED(stm);
    UNUSED(overflowAddr);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::CtxGetOverflowAddr(void** overflowAddr)
{
    UNUSED(overflowAddr);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceGetLimit(
    const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, uint32_t* const value)
{
    UNUSED(limit);
    UNUSED(executionLimit);
    UNUSED(value);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceSetLimit(
    const int32_t deviceId, const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, const uint32_t value)
{
    UNUSED(deviceId);
    UNUSED(limit);
    UNUSED(executionLimit);
    UNUSED(value);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceGetSuspendConfig(const int32_t deviceId, rtDeviceSuspendConfig* const config)
{
    UNUSED(deviceId);
    UNUSED(config);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceSetSuspendConfig(
    const int32_t deviceId, const aclrtDeviceSuspendMode mode, const rtDeviceSuspendConfig* const config)
{
    UNUSED(deviceId);
    UNUSED(mode);
    UNUSED(config);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceL2CacheFlush() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t AclApiErrorDecorator::DeviceResumeExecution(const int32_t deviceId, const uint32_t flag)
{
    UNUSED(deviceId);
    UNUSED(flag);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceSuspendExecution(const int32_t deviceId, const uint32_t flag)
{
    UNUSED(deviceId);
    UNUSED(flag);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceTaskAbort(const int32_t deviceId, const uint32_t timeout)
{
    UNUSED(deviceId);
    UNUSED(timeout);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

} // namespace runtime
} // namespace cce
