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

#include <cinttypes>
#include <new>

#include "acl/acl_api_enum_log.hpp"
#include "api.hpp"
#include "api_enum_log.hpp"
#include "enum_desc.hpp"
#include "error_message_manage.hpp"
#include "runtime.hpp"

namespace cce {
namespace runtime {

rtError_t Runtime::InitAclApiErrorDecorator(Api* const apiObj)
{
    aclApi_ = new (std::nothrow) AclApiErrorDecorator(apiObj);
    if (aclApi_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(AclApiErrorDecorator), "new");
        return RT_ERROR_API_NEW;
    }
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::MemCopySync(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t count, const aclrtMemcpyKind kind,
    const rtMemcpyKind_t executionKind, const uint32_t checkKind)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dst, RT_ERROR_INVALID_VALUE, "Synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(src, RT_ERROR_INVALID_VALUE, "Synchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(destMax, "Synchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Synchronous memory copy");

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        count > destMax, RT_ERROR_INVALID_VALUE, "Synchronous memory copy", RtFmtMsg("%" PRIu64 " B", count), "count",
        RtFmtMsg("(0, %" PRIu64 "] B", destMax));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (executionKind >= RT_MEMCPY_RESERVED) || (executionKind < RT_MEMCPY_HOST_TO_HOST), RT_ERROR_INVALID_VALUE,
        "Synchronous memory copy",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"), RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), AclApiMemcpyKindToString(kind))),
        "kind",
        RtFmtMsg(
            "[" RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") "]",
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_HOST_TO_HOST), AclApiMemcpyKindToString(ACL_MEMCPY_HOST_TO_HOST)),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_HOST_TO_BUF_TO_DEVICE),
                AclApiMemcpyKindToString(ACL_MEMCPY_HOST_TO_BUF_TO_DEVICE))));
    COND_RETURN_WARN((dst == src), RT_ERROR_NONE, "The src and dst are the same, no need to copy, return.");

    const rtError_t error = impl_->MemCopySync(dst, destMax, src, count, executionKind, checkKind);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_DRV_NOT_SUPPORT), error,
        "Memory copy sync failed, count=%" PRIu64
        "B, kind=" RT_ENUM_LOG_FORMAT("%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ".",
        count, RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), AclApiMemcpyKindToString(kind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)));
    return error;
}

rtError_t AclApiErrorDecorator::MemSetSync(
    const void* const devPtr, const uint64_t maxCount, const int32_t value, const uint64_t count)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(devPtr, RT_ERROR_INVALID_VALUE, "Memory setting synchronization");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Memory setting synchronization");

    const rtError_t error = impl_->MemSetSync(devPtr, maxCount, static_cast<uint32_t>(value), count);
    ERROR_RETURN(
        error, "Memset sync failed, maxCount=%" PRIu64 ", value=%" PRId32 ", count=%" PRIu64, maxCount, value, count);
    return error;
}

} // namespace runtime
} // namespace cce
