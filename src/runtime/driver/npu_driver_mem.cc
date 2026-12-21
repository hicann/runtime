/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "common/api_enum_log.hpp"
#include "npu_driver.hpp"
#include "device_enum_desc.hpp"
#include "driver/ascend_hal.h"
#include "driver/ascend_inpackage_hal.h"
#include "runtime.hpp"
#include "enum_desc.hpp"

#ifdef CFG_DEV_PLATFORM_PC
#include "cmodel_driver.h"
#endif
#include "errcode_manage.hpp"
#include "error_message_manage.hpp"
#include "npu_driver_record.hpp"
#include "register_memory.hpp"
#include "mem_type.hpp"

#include <array>
#include <memory>
#include <new>

/* mem cacheable */
#define MEM_CACHEABLE_BIT 41
#define MEM_CACHEABLE_TYPE (0X1ULL << MEM_CACHEABLE_BIT)

namespace cce {
namespace runtime {
static constexpr uint32_t BuildMemTypeFlag(const uint32_t typeValue) { return 1U << typeValue; }

static void MapPhysicalMemTypeByPolicy(rtDrvMemProp_t* const prop, const PhysicalMemTypePolicy policy)
{
    if (policy != PhysicalMemTypePolicy::MAP_HBM_TO_DDR) {
        return;
    }

    if (prop->mem_type == MEM_HBM_TYPE) {
        prop->mem_type = MEM_DDR_TYPE;
    } else if (prop->mem_type == MEM_P2P_HBM_TYPE) {
        prop->mem_type = MEM_P2P_DDR_TYPE;
    } else {
        // no operation
    }
}

rtError_t NpuDriver::MallocHostSharedMemory(
    rtMallocHostSharedMemoryIn* const in, rtMallocHostSharedMemoryOut* const out, const uint32_t deviceId)
{
    rtError_t error = RT_ERROR_NONE;
    int32_t retVal;

    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER)) {
        if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER_PCIE_THROUGH)) {
            RT_LOG(
                RT_LOG_INFO, "Change shared memory type %u to %d.", in->flag,
                static_cast<int32_t>(HOST_MEM_MAP_DEV_PCIE_TH));
            in->flag = static_cast<uint32_t>(HOST_MEM_MAP_DEV_PCIE_TH);
        }

        RT_LOG(RT_LOG_INFO, "Shared memory type %u.", in->flag);
        struct stat buf;
        constexpr const char_t* path = "/dev/shm/";
        const std::unique_ptr<char_t[]> name(new (std::nothrow) char_t[MMPA_MAX_PATH]());
        NULL_PTR_RETURN(name, RT_ERROR_MEMORY_ALLOCATION);
        errno_t retSafe = strcpy_s(name.get(), MMPA_MAX_PATH, path);
        COND_LOG_ERROR(
            retSafe != EOK, "Failed to call strcpy_s to copy name, size=%zu, retCode=%d.",
            static_cast<size_t>(MMPA_MAX_PATH), retSafe);
        retSafe = strcat_s(name.get(), MMPA_MAX_PATH, in->name);
        COND_LOG_ERROR(
            retSafe != EOK, "Failed to call strcat_s to append name, size=%zu, retCode=%d.",
            static_cast<size_t>(MMPA_MAX_PATH), retSafe);
        retVal = stat(name.get(), &buf);

        out->fd = shm_open(
            in->name, static_cast<int32_t>(O_CREAT) | static_cast<int32_t>(O_RDWR),
            static_cast<mode_t>(S_IRUSR) | static_cast<mode_t>(S_IWUSR));

        const char_t* const logName = (in->name != nullptr) ? in->name : "";
        COND_RETURN_ERROR_MSG_CALL(
            ERR_MODULE_SYSTEM, out->fd < 0, RT_ERROR_INVALID_VALUE, "Call shm_open failed, name=%s.", logName);
        RT_LOG(RT_LOG_DEBUG, "malloc host shared memory shm_open success.");

        if (retVal == -1) {
            const int32_t err = ftruncate(out->fd, static_cast<off_t>(in->size));
            COND_GOTO_ERROR_MSG_AND_ASSIGN_CALL(
                ERR_MODULE_SYSTEM, err != 0, ERROR, error, RT_ERROR_SEC_HANDLE,
                "Malloc host shared memory failed, ftruncate failed.");
            RT_LOG(RT_LOG_DEBUG, "ftruncate success");
        } else if (in->size != static_cast<uint64_t>(buf.st_size)) {
            RT_LOG_OUTER_MSG_INVALID_PARAM_WITH_DESC(
                "Shared memory allocation", in->size, std::to_string(static_cast<uint64_t>(buf.st_size)));
            (void)close(out->fd);
            out->fd = -1;
            return RT_ERROR_INVALID_VALUE;
        } else {
            // no operation
        }
        const uint32_t mmapProt = static_cast<uint32_t>(PROT_READ) | static_cast<uint32_t>(PROT_WRITE);
        out->ptr =
            mmap(nullptr, in->size, static_cast<int32_t>(mmapProt), static_cast<int32_t>(MAP_SHARED), out->fd, 0);
        COND_GOTO_ERROR_MSG_AND_ASSIGN_CALL(
            ERR_MODULE_SYSTEM, out->ptr == static_cast<void*>(MAP_FAILED), ERROR, error, RT_ERROR_SEC_HANDLE,
            "Malloc host shared memory failed, mmap failed, size=%" PRIu64 "(bytes), retCode=%d.", in->size, error);
        RT_LOG(RT_LOG_DEBUG, "malloc host shared memory mmap success.");

        const int32_t ret = madvise(out->ptr, in->size, MADV_HUGEPAGE);
        COND_LOG_WARN(ret != 0, "madvise failed, size=%" PRIu64 "(bytes), retCode=%d.", in->size, ret);

        if (retVal == -1) {
            const uint64_t loop = (in->size / PAGE_SIZE) + (((in->size % PAGE_SIZE) == 0U) ? 0U : 1U);
            char_t* const mappedPtr = static_cast<char_t*>(out->ptr);
            for (uint64_t i = 0U; i < loop; ++i) {
                mappedPtr[PAGE_SIZE * i] = '\0';
            }
        }

        const drvError_t drvRet =
            halHostRegister(out->ptr, static_cast<UINT64>(in->size), in->flag, deviceId, &(out->devPtr));
        RT_LOG(
            RT_LOG_DEBUG,
            "halHostRegister: drvRetCode=%d, device_id=%u, "
            "sharedMemSize=%" PRIu64 "!",
            static_cast<int32_t>(drvRet), deviceId, in->size);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halHostRegister failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            error = RT_GET_DRV_ERRCODE(drvRet);
            goto RECYCLE;
        }
    } else {
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    return RT_ERROR_NONE;

RECYCLE:
    retVal = munmap(out->ptr, in->size);
    COND_LOG_ERROR(retVal != 0, "munmap failed, size=%" PRIu64 "(bytes), retCode=%d", in->size, retVal);
    out->ptr = nullptr;
ERROR:
    (void)close(out->fd);
    out->fd = -1;
    retVal = shm_unlink(in->name);
    COND_LOG_ERROR(retVal != 0, "shm_unlink failed, name=%s, retCode=%d!", in->name, retVal);
    return error;
}

rtError_t NpuDriver::FreeHostSharedMemory(rtFreeHostSharedMemoryIn* const in, const uint32_t deviceId)
{
    if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER)) {
        struct stat buf;
        constexpr const char_t* path = "/dev/shm/";
        std::array<char_t, MMPA_MAX_PATH> name{};
        errno_t secRet = strcpy_s(name.data(), name.size(), path);
        COND_LOG_ERROR(secRet != EOK, "strcpy_s failed, size=%zu(bytes), retCode=%d!", name.size(), secRet);
        secRet = strcat_s(name.data(), name.size(), in->name);
        COND_LOG_ERROR(secRet != EOK, "strcat_s failed, size=%zu(bytes), retCode=%d!", name.size(), secRet);
        /* 1980c wide&&deep temp code */
        drvError_t drvRet = DRV_ERROR_NONE;
        drvRet = halHostUnregister(in->ptr, deviceId);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halHostUnregister failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        RT_LOG(RT_LOG_DEBUG, "halHostUnregister: device_id=%u, drvRetCode=%d!", deviceId, static_cast<int32_t>(drvRet));
        int32_t ret = munmap(in->ptr, in->size);
        COND_PROC_RETURN_ERROR_MSG_CALL(
            ERR_MODULE_SYSTEM, ret != 0, RT_ERROR_SEC_HANDLE, (void)close(in->fd),
            "Call munmap failed, retCode=%d, size=%" PRIu64 "(bytes)", ret, in->size);
        RT_LOG(RT_LOG_DEBUG, "free host shared mem munmap success");

        ret = stat(name.data(), &buf);
        if ((ret == 0) && (in->size == static_cast<uint64_t>(buf.st_size))) {
            (void)close(in->fd);
            ret = shm_unlink(in->name);
            RT_LOG(RT_LOG_DEBUG, "shm_unlink name: %s, size=%" PRIu64 "", in->name, in->size);
            COND_RETURN_WARN(ret != 0, RT_ERROR_NONE, "shm_unlink failed, %s may not exist.", in->name);
        } else if ((ret == 0) && (in->size != static_cast<uint64_t>(buf.st_size))) {
            (void)close(in->fd);
            RT_LOG_OUTER_MSG_INVALID_PARAM_WITH_DESC("Releasing host shared memory", in->size, buf.st_size);
            return RT_ERROR_INVALID_VALUE;
        } else {
            RT_LOG(RT_LOG_WARNING, "%s does not exist.", in->name);
            (void)close(in->fd);
        }
    } else {
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemRegisterUbSegment(const uint32_t deviceId, const void* const addr, const size_t size)
{
    COND_RETURN_WARN(
        &halMemRegUbSegment == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemRegUbSegment does not exist");
    const uint64_t va = RtPtrToValue(addr);
    const drvError_t drvRet = halMemRegUbSegment(deviceId, va, static_cast<uint64_t>(size));
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemRegUbSegment does not support, deviceId=%u, size=%zu.", deviceId, size);
    COND_PROC_RETURN_AND_MSG_OUTER(
        drvRet == DRV_ERROR_IOCRL_FAIL, RT_ERROR_UB_MEMORY_ALREADY_REGISTERED, ErrorCode::EE1018,
        RT_LOG(
            RT_LOG_ERROR, "UB memory range is already registered, deviceId=%u, addr=%p, size=%zu.", deviceId, addr,
            size),
        "UB memory address registration", "The memory range has already been registered");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemRegUbSegment failed, drvRetCode=%d, drvDevId=%u, va=%" PRIu64 ", size=%zu.",
            static_cast<int32_t>(drvRet), deviceId, va, size);
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::HostRegister(void* ptr, uint64_t size, uint32_t type, void** devPtr, const uint32_t deviceId)
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER)) {
        RT_LOG(RT_LOG_WARNING, "This feature is not supported on the current chip type.");
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1005, "host memory address registration");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    const bool isIOMemory = ((type & RT_MEM_HOST_REGISTER_IOMEMORY) != 0U);
    const bool isReadOnly = ((type & RT_MEM_HOST_REGISTER_READONLY) != 0U);

    uint32_t flag = HOST_MEM_MAP_DEV_PCIE_TH;
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER_PCIE_THROUGH)) {
        flag = static_cast<uint32_t>(HOST_MEM_MAP_DEV);
    }

    if (isIOMemory) {
        flag = static_cast<uint32_t>(HOST_IO_MAP_DEV);
    }
    if (isReadOnly) {
        flag |= static_cast<uint32_t>(MEM_REGISTER_READ_ONLY);
    }

    // 需要pin且无IO memory语义
    if (((type & RT_MEM_HOST_REGISTER_PINNED) != 0U) && (!isIOMemory)) {
        // 有map或readonly语义
        if (((type & RT_MEM_HOST_REGISTER_MAPPED) != 0U) || (isReadOnly)) {
            flag |= static_cast<uint32_t>(MEM_REGISTER_HOST_PINNED);
        } else {
            flag = static_cast<uint32_t>(MEM_REGISTER_HOST_PINNED);
        }
    }

    RT_LOG(RT_LOG_INFO, "memory type %u.", flag);
    const drvError_t drvRet = halHostRegister(ptr, static_cast<UINT64>(size), flag, deviceId, devPtr);
    RT_LOG(
        RT_LOG_DEBUG,
        "halHostRegister: drvRetCode=%d, device_id=%u, "
        "MemSize=%" PRIu64 "!",
        static_cast<int32_t>(drvRet), deviceId, size);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halHostRegister failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
        // Driver will return error 'BUSY' when ptr re-registered. But 'BUSY' has different meaning in other interface.
        return (drvRet == DRV_ERROR_BUSY) ? RT_ERROR_HOST_MEMORY_ALREADY_REGISTERED : RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

// HostDmaMap/HostDmaUnmap 必须成对使用：任一 HAL 符号缺失或驱动不支持 DMA 映射时，统一回退到
// HostRegister/HostUnregister，由驱动层内聚兼容，上层调用方无需感知实际使用的接口。
static bool IsHostDmaApiAvailable() { return (&halHostDmaMap != nullptr) && (&halHostDmaUnmap != nullptr); }

rtError_t NpuDriver::HostDmaMap(void* ptr, uint64_t size, const uint32_t deviceId)
{
    if (Runtime::Instance()->GetConnectUbFlag()) {
        return RT_ERROR_NONE;
    }
    if (IsHostDmaApiAvailable()) {
        constexpr uint32_t flag = 0U;
        const drvError_t drvRet = halHostDmaMap(ptr, static_cast<UINT64>(size), flag, deviceId);
        RT_LOG(
            RT_LOG_DEBUG, "halHostDmaMap: drvRetCode=%d, device_id=%u, MemSize=%" PRIu64 "!",
            static_cast<int32_t>(drvRet), deviceId, size);
        if (drvRet == DRV_ERROR_NONE) {
            return RT_ERROR_NONE;
        }
        if (drvRet != DRV_ERROR_NOT_SUPPORT) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halHostDmaMap failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return (drvRet == DRV_ERROR_BUSY) ? RT_ERROR_HOST_MEMORY_ALREADY_REGISTERED : RT_GET_DRV_ERRCODE(drvRet);
        }
        RT_LOG(RT_LOG_WARNING, "halHostDmaMap is not supported, fallback to HostRegister, device_id=%u.", deviceId);
    } else {
        RT_LOG(
            RT_LOG_WARNING,
            "[drv api] halHostDmaMap or halHostDmaUnmap does not exist, fallback to HostRegister, device_id=%u.",
            deviceId);
    }

    void* devPtr = nullptr;
    const rtError_t regRet = HostRegister(ptr, size, RT_MEM_HOST_REGISTER_PINNED, &devPtr, deviceId);
    if (regRet != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Fallback HostRegister failed, device_id=%u, size=%" PRIu64 ", ret=%#x.", deviceId, size,
            regRet);
    }
    return regRet;
}

rtError_t NpuDriver::HostUnregister(void* ptr, const uint32_t deviceId, const bool supportDrvPinReg)
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER)) {
        RT_LOG(RT_LOG_WARNING, "This feature is not supported on the current chip type.");
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1005, "host memory deregistration");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    drvError_t drvRet = DRV_ERROR_NONE;
    if (!supportDrvPinReg) {
        /* 1980c wide&&deep temp code */
        uint32_t flag = HOST_MEM_MAP_DEV_PCIE_TH;
        if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER_PCIE_THROUGH)) {
            flag = static_cast<uint32_t>(HOST_MEM_MAP_DEV);
        }
        COND_PROC_RETURN_AND_MSG_OUTER(
            &halHostUnregisterEx == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
            RT_LOG(RT_LOG_WARNING, "[drv api] halHostUnregisterEx does not exist"), "Unregistering host memory",
            "The driver interface halHostUnregisterEx does not exist.");
        drvRet = halHostUnregisterEx(ptr, deviceId, static_cast<UINT32>(flag));
    } else {
        // driver will use this interface to unregister without flag in new version
        drvRet = halHostUnregister(ptr, deviceId);
        RT_LOG(RT_LOG_INFO, "call halHostUnregister return %d", static_cast<int32_t>(drvRet));
    }

    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halHostUnregister/halHostUnregisterEx failed, drvRetCode=%d, drvDevId=%u.",
            static_cast<int32_t>(drvRet), deviceId);
        return (drvRet == DRV_ERROR_NOT_EXIST) ? RT_ERROR_HOST_MEMORY_NOT_REGISTERED : RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_DEBUG, "HostUnregister: device_id=%u, drvRetCode=%d!", deviceId, static_cast<int32_t>(drvRet));
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HostDmaUnmap(void* ptr, const uint32_t deviceId)
{
    if (Runtime::Instance()->GetConnectUbFlag()) {
        return RT_ERROR_NONE;
    }
    if (IsHostDmaApiAvailable()) {
        const drvError_t drvRet = halHostDmaUnmap(ptr, deviceId);
        if (drvRet == DRV_ERROR_NONE) {
            RT_LOG(RT_LOG_DEBUG, "HostDmaUnmap: device_id=%u, drvRetCode=%d!", deviceId, static_cast<int32_t>(drvRet));
            return RT_ERROR_NONE;
        }
        if ((drvRet != DRV_ERROR_NOT_SUPPORT) && (drvRet != DRV_ERROR_NOT_EXIST)) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halHostDmaUnmap failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        RT_LOG(
            RT_LOG_WARNING,
            "halHostDmaUnmap is not supported or address is not DMA mapped, fallback to HostUnregister, "
            "device_id=%u, drvRetCode=%d.",
            deviceId, static_cast<int32_t>(drvRet));
    }

    return HostUnregister(ptr, deviceId);
}

rtError_t NpuDriver::HostGetDevPointer(void* srcPtr, uint32_t deviceId, void** dstPtr, const bool isLogError)
{
    COND_RETURN_WARN(
        &halMemHostGetDevPointer == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemHostGetDevPointer does not exist");
    COND_RETURN_WARN(
        !CheckIsSupportFeature(deviceId, FEATURE_SVM_MEM_REGISTER_QUERY_AND_GET_ATTR), RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] driver does not support halMemHostGetDevPointer.");
    const drvError_t drvRet = halMemHostGetDevPointer(srcPtr, deviceId, dstPtr);
    if (drvRet == DRV_ERROR_NOT_EXIST) {
        RT_LOG(
            RT_LOG_WARNING, "Failed to call driver api halMemHostGetDevPointer, drvRetCode=%d, drvDevId=%u.",
            static_cast<int32_t>(drvRet), deviceId);
        return RT_ERROR_INVALID_VALUE;
    }
    if (isLogError && (drvRet != DRV_ERROR_NONE)) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemHostGetDevPointer failed, drvRetCode=%d, drvDevId=%u.",
            static_cast<int32_t>(drvRet), deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(
        RT_LOG_DEBUG, "halMemHostGetDevPointer: device_id=%u, drvRetCode=%d!", deviceId, static_cast<int32_t>(drvRet));
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HostMemMapCapabilities(uint32_t deviceId, rtHacType hacType, rtHostMemMapCapability* capabilities)
{
    COND_RETURN_WARN(
        &halHostRegisterCapabilities == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halHostRegisterCapabilities does not exist");
    drvError_t drvRet = DRV_ERROR_NONE;
    UINT32 drv_capabilities;
    drvRet = halHostRegisterCapabilities(deviceId, static_cast<UINT32>(hacType), &drv_capabilities);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halHostRegisterCapabilities failed, drvRetCode=%d, drvDevId=%u, hacType=%s.",
            static_cast<int32_t>(drvRet), deviceId, HacTypeToString(hacType).c_str());
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    // 将drv_capabilities的值传递给capabilities
    *capabilities = static_cast<rtHostMemMapCapability>(drv_capabilities);
    RT_LOG(
        RT_LOG_DEBUG, "halHostRegisterCapabilities: device_id=%u, hacType=%s, capabilities=%s!", deviceId,
        HacTypeToString(hacType).c_str(), HostMemMapCapabilityToString(*capabilities).c_str());
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::ReserveMemAddress(void** devPtr, size_t size, size_t alignment, void* devAddr, uint64_t flags)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(
        &halMemAddressReserve == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemAddressReserve does not exist");

    drvRet = halMemAddressReserve(devPtr, size, alignment, devAddr, flags);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemAddressReserve does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemAddressReserve failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::ReleaseMemAddress(void* devPtr)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(
        &halMemAddressFree == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemAddressFree does not exist");

    drvRet = halMemAddressFree(devPtr);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] ReleaseMemAddress does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemAddressFree failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MallocPhysical(rtDrvMemHandle* handle, size_t size, rtDrvMemProp_t* prop, uint64_t flags)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(&halMemCreate == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemCreate does not exist");
    const Runtime* const rtInstance = Runtime::Instance();
    const rtChipType_t chipType = rtInstance->GetChipType();
    // The mem_type definitions of acl and runtime is different from drvier.
    DevProperties properties;
    const auto error = GET_DEV_PROPERTIES(chipType, properties);
    COND_RETURN_WARN(
        error != RT_ERROR_NONE, RT_ERROR_FEATURE_NOT_SUPPORT, "Failed to access device properties when chipType=%d.",
        chipType);

    if ((properties.memInfoMapType & MAP_WHEN_SET_INFO) != 0) {
        if (prop->mem_type == RT_MEMORYINFO_DDR) { // acl&runtime DDR -> 0 HBM -> 1; driver DDR -> 1 HBM -> 0
            prop->mem_type = RT_MEMORYINFO_HBM;    // so pass 1 to driver which means DDR type.
        }
    }
    MapPhysicalMemTypeByPolicy(prop, properties.physicalMemTypePolicy);

    drvRet = halMemCreate(RtPtrToPtr<drv_mem_handle_t**>(handle), size, RtPtrToPtr<struct drv_mem_prop*>(prop), flags);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemCreate does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        const rtError_t rtErrorCode = RT_GET_DRV_ERRCODE(drvRet);
        const std::string errorStr = RT_GET_ERRDESC(rtErrorCode);
        const char_t* const idType = (prop->side == MEM_HOST_NUMA_SIDE) ? "NUMA_ID" : "DEVICE_ID";
        DRV_ERROR_PROCESS(
            drvRet,
            "Call driver api halMemCreate failed, drvRetCode=%d, size=%zu(bytes), flags=%#" PRIx64
            ", side=%s, devid=%s(%u), pg_type=%s, mem_type=%s, %s.",
            static_cast<int32_t>(drvRet), size, flags, DrvMemSideToName(static_cast<drv_mem_side>(prop->side)).c_str(),
            idType, prop->devid, DrvMemPageTypeToName(static_cast<drv_mem_pg_type>(prop->pg_type)).c_str(),
            DrvMemTypeToName(static_cast<drv_mem_type>(prop->mem_type)).c_str(), errorStr.c_str());
        return rtErrorCode;
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::FreePhysical(rtDrvMemHandle handle)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(&halMemRelease == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemRelease does not exist");

    drvRet = halMemRelease(RtPtrToPtr<drv_mem_handle_t*>(handle));
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemRelease does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemRelease failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MapMem(void* devPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_PROC_RETURN_AND_MSG_OUTER(
        &halMemMap == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
        RT_LOG(RT_LOG_WARNING, "[drv api] halMemMap does not exist"), "Mapping physical memory to a virtual address",
        "The driver interface halMemMap does not exist.");

    drvRet = halMemMap(devPtr, size, offset, RtPtrToPtr<drv_mem_handle_t*>(handle), flags);
    COND_PROC_RETURN_AND_MSG_OUTER(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
        RT_LOG(RT_LOG_WARNING, "[drv api] halMemMap does not support."), "Mapping physical memory to a virtual address",
        "The driver interface halMemMap does not support memory mapping.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemMap failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MemMapNoAccess(void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags)
{
    COND_RETURN_WARN(
        &halMemMapNoAccess == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemMapNoAccess does not exist");

    const drvError_t drvRet = halMemMapNoAccess(virPtr, size, offset, RtPtrToPtr<drv_mem_handle_t*>(handle), flags);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemMapNoAccess does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemMapNoAccess failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::UnmapMem(void* devPtr)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_PROC_RETURN_AND_MSG_OUTER(
        &halMemUnmap == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
        RT_LOG(RT_LOG_WARNING, "[drv api] halMemUnmap does not exist"),
        "Unmapping physical memory from a virtual address", "The driver interface halMemUnmap does not exist.");

    drvRet = halMemUnmap(devPtr);
    COND_PROC_RETURN_AND_MSG_OUTER(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
        RT_LOG(RT_LOG_WARNING, "[drv api] halMemUnmap does not support."),
        "Unmapping physical memory from a virtual address",
        "The driver interface halMemUnmap does not support memory unmapping.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemUnmap failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MemSetAccess(void* virPtr, size_t size, rtMemAccessDesc* desc, size_t count)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(
        &halMemSetAccess == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemSetAccess does not exist");

    drvRet = halMemSetAccess(virPtr, size, RtPtrToPtr<struct drv_mem_access_desc*>(desc), count);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemSetAccess does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemSetAccess failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MemGetAccess(void* virPtr, rtMemLocation* location, uint64_t* flags)
{
    COND_RETURN_WARN(
        &halMemGetAccess == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemGetAccess does not exist");

    const drvError_t drvRet = halMemGetAccess(virPtr, RtPtrToPtr<struct drv_mem_location*>(location), flags);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemGetAccess does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemGetAccess failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::GetAllocationGranularity(
    const rtDrvMemProp_t* prop, rtDrvMemGranularityOptions option, size_t* granularity)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(
        &halMemGetAllocationGranularity == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemGetAllocationGranularity does not exist");

    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    DevProperties properties;
    const auto error = GET_DEV_PROPERTIES(chipType, properties);
    COND_RETURN_WARN(
        error != RT_ERROR_NONE, RT_ERROR_FEATURE_NOT_SUPPORT, "Failed to access device properties when chipType=%d.",
        chipType);

    rtDrvMemProp_t mappedProp = *prop;
    MapPhysicalMemTypeByPolicy(&mappedProp, properties.physicalMemTypePolicy);
    drvRet = halMemGetAllocationGranularity(
        RtPtrToPtr<const struct drv_mem_prop*>(&mappedProp), static_cast<drv_mem_granularity_options>(option),
        granularity);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemGetAllocationGranularity does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemGetAllocationGranularity failed, drvRetCode=%d.",
            static_cast<int32_t>(drvRet));
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

static bool TransSharedHandleType(rtMemSharedHandleType handleType, drv_mem_handle_type& drvHandleType)
{
    bool isValid = true;
    switch (handleType) {
        case RT_MEM_SHARE_HANDLE_TYPE_DEFAULT:
            drvHandleType = MEM_HANDLE_TYPE_NONE;
            break;
        case RT_MEM_SHARE_HANDLE_TYPE_FABRIC:
            drvHandleType = MEM_HANDLE_TYPE_FABRIC;
            break;
        default:
            isValid = false;
            break;
    }
    return isValid;
}

rtError_t NpuDriver::ExportToShareableHandle(
    rtDrvMemHandle handle, rtDrvMemHandleType handleType, uint64_t flags, uint64_t* shareableHandle)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(
        &halMemExportToShareableHandle == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemExportToShareableHandle does not exist");

    drvRet = halMemExportToShareableHandle(
        RtPtrToPtr<drv_mem_handle_t*>(handle), static_cast<drv_mem_handle_type>(handleType), flags, shareableHandle);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemExportToShareableHandle does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemExportToShareableHandle failed, drvRetCode=%d.",
            static_cast<int32_t>(drvRet));
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::ExportToShareableHandleV2(
    rtDrvMemHandle handle, rtMemSharedHandleType handleType, uint64_t flags, void* shareableHandle)
{
    if (handleType == RT_MEM_SHARE_HANDLE_TYPE_DEFAULT) {
        return NpuDriver::ExportToShareableHandle(
            handle, RT_MEM_HANDLE_TYPE_NONE, flags, RtPtrToPtr<uint64_t*>(shareableHandle));
    }
    drv_mem_handle_type drvHandleType = MEM_HANDLE_TYPE_NONE;
    COND_RETURN_ERROR(
        !TransSharedHandleType(handleType, drvHandleType), RT_ERROR_INVALID_VALUE, "Invalid handle type: UNKNOWN(%d)",
        static_cast<int32_t>(handleType));
    COND_RETURN_WARN(
        &halMemExportToShareableHandleV2 == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemExportToShareableHandleV2 does not exist");
    const drvError_t drvRet = halMemExportToShareableHandleV2(
        RtPtrToPtr<drv_mem_handle_t*>(handle), drvHandleType, flags,
        RtPtrToPtr<struct MemShareHandle*>(shareableHandle));
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemExportToShareableHandleV2 does not support.");
    COND_RETURN_ERROR(
        drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet),
        "[drv api]halMemExportToShareableHandleV2 failed. drvRetCode=%d.", static_cast<int32_t>(drvRet));
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::ImportFromShareableHandle(uint64_t shareableHandle, int32_t devId, rtDrvMemHandle* handle)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(
        &halMemImportFromShareableHandle == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemImportFromShareableHandle does not exist");

    drvRet = halMemImportFromShareableHandle(
        shareableHandle, static_cast<uint32_t>(devId), RtPtrToPtr<drv_mem_handle_t**>(handle));
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemImportFromShareableHandle does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemImportFromShareableHandle failed, drvRetCode=%d, drvDevId=%d.",
            static_cast<int32_t>(drvRet), devId);
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::ImportFromShareableHandleV2(
    const void* shareableHandle, rtMemSharedHandleType handleType, int32_t devId, rtDrvMemHandle* handle)
{
    if (handleType == RT_MEM_SHARE_HANDLE_TYPE_DEFAULT) {
        return NpuDriver::ImportFromShareableHandle(
            *RtPtrToPtr<uint64_t*>(RtPtrToUnConstPtr<void*>(shareableHandle)), devId, handle);
    }
    drv_mem_handle_type drvHandleType = MEM_HANDLE_TYPE_NONE;
    COND_RETURN_ERROR(
        !TransSharedHandleType(handleType, drvHandleType), RT_ERROR_INVALID_VALUE, "Invalid handle type: UNKNOWN(%d)",
        static_cast<int32_t>(handleType));
    COND_RETURN_WARN(
        &halMemImportFromShareableHandleV2 == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemImportFromShareableHandleV2 does not exist");
    const drvError_t drvRet = halMemImportFromShareableHandleV2(
        drvHandleType, RtPtrToPtr<struct MemShareHandle*>(RtPtrToUnConstPtr<void*>(shareableHandle)),
        static_cast<uint32_t>(devId), RtPtrToPtr<drv_mem_handle_t**>(handle));
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemImportFromShareableHandleV2 does not support.");
    COND_RETURN_ERROR(
        drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet),
        "[drv api]halMemImportFromShareableHandleV2 failed. drvRetCode=%d, device_id=%d.", static_cast<int32_t>(drvRet),
        devId);
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::SetPidToShareableHandle(uint64_t shareableHandle, int32_t pid[], uint32_t pidNum)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    COND_RETURN_WARN(
        &halMemSetPidToShareableHandle == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemSetPidToShareableHandle does not exist");

    drvRet = halMemSetPidToShareableHandle(shareableHandle, pid, pidNum);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemSetPidToShareableHandle does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemSetPidToShareableHandle failed, drvRetCode=%d.",
            static_cast<int32_t>(drvRet));
    }

    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::GetServerIdAndshareableHandle(
    rtMemSharedHandleType handleType, const void* sharehandle, uint32_t* serverId, uint64_t* shareableHandle)
{
    if (handleType == RT_MEM_SHARE_HANDLE_TYPE_FABRIC) {
        COND_RETURN_WARN(
            &halMemTransShareableHandle == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
            "[drv api] halMemTransShareableHandle does not exist");
        drv_mem_handle_type drvHandleType = MEM_HANDLE_TYPE_NONE;
        COND_RETURN_ERROR(
            !TransSharedHandleType(handleType, drvHandleType), RT_ERROR_INVALID_VALUE,
            "Invalid handle type: UNKNOWN(%d)", static_cast<int32_t>(handleType));
        const drvError_t drvRet = halMemTransShareableHandle(
            drvHandleType, RtPtrToPtr<struct MemShareHandle*>(RtPtrToUnConstPtr<void*>(sharehandle)), serverId,
            shareableHandle);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halMemTransShareableHandle failed, drvRetCode=%d.",
                static_cast<int32_t>(drvRet));
        }
        return RT_GET_DRV_ERRCODE(drvRet);
    } else if (handleType == RT_MEM_SHARE_HANDLE_TYPE_DEFAULT) {
        *shareableHandle = *RtPtrToPtr<uint64_t*>(RtPtrToUnConstPtr<void*>(sharehandle));
        return RT_ERROR_NONE;
    } else {
        RT_LOG(RT_LOG_ERROR, "Invalid handle type: UNKNOWN(%d).", static_cast<int32_t>(handleType));
        return RT_ERROR_INVALID_VALUE;
    }
}

rtError_t NpuDriver::PcieHostRegister(void* const addr, const uint64_t size, const uint32_t deviceId, void*& outAddr)
{
    const drvError_t drvRet =
        halHostRegister(addr, static_cast<UINT64>(size), static_cast<UINT32>(DEV_SVM_MAP_HOST), deviceId, &outAddr);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "[drv api] halHostRegister failed, chip type=%d, drvRetCode=%d",
            static_cast<int32_t>(chipType_), static_cast<int32_t>(drvRet));
        return RT_ERROR_DRV_ERR;
    }

    RT_LOG(RT_LOG_DEBUG, "device_id=%u, size=%" PRIu64, deviceId, size);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::PcieHostUnRegister(void* const addr, const uint32_t deviceId)
{
    const drvError_t drvRet = halHostUnregister(addr, deviceId);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "[drv api] halHostUnregister failed, chip type=%d, drvRetCode=%d",
            static_cast<int32_t>(chipType_), static_cast<int32_t>(drvRet));
        return RT_ERROR_DRV_ERR;
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemPrefetchToDevice(const void* const devPtr, const uint64_t len, const int32_t deviceId)
{
    uint32_t logicDevId = 0U;
    drvError_t drvRet = drvDeviceGetIndexByPhyId(static_cast<uint32_t>(deviceId), &logicDevId);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvDeviceGetIndexByPhyId failed, drvRetCode=%d, drvDevId=%d.",
            static_cast<int32_t>(drvRet), deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    drvRet = drvMemPrefetchToDevice(
        RtPtrToPtr<DVdeviceptr>(devPtr), static_cast<size_t>(len), static_cast<DVdevice>(logicDevId));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet,
            "Call driver api drvMemPrefetchToDevice failed, drvRetCode=%d, drvDevId=%u, len=%" PRIu64 "(bytes).",
            static_cast<int32_t>(drvRet), logicDevId, len);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemAddressTranslate(const int32_t deviceId, const uint64_t vptr, uint64_t* const pptr)
{
    const drvError_t drvRet = drvMemAddressTranslate(static_cast<UINT64>(vptr), RtPtrToPtr<UINT64*>(pptr));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvMemAddressTranslate failed, drvRetCode=%d, drvDevId=%d, vptr=%#" PRIx64 ".",
            static_cast<int32_t>(drvRet), deviceId, vptr);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_DEBUG, "device_id=%d, vptr=%#" PRIx64 ", offset=%#" PRIx64, deviceId, vptr, *pptr);
    return RT_ERROR_NONE;
}

TIMESTAMP_EXTERN(drvMemsetD8);
rtError_t NpuDriver::MemSetSync(
    const void* const devPtr, const uint64_t destMax, const uint32_t val, const uint64_t cnt)
{
    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_DrvMemsetD8));
    TIMESTAMP_BEGIN(drvMemsetD8);
    const drvError_t drvRet = drvMemsetD8(
        RtPtrToPtr<DVdeviceptr>(devPtr), static_cast<size_t>(destMax), static_cast<UINT8>(val),
        static_cast<size_t>(cnt));
    TIMESTAMP_END(drvMemsetD8);
    record.SaveRecord();

    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet,
            "Call driver api drvMemsetD8 failed, drvRetCode=%d, destMax=%" PRIu64 ", value=%u, count=%" PRIu64 ".",
            static_cast<int32_t>(drvRet), destMax, val, cnt);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemAdvise(void* const devPtr, const uint64_t cnt, const uint32_t advise, const uint32_t devid)
{
    COND_RETURN_WARN(&halMemAdvise == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halMemAdvise does not exist.");
    const drvError_t drvRet =
        halMemAdvise(RtPtrToPtr<DVdeviceptr>(devPtr), static_cast<size_t>(cnt), advise, static_cast<DVdevice>(devid));
    if (drvRet != DRV_ERROR_NONE) {
        if ((drvRet == DRV_ERROR_INVALID_VALUE) &&
            (advise == RT_ADVISE_ACCESS_READWRITE || advise == RT_ADVISE_ACCESS_READONLY)) {
            RT_LOG(
                RT_LOG_WARNING, "[drv api] old version does not support the advise, advise=%u, device_id=%u", advise,
                devid);
        } else {
            DRV_ERROR_PROCESS(
                drvRet,
                "Call driver api halMemAdvise failed, drvRetCode=%u, drvDevId=%u, count=%" PRIu64 ", advise=%u.",
                static_cast<uint32_t>(drvRet), devid, cnt, advise);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemManagedAdvise(
    const void* const ptr, uint64_t size, uint16_t advise, rtMemManagedLocation location)
{
    COND_RETURN_WARN(
        &halMemManagedAdvise == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halMemManagedAdvise does not exist.");

    struct drv_uvm_location drvUvmLocation;
    drvUvmLocation.type = static_cast<drv_uvm_location_type>(location.type);
    drvUvmLocation.id = location.id;
    const drvError_t drvRet =
        halMemManagedAdvise(RtPtrToPtr<DVdeviceptr>(ptr), static_cast<size_t>(size), advise, drvUvmLocation);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemManagedAdvise failed, drvRetCode=%u, size=%" PRIu64 ", advise=%hu.",
            static_cast<uint32_t>(drvRet), size, advise);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "MemManagedAdvise success, advise=%hu", advise);

    return RT_ERROR_NONE;
}

/* ========================================================
 * Subcategory: Alloc and Free
 * ======================================================== */

rtError_t NpuDriver::HostMemAlloc(
    void** const dptr, const uint64_t size, const uint32_t deviceId, const uint16_t moduleId, const uint32_t vaFlag,
    const uint32_t hostMemMallocPolicy)
{
    uint64_t drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_HOST);
    if (vaFlag == 1U) {
        // 接口cfg里面配置了使用UVA特性，但是驱动不支持，直接返回
        COND_RETURN_WARN(
            !CheckIsSupportFeature(deviceId, FEATURE_SVM_MEM_HOST_UVA), RT_ERROR_DRV_NOT_SUPPORT,
            "[drv api] driver does not support uva feature.");
        drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_HOST_UVA);
    }

    if (hostMemMallocPolicy != UINT32_MAX) {
        drvFlag &= ~(static_cast<uint64_t>(MEM_PAGE_HUGE) | static_cast<uint64_t>(MEM_PAGE_GIANT));
        if (hostMemMallocPolicy == RT_HOST_MEM_MALLOC_HUGE_2M_ONLY) {
            drvFlag |= static_cast<uint64_t>(MEM_PAGE_HUGE);
        } else if (hostMemMallocPolicy == RT_HOST_MEM_MALLOC_HUGE_1G_ONLY) {
            drvFlag |= static_cast<uint64_t>(MEM_PAGE_GIANT);
        } else if (hostMemMallocPolicy == RT_HOST_MEM_MALLOC_NORMAL) {
            // 4k page allocation requires no additional flag.
        } else {
            return RT_ERROR_INVALID_VALUE;
        }
    }
    drvFlag = FlagAddModuleId(drvFlag, moduleId);
    const drvError_t drvRet = halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_MALLOC_ERROR_PROCESS(
            drvRet, moduleId,
            "Call driver api halMemAlloc failed, drvRetCode=%d, "
            "size=%" PRIu64 "(bytes), drvDevId=%u, drvFlag=%#" PRIx64 ", moduleId=%hu.",
            static_cast<int32_t>(drvRet), size, deviceId, drvFlag, moduleId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HostMemFree(void* const dptr)
{
#ifndef CFG_DEV_PLATFORM_PC
    const drvError_t drvRet = halMemFree(dptr);
#else
    const drvError_t drvRet = cmodelDrvFreeHost(dptr);
#endif
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemFree failed, drvRetCode=%d, host addr=%#" PRIx64 ".",
            static_cast<int32_t>(drvRet), RtPtrToValue(dptr));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::ManagedMemAlloc(
    void** const dptr, const uint64_t size, const ManagedMemFlag flag, const uint32_t deviceId, const uint16_t moduleId)
{
    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_MngMalloc));
    const rtError_t drvRet = ManagedMemAllocInner(dptr, size, flag, deviceId, moduleId);
    record.SaveRecord();
    return drvRet;
}

rtError_t NpuDriver::ManagedMemAllocInner(
    void** const dptr, const uint64_t size, const ManagedMemFlag flag, const uint32_t deviceId,
    const uint16_t moduleId) const
{
    drvError_t drvRet;
    uint32_t hugePage = 1U;
    uint64_t drvFlag = 0;
    bool needRetry = false;

    if (size > HUGE_PAGE_MEM_CRITICAL_VALUE && flag != MANAGED_MEM_UVM) {
        drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_HUGE) |
                  static_cast<uint64_t>(NODE_TO_DEVICE(deviceId));
        drvFlag = FlagAddModuleId(drvFlag, moduleId);
        needRetry = true;
    } else if (size > HUGE_PAGE_MEM_CRITICAL_VALUE && flag == MANAGED_MEM_UVM) {
        drvFlag = static_cast<uint64_t>(MEM_UVM) | static_cast<uint64_t>(MEM_PAGE_HUGE);
    } else {
        hugePage = 0U;
        drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_NORMAL) |
                  static_cast<uint64_t>(NODE_TO_DEVICE(deviceId));
        drvFlag = FlagAddModuleId(drvFlag, moduleId);
    }

    drvRet = halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag));
    if (needRetry && drvRet != DRV_ERROR_NONE) {
        drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_NORMAL) |
                  static_cast<uint64_t>(NODE_TO_DEVICE(deviceId));
        drvFlag = FlagAddModuleId(drvFlag, moduleId);
        drvRet = halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag));
        hugePage = 0U;
    }

    if (drvRet != DRV_ERROR_NONE) {
        const rtError_t rtErrorCode = RT_GET_DRV_ERRCODE(drvRet);
        const std::string errorStr = RT_GET_ERRDESC(rtErrorCode);
        const char_t* const flagName =
            (flag == MANAGED_MEM_RW) ?
                "MANAGED_MEM_RW" :
                ((flag == MANAGED_MEM_EX) ? "MANAGED_MEM_EX" :
                                            ((flag == MANAGED_MEM_UVM) ? "MANAGED_MEM_UVM" : "UNKNOWN"));
        DRV_MALLOC_ERROR_PROCESS(
            drvRet, moduleId,
            "Call driver api halMemAlloc failed, drvRetCode=%d, drvDevId=%u, "
            "size=%" PRIu64 "(bytes), flag=%s(%d), drvFlag=%#" PRIx64 ", %s.",
            static_cast<int32_t>(drvRet), deviceId, size, flagName, static_cast<int32_t>(flag), drvFlag,
            errorStr.c_str());
        return rtErrorCode;
    }

    RT_LOG(
        RT_LOG_INFO, "Manager mem alloc, device_id=%u, size=%" PRIu64 ", flag=" RT_ENUM_LOG_FORMAT("%d") ", huge=%u.",
        deviceId, size, RT_ENUM_LOG_VALUE(static_cast<int32_t>(flag), Driver::ManagedMemFlagToString(flag)), hugePage);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::ManagedMemFree(const void* const dptr)
{
    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_MngFree));
    const drvError_t drvRet = halMemFree(RtPtrToUnConstPtr<void*>(dptr));
    record.SaveRecord();
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemFree failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

static rtError_t DevMemAllocByFlag(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint64_t drvFlag,
    const DevMemAllocConfig* const config)
{
    const drvError_t drvRet = halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag));
    if (drvRet == DRV_ERROR_NONE) {
        if ((dptr == nullptr) || (*dptr == nullptr)) {
            RtLogErrorLevelControl(
                config->isLogError,
                "halMemAlloc returned a null pointer, size=%" PRIu64 "(bytes), type=%u, drvFlag=%#" PRIx64 ".", size,
                type, drvFlag);
            return RT_ERROR_DRV_PTRNULL;
        }
        return RT_ERROR_NONE;
    }

    const rtError_t rtErrorCode = RT_GET_DRV_ERRCODE(drvRet);
    if (config->isLogError) {
        const std::string errorStr = RT_GET_ERRDESC(rtErrorCode);
        DRV_MALLOC_ERROR_PROCESS(
            drvRet, FlagGetModuleId(drvFlag),
            "Call driver api halMemAlloc failed, drvRetCode=%d, size=%" PRIu64 "(bytes), type=%u, drvFlag=%#" PRIx64
            ", %s.",
            static_cast<int32_t>(drvRet), size, type, drvFlag, errorStr.c_str());
    } else {
        RT_LOG(
            RT_LOG_WARNING,
            "[drv api] halMemAlloc failed:size=%" PRIu64 "(bytes), type=%u, drvFlag=%#" PRIx64 ", drvRetCode=%d.", size,
            type, drvFlag, static_cast<int32_t>(drvRet));
    }
    return rtErrorCode;
}

rtError_t NpuDriver::DevMemAlloc1GHugePage(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint64_t flag, const uint32_t memPolicy,
    const DevMemAllocConfig* const config) const
{
    const rtError_t ret = CheckIfSupport1GHugePage();
    if (ret != RT_ERROR_NONE) {
        RtLogErrorLevelControl(config->isLogError, "1G hugePage is not supported on current version");
        return ret;
    }

    rtMemType_t tempType = type;
    tempType = tempType & MEM_ALLOC_TYPE_BIT;
    if (tempType != RT_MEMORY_DEFAULT) {
        if (((tempType & RT_MEMORY_HBM) != RT_MEMORY_HBM) && ((tempType & RT_MEMORY_P2P_HBM) != RT_MEMORY_P2P_HBM) &&
            ((tempType & RT_MEMORY_DDR)) != RT_MEMORY_DDR && ((tempType & RT_MEMORY_P2P_DDR) != RT_MEMORY_P2P_DDR)) {
            RtLogErrorLevelControl(config->isLogError, "Only support hbm or ddr memory, type=%d.", type);
            return RT_ERROR_INVALID_VALUE;
        }
    }

    if ((memPolicy != RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY) && (memPolicy != RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY_P2P)) {
        RtLogErrorLevelControl(config->isLogError, "memory policy is not supported, memory policy=%u.", memPolicy);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    uint64_t drvFlag = static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_PAGE_GIANT) |
                       static_cast<uint64_t>(MEM_TYPE_HBM) | flag;
    if (memPolicy == RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY_P2P) {
        drvFlag |= static_cast<uint64_t>(MEM_ADVISE_P2P);
    }

    return DevMemAllocByFlag(dptr, size, type, drvFlag, config);
}

rtError_t NpuDriver::DevMemAllocOnline(
    void** const dptr, const uint64_t size, rtMemType_t type, const uint64_t flag,
    const DevMemAllocConfig* const config)
{
    const uint32_t memPolicy = static_cast<uint32_t>(type) & (~(static_cast<uint32_t>(MEM_ALLOC_TYPE_BIT)));
    type = type & MEM_ALLOC_TYPE_BIT;
    rtError_t ret = transMemAttribute(memPolicy, &type);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }
    if (type == RT_MEMORY_TS) {
        type = Runtime::Instance()->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, size);
    }
    RT_LOG(
        RT_LOG_DEBUG, "type=%u, size=%" PRIu64 ", chip type=%d, policy=0x%x, flag=%#" PRIx64 ".", type, size, chipType_,
        memPolicy, flag);
    if ((memPolicy == RT_MEMORY_POLICY_NONE) || (memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_FIRST) ||
        (memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_FIRST_P2P)) {
        if (size > HUGE_PAGE_MEM_CRITICAL_VALUE) {
            ret = DevMemAllocHugePage(dptr, size, type, flag, config);
            if (ret == RT_ERROR_NONE) {
                return RT_ERROR_NONE;
            }
            RT_LOG(
                RT_LOG_WARNING,
                "Malloc hugePage failed, type=%u, size=%" PRIu64 "(bytes), ret=%d, try malloc normalPage", type, size,
                ret);
        }
        ret = DevMemAllocNormalPage(dptr, size, type, flag, config);
        if (ret != RT_ERROR_NONE) {
            RtLogErrorLevelControl(
                config->isLogError,
                "Malloc normalPage failed, type=%u, size=%" PRIu64 "(bytes), memPolicy=%u, flag=%#" PRIx64
                ", drvRetCode=%d!",
                type, size, memPolicy, flag, ret);
            return ret;
        }
        return RT_ERROR_NONE;
    }

    if ((memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_ONLY) || (memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_ONLY_P2P)) {
        ret = DevMemAllocHugePage(dptr, size, type, flag, config);
        if (ret != RT_ERROR_NONE) {
            RtLogErrorLevelControl(
                config->isLogError,
                "Malloc hugePage failed, type=%u, size=%" PRIu64 "(bytes), memPolicy=%u, flag=%#" PRIx64
                ", drvRetCode=%d!",
                type, size, memPolicy, flag, ret);
            return ret;
        }
        return RT_ERROR_NONE;
    }

    if ((memPolicy == RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY) || (memPolicy == RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY_P2P)) {
        // 1G giant page allocator never honored readOnlyFlag / cpOnlyFlag, keep that behavior
        ret = DevMemAlloc1GHugePage(dptr, size, type, flag & ~DEV_MEM_ACCESS_BITS_MASK, memPolicy, config);
        if (ret != RT_ERROR_NONE) {
            RtLogErrorLevelControl(
                config->isLogError,
                "Malloc 1G hugePage failed, type=%u, size=%" PRIu64 "(bytes), memPolicy=%u, flag=%#" PRIx64
                ", drvRetCode=%d!",
                type, size, memPolicy, flag, ret);
            return ret;
        }
        return RT_ERROR_NONE;
    }

    // Any other memory policy falls back to normal page allocation.
    ret = DevMemAllocNormalPage(dptr, size, type, flag, config);
    if (ret != RT_ERROR_NONE) {
        RtLogErrorLevelControl(
            config->isLogError,
            "Malloc normalPage failed, type=%u, size=%" PRIu64 "(bytes), memPolicy=%u, flag=%#" PRIx64
            ", drvRetCode=%d!",
            type, size, memPolicy, flag, ret);
        return ret;
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevMemAllocHugePolicyPageOffline(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint64_t flag,
    const DevMemAllocConfig* const config) const
{
    if ((type == RT_MEMORY_TS) && ((GetDevProperties().hugePolicyFlag & TS_4G_CONTIGUOUS_PHY) != 0)) {
        const uint64_t drvFlag = static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_ADVISE_TS) |
                                 static_cast<uint64_t>(MEM_ADVISE_4G) | flag;
        return DevMemAllocByFlag(dptr, size, type, drvFlag, config);
    }

    if ((type == RT_MEMORY_P2P_DDR) && ((GetDevProperties().hugePolicyFlag & P2P_ALIGNED) != 0)) {
        const uint64_t nonHugeDrvFlag = static_cast<uint64_t>(MEM_SVM) | static_cast<uint64_t>(MEM_TYPE_DDR) |
                                        static_cast<uint64_t>(MEM_ADVISE_P2P) |
                                        static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | flag;
        if (size > HUGE_PAGE_MEM_CRITICAL_VALUE) {
            const uint64_t drvFlag = nonHugeDrvFlag | static_cast<uint64_t>(MEM_PAGE_HUGE);
            if (halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag)) == DRV_ERROR_NONE) {
                return RT_ERROR_NONE;
            }
        }
        return DevMemAllocByFlag(dptr, size, type, nonHugeDrvFlag, config);
    }

    if (size > HUGE_PAGE_MEM_CRITICAL_VALUE) {
        const uint64_t drvFlag =
            static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_HUGE) | flag;
        if (halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag)) == DRV_ERROR_NONE) {
            return RT_ERROR_NONE;
        }
    }

    const uint64_t drvFlag =
        static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_NORMAL) | flag;
    return DevMemAllocByFlag(dptr, size, type, drvFlag, config);
}

rtError_t NpuDriver::DevMemAllocPolicyOffline(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint64_t flag, const uint32_t memPolicy,
    const DevMemAllocConfig* const config) const
{
    if ((memPolicy == RT_MEMORY_POLICY_NONE) || (memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_FIRST) ||
        (memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_FIRST_P2P)) {
        return DevMemAllocHugePolicyPageOffline(dptr, size, type, flag, config);
    }

    if (memPolicy == RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY) {
        if (config->isLogError) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1006, "Allocating device memory", MemoryPolicyToString(memPolicy),
                "The offline allocation path does not support 1 GB huge pages with this policy");
        } else {
            RT_LOG(
                RT_LOG_WARNING, "Memory policy %s is not supported on this offline allocation path.",
                MemoryPolicyToString(memPolicy).c_str());
        }
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    uint64_t drvFlag = 0U;
    if ((memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_ONLY) || (memPolicy == RT_MEMORY_POLICY_HUGE_PAGE_ONLY_P2P)) {
        drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_HUGE) | flag;
    } else {
        drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_NORMAL) | flag;
    }

    return DevMemAllocByFlag(dptr, size, type, drvFlag, config);
}

rtError_t NpuDriver::DevMemAllocOffline(
    void** const dptr, const uint64_t size, rtMemType_t type, const uint64_t flag,
    const DevMemAllocConfig* const config) const
{
    const uint32_t memPolicy = type & static_cast<uint32_t>(~MEM_ALLOC_TYPE_BIT);
    type = type & MEM_ALLOC_TYPE_BIT;
    rtError_t ret = transMemAttribute(memPolicy, &type);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }
    if (type == RT_MEMORY_TS) {
        Runtime* const rtInstance = Runtime::Instance();
        type = rtInstance->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, size);
    }
    const uint64_t nodeId = flag & static_cast<uint64_t>(MEM_DEVID_MASK);
    const uint32_t deviceId = static_cast<uint32_t>(DEVICE_TO_NODE(nodeId));
    RT_LOG(
        RT_LOG_DEBUG, "device offline alloc size=%" PRIu64 "(bytes), type=%u, device_id=%u, chipType=%d.", size, type,
        deviceId, chipType_);

    if (IsOfflineNotSupportMemType(type)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1006, "Allocating device memory in offline mode",
            "Parameter type value " + MemTypeToString(type), "The current SoC does not support P2P memory allocation");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    if (memPolicy == RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY) {
        ret = CheckIfSupport1GHugePage();
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR,
                "this feature is not supported, size=%" PRIu64 "(bytes), type=%u, policy=%u, flag=%#" PRIx64 ".", size,
                type, memPolicy, flag);
            return ret;
        }
    }

    if (IS_SUPPORT_CHIP_FEATURE(chipType_, RtOptionalFeatureType::RT_FEATURE_DRIVER_DFX_RECORD_MODULE_ID)) {
        const uint64_t drvFlag =
            flag | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_NORMAL);
        ret = DevMemAllocByFlag(dptr, size, type, drvFlag, config);
        if (ret != RT_ERROR_NONE) {
            return ret;
        }

        RT_LOG(RT_LOG_INFO, "Device MbindHbm begin.");
        COND_RETURN_AND_MSG_OUTER(
            (&drvMbindHbm == nullptr) && config->isLogError, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
            "Binding HBM in offline mode", "The driver interface drvMbindHbm does not exist.");
        COND_RETURN_WARN(
            &drvMbindHbm == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvMbindHbm does not support.");
        // envType_: 0:FPGA 1:EMU 2:ESL 3:ASIC
        const uint32_t mbindType = ((envType_ == 3) && (type != RT_MEMORY_P2P_HBM)) ? 2U : 4U;
        const drvError_t drvRet = drvMbindHbm(RtPtrToPtr<DVdeviceptr>(*dptr), size, mbindType, deviceId);
        if (drvRet != DRV_ERROR_NONE) {
            if (config->isLogError) {
                DRV_ERROR_PROCESS(
                    drvRet,
                    "[drv api] drvMbindHbm failed: device_id=%u, size=%" PRIu64 "(bytes), type=%u, drvRetCode=%d",
                    deviceId, size, type, static_cast<int32_t>(drvRet));
            } else {
                RT_LOG(
                    RT_LOG_WARNING,
                    "[drv api] drvMbindHbm failed: device_id=%u, size=%" PRIu64 "(bytes), type=%u, drvRetCode=%d",
                    deviceId, size, type, static_cast<int32_t>(drvRet));
            }
            (void)halMemFree(*dptr);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        return RT_ERROR_NONE;
    }

    return DevMemAllocPolicyOffline(dptr, size, type, flag, memPolicy, config);
}

rtError_t NpuDriver::DevMemAllocWithFlag(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint32_t deviceId,
    const DevMemAllocConfig* const config, const uint64_t curFlag)
{
    const uint32_t devRunMode = GetRunMode();

    RT_LOG(
        RT_LOG_DEBUG, "device_id=%d, type=%u, size=%" PRIu64 "(bytes), mode=" RT_ENUM_LOG_FORMAT("%u") ".", deviceId,
        type, size, RT_ENUM_LOG_VALUE(devRunMode, RtRunModeToString(devRunMode)));
    if (devRunMode == static_cast<uint32_t>(RT_RUN_MODE_ONLINE)) {
        return DevMemAllocOnline(dptr, size, type, curFlag, config);
    }

    if ((devRunMode == static_cast<uint32_t>(RT_RUN_MODE_OFFLINE)) ||
        (devRunMode == static_cast<uint32_t>(RT_RUN_MODE_AICPU_SCHED))) {
        // Offline allocators never honored readOnlyFlag / cpOnlyFlag, keep that behavior.
        return DevMemAllocOffline(dptr, size, type, curFlag & ~DEV_MEM_ACCESS_BITS_MASK, config);
    }

    RT_LOG(
        RT_LOG_ERROR, "Unsupported run mode=%u, device_id=%u, type=%u, size=%" PRIu64 "(bytes).", devRunMode, deviceId,
        type, size);
    return RT_ERROR_DRV_ERR;
}

uint64_t NpuDriver::BuildDevMemAllocFlag(const uint32_t deviceId, const DevMemAllocConfig* const config)
{
    uint64_t drvFlag = static_cast<uint64_t>(NODE_TO_DEVICE(deviceId));
    // ub下不支持private
    if (config->privateFlag && !Runtime::Instance()->GetConnectUbFlag()) {
        drvFlag |= MEM_DEV_PRIVATE;
    }
    if (config->readOnlyFlag) {
        drvFlag |= MEM_HOST_RW_DEV_RO;
    }
    if (config->cpOnlyFlag) {
        drvFlag |= MEM_DEV_CP_ONLY;
    }
    return FlagAddBackupBit(FlagAddModuleId(drvFlag, config->moduleId), config->type);
}

rtError_t NpuDriver::DevMemAllocHugePage(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint64_t flag,
    const DevMemAllocConfig* const config) const
{
    uint64_t drvFlag = 0;

    if (type == RT_MEMORY_P2P_DDR) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_DDR) |
                  static_cast<uint64_t>(MEM_ADVISE_P2P) | static_cast<uint64_t>(MEM_PAGE_HUGE) |
                  static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    } else if (type == RT_MEMORY_P2P_HBM) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_HBM) |
                  static_cast<uint64_t>(MEM_PAGE_HUGE) | static_cast<uint64_t>(MEM_ADVISE_P2P) |
                  static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    } else if (type == RT_MEMORY_DDR) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_DDR) |
                  static_cast<uint64_t>(MEM_PAGE_HUGE) | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    } else if ((type == RT_MEMORY_TS) && ((GetDevProperties().hugeManagedFlag & TS_4G_CONTIGUOUS_PHY) != 0)) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_ADVISE_TS) |
                  static_cast<uint64_t>(MEM_ADVISE_4G) | static_cast<uint64_t>(MEM_CONTIGUOUS_PHY);
    } else if ((type == RT_MEMORY_TS) && ((GetDevProperties().hugeManagedFlag & TS_PAGE_HUGE_ALIGNED) != 0)) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_ADVISE_TS) |
                  static_cast<uint64_t>(MEM_PAGE_HUGE) | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
        if ((GetDevProperties().hugeManagedFlag & TS_WITH_HBM) != 0) {
            drvFlag = drvFlag | static_cast<uint64_t>(MEM_TYPE_HBM);
        }
    } else if ((type == RT_MEMORY_HOST_SVM) && ((GetDevProperties().hugeManagedFlag & SVM_HOST_AGENT) != 0)) {
        drvFlag = flag | static_cast<uint64_t>(MEM_HOST_AGENT);
    } else {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_HBM) |
                  static_cast<uint64_t>(MEM_PAGE_HUGE) | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    }

    return DevMemAllocByFlag(dptr, size, type, drvFlag, config);
}

rtError_t NpuDriver::DevMemAllocNormalPage(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint64_t flag,
    const DevMemAllocConfig* const config) const
{
    uint64_t drvFlag = 0;

    if (type == RT_MEMORY_P2P_DDR) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_DDR) |
                  static_cast<uint64_t>(MEM_ADVISE_P2P) | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    } else if (type == RT_MEMORY_P2P_HBM) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_HBM) |
                  static_cast<uint64_t>(MEM_ADVISE_P2P) | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    } else if (type == RT_MEMORY_DDR) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_DDR) |
                  static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    } else if (
        (type == RT_MEMORY_TS) &&
        (GetDevProperties().allocManagedFlag == AllocManagedFlag::ALLOC_MANAGED_MEM_ADVISE_4G)) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_ADVISE_TS) |
                  static_cast<uint64_t>(MEM_ADVISE_4G) | static_cast<uint64_t>(MEM_CONTIGUOUS_PHY);
    } else if (
        (type == RT_MEMORY_TS) &&
        (GetDevProperties().allocManagedFlag == AllocManagedFlag::ALLOC_MANAGED_MEM_SET_ALIGN_SIZE)) {
        drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_ADVISE_TS) |
                  static_cast<uint64_t>(MEM_CONTIGUOUS_PHY) | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
    } else if (
        (type == RT_MEMORY_HOST_SVM) &&
        (GetDevProperties().allocManagedFlag == AllocManagedFlag::ALLOC_MANAGED_MEM_HOST_AGENT)) {
        drvFlag = flag | static_cast<uint64_t>(MEM_HOST_AGENT);
    } else {
        if (config->starsTillingFlag) {
            drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_CONTIGUOUS_PHY) |
                      static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_ADVISE_TS);
        } else {
            drvFlag = flag | static_cast<uint64_t>(MEM_DEV) | static_cast<uint64_t>(MEM_TYPE_HBM) |
                      static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL));
        }
    }

    return DevMemAllocByFlag(dptr, size, type, drvFlag, config);
}

rtError_t NpuDriver::DevMemAllocConPhy(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint32_t deviceId)
{
    // flag 必须带 virt-mem-type（MEM_DEV）；缺省 virt type=0 是 MEM_SVM_VAL，v3 SVM 的
    // svm_parse_alloc_devid 会直接返回 NOT_SUPPORT(0xFFFE)。连续物理分配本身是支持的
    // （a5 实测 MEM_DEV|MEM_CONTIGUOUS_PHY 可分配），此前失败完全由此位缺失导致。
    const DVresult drvRet = halMemAlloc(
        dptr, static_cast<UINT64>(size),
        static_cast<UINT64>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<UINT64>(MEM_DEV) |
            static_cast<UINT64>(MEM_CONTIGUOUS_PHY) | static_cast<UINT64>(NODE_TO_DEVICE(deviceId)));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet,
            "Call driver api halMemAlloc failed, drvRetCode=%d, drvDevId=%u, "
            "size=%" PRIu64 "(bytes), type=%u.",
            static_cast<int32_t>(drvRet), deviceId, size, type);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_DEBUG, "DevMemAllocConPhy success, device_id=%u, type=%u, size=%" PRIu64, deviceId, type, size);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevMemConPhyFree(void* const dptr, const uint32_t deviceId)
{
    const DVresult drvRet = halMemFree(dptr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemFree failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_DEBUG, "DevMemConPhyFree device_id=%u.", deviceId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevDvppMemAlloc(
    void** const dptr, const uint64_t size, const uint32_t deviceId, const uint32_t flag, const uint16_t moduleId,
    const bool isCcMode)
{
    const uint64_t virtMemType =
        (((static_cast<uint64_t>(flag) & static_cast<uint64_t>(RT_MEM_DEV)) != 0) ? static_cast<uint64_t>(MEM_DEV) :
                                                                                    static_cast<uint64_t>(MEM_DVPP));
    uint64_t memType;
    if ((flag & RT_MEMORY_HBM) != 0) {
        memType = static_cast<uint64_t>(MEM_TYPE_HBM);
    } else if ((flag & RT_MEMORY_DDR) != 0) {
        memType = static_cast<uint64_t>(MEM_TYPE_DDR);
    } else if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_MIX_HBM_AND_DDR)) {
        memType = static_cast<uint64_t>(MEM_TYPE_HBM);
    } else {
        memType = static_cast<uint64_t>(MEM_TYPE_DDR);
    }
    uint64_t memAttr = 0UL;
    if ((flag & RT_MEMORY_ATTRIBUTE_READONLY) != 0U) {
        memAttr |= static_cast<uint64_t>(MEM_READONLY);
        RT_LOG(RT_LOG_DEBUG, "dvpp use readonly memory, flag=%u, memAttr=%#" PRIx64, flag, memAttr);
    }
    if ((flag & RT_MEMORY_POLICY_HUGE_PAGE_ONLY) != 0) {
        memAttr |= static_cast<uint64_t>(MEM_PAGE_HUGE);
        RT_LOG(RT_LOG_DEBUG, "dvpp use huge page size, flag=%u, memAttr=%#" PRIx64, flag, memAttr);
    }
    if ((flag & RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY) != 0) {
        memAttr |= static_cast<uint64_t>(MEM_PAGE_GIANT);
        RT_LOG(RT_LOG_DEBUG, "dvpp use giant page size, flag=%u, memAttr=%#" PRIx64, flag, memAttr);
    }

    constexpr uint8_t defaultAlignSize = 9U;
    uint8_t alignSize = static_cast<uint8_t>((flag & RT_MEMORY_ALIGN_SIZE_MASK) >> RT_MEMORY_ALIGN_SIZE_BIT);
    alignSize = (alignSize == 0U) ? defaultAlignSize : alignSize;

    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_DevDvppMalloc));
    uint64_t drvFlag = virtMemType | memType | memAttr | static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(alignSize)) |
                       static_cast<uint64_t>(NODE_TO_DEVICE(deviceId));
    // UB下不支持private，与普通设备内存分配保持一致。
    if (isCcMode && !Runtime::Instance()->GetConnectUbFlag()) {
        drvFlag |= static_cast<uint64_t>(MEM_DEV_PRIVATE);
    }
    drvFlag = FlagAddModuleId(drvFlag, moduleId);
    RT_LOG(RT_LOG_DEBUG, "flag=%#x, drvFlag=%#" PRIx64 " , size=%#" PRIx64, flag, drvFlag, size);
    RT_LOG(
        RT_LOG_DEBUG, "virtMemType=%#" PRIx64 ", memType=%#" PRIx64 ", alignSize=%u, memAttr=%#" PRIx64, virtMemType,
        memType, alignSize, memAttr);
    const drvError_t drvRet = halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag));
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "[drv api] dvpp halMemAlloc failed: "
            "virtMemType=%#" PRIx64 ", memType=%#" PRIx64 ", alignSize=%u, memAttr=%#" PRIx64,
            virtMemType, memType, alignSize, memAttr);
        DRV_MALLOC_ERROR_PROCESS(
            drvRet, moduleId,
            "Call driver api halMemAlloc failed, drvRetCode=%d, drvDevId=%u, "
            "size=%" PRIu64 "(bytes), drvFlag=%#" PRIx64 ".",
            static_cast<int32_t>(drvRet), deviceId, size, drvFlag);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    record.SaveRecord();
    return RT_ERROR_NONE;
}

// malloc device mem for dvpp cmdlist, read-only, huge page first, milan only
rtError_t NpuDriver::DvppCmdListMemAlloc(void** const dptr, const uint64_t size, const uint32_t deviceId)
{
    drvError_t drvRet = halMemAlloc(
        dptr, static_cast<UINT64>(size),
        static_cast<UINT64>(MEM_DEV) | static_cast<UINT64>(MEM_TYPE_HBM) | static_cast<UINT64>(MEM_READONLY) |
            static_cast<UINT64>(MEM_PAGE_HUGE) | static_cast<UINT64>(MEM_SET_ALIGN_SIZE(9ULL)) |
            static_cast<UINT64>(NODE_TO_DEVICE(deviceId)));
    if (drvRet == DRV_ERROR_NONE) {
        return RT_ERROR_NONE;
    }

    RT_LOG(
        RT_LOG_WARNING, "[drv api] halMemAlloc huge page failed, device_id=%u, size=%" PRIu64 "(bytes), drvRetCode=%d",
        deviceId, size, static_cast<int32_t>(drvRet));

    drvRet = halMemAlloc(
        dptr, static_cast<UINT64>(size),
        static_cast<UINT64>(MEM_DEV) | static_cast<UINT64>(MEM_TYPE_HBM) | static_cast<UINT64>(MEM_READONLY) |
            static_cast<UINT64>(MEM_PAGE_NORMAL) | static_cast<UINT64>(MEM_SET_ALIGN_SIZE(9ULL)) |
            static_cast<UINT64>(NODE_TO_DEVICE(deviceId)));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemAlloc failed, drvRetCode=%d, drvDevId=%u, size=%" PRIu64 "(bytes).",
            static_cast<int32_t>(drvRet), deviceId, size);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevContinuousMemAlloc(void** const dptr, const uint64_t size, const uint32_t deviceId)
{
    COND_RETURN_WARN(
        &drvCustomCall == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvCustomCall does not support.");

    devdrv_alloc_cm_para_t cmPara;
    cmPara.ptr = dptr;
    cmPara.size = size;

    const drvError_t drvRet =
        drvCustomCall(deviceId, static_cast<uint32_t>(CMD_TYPE_CM_ALLOC), static_cast<void*>(&cmPara));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] drvCustomCall failed: device_id=%u, size=%" PRIu64 "(bytes), drvRetCode=%d.", deviceId,
            size, static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevContinuousMemFree(void* const dptr, const uint32_t deviceId)
{
    COND_RETURN_WARN(
        &drvCustomCall == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvCustomCall does not support.");

    devdrv_free_cm_para_t cmPara;
    cmPara.ptr = dptr;

    const drvError_t drvRet =
        drvCustomCall(deviceId, static_cast<uint32_t>(CMD_TYPE_CM_FREE), static_cast<void*>(&cmPara));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] drvCustomCall failed: device_id=%u, drvRetCode=%d.", deviceId,
            static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevMemAllocCached(
    void** const dptr, const uint64_t size, const rtMemType_t type, const uint32_t deviceId, const uint16_t moduleId)
{
    const uint32_t memPolicy = type & static_cast<uint32_t>(~MEM_ALLOC_TYPE_BIT);
    RT_LOG(RT_LOG_DEBUG, "device_id=%d, type=%u, size=%" PRIu64 ", memPolicy=%u.", deviceId, type, size, memPolicy);
    COND_RETURN_AND_MSG_OUTER(
        memPolicy != RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006,
        "Allocating device memory with the cache attribute", RtFmtMsg("Memory policy value %#x", memPolicy),
        RtFmtMsg(
            "Cacheable memory supports only RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY(%#x)",
            RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY));

    uint64_t drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_SVM_NORMAL) |
                       static_cast<uint64_t>(MEM_CACHEABLE_TYPE) | static_cast<uint64_t>(NODE_TO_DEVICE(deviceId));
    drvFlag = FlagAddModuleId(drvFlag, moduleId);
    const drvError_t drvRet = halMemAlloc(dptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag));
    if (drvRet != DRV_ERROR_NONE) {
        const rtError_t rtErrorCode = RT_GET_DRV_ERRCODE(drvRet);
        const std::string errorStr = RT_GET_ERRDESC(rtErrorCode);
        DRV_MALLOC_ERROR_PROCESS(
            drvRet, moduleId,
            "[drv api] halMemAlloc failed: "
            "memPolicy=%s, device_id=%u, type=%u, size=%" PRIu64 "(bytes), drvRetCode=%d, drvFlag=%" PRIu64 ", %s",
            MemoryPolicyToString(memPolicy).c_str(), deviceId, type, size, static_cast<int32_t>(drvRet), drvFlag,
            errorStr.c_str());
        return rtErrorCode;
    }
    return RT_ERROR_NONE;
}

// Alloc specified memory.
rtError_t NpuDriver::MemAllocEx(void** const dptr, const uint64_t size, const rtMemType_t memType)
{
    (void)dptr;
    (void)size;
    (void)memType;
    return RT_ERROR_NONE;
}

// Free specified memory.
rtError_t NpuDriver::MemFreeEx(void* const dptr)
{
    (void)dptr;
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevMemFree(void* const dptr, const uint32_t deviceId)
{
    (void)deviceId;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dptr, RT_ERROR_DRV_PTRNULL, "Release device memory");

    const drvError_t drvRet = halMemFree(dptr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemFree failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevSCMemFree(void* const dptr, const uint32_t deviceId)
{
    COND_RETURN_WARN(
        &drvCustomCall == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvCustomCall does not support.");

    const drvError_t drvRet = drvCustomCall(deviceId, static_cast<uint32_t>(CMD_TYPE_SC_FREE), dptr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] drvCustomCall failed: device_id=%u, drvRetCode=%d.", deviceId,
            static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::AllocFastRingBufferAndDispatch(
    void** const dptr, const uint64_t size, const uint32_t deviceId, const uint16_t moduleId)
{
    void* ptr = nullptr;
    uint64_t drvFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_HOST) |
                       static_cast<uint64_t>(MEM_CONTIGUOUS_PHY);
    drvFlag = FlagAddModuleId(drvFlag, moduleId);
    const drvError_t drvRet = halMemAlloc(&ptr, static_cast<UINT64>(size), static_cast<UINT64>(drvFlag));
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet),
        "[drv api] halMemAlloc failed: size=%" PRIu64 "(bytes), drvRetCode=%d, device_id=%u, "
        "drvFlag=%#" PRIx64 ", moduleId=%hu",
        size, static_cast<int32_t>(drvRet), deviceId, drvFlag, moduleId);

    const rtError_t ret = SetMemSharing(ptr, size, deviceId);
    if (ret != RT_ERROR_NONE) {
        (void)halMemFree(ptr);
        RT_LOG(
            RT_LOG_ERROR, "SetMemSharing failed: ret=%u, device_id=%u, drvFlag=%#" PRIx64 ", moduleId=%hu", ret,
            deviceId, drvFlag, moduleId);
        return ret;
    }

    *dptr = ptr;
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::SetMemSharing(void* ptr, const uint64_t size, const uint32_t deviceId)
{
    COND_RETURN_ERROR(
        &halSetMemSharing == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halSetMemSharing does not exist.");
    struct drvMemSharingPara para = {};
    para.ptr = ptr;
    para.size = size;
    para.id = deviceId;
    para.side = MEM_HOST_SIDE;
    para.accessor = TS_ACCESSOR;
    para.enable_flag = 0U; /* 0:enable; 1:disable */
    const drvError_t drvRet = halSetMemSharing(&para);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] halSetMemSharing failed: size=%" PRIu64 "(bytes), drvRetCode=%d, device_id=%u, ", size,
            static_cast<int32_t>(drvRet), deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

void NpuDriver::FreeFastRingBuffer(void* const ptr, const uint64_t size, const uint32_t deviceId)
{
    COND_RETURN_VOID_WARN(&halSetMemSharing == nullptr, "[drv api] halSetMemSharing does not exist.");
    struct drvMemSharingPara para = {};
    para.ptr = ptr;
    para.size = size;
    para.id = deviceId;
    para.side = MEM_HOST_SIDE;
    para.accessor = TS_ACCESSOR;
    para.enable_flag = 1U; /* 0:enable; 1:disable */
    const drvError_t drvRet = halSetMemSharing(&para);
    COND_RETURN_VOID(
        drvRet != DRV_ERROR_NONE,
        "[drv api] halSetMemSharing set disable failed: size=%" PRIu64 "(bytes), drvRetCode=%d, device_id=%u.", size,
        static_cast<int32_t>(drvRet), deviceId);
    (void)halMemFree(ptr);
    return;
}

/* ========================================================
 * Subcategory: Get Memory Info
 * ======================================================== */

static rtMemInfoType_t ConvertMemInfoType(const rtMemInfoType_t memInfoType)
{
    // Unmapped types use DDR on platforms that require memory information type conversion.
    rtMemInfoType_t targetType = RT_MEMORYINFO_DDR;
    switch (memInfoType) {
        case RT_MEMORYINFO_DDR:
        case RT_MEMORYINFO_HBM:
            targetType = RT_MEMORYINFO_DDR;
            break;
        case RT_MEMORYINFO_DDR_HUGE:
        case RT_MEMORYINFO_HBM_HUGE:
            targetType = RT_MEMORYINFO_DDR_HUGE;
            break;
        case RT_MEMORYINFO_DDR_NORMAL:
        case RT_MEMORYINFO_HBM_NORMAL:
            targetType = RT_MEMORYINFO_DDR_NORMAL;
            break;
        case RT_MEMORYINFO_DDR_P2P_HUGE:
        case RT_MEMORYINFO_HBM_P2P_HUGE:
            targetType = RT_MEMORYINFO_DDR_P2P_HUGE;
            break;
        case RT_MEMORYINFO_DDR_P2P_NORMAL:
        case RT_MEMORYINFO_HBM_P2P_NORMAL:
            targetType = RT_MEMORYINFO_DDR_P2P_NORMAL;
            break;
        default:
            break;
    }
    return targetType;
}

static rtError_t GetMemInfoType(const rtMemInfoType_t memInfoType, uint32_t* const type)
{
    rtError_t error = RT_ERROR_NONE;

    switch (memInfoType) {
        case RT_MEMORYINFO_DDR:
        case RT_MEMORYINFO_DDR_HUGE:
        case RT_MEMORYINFO_DDR_NORMAL:
            *type = RT_MEM_INFO_TYPE_DDR_SIZE;
            break;
        case RT_MEMORYINFO_HBM:
        case RT_MEMORYINFO_HBM_HUGE:
        case RT_MEMORYINFO_HBM_NORMAL:
        case RT_MEMORYINFO_HBM_HUGE1G:
        case RT_MEMORYINFO_NORMAL:
        case RT_MEMORYINFO_HUGE:
        case RT_MEMORYINFO_HUGE1G:
            *type = RT_MEM_INFO_TYPE_HBM_SIZE;
            break;
        case RT_MEMORYINFO_DDR_P2P_HUGE:
        case RT_MEMORYINFO_DDR_P2P_NORMAL:
            *type = RT_MEM_INFO_TYPE_DDR_P2P_SIZE;
            break;
        case RT_MEMORYINFO_HBM_P2P_HUGE:
        case RT_MEMORYINFO_HBM_P2P_NORMAL:
        case RT_MEMORYINFO_HBM_P2P_HUGE1G:
        case RT_MEMORYINFO_P2P_NORMAL:
        case RT_MEMORYINFO_P2P_HUGE:
        case RT_MEMORYINFO_P2P_HUGE1G:
            *type = RT_MEM_INFO_TYPE_HBM_P2P_SIZE;
            break;
        default:
            error = RT_ERROR_INVALID_MEMORY_TYPE;
            break;
    }
    return error;
}

static void ExtractDrvMemGetInfo(
    const rtMemType_t type, rtMemInfo_t* const info, const struct MemInfo* const drvMemInfo)
{
    errno_t ret;
    const std::array<const char*, 11U> typeDesc = {"DDR_SIZE",     "HBM_SIZE",       "DDR_P2P_SIZE", "HBM_P2P_SIZE",
                                                   "ADDR_CHECK",   "CTRL_NUMA_INFO", "AI_NUMA_INFO", "BAR_NUMA_INFO",
                                                   "SVM_GRP_INFO", "UB_TOKEN_INFO",  "SYS_NUMA_INFO"};
    switch (type) {
        case RT_MEM_INFO_TYPE_DDR_SIZE:
        case RT_MEM_INFO_TYPE_HBM_SIZE:
        case RT_MEM_INFO_TYPE_DDR_P2P_SIZE:
        case RT_MEM_INFO_TYPE_HBM_P2P_SIZE:
            info->phyInfo.free = drvMemInfo->phy_info.free;
            info->phyInfo.hugeFree = drvMemInfo->phy_info.huge_free;
            info->phyInfo.total = drvMemInfo->phy_info.total;
            info->phyInfo.hugeTotal = drvMemInfo->phy_info.huge_total;
            if (NpuDriver::CheckIfSupport1GHugePage(false) == RT_ERROR_NONE) {
                info->phyInfo.giantHugeFree = drvMemInfo->phy_info.giant_free;
                info->phyInfo.giantHugeTotal = drvMemInfo->phy_info.giant_total;
                RT_LOG(
                    RT_LOG_DEBUG,
                    "[%s] total=%" PRIu64 "(bytes), hugeTotal=%" PRIu64 "(bytes), giantHugeTotal=%" PRIu64
                    "(bytes), free=%" PRIu64 "(bytes)"
                    ", hugeFree=%" PRIu64 "(bytes), giantHugeFree=%" PRIu64 "(bytes)",
                    typeDesc[type - 1U], info->phyInfo.total, info->phyInfo.hugeTotal, info->phyInfo.giantHugeTotal,
                    info->phyInfo.free, info->phyInfo.hugeFree, info->phyInfo.giantHugeFree);
            } else {
                RT_LOG(
                    RT_LOG_DEBUG,
                    "[%s] total=%" PRIu64 "(bytes), hugeTotal=%" PRIu64 "(bytes), free=%" PRIu64
                    "(bytes), hugeFree=%" PRIu64 "(bytes)",
                    typeDesc[type - 1U], info->phyInfo.total, info->phyInfo.hugeTotal, info->phyInfo.free,
                    info->phyInfo.hugeFree);
            }
            break;
        case RT_MEM_INFO_TYPE_ADDR_CHECK:
            info->addrInfo.flag = drvMemInfo->addr_info.flag;
            RT_LOG(
                RT_LOG_DEBUG, "[%s] addr=%" PRIu64 ", cnt=%d, memType=%u, flag=%u", typeDesc[type - 1U],
                RtPtrToValue(info->addrInfo.addr), info->addrInfo.cnt, info->addrInfo.memType, info->addrInfo.flag);
            break;
        case RT_MEM_INFO_TYPE_CTRL_NUMA_INFO:
        case RT_MEM_INFO_TYPE_AI_NUMA_INFO:
        case RT_MEM_INFO_TYPE_BAR_NUMA_INFO:
        case RT_MEM_INFO_TYPE_SYS_NUMA_INFO:
            info->numaInfo.nodeCnt = drvMemInfo->numa_info.node_cnt;
            for (uint32_t i = 0; i < info->numaInfo.nodeCnt; i++) {
                info->numaInfo.nodeId[i] = drvMemInfo->numa_info.node_id[i];
                RT_LOG(RT_LOG_DEBUG, "[%s] nodeIdx=%u, nodeId=%d", typeDesc[type - 1U], i, info->numaInfo.nodeId[i]);
            }
            break;
        case RT_MEM_INFO_TYPE_SVM_GRP_INFO:
            ret = strcpy_s(info->grpInfo.name, RT_SVM_GRP_NAME_LEN, drvMemInfo->grp_info.name);
            COND_RETURN_VOID(
                ret != EOK, "Failed to call strcpy_s to copy grpInfo.name, size=%zu, retCode=%d.",
                static_cast<size_t>(RT_SVM_GRP_NAME_LEN), ret);
            RT_LOG(RT_LOG_DEBUG, "[%s] name=%s", typeDesc[type - 1U], info->grpInfo.name);
            break;
        case RT_MEM_INFO_TYPE_UB_TOKEN_INFO:
            info->ubTokenInfo.tokenId = drvMemInfo->ub_token_info.token_id;
            info->ubTokenInfo.tokenValue = drvMemInfo->ub_token_info.token_value;
            RT_LOG(RT_LOG_DEBUG, "[%s] tokenId=%u", typeDesc[type - 1U], info->ubTokenInfo.tokenId);
            break;
        default:
            RT_LOG(RT_LOG_ERROR, "Unsupported memory type %d.", type);
            break;
    }
}

rtError_t NpuDriver::MemGetInfo(
    const uint32_t deviceId, bool isHugeOnly, size_t* const freeSize, size_t* const totalSize)
{
    struct MemInfo info;
    uint32_t type = GetDevProperties().memInfoType;

    const drvError_t drvRet = halMemGetInfo(static_cast<DVdevice>(deviceId), type, &info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemGetInfo failed, drvRetCode=%d, drvDevId=%u, type=%u.",
            static_cast<int32_t>(drvRet), deviceId, type);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    if (isHugeOnly) {
        *freeSize = static_cast<size_t>(info.phy_info.huge_free);
        *totalSize = static_cast<size_t>(info.phy_info.huge_total);
    } else {
        *freeSize = static_cast<size_t>(info.phy_info.huge_free) + static_cast<size_t>(info.phy_info.free);
        *totalSize = static_cast<size_t>(info.phy_info.huge_total) + static_cast<size_t>(info.phy_info.total);
    }

    return RT_ERROR_NONE;
}

static void ConvertAddrCheckMemType(const rtMemType_t type, rtMemInfo_t* const info, struct MemInfo* const drvInfo)
{
    if (type == RT_MEM_INFO_TYPE_ADDR_CHECK) {
        constexpr std::array<std::array<uint32_t, 2U>, 6U> cvtTable = {
            {{RT_MEM_MASK_SVM_TYPE, BuildMemTypeFlag(static_cast<uint32_t>(MEM_SVM_VAL))},
             {RT_MEM_MASK_DEV_TYPE, BuildMemTypeFlag(static_cast<uint32_t>(MEM_DEV_VAL))},
             {RT_MEM_MASK_HOST_TYPE, BuildMemTypeFlag(static_cast<uint32_t>(MEM_HOST_VAL))},
             {RT_MEM_MASK_DVPP_TYPE, BuildMemTypeFlag(static_cast<uint32_t>(MEM_DVPP_VAL))},
             {RT_MEM_MASK_HOST_AGENT_TYPE, BuildMemTypeFlag(static_cast<uint32_t>(MEM_HOST_AGENT_VAL))},
             {RT_MEM_MASK_RSVD_TYPE, BuildMemTypeFlag(static_cast<uint32_t>(MEM_RESERVE_VAL))}}};
        constexpr size_t maskIndex = 0U;
        constexpr size_t drvTypeIndex = 1U;
        constexpr size_t arraySize = cvtTable.size();
        uint32_t drvMemType = 0U;
        for (size_t idx = 0U; idx < arraySize; ++idx) {
            if ((info->addrInfo.memType & cvtTable[idx][maskIndex]) != 0U) {
                drvMemType |= cvtTable[idx][drvTypeIndex];
            }
        }
        RT_LOG(RT_LOG_DEBUG, "check memory type[%u->%u].", info->addrInfo.memType, drvMemType);
        drvInfo->addr_info.mem_type = drvMemType;
        drvInfo->addr_info.addr = RtPtrToPtr<DVdeviceptr**>(info->addrInfo.addr);
        drvInfo->addr_info.cnt = info->addrInfo.cnt;
        drvInfo->addr_info.flag = info->addrInfo.flag;
    }
}

static void ConvertUbTokenMemType(const rtMemType_t type, rtMemInfo_t* const info, struct MemInfo* const drvInfo)
{
    if (type == RT_MEM_INFO_TYPE_UB_TOKEN_INFO) {
        RT_LOG(
            RT_LOG_DEBUG, "ub token info: va=%" PRIu64 ", size=%" PRIu64 " (bytes).", info->ubTokenInfo.va,
            info->ubTokenInfo.size);
        drvInfo->ub_token_info.va = info->ubTokenInfo.va;
        drvInfo->ub_token_info.size = info->ubTokenInfo.size;
    }
}

rtError_t NpuDriver::MemGetInfoByType(const uint32_t deviceId, const rtMemType_t type, rtMemInfo_t* const info)
{
    struct MemInfo drvMemInfo;
    (void)memset_s(&drvMemInfo, sizeof(struct MemInfo), 0x0, sizeof(struct MemInfo));
    ConvertAddrCheckMemType(type, info, &drvMemInfo);
    ConvertUbTokenMemType(type, info, &drvMemInfo);
    RT_LOG(RT_LOG_INFO, "halMemGetInfo enter, type=%u", type);
    const drvError_t drvRet = halMemGetInfo(static_cast<DVdevice>(deviceId), type, &drvMemInfo);
    RT_LOG(RT_LOG_INFO, "halMemGetInfo return, type=%u, drvRet=%d", type, drvRet);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemGetInfo does not support.");
    ExtractDrvMemGetInfo(type, info, &drvMemInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemGetInfo failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::CheckMemType(
    void** addrs, uint32_t size, uint32_t memType, uint32_t* checkResult, uint32_t deviceId)
{
    rtMemInfo_t info{};
    info.addrInfo.addr = RtPtrToPtr<uint64_t**>(addrs);
    info.addrInfo.cnt = size;
    info.addrInfo.memType = memType;
    info.addrInfo.flag = true;
    struct MemInfo drvMemInfo;
    (void)memset_s(&drvMemInfo, sizeof(struct MemInfo), 0x0, sizeof(struct MemInfo));
    ConvertAddrCheckMemType(RT_MEM_INFO_TYPE_ADDR_CHECK, &info, &drvMemInfo);
    const drvError_t drvRet = halMemGetInfo(static_cast<DVdevice>(deviceId), RT_MEM_INFO_TYPE_ADDR_CHECK, &drvMemInfo);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemGetInfo does not support.");
    ExtractDrvMemGetInfo(RT_MEM_INFO_TYPE_ADDR_CHECK, &info, &drvMemInfo);
    *checkResult = info.addrInfo.flag;
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemGetInfo failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

static bool IsHugepageMem(const rtMemInfoType_t memInfoType)
{
    const bool flag =
        ((memInfoType == RT_MEMORYINFO_DDR_HUGE) || (memInfoType == RT_MEMORYINFO_HBM_HUGE) ||
         (memInfoType == RT_MEMORYINFO_DDR_P2P_HUGE) || (memInfoType == RT_MEMORYINFO_HBM_P2P_HUGE) ||
         (memInfoType == RT_MEMORYINFO_HUGE) || (memInfoType == RT_MEMORYINFO_P2P_HUGE));
    return flag;
}

static bool Is1GHugePageMem(const rtMemInfoType_t memInfoType)
{
    const bool flag =
        ((memInfoType == RT_MEMORYINFO_HBM_HUGE1G) || (memInfoType == RT_MEMORYINFO_HBM_P2P_HUGE1G) ||
         (memInfoType == RT_MEMORYINFO_HUGE1G) || (memInfoType == RT_MEMORYINFO_P2P_HUGE1G));
    return flag;
}

rtError_t NpuDriver::GetMemUsageInfo(
    const uint32_t deviceId, rtMemUsageInfo_t* const memUsageInfo, const size_t inputNum, size_t* const outputNum)
{
    COND_RETURN_WARN(
        &halGetMemUsageInfo == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halGetMemUsageInfo does not support.");

    auto memUsage = std::make_unique<struct mem_module_usage[]>(inputNum);
    NULL_PTR_RETURN(memUsage, RT_ERROR_MEMORY_ALLOCATION);

    const drvError_t drvRet = halGetMemUsageInfo(deviceId, memUsage.get(), inputNum, outputNum);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] halGetMemUsageInfo failed: device_id=%u, drvRetCode=%d!", deviceId,
            static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    for (size_t i = 0ULL; i < *outputNum; i++) {
        memUsageInfo[i].curMemSize = memUsage[i].cur_mem_size;
        memUsageInfo[i].memPeakSize = memUsage[i].mem_peak_size;
        (void)strcpy_s(memUsageInfo[i].name, sizeof(memUsageInfo[i].name), memUsage[i].name);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemGetInfoEx(
    const uint32_t deviceId, const rtMemInfoType_t memInfoType, size_t* const freeSize, size_t* const totalSize)
{
    uint32_t type = 0U;
    rtMemInfoType_t curMemInfoType = memInfoType;
    if ((GetDevProperties().memInfoMapType & MAP_WHEN_GET_INFO) != 0) {
        curMemInfoType = ConvertMemInfoType(memInfoType);
        RT_LOG(
            RT_LOG_INFO, "memInfoType convert %s to %s.", MemInfoTypeToString(memInfoType).c_str(),
            MemInfoTypeToString(curMemInfoType).c_str());
    }
    const rtError_t error = GetMemInfoType(curMemInfoType, &type);
    if (error != RT_ERROR_NONE) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Obtaining the memory information of the current device",
            RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(curMemInfoType)), "curMemInfoType",
            RtFmtMsg(
                "[%d, %d]", static_cast<int32_t>(RT_MEMORYINFO_DDR), static_cast<int32_t>(RT_MEMORYINFO_P2P_HUGE1G)));
        return error;
    }

    struct MemInfo info;
    const drvError_t drvRet = halMemGetInfo(static_cast<DVdevice>(deviceId), type, &info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemGetInfo failed, drvRetCode=%d, drvDevId=%u, drvMemType=%u.",
            static_cast<int32_t>(drvRet), deviceId, type);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(
        RT_LOG_INFO, "curMemInfoType=%s, drvMemType=%u, free=%" PRIu64 "(bytes), huge_free=%" PRIu64 "(bytes).",
        MemInfoTypeToString(curMemInfoType).c_str(), type, static_cast<uint64_t>(info.phy_info.free),
        static_cast<uint64_t>(info.phy_info.huge_free));

    if ((curMemInfoType == RT_MEMORYINFO_DDR) || (curMemInfoType == RT_MEMORYINFO_HBM)) {
        *freeSize = static_cast<size_t>(info.phy_info.huge_free + info.phy_info.free);
        *totalSize = static_cast<size_t>(info.phy_info.huge_total + info.phy_info.total);
    } else if (IsHugepageMem(curMemInfoType)) { // Hugepage memory
        *freeSize = static_cast<size_t>(info.phy_info.huge_free);
        *totalSize = static_cast<size_t>(info.phy_info.huge_total);
    } else if (Is1GHugePageMem(curMemInfoType)) {
        const rtError_t ret = CheckIfSupport1GHugePage();
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "this feature is not supported on current version, memory policy=%s.",
                MemInfoTypeToString(curMemInfoType).c_str());
            return ret;
        }
        *freeSize = static_cast<size_t>(info.phy_info.giant_free);
        *totalSize = static_cast<size_t>(info.phy_info.giant_total);
    } else { // Normal memory
        *freeSize = static_cast<size_t>(info.phy_info.free);
        *totalSize = static_cast<size_t>(info.phy_info.total);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::PointerGetAttributes(rtPointerAttributes_t* const attributes, const void* const ptr)
{
    struct DVattribute dvAttributes;
    dvAttributes.devId = 0U;
    dvAttributes.memType = 0U;
    dvAttributes.pageSize = 0U;

    const drvError_t drvRet = drvMemGetAttribute(RtPtrToPtr<DVdeviceptr>(ptr), &dvAttributes);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvMemGetAttribute failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    attributes->deviceID = dvAttributes.devId;
    attributes->pageSize = dvAttributes.pageSize;
    attributes->memoryType = RT_MEMORY_TYPE_SVM;
    attributes->locationType = RT_MEMORY_LOC_MAX;

    if ((dvAttributes.memType & DV_MEM_LOCK_DEV) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_DEVICE;
        attributes->locationType = RT_MEMORY_LOC_DEVICE;
    } else if ((dvAttributes.memType & DV_MEM_LOCK_HOST) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_HOST;
        attributes->locationType = RT_MEMORY_LOC_HOST;
    } else if ((dvAttributes.memType & DV_MEM_LOCK_DEV_DVPP) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_DVPP;
        attributes->locationType = RT_MEMORY_LOC_DEVICE;
    } else if ((dvAttributes.memType & DV_MEM_SOMA) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_DEVICE;
        attributes->locationType = RT_MEMORY_LOC_DEVICE;
    } else if ((dvAttributes.memType & DV_MEM_SVM) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_SVM;
        attributes->locationType = RT_MEMORY_LOC_MANAGED;
    } else if ((dvAttributes.memType & DV_MEM_SVM_DEVICE) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_SVM;
        attributes->locationType = RT_MEMORY_LOC_MANAGED;
    } else if ((dvAttributes.memType & DV_MEM_SVM_HOST) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_SVM;
        attributes->locationType = RT_MEMORY_LOC_MANAGED;
    } else if ((dvAttributes.memType & DV_MEM_USER_REGISTER) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_USER;
        attributes->locationType = RT_MEMORY_LOC_HOST;
    } else if ((dvAttributes.memType & DV_MEM_USER_MALLOC) != 0U) {
        attributes->memoryType = RT_MEMORY_TYPE_USER;
        attributes->locationType = (IsRegisteredMemory(ptr)) ? RT_MEMORY_LOC_HOST : RT_MEMORY_LOC_UNREGISTERED;
    } else {
        RT_LOG(RT_LOG_ERROR, "does not support this type, drvMemGetAttribute get memType=%u", dvAttributes.memType);
        return RT_ERROR_INVALID_VALUE;
    }

    RT_LOG(RT_LOG_DEBUG, "drvMemGetAttribute get memType=%u", dvAttributes.memType);

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemManagedGetAttr(
    rtMemManagedRangeAttribute attribute, const void* ptr, size_t size, void* data, size_t dataSize)
{
    COND_PROC_RETURN_AND_MSG_OUTER(
        &halMemManagedRangeGetAttributes == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
        RT_LOG(RT_LOG_WARNING, "[drv api] halMemManagedRangeGetAttributes does not support."),
        "Querying a policy attribute value of UVM",
        "The driver interface halMemManagedRangeGetAttributes does not exist.");
    constexpr size_t attribute_num = 1U;
    const drvError_t drvRet = halMemManagedRangeGetAttributes(
        &data, &dataSize, RtPtrToPtr<uint32_t*>(&attribute), attribute_num, (DVdeviceptr)(uintptr_t)(ptr), size);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemManagedRangeGetAttributes failed, drvRetCode=%d.",
            static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemManagedGetAttrs(
    rtMemManagedRangeAttribute* attributes, size_t numAttributes, const void* ptr, size_t size, void** data,
    size_t* dataSizes)
{
    COND_PROC_RETURN_AND_MSG_OUTER(
        &halMemManagedRangeGetAttributes == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
        RT_LOG(RT_LOG_WARNING, "[drv api] halMemManagedRangeGetAttributes does not support."),
        "Querying multiple policy attribute values of UVM",
        "The driver interface halMemManagedRangeGetAttributes does not exist.");
    const drvError_t drvRet = halMemManagedRangeGetAttributes(
        data, dataSizes, RtPtrToPtr<uint32_t*>(attributes), numAttributes, (DVdeviceptr)(uintptr_t)(ptr), size);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemManagedRangeGetAttributes failed, drvRetCode=%d.",
            static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

/** @brief Shared mapping from DV_MEM_* bit encoding to rtMemLocationType, used by all three query paths. */
static rtError_t MemTypeToLocationType(
    const uint32_t memType, const void* const ptr, rtMemLocationType& location, rtMemLocationType& realLocation)
{
    if ((memType & static_cast<uint32_t>(DV_MEM_LOCK_DEV)) != 0U) {
        location = RT_MEMORY_LOC_DEVICE;
        realLocation = RT_MEMORY_LOC_DEVICE;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_LOCK_HOST)) != 0U) {
        location = RT_MEMORY_LOC_HOST;
        realLocation = RT_MEMORY_LOC_HOST;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_LOCK_DEV_DVPP)) != 0U) {
        location = RT_MEMORY_LOC_DEVICE;
        realLocation = RT_MEMORY_LOC_DEVICE;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_SOMA)) != 0U) {
        location = RT_MEMORY_LOC_DEVICE;
        realLocation = RT_MEMORY_LOC_DEVICE;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_SVM_DEVICE)) != 0U) {
        location = RT_MEMORY_LOC_DEVICE;
        realLocation = RT_MEMORY_LOC_DEVICE;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_SVM_HOST)) != 0U) {
        location = RT_MEMORY_LOC_HOST;
        realLocation = RT_MEMORY_LOC_HOST;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_SVM)) != 0U) {
        location = RT_MEMORY_LOC_DEVICE;
        realLocation = RT_MEMORY_LOC_DEVICE; // to be check
    } else if ((memType & static_cast<uint32_t>(DV_MEM_USER_REGISTER)) != 0U) {
        location = RT_MEMORY_LOC_HOST;
        realLocation = RT_MEMORY_LOC_HOST;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_USER_MALLOC)) != 0U) {
        location = (IsRegisteredMemory(ptr)) ? RT_MEMORY_LOC_HOST : RT_MEMORY_LOC_UNREGISTERED;
        realLocation = RT_MEMORY_LOC_HOST;
    } else if ((memType & static_cast<uint32_t>(DV_MEM_UVM)) != 0U) {
        location = RT_MEMORY_LOC_MANAGED;
        realLocation = RT_MEMORY_LOC_MANAGED;
    } else {
        RT_LOG(RT_LOG_ERROR, "does not support this type, get memType=%" PRIu32, memType);
        return RT_ERROR_INVALID_VALUE;
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::PtrGetAttributes(const void* const ptr, rtPtrAttributes_t* const attributes)
{
    struct DVattribute dvAttributes = {};
    const drvError_t drvRet = drvMemGetAttribute(RtPtrToPtr<DVdeviceptr>(ptr), &dvAttributes);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvMemGetAttribute failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    rtMemLocationType location = RT_MEMORY_LOC_HOST;
    rtMemLocationType realLocation = RT_MEMORY_LOC_HOST;
    const rtError_t mapError = MemTypeToLocationType(dvAttributes.memType, ptr, location, realLocation);
    COND_RETURN_WITH_NOLOG(mapError != RT_ERROR_NONE, mapError);

    attributes->pageSize = dvAttributes.pageSize;
    attributes->location.type = location;
    // devId is valid only for the device side memory
    attributes->location.id = (location == RT_MEMORY_LOC_HOST) ? 0U : dvAttributes.devId;
    // The old API does not report the host/device mapped addresses
    attributes->hostPtr = nullptr;
    attributes->devicePtr = nullptr;

    RT_LOG(RT_LOG_DEBUG, "drvMemGetAttribute memType=%u, devId=%u", dvAttributes.memType, dvAttributes.devId);

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::PtrGetAttributesEnhanced(
    const void* const ptr, rtPtrAttributes_t* const attributes, const uint32_t devId)
{
#ifndef CFG_DEV_PLATFORM_PC
    // Slow path: halMemGetAddrAttr crosses the runtime/HAL boundary, so it is only queried when the caller really
    // needs hostPtr/devicePtr (aclrtPointerGetAttributes). Falls back to the old API when the HAL lacks it, leaving
    // both mapped pointers null.
    if (&halMemGetAddrAttr != nullptr) {
        struct drvGetAddrAttrIn addrAttrIn = {};
        addrAttrIn.vptr = RtPtrToPtr<DVdeviceptr>(ptr);
        addrAttrIn.devId = devId;
        struct drvGetAddrAttrOut addrAttrOut = {};
        const drvError_t drvRet = halMemGetAddrAttr(&addrAttrIn, &addrAttrOut);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halMemGetAddrAttr failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
            return RT_GET_DRV_ERRCODE(drvRet);
        }

        rtMemLocationType location = RT_MEMORY_LOC_HOST;
        rtMemLocationType realLocation = RT_MEMORY_LOC_HOST;
        const rtError_t mapError = MemTypeToLocationType(addrAttrOut.memType, ptr, location, realLocation);
        COND_RETURN_WITH_NOLOG(mapError != RT_ERROR_NONE, mapError);

        attributes->pageSize = addrAttrOut.pageSize;
        attributes->location.type = location;
        attributes->location.id = (location == RT_MEMORY_LOC_HOST) ? 0U : addrAttrOut.devId;
        attributes->hostPtr = RtValueToPtr<void*>(addrAttrOut.hostPtr);
        attributes->devicePtr = RtValueToPtr<void*>(addrAttrOut.devicePtr);

        RT_LOG(
            RT_LOG_DEBUG, "halMemGetAddrAttr memType=%" PRIu32 ", devId=%" PRIu32, addrAttrOut.memType,
            addrAttrOut.devId);
        return RT_ERROR_NONE;
    }
#else
    // The PC/cmodel build provides no halMemGetAddrAttr, so it always falls back to the old query.
    UNUSED(devId);
#endif

    return PtrGetAttributes(ptr, attributes);
}

rtError_t NpuDriver::PtrGetRealLocation(
    const void* const ptr, rtMemLocationType& location, rtMemLocationType& realLocation)
{
    struct DVattribute dvAttributes = {};
    const drvError_t drvRet = drvMemGetAttribute(RtPtrToPtr<DVdeviceptr>(ptr), &dvAttributes);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvMemGetAttribute failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    const rtError_t mapError = MemTypeToLocationType(dvAttributes.memType, ptr, location, realLocation);
    COND_RETURN_WITH_NOLOG(mapError != RT_ERROR_NONE, mapError);

    RT_LOG(
        RT_LOG_DEBUG, "PtrGetRealLocation memType=%u, devId=%u, realLoc=%s", dvAttributes.memType, dvAttributes.devId,
        MemLocationTypeToString(realLocation).c_str());

    return RT_ERROR_NONE;
}

/* ========================================================
 * Subcategory: Memory Copy
 * ======================================================== */

rtError_t NpuDriver::QueryDeviceCcStatus(const uint32_t deviceId, bool& ccOn)
{
    ccOn = false;
    HAL_CC_INFO ccInfo{};
    int32_t infoSize = static_cast<int32_t>(sizeof(ccInfo));
    const rtError_t error =
        GetDeviceInfoByBuff(deviceId, MODULE_TYPE_CC, INFO_TYPE_CC, static_cast<void*>(&ccInfo), &infoSize);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    const enum hal_cc_mode_type ccMode = ccInfo.cc_running_info.cc_mode;
    ccOn = (ccMode == HAL_CC_MODE_NORMAL) || (ccMode == HAL_CC_MODE_ADDITIONAL);
    return RT_ERROR_NONE;
}

static memcpy_info* BuildDrvMemcpyInfo(const rtMemcpyKind_t kind, memcpy_info& drvInfo, const uint32_t devId)
{
    if ((kind < RT_MEMCPY_HOST_TO_HOST) || (kind > RT_MEMCPY_DEVICE_TO_DEVICE)) {
        RT_LOG(
            RT_LOG_DEBUG, "Memcpy kind %s has no driver copy direction, use default halMemcpy.", MemcpyKindToStr(kind));
        return nullptr;
    }
    drvInfo = {static_cast<drvMemcpyKind_t>(kind), devId, {0, 0}};
    return &drvInfo;
}

drvError_t NpuDriver::MemCopySyncAdapter(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t size, const rtMemcpyKind_t kind,
    const uint32_t devId)
{
    if ((devId != INVALID_COPY_MODULEID) && (&halMemcpy != nullptr)) {
        memcpy_info drvInfo = {};
        return halMemcpy(
            dst, static_cast<size_t>(destMax), RtPtrToUnConstPtr<void*>(src), static_cast<size_t>(size),
            BuildDrvMemcpyInfo(kind, drvInfo, devId));
    }
    RT_LOG(RT_LOG_DEBUG, "Memcpy fallback to drvMemcpy: deviceId=%" PRIu32, devId);
    return drvMemcpy(RtPtrToPtr<UINT64>(dst), destMax, RtPtrToPtr<UINT64>(src), size);
}

TIMESTAMP_EXTERN(MemCopySync_drv);
rtError_t NpuDriver::MemCopySync(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t size, const rtMemcpyKind_t kind,
    bool errShow, uint32_t devId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(src, RT_ERROR_INVALID_VALUE, "Synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dst, RT_ERROR_INVALID_VALUE, "Synchronous memory copy");
    if (kind >= RT_MEMCPY_RESERVED) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Synchronous memory copy", MemcpyKindToStr(kind), "kind",
            "[" + std::to_string(RT_MEMCPY_HOST_TO_HOST) + ", " + std::to_string(RT_MEMCPY_RESERVED) + ")");
        return RT_ERROR_DRV_INPUT;
    }

    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_DrvMemcpy));
    TIMESTAMP_BEGIN(MemCopySync_drv);
    drvError_t drvRet = DRV_ERROR_NONE;
#ifndef CFG_DEV_PLATFORM_PC
    const auto sdmaCopyMethod = GetDevProperties().sdmaCopyMethod;
    if (((sdmaCopyMethod == SdmaCopyMethod::SDMA_COPY_BY_HAL) ||
         ((sdmaCopyMethod == SdmaCopyMethod::SDMA_COPY_BY_HAL_WITH_OFFLINE) && (GetRunMode() == RT_RUN_MODE_OFFLINE) &&
          (size >= MEM_LENGTH_2M) && (kind == RT_MEMCPY_DEVICE_TO_DEVICE))) &&
        (&halSdmaCopy != nullptr)) {
        drvRet = halSdmaCopy(RtPtrToPtr<UINT64>(dst), destMax, RtPtrToPtr<UINT64>(src), size);
    } else {
        drvRet = MemCopySyncAdapter(dst, destMax, src, size, kind, devId);
    }
#else
    drvRet = cmodelDrvMemcpy(
        RtPtrToPtr<DVdeviceptr>(dst), destMax, RtPtrToPtr<DVdeviceptr>(src), size, static_cast<drvMemcpyKind_t>(kind));
#endif // end of ifndef CFG_DEV_PLATFORM_PC
    TIMESTAMP_END(MemCopySync_drv);
    record.SaveRecord();

    if (drvRet == DRV_ERROR_NOT_SUPPORT) {
        RT_LOG(RT_LOG_WARNING, "driver does not support this operation.");
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    if (drvRet != DRV_ERROR_NONE) {
        if (errShow == true) {
            DRV_ERROR_PROCESS(
                drvRet,
                "Call driver api drvMemcpy failed, drvRetCode=%d, destMax=%" PRIu64 ", "
                "size=%" PRIu64 "(bytes), kind=%s.",
                static_cast<int32_t>(drvRet), destMax, size, MemcpyKindToStr(kind));
        }
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemCopyAsync(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t size, const rtMemcpyKind_t kind,
    volatile uint64_t& copyFd)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(src, RT_ERROR_INVALID_VALUE, "Asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dst, RT_ERROR_INVALID_VALUE, "Asynchronous memory copy");
    if (kind >= RT_MEMCPY_RESERVED) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Asynchronous memory copy", MemcpyKindToStr(kind), "kind",
            "[" + std::to_string(RT_MEMCPY_HOST_TO_HOST) + ", " + std::to_string(RT_MEMCPY_RESERVED) + ")");
        return RT_ERROR_DRV_INPUT;
    }

    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_DrvMemcpy));
#ifndef CFG_DEV_PLATFORM_PC
    drvError_t drvRet = DRV_ERROR_NONE;

    if (&halMemCpyAsync == nullptr) {
        drvRet = drvMemcpy(RtPtrToPtr<UINT64>(dst), destMax, RtPtrToPtr<UINT64>(src), size);
        copyFd = ASYNC_COPY_STATU_SUCC;
        RT_LOG(RT_LOG_INFO, "The halMemCpyAsync API is not supported. Use the synchronous copy API.");
    } else {
        drvRet = halMemCpyAsync(
            RtPtrToPtr<UINT64>(dst), destMax, RtPtrToPtr<UINT64>(src), size, RtPtrToUnConstPtr<uint64_t*>(&copyFd));
        RT_LOG(
            RT_LOG_INFO,
            "call halMemCpyAsync success, destMax=%" PRIu64 ","
            " size=%" PRIu64 "(bytes), kind=%s.",
            destMax, size, MemcpyKindToStr(kind));
    }
#else
    drvError_t drvRet = cmodelDrvMemcpy(
        RtPtrToPtr<UINT64>(dst), destMax, RtPtrToPtr<UINT64>(src), size, static_cast<drvMemcpyKind_t>(kind));
    copyFd = ASYNC_COPY_STATU_SUCC;
#endif
    record.SaveRecord();

    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet,
            "Call driver api drvAsyncMemcpy failed, drvRetCode=%d, destMax=%" PRIu64 ", size=%" PRIu64
            "(bytes), kind=%s.",
            static_cast<int32_t>(drvRet), destMax, size, MemcpyKindToStr(kind));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemCopyAsyncEx(struct DMA_ADDR* dmaHandle)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    drvRet = halMemcpySumbit(dmaHandle, static_cast<int32_t>(MEMCPY_SUMBIT_ASYNC));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemcpySumbit failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "call halMemcpySumbit success.");
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemCopyAsyncWaitFinish(const uint64_t copyFd)
{
    if (&halMemCpyAsyncWaitFinish == nullptr) {
        RT_LOG(RT_LOG_INFO, "The halMemCpyAsyncWaitFinish API is not supported. The operation returns success.");
        return RT_ERROR_NONE;
    }

    RT_LOG(RT_LOG_INFO, "Call MemCopyAsyncWaitFinish success, copyFd=%" PRIu64, copyFd);
    const drvError_t drvRet = halMemCpyAsyncWaitFinish(copyFd);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemCpyAsyncWaitFinish failed, drvRetCode=%d, copyFd=%" PRIu64 ".",
            static_cast<int32_t>(drvRet), copyFd);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemCopyAsyncWaitFinishEx(struct DMA_ADDR* dmaHandle)
{
    const drvError_t drvRet = halMemcpyWait(dmaHandle);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemcpyWait failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "Call halMemcpyWait success.");
    return RT_ERROR_NONE;
}

TIMESTAMP_EXTERN(halMemcpy2D);
rtError_t NpuDriver::MemCopy2D(
    void* const dst, const uint64_t dstPitch, const void* const src, const uint64_t srcPitch, const uint64_t width,
    const uint64_t height, const uint32_t kind, const uint32_t type, const uint64_t fixedSize,
    struct DMA_ADDR* const dmaAddress)
{
    struct MEMCPY2D memCpy2DValue = {};
    memCpy2DValue.type = type;
    if (type == static_cast<uint32_t>(DEVMM_MEMCPY2D_SYNC)) {
        memCpy2DValue.copy2d.dst = RtPtrToPtr<UINT64*>(dst);
        memCpy2DValue.copy2d.dpitch = dstPitch;
        memCpy2DValue.copy2d.src = RtPtrToPtr<UINT64*>(RtPtrToUnConstPtr<void*>(src));
        memCpy2DValue.copy2d.spitch = srcPitch;
        memCpy2DValue.copy2d.width = width;
        memCpy2DValue.copy2d.height = height;
        memCpy2DValue.copy2d.direction = kind;
    } else if (type == static_cast<uint32_t>(DEVMM_MEMCPY2D_ASYNC_CONVERT)) {
        memCpy2DValue.copy2dAsync.copy2dInfo.direction = kind;
        memCpy2DValue.copy2dAsync.copy2dInfo.dst = RtPtrToPtr<UINT64*>(dst);
        memCpy2DValue.copy2dAsync.copy2dInfo.dpitch = dstPitch;
        memCpy2DValue.copy2dAsync.copy2dInfo.src = RtPtrToPtr<UINT64*>(RtPtrToUnConstPtr<void*>(src));
        memCpy2DValue.copy2dAsync.copy2dInfo.spitch = srcPitch;
        memCpy2DValue.copy2dAsync.copy2dInfo.width = width;
        memCpy2DValue.copy2dAsync.copy2dInfo.height = height;
        memCpy2DValue.copy2dAsync.copy2dInfo.fixed_size = fixedSize;
        memCpy2DValue.copy2dAsync.dmaAddr = dmaAddress;
    } else {
        // do nothing
    }

    COND_PROC_RETURN_AND_MSG_OUTER(
        &halMemcpy2D == nullptr, RT_ERROR_DRV_NOT_SUPPORT, ErrorCode::EE1015,
        RT_LOG(RT_LOG_WARNING, "[drv api] halMemcpy2D does not exist."), "Performing a two-dimensional memory copy",
        "The driver interface halMemcpy2D does not exist.");
    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_HalMemcpy2D));
    TIMESTAMP_BEGIN(halMemcpy2D);
    const drvError_t drvRet = halMemcpy2D(&memCpy2DValue);
    TIMESTAMP_END(halMemcpy2D);
    record.SaveRecord();

    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemcpy2D failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(
        RT_LOG_DEBUG,
        "halMemcpy2D success, dpitch=%" PRIu64 ", spitch=%" PRIu64 ", width=%" PRIu64 ", height=%" PRIu64
        ", fixed_size:%" PRIu64,
        dstPitch, srcPitch, width, height, fixedSize);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemcpyBatch(uint64_t dsts[], uint64_t srcs[], size_t sizes[], size_t count)
{
    COND_RETURN_WARN(
        &halMemcpyBatch == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halMemcpyBatch symbol does not exist.");
    NpuDriverRecord record(static_cast<uint16_t>(RT_PROF_DRV_API_MemcpyBatch));
    const drvError_t drvRet = halMemcpyBatch(dsts, srcs, sizes, count);
    record.SaveRecord();
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemcpyBatch failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

/* ========================================================
 * Subcategory: Memory Control based on halMemCtl
 * ======================================================== */

void NpuDriver::SetAllocNumaTsSupported()
{
    int64_t val = static_cast<int64_t>(RT_CAPABILITY_NOT_SUPPORT);
    (void)SupportNumaTsMemCtrl(val);
}

rtError_t NpuDriver::Support1GHugePageCtrl()
{
    // halMemCtl is weakref, probably nullptr
    if (unlikely(&halMemCtl == nullptr)) {
        return RT_ERROR_NONE;
    }

    size_t outSize = 0U;
    rtError_t ret = RT_ERROR_NONE;
    struct supportFeaturePara outVal = {};
    struct supportFeaturePara inVal = {};
    inVal.support_feature = static_cast<uint64_t>(CTRL_SUPPORT_GIANT_PAGE_MASK);
    const drvError_t drvRet =
        halMemCtl(static_cast<int32_t>(CTRL_TYPE_SUPPORT_FEATURE), &inVal, sizeof(inVal), &outVal, &outSize);

    const rtChipType_t curChipType = Runtime::Instance()->GetChipType();
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "halMemCtl failed, chip type=%d, drvRetCode=%d", static_cast<int32_t>(curChipType),
            static_cast<int32_t>(drvRet));
        ret = RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_INFO, "chip type=%d, support flag=%llu", static_cast<int32_t>(curChipType), outVal.support_feature);
    return ret;
}

rtError_t NpuDriver::SupportNumaTsMemCtrl(int64_t& val)
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DRIVER_NUMA_TS_MEM_CTRL)) {
        val = static_cast<int64_t>(RT_CAPABILITY_NOT_SUPPORT);
        return RT_ERROR_NONE;
    }
    // halMemCtl is weakref, probably nullptr
    if (unlikely(&halMemCtl == nullptr)) {
        val = static_cast<int64_t>(RT_CAPABILITY_NOT_SUPPORT);
        return RT_ERROR_NONE;
    }
    size_t outSize = 0U;
    rtError_t ret = RT_ERROR_NONE;
    struct supportFeaturePara outVal = {};
    struct supportFeaturePara inVal = {};
    inVal.support_feature = static_cast<uint64_t>(CTRL_SUPPORT_NUMA_TS_MASK);
    const drvError_t drvRet =
        halMemCtl(static_cast<int32_t>(CTRL_TYPE_SUPPORT_FEATURE), &inVal, sizeof(inVal), &outVal, &outSize);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "halMemCtl failed, chip type=%d, drvRetCode=%d", static_cast<int32_t>(chipType_),
            static_cast<int32_t>(drvRet));
        ret = RT_ERROR_DRV_ERR;
    }
    // support ts memory
    if ((outVal.support_feature & static_cast<uint64_t>(CTRL_SUPPORT_NUMA_TS_MASK)) != 0ULL) {
        val = static_cast<int64_t>(RT_CAPABILITY_SUPPORT);
    } else {
        val = static_cast<int64_t>(RT_CAPABILITY_NOT_SUPPORT);
    }
    RT_LOG(RT_LOG_INFO, "chip type=%d, support flag=%" PRId64, chipType_, val);
    return ret;
}

rtError_t NpuDriver::CheckIfSupport1GHugePage(const bool isLogError)
{
    if (Runtime::Instance()->GetIsSupport1GHugePage()) {
        return RT_ERROR_NONE;
    }
    const auto curChipType = Runtime::Instance()->GetChipType();
    // Static function does not have featureSet
    if (!IS_SUPPORT_CHIP_FEATURE(curChipType, RtOptionalFeatureType::RT_FEATURE_MEM_1G_HUGE_PAGE)) {
        RtLogErrorLevelControl(
            isLogError, "chip type does not support, chip type=%d.", static_cast<int32_t>(curChipType));
        if (isLogError) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1006, "Checking 1 GB huge-page memory support",
                "The 1 GB huge-page memory allocation policy",
                "The current SoC does not support 1 GB huge-page memory allocation");
        }
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    const rtError_t ret = Support1GHugePageCtrl();
    if (ret != RT_ERROR_NONE) {
        RtLogErrorLevelControl(
            isLogError,
            "this feature is not supported on current version, "
            "memory policy=0x%x(RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY) or 0x%x(RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY_P2P).",
            RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY, RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY_P2P);
        if (isLogError) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1015, "Checking 1 GB huge-page memory support",
                "The driver failed to query support for 1 GB huge-page memory.");
        }
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    Runtime::Instance()->SetIsSupport1GHugePage(true);
    return RT_ERROR_NONE;
}

bool NpuDriver::CheckIfSupportNumaTs()
{
    static int64_t val = SUPPORT_NUMA_TS_DEFAULT;
    if (val == SUPPORT_NUMA_TS_DEFAULT) {
        (void)SupportNumaTsMemCtrl(val);
    }
    const bool isSupport = (val == static_cast<int64_t>(RT_CAPABILITY_SUPPORT));
    return isSupport;
}

rtError_t NpuDriver::GetL2CacheOffset(uint32_t deviceId, uint64_t* offset)
{
    size_t outSize = 0U;
    const drvError_t drvRet = halMemCtl(
        static_cast<int32_t>(RtCtrlType::RT_CTRL_TYPE_GET_DOUBLE_PGTABLE_OFFSET), &deviceId, sizeof(uint32_t), offset,
        &outSize);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemCtl does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemCtl failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetC2cCtrlAddr(const int32_t deviceId, uint64_t* const addr, uint32_t* const len)
{
    struct AddrMapInPara inPara = {};
    struct AddrMapOutPara outPara = {};
    size_t outSizeRet = sizeof(outPara);

    inPara.addr_type = static_cast<uint32_t>(ADDR_MAP_TYPE_REG_C2C_CTRL);
    inPara.devid = static_cast<uint32_t>(deviceId);

    const drvError_t drvRet =
        halMemCtl(static_cast<int32_t>(CTRL_TYPE_ADDR_MAP), &inPara, sizeof(inPara), &outPara, &outSizeRet);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemCtl failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    *addr = static_cast<uint64_t>(outPara.ptr);
    *len = static_cast<uint32_t>(outPara.len);

    return RT_ERROR_NONE;
}

/* 使用pcie bar内存，必须申请大页内存 */
rtError_t NpuDriver::CheckSupportPcieBarCopy(const uint32_t deviceId, uint32_t& val, const bool need4KAsync)
{
    val = RT_CAPABILITY_NOT_SUPPORT;

    const uint32_t devRunMode = GetRunMode();
    if ((devRunMode == static_cast<uint32_t>(RT_RUN_MODE_OFFLINE)) || (&halMemCtl == nullptr)) {
        RT_LOG(RT_LOG_INFO, "chip type=%d, does not support pcie bar copy", static_cast<int32_t>(chipType_));
        return RT_ERROR_NONE;
    }

    size_t outSize = 0U;
    struct supportFeaturePara outVal = {};
    struct supportFeaturePara inVal = {};
    inVal.support_feature = static_cast<uint64_t>(CTRL_SUPPORT_PCIE_BAR_MEM_MASK);
    inVal.devid = deviceId;
    if (need4KAsync == false) {
        inVal.support_feature |= 0x8U; // 0x8U use 64k map
    }
    const drvError_t drvRet =
        halMemCtl(static_cast<int32_t>(CTRL_TYPE_SUPPORT_FEATURE), &inVal, sizeof(inVal), &outVal, &outSize);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "[drv api] halMemCtl failed, chip type=%d, drvRetCode=%d, device_id=%u.",
            static_cast<int32_t>(chipType_), static_cast<int32_t>(drvRet), deviceId);
        return RT_ERROR_DRV_ERR;
    }

    if ((outVal.support_feature & inVal.support_feature) != 0ULL) {
        val = RT_CAPABILITY_SUPPORT;
        RT_LOG(RT_LOG_INFO, "chip type=%d, drv supports pcie bar copy", static_cast<int32_t>(chipType_));
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetAddrModuleId(void* memcpyAddr, uint32_t* moduleId) const
{
    size_t moduleidSize = 0U;
    const drvError_t drvRet = halMemCtl(
        static_cast<int32_t>(CTRL_TYPE_GET_ADDR_MODULE_ID), memcpyAddr, sizeof(uint64_t), moduleId, &moduleidSize);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemCtl does not support getting the module ID.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halMemCtl failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::QueryPageFaultInfo(const uint32_t deviceId, struct svmPagefaultInfo& info)
{
    COND_RETURN_WARN(&halMemCtl == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemCtl does not exist");
    size_t outSize = sizeof(info);
    uint32_t queryDeviceId = deviceId;
    const drvError_t drvRet = halMemCtl(
        static_cast<int32_t>(CTRL_TYPE_PAGEFAULT_INFO_QUERY), &queryDeviceId, sizeof(queryDeviceId),
        static_cast<void*>(&info), &outSize);
    if ((drvRet != DRV_ERROR_NONE) && (drvRet != DRV_ERROR_NOT_SUPPORT)) {
        if (drvRet == DRV_ERROR_NOT_EXIST) {
            RT_LOG(
                RT_LOG_DEBUG, "No page fault info reported, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
                deviceId);
        } else {
            RT_LOG(
                RT_LOG_ERROR, "Call driver api halMemCtl failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
        }
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::ClearPageFaultInfo(const uint32_t deviceId, const bool isLogError)
{
    COND_RETURN_WARN(&halMemCtl == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemCtl does not exist");
    uint32_t clearDeviceId = deviceId;
    const drvError_t drvRet = halMemCtl(
        static_cast<int32_t>(CTRL_TYPE_PAGEFAULT_INFO_CLEAR), &clearDeviceId, sizeof(clearDeviceId), nullptr, nullptr);
    if ((drvRet != DRV_ERROR_NONE) && (drvRet != DRV_ERROR_NOT_SUPPORT)) {
        RtLogErrorLevelControl(
            isLogError, "Call driver api halMemCtl failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

} // namespace runtime
} // namespace cce
