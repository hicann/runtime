/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "aicpusd_feature_ctrl.h"

#include <string>
#include <cstring>
#include "aicpusd_hal_interface_ref.h"
#include "aicpusd_info.h"
#include "aicpusd_status.h"
#include "aicpusd_common.h"
#define AICPU_PLAT_GET_CHIP(type) (((type) >> 8U) & 0xffU)
namespace AicpuSchedule {
constexpr uint32_t SOC_VERSION_LEN = 50U;

enum class ChipType : uint32_t {
    ASCEND_910A = 1U,
    ASCEND_910B = 5U,
    ASCEND_950 = 15U,
    CLOUD_V5 = 16U,
    ASCEND_350 = 19U,
    CLOUD_V6 = 22U,
};

ChipType FeatureCtrl::chipType_{};

void FeatureCtrl::Init(const int64_t hardwareVersion, const uint32_t deviceId)
{
    chipType_ = static_cast<ChipType>(AICPU_PLAT_GET_CHIP(static_cast<uint64_t>(hardwareVersion)));
    if ((chipType_ == ChipType::CLOUD_V5) || (chipType_ == ChipType::CLOUD_V6)) {
        aicpuFeatureUseMsqV2_ = true;
    }

    if ((chipType_ == ChipType::ASCEND_910A) || (chipType_ == ChipType::ASCEND_910B) ||
        (chipType_ == ChipType::ASCEND_950) || (chipType_ == ChipType::ASCEND_350)) {
        aicpuFeatureBindPidByHal_ = true;
    }

    InitMsqEnableStatus(deviceId);
    if ((chipType_ == ChipType::ASCEND_910B) && (&halGetSocVersion != nullptr)) {
        char_t socVersion[SOC_VERSION_LEN] = {};
        const auto drvRet = halGetSocVersion(deviceId, &socVersion[0U], SOC_VERSION_LEN);
        aicpusd_info("socVersion is %s", &socVersion[0U]);
        if ((drvRet == DRV_ERROR_NONE) &&
            (strncmp(&socVersion[0U], "Ascend910_93", strnlen("Ascend910_93", SOC_VERSION_LEN)) == 0)) {
            aicpuFeatureDoubleDieProduct_ = true;
            aicpusd_info("aicpuFeatureDoubleDieProduct_ is set to true.");
        }
    }

    if (chipType_ == ChipType::ASCEND_910B) {
        aicpuFeatureCheckEventSender_ = true;
    }
}

void FeatureCtrl::InitMsqEnableStatus(const uint32_t deviceId)
{
    int64_t cpuSchedMode = 0;
    aicpuSchedMode_ = SCHED_MODE_INTERRUPT;
    const drvError_t ret = halGetDeviceInfo(deviceId, MODULE_TYPE_AICPU, INFO_TYPE_WORK_MODE, &cpuSchedMode);
    if (ret == DRV_ERROR_NOT_SUPPORT) {
        aicpusd_info("The aicpu schedule mode is not supported, ret[%d], device id[%d]", ret, deviceId);
        return;
    } else if (ret != DRV_ERROR_NONE) {
        aicpusd_run_warn("Failed to get aicpu schedule mode, ret[%d], device id[%d]", ret, deviceId);
    }
    switch (cpuSchedMode) {
        case HAL_NORMAL_MODE:
            aicpuSchedMode_ = SCHED_MODE_INTERRUPT;
            break;
        case HAL_HIGH_PERFORMANCE_MODE:
            aicpuSchedMode_ = SCHED_MODE_MSGQ;
            break;
        default:
            aicpuSchedMode_ = SCHED_MODE_INTERRUPT;
            aicpusd_run_warn(
                "The aicpu schedule mode is not correct, will set to default mode, mode[%d]", cpuSchedMode);
    }
    const std::string modeStr = (aicpuSchedMode_ == SCHED_MODE_MSGQ) ? "message queue" : "interrupt";
    aicpusd_run_info("The aicpu schedule mode is %s", modeStr.c_str());
}

bool FeatureCtrl::IsAosCore() { return false; }

bool FeatureCtrl::ShouldAddtocGroup() { return aicpuFeatureAddToCGroup_; }

bool FeatureCtrl::ShouldSkipSupplyEvent() { return false; }

bool FeatureCtrl::IsBindPidByHal() { return aicpuFeatureBindPidByHal_; }

bool FeatureCtrl::IsHeterogeneousProduct() { return false; }

bool FeatureCtrl::IsNoNeedDumpOpDebugProduct() { return false; }

bool FeatureCtrl::IsDoubleDieProduct() { return aicpuFeatureDoubleDieProduct_; }

bool FeatureCtrl::BindCpuOnlyOneDevice() { return false; }

bool FeatureCtrl::IfCheckEventSender() { return aicpuFeatureCheckEventSender_; }

bool FeatureCtrl::IsUseMsqV2() { return aicpuFeatureUseMsqV2_; }

bool FeatureCtrl::SetCustomOpPrivilegeEnabled(const bool enable)
{
    const bool customOpPrivSwitchEnabled = enable && (chipType_ >= ChipType::ASCEND_950);
    customOpPrivSwitchEnabled_.store(customOpPrivSwitchEnabled, std::memory_order_relaxed);
    return customOpPrivSwitchEnabled;
}

bool FeatureCtrl::IsCustomOpPrivilegeEnabled() { return customOpPrivSwitchEnabled_.load(std::memory_order_relaxed); }

bool FeatureCtrl::ShouldInitDrvThread() { return aicpuFeatureInitDrvScheModule_; }

bool FeatureCtrl::ShouldLoadExtendKernelSo() { return aicpuFeatureLoadExtendKernelSo_; }

bool FeatureCtrl::ShouldSubmitTaskOneByOne() { return aicpuFeatureSubmitTaskOneByOne_; }

bool FeatureCtrl::ShouldMonitorWork() { return aicpuFeatureMonitorWork_; }

bool FeatureCtrl::ShouldSetModuleNullData() { return aicpuFeatureSetModelNullData_; }

} // namespace AicpuSchedule
