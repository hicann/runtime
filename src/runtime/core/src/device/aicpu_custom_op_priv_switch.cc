/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "aicpu_custom_op_priv_switch.hpp"

#include <string>
#include "aicpu_c.hpp"
#include "aicpu_timeout_control.h"
#include "device.hpp"
#include "inner_thread_local.hpp"
#include "osal.hpp"
#include "runtime.hpp"
#include "stream.hpp"

namespace cce {
namespace runtime {
namespace {
constexpr const char_t* CUSTOM_OP_PRIV_SWITCH_KERNEL_NAME = "CustomOpPrivSwitch";
constexpr int32_t CUSTOM_OP_PRIV_SWITCH_SYNC_TIMEOUT_MS = 1091 * 1000;
enum class CustomOpPrivRetCode : uint8_t {
    PRIVILEGE_ENABLED = 0U,
    DEFAULT_ERROR = 1U,
    VERIFY_NOT_CLOSE = 2U,
    UNSUPPORTED_CHIP = 3U,
};

struct CustomOpPrivSwitchArgs {
    uint8_t switchFlag;
    uint8_t retCode;
    uint8_t rsv[2];
};

void LogCustomOpPrivSwitchResult(const uint32_t devId, const uint8_t aicpuRetCode)
{
    if (static_cast<CustomOpPrivRetCode>(aicpuRetCode) == CustomOpPrivRetCode::PRIVILEGE_ENABLED) {
        RT_LOG(RT_LOG_EVENT, "Privileged execution was enabled for custom AICPU operators, deviceId=%u.", devId);
        return;
    }
    std::string detail = "";
    switch (static_cast<CustomOpPrivRetCode>(aicpuRetCode)) {
        case CustomOpPrivRetCode::DEFAULT_ERROR:
            break;
        case CustomOpPrivRetCode::VERIFY_NOT_CLOSE:
            detail = " because operator signature verification is still enabled";
            break;
        case CustomOpPrivRetCode::UNSUPPORTED_CHIP:
            detail = " because the chip does not support privileged execution";
            break;
        default:
            break;
    }
    RT_LOG(
        RT_LOG_EVENT,
        "Privileged execution was not enabled for custom AICPU operators%s, deviceId=%u, aicpuRetCode=%u.",
        detail.c_str(), devId, static_cast<uint32_t>(aicpuRetCode));
}

rtError_t ExecuteCustomOpPrivSwitch(const Device* const dev, const uint8_t switchFlag, uint8_t& aicpuRetCode)
{
    Driver* const drv = dev->Driver_();
    NULL_PTR_RETURN(drv, RT_ERROR_INVALID_VALUE);

    const uint32_t devId = dev->Id_();
    void* devArgsBuf = nullptr;
    rtError_t ret = drv->DevMemAllocWithBackupFlag(
        &devArgsBuf, sizeof(CustomOpPrivSwitchArgs), RT_MEMORY_DEFAULT, devId, DevMemBackupType::SNAPSHOT_NO_BACKUP);
    ERROR_RETURN(ret, "Failed to allocate device memory for kernel arguments, deviceId=%u, ret=%d.", devId, ret);
    const ScopeGuard memGuard([&drv, &devArgsBuf, devId]() {
        if (devArgsBuf != nullptr) {
            (void)drv->DevMemFree(devArgsBuf, devId);
        }
    });

    const CustomOpPrivSwitchArgs args = {switchFlag, UINT8_MAX, {0U, 0U}};
    ret = drv->MemCopySync(
        devArgsBuf, sizeof(CustomOpPrivSwitchArgs), &args, sizeof(CustomOpPrivSwitchArgs), RT_MEMCPY_HOST_TO_DEVICE);
    ERROR_RETURN(ret, "Failed to copy kernel arguments from host to device, deviceId=%u, ret=%d.", devId, ret);

    Stream* const stm = dev->GetCtrlSQStream(dev->PrimaryStream_());
    NULL_PTR_RETURN(stm, RT_ERROR_INVALID_VALUE);

    const rtKernelLaunchNames_t names = {nullptr, CUSTOM_OP_PRIV_SWITCH_KERNEL_NAME, CUSTOM_OP_PRIV_SWITCH_KERNEL_NAME};
    rtArgsEx_t argsInfo = {};
    argsInfo.args = devArgsBuf;
    argsInfo.argsSize = static_cast<uint32_t>(sizeof(args));
    argsInfo.isNoNeedH2DCopy = 1U;

    ret = StreamLaunchCpuKernel(&names, 1U, &argsInfo, stm, RT_KERNEL_DEFAULT);
    ERROR_RETURN(
        ret, "Launch CustomOpPrivSwitch kernel failed, kernelName=%s, deviceId=%u, streamId=%d, ret=%d",
        CUSTOM_OP_PRIV_SWITCH_KERNEL_NAME, devId, stm->Id_(), ret);
    ret = stm->Synchronize(false, CUSTOM_OP_PRIV_SWITCH_SYNC_TIMEOUT_MS);
    ERROR_RETURN(
        ret,
        "Synchronize CustomOpPrivSwitch kernel failed, kernelName=%s, deviceId=%u, streamId=%d, timeout=%d ms, ret=%d",
        CUSTOM_OP_PRIV_SWITCH_KERNEL_NAME, devId, stm->Id_(), CUSTOM_OP_PRIV_SWITCH_SYNC_TIMEOUT_MS, ret);

    CustomOpPrivSwitchArgs result = {switchFlag, UINT8_MAX, {0U, 0U}};
    ret = drv->MemCopySync(
        &result, sizeof(CustomOpPrivSwitchArgs), devArgsBuf, sizeof(CustomOpPrivSwitchArgs), RT_MEMCPY_DEVICE_TO_HOST);
    ERROR_RETURN(ret, "Failed to copy kernel results from device to host, deviceId=%u, ret=%d.", devId, ret);
    aicpuRetCode = result.retCode;
    return ret;
}
} // namespace

rtError_t TrySetCustomOpPrivSwitch(const Device* const dev)
{
    COND_RETURN_INFO(
        dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_AICPUSD_LAZY_START), RT_ERROR_NONE,
        "Skip CustomOpPrivSwitch because AICPU lazy start is supported, deviceId=%u.", dev->Id_());

    const uint8_t switchFlag = Runtime::Instance()->GetCustomOpPrivSwitch();
    if (switchFlag == 0U) {
        RT_LOG(
            RT_LOG_INFO, "Skip CustomOpPrivSwitch because the environment switch is not enabled, deviceId=%u.",
            dev->Id_());
        return RT_ERROR_NONE;
    }

    bool isSupported = false;
    rtError_t ret = AicpuTimeoutControl::CheckKernelSupported(dev, "tsKernel:CustomOpPrivSwitch", isSupported);
    ERROR_RETURN(ret, "Query CustomOpPrivSwitch kernel support failed, deviceId=%u, retCode=%d.", dev->Id_(), ret);
    COND_RETURN_WARN(
        !isSupported, RT_ERROR_NONE, "The CustomOpPrivSwitch kernel is not supported. deviceId=%u.", dev->Id_());

    uint8_t aicpuRetCode = UINT8_MAX;
    ret = ExecuteCustomOpPrivSwitch(dev, switchFlag, aicpuRetCode);
    ERROR_RETURN(ret, "CustomOpPrivSwitch failed, deviceId=%u, ret=%d", dev->Id_(), ret);
    LogCustomOpPrivSwitchResult(dev->Id_(), aicpuRetCode);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
