/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <algorithm>
#include <cinttypes>
#include <iterator>
#include <new>
#include <unordered_set>
#include <vector>
#include "soma.hpp"
#include "stream_mem_pool.hpp"
#include "soma_driver.hpp"
#include "npu_driver.hpp"
#include "driver/ascend_hal_define.h"
#include "context.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {

const char* SomaApi::MemPoolAttrToName(rtMemPoolAttr attr)
{
    switch (attr) {
        case rtMemPoolAttrReservedMemCurrent:
            return "rtMemPoolAttrReservedMemCurrent";
        case rtMemPoolAttrUsedMemCurrent:
            return "rtMemPoolAttrUsedMemCurrent";
        default:
            return "Unknown";
    }
}

rtError_t SomaApi::GetDevicePoolAlignSize(rtMemPoolProps& curPoolProps, size_t& alignSize)
{
    rtDrvMemProp_t prop = {};
    prop.devid = curPoolProps.devId;
    prop.side = curPoolProps.side;
    prop.mem_type = MEM_HBM_TYPE;
    prop.module_id = APP_MODE_ID;
    prop.pg_type = MEM_HUGE_PAGE_TYPE;
    prop.reserve = curPoolProps.reserve;

    size_t granularity = 0;
    const rtError_t error =
        NpuDriver::GetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_RECOMMENDED, &granularity);
    if (error == RT_ERROR_DRV_NOT_SUPPORT) {
        RT_LOG(
            RT_LOG_WARNING,
            "Get device memory allocation granularity not supported (error=%#x), "
            "fallback to default align size %zu.",
            static_cast<uint32_t>(error), static_cast<size_t>(DEVICE_POOL_ALIGN_SIZE));
        alignSize = DEVICE_POOL_ALIGN_SIZE;
        return RT_ERROR_NONE;
    }
    ERROR_RETURN(error, "Get device memory allocation granularity failed, error=%#x.", static_cast<uint32_t>(error));
    COND_RETURN_ERROR(
        granularity == 0, RT_ERROR_INVALID_VALUE, "Get device memory allocation granularity returned invalid value 0.");

    RT_LOG(RT_LOG_DEBUG, "Use device memory allocation granularity %zu as memory pool align size.", granularity);
    alignSize = granularity;
    return RT_ERROR_NONE;
}

rtError_t SomaApi::StreamMemPoolCreate(rtMemPool_t* memPool, const rtMemPoolProps* poolProps)
{
    rtError_t error = PoolRegistry::Instance().Init();
    ERROR_RETURN_MSG_INNER(error, "PoolRegistry init failed.");

    rtMemPoolProps curPoolProps = *poolProps;
    uint32_t phyDevId;
    error = Runtime::Instance()->ChgUserDevIdToDeviceId(curPoolProps.devId, &phyDevId, false);
    ERROR_RETURN(
        error, "Convert user devId to physical devId failed! userDevId=%u, errorCode=%u.", curPoolProps.devId,
        static_cast<uint32_t>(error));
    curPoolProps.devId = phyDevId;

    size_t freeSize = 0;
    size_t totalSize = 0;
    error = Runtime::Instance()->CurrentContext()->Device_()->Driver_()->MemGetInfoEx(
        phyDevId, RT_MEMORYINFO_HBM, &freeSize, &totalSize);
    ERROR_RETURN_MSG_INNER(
        error, "Get device totalSize failed, deviceId=%u, retCode=%#x!", phyDevId, static_cast<uint32_t>(error));

    size_t alignSize = DEVICE_POOL_ALIGN_SIZE;
    error = GetDevicePoolAlignSize(curPoolProps, alignSize);
    ERROR_RETURN(error, "Get device memory pool align size failed, deviceId=%u.", phyDevId);

    error = SomaApi::AlignAndValidatePoolSize(curPoolProps, totalSize, alignSize);
    COND_RETURN_AND_MSG_OUTER(
        error != RT_ERROR_NONE, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Create memory pool",
        std::to_string(poolProps->maxSize / BYTES_PER_MB) + " MB", "rtMemPoolProps.maxSize",
        RtFmtMsg(
            "The memory pool size after %zu MB alignment is %zu MB, which exceeds the available device memory %zu MB "
            "on the Device(device_id=%d)",
            alignSize / BYTES_PER_MB, curPoolProps.maxSize / BYTES_PER_MB, totalSize / BYTES_PER_MB, phyDevId));

    SegmentManager* retMemPool = PoolRegistry::Instance().CreateManager(nullptr, curPoolProps.devId, true);
    COND_RETURN_AND_MSG_OUTER(
        retMemPool == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        std::to_string(sizeof(SegmentManager)).c_str(), "new");

    uint64_t outVa = 0;
    error = Runtime::Instance()->CurrentContext()->Device_()->Driver_()->StreamMemPoolCreate(
        retMemPool->DeviceId(), retMemPool->MemPoolId(), curPoolProps.maxSize, false, outVa);
    if (error != RT_ERROR_NONE) {
        PoolRegistry::Instance().DeleteManager(retMemPool);
        RT_LOG(RT_LOG_ERROR, "Stream mem pool alloc failed in drv.");
        return error;
    }

    error = PoolRegistry::InitializeMemPool(retMemPool, outVa, curPoolProps.maxSize);
    if (error != RT_ERROR_NONE) {
        (void)Runtime::Instance()->CurrentContext()->Device_()->Driver_()->StreamMemPoolDestroy(
            retMemPool->DeviceId(), retMemPool->MemPoolId());
        PoolRegistry::Instance().DeleteManager(retMemPool);
        RT_LOG(RT_LOG_ERROR, "Stream mem pool initialize failed.");
        return error;
    }

    PoolRegistry::Instance().RegisterMemPool(retMemPool);
    *memPool = RtPtrToPtr<rtMemPool_t>(retMemPool);
    RT_LOG(RT_LOG_DEBUG, "stream mem pool create success, memPool=%p.", *memPool);
    return RT_ERROR_NONE;
}

rtError_t SomaApi::StreamMemPoolDestroy(rtMemPool_t const memPool)
{
    SegmentManager* delMemPool = RtPtrToPtr<SegmentManager*>(memPool);
    std::shared_ptr<SegmentManager> owned = PoolRegistry::Instance().QueryMemPool(delMemPool);
    COND_RETURN_AND_MSG_OUTER(
        owned == nullptr, RT_ERROR_MEM_POOL_NULL, ErrorCode::EE1011, "Destroying a memory pool",
        RtFmtMsg("%p", memPool), "memPool", "Use a valid memory pool handle that has not been destroyed");

    COND_RETURN_AND_MSG_OUTER(
        !owned->CanDelete(), RT_ERROR_POOL_OP_INVALID, ErrorCode::EE1016, "Destroying a memory pool",
        RtFmtMsg("Memory pool (pool_id=%#" PRIx64 ") does not support explicit destruction", owned->MemPoolId()));

    const uint32_t deviceId = owned->DeviceId();
    const uint64_t poolId = owned->MemPoolId();
    rtError_t error =
        Runtime::Instance()->CurrentContext()->Device_()->Driver_()->StreamMemPoolDestroy(deviceId, poolId);
    ERROR_RETURN(error, "Failed to destroy memPoolId in device, deviceId=%u, memPoolId=%#" PRIx64, deviceId, poolId);

    error = PoolRegistry::Instance().RemoveMemPool(delMemPool, owned);
    ERROR_RETURN(error, "Failed to remove memPool handle=%p.", delMemPool);

    owned.reset();
    return error;
}

rtError_t SomaApi::StreamMemPoolSetAttr(rtMemPool_t memPool, rtMemPoolAttr attr, void* value)
{
    std::shared_ptr<SegmentManager> segMgr =
        PoolRegistry::Instance().QueryMemPool(RtPtrToPtr<SegmentManager*>(memPool));
    COND_RETURN_AND_MSG_OUTER(
        segMgr == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Setting memory pool attribute", "memPool",
        RtFmtMsg(
            "The specified memory pool %p is not created, please create the memory pool before setting its attributes",
            memPool));

    COND_RETURN_AND_MSG_OUTER(
        (attr == rtMemPoolAttrReservedMemCurrent) || (attr == rtMemPoolAttrUsedMemCurrent), RT_ERROR_INVALID_VALUE,
        ErrorCode::EE1011, "Setting memory pool attribute",
        RtFmtMsg("%s(%u)", MemPoolAttrToName(attr), static_cast<uint32_t>(attr)), "attr",
        "This attribute is read-only and does not support setting");

    if ((attr == rtMemPoolReuseFollowEventDependencies) || (attr == rtMemPoolReuseAllowOpportunistic) ||
        (attr == rtMemPoolReuseAllowInternalDependencies)) {
        return segMgr->SetAttribute(attr, value);
    }

    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    const rtError_t error = driver->StreamMemPoolSetAttr(segMgr->DeviceId(), segMgr->MemPoolId(), attr, value);
    if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
        return segMgr->SetAttribute(attr, value);
    }
    return error;
}

rtError_t SomaApi::StreamMemPoolGetAttr(rtMemPool_t memPool, rtMemPoolAttr attr, void* value)
{
    std::shared_ptr<SegmentManager> segMgr =
        PoolRegistry::Instance().QueryMemPool(RtPtrToPtr<SegmentManager*>(memPool));
    COND_RETURN_AND_MSG_OUTER(
        segMgr == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Getting memory pool attribute", "memPool",
        RtFmtMsg(
            "The specified memory pool %p is not created, please create the memory pool before getting its attributes",
            memPool));

    if ((attr == rtMemPoolReuseFollowEventDependencies) || (attr == rtMemPoolReuseAllowOpportunistic) ||
        (attr == rtMemPoolReuseAllowInternalDependencies)) {
        return segMgr->GetAttribute(attr, value);
    }

    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    const rtError_t error = driver->StreamMemPoolGetAttr(segMgr->DeviceId(), segMgr->MemPoolId(), attr, value);
    if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
        return segMgr->GetAttribute(attr, value);
    }
    return error;
}

// rsv must be all zero: prevents the driver from reading garbage out of an uninitialized caller struct
static bool IsRsvAllZero(const uint8_t (&rsv)[12])
{
    for (const uint8_t v : rsv) {
        if (v != 0U) {
            return false;
        }
    }
    return true;
}

static inline void ConvertMemAccessDescToDrv(
    const rtMemAccessDesc& in, const uint32_t locationId, struct drv_mem_access_desc& out)
{
    if (in.flags == RT_MEM_ACCESS_FLAGS_READWRITE) {
        out.type = MEM_ACCESS_TYPE_READWRITE;
    } else if (in.flags == RT_MEM_ACCESS_FLAGS_READ) {
        out.type = MEM_ACCESS_TYPE_READ;
    } else {
        out.type = MEM_ACCESS_TYPE_NONE;
    }
    out.location.id = locationId;
    out.location.side = MEM_DEV_SIDE;
    out.rsv[0] = 0U;
    out.rsv[1] = 0U;
}

rtError_t SomaApi::StreamMemPoolSetAccess(rtMemPool_t const memPool, const rtMemAccessDesc* descList, size_t count)
{
    const auto& segMgr = PoolRegistry::Instance().QueryMemPool(RtPtrToPtr<SegmentManager*>(memPool));
    COND_RETURN_AND_MSG_OUTER(
        segMgr == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Setting memory pool access", "memPool",
        RtFmtMsg(
            "The specified memory pool %p is not created, please create the memory pool before setting access",
            memPool));
    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    // location.id must be bounded by the actual physical device count
    int32_t devCnt = 0;
    const rtError_t cntRet = driver->GetDeviceCount(&devCnt);
    ERROR_RETURN(cntRet, "Get device count failed, retCode=%#x.", static_cast<uint32_t>(cntRet));

    // Note: unlike SetAttr, SetAccess has no local fallback; visibility is a hardware
    // capability unknown to SegmentManager
    COND_RETURN_WARN(
        &halMemPoolSetAccess == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemPoolSetAccess does not exist");

    const uint32_t deviceId = segMgr->DeviceId();
    // copy the caller descriptors once to avoid repeated pointer arithmetic on the external C struct
    std::vector<rtMemAccessDesc> descs;
    descs.reserve(count);
    std::copy_n(descList, count, std::back_inserter(descs));
    std::vector<uint32_t> peerDeviceIds(count);
    std::vector<struct drv_mem_access_desc> drvDescs(count);
    // only DEVICE location type is supported
    for (size_t i = 0; i < count; ++i) {
        COND_RETURN_AND_MSG_OUTER(
            descs[i].location.type != RT_MEMORY_LOC_DEVICE, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
            "Setting memory pool access", RtFmtMsg("location type=%u", static_cast<uint32_t>(descs[i].location.type)),
            RtFmtMsg("descList[%zu].location.type", i),
            "Only DEVICE location type is supported for memory pool access");
        // location.id from users is a logical device id, convert it to the driver device id
        const rtError_t convertError =
            Runtime::Instance()->ChgUserDevIdToDeviceId(descs[i].location.id, &peerDeviceIds[i]);
        COND_RETURN_ERROR(
            convertError != RT_ERROR_NONE, convertError, "Failed to convert the user device ID %u to driver device ID.",
            descs[i].location.id);
        // The owning device needs no grant: self-grant is redundant and rejected
        COND_RETURN_AND_MSG_OUTER(
            peerDeviceIds[i] == deviceId, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Setting memory pool access",
            RtFmtMsg("pool device id=%u, descList location id=%u", deviceId, descs[i].location.id),
            RtFmtMsg("descList[%zu].location.id", i), "Setting access for the pool owner device is not allowed");
        COND_RETURN_AND_MSG_OUTER(
            (descs[i].flags != RT_MEM_ACCESS_FLAGS_NONE) && (descs[i].flags != RT_MEM_ACCESS_FLAGS_READ) &&
                (descs[i].flags != RT_MEM_ACCESS_FLAGS_READWRITE),
            RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Setting memory pool access",
            RtFmtMsg("flags=%u", static_cast<uint32_t>(descs[i].flags)), RtFmtMsg("descList[%zu].flags", i),
            "Access flags must be NONE, READ or READWRITE");
        // location.id must be less than the actual physical device count
        COND_RETURN_AND_MSG_OUTER(
            peerDeviceIds[i] >= static_cast<uint32_t>(devCnt), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
            "Setting memory pool access", RtFmtMsg("location id=%u, device count=%d", descs[i].location.id, devCnt),
            RtFmtMsg("descList[%zu].location.id", i), "Location id must be less than the device count");
        // rsv must be all zero
        COND_RETURN_AND_MSG_OUTER(
            !IsRsvAllZero(descs[i].rsv), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Setting memory pool access",
            RtFmtMsg("rsv[0]=%#x", static_cast<uint32_t>(descs[i].rsv[0])), RtFmtMsg("descList[%zu].rsv", i),
            "Reserved field must be all zero");
        ConvertMemAccessDescToDrv(descs[i], peerDeviceIds[i], drvDescs[i]);
    }

    for (size_t i = 0; i < count; ++i) {
        // Revoking access (NONE) must not depend on topology: a failed peer query would block revocation
        if (descs[i].flags == RT_MEM_ACCESS_FLAGS_NONE) {
            continue;
        }
        int32_t canAccessPeer = 0;
        uint32_t peerPhyId = 0U;
        const rtError_t phyRet = driver->GetDevicePhyIdByIndex(peerDeviceIds[i], &peerPhyId);
        COND_RETURN_ERROR(
            phyRet != RT_ERROR_NONE, phyRet, "Get peer physical id failed, devIndex=%u, ret=%#x.", peerDeviceIds[i],
            static_cast<uint32_t>(phyRet));
        const rtError_t peerRet = NpuDriver::DeviceCanAccessPeer(&canAccessPeer, deviceId, peerPhyId);
        COND_RETURN_ERROR(
            peerRet != RT_ERROR_NONE, peerRet, "DeviceCanAccessPeer failed, dev=%u, peerPhyId=%u.", deviceId,
            peerPhyId);
        COND_RETURN_AND_MSG_OUTER(
            canAccessPeer == 0, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Setting memory pool access",
            RtFmtMsg("device %u cannot access peer device %u", deviceId, peerDeviceIds[i]),
            RtFmtMsg("descList[%zu].location.id", i), "Devices are not interconnected, cannot set access");
    }

    const soma_mem_pool_t pool = {.poolId = segMgr->MemPoolId(), .devId = deviceId};
    const drvError_t drvRet = halMemPoolSetAccess(pool, drvDescs.data(), count);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_BUSY, RT_GET_DRV_ERRCODE(drvRet),
        "[drv api] halMemPoolSetAccess rejected: target card already holds an access grant "
        "(revoke it with NONE before granting a new one), or lock contention, drvRetCode=%d.",
        static_cast<int32_t>(drvRet));
    DRV_PROCESS_ERROR_RETURN(
        drvRet, "Call driver api halMemPoolSetAccess failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
    return RT_ERROR_NONE;
}

rtError_t SomaApi::StreamMemPoolGetAccess(rtMemPool_t const memPool, const rtMemLocation* location, uint64_t* flags)
{
    const auto& segMgr = PoolRegistry::Instance().QueryMemPool(RtPtrToPtr<SegmentManager*>(memPool));
    COND_RETURN_AND_MSG_OUTER(
        segMgr == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Getting memory pool access", "memPool",
        RtFmtMsg(
            "The specified memory pool %p is not created, please create the memory pool before getting access",
            memPool));
    COND_RETURN_AND_MSG_OUTER(
        location->type != RT_MEMORY_LOC_DEVICE, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Getting memory pool access",
        RtFmtMsg("location type=%u", static_cast<uint32_t>(location->type)), "location->type",
        "Only DEVICE location type is supported for memory pool access");

    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    // location.id must be bounded by the actual physical device count
    int32_t devCnt = 0;
    const rtError_t cntRet = driver->GetDeviceCount(&devCnt);
    ERROR_RETURN(cntRet, "Get device count failed, retCode=%#x.", static_cast<uint32_t>(cntRet));
    // location->id from users is a logical device id, convert it to the driver device id
    uint32_t peerDeviceId = 0;
    const rtError_t convertError = Runtime::Instance()->ChgUserDevIdToDeviceId(location->id, &peerDeviceId);
    COND_RETURN_ERROR(
        convertError != RT_ERROR_NONE, convertError, "Failed to convert the user device ID %u to driver device ID.",
        location->id);
    COND_RETURN_AND_MSG_OUTER(
        peerDeviceId >= static_cast<uint32_t>(devCnt), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Getting memory pool access", RtFmtMsg("location id=%u, device count=%d", location->id, devCnt), "location->id",
        "Location id must be less than the device count");

    COND_RETURN_WARN(
        &halMemPoolGetAccess == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemPoolGetAccess does not exist");

    const soma_mem_pool_t pool = {.poolId = segMgr->MemPoolId(), .devId = segMgr->DeviceId()};
    struct drv_mem_location drvLoc = {};
    drvLoc.id = peerDeviceId;
    drvLoc.side = MEM_DEV_SIDE;
    const drvError_t drvRet = halMemPoolGetAccess(pool, &drvLoc, flags);
    DRV_PROCESS_ERROR_RETURN(
        drvRet, "Call driver api halMemPoolGetAccess failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
    COND_RETURN_AND_MSG_OUTER(
        (*flags != MEM_ACCESS_TYPE_NONE) && (*flags != MEM_ACCESS_TYPE_READ) && (*flags != MEM_ACCESS_TYPE_READWRITE),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1011, "Getting memory pool access", RtFmtMsg("flags=%" PRIu64, *flags),
        "flags", "Driver returned flags that is not a valid access type");
    return RT_ERROR_NONE;
}

rtError_t SomaApi::AlignAndValidatePoolSize(rtMemPoolProps& poolProps, size_t totalSize, size_t alignSize)
{
    COND_RETURN_ERROR(alignSize == 0, RT_ERROR_INVALID_VALUE, "Invalid memory pool align size 0.");
    if (poolProps.maxSize == 0) {
        RT_LOG(RT_LOG_DEBUG, "Create stream memory pool by default maxSize.");
        // Align the memory pool size to alignSize with down-rounding
        poolProps.maxSize = (totalSize / alignSize) * alignSize;
    } else {
        // Align the memory pool size to alignSize with up-rounding
        poolProps.maxSize = ((poolProps.maxSize + alignSize - 1) / alignSize) * alignSize;
    }

    COND_RETURN_ERROR(
        poolProps.maxSize > totalSize, RT_ERROR_INVALID_VALUE,
        "Memory pool size (%zu bytes) exceeds device total memory (%zu bytes).", poolProps.maxSize, totalSize);
    return RT_ERROR_NONE;
}

rtError_t SomaApi::CheckMemPool(SegmentManager* memPool)
{
    return PoolRegistry::Instance().CheckRemoveMemPool(memPool);
}

rtError_t SomaApi::DestroyMemPool(SegmentManager* memPool)
{
    std::shared_ptr<SegmentManager> owned;
    const rtError_t error = PoolRegistry::Instance().RemoveMemPool(memPool, owned);
    if (error != RT_ERROR_NONE) {
        return error;
    }

    owned.reset();
    return error;
}

rtError_t SomaApi::AllocFromMemPool(void** ptr, uint64_t size, rtMemPool_t memPool, int32_t streamId, ReuseFlag& flag)
{
    COND_RETURN_ERROR(ptr == nullptr, RT_ERROR_MEM_POOL_NULL, "Output pointer cannot be null for memory allocation.");
    COND_RETURN_ERROR(memPool == nullptr, RT_ERROR_MEM_POOL_NULL, "Memory pool handle is invalid.");
    COND_RETURN_ERROR(
        streamId == INVALID_STREAM_ID, RT_ERROR_MEM_POOL_NULL, "Stream ID is invalid for memory allocation.");

    // Align the allocation size to DEVICE_POOL_MIN_BLOCK_SIZE
    size = (size + DEVICE_POOL_MIN_BLOCK_SIZE - 1) & ~(DEVICE_POOL_MIN_BLOCK_SIZE - 1);

    SegmentManager* curMemPool = RtPtrToPtr<SegmentManager*>(memPool);

    Segment* seg = nullptr;
    const rtError_t error = curMemPool->SegmentAlloc(seg, size, streamId, flag);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE || seg == nullptr), RT_ERROR_MEM_POOL_ALLOC,
        "Failed to allocate segment from memory pool, size=%#" PRIx64 ", memPoolId=%#" PRIx64 ", streamId=%d.", size,
        curMemPool->MemPoolId(), streamId);

    *ptr = RtValueToPtr<void*>(seg->basePtr);
    return RT_ERROR_NONE;
}

std::shared_ptr<SegmentManager> SomaApi::QueryMemPool(rtMemPool_t memPool)
{
    if (memPool == nullptr) {
        return nullptr;
    }
    return PoolRegistry::Instance().QueryMemPool(RtPtrToPtr<SegmentManager*>(memPool));
}

rtError_t SomaApi::FreeToMemPool(void* ptr, bool forceFree)
{
    COND_RETURN_ERROR(ptr == nullptr, RT_ERROR_MEM_POOL_NULL, "Unable to free null pointer.");
    std::shared_ptr<SegmentManager> curMemPool = SomaApi::FindMemPoolByPtr(ptr);
    COND_RETURN_ERROR(
        curMemPool == nullptr, RT_ERROR_POOL_PTR_NOTFOUND,
        "Unable to locate which memory pool the pointer is in, ptr=%#" PRIx64 ".", RtPtrToValue(ptr));

    const rtError_t error = curMemPool->SegmentFree(RtPtrToValue(ptr), forceFree);
    ERROR_RETURN(error, "Unable to free ptr=%#" PRIx64 ".", RtPtrToValue(ptr));

    return RT_ERROR_NONE;
}

rtError_t SomaApi::MemPoolFreeSync(void* const ptr)
{
    COND_RETURN_ERROR(ptr == nullptr, RT_ERROR_MEM_POOL_NULL, "Unable to free null pointer.");
    const std::shared_ptr<SegmentManager> curMemPool = SomaApi::FindMemPoolByPtr(ptr);
    COND_RETURN_ERROR(
        curMemPool == nullptr, RT_ERROR_POOL_PTR_NOTFOUND,
        "Unable to locate which memory pool the pointer is in, ptr=%#" PRIx64 ".", RtPtrToValue(ptr));

    const uint64_t va = RtPtrToValue(ptr);
    COND_RETURN_ERROR(
        curMemPool->GetAllocSize(va) == 0ULL, RT_ERROR_POOL_PTR_NOTFOUND,
        "Unable to free ptr=%#" PRIx64 ", no active allocation found in memPool.", va);

    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    COND_RETURN_ERROR(driver == nullptr, RT_ERROR_DRV_NULL, "Failed to get NPU driver.");
    rtError_t error = driver->StreamMemPoolFreeSync(ptr);
    ERROR_RETURN(error, "Failed to free SOMA physical memory, ptr=%#" PRIx64 ".", va);

    error = curMemPool->SegmentFree(va, true);
    ERROR_RETURN(error, "Failed to free SOMA segment, ptr=%#" PRIx64 ".", va);
    return RT_ERROR_NONE;
}

void SomaApi::MemPoolAsyncConfig(rtMemPool_t memPool, uint64_t va, uint64_t size, SomaAsyncConfigType cfgType)
{
    SegmentManager* mempool = RtPtrToPtr<SegmentManager*>(memPool);
    const halMemPoolConfig_t config = static_cast<halMemPoolConfig_t>(cfgType);
    (void)Runtime::Instance()->CurrentContext()->Device_()->Driver_()->StreamMemPoolAsyncConfig(
        mempool->DeviceId(), mempool->MemPoolId(), va, size, config);
}

namespace {
rtError_t TrimMemPoolLegacy(SegmentManager& memPool, const uint64_t targetReserved)
{
    uint64_t busySize = 0;
    uint64_t reservedSize = 0;
    // Read both counters under the same lock so that the driver always receives a consistent snapshot.
    memPool.GetUsage(busySize, reservedSize);
    if (reservedSize < busySize) {
        RT_LOG(
            RT_LOG_ERROR, "Invalid mempool state, reserved size=%lu, busy size=%lu, memPoolId=%#" PRIx64 ".",
            reservedSize, busySize, memPool.MemPoolId());
        return RT_ERROR_INVALID_VALUE;
    }
    if (targetReserved >= reservedSize) {
        return RT_ERROR_NONE;
    }

    uint64_t size = targetReserved;
    const rtError_t error = soma_driver::StreamMemPoolTrim(
        memPool.DeviceId(), memPool.MemPoolId(), &size, busySize, reservedSize - busySize);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_WARNING, "halMemPoolTrim failed, memPoolId=%#" PRIx64 ", ret=%d.", memPool.MemPoolId(), error);
        return error;
    }
    return memPool.TrimToReserved(size);
}

rtError_t TrimMemPool(SegmentManager& memPool, const uint64_t targetReserved)
{
    // Only A5 (Ascend950) uses the two-parameter trim protocol; A2/A3 keep the legacy four-parameter protocol.
    if (Runtime::Instance()->GetChipType() != CHIP_DAVID) {
        return TrimMemPoolLegacy(memPool, targetReserved);
    }

    std::vector<mem_pool_trim_item_t> items;
    // Candidates that were submitted but not released are not retried by the later batches of the same trim,
    // otherwise every batch would resubmit the same busy segments and the retry would never make progress.
    std::unordered_set<uint64_t> notReleasedVas;
    // Collect and trim in batches: each batch only covers the remaining gap, so that the cached segments not
    // submitted to the driver stay reusable during the whole process.
    while (true) {
        rtError_t error = memPool.CollectTrimCandidates(targetReserved, items, notReleasedVas);
        if (error != RT_ERROR_NONE) {
            return error;
        }
        if (items.empty()) {
            return RT_ERROR_NONE;
        }

        const size_t itemCount = items.size();
        std::vector<uint8_t> buf;
        const size_t maxBufferItems = (buf.max_size() - sizeof(mem_pool_trim_arg_t)) / sizeof(mem_pool_trim_item_t);
        if ((itemCount > UINT32_MAX) || (itemCount > maxBufferItems)) {
            memPool.CancelTrim();
            RT_LOG(
                RT_LOG_ERROR,
                "Trim candidate count exceeds request capacity, memPoolId=%#" PRIx64
                ", itemCount=%zu, maxItemCount=%zu.",
                memPool.MemPoolId(), itemCount, std::min<size_t>(UINT32_MAX, maxBufferItems));
            return RT_ERROR_MEM_POOL_ALLOC;
        }
        try {
            buf.resize(sizeof(mem_pool_trim_arg_t) + itemCount * sizeof(mem_pool_trim_item_t));
        } catch (const std::bad_alloc&) {
            memPool.CancelTrim();
            RT_LOG(RT_LOG_ERROR, "Allocate trim arg buffer failed, memPoolId=%#" PRIx64 ".", memPool.MemPoolId());
            return RT_ERROR_MEM_POOL_ALLOC;
        }

        mem_pool_trim_arg_t* trimArg = reinterpret_cast<mem_pool_trim_arg_t*>(buf.data());
        trimArg->itemNum = static_cast<uint32_t>(itemCount);
        trimArg->rsv0 = 0U;
        trimArg->reservedSize = targetReserved;
        trimArg->actualReserved = 0UL;
        for (size_t i = 0; i < itemCount; ++i) {
            trimArg->items[i] = items[i];
        }

        error = soma_driver::StreamMemPoolTrimV2(memPool.DeviceId(), memPool.MemPoolId(), trimArg);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_WARNING, "StreamMemPoolTrimV2 failed, memPoolId=%#" PRIx64 ", ret=%d, continue reconciliation.",
                memPool.MemPoolId(), error);
        }

        const uint64_t achievedReserved = (error == RT_ERROR_NONE) ? trimArg->actualReserved : trimArg->reservedSize;
        if (achievedReserved > trimArg->reservedSize) {
            RT_LOG(
                RT_LOG_INFO, "halMemPoolTrimV2 target not fully reached (expect=%lu, actual=%lu).",
                trimArg->reservedSize, achievedReserved);
        }

        for (size_t i = 0; i < itemCount; ++i) {
            items[i].result = trimArg->items[i].result;
            if (items[i].result != SOMA_TRIM_RESULT_TRIM_SUCCESS) {
                (void)notReleasedVas.insert(items[i].va);
            }
        }

        error = memPool.TrimTo(achievedReserved, items);
        if (error != RT_ERROR_NONE) {
            return error;
        }
        if (achievedReserved <= targetReserved) {
            return RT_ERROR_NONE;
        }
    }
}
} // namespace

rtError_t SomaApi::MemPoolTrimTo(rtMemPool_t memPool, uint64_t minBytesToKeep)
{
    COND_RETURN_ERROR(memPool == nullptr, RT_ERROR_INVALID_VALUE, "MemPoolTrimTo invalid memPool: nullptr.");

    std::shared_ptr<SegmentManager> curMemPool =
        PoolRegistry::Instance().QueryMemPool(RtPtrToPtr<SegmentManager*>(memPool));
    COND_RETURN_AND_MSG_OUTER(
        curMemPool == nullptr, RT_ERROR_MEM_POOL_NULL, ErrorCode::EE1011, "Trimming a memory pool",
        RtFmtMsg("%p", memPool), "memPool", "Use a valid memory pool handle that has not been destroyed");

    // Only an out-of-range target (> pool size) is rejected here as invalid input. All other cases,
    // including a target smaller than the busy size, are not pre-judged on the host side: every candidate
    // is decided by the driver, and the host ledger is reconciled with the per-item results written back
    // by the driver (best-effort).
    const uint64_t poolSize = curMemPool->PoolSize();
    COND_RETURN_ERROR(
        minBytesToKeep > poolSize, RT_ERROR_POOL_OP_INVALID, "trimSize=%lu bytes exceeds poolSize=%lu bytes.",
        minBytesToKeep, poolSize);

    const rtError_t error = TrimMemPool(*curMemPool, minBytesToKeep);
    ERROR_RETURN(error, "Trim mem pool failed, ret=%d.", error);
    return RT_ERROR_NONE;
}

rtError_t SomaApi::MemPoolTrimImplicit(Device* const device, bool includeGraphPool)
{
    COND_RETURN_ERROR(device == nullptr, RT_ERROR_DEVICE_NULL, "MemPoolTrimImplicit invalid device: nullptr.");

    auto memPools = PoolRegistry::Instance().EnumerateMemPools(includeGraphPool);
    rtError_t lastErr = RT_ERROR_NONE;
    const uint32_t curDevId = device->Id_();
    for (const auto& memPool : memPools) {
        // Skip memory pools on other devices: trimming them is unnecessary here and only extends the sync time.
        if (memPool->DeviceId() != curDevId) {
            continue;
        }
        const uint32_t devId = memPool->DeviceId();
        const uint64_t poolId = memPool->MemPoolId();

        uint64_t targetReserved = 0;

        if (!includeGraphPool) {
            uint64_t waterMark = 0;
            const rtError_t attrError =
                device->Driver_()->StreamMemPoolGetAttr(devId, poolId, rtMemPoolAttrReleaseThreshold, &waterMark);
            if (attrError == RT_ERROR_NONE) {
                targetReserved = waterMark;
            } else if (attrError == RT_ERROR_FEATURE_NOT_SUPPORT) {
                (void)memPool->GetAttribute(rtMemPoolAttrReleaseThreshold, &waterMark);
                targetReserved = waterMark;
            } else {
                RT_LOG(
                    RT_LOG_WARNING, "Get release threshold failed, memPoolId=%#" PRIx64 ", ret=%d.", poolId, attrError);
                lastErr = attrError;
                continue;
            }
        }
        const rtError_t error = TrimMemPool(*memPool, targetReserved);
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_WARNING, "Trim mem pool failed, memPoolId=%#" PRIx64 ", ret=%d.", poolId, error);
            lastErr = error;
            continue;
        }
    }
    return lastErr;
}

bool SomaApi::InMemPoolRegion(void* const ptr)
{
    uint64_t p = RtPtrToValue(ptr);
    return PoolRegistry::Instance().InMemPoolRegion(p);
}

std::shared_ptr<SegmentManager> SomaApi::FindMemPoolByPtr(void* const ptr)
{
    const uint64_t p = RtPtrToValue(ptr);
    return PoolRegistry::Instance().FindMemPoolByPtr(p);
}

uint64_t SomaApi::GetAllocSize(void* const ptr)
{
    std::shared_ptr<SegmentManager> segMgr = FindMemPoolByPtr(ptr);
    if (segMgr == nullptr) {
        return 0;
    }
    return segMgr->GetAllocSize(RtPtrToValue(ptr));
}

} // namespace runtime
} // namespace cce
