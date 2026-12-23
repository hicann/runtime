/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl_rt_soc_dispatch.h"
#include "api_c.h"
#include "heterogenous.h"
#include "platform_manager_v2.h"
#include "runtime.hpp"
#include "soc_info.h"

namespace cce::runtime {
namespace {
aclError AclGetSocVersion(char_t* const ver, const uint32_t maxLen)
{
    const Runtime* const rtInstance = Runtime::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(rtInstance);
    const std::string socName = GetSocVersionStr(RtGetHeterogenous());
    if (socName.empty()) {
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INSTANCE_VERSION);
    }
    RT_LOG(RT_LOG_DEBUG, "soc version: %s", socName.c_str());
    const errno_t rc = memcpy_s(ver, maxLen, socName.c_str(), socName.length() + 1U);
    if (rc != EOK) {
        std::stringstream ss;
        ss << std::hex << "ver=0x" << RtPtrToValue(ver) << ", src=0x" << RtPtrToValue(socName.c_str()) << std::dec
           << ", maxLen=" << maxLen << ", count=" << (socName.length() + 1U) << ".";
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1020, __func__, "memcpy_s", std::to_string(rc).c_str(), strerror(rc), ss.str().c_str());
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_SEC_HANDLE);
    }
    RT_LOG(RT_LOG_INFO, "soc version is %s", ver);
    return ACL_SUCCESS;
}
} // namespace

aclError AclGetSocSpec(const char* label, const char* key, char* val, uint32_t maxLen)
{
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(label, RT_ERROR_INVALID_VALUE);
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(key, RT_ERROR_INVALID_VALUE);
    PARAM_NULL_RETURN_ERROR_WITH_EXT_ERRCODE(val, RT_ERROR_INVALID_VALUE);
    char_t socVersion[SOC_VERSION_LEN] = {};
    const aclError error = AclGetSocVersion(socVersion, static_cast<uint32_t>(sizeof(socVersion)));
    ERROR_RETURN_WITH_EXT_ERRCODE(error);

    std::string result;
    const int32_t ret = PlatformManagerV2::Instance().GetSocSpec(socVersion, label, key, result);
    if (ret != RT_ERROR_NONE) {
        if (ret == RT_ERROR_NOT_FOUND) {
            RT_LOG(RT_LOG_WARNING, "No platform info found from GetSocSpec.");
            return ret;
        }
        RT_LOG(RT_LOG_ERROR, "Get soc spec failed, ret = %d, please check.", ret);
        return ret;
    }
    COND_RETURN_EXT_ERRCODE_AND_MSG_OUTER_WITH_PARAM(
        maxLen < (result.size() + 1U), RT_ERROR_INVALID_VALUE, maxLen,
        RtFmtMsg("greater than or equal to %zu bytes, including the terminating null byte", result.size() + 1U));
    const errno_t rtn = memcpy_s(val, maxLen, result.c_str(), result.size() + 1U);
    if (rtn != EOK) {
        std::stringstream ss;
        ss << std::hex << "val=0x" << RtPtrToValue(val) << ", src=0x" << RtPtrToValue(result.c_str()) << std::dec
           << ", maxLen=" << maxLen << ", count=" << (result.size() + 1U) << ".";
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1020, __func__, "memcpy_s", std::to_string(rtn).c_str(), strerror(rtn), ss.str().c_str());
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    return ACL_SUCCESS;
}
} // namespace cce::runtime
