/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "runtime/event.h"
#include "dev_info_manage.h"
#include "acl/acl_api_error.hpp"

#include <cinttypes>
#include <new>
#include <algorithm>
#include <sstream>
#include <unordered_map>
#include <vector>
#include "capture_model_utils.hpp"
#include "context.hpp"
#include "device.hpp"
#include "npu_driver.hpp"
#include "stream.hpp"
#include "task_info_struct.hpp"
#include "memcpy_c.hpp"

#include "acl/acl_api_enum_log.hpp"
#include "api.hpp"
#include "api_enum_log.hpp"
#include "enum_desc.hpp"
#include "error_message_manage.hpp"
#include "runtime.hpp"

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

rtError_t Runtime::InitAclApiErrorDecorator(Api* const apiObj)
{
    aclApi_ = new (std::nothrow) AclApiErrorDecorator(apiObj);
    if (aclApi_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(AclApiErrorDecorator), "new");
        return RT_ERROR_API_NEW;
    }
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::DevMalloc(
    void** const devPtr, const uint64_t size, const aclrtMemMallocPolicy policy, const uint64_t alignedSize,
    const rtMemType_t type, const uint16_t moduleId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(devPtr, RT_ERROR_INVALID_VALUE, "Allocating device memory");

    const uint16_t moduleIdCov = (moduleId > DEFAULT_MODULEID) ? static_cast<uint16_t>(APP) : moduleId;
    const rtError_t error = impl_->DevMalloc(devPtr, alignedSize, type, moduleIdCov);
    RT_LOG(
        RT_LOG_INFO,
        "device malloc, size=%" PRIu64
        "(bytes), policy=" RT_ENUM_LOG_FORMAT("%d") ", alignedSize=%" PRIu64
                                                    "(bytes), executionRtType=%u, moduleId=%hu, start ptr=0x%" PRIx64
                                                    ", end ptr=0x%" PRIx64,
        size, RT_ENUM_LOG_VALUE(static_cast<int32_t>(policy), AclApiMemMallocPolicyToString(policy)), alignedSize, type,
        moduleId, RtPtrToValue(*devPtr), RtPtrToValue(*devPtr) + alignedSize);
    return error;
}

rtError_t AclApiErrorDecorator::DevMallocCached(
    void** const devPtr, const uint64_t size, const aclrtMemMallocPolicy policy, const uint64_t alignedSize,
    const rtMemType_t type, const uint16_t moduleId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        devPtr, RT_ERROR_INVALID_VALUE, "Allocating device memory with the cache attribute");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        alignedSize == 0U, RT_ERROR_INVALID_VALUE, "Allocating device memory with the cache attribute", size,
        "not equal to 0");
    const uint16_t moduleIdCov = (moduleId > DEFAULT_MODULEID) ? static_cast<uint16_t>(APP) : moduleId;
    const rtError_t error = impl_->DevMallocCached(devPtr, alignedSize, type, moduleIdCov);
    ERROR_RETURN(
        error,
        "Device malloc cached failed, size=%" PRIu64
        "(bytes), policy=" RT_ENUM_LOG_FORMAT("%d") ", alignedSize=%" PRIu64 "(bytes), executionRtType=%u.",
        size, RT_ENUM_LOG_VALUE(static_cast<int32_t>(policy), AclApiMemMallocPolicyToString(policy)), alignedSize,
        type);
    RT_LOG(
        RT_LOG_INFO,
        "dev cached memory alloc success, size=%" PRIu64
        " bytes, policy=" RT_ENUM_LOG_FORMAT("%d") ", alignedSize=%" PRIu64 " bytes, executionRtType=%u.",
        size, RT_ENUM_LOG_VALUE(static_cast<int32_t>(policy), AclApiMemMallocPolicyToString(policy)), alignedSize,
        type);
    return error;
}

rtError_t AclApiErrorDecorator::PtrGetAttributes(const void* const ptr, aclrtPtrAttributes* const attributes)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attributes, RT_ERROR_INVALID_VALUE, "Obtaining memory attributes");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(ptr, RT_ERROR_INVALID_VALUE, "Obtaining memory attributes");

    const rtError_t error = impl_->PtrGetAttributes(ptr, reinterpret_cast<rtPtrAttributes_t*>(attributes));
    ERROR_RETURN(error, "Get pointer attributes failed");
    RT_LOG(
        RT_LOG_DEBUG, "get memory attribute attributes->location.type=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(attributes->location.type), AclApiMemLocationTypeToString(attributes->location.type)));
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::FlushCache(const uint64_t devPtr, const size_t size)
{
    const rtError_t error = impl_->FlushCache(devPtr, size);
    ERROR_RETURN(error, "Flush cache failed, devPtr=%#" PRIx64 ", size=%zu(bytes)", devPtr, size);
    return error;
}

rtError_t AclApiErrorDecorator::InvalidCache(const uint64_t devPtr, const size_t size)
{
    const rtError_t error = impl_->InvalidCache(devPtr, size);
    ERROR_RETURN(error, "Invalidate cache failed, devPtr=%#" PRIx64 ", size=%zu(bytes).", devPtr, size);
    return error;
}

rtError_t AclApiErrorDecorator::DevFree(void* const devPtr)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(devPtr, RT_ERROR_INVALID_VALUE, "Releasing device memory");

    const rtError_t error = impl_->DevFree(devPtr);
    ERROR_RETURN(error, "Free device failed, devPtr=0x%" PRIx64, RtPtrToValue(devPtr));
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

rtError_t AclApiErrorDecorator::GetThreadLastTaskId(uint32_t* const taskId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        taskId, RT_ERROR_INVALID_VALUE, "Obtaining the ID of the last task delivered by the current thread");

    return impl_->GetThreadLastTaskId(taskId);
}

rtError_t AclApiErrorDecorator::DeviceSynchronize(const int32_t timeout)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (timeout < -1) || (timeout == 0), RT_ERROR_INVALID_VALUE, "Waiting for all streams on the device to complete",
        timeout, "greater than or equal to -1 and not equal to 0");
    const rtError_t error = impl_->DeviceSynchronize(timeout);
    ERROR_RETURN(error, "Device synchronize failed.");
    return error;
}

rtError_t AclApiErrorDecorator::EventCreate(Event** const event, const uint64_t flag)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(event, RT_ERROR_INVALID_VALUE, "Event creation");

    constexpr uint32_t maxFlag = RT_EVENT_FLAG_MAX;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        ((flag & maxFlag) == 0U) || (flag > maxFlag), RT_ERROR_INVALID_VALUE, "Event creation", flag,
        "an OR combination of EVENT_SYNC(0x1U), EVENT_CAPTURE_STREAM_PROGRESS(0x2U),"
        " legacy execution flag(0x4U), and EVENT_TIME_LINE(0x8U);"
        " or EVENT_DEVICE_USE_ONLY(0x10U) or EVENT_EXTERNAL(0x20U) used alone");

    constexpr uint64_t solelyFlag[] = {RT_EVENT_MC2, RT_EVENT_EXTERNAL};
    for (const uint64_t itemFlag : solelyFlag) {
        COND_RETURN_AND_MSG_OUTER(
            (((flag & (itemFlag)) != 0UL) && ((flag & (~itemFlag)) != 0UL)), RT_ERROR_INVALID_VALUE, ErrorCode::EE1006,
            "Event creation", RtFmtMsg("Parameter flag value %" PRIu64, flag),
            "EVENT_DEVICE_USE_ONLY(0x10U) and EVENT_EXTERNAL(0x20U) do not support OR combination with other flags");
    }

    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    COND_PROC_RETURN_AND_MSG_OUTER(
        (flag == RT_EVENT_EXTERNAL) &&
            (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_MODEL_ACL_GRAPH)),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006,
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support external event.", static_cast<int32_t>(chipType)),
        "Event creation", RtFmtMsg("Parameter flag value %" PRIu64, flag),
        RtFmtMsg(
            "The current chip type (%d) does not support ACL Graph, so external events cannot be created",
            static_cast<int32_t>(chipType)));

    const rtError_t error = impl_->EventCreate(event, flag);
    ERROR_RETURN(error, "Create event failed.");
    RT_LOG(RT_LOG_DEBUG, "event create success, flag = %" PRIu64 "", flag);
    return error;
}

rtError_t AclApiErrorDecorator::EventCreateEx(Event** const event, const uint64_t flag)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(event, RT_ERROR_INVALID_VALUE, "Event creation");
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    constexpr uint64_t solelyFlag[] = {RT_EVENT_MC2, RT_EVENT_EXTERNAL, RT_EVENT_IPC};
    for (const uint64_t itemFlag : solelyFlag) {
        COND_RETURN_AND_MSG_OUTER(
            (((flag & itemFlag) != 0UL) && ((flag & (~itemFlag)) != 0UL)), RT_ERROR_INVALID_VALUE, ErrorCode::EE1006,
            "Event creation", RtFmtMsg("Parameter flag value %" PRIu64, flag),
            "EVENT_DEVICE_USE_ONLY(0x10U), EVENT_EXTERNAL(0x20U), and EVENT_IPC(0x40U) do not support OR combination "
            "with other flags");
    }
    if ((flag == RT_EVENT_IPC) && (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_IPC_EVENT))) {
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support ipc event.", static_cast<int32_t>(chipType));
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    constexpr uint32_t maxFlag =
        (RT_EVENT_DDSYNC_NS | RT_EVENT_STREAM_MARK | RT_EVENT_DDSYNC | RT_EVENT_TIME_LINE | RT_EVENT_IPC);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        ((flag & maxFlag) == 0U) || (flag > maxFlag), RT_ERROR_INVALID_VALUE, "Event creation", flag,
        "an OR combination of EVENT_SYNC(0x1U), EVENT_CAPTURE_STREAM_PROGRESS(0x2U),"
        " legacy execution flag(0x4U), and EVENT_TIME_LINE(0x8U); or EVENT_IPC(0x40U) used alone");

    const rtError_t error = impl_->EventCreateEx(event, flag);
    ERROR_RETURN(error, "Create event failed.");
    RT_LOG(RT_LOG_DEBUG, "event create success, flag = %" PRIu64 "", flag);
    return error;
}

rtError_t AclApiErrorDecorator::EventDestroy(Event* event)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(event, RT_ERROR_INVALID_VALUE, "Event destruction");
    return impl_->EventDestroy(event);
}

rtError_t AclApiErrorDecorator::MemGetInfoEx(
    const aclrtMemAttr attr, const rtMemInfoType_t executionType, size_t* const free, size_t* const total)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        free, RT_ERROR_INVALID_VALUE, "Obtaining the memory information of the current device");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        total, RT_ERROR_INVALID_VALUE, "Obtaining the memory information of the current device");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (executionType < RT_MEMORYINFO_DDR) || (executionType > RT_MEMORYINFO_P2P_HUGE1G), RT_ERROR_INVALID_MEMORY_TYPE,
        "Obtaining the memory information of the current device",
        RtFmtMsg(RT_ENUM_LOG_FORMAT("%d"), RT_ENUM_LOG_VALUE(static_cast<int32_t>(attr), AclApiMemAttrToString(attr))),
        "attr",
        RtFmtMsg(
            "[" RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") "]",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(ACL_DDR_MEM), AclApiMemAttrToString(ACL_DDR_MEM)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(ACL_MEM_P2P_HUGE1G), AclApiMemAttrToString(ACL_MEM_P2P_HUGE1G))));
    const rtError_t error = impl_->MemGetInfoEx(executionType, free, total);
    ERROR_RETURN(
        error, "Get memory info failed, attr=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(attr), AclApiMemAttrToString(attr)));
    return error;
}

rtError_t AclApiErrorDecorator::GetMemUsageInfo(
    const int32_t deviceId, rtMemUsageInfo_t* const memUsageInfo, const size_t inputNum, size_t* const outputNum)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        outputNum, RT_ERROR_INVALID_VALUE, "Querying the memory usage of a component");
    *outputNum = 0U;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memUsageInfo, RT_ERROR_INVALID_VALUE, "Querying the memory usage of a component");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(inputNum, "Querying the memory usage of a component");
    uint32_t realDeviceId = 0U;
    rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDeviceId);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "Failed to convert deviceId=%d to driver device ID.", deviceId);
    error = Runtime::Instance()->CheckDeviceIdIsValid(static_cast<int32_t>(realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Invalid deviceId=%d, driverDeviceId=%u, retCode=%#x", deviceId, realDeviceId,
        static_cast<uint32_t>(error));
    return impl_->GetMemUsageInfo(realDeviceId, memUsageInfo, inputNum, outputNum);
}

rtError_t AclApiErrorDecorator::CheckMemType(
    void** const addrList, const uint32_t size, const uint32_t memType, uint32_t* const checkResult,
    const uint32_t reserve)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(checkResult, RT_ERROR_INVALID_VALUE, "Device memory type check");
    *checkResult = 0U;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(addrList, RT_ERROR_INVALID_VALUE, "Device memory type check");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        reserve != 0U, RT_ERROR_INVALID_VALUE, "Device memory type check", reserve, "0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        size <= 0U, RT_ERROR_INVALID_VALUE, "Device memory type check", size, "greater than 0");
    constexpr uint32_t supportedMask = RT_MEM_MASK_DEV_TYPE | RT_MEM_MASK_RSVD_TYPE | RT_MEM_MASK_DVPP_TYPE;
    COND_RETURN_AND_MSG_OUTER(
        (memType & ~supportedMask) != 0U, RT_ERROR_INVALID_VALUE, ErrorCode::EE1006, "Device memory type check",
        RtFmtMsg("Parameter memType value %u", memType),
        "Parameter memType only supports OR combinations of one or more of "
        "RT_MEM_MASK_DEV_TYPE(0x2U), RT_MEM_MASK_RSVD_TYPE(0x20U), and RT_MEM_MASK_DVPP_TYPE(0x8U)");
    return impl_->CheckMemType(addrList, size, memType, checkResult, reserve);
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
            "executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ", aclKind=" RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(*kind), RtMemcpyKindToString(*kind)),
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
                "The driver does not support querying the pinning status of host memory");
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
        const bool srcOnDevice = (srcLocationType == RT_MEMORY_LOC_DEVICE);
        const bool dstOnDevice = (dstLocationType == RT_MEMORY_LOC_DEVICE);
        COND_RETURN_AND_MSG_OUTER(
            (copyKind == RT_MEMCPY_ADDR_DEVICE_TO_DEVICE) && (!srcOnDevice || !dstOnDevice), RT_ERROR_INVALID_VALUE,
            ErrorCode::EE1017, "Checking kind and location for asynchronous memory copy",
            srcOnDevice ? "dst" : (dstOnDevice ? "src" : "src and dst"),
            RtFmtMsg(
                "Both address slots must be in device memory. "
                "srcLocation=" RT_ENUM_LOG_FORMAT("%d") ", dstLocation=" RT_ENUM_LOG_FORMAT(
                    "%d") ", aclKind=" RT_ENUM_LOG_FORMAT("%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT("%d"),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(srcLocationType), RtMemLocationTypeToString(srcLocationType)),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(dstLocationType), RtMemLocationTypeToString(dstLocationType)),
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

rtError_t AclApiErrorDecorator::StreamSynchronize(Stream* const stm, const int32_t timeout) const
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (timeout < -1) || (timeout == 0), RT_ERROR_INVALID_VALUE, "Synchronizing a stream", RtFmtMsg("%d ms", timeout),
        "timeout", "-1 (wait indefinitely) or a positive timeout in ms");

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
        ERROR_RETURN(
            error, "Stream synchronize failed, stream_id=%d, timeout=%dms, retCode=%#x.", streamId, timeout,
            static_cast<uint32_t>(error));
#else
        return error;
#endif
    }

    RT_LOG(RT_LOG_INFO, "stream synchronize exit, stream_id=%d, result=0x%x", streamId, error);
    return error;
}

// Keep the validation order aligned with ApiErrorDecorator::MemcpyAsync. Use ACL parameter names in diagnostics.
rtError_t AclApiErrorDecorator::MemcpyAsync(
    void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind,
    Stream* stm, const rtD2DAddrCfgInfo_t* addrCfg, const rtMemcpyConfig_t* memcpyConfig,
    const rtTaskCfgInfo_t* cfgInfo, bool checkKind, MemcpyCaptureArgs* captureArgs)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dst, RT_ERROR_INVALID_VALUE, "Asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(src, RT_ERROR_INVALID_VALUE, "Asynchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Asynchronous memory copy");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        count > destMax, RT_ERROR_INVALID_VALUE, "Asynchronous memory copy", RtFmtMsg("%" PRIu64 " B", count), "count",
        RtFmtMsg("(0, %" PRIu64 "] B", destMax));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (executionKind >= RT_MEMCPY_RESERVED) || (executionKind < RT_MEMCPY_HOST_TO_HOST), RT_ERROR_INVALID_VALUE,
        "Asynchronous memory copy",
        RtFmtMsg(
            "executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ", aclKind=" RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind))),
        "kind",
        RtFmtMsg(
            "[" RT_ENUM_LOG_FORMAT("%d") ", " RT_ENUM_LOG_FORMAT("%d") ")",
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(RT_MEMCPY_HOST_TO_HOST), RtMemcpyKindToString(RT_MEMCPY_HOST_TO_HOST)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(RT_MEMCPY_RESERVED), "MEMCPY_RESERVED")));
    COND_RETURN_AND_MSG_OUTER(
        ((executionKind == RT_MEMCPY_ADDR_DEVICE_TO_DEVICE) && (count > MAX_MEMCPY_SIZE_OF_D2D)),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Asynchronous memory copy", RtFmtMsg("%" PRIu64 " B", count),
        "count",
        RtFmtMsg(
            "For offset memory copy (aclKind=" RT_ENUM_LOG_FORMAT("%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT(
                "%d") "), the range of parameter count should be (0, %" PRIu64 "] B."
                      " For aclrtMemcpyAsyncWithOffset, parameter count cannot exceed this upper limit",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)),
            MAX_MEMCPY_SIZE_OF_D2D));
    const int32_t streamId = (stm != nullptr) ? stm->Id_() : -1;
    rtError_t error = MemcpyAsyncCheckParam(executionKind, stm, aclKind);
    ERROR_RETURN(
        error,
        "MemcpyAsync parameter check failed, stream_id=%d, aclKind=" RT_ENUM_LOG_FORMAT(
            "%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.",
        streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)),
        static_cast<uint32_t>(error));
    if (addrCfg != nullptr) {
        error = MemcpyAsyncCheckAddrCfg(destMax, count, addrCfg);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    }

    RtMemcpyCfgInfo configInfo;
    (void)memset_s(&configInfo, sizeof(RtMemcpyCfgInfo), 0, sizeof(RtMemcpyCfgInfo));
    if (memcpyConfig != nullptr) {
        error = GetMemcpyConfigInfo(&configInfo, memcpyConfig, true);
        COND_RETURN_AND_MSG_INNER(
            error != RT_ERROR_NONE, error,
            "Failed to get memcpyConfig in MemcpyAsync, stream_id=%d, attrsNull=%d, numAttrs=%u, "
            "checkBitmap=%u, retCode=%#x.",
            streamId, memcpyConfig->attrs == nullptr, memcpyConfig->numAttrs, configInfo.checkBitmap,
            static_cast<uint32_t>(error));
    }

    rtMemcpyKind_t copyKind = executionKind;
    checkKind = (configInfo.checkBitmap == WITHOUT_CHECK_KIND) ? false : checkKind;
    COND_RETURN_AND_MSG_OUTER(
        !checkKind && (executionKind == RT_MEMCPY_DEFAULT), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Asynchronous memory copy",
        RtFmtMsg(
            "checkKind=%d, executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ", aclKind=" RT_ENUM_LOG_FORMAT("%d"), checkKind,
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind))),
        "kind",
        RtFmtMsg(
            "If checkKind is false, executionRtKind cannot be " RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(RT_MEMCPY_DEFAULT), RtMemcpyKindToString(RT_MEMCPY_DEFAULT))));
    bool isD2HorH2DInvolvePageableMemory = false;
    Context* curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    NULL_PTR_RETURN_MSG(curCtx->Device_(), RT_ERROR_DEVICE_NULL);
    const uint32_t runMode = curCtx->Device_()->Driver_()->GetRunMode();
    MemcpyCaptureArgs localCaptureArgs = {
        {dst, RtPtrToUnConstPtr<void*>(src), static_cast<size_t>(count),
         (executionKind == RT_MEMCPY_DEFAULT) ? RT_MEMCPY_KIND_DEFAULT : static_cast<rtMemcpyKind>(executionKind)},
        nullptr,
        0U};
    MemcpyCaptureArgs* const effectiveCaptureArgs = (captureArgs == nullptr) ? &localCaptureArgs : captureArgs;
    if ((executionKind == RT_MEMCPY_HOST_TO_DEVICE_EX) || (executionKind == RT_MEMCPY_DEVICE_TO_HOST_EX)) {
        if (runMode == RT_RUN_MODE_ONLINE) {
            error = MemcpyAsyncCheckExLocation(checkKind, executionKind, src, dst, aclKind);
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error,
                "MemcpyAsync EX location check failed, stream_id=%d, src=%p, dst=%p, aclKind=" RT_ENUM_LOG_FORMAT(
                    "%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.",
                streamId, src, dst, RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(executionKind), RtMemcpyKindToString(executionKind)),
                static_cast<uint32_t>(error));
        } else {
            // no operation
        }
    } else {
        const bool isUserRequireToCheckPinnedMem = (configInfo.checkBitmap == CHECK_MEMORY_PINNED);
        error = MemcpyAsyncCheckLocation(
            checkKind, copyKind, src, dst, isUserRequireToCheckPinnedMem, isD2HorH2DInvolvePageableMemory,
            aclKind); /* 会更新copykind */
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "MemcpyAsync check src or dst location failed, stream_id=%d, checkKind=%d, aclKind=" RT_ENUM_LOG_FORMAT(
                "%d") ", correctedRtKind=" RT_ENUM_LOG_FORMAT("%d") ", retCode=%#x.",
            streamId, checkKind, RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(copyKind), RtMemcpyKindToString(copyKind)),
            static_cast<uint32_t>(error));
    }

    // In online mode the H2H copy runs synchronously after the implicit stream sync instead of being submitted
    // as an asynchronous copy task
    const bool isH2HCopy = ((copyKind == RT_MEMCPY_HOST_TO_HOST) && (runMode == RT_RUN_MODE_ONLINE));
    // Check kind and location first so invalid inputs still return the original error.
    if (unlikely((addrCfg == nullptr) && (dst == src))) {
        RT_LOG(
            RT_LOG_WARNING,
            "MemcpyAsync skipped because src == dst and addrCfg is null, stream_id=%d, count=%" PRIu64 " B.", streamId,
            count);
        RT_LOG(RT_LOG_DEBUG, "MemcpyAsync skipped, stream_id=%d, src=%p, dst=%p.", streamId, src, dst);
        return RT_ERROR_NONE;
    }

    COND_RETURN_WARN(
        IsUbDmaWithSubModel(stm, executionKind, src, dst), RT_ERROR_FEATURE_NOT_SUPPORT,
        "stream belongs to sub ACL Graph, does not support asynchronous memory copy.");
    if (isD2HorH2DInvolvePageableMemory || isH2HCopy) {
        [[maybe_unused]] const char* captureRejectDesc =
            isH2HCopy ? "The H2H memory copy task does not support graph capture" :
                        "The pageable memory copy task does not support graph capture";
        COND_RETURN_AND_MSG_OUTER(
            ((stm != nullptr) && (stm->IsCapturing())), RT_ERROR_INVALID_VALUE, ErrorCode::EE1016,
            "Asynchronous copy task", captureRejectDesc);
        /* A stream bound to a model only accepts the tasks maintained by the model, so the H2H copy cannot be
         * degraded to an implicit stream sync plus a synchronous copy on it. */
        COND_RETURN_AND_MSG_OUTER(
            isH2HCopy && (stm != nullptr) && stm->IsModelStream(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1016,
            "Asynchronous memory copy", "The H2H memory copy task does not support the stream bound to a model");
        /* 把异步拷贝转化为隐式流同步 + 同步拷贝，以避免异步访问pageable内存引起的PA异常 */
        /* In online mode the H2H copy runs synchronously after the implicit stream sync instead of being submitted
         * as an asynchronous copy task */
        error = StreamSynchronize(stm, -1);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "StreamSynchronize failed before synchronous copy, stream_id=%d, aclKind=" RT_ENUM_LOG_FORMAT(
                "%d") ", correctedRtKind=" RT_ENUM_LOG_FORMAT("%d") ", pageableMemory=%d, h2hCopy=%d, retCode=%#x.",
            streamId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(copyKind), RtMemcpyKindToString(copyKind)),
            isD2HorH2DInvolvePageableMemory, isH2HCopy, static_cast<uint32_t>(error));

        error = impl_->MemCopySync(dst, destMax, src, count, copyKind);
        error = (error == RT_ERROR_STREAM_CAPTURE_MODE_NOT_SUPPORT) ? RT_ERROR_STREAM_CAPTURE_MODE_BLOCK_ASYNC : error;
        COND_RETURN_AND_MSG_OUTER(
            error == RT_ERROR_STREAM_CAPTURE_MODE_BLOCK_ASYNC, error, ErrorCode::EE1016, "Asynchronous memory copy",
            "This copy requires synchronous execution, which the current capture mode prohibits. "
            "Retry the copy after capture ends");
    } else {
        error = impl_->MemcpyAsync(
            dst, destMax, src, count, copyKind, stm, cfgInfo, addrCfg, checkKind, nullptr, effectiveCaptureArgs);
    }

    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_FEATURE_NOT_SUPPORT), error,
        "Memcpy async failed, stream_id=%d, count=%" PRIu64 "B, aclKind=" RT_ENUM_LOG_FORMAT(
            "%d") ", correctedRtKind=" RT_ENUM_LOG_FORMAT("%d") ", pageableMemory=%d, h2hCopy=%d, retCode=%#x.",
        streamId, count, RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(copyKind), RtMemcpyKindToString(copyKind)),
        isD2HorH2DInvolvePageableMemory, isH2HCopy, static_cast<uint32_t>(error));
    return error;
}

rtError_t AclApiErrorDecorator::MemcpyAsyncCheckParam(
    rtMemcpyKind_t kind, const Stream* stm, [[maybe_unused]] aclrtMemcpyKind aclKind) const
{
    if ((kind == RT_MEMCPY_HOST_TO_DEVICE_EX) || (kind == RT_MEMCPY_DEVICE_TO_HOST_EX)) {
        if (stm != nullptr) {
            COND_RETURN_AND_MSG_OUTER(
                stm->IsModelStream(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1016,
                "Checking asynchronous memory copy parameters",
                RtFmtMsg(
                    "Model streams do not support HOST_TO_DEVICE_EX or DEVICE_TO_HOST_EX. "
                    "Use a non-model stream for aclKind=" RT_ENUM_LOG_FORMAT(
                        "%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT("%d"),
                    RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
                    RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), RtMemcpyKindToString(kind))));
        }
    }
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::MemcpyAsyncCheckAddrCfg(
    uint64_t destMax, uint64_t count, const rtD2DAddrCfgInfo_t* addrCfg) const
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        addrCfg->srcOffset > 0xFFFFFFFFFFFFUL, RT_ERROR_INVALID_VALUE,
        "Checking the validity of the address for asynchronous memory copy",
        RtFmtMsg("%" PRIu64 " B", static_cast<uint64_t>(addrCfg->srcOffset)), "srcDataOffset",
        "less than or equal to 0xFFFFFFFFFFFF B");

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        addrCfg->dstOffset > 0xFFFFFFFFFFFFUL, RT_ERROR_INVALID_VALUE,
        "Checking the validity of the address for asynchronous memory copy",
        RtFmtMsg("%" PRIu64 " B", static_cast<uint64_t>(addrCfg->dstOffset)), "dstDataOffset",
        "less than or equal to 0xFFFFFFFFFFFF B");

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        addrCfg->dstOffset >= destMax, RT_ERROR_INVALID_VALUE,
        "Checking the validity of the address for asynchronous memory copy",
        RtFmtMsg("%" PRIu64 " B", static_cast<uint64_t>(addrCfg->dstOffset)), "dstDataOffset",
        RtFmtMsg("[0, %" PRIu64 ") B", destMax));

    const uint64_t remaining = destMax - addrCfg->dstOffset;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        count > remaining, RT_ERROR_INVALID_VALUE, "Checking the validity of the address for asynchronous memory copy",
        RtFmtMsg("%" PRIu64 " B", count), "count", RtFmtMsg("(0, %" PRIu64 "] B", remaining));
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::MemcpyAsyncCheckExLocation(
    bool checkKind, rtMemcpyKind_t kind, const void* src, const void* dst, aclrtMemcpyKind aclKind) const
{
    if (!checkKind) {
        return RT_ERROR_NONE;
    }
    rtMemLocationType srcLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType srcRealLocation = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstRealLocation = RT_MEMORY_LOC_MAX;
    rtError_t error = GetLocationType(src, dst, srcLocationType, srcRealLocation, dstLocationType, dstRealLocation);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, error != RT_ERROR_NONE, error, "GetLocationType failed, retCode=%#x, src=%p, dst=%p",
        static_cast<uint32_t>(error), src, dst);

    const bool isHostToDeviceEx = (kind == RT_MEMCPY_HOST_TO_DEVICE_EX);
    const bool locMismatch =
        isHostToDeviceEx ? ((srcRealLocation == RT_MEMORY_LOC_DEVICE) || (dstRealLocation != RT_MEMORY_LOC_DEVICE)) :
                           ((srcRealLocation != RT_MEMORY_LOC_DEVICE) || (dstRealLocation == RT_MEMORY_LOC_DEVICE));
    COND_RETURN_AND_MSG_OUTER(
        locMismatch, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Checking the extended location for asynchronous memory copy",
        RtFmtMsg(
            "%s/%s", MemLocationTypeToString(srcRealLocation).c_str(),
            MemLocationTypeToString(dstRealLocation).c_str()),
        "src/dst address location",
        isHostToDeviceEx ? "The src address must be a host address and the dst address must be a device address" :
                           "The src address must be a device address and the dst address must be a host address");

    RT_LOG(
        RT_LOG_INFO,
        "MemcpyAsync EX location check passed, aclKind=" RT_ENUM_LOG_FORMAT(
            "%d") ", executionRtKind=" RT_ENUM_LOG_FORMAT("%d") ", srcLocType=%s, srcRealLocType=%s, "
                                                                "dstLocType=%s, dstRealLocType=%s.",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(aclKind), AclApiMemcpyKindToString(aclKind)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), RtMemcpyKindToString(kind)),
        MemLocationTypeToString(srcLocationType).c_str(), MemLocationTypeToString(srcRealLocation).c_str(),
        MemLocationTypeToString(dstLocationType).c_str(), MemLocationTypeToString(dstRealLocation).c_str());
    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::CheckMemcpyCfg(const RtMemcpyCfgInfo* configInfo, bool isAsync) const
{
    if (isAsync) {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
            (configInfo->checkBitmap >= NOT_CHECK_KIND_BUT_CHECK_PINNED), RT_ERROR_INVALID_VALUE,
            "Memory copy parameter verification", configInfo->checkBitmap,
            RtFmtMsg("checkBitmap in [0, NOT_CHECK_KIND_BUT_CHECK_PINNED(%u))", NOT_CHECK_KIND_BUT_CHECK_PINNED));
    } else {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
            (configInfo->checkBitmap > NOT_CHECK_KIND_BUT_CHECK_PINNED), RT_ERROR_INVALID_VALUE,
            "Memory copy parameter verification", configInfo->checkBitmap,
            RtFmtMsg("checkBitmap in [0, NOT_CHECK_KIND_BUT_CHECK_PINNED(%u)]", NOT_CHECK_KIND_BUT_CHECK_PINNED));
    }

    return RT_ERROR_NONE;
}

rtError_t AclApiErrorDecorator::GetMemcpyConfigInfo(
    RtMemcpyCfgInfo* configInfo, const rtMemcpyConfig_t* memcpyConfig, bool isAsync) const
{
    rtError_t error = RT_ERROR_NONE;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memcpyConfig->attrs, RT_ERROR_INVALID_VALUE, "Obtaining configurations of memory copy");
    for (uint32_t i = 0U; i < memcpyConfig->numAttrs; i++) {
        rtMemcpyAttribute_t* attr = &(memcpyConfig->attrs[i]);
        error = GetMemcpyConfigAttr(attr, configInfo);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "Invalid memcpyConfig attribute, index=%u, attrId=%d, expectedAttrId=MEMCPY_ATTRIBUTE_CHECK(%d), "
            "retCode=%#x.",
            i, static_cast<int32_t>(attr->id), static_cast<int32_t>(RT_MEMCPY_ATTRIBUTE_CHECK),
            static_cast<uint32_t>(error));
    }

    error = CheckMemcpyCfg(configInfo, isAsync);
    return error;
}

rtError_t AclApiErrorDecorator::GetMemcpyConfigAttr(rtMemcpyAttribute_t* attr, RtMemcpyCfgInfo* configInfo) const
{
    rtError_t error = RT_ERROR_NONE;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        attr, RT_ERROR_INVALID_VALUE, "Obtaining configuration attributes of memory copy");
    if (attr->id == RT_MEMCPY_ATTRIBUTE_CHECK) {
        configInfo->checkBitmap = attr->value.checkBitmap;
    } else {
        static constexpr std::initializer_list<ErrMsgNamedValue> names = {
            {RT_MEMCPY_ATTRIBUTE_RSV, "MEMCPY_ATTRIBUTE_RSV"},
            {RT_MEMCPY_ATTRIBUTE_MAX, "MEMCPY_ATTRIBUTE_MAX"},
        };
        const std::string attrDesc = EnumValueDescription(static_cast<int32_t>(attr->id), names);
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Obtaining configuration attributes of memory copy", attrDesc, "attr->id",
            RtFmtMsg("MEMCPY_ATTRIBUTE_CHECK(%d)", static_cast<int32_t>(RT_MEMCPY_ATTRIBUTE_CHECK)));
        error = RT_ERROR_INVALID_VALUE;
    }
    return error;
}

rtError_t AclApiErrorDecorator::GetDevice(int32_t* deviceId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(deviceId, RT_ERROR_INVALID_VALUE, "Obtaining the ID of the device in use");
    return impl_->GetDevice(deviceId);
}

rtError_t AclApiErrorDecorator::MemsetAsync(void* devPtr, uint64_t maxCount, int32_t value, uint64_t count, Stream* stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        devPtr, RT_ERROR_INVALID_VALUE, "Asynchronously setting the memory content to a specified value");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Asynchronously setting the memory content to a specified value");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        count > maxCount, RT_ERROR_INVALID_VALUE, "Asynchronously setting the memory content to a specified value",
        RtFmtMsg("%" PRIu64 " B", count), "count", RtFmtMsg("(0, %" PRIu64 "] B", maxCount));

    const rtError_t error = impl_->MemsetAsync(devPtr, maxCount, static_cast<uint32_t>(value), count, stm);
    ERROR_RETURN(
        error,
        "Memset async failed, devPtr=%p, maxCount=%" PRIu64 " bytes, value=%" PRId32 ", count=%" PRIu64
        " bytes, stream=%p, retCode=%#x.",
        devPtr, maxCount, value, count, static_cast<void*>(stm), static_cast<uint32_t>(error));
    return error;
}

} // namespace runtime
} // namespace cce
