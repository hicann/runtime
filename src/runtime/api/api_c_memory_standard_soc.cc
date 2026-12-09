/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "api_c.h"
#include "api.hpp"
#include "api_handle_guard.h"
#include "global_state_manager.hpp"

using namespace cce::runtime;

namespace cce {
namespace runtime {
TIMESTAMP_EXTERN(rtMemset);
} // namespace runtime
} // namespace cce

namespace {
bool IsZeroSizeMemcpy2d(const uint64_t width, const uint64_t height) { return (width == 0U) || (height == 0U); }
} // namespace

extern "C" {
VISIBILITY_DEFAULT
rtError_t rtMemset(void* devPtr, uint64_t destMax, uint32_t val, uint64_t cnt)
{
    if (cnt == 0U) {
        RT_LOG(RT_LOG_INFO, "count is 0, no need to set memory, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtMemset);
    const rtError_t error = apiInstance->MemSetSync(devPtr, destMax, val, cnt);
    TIMESTAMP_END(rtMemset);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemset(void* devPtr, uint64_t destMax, uint32_t val, uint64_t cnt)
{
    return rtMemset(devPtr, destMax, val, cnt);
}

VISIBILITY_DEFAULT
rtError_t rtMemcpy2d(
    void* dst, uint64_t dstPitch, const void* src, uint64_t srcPitch, uint64_t width, uint64_t height,
    rtMemcpyKind_t kind)
{
    if (IsZeroSizeMemcpy2d(width, height)) {
        RT_LOG(RT_LOG_INFO, "width or height is 0, no need to copy memory 2d, just return success.");
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemCopy2DSync(dst, dstPitch, src, srcPitch, width, height, kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtMemcpy2dAsync(
    void* dst, uint64_t dstPitch, const void* src, uint64_t srcPitch, uint64_t width, uint64_t height,
    rtMemcpyKind_t kind, rtStream_t stm)
{
    if (IsZeroSizeMemcpy2d(width, height)) {
        return ACL_RT_SUCCESS;
    }
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);

    const rtError_t error = apiInstance->MemCopy2DAsync(dst, dstPitch, src, srcPitch, width, height, exeStream, kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);

    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemcpy2D(rtMemcpy2DParams_t* params, rtMemcpyConfig_t* config)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(params, RT_ERROR_INVALID_VALUE);
    if (IsZeroSizeMemcpy2d(params->width, params->height)) {
        RT_LOG(RT_LOG_INFO, "width or height is 0, no need to copy memory 2d, just return success.");
        return ACL_RT_SUCCESS;
    }
    if (config != nullptr) {
        RT_LOG_OUTER_MSG_INVALID_PARAM(config, "nullptr");
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->MemCopy2DSync(
        params->dst, params->dstPitch, params->src, params->srcPitch, params->width, params->height, RT_MEMCPY_RESERVED,
        params->kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsMemcpy2DAsync(rtMemcpy2DParams_t* params, rtMemcpyConfig_t* config, rtStream_t stm)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(params, RT_ERROR_INVALID_VALUE);
    if (IsZeroSizeMemcpy2d(params->width, params->height)) {
        RT_LOG(RT_LOG_INFO, "width or height is 0, no need to copy memory 2d async, just return success.");
        return ACL_RT_SUCCESS;
    }
    if (config != nullptr) {
        RT_LOG_OUTER_MSG_INVALID_PARAM(config, "nullptr");
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }

    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(stm, Stream, exeStream);

    const rtError_t error = apiInstance->MemCopy2DAsync(
        params->dst, params->dstPitch, params->src, params->srcPitch, params->width, params->height, exeStream,
        RT_MEMCPY_RESERVED, params->kind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}
}
