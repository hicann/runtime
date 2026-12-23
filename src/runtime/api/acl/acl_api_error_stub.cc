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

rtError_t AclApiErrorDecorator::GetAvailEventNum(uint32_t* const eventCount)
{
    UNUSED(eventCount);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::DeviceGetStreamPriorityRange(
    int32_t* const leastPriority, int32_t* const greatestPriority)
{
    UNUSED(leastPriority);
    UNUSED(greatestPriority);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AclApiErrorDecorator::GetFreeStreamNum(uint32_t* const streamCount)
{
    UNUSED(streamCount);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

} // namespace runtime
} // namespace cce
