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
#include "api.hpp"
#include "api_c.h"
#include "api_handle_guard.h"
#include "global_state_manager.hpp"

namespace cce::runtime {
namespace {
bool IsZeroSizeMemcpy2d(const uint64_t width, const uint64_t height) { return (width == 0U) || (height == 0U); }
} // namespace

TIMESTAMP_EXTERN(aclrtMemcpy);
TIMESTAMP_EXTERN(aclrtMemset);

aclError AclMemcpy(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t count, const aclrtMemcpyKind kind,
    const rtMemcpyKind_t executionKind)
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

aclError AclMemset(void* const devPtr, const uint64_t maxCount, const int32_t value, const uint64_t count)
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
    void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
    const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind)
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
    void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
    const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind, const aclrtStream stream)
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
} // namespace cce::runtime
