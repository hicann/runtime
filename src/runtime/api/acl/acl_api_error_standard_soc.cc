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

#include <algorithm>
#include <cinttypes>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "acl/acl_api_enum_log.hpp"
#include "api.hpp"
#include "api_enum_log.hpp"
#include "capture_model_utils.hpp"
#include "context.hpp"
#include "device.hpp"
#include "enum_desc.hpp"
#include "error_message_manage.hpp"
#include "npu_driver.hpp"
#include "runtime.hpp"
#include "stream.hpp"

namespace cce {
namespace runtime {

namespace {

static inline bool contains(const std::vector<rtMemcpyKind_t>& kinds, rtMemcpyKind_t kind)
{
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

static std::string allowed_list_to_string(const std::vector<rtMemcpyKind_t>& kinds)
{
    if (kinds.empty()) {
        return "{}";
    }
    std::ostringstream oss;
    for (size_t index = 0; index < kinds.size(); ++index) {
        if (index > 0U) {
            if (index + 1U == kinds.size()) {
                oss << " or ";
            } else {
                oss << ", ";
            }
        }
        const rtMemcpyKind_t kind = kinds[index];
        oss << RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"), RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), RtMemcpyKindToString(kind)));
    }
    return oss.str();
}

class MemcpyKindKey {
public:
    rtMemLocationType src;
    rtMemLocationType dst;
};

static bool operator==(MemcpyKindKey lhs, MemcpyKindKey rhs) noexcept
{
    return lhs.src == rhs.src && lhs.dst == rhs.dst;
}

class MemcpyKindKeyHash {
public:
    std::size_t operator()(MemcpyKindKey key) const noexcept
    {
        return (static_cast<std::size_t>(key.src) << 8U) | static_cast<std::size_t>(key.dst);
    }
};

class MemcpyKindReviseRule {
public:
    rtMemcpyKind_t expectKind;
    std::vector<rtMemcpyKind_t> allowedKinds;
    rtMemcpyKind_t defaultKind;

    MemcpyKindReviseRule(
        rtMemcpyKind_t expectKind_, const std::vector<rtMemcpyKind_t>& allowedKinds_, rtMemcpyKind_t defaultKind_)
        : expectKind(expectKind_), allowedKinds(allowedKinds_), defaultKind(defaultKind_)
    {}
};

static const std::unordered_map<MemcpyKindKey, MemcpyKindReviseRule, MemcpyKindKeyHash> MemcpyKindReviseMap = {
    {{RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_DEVICE}, {RT_MEMCPY_HOST_TO_DEVICE, {}, RT_MEMCPY_HOST_TO_DEVICE}},
    {{RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_HOST}, {RT_MEMCPY_DEVICE_TO_HOST, {}, RT_MEMCPY_DEVICE_TO_HOST}},
    {{RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST}, {RT_MEMCPY_HOST_TO_HOST, {}, RT_MEMCPY_HOST_TO_HOST}},
    {{RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE}, {RT_MEMCPY_DEVICE_TO_DEVICE, {}, RT_MEMCPY_DEVICE_TO_DEVICE}},
    {{RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_DEVICE},
     {RT_MEMCPY_RESERVED, {RT_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_DEVICE_TO_DEVICE}, RT_MEMCPY_HOST_TO_DEVICE}},
    {{RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_UNREGISTERED},
     {RT_MEMCPY_RESERVED, {RT_MEMCPY_DEVICE_TO_HOST, RT_MEMCPY_DEVICE_TO_DEVICE}, RT_MEMCPY_DEVICE_TO_HOST}},
    {{RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_UNREGISTERED},
     {RT_MEMCPY_RESERVED, {RT_MEMCPY_HOST_TO_HOST, RT_MEMCPY_HOST_TO_DEVICE}, RT_MEMCPY_HOST_TO_HOST}},
    {{RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_HOST},
     {RT_MEMCPY_RESERVED, {RT_MEMCPY_HOST_TO_HOST, RT_MEMCPY_DEVICE_TO_HOST}, RT_MEMCPY_HOST_TO_HOST}},
    {{RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_UNREGISTERED},
     {RT_MEMCPY_RESERVED,
      {RT_MEMCPY_HOST_TO_HOST, RT_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_DEVICE_TO_HOST, RT_MEMCPY_DEVICE_TO_DEVICE},
      RT_MEMCPY_HOST_TO_HOST}}};

static bool JudgeIsInvolvePageableMemory(
    bool checkKind, const rtMemcpyKind_t kind, rtMemLocationType srcLocationType, rtMemLocationType dstLocationType)
{
    if (checkKind && (kind != RT_MEMCPY_HOST_TO_HOST) && (kind != RT_MEMCPY_DEVICE_TO_DEVICE) &&
        (kind != RT_MEMCPY_ADDR_DEVICE_TO_DEVICE) &&
        ((srcLocationType == RT_MEMORY_LOC_UNREGISTERED) || (dstLocationType == RT_MEMORY_LOC_UNREGISTERED))) {
        return true;
    }

    return false;
}

} // namespace

rtError_t AclApiErrorDecorator::MemCopy2DCheckParam(
    const void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
    const uint64_t height, const rtMemcpyKind_t executionKind, const aclrtMemcpyKind aclKind) const
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        src, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        height == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", height,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        dpitch == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", dpitch,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        spitch == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", spitch,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        width == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", width,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        width > dpitch, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", width,
        "less than or equal to dpitch");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        width > spitch, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", width,
        "less than or equal to spitch");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        height > RT_MAX_MEMCPY2D_HEIGHT, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters",
        height, "less than or equal to " + std::to_string(RT_MAX_MEMCPY2D_HEIGHT));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        width > RT_MAX_MEMCPY2D_WIDTH, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters",
        width, "less than or equal to " + std::to_string(RT_MAX_MEMCPY2D_WIDTH));
    COND_RETURN_WARN(
        (executionKind != RT_MEMCPY_DEFAULT) && (executionKind != RT_MEMCPY_HOST_TO_DEVICE) &&
            (executionKind != RT_MEMCPY_DEVICE_TO_HOST) && (executionKind != RT_MEMCPY_DEVICE_TO_DEVICE),
        RT_ERROR_FEATURE_NOT_SUPPORT,
        "Only " RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT(
            "%d") ", or " RT_ENUM_LOG_FORMAT("%d") " are supported, input kind=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_HOST_TO_DEVICE), AclApiMemcpyKindToString(ACL_MEMCPY_HOST_TO_DEVICE)),
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_HOST), AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_HOST)),
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_DEVICE), AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_DEVICE)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(ACL_MEMCPY_DEFAULT), AclApiMemcpyKindToString(ACL_MEMCPY_DEFAULT)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)));
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::GetLocationType(
    const void* const src, const void* const dst, rtMemLocationType& srcLocationType,
    rtMemLocationType& srcRealLocation, rtMemLocationType& dstLocationType, rtMemLocationType& dstRealLocation) const
{
    rtError_t error = RT_ERROR_NONE;
    Context* curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    NULL_PTR_RETURN_MSG(curCtx->Device_(), RT_ERROR_DEVICE_NULL);

    error = curCtx->Device_()->Driver_()->PtrGetRealLocation(src, srcLocationType, srcRealLocation);
    if (error == RT_ERROR_NONE) {
        error = curCtx->Device_()->Driver_()->PtrGetRealLocation(dst, dstLocationType, dstRealLocation);
    }
    return error;
}

rtError_t AclApiErrorDecorator::MemcpyKindAutoCorrect(
    const rtMemLocationType srcLocationType, const rtMemLocationType dstLocationType, rtMemcpyKind_t* kind,
    const aclrtMemcpyKind aclKind) const
{
    if (*kind != RT_MEMCPY_HOST_TO_HOST && *kind != RT_MEMCPY_HOST_TO_DEVICE && *kind != RT_MEMCPY_DEVICE_TO_HOST &&
        *kind != RT_MEMCPY_DEVICE_TO_DEVICE && *kind != RT_MEMCPY_DEFAULT) {
        return RT_ERROR_NONE;
    }

    MemcpyKindKey key{srcLocationType, dstLocationType};
    auto it = MemcpyKindReviseMap.find(key);
    if (it == MemcpyKindReviseMap.end()) {
        RT_LOG(
            RT_LOG_INFO,
            "undefined memory combination, aclKind=" RT_ENUM_LOG_FORMAT("%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT(
                "%d") ", srcLocation=%s, dstLocation=%s.",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(*kind), RtMemcpyKindToString(*kind)),
            MemLocationTypeToString(srcLocationType).c_str(), MemLocationTypeToString(dstLocationType).c_str());
        return RT_ERROR_NONE;
    }

    const MemcpyKindReviseRule& rule = it->second;
    if (rule.expectKind != RT_MEMCPY_RESERVED) {
        if (*kind != rule.expectKind) {
            RT_LOG(
                RT_LOG_INFO,
                "aclKind=" RT_ENUM_LOG_FORMAT("%d") ", executionRtKind changed from " RT_ENUM_LOG_FORMAT(
                    "%d") " to correctedRtKind=" RT_ENUM_LOG_FORMAT("%d") ".",
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(*kind), RtMemcpyKindToString(*kind)),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(rule.expectKind), RtMemcpyKindToString(rule.expectKind)));
            *kind = rule.expectKind;
        }
        return RT_ERROR_NONE;
    }

    if (*kind == RT_MEMCPY_DEFAULT) {
        RT_LOG(
            RT_LOG_INFO,
            "aclKind=" RT_ENUM_LOG_FORMAT("%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT(
                "%d") ", correctedRtKind=" RT_ENUM_LOG_FORMAT("%d") ".",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(*kind), RtMemcpyKindToString(*kind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(rule.defaultKind), RtMemcpyKindToString(rule.defaultKind)));
        *kind = rule.defaultKind;
        return RT_ERROR_NONE;
    }
    if (contains(rule.allowedKinds, *kind)) {
        return RT_ERROR_NONE;
    }

    std::string expected = allowed_list_to_string(rule.allowedKinds);
    RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
        ErrorCode::EE1003, "Checking the memory copy kind",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind))),
        "kind",
        RtFmtMsg(
            "%s when the source location is %s and the destination location is %s", expected.c_str(),
            MemLocationTypeToString(srcLocationType).c_str(), MemLocationTypeToString(dstLocationType).c_str()));
    return RT_ERROR_INVALID_VALUE;
}

rtError_t AclApiErrorDecorator::MemcpyAsyncCheckLocation(
    bool checkKind, rtMemcpyKind_t& copyKind, const void* const src, const void* const dst,
    bool isUserRequireToCheckPinnedMem, bool& isD2HorH2DInvolvePageableMemory, const aclrtMemcpyKind aclKind) const
{
    Context* curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    NULL_PTR_RETURN_MSG(curCtx->Device_(), RT_ERROR_DEVICE_NULL);
    const bool isSupportUserMem = curCtx->Device_()->IsSupportUserMem();
    if (!isSupportUserMem) {
        if (isUserRequireToCheckPinnedMem) {
            COND_RETURN_AND_MSG_OUTER(
                true, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006,
                "Checking pinned memory for asynchronous memory copy", "Pinned memory checking",
                "The driver does not support querying the pinning status of host memory.");
        } else {
            RT_LOG(RT_LOG_INFO, "GET_USER_MALLOC_ATTR is not supported. Continue.");
            return RT_ERROR_NONE;
        }
    }

    rtError_t error = RT_ERROR_NONE;
    const rtMemcpyKind_t kind = copyKind;
    rtMemLocationType srcLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType srcRealLocation = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstRealLocation = RT_MEMORY_LOC_MAX;
    error = GetLocationType(src, dst, srcLocationType, srcRealLocation, dstLocationType, dstRealLocation);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, error != RT_ERROR_NONE, error, "GetLocationType Failed, retCode=%#x, src=%p, dst=%p",
        static_cast<uint32_t>(error), src, dst);

    const uint32_t runMode = curCtx->Device_()->Driver_()->GetRunMode();
    if ((checkKind) && (runMode == RT_RUN_MODE_ONLINE)) {
        COND_RETURN_AND_MSG_OUTER(
            (copyKind == RT_MEMCPY_ADDR_DEVICE_TO_DEVICE) &&
                ((srcLocationType != RT_MEMORY_LOC_DEVICE) || (dstLocationType != RT_MEMORY_LOC_DEVICE)),
            RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Checking kind and location for asynchronous memory copy",
            "kind",
            RtFmtMsg(
                "Input ACL kind is " RT_ENUM_LOG_FORMAT("%d") ", but execution kind " RT_ENUM_LOG_FORMAT(
                    "%d") " requires both source and destination to be device memory",
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(copyKind), RtMemcpyKindToString(copyKind))));
        error = MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &copyKind, aclKind);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }

    isD2HorH2DInvolvePageableMemory =
        JudgeIsInvolvePageableMemory(checkKind, copyKind, srcLocationType, dstLocationType);
    RT_LOG(
        RT_LOG_INFO,
        "aclKind=" RT_ENUM_LOG_FORMAT("%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT(
            "%d") ", checkKind=%d, correctedRtKind=" RT_ENUM_LOG_FORMAT("%d") ", srcLocType=%s, srcRealLocType=%s, "
                                                                              "dstLocType=%s, dstRealLocType=%s, "
                                                                              "isSupportUserMem=%d, "
                                                                              "isInvolvePageableMemory=%d.",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), RtMemcpyKindToString(kind)), checkKind,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(copyKind), RtMemcpyKindToString(copyKind)),
        MemLocationTypeToString(srcLocationType).c_str(), MemLocationTypeToString(srcRealLocation).c_str(),
        MemLocationTypeToString(dstLocationType).c_str(), MemLocationTypeToString(dstRealLocation).c_str(),
        isSupportUserMem, isD2HorH2DInvolvePageableMemory);
    return error;
}

rtError_t AclApiErrorDecorator::StreamSynchronize(Stream* const stm, const int32_t timeout)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (timeout < -1) || (timeout == 0), RT_ERROR_INVALID_VALUE, "Synchronizing a stream", timeout,
        "greater than or equal to -1 and not equal to 0");

    COND_RETURN_AND_MSG_OUTER(
        ((stm != nullptr) && (stm->IsCapturing())), RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016,
        "Synchronizing a stream",
        RtFmtMsg("Stream (stream_id=%d) during the capture stage is not supported", stm->Id_()));

    if ((stm != nullptr) &&
        ((stm->Flags() & (RT_STREAM_AICPU | RT_STREAM_CP_PROCESS_USE | RT_STREAM_PERSISTENT)) != 0U)) {
        const uint32_t deviceId = (stm->Device_() != nullptr) ? stm->Device_()->Id_() : UINT32_MAX;
        RT_LOG(
            RT_LOG_EVENT, "stream synchronize return, device_id=%u, stream_id=%d, stream_flag=%d.", deviceId,
            stm->Id_(), stm->Flags());
        return RT_ERROR_NONE;
    }

    int32_t streamId = 0;
    if (stm != nullptr) {
        streamId = stm->Id_();
    }
    RT_LOG(RT_LOG_DEBUG, "stream synchronize entry, stream_id=%d, timeout=%dms.", streamId, timeout);

    const rtError_t error = impl_->StreamSynchronize(stm, timeout);
    if ((error != RT_ERROR_END_OF_SEQUENCE) && (error != RT_ERROR_MODEL_ABORT_NORMAL) &&
        (error != RT_ERROR_TSFW_AICORE_OVER_FLOW_FAIL) && (error != RT_ERROR_TSFW_AIVEC_OVER_FLOW_FAIL) &&
        (error != RT_ERROR_TSFW_AICPU_OVER_FLOW_FAIL) && (error != RT_ERROR_TSFW_SDMA_OVER_FLOW_FAIL)) {
#ifndef CFG_DEV_PLATFORM_PC
        ERROR_RETURN(error, "Stream synchronize failed, stream_id=%d, timeout=%dms.", streamId, timeout);
#else
        return error;
#endif
    }

    RT_LOG(RT_LOG_INFO, "stream synchronize exit, stream_id=%d, result=0x%x", streamId, error);
    return error;
}

rtError_t AclApiErrorDecorator::MemCopy2DSync(
    void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
    const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind)
{
    rtError_t error = MemCopy2DCheckParam(dst, dpitch, src, spitch, width, height, executionKind, aclKind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, error);
    ERROR_RETURN(error, "check memcpy2d param failure, retCode=%#x.", static_cast<uint32_t>(error));
    COND_RETURN_WARN(
        (executionKind != RT_MEMCPY_DEFAULT) && (executionKind != RT_MEMCPY_HOST_TO_DEVICE) &&
            (executionKind != RT_MEMCPY_DEVICE_TO_HOST),
        RT_ERROR_FEATURE_NOT_SUPPORT,
        "Only " RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") ", or " RT_ENUM_LOG_FORMAT(
            "%d") " are supported, input kind=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_HOST_TO_DEVICE), AclApiMemcpyKindToString(ACL_MEMCPY_HOST_TO_DEVICE)),
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_HOST), AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_HOST)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(ACL_MEMCPY_DEFAULT), AclApiMemcpyKindToString(ACL_MEMCPY_DEFAULT)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)));

    rtMemcpyKind_t correctedRtKind = executionKind;
    rtMemLocationType srcLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType srcRealLocation = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstRealLocation = RT_MEMORY_LOC_MAX;
    error = GetLocationType(src, dst, srcLocationType, srcRealLocation, dstLocationType, dstRealLocation);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, error != RT_ERROR_NONE, error, "GetLocationType Failed, retCode=%#x, src=%p, dst=%p",
        static_cast<uint32_t>(error), src, dst);

    error = MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &correctedRtKind, aclKind);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    COND_PROC_RETURN_AND_MSG_OUTER(
        (correctedRtKind != RT_MEMCPY_HOST_TO_DEVICE) && (correctedRtKind != RT_MEMCPY_DEVICE_TO_HOST),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        RT_LOG(
            RT_LOG_ERROR, "srcLocType=%s, srcRealLocType=%s, dstLocType=%s, dstRealLocType=%s.",
            MemLocationTypeToString(srcLocationType).c_str(), MemLocationTypeToString(srcRealLocation).c_str(),
            MemLocationTypeToString(dstLocationType).c_str(), MemLocationTypeToString(dstRealLocation).c_str()),
        "Synchronous 2D memory copy task", "kind",
        RtFmtMsg(
            "Only " RT_ENUM_LOG_FORMAT("%d") " or " RT_ENUM_LOG_FORMAT(
                "%d") " is supported. "
                      "Input kind is " RT_ENUM_LOG_FORMAT("%d") ", executionRtKind is " RT_ENUM_LOG_FORMAT(
                          "%d") ", correctedRtKind is " RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_HOST_TO_DEVICE), AclApiMemcpyKindToString(ACL_MEMCPY_HOST_TO_DEVICE)),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_HOST), AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_HOST)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(correctedRtKind), RtMemcpyKindToString(correctedRtKind))));

    error = impl_->MemCopy2DSync(dst, dpitch, src, spitch, width, height, correctedRtKind);
    ERROR_RETURN(
        error,
        "Memcpy2d sync failed, dpitch=%" PRIu64 ", spitch=%" PRIu64 ", width=%" PRIu64 ", height=%" PRIu64
        ", aclKind=" RT_ENUM_LOG_FORMAT("%d") ", correctedRtKind=" RT_ENUM_LOG_FORMAT("%d") ".",
        dpitch, spitch, width, height,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(correctedRtKind), RtMemcpyKindToString(correctedRtKind)));
    return error;
}

rtError_t AclApiErrorDecorator::MemCopy2DAsync(
    void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
    const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind, Stream* const stream)
{
    Stream* const curStream = Runtime::Instance()->GetCurStream(stream);
    if (curStream == nullptr) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1004, "Asynchronous 2D memory copy", "stream");
        return RT_ERROR_INVALID_VALUE;
    }
    rtError_t error = MemCopy2DCheckParam(dst, dpitch, src, spitch, width, height, executionKind, aclKind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, error);
    ERROR_RETURN(error, "check memcpy2d param failure, retCode=%#x.", static_cast<uint32_t>(error));

    rtMemcpyKind_t correctedRtKind = executionKind;
    bool isD2HorH2DInvolvePageableMemory = false;
    error = MemcpyAsyncCheckLocation(true, correctedRtKind, src, dst, false, isD2HorH2DInvolvePageableMemory, aclKind);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "MemcpyAsync check src or dst location failed, stream_id=%d.", curStream->Id_());
    COND_RETURN_AND_MSG_OUTER(
        (correctedRtKind != RT_MEMCPY_HOST_TO_DEVICE) && (correctedRtKind != RT_MEMCPY_DEVICE_TO_HOST) &&
            (correctedRtKind != RT_MEMCPY_DEVICE_TO_DEVICE),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Asynchronous 2D memory copy", "kind",
        RtFmtMsg(
            "Only " RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") ", or " RT_ENUM_LOG_FORMAT(
                "%d") " is supported. Input kind is " RT_ENUM_LOG_FORMAT("%d") ", executionRtKind "
                                                                               "is " RT_ENUM_LOG_FORMAT(
                                                                                   "%d") ", "
                                                                                         "correcte"
                                                                                         "dRtKind "
                                                                                         "is"
                                                                                         " " RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_HOST_TO_DEVICE), AclApiMemcpyKindToString(ACL_MEMCPY_HOST_TO_DEVICE)),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_HOST), AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_HOST)),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_DEVICE),
                AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_DEVICE)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(correctedRtKind), RtMemcpyKindToString(correctedRtKind))));
    COND_RETURN_WARN(
        (correctedRtKind != RT_MEMCPY_HOST_TO_DEVICE) && (correctedRtKind != RT_MEMCPY_DEVICE_TO_HOST) &&
            (correctedRtKind != RT_MEMCPY_DEVICE_TO_DEVICE),
        RT_ERROR_FEATURE_NOT_SUPPORT,
        "Only " RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") ", or " RT_ENUM_LOG_FORMAT(
            "%d") " are supported",
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_HOST_TO_DEVICE), AclApiMemcpyKindToString(ACL_MEMCPY_HOST_TO_DEVICE)),
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_HOST), AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_HOST)),
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_DEVICE_TO_DEVICE), AclApiMemcpyKindToString(ACL_MEMCPY_DEVICE_TO_DEVICE)));
    COND_RETURN_WARN(
        IsUbDmaWithSubModel(stream, executionKind, src, dst), RT_ERROR_FEATURE_NOT_SUPPORT,
        "stream belongs to sub ACL Graph, does not support asynchronous memory copy.");

    if (isD2HorH2DInvolvePageableMemory) {
        COND_RETURN_AND_MSG_OUTER(
            curStream->IsCapturing(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1016, "Asynchronous 2D memory copy task",
            "The pageable memory copy task does not support graph capture");
        error = StreamSynchronize(curStream, -1);
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "StreamSynchronize failed, stream_id=%d.", curStream->Id_());
        error = impl_->MemCopy2DSync(dst, dpitch, src, spitch, width, height, correctedRtKind);
        error = (error == RT_ERROR_STREAM_CAPTURE_MODE_NOT_SUPPORT) ? RT_ERROR_STREAM_CAPTURE_MODE_BLOCK_ASYNC : error;
        COND_RETURN_AND_MSG_OUTER(
            error == RT_ERROR_STREAM_CAPTURE_MODE_BLOCK_ASYNC, error, ErrorCode::EE1016, "Asynchronous 2D memory copy",
            "The operation was converted to a synchronous operation, which is not permitted while the stream is "
            "capturing unless the capture mode is relaxed");
    } else {
        error = impl_->MemCopy2DAsync(dst, dpitch, src, spitch, width, height, curStream, correctedRtKind);
    }

    ERROR_RETURN(
        error,
        "Memcpy2d async failed, dpitch=%" PRIu64 ", spitch=%" PRIu64 ", width=%" PRIu64 ", height=%" PRIu64
        ", aclKind=" RT_ENUM_LOG_FORMAT("%d") ", correctedRtKind=" RT_ENUM_LOG_FORMAT(
            "%d") ", isInvolvePageableMemory=%d.",
        dpitch, spitch, width, height,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(correctedRtKind), RtMemcpyKindToString(correctedRtKind)),
        isD2HorH2DInvolvePageableMemory);
    return error;
}

rtError_t AclApiErrorDecorator::GetAvailEventNum(uint32_t* const eventCount)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        eventCount, RT_ERROR_INVALID_VALUE, "Querying the number of available events on the current device");
    const rtError_t error = impl_->GetAvailEventNum(eventCount);
    ERROR_RETURN(error, "Query event num failed.");
    return error;
}

rtError_t AclApiErrorDecorator::DeviceGetStreamPriorityRange(
    int32_t* const leastPriority, int32_t* const greatestPriority)
{
    if (leastPriority == nullptr && greatestPriority == nullptr) {
        RT_LOG(RT_LOG_INFO, "Both leastPriority and greatestPriority are null. No values returned");
    }
    return impl_->DeviceGetStreamPriorityRange(leastPriority, greatestPriority);
}

rtError_t AclApiErrorDecorator::GetFreeStreamNum(uint32_t* const streamCount)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        streamCount, RT_ERROR_INVALID_VALUE, "Obtaining the number of idle streams on the current device");
    const rtError_t error = impl_->GetFreeStreamNum(streamCount);
    ERROR_RETURN(error, "Get free stream failed.");
    return error;
}

} // namespace runtime
} // namespace cce
