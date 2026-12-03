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
#include "enum_desc.hpp"
#include "npu_driver.hpp"
#include "runtime/dev.h"
#include "driver/ascend_hal.h"
#include "driver/ascend_inpackage_hal.h"
#include "runtime.hpp"
#include "driver_enum_desc.hpp"

#ifdef CFG_DEV_PLATFORM_PC
#include "cmodel_driver.h"
#endif
#include "errcode_manage.hpp"
#include "error_message_manage.hpp"
#include "npu_driver_record.hpp"

namespace cce {
namespace runtime {
bool g_npuDriverRegResult = DriverFactory::RegDriver(NPU_DRIVER, &NpuDriver::Instance_);

NpuDriver::NpuDriver() : Driver()
{
    uint32_t info = static_cast<uint32_t>(RT_RUN_MODE_RESERVED);
    drvError_t drvRet = drvGetPlatformInfo(&info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvGetPlatformInfo failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return;
    }

    runMode_ = info;
    // init chipType
    chipType_ = Runtime::Instance()->GetChipType();
    // get featureSet
    rtError_t error = GET_CHIP_FEATURE_SET(chipType_, featureSet_);
    // get properties
    error = GET_DEV_PROPERTIES(chipType_, properties_);
    UNUSED(error);

    // init aicpuDeploy
    switch (info) {
        case RT_RUN_MODE_OFFLINE:
            aicpuDeploy_ = static_cast<uint32_t>(AICPU_DEPLOY_CROSS_PROCESS);
            break;
        case RT_RUN_MODE_ONLINE:
            aicpuDeploy_ = static_cast<uint32_t>(AICPU_DEPLOY_CROSS_OS);
            break;
        case RT_RUN_MODE_AICPU_SCHED:
            aicpuDeploy_ = static_cast<uint32_t>(AICPU_DEPLOY_CROSS_THREAD);
            break;
        default:
            RT_LOG(RT_LOG_WARNING, "aicpuDeploy failed, get other platform[%u]!", info);
            break;
    }
    uint32_t devCnt = 0U;
    drvRet = halGetDeviceInfo(
        RT_DEV_ZERO, static_cast<int32_t>(MODULE_TYPE_SYSTEM), static_cast<int32_t>(INFO_TYPE_ENV), &envType_);
    if (drvRet != DRV_ERROR_NONE) {
        const drvError_t drvNumRet = drvGetDevNum(&devCnt);
        if (drvNumRet != DRV_ERROR_NONE) {
            devCnt = RT_MAX_DEV_NUM;
        }
        for (uint32_t i = 0U; i < devCnt; i++) {
            drvRet = halGetDeviceInfo(
                i, static_cast<int32_t>(MODULE_TYPE_SYSTEM), static_cast<int32_t>(INFO_TYPE_ENV), &envType_);
            if (drvRet == DRV_ERROR_NONE) {
                break;
            }
        }
    }

    COND_RETURN_NORMAL(
        (drvRet == DRV_ERROR_NOT_SUPPORT), "halGetDeviceInfo is not supported in helper, drvRetCode=%d.",
        static_cast<int32_t>(DRV_ERROR_NOT_SUPPORT));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halGetDeviceInfo failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return;
    }

    (void)drvGetDevNum(&devCnt);
    for (uint32_t i = 0U; i < devCnt; i++) {
        const drvError_t err1 = halGetDeviceInfo(i, MODULE_TYPE_SYSTEM, INFO_TYPE_RUN_MACH, &sysMode_);
        const drvError_t err2 = halGetDeviceInfo(i, MODULE_TYPE_SYSTEM, INFO_TYPE_ADDR_MODE, &addrMode_);
        if (err1 == DRV_ERROR_NONE && err2 == DRV_ERROR_NONE) {
            break;
        }
    }

    RT_LOG(
        RT_LOG_INFO, "Run mode=" RT_ENUM_LOG_FORMAT("%u") ", env type=%" PRId64,
        RT_ENUM_LOG_VALUE(
            static_cast<uint32_t>(info),
            (info <= RT_RUN_MODE_RESERVED ? RtRunModeToString(static_cast<rtRunMode>(info)) : "UNKNOWN")),
        envType_);
}

uint32_t NpuDriver::GetRunMode() { return runMode_; }

uint32_t NpuDriver::GetAicpuDeploy() const { return aicpuDeploy_; }

rtError_t NpuDriver::DevMemAllocWithBackupFlag(
    void** const dptr, const uint64_t size, const rtMemType_t memType, const uint32_t deviceId,
    const DevMemBackupType type, const DevMemAllocConfig* const config)
{
    DevMemAllocConfig localConfig = *config;
    localConfig.type = type;
    const uint64_t curFlag = BuildDevMemAllocFlag(deviceId, &localConfig);
    return DevMemAllocWithFlag(dptr, size, memType, deviceId, &localConfig, curFlag);
}

Driver* NpuDriver::Instance_() { return new (std::nothrow) NpuDriver(); }

uint32_t NpuDriver::RtGetRunMode()
{
    uint32_t info = static_cast<uint32_t>(RT_RUN_MODE_RESERVED);
    const drvError_t drvRet = drvGetPlatformInfo(&info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvGetPlatformInfo failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return static_cast<uint32_t>(RT_RUN_MODE_RESERVED);
    }
    return info;
}

bool NpuDriver::IsSupportFeature(RtOptionalFeatureType f) const
{
    uint32_t index = static_cast<uint32_t>(f);
    if (index >= featureSet_.size()) {
        return false;
    }
    return featureSet_[index];
}

const DevProperties& NpuDriver::GetDevProperties(void) const { return properties_; }

void NpuDriver::RefreshDevProperties(const DevProperties& props) { properties_ = props; }

rtError_t NpuDriver::GetDeviceCount(int32_t* const cnt)
{
    const drvError_t drvRet = drvGetDevNum(RtPtrToPtr<uint32_t*>(cnt));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api drvGetDevNum failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_DEBUG, "device count=%d.", *cnt);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDeviceIDs(uint32_t* const deviceIds, const uint32_t len)
{
    const drvError_t drvRet = drvGetDevIDs(deviceIds, len);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvGetDevIDs failed, drvRetCode=%d, len=%u(bytes).", static_cast<int32_t>(drvRet),
            len);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetTransWayByAddr(void* const src, void* const dst, uint8_t* const transType)
{
    const drvError_t drvRet = drvDeviceGetTransWay(src, dst, transType);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvDeviceGetTransWay failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

bool NpuDriver::CheckIfSupportDsaUpdate()
{
    // tmp solution for capability for driver and runtime
    // need new solution which set tsch version of milan
    if (unlikely(&halMemCreate == nullptr)) {
        RT_LOG(RT_LOG_WARNING, "dsa update feature does not support");
        return false;
    }
    return true;
}

rtError_t NpuDriver::GetSlotKey(uint32_t devId, uint32_t slot, uint8_t* key, uint32_t* keyLen)
{
    COND_RETURN_WARN(&halGetSlotKey == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halGetSlotKey does not exist.");
    const drvError_t drvRet = halGetSlotKey(devId, slot, key, keyLen);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halGetSlotKey failed, drvRetCode=%d, devId=%u, slot=%u.",
            static_cast<int32_t>(drvRet), devId, slot);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

/***
function: trans memory attribute in P2P mode by memory policy
***/
rtError_t NpuDriver::transMemAttribute(const uint32_t memPolicy, rtMemType_t* const type) const
{
    const rtMemType_t memMallocType = *type;
    rtError_t error = RT_ERROR_NONE;

    switch (memPolicy) {
        case RT_MEMORY_POLICY_HUGE_PAGE_FIRST_P2P:
        case RT_MEMORY_POLICY_HUGE_PAGE_ONLY_P2P:
        case RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY_P2P:
            if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_P2P)) {
                RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                    ErrorCode::EE1006, "Converting the P2P memory type based on the memory allocation policy",
                    "P2P memory allocation", "The current SoC does not support P2P memory allocation");
                error = RT_ERROR_FEATURE_NOT_SUPPORT;
                break;
            }

            if (memMallocType == RT_MEMORY_DEFAULT) {
                if (IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_MIX_HBM_AND_DDR)) {
                    *type = RT_MEMORY_P2P_HBM;
                } else {
                    *type = RT_MEMORY_P2P_DDR;
                }
            } else if (memMallocType == RT_MEMORY_HBM) {
                *type = RT_MEMORY_P2P_HBM;
            } else if (memMallocType == RT_MEMORY_DDR) {
                *type = RT_MEMORY_P2P_DDR;
            } else {
                // no operation
            }
            break;
        default:
            break;
    }
    return error;
}

std::string GetMemModuleName(const uint16_t moduleId)
{
    return (&halGetMemModuleName != nullptr) ? std::string(halGetMemModuleName(static_cast<uint32_t>(moduleId))) :
                                               RT_GET_MODULE_NAME_FROM_MAP(moduleId);
}

void RtLogErrorLevelControl(bool isLogError, const char* format, ...)
{
    constexpr int32_t singleLogUpperLimit = 512U;
    char_t str[singleLogUpperLimit] = {};
    va_list arg;
    va_start(arg, format);
    const int32_t ret = vsnprintf_truncated_s(str, singleLogUpperLimit, format, arg);
    va_end(arg);
    if (ret < 0) {
        RT_LOG(RT_LOG_WARNING, "Log buffer exceeds the upper limit ret=%d", ret);
        return;
    }
    if (isLogError) {
        RT_LOG(RT_LOG_ERROR, "%s", str);
    } else {
        RT_LOG(RT_LOG_WARNING, "%s", str);
    }
}

rtError_t NpuDriver::DevMemFlushCache(const uint64_t base, const size_t len)
{
    drvFlushCache(base, static_cast<uint32_t>(len));
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DevMemInvalidCache(const uint64_t base, const size_t len)
{
    drvFlushCache(base, static_cast<uint32_t>(len));
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemConvertAddr(
    const uint64_t src, const uint64_t dst, const uint64_t len, struct DMA_ADDR* const dmaAddress)
{
    NULL_PTR_RETURN_MSG(dmaAddress, RT_ERROR_DRV_PTRNULL);
    const drvError_t drvRet = drvMemConvertAddr(
        static_cast<DVdeviceptr>(src), static_cast<DVdeviceptr>(dst), static_cast<UINT32>(len), dmaAddress);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet,
            "drvMemConvertAddr call failed, drvRetCode=%d, pSrc=%" PRIu64 ", pDst=%" PRIu64 ", len=%" PRIu64 "(bytes).",
            static_cast<int32_t>(drvRet), src, dst, len);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    if (dmaAddress->fixed_size != len) {
        RT_LOG(
            RT_LOG_WARNING,
            "[drv api]drvMemConvertAddr, fixed_size!=len, pSrc=%" PRIu64 ", pDst=%" PRIu64 ", len=%" PRIu64
            "(bytes), fixed_size:%u(bytes), drvRetCode=%d.",
            src, dst, len, dmaAddress->fixed_size, static_cast<int32_t>(drvRet));
    }
    if (dmaAddress->fixed_size > len) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1017, "Converting the memory address", "len",
            RtFmtMsg(
                "DMA transfer size exceeds the requested length, len=%" PRIu64
                "(bytes), actual transfer size=%u(bytes). Check that len is not smaller than the actual transfer size",
                len, dmaAddress->fixed_size));
        return RT_ERROR_DRV_ERR;
    }

    if ((dmaAddress->fixed_size != len) && (dmaAddress->fixed_size == 0U)) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR,
            "Failed to convert memory address, actual transfer size is 0, src=%" PRIu64 ", dst=%" PRIu64
            ", len=%" PRIu64 "(bytes).",
            src, dst, len);
        return RT_ERROR_DRV_ERR;
    }

    RT_LOG(
        RT_LOG_DEBUG,
        "drvMemConvertAddr success, pSrc=%" PRIu64 ", pDst=%" PRIu64 ", len=%" PRIu64 ", "
        "fixed_size:%u.",
        src, dst, len, dmaAddress->fixed_size);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemDestroyAddr(struct DMA_ADDR* const ptr)
{
    struct DMA_ADDR* tmp = ptr;
    drvError_t drvRet;

    drvRet = ((IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MEM_DESTROY_ADDR_BATCH)) &&
              (&halMemDestroyAddrBatch != nullptr)) ?
                 halMemDestroyAddrBatch(&tmp, 1) :
                 drvMemDestroyAddr(ptr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvMemDestroyAddr failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::ProcessResBackup(const uint32_t backupFlags)
{
    COND_RETURN_WARN(
        &halProcessResBackup == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halProcessResBackup does not exist.");

    halProcResBackupInfo info = {0};
    if (backupFlags == 1U) {
        info.reserve[0] = HAL_PROC_RES_BACKUP_INCLUDE_OPTIONAL;
    }
    const drvError_t drvRet = halProcessResBackup(&info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halProcessResBackup failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "Process res backup success.");
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::ProcessResRestore(const uint32_t restoreFlags)
{
    COND_RETURN_WARN(
        &halProcessResRestore == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halProcessResRestore does not exist.");

    halProcResRestoreInfo info = {0};
    if (restoreFlags == 1U) {
        info.reserve[0] = HAL_PROC_RES_RESTORE_INCLUDE_OPTIONAL;
    }
    const drvError_t drvRet = halProcessResRestore(&info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halProcessResRestore failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "Process res restore success.");
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HostDeviceClose(const uint32_t deviceId)
{
    COND_RETURN_WARN(&halDeviceClose == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halDeviceClose does not exist.");

    halDevCloseIn devCloseIn = {DEV_CLOSE_HOST_USER, 0, {0}};
    const drvError_t drvRet = halDeviceClose(deviceId, &devCloseIn);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halDeviceClose failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "Close host device success, device_id=%u.", deviceId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DeviceClose(const uint32_t deviceId, const uint32_t tsId)
{
    bool* const openState = (tsId == static_cast<uint32_t>(RT_TSV_ID)) ? &isTsvOpen_ : &isTscOpen_;
    if (!isNeedCloseDevice(isTscOpen_, isTsvOpen_)) {
        *openState = false;
        RT_LOG(RT_LOG_INFO, "Close device success, device_id=%u, tsId=%u.", deviceId, tsId);
        return RT_ERROR_NONE;
    }
    drvError_t drvRet = DRV_ERROR_NONE;
#ifndef CFG_DEV_PLATFORM_PC
    if (&halDeviceClose != nullptr) {
        halDevCloseIn devCloseIn = {0, 0, {0}};
        drvRet = halDeviceClose(deviceId, &devCloseIn);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halDeviceClose failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    } else
#endif
    {
        COND_RETURN_WARN(
            &drvDeviceClose == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvDeviceClose does not support.");

        COND_RETURN_WARN(
            &drvMemDeviceClose == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
            "[drv api] drvMemDeviceClose does not support.");

        drvRet = drvDeviceClose(deviceId);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api drvDeviceClose failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }

        drvRet = static_cast<drvError_t>(drvMemDeviceClose(deviceId));
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api drvMemDeviceClose failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    }
    *openState = false;
    RT_LOG(RT_LOG_INFO, "Close device success, device_id=%u, tsId=%u.", deviceId, tsId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DeviceOpen(const uint32_t deviceId, const uint32_t tsId, uint32_t* const ssId)
{
    bool* const openState = (tsId == static_cast<uint32_t>(RT_TSV_ID)) ? &isTsvOpen_ : &isTscOpen_;
    if (!isNeedOpenDevice(isTscOpen_, isTsvOpen_, tsId)) {
        *openState = true;
        RT_LOG(RT_LOG_INFO, "Open device success, device_id=%u, tsId=%u.", deviceId, tsId);
        return RT_ERROR_NONE;
    }
    RT_LOG(RT_LOG_INFO, "Open device start, device_id=%u, tsId=%u.", deviceId, tsId);
    drvError_t drvRet = DRV_ERROR_NONE;
#ifndef CFG_DEV_PLATFORM_PC
    if (&halDeviceOpen != nullptr) {
        halDevOpenIn devOpenIn = {0};
        halDevOpenOut devOpenOut = {0};
        drvRet = halDeviceOpen(deviceId, &devOpenIn, &devOpenOut);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halDeviceOpen failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    } else
#endif
    {
        COND_RETURN_WARN(
            &drvDeviceOpen == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvDeviceOpen does not support.");

        COND_RETURN_WARN(
            &drvMemDeviceOpen == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvMemDeviceOpen does not support.");

        struct drvDevInfo devInfo = {0};
        drvRet = static_cast<drvError_t>(drvMemDeviceOpen(deviceId, static_cast<int32_t>(devInfo.fd)));
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "drvMemDeviceOpen call failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
                deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        drvRet = drvDeviceOpen(RtPtrToPtr<void**>(&devInfo), deviceId);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api drvDeviceOpen failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            const drvError_t drvRet1 = static_cast<drvError_t>(drvMemDeviceClose(deviceId));
            if (drvRet1 != DRV_ERROR_NONE) {
                DRV_ERROR_PROCESS(
                    drvRet1, "Call driver api drvMemDeviceClose failed, drvRetCode=%d, drvDevId=%u.",
                    static_cast<int32_t>(drvRet1), deviceId);
            }
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    }

    drvRet = drvMemSmmuQuery(deviceId, ssId);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvMemSmmuQuery call failed, drvRetCode=%d, drvDevId=%u, SSID=%#x.", static_cast<int32_t>(drvRet),
            deviceId, *ssId);
        (void)DeviceClose(deviceId, tsId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    *openState = true;
    RT_LOG(RT_LOG_INFO, "Open device success, device_id=%u, tsId=%u, SSID=%u.", deviceId, tsId, *ssId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDevInfo(
    const uint32_t deviceId, const int32_t moduleType, const int32_t infoType, int64_t* const val)
{
    uint32_t curDevIdx = deviceId;
    if (infoType == INFO_TYPE_MASTERID) { // INFO_TYPE_MASTERID need to use physical device ID
        const drvError_t drvRet = drvDeviceGetPhyIdByIndex(deviceId, &curDevIdx);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "drvDeviceGetPhyIdByIndex call failed, drvRetCode=%d, drvDevId=%u.",
                static_cast<int32_t>(drvRet), deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    }
    const drvError_t drvRet = halGetDeviceInfo(curDevIdx, moduleType, infoType, val);
    if (drvRet != DRV_ERROR_NONE) {
        if (moduleType == MODULE_TYPE_VECTOR_CORE) {
            (*val) = 0;
        } else if (infoType == INFO_TYPE_REAL_TIME) {
            return RT_GET_DRV_ERRCODE(drvRet);
        } else {
            COND_RETURN_WARN(
                drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
                "[drv api] halGetDeviceInfo does not support.");
            DRV_ERROR_PROCESS(
                drvRet, "halGetDeviceInfo call failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
                deviceId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetPhyDevInfo(
    const uint32_t phyId, const int32_t moduleType, const int32_t infoType, int64_t* const val)
{
    const drvError_t drvRet = halGetPhyDeviceInfo(phyId, moduleType, infoType, val);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "[drv api] halGetPhyDeviceInfo failed: phyId=%u, drvRetCode=%d!", phyId,
            static_cast<int32_t>(drvRet));
        COND_RETURN_WITH_NOLOG(drvRet == DRV_ERROR_NOT_SUPPORT, RT_GET_DRV_ERRCODE(drvRet));
        DRV_ERROR_PROCESS(
            drvRet, "halGetPhyDeviceInfo failed, phyId=%u, moduleType=%d, infoType=%d, drvRetCode=%d.", phyId,
            moduleType, infoType, static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::CreateIpcMem(
    const void* const vptr, const uint64_t byteCount, char_t* const name, const uint32_t len)
{
    const drvError_t drvRet = halShmemCreateHandle(RtPtrToPtr<DVdeviceptr>(vptr), byteCount, name, len);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halShmemCreateHandle call failed, drvRetCode=%d, name=%s, byteCount=%" PRIu64 ", len=%u(bytes).",
            static_cast<int32_t>(drvRet), name, byteCount, len);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_DEBUG, "create ipc mem success, name=%s, byteCount=%#" PRIx64 ", len=%u.", name, byteCount, len);

    return RT_ERROR_NONE;
}

static std::string DriverIpcAttrTypeToString(const uint32_t type)
{
    static constexpr std::initializer_list<ErrMsgNamedValue> names = {
        {RT_ATTR_TYPE_MEM_MAP, "RT_ATTR_TYPE_MEM_MAP"},
        {SHMEM_ATTR_TYPE_NO_WLIST_IN_SERVER, "SHMEM_ATTR_TYPE_NO_WLIST_IN_SERVER"},
    };
    return EnumValueDescription(type, names);
}

rtError_t NpuDriver::SetIpcMemAttr(const char* name, uint32_t type, uint64_t attr)
{
    COND_RETURN_WARN(
        &halShmemSetAttribute == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halShmemSetAttribute does not exist.");
    const drvError_t drvRet = halShmemSetAttribute(name, type, attr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halShmemSetAttribute call failed, drvRetCode=%d, type=%s, attr=%" PRIu64 ".",
            static_cast<int32_t>(drvRet), DriverIpcAttrTypeToString(type).c_str(), attr);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_DEBUG, "set ipc mem attr success, name=%s, type=%u, attr=%" PRIx64 ".", name, type, attr);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::OpenIpcMem(const char_t* const name, uint64_t* const vptr, uint32_t devId, uint64_t attr)
{
    drvError_t drvRet = DRV_ERROR_NONE;

    if (&halShmemOpenHandleV2 != nullptr) {
        RT_LOG(RT_LOG_DEBUG, "use halShmemOpenHandleV2 api.");
        drvRet = halShmemOpenHandleV2(devId, name, RtPtrToPtr<DVdeviceptr*>(vptr), attr);
    } else if (&halShmemOpenHandleByDevId == nullptr) {
        RT_LOG(RT_LOG_DEBUG, "not support halShmemOpenHandleByDevId api, use halShmemOpenHandle api.");
        drvRet = halShmemOpenHandle(name, RtPtrToPtr<DVdeviceptr*>(vptr));
    } else {
        drvRet = halShmemOpenHandleByDevId(devId, name, RtPtrToPtr<DVdeviceptr*>(vptr));
    }
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api failed, drvRetCode=%d, name=%s, drvDevId=%u.", static_cast<int32_t>(drvRet), name,
            devId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_INFO, "Open ipc mem success, name=%s.", name);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetPhyDevIdByIpcMemName(const char* name, uint32_t* const phyDevId)
{
    COND_RETURN_AND_MSG_OUTER(
        &halShmemInfoGet == nullptr, RT_ERROR_DRV_NOT_SUPPORT, ErrorCode::EE1015, "Obtaining the physical device ID",
        "The driver interface halShmemInfoGet does not exist.");
    struct ShmemGetInfo info {};
    const drvError_t drvRet = halShmemInfoGet(name, &info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halShmemInfoGet failed, drvRetCode=%d, name=%s.", static_cast<int32_t>(drvRet),
            name);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    *phyDevId = info.phyDevid;
    RT_LOG(RT_LOG_DEBUG, "name=%s, physical deviceId=%u.", name, *phyDevId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::CloseIpcMem(const uint64_t vptr)
{
    const drvError_t drvRet = halShmemCloseHandle(static_cast<DVdeviceptr>(vptr));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halShmemCloseHandle call failed, drvRetCode=%d, vptr=%#" PRIx64 ".", static_cast<int32_t>(drvRet),
            vptr);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_DEBUG, "close ipc mem success, vptr=%#" PRIx64, vptr);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DestroyIpcMem(const char_t* const name)
{
    const drvError_t drvRet = halShmemDestroyHandle(name);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halShmemDestroyHandle call failed, drvRetCode=%d, name=%s.", static_cast<int32_t>(drvRet), name);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_INFO, "Destroy ipc mem success, name=%s.", name);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::CheckIpcMapRoute(const char_t* const name, uint64_t attr, uint32_t devId)
{
    COND_RETURN_WARN(
        &halShmemMapRouteCheck == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halShmemMapRouteCheck does not exist.");

    const drvError_t drvRet = halShmemMapRouteCheck(name, devId, static_cast<uint32_t>(attr));
    if (drvRet == DRV_ERROR_NOT_EXIST) {
        RT_LOG(
            RT_LOG_WARNING, "attr=%" PRIu64 " does not exist, drvRetCode=%d, name=%s, devId=%u.", attr,
            static_cast<int32_t>(drvRet), name, devId);
        return RT_ERROR_DRV_LINK_TYPE_NOT_SUPPORTED;
    }
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halShmemMapRouteCheck call failed, drvRetCode=%d, name=%s, devId=%u, attr=%" PRIu64 ".",
            static_cast<int32_t>(drvRet), name, devId, attr);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_DEBUG, "Check ipc map route success, name=%s, devId=%u, attr=%" PRIu64 ".", name, devId, attr);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::CreateIpcNotify(const IpcNotifyCreatePara& createPara, uint32_t* const notifyId)
{
    if (&halShrIdCreate == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Driver unsupported flag, name=%s.", createPara.name);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    drvShrIdInfo drvInfo;
    drvInfo.devid = static_cast<uint32_t>(createPara.devId);
    drvInfo.tsid = createPara.tsId;
    drvInfo.shrid = *notifyId;
    drvInfo.id_type = createPara.isCountNotify ? SHR_ID_CNT_NOTIFY_TYPE : SHR_ID_NOTIFY_TYPE;
    drvInfo.flag =
        (createPara.flag == static_cast<uint32_t>(RT_NOTIFY_MC2)) ? static_cast<uint32_t>(TSDRV_FLAG_REMOTE_ID) : 0U;

    RT_LOG(
        RT_LOG_INFO, "create ipc notify begin, deviceId=%u, notifyId=%u, tsId=%u, flag=%u", drvInfo.devid,
        drvInfo.shrid, drvInfo.tsid, drvInfo.flag);
    const drvError_t drvRet = halShrIdCreate(&drvInfo, createPara.name, createPara.len);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet,
            "halShrIdCreate call failed, drvRetCode=%d, name=%s, drvDevId=%d, tsId=%u, notifyId=%u, "
            "notifyFlag=%u.",
            static_cast<int32_t>(drvRet), createPara.name, createPara.devId, createPara.tsId, *notifyId,
            createPara.flag);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(
        RT_LOG_INFO,
        "Create ipc notify success,name=%s, deviceId=%d, tsId=%u, notifyId=%u, "
        "len=%u, drvInfo.notifyId=%u.",
        createPara.name, createPara.devId, createPara.tsId, *notifyId, createPara.len, drvInfo.shrid);

    *notifyId = drvInfo.shrid;
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::SetMemShareHandleDisablePidVerify(uint64_t shareableHandle)
{
    COND_RETURN_WARN(
        &halMemShareHandleSetAttribute == nullptr, RT_ERROR_DRV_NOT_SUPPORT,
        "[drv api] halMemShareHandleSetAttribute does not exist.");
    struct ShareHandleAttr attr {};
    attr.enableFlag = SHRID_NO_WLIST_ENABLE;
    const drvError_t drvRet = halMemShareHandleSetAttribute(shareableHandle, SHR_HANDLE_ATTR_NO_WLIST_IN_SERVER, attr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halMemShareHandleSetAttribute call failed, drvRetCode=%d, shareableHandle=%" PRIu64 ".",
            static_cast<int32_t>(drvRet), shareableHandle);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetPhyDevIdByMemShareHandle(uint64_t shareableHandle, uint32_t* const peerPhyDevId)
{
    COND_RETURN_WARN(
        &halMemShareHandleInfoGet == nullptr, RT_ERROR_DRV_NOT_SUPPORT,
        "[drv api] halMemShareHandleInfoGet does not exist.");
    struct ShareHandleGetInfo info {};
    const drvError_t drvRet = halMemShareHandleInfoGet(shareableHandle, &info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halMemShareHandleInfoGet call failed, drvRetCode=%d, shareableHandle=%" PRIu64 ".",
            static_cast<int32_t>(drvRet), shareableHandle);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    *peerPhyDevId = info.phyDevid;
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::SetIpcNotifyDisablePidVerify(const char_t* const name)
{
    COND_RETURN_WARN(
        &halShrIdSetAttribute == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halShrIdSetAttribute does not exist.");
    struct shrIdAttr attr {};
    attr.enableFlag = SHRID_NO_WLIST_ENABLE;
    const drvError_t drvRet = halShrIdSetAttribute(name, SHR_ID_ATTR_NO_WLIST_IN_SERVER, attr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halShrIdSetAttribute call failed, drvRetCode=%d, name=%s.", static_cast<int32_t>(drvRet), name);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DestroyIpcNotify(
    const char_t* const name, const int32_t devId, const uint32_t notifyId, const uint32_t tsId)
{
    if (&halShrIdDestroy != nullptr) {
        const drvError_t drvRet = halShrIdDestroy(name);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "halShrIdDestroy call failed, drvRetCode=%d, name=%s, drvDevId=%d, tsId=%u, notifyId=%u.",
                static_cast<int32_t>(drvRet), name, devId, tsId, notifyId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        RT_LOG(
            RT_LOG_INFO, "Destroy ipc with halShrIdDestroy success, device_id=%d, name=%s, notifyId=%u.", devId, name,
            notifyId);
        return RT_ERROR_NONE;
    }
    COND_RETURN_WARN(
        &drvDestroyIpcNotify == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] drvDestroyIpcNotify does not support.");

    drvIpcNotifyInfo drvInfo;
    drvInfo.devId = static_cast<uint32_t>(devId);
    drvInfo.tsId = tsId;
    drvInfo.notifyId = notifyId;
    const drvError_t drvRet = drvDestroyIpcNotify(name, &drvInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvDestroyIpcNotify call failed, drvRetCode=%d, name=%s, drvDevId=%d, tsId=%u, notifyId=%u.",
            static_cast<int32_t>(drvRet), name, devId, tsId, notifyId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "Destroy ipc success, device_id=%d, name=%s, notifyId=%u.", devId, name, notifyId);
    return RT_ERROR_NONE;
}

static std::string DriverShrIdTypeToString(const uint32_t type)
{
    static constexpr std::initializer_list<ErrMsgNamedValue> SHR_ID_TYPE_NAMES = {
        {SHR_ID_NOTIFY_TYPE, "SHR_ID_NOTIFY_TYPE"},
        {SHR_ID_EVENT_TYPE, "SHR_ID_EVENT_TYPE"},
        {SHR_ID_CNT_NOTIFY_TYPE, "SHR_ID_CNT_NOTIFY_TYPE"},
        {SHR_ID_TYPE_MAX, "SHR_ID_TYPE_MAX"},
    };
    return EnumValueDescription(static_cast<int64_t>(type), SHR_ID_TYPE_NAMES);
}

static rtError_t OpenIpcNotifyWithFlag(
    const IpcNotifyOpenPara& openPara, uint32_t* const phyId, uint32_t* const notifyId, uint32_t* const tsId,
    uint32_t* const isPod, uint32_t* const adcDieId)
{
    if (&halShrIdOpen == nullptr) {
        RT_LOG(RT_LOG_WARNING, "Driver unsupported flag, name=%s.", openPara.name);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    drvShrIdInfo drvInfo;
    drvInfo.devid = openPara.localDevId;
    drvInfo.tsid = openPara.localTsId;
    const uint32_t expectedType = openPara.isCountNotify ? SHR_ID_CNT_NOTIFY_TYPE : SHR_ID_NOTIFY_TYPE;
    drvInfo.id_type = expectedType;
    drvInfo.flag =
        (((openPara.flag & static_cast<uint32_t>(RT_NOTIFY_FLAG_DOWNLOAD_TO_DEV)) != 0U) ?
             static_cast<uint32_t>(TSDRV_FLAG_REMOTE_ID) :
             0U);
    RT_LOG(
        RT_LOG_INFO, "Open ipc notify begin, deviceId=%u, tsId=%u, flag=%u", drvInfo.devid, drvInfo.tsid, drvInfo.flag);
    const drvError_t drvRet = halShrIdOpen(openPara.name, &drvInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halShrIdOpen call failed, drvRetCode=%d, name=%s, drvDevId=%u.", static_cast<int32_t>(drvRet),
            openPara.name, drvInfo.devid);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    if (drvInfo.id_type != expectedType) {
        RT_LOG(
            RT_LOG_ERROR, "[drv api] halShrIdOpen resource type mismatch, name=%s, id_type=%s, expected=%s.",
            openPara.name, DriverShrIdTypeToString(drvInfo.id_type).c_str(),
            DriverShrIdTypeToString(expectedType).c_str());
        (void)halShrIdClose(openPara.name);
        return RT_ERROR_DRV_NO_NOTIFY_RESOURCES;
    }

    *phyId = drvInfo.devid; // driver returns phyId instead of devId
    *notifyId = drvInfo.shrid;
    *tsId = drvInfo.tsid;
    *adcDieId = drvInfo.rsv[0]; // rsv[0] is adcDieId
    if ((drvInfo.flag & static_cast<uint32_t>(TSDRV_FLAG_SHR_ID_SHADOW)) != 0U) {
        *isPod = 1U;
    }

    RT_LOG(
        RT_LOG_INFO, "Open ipc notify success, phyId=%u, name=%s, notifyId=%u, tsId=%u, adcDieId=%u.", *phyId,
        openPara.name, *notifyId, *tsId, *adcDieId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::OpenIpcNotify(
    const IpcNotifyOpenPara& openPara, uint32_t* const phyId, uint32_t* const notifyId, uint32_t* const tsId,
    uint32_t* const isPod, uint32_t* const adcDieId)
{
    const bool isNewChip =
        IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_NON_UNIFIED_ADDR) && g_isAddrFlatDevice;
    RT_LOG(RT_LOG_INFO, "open notify name=%s, type=%d", openPara.name, isNewChip);

    if (isNewChip) {
        return OpenIpcNotifyWithFlag(openPara, phyId, notifyId, tsId, isPod, adcDieId);
    }

    return OpenIpcNotifyWithFlag(openPara, phyId, notifyId, tsId, isPod, adcDieId);
}

rtError_t NpuDriver::CloseIpcNotify(
    const char_t* const name, const int32_t devId, const uint32_t notifyId, const uint32_t tsId)
{
    drvIpcNotifyInfo drvInfo;
    drvInfo.devId = static_cast<uint32_t>(devId);
    drvInfo.tsId = tsId;
    drvInfo.notifyId = notifyId;
    RT_LOG(
        RT_LOG_INFO, "close ipc notify begin, deviceId=%u, name=%s, notifyId=%u, tsId=%u.", drvInfo.devId, name,
        drvInfo.notifyId, drvInfo.tsId);
    const drvError_t drvRet = drvCloseIpcNotify(name, &drvInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvCloseIpcNotify call failed, drvRetCode=%d, name=%s, drvDevId=%d, notifyId=%u, tsId=%u.",
            static_cast<int32_t>(drvRet), name, devId, notifyId, tsId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_INFO, "close ipc notify, deviceId=%d, name=%s, notifyId=%u, tsId=%u.", devId, name, notifyId, tsId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::SetIpcNotifyPid(const char_t* const name, int32_t pid[], const int32_t num)
{
    if (&halShrIdSetPid != nullptr) {
        const drvError_t drvRet = halShrIdSetPid(name, pid, static_cast<uint32_t>(num));
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "Call driver api halShrIdSetPid failed, drvRetCode=%d, name=%s.", static_cast<int32_t>(drvRet),
                name);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        RT_LOG(RT_LOG_INFO, "halShrIdSetPid success, name=%s, pid[0]=%d.", name, pid[0]);
        return RT_ERROR_NONE;
    }
    COND_RETURN_WARN(
        &drvSetIpcNotifyPid == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvSetIpcNotifyPid does not support.");
    const drvError_t drvRet = drvSetIpcNotifyPid(name, pid, num);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvSetIpcNotifyPid failed, drvRetCode=%d, name=%s.", static_cast<int32_t>(drvRet),
            name);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "set ipc notify pid success, name=%s, pid[0]=%d.", name, pid[0]);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::SetIpcMemPid(const char_t* const name, int32_t pid[], const int32_t num)
{
    const drvError_t drvRet = halShmemSetPidHandle(name, pid, num);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halShmemSetPidHandle failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_INFO, "set ipc mem pid success, name=%s, pid[0]=%d, num=%d", name, pid[0], num);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::NotifyGetAddrOffset(
    const int32_t deviceId, const uint32_t notifyId, uint64_t* const devAddrOffset, const uint32_t tsId)
{
    if (&halResourceDetailQuery != nullptr) {
        struct halResourceIdInputInfo key = {DRV_NOTIFY_ID, tsId, notifyId, {0}};
        struct halResourceDetailInfo info = {DRV_RES_QUERY_OFFSET, 0, 0, {0}};
        const drvError_t drvRet = halResourceDetailQuery(static_cast<uint32_t>(deviceId), &key, &info);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "halResourceDetailQuery call failed, drvRetCode=%d, drvDevId=%d, notifyid=%u, tsId=%u.",
                static_cast<int32_t>(drvRet), deviceId, notifyId, tsId);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        if (devAddrOffset != nullptr) {
            *devAddrOffset = info.value0;
        }
        return RT_ERROR_NONE;
    }
    COND_RETURN_WARN(
        &drvNotifyIdAddrOffset == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] drvNotifyIdAddrOffset unavailable.");
    drvNotifyInfo drvInfo = {};
    drvInfo.tsId = tsId;
    drvInfo.notifyId = notifyId;

    const drvError_t drvRet = drvNotifyIdAddrOffset(static_cast<uint32_t>(deviceId), &drvInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvNotifyIdAddrOffset call failed, drvRetCode=%d, drvDevId=%d, notifyid=%u, tsId=%u.",
            static_cast<int32_t>(drvRet), deviceId, notifyId, tsId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    if (devAddrOffset != nullptr) {
        *devAddrOffset = drvInfo.devAddrOffset;
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::LoadProgram(
    const int32_t devId, void* const prog, const uint32_t offset, const uint64_t size, void** const vPtr)
{
    COND_RETURN_WARN(
        &drvLoadProgram == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] drvLoadProgram does not support.");
    const drvError_t drvRet = drvLoadProgram(static_cast<DVdevice>(devId), prog, offset, size, vPtr);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvLoadProgram call failed, drvRetCode=%d, drvDevId=%d, offset=%u, size=%" PRIu64 "(bytes).",
            static_cast<int32_t>(drvRet), devId, offset, size);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDevicePhyIdByIndex(const uint32_t devIndex, uint32_t* const phyId)
{
    const drvError_t drvRet = drvDeviceGetPhyIdByIndex(devIndex, phyId);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvDeviceGetPhyIdByIndex call failed, drvRetCode=%d, devIndex=%u.", static_cast<int32_t>(drvRet),
            devIndex);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDeviceIndexByPhyId(const uint32_t phyId, uint32_t* const devIndex)
{
    const drvError_t drvRet = drvDeviceGetIndexByPhyId(phyId, devIndex);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvDeviceGetIndexByPhyId call failed, drvRetCode=%d, phyId=%u.", static_cast<int32_t>(drvRet),
            phyId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::EnableP2P(const uint32_t devIdDes, const uint32_t phyIdSrc, const uint32_t flag)
{
    const rtChipType_t type = Runtime::Instance()->GetChipType();
    // Static function does not have featureSet
    if (!IS_SUPPORT_CHIP_FEATURE(type, RtOptionalFeatureType::RT_FEATURE_DEVICE_P2P)) {
        UNUSED(devIdDes);
        UNUSED(phyIdSrc);
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1005, "enabling peer-to-peer (P2P) access between devices");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    } else {
        const drvError_t drvRet = halDeviceEnableP2P(devIdDes, phyIdSrc, flag);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "halDeviceEnableP2P call failed, drvRetCode=%d, drvDevId=%u, phyIdSrc=%u.",
                static_cast<int32_t>(drvRet), devIdDes, phyIdSrc);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
        RT_LOG(RT_LOG_INFO, "devIdDes=%u, phyIdSrc=%u, flag=%u", devIdDes, phyIdSrc, flag);
        return RT_ERROR_NONE;
    }
}

rtError_t NpuDriver::EnableP2PNotify(const uint32_t deviceId, const uint32_t peerPhyDeviceId, const uint32_t flag)
{
    uint32_t phyDeviceId = 0U;
    rtError_t error = GetDevicePhyIdByIndex(deviceId, &phyDeviceId);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    if (phyDeviceId == peerPhyDeviceId) {
        RT_LOG(RT_LOG_INFO, "phyId=%u, peerPhyId=%u, flag=%u", phyDeviceId, peerPhyDeviceId, flag);
        return RT_ERROR_NONE;
    }

    if (&halDeviceEnableP2PNotify == nullptr) {
        if ((flag & RT_NOTIFY_IMPORT_FLAG_ENABLE_PEER_ACCESS) != 0U) {
            uint32_t peerDeviceId = 0U;
            /* 单机多容器场景无法通过对端物理id获取到逻辑id, 调用下面接口会报错, flag=2的场景需要升级driver包走新接口 */
            error = GetDeviceIndexByPhyId(peerPhyDeviceId, &peerDeviceId);
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
            error = EnableP2P(peerDeviceId, phyDeviceId, 0U);
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
            error = EnableP2P(deviceId, peerPhyDeviceId, 0U);
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        }
    } else {
        const drvError_t drvRet = halDeviceEnableP2PNotify(phyDeviceId, peerPhyDeviceId, 0U);
        COND_RETURN_WARN(
            drvRet == DRV_ERROR_NOT_SUPPORT, RT_GET_DRV_ERRCODE(drvRet),
            "[drv api] halDeviceEnableP2PNotify does not support");
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "halDeviceEnableP2PNotify call failed, drvRetCode=%d, phyId=%u, peerPhyId=%u, flag=%u.",
                static_cast<int32_t>(drvRet), phyDeviceId, peerPhyDeviceId, flag);
            return RT_GET_DRV_ERRCODE(drvRet);
        }
    }

    RT_LOG(RT_LOG_INFO, "phyId=%u, peerPhyId=%u, flag=%u", phyDeviceId, peerPhyDeviceId, flag);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::DisableP2P(const uint32_t devIdDes, const uint32_t phyIdSrc)
{
    const rtChipType_t type = Runtime::Instance()->GetChipType();
    // Static function does not have featureSet
    if (!IS_SUPPORT_CHIP_FEATURE(type, RtOptionalFeatureType::RT_FEATURE_DEVICE_P2P)) {
        UNUSED(devIdDes);
        UNUSED(phyIdSrc);
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1005, "disabling peer-to-peer (P2P) access between devices");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    } else {
        constexpr uint32_t flag = 0U;
        const drvError_t drvRet = halDeviceDisableP2P(devIdDes, phyIdSrc, flag);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "halDeviceDisableP2P call failed, drvRetCode=%d, devIdDes=%u, phyIdSrc=%u.",
                static_cast<int32_t>(drvRet), devIdDes, phyIdSrc);
            return RT_GET_DRV_ERRCODE(drvRet);
        }

        return RT_ERROR_NONE;
    }
}

rtError_t NpuDriver::DeviceCanAccessPeer(int32_t* const canAccessPeer, const uint32_t dev, const uint32_t peerDevice)
{
    const drvError_t drvRet = halDeviceCanAccessPeer(canAccessPeer, dev, peerDevice);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halDeviceCanAccessPeer call failed, drvRetCode=%d, device=%u, peerDevice=%u.",
            static_cast<int32_t>(drvRet), dev, peerDevice);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetP2PStatus(const uint32_t devIdDes, const uint32_t phyIdSrc, uint32_t* const status)
{
    const rtChipType_t type = Runtime::Instance()->GetChipType();
    // Static function does not have featureSet
    if (!IS_SUPPORT_CHIP_FEATURE(type, RtOptionalFeatureType::RT_FEATURE_DEVICE_P2P)) {
        UNUSED(devIdDes);
        UNUSED(phyIdSrc);
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1005, "getting the peer-to-peer (P2P) access status between devices");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    } else {
        const drvError_t drvRet = drvGetP2PStatus(devIdDes, phyIdSrc, status);
        if (drvRet != DRV_ERROR_NONE) {
            DRV_ERROR_PROCESS(
                drvRet, "drvGetP2PStatus call failed, drvRetCode=%d, devIdDes=%u, phyIdSrc=%u.",
                static_cast<int32_t>(drvRet), devIdDes, phyIdSrc);
            return RT_GET_DRV_ERRCODE(drvRet);
        }

        return RT_ERROR_NONE;
    }
}

rtError_t NpuDriver::DeviceGetBareTgid(uint32_t* const pid) const
{
    *pid = static_cast<uint32_t>(drvDeviceGetBareTgid());
    return RT_ERROR_NONE;
}

bool NpuDriver::CheckIsSupportFeature(uint32_t devId, int32_t featureType)
{
    if (&halSupportFeature == nullptr) {
        RT_LOG(RT_LOG_INFO, "halSupportFeature does not exist");
        return false;
    }

    if (featureType < 0 || static_cast<drvFeature_t>(featureType) >= FEATURE_MAX) {
        RT_LOG(
            RT_LOG_ERROR, "featureType=%s(%d) is invalid.",
            (featureType == static_cast<int32_t>(FEATURE_MAX)) ? "FEATURE_MAX" : "UNKNOWN", featureType);
        return false;
    }

    static constexpr const char_t* featureNameTable[] = {
        "FEATURE_TRSDRV_SQ_DEVICE_MEM_PRIORITY",
        nullptr, // FEATURE_PROF_AICPU_CHAN is not queried by Runtime.
        "FEATURE_SVM_GET_USER_MALLOC_ATTR",
        "FEATURE_MEMCPY_BATCH_ASYNC",
        "FEATURE_TRSDRV_SQ_SUPPORT_DYNAMIC_BIND",
        "FEATURE_HOST_PIN_REGISTER_SUPPORT_UVA",
        "FEATURE_SVM_VMM_NORMAL_GRANULARITY",
        "FEATURE_TRSDRV_IS_SQ_SUPPORT_DYNAMIC_BIND_VERSION",
        "FEATURE_SVM_MEM_HOST_UVA",
        "FEATURE_DMS_GET_QOS_MASTER_CONFIG",
        "FEATURE_DMS_QUERY_CHIP_DIE_ID",
        "FEATURE_SVM_MEM_REGISTER_QUERY_AND_GET_ATTR",
        "FEATURE_APM_RES_MAP_REMOTE",
        "FEATURE_SVM_MEM_REGISTER_HOST_PINNED",
        "FEATURE_DMS_GET_BOARD_LOCATION",
        "FEATURE_SVM_PROCESS_DEVICE_MEM_SNAPSHOT",
        "FEATURE_SVM_GET_ADDR_SEG",
        "FEATURE_TRSDRV_SUPPORT_UNLIMIT_STREAM",
        "FEATURE_SVM_MEMCPY_SUPPORT_REGISTER_ADDR",
        "FEATURE_SVM_SUPPORT_DMA_BUF_EXPORT",
    };

    static_assert(
        (sizeof(featureNameTable) / sizeof(featureNameTable[0])) == static_cast<size_t>(FEATURE_MAX),
        "featureNameTable must match drvFeature_t");

    const char_t* const featureName = featureNameTable[static_cast<size_t>(featureType)];
    if (featureName == nullptr) {
        RT_LOG(RT_LOG_INFO, "featureType %d does not exist", featureType);
        return false;
    }

    const bool isSupported = halSupportFeature(devId, static_cast<drvFeature_t>(featureType));
    RT_LOG(RT_LOG_INFO, "%s %s, drv devId=%u.", (isSupported ? "Support" : "Not support"), featureName, devId);
    return isSupported;
}

rtError_t NpuDriver::MemQueueQueryInfoV2(const int32_t devId, const uint32_t qid, QueueInfo* memQueInfo)
{
    RT_LOG(RT_LOG_DEBUG, "query queue info, drv devId=%d, qid=%u.", devId, qid);

    COND_RETURN_WARN(
        &halQueueQueryInfo == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halQueueQueryInfo does not exist.");
    const drvError_t drvRet = halQueueQueryInfo(static_cast<uint32_t>(devId), qid, memQueInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halQueueQueryInfo call failed, drvRetCode=%d, drvDevId=%d, qid=%u.", static_cast<int32_t>(drvRet),
            devId, qid);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemQueueQueryInfo(const int32_t devId, const uint32_t qid, rtMemQueueInfo_t* const queInfo)
{
    QueueInfo memQueInfo = {};
    const rtError_t ret = MemQueueQueryInfoV2(devId, qid, &memQueInfo);
    ERROR_RETURN(ret, "queue info query failed, ret=%#x", static_cast<uint32_t>(ret));

    // only size is valid in host halQueueQueryInfo api
    queInfo->size = memQueInfo.size;
    queInfo->id = memQueInfo.id;
    queInfo->depth = static_cast<uint32_t>(memQueInfo.depth);
    queInfo->status = memQueInfo.status;

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::QueueSubscribe(const int32_t devId, const uint32_t qId, const uint32_t groupId, const int32_t type)
{
    RT_LOG(RT_LOG_INFO, "Esched attach device, drv devId=%d.", devId);

    COND_RETURN_WARN(
        &halQueueSubscribe == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halQueueSubscribe does not exist.");

    const drvError_t drvRet = halQueueSubscribe(static_cast<uint32_t>(devId), qId, groupId, type);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halQueueSubscribe call failed, drvRetCode=%d, drvDevId=%d.", static_cast<int32_t>(drvRet), devId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::QueueSubF2NFEvent(const int32_t devId, const uint32_t qId, const uint32_t groupId)
{
    RT_LOG(RT_LOG_INFO, "Esched attach device, drv devId=%d.", devId);

    COND_RETURN_WARN(
        &halQueueSubF2NFEvent == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halQueueSubF2NFEvent does not exist.");

    const drvError_t drvRet = halQueueSubF2NFEvent(static_cast<uint32_t>(devId), qId, groupId);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halQueueSubF2NFEvent call failed, drvRetCode=%d, drvDevId=%d.", static_cast<int32_t>(drvRet),
            devId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::QueryDevPid(const rtBindHostpidInfo_t* const info, int32_t* const devPid)
{
    RT_LOG(RT_LOG_INFO, "chipId=%d, hostPid=%u.", info->chipId, static_cast<uint32_t>(info->hostPid));

    COND_RETURN_WARN(
        &halQueryDevpid == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halQueryDevpid does not exist.");
    struct halQueryDevpidInfo drvInfo;
    const errno_t ret = memset_s(&drvInfo, sizeof(drvInfo), 0, sizeof(drvInfo));
    COND_LOG_ERROR(ret != EOK, "memset_s failed, size=%zu(bytes), retCode=%d!", sizeof(drvInfo), ret);
    drvInfo.hostpid = info->hostPid;
    drvInfo.vfid = info->vfid;
    drvInfo.devid = info->chipId;
    drvInfo.proc_type = static_cast<enum devdrv_process_type>(info->cpType);

    const drvError_t drvRet = halQueryDevpid(drvInfo, devPid);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "[drv api] halQueryDevpid failed: ChipId=%d, hostPid=%u, drvRetCode=%d.", info->chipId,
            static_cast<uint32_t>(info->hostPid), static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetChipCount(uint32_t* const cnt)
{
    *cnt = 1U;
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetChipList(uint32_t chipList[], const uint32_t cnt)
{
    for (uint32_t i = 0U; i < cnt; i++) {
        chipList[i] = i;
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDeviceCountFromChip(const uint32_t chipId, uint32_t* const cnt)
{
    UNUSED(chipId);
    *cnt = 1U;
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDeviceFromChip(const uint32_t chipId, uint32_t deviceList[], const uint32_t cnt)
{
    UNUSED(chipId);
    for (uint32_t i = 0U; i < cnt; i++) {
        deviceList[i] = i;
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetChipFromDevice(const uint32_t deviceId, uint32_t* const chipId)
{
    if (!IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_MULTI_CHIP)) {
        *chipId = 0U;
        return RT_ERROR_NONE;
    }
    COND_RETURN_WARN(
        &halGetChipFromDevice == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halGetChipFromDevice does not exist.");

    const drvError_t drvRet = halGetChipFromDevice(static_cast<int32_t>(deviceId), RtPtrToPtr<int32_t*>(chipId));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halGetChipFromDevice call failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_INFO, "deviceId=%u, chipId=%u.", deviceId, *chipId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetPairDevicesInfo(
    const uint32_t devId, const uint32_t otherDevId, const int32_t infoType, int64_t* const val, const bool deviceFlag)
{
    drvError_t drvRet = DRV_ERROR_NONE;
    if (!deviceFlag) {
        drvRet = halGetPairDevicesInfo(devId, otherDevId, infoType, val);
    } else {
        drvRet = halGetPairPhyDevicesInfo(devId, otherDevId, infoType, val);
    }

    if (drvRet == DRV_ERROR_NOT_SUPPORT) {
        std::string name = deviceFlag ? "halGetPairPhyDevicesInfo" : "halGetPairDevicesInfo";
        RT_LOG(RT_LOG_WARNING, "does not support %s!", name.c_str());
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    if (drvRet != DRV_ERROR_NONE) {
        std::string name = deviceFlag ? "halGetPairPhyDevicesInfo" : "halGetPairDevicesInfo";
        DRV_ERROR_PROCESS(
            drvRet, "[drv api] %s failed: drv devId=%u, drv otherDevId=%u, infoType=%d(%s), drvRetCode=%d!",
            name.c_str(), devId, otherDevId, infoType,
            (infoType == DEVS_INFO_TYPE_TOPOLOGY) ? "DEVS_INFO_TYPE_TOPOLOGY" : "UNKNOWN",
            static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetCapabilityGroupInfo(
    const int32_t deviceId, const int32_t ownerId, const int32_t groupId, struct capability_group_info* const groupInfo,
    const int32_t groupCount)
{
    const drvError_t drvRet = halGetCapabilityGroupInfo(deviceId, ownerId, groupId, groupInfo, groupCount);
    if (drvRet == DRV_ERROR_NOT_SUPPORT) {
        RT_LOG(RT_LOG_WARNING, "not support halGetCapabilityGroupInfo!");
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halGetCapabilityGroupInfo call failed, drvRetCode=%d, drvDevId=%d.", static_cast<int32_t>(drvRet),
            deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetChipCapability(const uint32_t deviceId, struct halCapabilityInfo* const info)
{
    const drvError_t drvRet = halGetChipCapability(deviceId, info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halGetChipCapability call failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet),
            deviceId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetSmmuFaultValid(uint32_t deviceId, bool& isValid)
{
    COND_RETURN_WARN(
        &halCheckProcessStatus == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halCheckProcessStatus does not exist");
    const drvError_t drvRet = halCheckProcessStatus(deviceId, PROCESS_CP1, static_cast<processStatus_t>(2U), &isValid);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halCheckProcessStatus does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halCheckProcessStatus failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetAllUtilizations(const int32_t devId, const rtTypeUtil_t kind, uint8_t* const util)
{
    int32_t infoType;
    switch (kind) {
        case RT_UTIL_TYPE_AICORE:
            infoType = MODULE_TYPE_AICORE;
            break;
        case RT_UTIL_TYPE_AIVECTOR:
            infoType = MODULE_TYPE_VECTOR_CORE;
            break;
        case RT_UTIL_TYPE_AICPU:
            infoType = MODULE_TYPE_AICPU;
            break;
        default:
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1003, "Querying the usage of Cube, Vector, and AI CPU on the device",
                RtFmtMsg(
                    "%s(%d)", (kind == RT_UTIL_TYPE_MAX) ? "UTIL_TYPE_MAX" : "UNKNOWN", static_cast<int32_t>(kind)),
                "kind", "(0, " + std::to_string(RT_UTIL_TYPE_MAX) + ")");
            return RT_ERROR_INVALID_VALUE;
    }
    int64_t value = 0;
    const drvError_t drvRet = halGetDeviceInfo(devId, infoType, static_cast<int32_t>(INFO_TYPE_UTILIZATION), &value);
    COND_RETURN_WARN(drvRet == DRV_ERROR_NOT_SUPPORT, RT_GET_DRV_ERRCODE(drvRet), "not support"); // special state
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halGetDeviceInfo call failed, drvRetCode=%d, drvDevId=%d.", static_cast<int32_t>(drvRet), devId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    *util = static_cast<uint8_t>(value);
    RT_LOG(
        RT_LOG_INFO, "success: drv devId=%d, utilType=" RT_ENUM_LOG_FORMAT("%d") ", util=%u", devId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(kind), RtTypeUtilToString(kind)), *util);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HdcServerCreate(const int32_t devId, const rtHdcServiceType_t type, rtHdcServer_t* const server)
{
    COND_RETURN_WARN(
        &drvHdcServerCreate == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] drvHdcServerCreate does not exist");
    RT_LOG(
        RT_LOG_INFO, "drvHdcServerCreate enter, drv devId=%d, type=" RT_ENUM_LOG_FORMAT("%d"), devId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), RtHdcServiceTypeToString(type)));
    const drvError_t drvRet = drvHdcServerCreate(devId, static_cast<int32_t>(type), RtPtrToPtr<HDC_SERVER*>(server));
    RT_LOG(
        RT_LOG_INFO, "drvHdcServerCreate return, drv devId=%d, type=" RT_ENUM_LOG_FORMAT("%d") ", drvRet=%d", devId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), RtHdcServiceTypeToString(type)), drvRet);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "drvHdcServerCreate call failed, drvRetCode=%d, drvDevId=%u.", static_cast<int32_t>(drvRet), devId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HdcServerDestroy(rtHdcServer_t const server)
{
    COND_RETURN_WARN(
        &drvHdcServerDestroy == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] drvHdcServerDestroy does not exist");
    RT_LOG(RT_LOG_INFO, "drvHdcServerDestroy enter");
    const drvError_t drvRet = drvHdcServerDestroy(RtPtrToPtr<HDC_SERVER>(server));
    RT_LOG(RT_LOG_INFO, "drvHdcServerDestroy return, drvRet=%d", drvRet);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvHdcServerDestroy failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HdcSessionConnect(
    const int32_t peerNode, const int32_t peerDevId, rtHdcClient_t const client, rtHdcSession_t* const session)
{
    COND_RETURN_WARN(
        &drvHdcSessionConnect == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] drvHdcSessionConnect does not exist");
    RT_LOG(RT_LOG_INFO, "drvHdcSessionConnect enter, node=%d, drv devId=%d", peerNode, peerDevId);
    const drvError_t drvRet =
        drvHdcSessionConnect(peerNode, peerDevId, RtPtrToPtr<HDC_CLIENT>(client), RtPtrToPtr<HDC_SESSION*>(session));
    RT_LOG(RT_LOG_INFO, "drvHdcSessionConnect return, node=%d, drv devId=%d, drvRet=%d", peerNode, peerDevId, drvRet);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvHdcSessionConnect failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::HdcSessionClose(rtHdcSession_t const session)
{
    COND_RETURN_WARN(
        &drvHdcSessionClose == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] drvHdcSessionClose does not exist");
    RT_LOG(RT_LOG_INFO, "drvHdcSessionClose enter");
    const drvError_t drvRet = drvHdcSessionClose(RtPtrToPtr<HDC_SESSION>(session));
    RT_LOG(RT_LOG_INFO, "drvHdcSessionClose return, drvRet=%d", drvRet);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api drvHdcSessionClose failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetServerId(const uint32_t deviceId, int64_t* const serverId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(serverId, RT_ERROR_INVALID_VALUE, "Obtaining the server ID");
    const drvError_t drvRet = halGetDeviceInfo(deviceId, MODULE_TYPE_SYSTEM, INFO_TYPE_SERVER_ID, serverId);
    // 判断是否支持跨机 (71 serverId=0x3FF)
    if (drvRet == DRV_ERROR_NOT_SUPPORT || *serverId == 0x3FF) {
        return RT_ERROR_DRV_NOT_SUPPORT;
    }
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halGetDeviceInfo call failed, drvRetCode=%d, drvDevId=%d.", static_cast<int32_t>(drvRet),
            static_cast<int32_t>(deviceId));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetHostID(uint32_t* hostId)
{
    COND_RETURN_WARN(&halGetHostID == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halGetHostID does not exist");
    const drvError_t drvRet = halGetHostID(hostId);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halGetHostID does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(drvRet, "Call driver api halGetHostID failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
    }
    COND_RETURN_ERROR(
        drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet), "[drv api]halGetHostID failed. drvRetCode=%d.",
        static_cast<int32_t>(drvRet));
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::GetPageFaultCount(const uint32_t deviceId, uint32_t* const value)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        value, RT_ERROR_INVALID_VALUE, "Querying the number of errors on the SVM page of a specified device");
    struct drv_process_status_output out = {};
    COND_RETURN_WARN(
        &halCheckProcessStatusEx == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halCheckProcessStatusEx does not exist");
    const drvError_t drvRet = halCheckProcessStatusEx(deviceId, PROCESS_CP1, STATUS_SVM_PAGE_FALUT_ERR_CNT, &out);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halCheckProcessStatusEx failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    *value = out.result;
    RT_LOG(RT_LOG_DEBUG, "drv devId=%u, page fault count=%u.", deviceId, *value);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDqsQueInfo(const uint32_t devId, const uint32_t qid, DqsQueueInfo* queInfo)
{
    COND_RETURN_WARN(
        &halQueueGetDqsQueInfo == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halQueueGetDqsQueInfo does not exist");

    const drvError_t drvRet = halQueueGetDqsQueInfo(devId, qid, queInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halQueueGetDqsQueInfo failed, drvRetCode=%d, qid=%u.",
            static_cast<int32_t>(drvRet), qid);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(
        RT_LOG_INFO,
        "halQueueGetDqsQueInfo: qid=%u, type=%d, enqueOpAddr=%#llx, dequeOpAddr=%#llx, "
        "prodqOwAddr=%#llx, prodqStatAddr=%#llx",
        qid, queInfo->queType, queInfo->enqueOpAddr, queInfo->dequeOpAddr, queInfo->prodqOwAddr,
        queInfo->prodqStatAddr);

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDqsMbufPoolInfo(const uint32_t poolId, DqsPoolInfo* dqsPoolInfo)
{
    COND_RETURN_WARN(
        &halBuffGetDQSPoolInfoById == nullptr, RT_ERROR_DRV_NOT_SUPPORT,
        "[drv api] halBuffGetDQSPoolInfoById does not exist");

    const drvError_t drvRet = halBuffGetDQSPoolInfoById(poolId, dqsPoolInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halBuffGetDQSPoolInfoById call failed, drvRetCode=%d, poolId=%u.", static_cast<int32_t>(drvRet),
            poolId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(
        RT_LOG_INFO,
        "dqs mbuf pool info, pool_id=%u, dataPoolBaseAddr=%#llx, dataPoolBlkSize=%#x, "
        "dataPoolBlkOffset=%#x, headPoolBaseAddr=%#llx, headPoolBlkSize=%#x, headPoolBlkOffset=%#x, allocOpAddr=%#llx, "
        "freeOpAddr=%#llx",
        poolId, dqsPoolInfo->dataPoolBaseAddr, dqsPoolInfo->dataPoolBlkSize, dqsPoolInfo->dataPoolBlkOffset,
        dqsPoolInfo->headPoolBaseAddr, dqsPoolInfo->headPoolBlkSize, dqsPoolInfo->headPoolBlkOffset,
        dqsPoolInfo->allocOpAddr, dqsPoolInfo->freeOpAddr);

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetCentreNotify(int32_t index, int32_t* value)
{
    COND_RETURN_WARN(
        &halCentreNotifyGet == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halCentreNotifyGet does not exist");

    const drvError_t drvRet = halCentreNotifyGet(index, value);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halCentreNotifyGet failed, drvRetCode=%d, index=%d.", static_cast<int32_t>(drvRet),
            index);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(RT_LOG_INFO, "Success, index=%d, value=%d.", index, *value);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::MemRetainAllocationHandle(void* virPtr, rtDrvMemHandle* handle)
{
    COND_RETURN_WARN(
        &halMemRetainAllocationHandle == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemRetainAllocationHandle does not exist");

    const drvError_t drvRet = halMemRetainAllocationHandle(RtPtrToPtr<drv_mem_handle_t**>(handle), virPtr);
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemRetainAllocationHandle does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemRetainAllocationHandle failed, drvRetCode=%d.",
            static_cast<int32_t>(drvRet));
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MemGetAllocationPropertiesFromHandle(rtDrvMemHandle handle, rtDrvMemProp_t* prop)
{
    COND_RETURN_WARN(
        &halMemGetAllocationPropertiesFromHandle == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemGetAllocationPropertiesFromHandle does not exist");

    const drvError_t drvRet = halMemGetAllocationPropertiesFromHandle(
        RtPtrToPtr<struct drv_mem_prop*>(prop), RtPtrToPtr<drv_mem_handle_t*>(handle));
    COND_RETURN_WARN(
        drvRet == DRV_ERROR_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemGetAllocationPropertiesFromHandle does not support.");
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halMemGetAllocationPropertiesFromHandle call failed, drvRetCode=%d.",
            static_cast<int32_t>(drvRet));
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MemGetAddressRange(void* ptr, void** pbase, size_t* psize)
{
    COND_RETURN_WARN(
        &halMemGetAddressRange == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemGetAddressRange does not exist");
    DVdeviceptr drv_base = 0;
    DVdeviceptr* drv_base_arg = (pbase == nullptr) ? nullptr : &drv_base;
    const drvError_t drvRet = halMemGetAddressRange(RtPtrToPtr<DVdeviceptr>(ptr), drv_base_arg, psize);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halMemGetAddressRange failed, drvRetCode=%d, ptr=%p.",
            static_cast<int32_t>(drvRet), ptr);
    }
    if (pbase != nullptr) {
        *pbase = RtPtrToPtr<void*>(drv_base);
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MemHandleSetAttribute(rtDrvMemHandle handle, HandleAttrType type, rtHandleAttr& attr)
{
    COND_RETURN_WARN(
        &halMemHandleSetAttribute == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemHandleSetAttribute does not exist");
    HandleAttr handleAttr = {attr.memMapRoute, {0, 0, 0, 0}};
    const drvError_t drvRet = halMemHandleSetAttribute(RtPtrToPtr<drv_mem_handle_t*>(handle), type, handleAttr);
    if (drvRet == DRV_ERROR_NOT_EXIST) {
        RT_LOG(
            RT_LOG_WARNING, "adviceLink=%u is not supported, drvRetCode=%d, type=%d, handleAttr.mem_map_route=%u.",
            attr.memMapRoute, static_cast<int32_t>(drvRet), type, handleAttr.mem_map_route);
        return RT_ERROR_DRV_LINK_TYPE_NOT_SUPPORTED;
    } else if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet,
            "halMemHandleSetAttribute call failed, drvRetCode=%d, type=%s(%d), memMapRoute=%u, "
            "handleAttr.mem_map_route=%u.",
            static_cast<int32_t>(drvRet), HandleAttrTypeName(type), type, attr.memMapRoute, handleAttr.mem_map_route);
    } else { // clean code
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::MemHandleGetAttribute(rtDrvMemHandle handle, HandleAttrType type, rtHandleAttr* attr)
{
    COND_RETURN_WARN(
        &halMemHandleGetAttribute == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT,
        "[drv api] halMemHandleGetAttribute does not exist");
    const drvError_t drvRet =
        halMemHandleGetAttribute(RtPtrToPtr<drv_mem_handle_t*>(handle), type, RtPtrToPtr<HandleAttr*>(attr));
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halMemHandleGetAttribute call failed, drvRetCode=%d, type=%s(%d).", static_cast<int32_t>(drvRet),
            HandleAttrTypeName(type), type);
    }
    return RT_GET_DRV_ERRCODE(drvRet);
}

rtError_t NpuDriver::GetChipIdDieId(
    const uint32_t devId, const uint32_t remoteDevId, const uint32_t remotePhyId, int64_t& chipId, int64_t& dieId)
{
    rtError_t chipIdError = RT_ERROR_NONE;
    rtError_t dieIdError = RT_ERROR_NONE;
    if (CheckIsSupportFeature(devId, FEATURE_DMS_QUERY_CHIP_DIE_ID)) {
        chipIdError = GetPhyDevInfo(remotePhyId, MODULE_TYPE_SYSTEM, RT_PHY_INFO_TYPE_PHY_CHIP_ID, &chipId);
        dieIdError = GetPhyDevInfo(remotePhyId, MODULE_TYPE_SYSTEM, RT_PHY_INFO_TYPE_PHY_DIE_ID, &dieId);
    } else {
        chipIdError = GetDevInfo(remoteDevId, MODULE_TYPE_SYSTEM, INFO_TYPE_PHY_CHIP_ID, &chipId);
        dieIdError = GetDevInfo(remoteDevId, MODULE_TYPE_SYSTEM, INFO_TYPE_PHY_DIE_ID, &dieId);
    }
    ERROR_RETURN_MSG_INNER(
        chipIdError, "Get chipId fail, retCode=%#x, devId=%u, deviceId=%u, phyId=%u", chipIdError, devId, remoteDevId,
        remotePhyId);
    ERROR_RETURN_MSG_INNER(
        dieIdError, "Get dieId fail, retCode=%#x, devId=%u, deviceId=%u, phyId=%u", dieIdError, devId, remoteDevId,
        remotePhyId);
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetTopologyType(
    const uint32_t devId, const uint32_t remoteDevId, const uint32_t remotePhyId, int64_t* const val)
{
    rtError_t error = RT_ERROR_NONE;
    if (CheckIsSupportFeature(devId, FEATURE_DMS_QUERY_CHIP_DIE_ID)) {
        uint32_t phyDevId;
        error = GetDevicePhyIdByIndex(devId, &phyDevId);
        ERROR_RETURN_MSG_INNER(error, "GetDevicePhyIdByIndex failed, retCode=%#x, devId=%u", error, devId);
        error = GetPairDevicesInfo(phyDevId, remotePhyId, DEVS_INFO_TYPE_TOPOLOGY, val, true);
        ERROR_RETURN_MSG_INNER(
            error, "Get topology type failed, retCode=%#x, phyDevId=%u, remotePhyId=%u", error, phyDevId, remotePhyId);
    } else {
        error = GetPairDevicesInfo(devId, remoteDevId, DEVS_INFO_TYPE_TOPOLOGY, val, false);
        ERROR_RETURN_MSG_INNER(
            error, "Get topology type failed, retCode=%#x, devId=%u, remoteDevId=%u", error, devId, remoteDevId);
    }
    return RT_ERROR_NONE;
}
rtError_t NpuDriver::SetStreamPriorityValue(Stream* const stm, const uint32_t streamPriority)
{
    ts_ctrl_msg_body_t streamPriorityIn = {};
    ts_ctrl_msg_body_t streamPriorityAck = {};
    size_t ackCount = sizeof(ts_ctrl_msg_body_t);

    streamPriorityIn.type = OP_UPDATE_STREAM_PRIORITY;
    uint32_t tsId = stm->Device_()->DevGetTsId();
    uint32_t sqId = stm->GetSqId();
    streamPriorityIn.u.update_and_query_stream_priority.sqId = sqId;
    streamPriorityIn.u.update_and_query_stream_priority.tsId = tsId;
    streamPriorityIn.u.update_and_query_stream_priority.priority = streamPriority;
    uint32_t deviceId = stm->Device_()->Id_();
    struct tsdrv_ctrl_msg para;
    para.tsid = tsId;
    para.msg_len = sizeof(ts_ctrl_msg_body_t);
    para.msg = static_cast<void*>(&streamPriorityIn);

    COND_RETURN_WARN(&halTsdrvCtl == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halTsdrvCtl does not exist.");
    RT_LOG(RT_LOG_INFO, "device_id=%u, sq_id=%u, ts_id=%u.", deviceId, sqId, tsId);
    const drvError_t drvRet = halTsdrvCtl(
        deviceId, TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&para), sizeof(tsdrv_ctrl_msg),
        static_cast<void*>(&streamPriorityAck), &ackCount);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet), "device_id=%u, ts_id=%u, drvRetCode=%d.",
        deviceId, tsId, static_cast<int32_t>(drvRet));

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetStreamPriorityValue(Stream* const stm, uint32_t* const streamPriority)
{
    ts_ctrl_msg_body_t streamPriorityIn = {};
    ts_ctrl_msg_body_t streamPriorityAck = {};
    size_t ackCount = sizeof(ts_ctrl_msg_body_t);

    streamPriorityIn.type = OP_QUERY_STREAM_PRIORITY;
    uint32_t tsId = stm->Device_()->DevGetTsId();
    uint32_t sqId = stm->GetSqId();
    streamPriorityIn.u.update_and_query_stream_priority.sqId = sqId;
    streamPriorityIn.u.update_and_query_stream_priority.tsId = tsId;
    const size_t resv_count = sizeof(streamPriorityIn.u.update_and_query_stream_priority.resv) /
                              sizeof(streamPriorityIn.u.update_and_query_stream_priority.resv[0]);
    for (size_t i = 0; i < resv_count; i++) {
        streamPriorityIn.u.update_and_query_stream_priority.resv[i] = 0;
    }
    uint32_t deviceId = stm->Device_()->Id_();
    struct tsdrv_ctrl_msg para;
    para.tsid = tsId;
    para.msg_len = sizeof(ts_ctrl_msg_body_t);
    para.msg = static_cast<void*>(&streamPriorityIn);

    COND_RETURN_WARN(&halTsdrvCtl == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halTsdrvCtl does not exist.");
    RT_LOG(RT_LOG_INFO, "device_id=%u, sqId=%u", deviceId, sqId);
    const drvError_t drvRet = halTsdrvCtl(
        deviceId, TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&para), sizeof(tsdrv_ctrl_msg),
        static_cast<void*>(&streamPriorityAck), &ackCount);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet),
        "device_id=%u, ts_id=%u, sqId=%u, drvRetCode=%d.", deviceId, tsId, sqId, static_cast<int32_t>(drvRet));
    *streamPriority = streamPriorityAck.u.update_and_query_stream_priority.priority;

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDeviceSplitMode(const uint32_t deviceId, uint32_t* const splitMode)
{
    COND_RETURN_WARN(
        &halGetDeviceSplitMode == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halGetDeviceSplitMode does not exist.");

    uint32_t drvSplitMode = 0U;
    const drvError_t drvRet = halGetDeviceSplitMode(deviceId, &drvSplitMode);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet), "device_id=%u, drvRetCode=%d.", deviceId,
        static_cast<int32_t>(drvRet));

    *splitMode = drvSplitMode;

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetSwapBufferInfo(const uint32_t deviceId, const uint32_t tsId, uint64_t* const swapBufferBaseAddr)
{
    ts_ctrl_msg_body_t swapBufferIn = {};
    ts_ctrl_msg_body_t swapBufferAck = {};
    size_t ackCount = sizeof(ts_ctrl_msg_body_t);

    swapBufferIn.type = OP_QUERY_SWAP_BUFFER_INFO;
    const size_t resv_count =
        sizeof(swapBufferIn.u.query_swap_buffer_info.resv) / sizeof(swapBufferIn.u.query_swap_buffer_info.resv[0]);
    for (size_t i = 0; i < resv_count; i++) {
        swapBufferIn.u.query_swap_buffer_info.resv[i] = 0;
    }

    struct tsdrv_ctrl_msg para;
    para.tsid = tsId;
    para.msg_len = sizeof(ts_ctrl_msg_body_t);
    para.msg = static_cast<void*>(&swapBufferIn);

    COND_RETURN_WARN(&halTsdrvCtl == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halTsdrvCtl does not exist.");
    RT_LOG(RT_LOG_INFO, "device_id=%u, ts_id=%u", deviceId, tsId);
    const drvError_t drvRet = halTsdrvCtl(
        deviceId, TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&para), sizeof(tsdrv_ctrl_msg),
        static_cast<void*>(&swapBufferAck), &ackCount);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet), "device_id=%u, ts_id=%u, drvRetCode=%d.",
        deviceId, tsId, static_cast<int32_t>(drvRet));

    *swapBufferBaseAddr = swapBufferAck.u.query_swap_buffer_info.swap_buffer_base_addr;

    return RT_ERROR_NONE;
}
} // namespace runtime
} // namespace cce
