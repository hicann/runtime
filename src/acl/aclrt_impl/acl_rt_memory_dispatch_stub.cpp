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
#include "base.hpp"

namespace cce::runtime {
aclError AclMemcpyAsyncWithOffset(
    void** const dst, const uint64_t destMax, const uint64_t dstDataOffset, const void** const src,
    const uint64_t count, const uint64_t srcDataOffset, const aclrtMemcpyKind kind, const rtMemcpyKind executionKind,
    const aclrtStream stream)
{
    UNUSED(dst);
    UNUSED(destMax);
    UNUSED(dstDataOffset);
    UNUSED(src);
    UNUSED(count);
    UNUSED(srcDataOffset);
    UNUSED(kind);
    UNUSED(executionKind);
    UNUSED(stream);
    return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
}
} // namespace cce::runtime
