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
#include "global_state_manager.hpp"
#include "runtime.hpp"

namespace cce::runtime {

aclError AclMemcpyAsyncWithOffset(
    void** const dst, const uint64_t destMax, const uint64_t dstDataOffset, const void** const src,
    const uint64_t count, const uint64_t srcDataOffset, const aclrtMemcpyKind kind, const rtMemcpyKind executionKind,
    const aclrtStream stream)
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
