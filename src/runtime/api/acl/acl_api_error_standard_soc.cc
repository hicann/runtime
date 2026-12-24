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
#include <string>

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

static bool IsCombinedMallocPolicy(const aclrtMemMallocPolicy policy)
{
    constexpr uint32_t bandwidthMask =
        static_cast<uint32_t>(ACL_MEM_TYPE_LOW_BAND_WIDTH) | static_cast<uint32_t>(ACL_MEM_TYPE_HIGH_BAND_WIDTH);
    constexpr uint32_t flagMask = bandwidthMask | static_cast<uint32_t>(ACL_MEM_ACCESS_USER_SPACE_READONLY);
    const uint32_t value = static_cast<uint32_t>(policy);
    const uint32_t pagePolicy = value & ~flagMask;
    const uint32_t bandwidth = value & bandwidthMask;
    if ((pagePolicy > ACL_MEM_MALLOC_HUGE1G_ONLY_P2P) || (bandwidth == bandwidthMask)) {
        return false;
    }
    return ((pagePolicy != 0U) && ((value & flagMask) != 0U)) ||
           ((bandwidth != 0U) && ((value & static_cast<uint32_t>(ACL_MEM_ACCESS_USER_SPACE_READONLY)) != 0U));
}

} // namespace

rtError_t AclApiErrorDecorator::DevMalloc(
    void** const devPtr, const uint64_t size, const aclrtMemMallocPolicy policy, const rtMallocAdvise advise,
    const aclrtMallocConfig* const cfg)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(devPtr, RT_ERROR_INVALID_VALUE, "Allocating device memory");
    Runtime* const rtInstance = Runtime::Instance();
    NULL_PTR_RETURN_MSG(rtInstance, RT_ERROR_INSTANCE_NULL);

    if (cfg != nullptr) {
        NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(cfg->attrs, RT_ERROR_INVALID_VALUE, "Allocating device memory");
    }
    const rtError_t error = impl_->DevMalloc(
        devPtr, size, static_cast<rtMallocPolicy>(policy), advise, reinterpret_cast<const rtMallocConfig_t*>(cfg));
    if (IsCombinedMallocPolicy(policy)) {
        RT_LOG(
            RT_LOG_INFO, "device malloc, size=%" PRIu64 "(bytes), start ptr=0x%" PRIx64 ", end ptr=0x%" PRIx64, size,
            RtPtrToValue(*devPtr), RtPtrToValue(*devPtr) + size);
    } else {
        RT_LOG(
            RT_LOG_INFO,
            "device malloc, size=%" PRIu64 "(bytes), "
            "policy=" RT_ENUM_LOG_FORMAT("%d") ", start ptr=0x%" PRIx64 ", end ptr=0x%" PRIx64,
            size, RT_ENUM_LOG_VALUE(static_cast<int32_t>(policy), AclApiMemMallocPolicyToString(policy)),
            RtPtrToValue(*devPtr), RtPtrToValue(*devPtr) + size);
    }
    return error;
}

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
