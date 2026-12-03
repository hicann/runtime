/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "npu_driver.hpp"
#include "enum_desc.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {
static std::string DriverIpcAttrTypeToString(const uint32_t type)
{
    static constexpr std::initializer_list<ErrMsgNamedValue> names = {
        {RT_ATTR_TYPE_MEM_MAP, "RT_ATTR_TYPE_MEM_MAP"},
        {SHMEM_ATTR_TYPE_NO_WLIST_IN_SERVER, "SHMEM_ATTR_TYPE_NO_WLIST_IN_SERVER"},
    };
    return EnumValueDescription(type, names);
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

} // namespace runtime
} // namespace cce
