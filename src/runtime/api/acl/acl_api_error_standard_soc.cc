/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "dev_info_manage.h"
#include "acl/acl_api_error.hpp"

#include <cinttypes>
#include <iterator>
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
#include "memcpy_c.hpp"
#include "runtime.hpp"
#include "stream.hpp"
#include "utils.h"

namespace cce {
namespace runtime {

namespace {

constexpr uint32_t TASK_ABORT_TIMEOUT_MAX = (36 * 60 * 1000U); // 36min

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

[[maybe_unused]] std::string FormatReduceDataTypes()
{
    constexpr aclDataType types[] = {ACL_FLOAT, ACL_FLOAT16, ACL_INT16, ACL_INT4,   ACL_INT8,
                                     ACL_INT32, ACL_BF16,    ACL_UINT8, ACL_UINT16, ACL_UINT32};
    std::string result;
    for (size_t i = 0; i < std::size(types); ++i) {
        if (i != 0U) {
            result += (i + 1U == std::size(types)) ? " or " : ", ";
        }
        const aclDataType type = types[i];
        result += RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"), RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), AclApiDataTypeToString(type)));
    }
    return result;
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

rtError_t AclApiErrorDecorator::DeviceGetBareTgid(uint32_t* pid)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(pid, RT_ERROR_INVALID_VALUE, "Obtaining the ID of the current process");
    return impl_->DeviceGetBareTgid(pid);
}

rtError_t AclApiErrorDecorator::MemRegisterUbSegment(void* addr, size_t size)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(addr, RT_ERROR_INVALID_VALUE, "Registering a UB memory segment");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(size, "Registering a UB memory segment");
    const rtError_t error = impl_->MemRegisterUbSegment(addr, size);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, error);
    ERROR_RETURN(
        error, "Register UB memory segment failed, addr=%p, size=%zu bytes, retCode=%#x.", addr, size,
        static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::MemGetHandleForAddressRange(
    void* ptr, size_t size, aclrtMemRangeHandleType handleType, uint64_t flags, void* handle)
{
    constexpr auto dmaBufType = ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD;
    const uint32_t typeValue = static_cast<uint32_t>(handleType);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        typeValue != static_cast<uint32_t>(dmaBufType), RT_ERROR_INVALID_VALUE, "DMA-BUF file descriptor export",
        RtFmtMsg(RT_ENUM_LOG_FORMAT("%u"), RT_ENUM_LOG_VALUE(typeValue, AclApiMemRangeHandleTypeToString(handleType))),
        "handleType",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%u"),
            RT_ENUM_LOG_VALUE(static_cast<uint32_t>(dmaBufType), AclApiMemRangeHandleTypeToString(dmaBufType))));
    return impl_->MemGetHandleForAddressRange(ptr, size, static_cast<rtMemRangeHandleType>(handleType), flags, handle);
}

rtError_t AclApiErrorDecorator::MemcpyBatch(
    void** dsts, void** srcs, size_t* sizes, size_t numBatches, rtMemcpyBatchAttr* attrs, size_t* attrsIndexes,
    size_t numAttrs, size_t* failIndex)
{
    SetFailIndex(failIndex, SIZE_MAX);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dsts, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(srcs, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(sizes, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(numBatches, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrs, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrsIndexes, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(numAttrs, "Batch synchronous memory copy");
    COND_RETURN_AND_MSG_OUTER(
        (numAttrs > numBatches), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Batch synchronous memory copy",
        "numAttrs or numBatches",
        RtFmtMsg(
            "Parameter numAttrs %zu should be less than or equal to parameter numBatches %zu", numAttrs, numBatches));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (numBatches > static_cast<size_t>(DEVMM_MEMCPY_BATCH_MAX_COUNT)), RT_ERROR_INVALID_VALUE,
        "Batch synchronous memory copy", numBatches,
        "less than or equal to " + std::to_string(static_cast<size_t>(DEVMM_MEMCPY_BATCH_MAX_COUNT)));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (attrsIndexes[0] != 0U), RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy", attrsIndexes[0], "0");
    for (size_t i = 1U; i < numAttrs; i++) {
        COND_RETURN_AND_MSG_OUTER(
            (attrsIndexes[i] <= attrsIndexes[i - 1U]), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Batch synchronous memory copy", RtFmtMsg("attrsIndexes[%zu] or attrsIndexes[%zu]", i, i - 1U),
            RtFmtMsg(
                "Each entry in attrsIndexes must be greater than the previous entry. Parameter attrsIndexes[%zu] is "
                "%zu, and "
                "attrsIndexes[%zu] is %zu",
                i, attrsIndexes[i], i - 1U, attrsIndexes[i - 1U]));
        COND_RETURN_AND_MSG_OUTER(
            (attrsIndexes[i] >= numBatches), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Batch synchronous memory copy",
            RtFmtMsg("attrsIndexes[%zu] or numBatches", i),
            RtFmtMsg(
                "Each entry in attrsIndexes must be less than the parameter numBatches. Parameter attrsIndexes[%zu] is "
                "%zu, and "
                "numBatches is %zu",
                i, attrsIndexes[i], numBatches));
    }

    const rtError_t error = impl_->MemcpyBatch(dsts, srcs, sizes, numBatches, attrs, attrsIndexes, numAttrs, failIndex);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_DRV_NOT_SUPPORT), error, "MemcpyBatch failed, retCode=%#x",
        static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::MemcpyBatchAsync(
    void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t numBatches,
    const rtMemcpyBatchAttr* attrs, const size_t* attrsIndexes, size_t numAttrs, size_t* failIndex, Stream* stm)
{
    SetFailIndex(failIndex, SIZE_MAX);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dsts, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(destMaxs, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(srcs, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(sizes, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(numBatches, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrs, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrsIndexes, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(numAttrs, "Batch asynchronous memory copy");

    COND_RETURN_AND_MSG_OUTER(
        (numAttrs > numBatches), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Batch asynchronous memory copy",
        "numAttrs or numBatches",
        RtFmtMsg(
            "Parameter numAttrs %zu should be less than or equal to parameter numBatches %zu", numAttrs, numBatches));

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (attrsIndexes[0] != 0U), RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy", attrsIndexes[0], "0");
    for (size_t i = 1U; i < numAttrs; i++) {
        COND_RETURN_AND_MSG_OUTER(
            (attrsIndexes[i] <= attrsIndexes[i - 1U]), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Batch asynchronous memory copy", RtFmtMsg("attrsIndexes[%zu] or attrsIndexes[%zu]", i, i - 1U),
            RtFmtMsg(
                "Each entry in attrsIndexes must be greater than the previous entry. Parameter attrsIndexes[%zu] is "
                "%zu,"
                " and attrsIndexes[%zu] is %zu",
                i, attrsIndexes[i], i - 1U, attrsIndexes[i - 1U]));
        COND_RETURN_AND_MSG_OUTER(
            (attrsIndexes[i] >= numBatches), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Batch asynchronous memory copy", RtFmtMsg("attrsIndexes[%zu] or numBatches", i),
            RtFmtMsg(
                "Each entry in attrsIndexes must be less than the parameter numBatches. Parameter attrsIndexes[%zu] is "
                "%zu, and "
                "numBatches is %zu",
                i, attrsIndexes[i], numBatches));
    }
    COND_RETURN_WARN(
        (Runtime::Instance()->GetConnectUbFlag()) && IsStreamBindWithSubModel(stm), RT_ERROR_FEATURE_NOT_SUPPORT,
        "Asynchronous batch memory copy is not supported on a stream bound to a subgraph when UB is connected.");
    return impl_->MemcpyBatchAsync(
        dsts, destMaxs, srcs, sizes, numBatches, attrs, attrsIndexes, numAttrs, failIndex, stm);
}

rtError_t AclApiErrorDecorator::MemsetD32(void* ptr, uint64_t memSize, uint32_t value, uint64_t N)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        ptr, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value synchronously");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        N, "Setting the memory content to a specified 32-bit unsigned integer value synchronously");

    const uint64_t requiredBytes = static_cast<uint64_t>(N) * sizeof(uint32_t);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        requiredBytes > memSize, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value synchronously", N,
        RtFmtMsg("N times 4 (%" PRIu64 " bytes) must not exceed memSize (%" PRIu64 " bytes)", requiredBytes, memSize));

    const rtError_t error = impl_->MemsetD32(ptr, memSize, value, N);
    ERROR_RETURN(
        error, "MemsetD32 sync failed, ptr=%p, memSize=%" PRIu64 " bytes, value=0x%x, N=%" PRIu64 ", retCode=%#x.", ptr,
        memSize, value, N, static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::MemsetD32Async(void* ptr, uint64_t memSize, uint32_t value, uint64_t N, Stream* stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        ptr, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value asynchronously");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        N, "Setting the memory content to a specified 32-bit unsigned integer value asynchronously");

    const uint64_t requiredBytes = N * sizeof(uint32_t);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        requiredBytes > memSize, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value asynchronously", N,
        RtFmtMsg("N times 4 (%" PRIu64 " bytes) must not exceed memSize (%" PRIu64 " bytes)", requiredBytes, memSize));

    const rtError_t error = impl_->MemsetD32Async(ptr, memSize, value, N, stm);
    ERROR_RETURN(
        error,
        "MemsetD32 async failed, ptr=%p, memSize=%" PRIu64 " bytes, value=0x%x, N=%" PRIu64 ", stream=%p, retCode=%#x.",
        ptr, memSize, value, N, static_cast<void*>(stm), static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::CtxGetOverflowAddr(void** overflowAddr)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        overflowAddr, RT_ERROR_INVALID_VALUE, "Obtaining the float overflow address of the current context");
    return impl_->CtxGetOverflowAddr(overflowAddr);
}

static rtError_t GetMemcpyDescPointerAttributes(
    const void* const pointer, rtPtrAttributes_t& attributes, const char_t* const parameterName)
{
    const rtError_t error = GetPtrAttributes(pointer, &attributes);
    COND_RETURN_AND_MSG_OUTER(
        (error == RT_ERROR_INVALID_VALUE) || (error == RT_ERROR_DRV_INPUT), error, ErrorCode::EE1017,
        "Setting the memory copy descriptor", parameterName,
        "The memory location of this pointer could not be determined");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to query the memory attributes of %s, retCode=%#x.", parameterName,
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::SetMemcpyDesc(
    void* desc, const void* srcAddr, const void* dstAddr, size_t count, aclrtMemcpyKind aclKind,
    rtMemcpyKind executionKind, rtMemcpyConfig_t* config)
{
    COND_RETURN_WARN(
        (executionKind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE), RT_ERROR_FEATURE_NOT_SUPPORT,
        "aclrtSetMemcpyDesc only supports inner device-to-device copies, aclKind=" RT_ENUM_LOG_FORMAT(
            "%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), MemcpyNewKindToName(executionKind)));
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(srcAddr, RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dstAddr, RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(desc, RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor");
    COND_RETURN_AND_MSG_RESERVED_PARAM_WITH_FUNC_DESC(
        (config != nullptr), RT_ERROR_INVALID_VALUE, "config", "config is reserved parameter and must be null",
        "Setting the memory copy descriptor");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Setting the memory copy descriptor");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (count > MAX_MEMCPY_SIZE_OF_D2D), RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor",
        RtFmtMsg("%zu B", count), "count", RtFmtMsg("(0, %" PRIu64 "] B", MAX_MEMCPY_SIZE_OF_D2D));
    COND_RETURN_AND_MSG_OUTER(
        (RtPtrToValue(desc) % 64ULL) != 0ULL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Setting the memory copy descriptor", desc, "desc", "desc is not 64-byte aligned");
    rtPtrAttributes_t srcAttributes;
    rtPtrAttributes_t destAttributes;
    rtPtrAttributes_t descAttributes;
    rtError_t error = GetMemcpyDescPointerAttributes(desc, descAttributes, "desc");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = GetMemcpyDescPointerAttributes(dstAddr, destAttributes, "dstAddr");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = GetMemcpyDescPointerAttributes(srcAddr, srcAttributes, "srcAddr");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    const rtMemLocationType descLocationType = descAttributes.location.type;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        descLocationType != RT_MEMORY_LOC_DEVICE, RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(descLocationType), RtMemLocationTypeToString(descLocationType))),
        "desc memory location",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(RT_MEMORY_LOC_DEVICE), RtMemLocationTypeToString(RT_MEMORY_LOC_DEVICE))));

    COND_RETURN_AND_MSG_OUTER(
        ((destAttributes.location.id != srcAttributes.location.id) ||
         (destAttributes.location.type != RT_MEMORY_LOC_DEVICE) ||
         (srcAttributes.location.type != RT_MEMORY_LOC_DEVICE)),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Setting the memory copy descriptor", "dstAddr or srcAddr",
        RtFmtMsg(
            "DstAddr and srcAddr do not "
            "match with the kind " RT_ENUM_LOG_FORMAT("%d") ", dstAddr device_id=%" PRIu32 ", "
                                                            "srcAddr device_id=%" PRIu32
                                                            ", dstAddr type=" RT_ENUM_LOG_FORMAT(
                                                                "%d") ", srcAddr type=" RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE),
                AclApiMemcpyKindToString(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE)),
            destAttributes.location.id, srcAttributes.location.id,
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(destAttributes.location.type),
                RtMemLocationTypeToString(destAttributes.location.type)),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(srcAttributes.location.type),
                RtMemLocationTypeToString(srcAttributes.location.type))));

    error = impl_->SetMemcpyDesc(desc, srcAddr, dstAddr, count, executionKind, config);
    ERROR_RETURN(error, "Failed to set memcpy desc, retCode=%#x.", static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::MemcpyAsyncWithDesc(
    void* desc, Stream* stm, aclrtMemcpyKind aclKind, rtMemcpyKind executionKind)
{
    COND_RETURN_WARN(
        (executionKind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE), RT_ERROR_FEATURE_NOT_SUPPORT,
        "Kind should be " RT_ENUM_LOG_FORMAT("%d") ", but now is " RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE),
            AclApiMemcpyKindToString(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)));
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        desc, RT_ERROR_INVALID_VALUE, "Performing asynchronous memory copy using the memory copy descriptor");

    rtPtrAttributes_t descAttributes;
    const rtError_t error = GetPtrAttributes(desc, &descAttributes);
    COND_RETURN_AND_MSG_OUTER(
        (error == RT_ERROR_INVALID_VALUE) || (error == RT_ERROR_DRV_INPUT), error, ErrorCode::EE1017,
        "Performing asynchronous memory copy using the memory copy descriptor", "desc",
        "Ensure that desc points to valid device memory");
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Failed to get descriptor attributes, desc=%p, stream=%p, retCode=%#x.", desc,
        static_cast<void*>(stm), static_cast<uint32_t>(error));
    const rtMemLocationType descLocationType = descAttributes.location.type;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        descLocationType != RT_MEMORY_LOC_DEVICE, RT_ERROR_INVALID_VALUE,
        "Performing asynchronous memory copy using the memory copy descriptor",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(descLocationType), RtMemLocationTypeToString(descLocationType))),
        "desc memory location",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(RT_MEMORY_LOC_DEVICE), RtMemLocationTypeToString(RT_MEMORY_LOC_DEVICE))));

    rtTaskCfgInfo_t cfgInfo = {};

    return MemcpyAsyncPtr(RtPtrToPtr<rtMemcpyAddrInfo*>(desc), UINT32_MAX, UINT32_MAX, stm, &cfgInfo);
}

rtError_t AclApiErrorDecorator::MemcpyAsyncPtr(
    void* memcpyAddrInfo, uint64_t destMax, uint64_t count, Stream* stm, const rtTaskCfgInfo_t* cfgInfo) const
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memcpyAddrInfo, RT_ERROR_INVALID_VALUE,
        "Performing asynchronous memory copy using the address description on the device");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        count, "Performing asynchronous memory copy using the address description on the device");
    COND_RETURN_AND_MSG_OUTER(
        count > destMax, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Performing asynchronous memory copy using the address description on the device",
        RtFmtMsg("%" PRIu64 " B", count), "count", RtFmtMsg("(0, %" PRIu64 "] B", destMax));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (count > MAX_MEMCPY_SIZE_OF_D2D), RT_ERROR_INVALID_VALUE,
        "Performing asynchronous memory copy using the address description on the device",
        RtFmtMsg("%" PRIu64 " B", count), "count", RtFmtMsg("(0, %" PRIu64 "] B", MAX_MEMCPY_SIZE_OF_D2D));
    if ((RtPtrToValue(memcpyAddrInfo) % 64ULL) != 0ULL) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1011, "Performing asynchronous memory copy using the memory copy descriptor", memcpyAddrInfo,
            "desc", RtFmtMsg("The address must be 64-byte aligned"));
        return RT_ERROR_INVALID_VALUE;
    }
    constexpr bool isMemcpyDesc = true;
    const rtError_t error = impl_->MemcpyAsyncPtr(memcpyAddrInfo, destMax, count, stm, cfgInfo, isMemcpyDesc);
    ERROR_RETURN(
        error, "Memcpy async with descriptor failed, stream=%p, desc=%p, retCode=%#x.", static_cast<void*>(stm),
        memcpyAddrInfo, static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::ReduceAsync(
    void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
    rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        src, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Asynchronously performing the Reduce operation");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (executionKind >= RT_RECUDE_KIND_END) || (executionKind < RT_MEMCPY_SDMA_AUTOMATIC_ADD), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d") " (executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ")",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiReduceKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtRecudeKindToString(executionKind))),
        "kind",
        RtFmtMsg(
            "[" RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") "]",
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM),
                AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM)),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_RT_MEMCPY_SDMA_AUTOMATIC_EQUAL),
                AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_EQUAL))));
    COND_RETURN_AND_MSG_OUTER(
        (executionKind == RT_MEMCPY_SDMA_AUTOMATIC_ADD) && (count > MAX_MEMCPY_SIZE_OF_D2D), RT_ERROR_INVALID_VALUE,
        ErrorCode::EE1011, "Asynchronously performing the Reduce operation", RtFmtMsg("%" PRIu64 " B", count), "count",
        RtFmtMsg(
            "If parameter kind equals " RT_ENUM_LOG_FORMAT("%d") ", the range of parameter count should be (0, "
                                                                 "%" PRIu64 "] B",
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM),
                AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM)),
            MAX_MEMCPY_SIZE_OF_D2D));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (executionType >= RT_DATA_TYPE_END) || (executionType < RT_DATA_TYPE_FP32), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d") " (executionRtType=" RT_ENUM_LOG_FORMAT("%d") ")",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclType), AclApiDataTypeToString(aclType)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionType), RtDataTypeToString(executionType))),
        "type", FormatReduceDataTypes());

    const rtError_t error = impl_->ReduceAsync(dst, src, count, executionKind, executionType, stm, nullptr);
    ERROR_RETURN(
        error, "Reduce async failed, count=%" PRIu64 " bytes, kind=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.", count,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiReduceKindToString(aclKind)),
        static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::ReduceAsyncV2(
    void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
    rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm, void* overflowAddr)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        src, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        overflowAddr, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Asynchronously performing the Reduce operation");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (executionKind != RT_MEMCPY_SDMA_AUTOMATIC_ADD), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d") " (executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ")",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiReduceKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtRecudeKindToString(executionKind))),
        "kind",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d"), RT_ENUM_LOG_VALUE(
                                          static_cast<int32_t>(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM),
                                          AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM))));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (count > MAX_MEMCPY_SIZE_OF_D2D), RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation",
        RtFmtMsg("%" PRIu64 " B", count), "count", RtFmtMsg("(0, %" PRIu64 "] B", MAX_MEMCPY_SIZE_OF_D2D));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (executionType >= RT_DATA_TYPE_END) || (executionType < RT_DATA_TYPE_FP32), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d") " (executionRtType=" RT_ENUM_LOG_FORMAT("%d") ")",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclType), AclApiDataTypeToString(aclType)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionType), RtDataTypeToString(executionType))),
        "type", FormatReduceDataTypes());

    const rtError_t error = impl_->ReduceAsyncV2(dst, src, count, executionKind, executionType, stm, overflowAddr);
    ERROR_RETURN(
        error, "Reduce async v2 failed, count=%" PRIu64 " bytes, kind=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.",
        count, RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiReduceKindToString(aclKind)),
        static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::DeviceGetLimit(
    const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, uint32_t* const value)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        value == nullptr, RT_ERROR_INVALID_VALUE, "Querying device restriction parameters", value, "non-null");
    rtError_t error = impl_->DeviceGetLimit(executionLimit, value);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_FEATURE_NOT_SUPPORT), error,
        "Device get limit failed, limit=" RT_ENUM_LOG_FORMAT("%d") ", executionRtLimit=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(limit), AclApiDeviceLimitToString(limit)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionLimit), RtLimitTypeToString(executionLimit)));
    return error;
}

rtError_t AclApiErrorDecorator::DeviceSetLimit(
    const int32_t deviceId, const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, const uint32_t value)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (deviceId < 0) || (deviceId >= static_cast<int32_t>(RT_MAX_DEV_NUM)), RT_ERROR_INVALID_VALUE,
        "Setting device restriction parameters", deviceId, "[0, " + std::to_string(RT_MAX_DEV_NUM) + ")");
    int32_t realDeviceId;
    rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
        static_cast<uint32_t>(deviceId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", deviceId);
    error = impl_->DeviceSetLimit(realDeviceId, executionLimit, value);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_FEATURE_NOT_SUPPORT), error,
        "Device set limit failed, device_id=%d, limit=" RT_ENUM_LOG_FORMAT(
            "%d") ", executionRtLimit=" RT_ENUM_LOG_FORMAT("%d") ", value=%u.",
        deviceId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(limit), AclApiDeviceLimitToString(limit)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionLimit), RtLimitTypeToString(executionLimit)), value);
    return error;
}

rtError_t AclApiErrorDecorator::DeviceGetSuspendConfig(const int32_t deviceId, rtDeviceSuspendConfig* const config)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "querying the device suspend/resume configuration");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        config, RT_ERROR_INVALID_VALUE, "Querying the device suspend/resume configuration");
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv deviceId is invalid, deviceId=%d, drv deviceId=%u, retCode=%#x", deviceId,
        realDevId, static_cast<uint32_t>(error));
    return impl_->DeviceGetSuspendConfig(static_cast<int32_t>(realDevId), config);
}

rtError_t AclApiErrorDecorator::DeviceSetSuspendConfig(
    const int32_t deviceId, const aclrtDeviceSuspendMode mode, const rtDeviceSuspendConfig* const config)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "configuring device execution suspension and resumption");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        config, RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (config->mode != RT_DEVICE_SUSPEND_MODE_DISABLE) && (config->mode != RT_DEVICE_SUSPEND_MODE_DEVICE),
        RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d") " (executionRtMode=" RT_ENUM_LOG_FORMAT("%d") ")",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(mode), AclApiDeviceSuspendModeToString(mode)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(config->mode), RtDeviceSuspendModeToString(config->mode))),
        "config->mode",
        RtFmtMsg(
            RT_ENUM_LOG_FORMAT("%d") " or " RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_RT_DEVICE_SUSPEND_MODE_DISABLE),
                AclApiDeviceSuspendModeToString(ACL_RT_DEVICE_SUSPEND_MODE_DISABLE)),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(ACL_RT_DEVICE_SUSPEND_MODE_DEVICE),
                AclApiDeviceSuspendModeToString(ACL_RT_DEVICE_SUSPEND_MODE_DEVICE))));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        config->mode == RT_DEVICE_SUSPEND_MODE_DEVICE && config->taskInterval > MAX_DEVICE_SUSPEND_TASK_INTERVAL,
        RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption",
        RtFmtMsg("%u compute tasks", config->taskInterval), "config->taskInterval",
        RtFmtMsg("[0, %u] compute tasks (0 selects the default interval)", MAX_DEVICE_SUSPEND_TASK_INTERVAL));
    constexpr size_t reservedCount = sizeof(config->reserved) / sizeof(config->reserved[0]);
    for (size_t i = 0U; i < reservedCount; ++i) {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            config->reserved[i] != 0U, RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption",
            config->reserved[i], RtFmtMsg("config->reserved[%zu]", i), "0");
    }
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv deviceId is invalid, deviceId=%d, drv deviceId=%u, retCode=%#x", deviceId,
        realDevId, static_cast<uint32_t>(error));
    return impl_->DeviceSetSuspendConfig(static_cast<int32_t>(realDevId), config);
}

rtError_t AclApiErrorDecorator::DeviceL2CacheFlush()
{
    const rtError_t error = impl_->DeviceL2CacheFlush();
    if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
        return error;
    }
    ERROR_RETURN(error, "Flush L2 cache failed.");
    return error;
}

rtError_t AclApiErrorDecorator::DeviceResumeExecution(const int32_t deviceId, const uint32_t flag)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "resuming device execution");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        flag != 0U, RT_ERROR_INVALID_VALUE, "Resuming device execution", flag, "0");
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv deviceId is invalid, deviceId=%d, drv deviceId=%u, retCode=%#x", deviceId,
        realDevId, static_cast<uint32_t>(error));
    return impl_->DeviceResumeExecution(static_cast<int32_t>(realDevId), flag);
}

rtError_t AclApiErrorDecorator::DeviceSuspendExecution(const int32_t deviceId, const uint32_t flag)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "suspending device execution");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        flag != 0U, RT_ERROR_INVALID_VALUE, "Suspending device execution", flag, "0");
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv deviceId is invalid, deviceId=%d, drv deviceId=%u, retCode=%#x", deviceId,
        realDevId, static_cast<uint32_t>(error));
    return impl_->DeviceSuspendExecution(static_cast<int32_t>(realDevId), flag);
}

rtError_t AclApiErrorDecorator::DeviceTaskAbort(const int32_t deviceId, const uint32_t timeout)
{
    Runtime* const rt = Runtime::Instance();
    const driverType_t rawDrvType = rt->GetDriverType();
    Driver* const rawDrv = rt->driverFactory_.GetDriver(rawDrvType);
    NULL_PTR_RETURN_MSG(rawDrv, RT_ERROR_DRV_NULL);
    int32_t deviceCnt;
    int32_t realDeviceId;
    COND_RETURN_WITH_NOLOG(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DFX_FAST_RECOVER),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (timeout > TASK_ABORT_TIMEOUT_MAX), RT_ERROR_INVALID_VALUE, "Stopping all tasks running on the current device",
        RtFmtMsg("%u ms", timeout), "timeout", RtFmtMsg("[0, %u] ms", TASK_ABORT_TIMEOUT_MAX));

    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", deviceId);

    error = rawDrv->GetDeviceCount(&deviceCnt);
    ERROR_RETURN_MSG_CALL(ERR_MODULE_DRV, error, "Get device cnt failed, retCode=%#x", static_cast<uint32_t>(error));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        ((realDeviceId < 0) || (realDeviceId >= deviceCnt)), RT_ERROR_DEVICE_ID,
        "Stopping all tasks running on the current device", deviceId, "deviceId",
        RtFmtMsg("Device must map to driverDeviceId in [0, %d), actual driverDeviceId=%d", deviceCnt, realDeviceId));

    return impl_->DeviceTaskAbort(realDeviceId, timeout);
}

} // namespace runtime
} // namespace cce
