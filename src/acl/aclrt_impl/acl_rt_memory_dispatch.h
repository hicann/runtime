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
} // namespace cce::runtime

#endif
