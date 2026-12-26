/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "task_execute_time.h"

#include "stars_base.hpp"
#include "stars.hpp"
#include "runtime.hpp"
#include "error_message_manage.hpp"
#include "aicpu_timeout_manager.h"
namespace cce {
namespace runtime {
uint16_t TransKernelCreditCreditByChip(const uint16_t kernelCredit)
{
    rtChipType_t chipType = Runtime::Instance()->GetChipType();
    static bool isGet = false;
    static uint16_t creditStartValue = UINT16_MAX;

    if (!isGet) {
        DevProperties devProperty{};
        const rtError_t error = GET_DEV_PROPERTIES(chipType, devProperty);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, kernelCredit, "GetDevProperties failed, chip type=%d, error=%u.",
            static_cast<int32_t>(chipType), error);

        creditStartValue = devProperty.creditStartValue;
        isGet = true;
    }

    if (creditStartValue != UINT16_MAX) {
        /*
         * To prevent errors caused by kernelCredit = 0 in sqe, hardware calculates timeout by kernelCredit + 1.
         * If kernelCredit = 255, never timeout.
         */
        COND_PROC((kernelCredit == RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT), return RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT);
        return (kernelCredit == 0U) ? creditStartValue : (kernelCredit - 1U);
    }
    return kernelCredit;
}

void TransExeTimeoutCfgToKernelCredit(const uint64_t opExcTaskTimeout, uint16_t& kernelCredit)
{
    const float64_t kernelCreditScale = Runtime::Instance()->GetKernelCreditScaleUS();
    if ((opExcTaskTimeout != 0ULL) && (kernelCreditScale >= RT_STARS_TASK_KERNEL_CREDIT_SCALE_MIN)) {
        const float64_t trans = ceil(static_cast<float64_t>(opExcTaskTimeout) / kernelCreditScale);
        kernelCredit = (trans > static_cast<float64_t>(RT_STARS_MAX_KERNEL_CREDIT)) ? RT_STARS_MAX_KERNEL_CREDIT :
                                                                                      static_cast<uint16_t>(trans);
    } else {
        kernelCredit = RT_STARS_MAX_KERNEL_CREDIT;
    }
}

static void TransExeTimeoutCfgToKernelCreditNeverTimeout(const uint64_t opExcTaskTimeout, uint16_t& kernelCredit)
{
    const float64_t kernelCreditScale = Runtime::Instance()->GetKernelCreditScaleUS();
    if ((opExcTaskTimeout != 0ULL) && (kernelCreditScale >= RT_STARS_TASK_KERNEL_CREDIT_SCALE_MIN)) {
        const float64_t trans = ceil(static_cast<float64_t>(opExcTaskTimeout) / kernelCreditScale);
        kernelCredit = (trans > static_cast<float64_t>(RT_STARS_MAX_KERNEL_CREDIT)) ?
                           RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT :
                           static_cast<uint16_t>(trans);
    } else {
        kernelCredit = RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT;
    }

    if (kernelCredit < (RT_STARS_MAX_KERNEL_CREDIT - RT_STARS_TASK_KERNEL_CREDIT_SCALE_UINT8)) {
        kernelCredit += RT_STARS_TASK_KERNEL_CREDIT_SCALE_UINT8;
    }
}

uint16_t GetAicoreKernelCredit(const uint64_t customTimeoutUs)
{
    uint16_t kernelCredit = 0U;
    const RtTimeoutConfig& timeoutCfg = Runtime::Instance()->GetTimeoutConfig();
    if (customTimeoutUs == std::numeric_limits<uint64_t>::max()) {
        kernelCredit = RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT; // never timeout
    } else if (customTimeoutUs != 0ULL) {
        TransExeTimeoutCfgToKernelCredit(customTimeoutUs, kernelCredit);
    } else if (timeoutCfg.isCfgOpExcTaskTimeout) {
        if ((timeoutCfg.isOpTimeoutMs) && (timeoutCfg.opExcTaskTimeout == 0UL)) {
            kernelCredit = RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT; // never timeout
        } else {
            TransExeTimeoutCfgToKernelCredit(timeoutCfg.opExcTaskTimeout, kernelCredit);
        }
    } else {
        kernelCredit = Runtime::Instance()->GetStarsFftsDefaultKernelCredit();
    }

    return TransKernelCreditCreditByChip(kernelCredit);
}

uint16_t GetSdmaKernelCredit()
{
    uint16_t kernelCredit = RT_STARS_DEFAULT_KERNEL_CREDIT;
    const RtTimeoutConfig& timeoutCfg = Runtime::Instance()->GetTimeoutConfig();
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    const static bool timeoutFlag =
        IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_KERNEL_CREDIT_CALC_FROM_EXE_TIMEOUT);
    if (timeoutFlag && timeoutCfg.isCfgOpExcTaskTimeout) {
        TransExeTimeoutCfgToKernelCredit(timeoutCfg.opExcTaskTimeout, kernelCredit);
    } else if (timeoutCfg.isCfgOpExcTaskTimeout && timeoutCfg.isOpTimeoutMs) {
        TransExeTimeoutCfgToKernelCredit(timeoutCfg.opExcTaskTimeout, kernelCredit);
    } else {
        // no op
    }
    // MCXX series devices have a maximum timeout of 1s.
    // Do not directly modify the default kernel credit value for timeout configuration.
    return TransKernelCreditCreditByChip(kernelCredit);
}

static uint16_t GetAicpuKernelCreditInternal(
    const Device* const dev, const uint64_t timeout, const bool defaultNeverTimeout)
{
    uint16_t kernelCredit = AicpuTimeoutManager::GetAicpuDefaultKernelCredit(dev);
    const RtTimeoutConfig& timeoutCfg = Runtime::Instance()->GetTimeoutConfig();
    const bool hasTaskTimeout = timeout != 0U;
    const bool hasGlobalTimeout = timeoutCfg.isCfgOpExcTaskTimeout;
    if (!hasTaskTimeout && !hasGlobalTimeout && AicpuTimeoutManager::IsStarsMonitorAicpuTimeoutSupported(dev)) {
        return TransKernelCreditCreditByChip(kernelCredit);
    }

    uint64_t tmpTimeout = timeout;
    if (!hasTaskTimeout && hasGlobalTimeout) {
        tmpTimeout = timeoutCfg.opExcTaskTimeout;
    }

    if (defaultNeverTimeout &&
        (std::abs(Runtime::Instance()->GetCurChipProperties().KernelCreditScale - RT_MC_KERNEL_CREDIT_SCALE) <
         std::numeric_limits<float>::epsilon())) {
        TransExeTimeoutCfgToKernelCreditNeverTimeout(tmpTimeout, kernelCredit);
    } else {
        TransExeTimeoutCfgToKernelCredit(tmpTimeout, kernelCredit);
        if (kernelCredit < (RT_STARS_MAX_KERNEL_CREDIT - RT_STARS_TASK_KERNEL_CREDIT_SCALE_UINT8)) {
            kernelCredit += RT_STARS_TASK_KERNEL_CREDIT_SCALE_UINT8;
        }
    }

    RT_LOG(
        RT_LOG_DEBUG, "timeout=%" PRIu64 "us, isCfg=%u, cfgTime=%" PRIu64 "us, kernelCredit=%u.", timeout,
        timeoutCfg.isCfgOpExcTaskTimeout, timeoutCfg.opExcTaskTimeout, kernelCredit);

    return TransKernelCreditCreditByChip(kernelCredit);
}

uint16_t GetAicpuKernelCreditV200(const Device* const dev, const uint64_t timeout)
{
    return GetAicpuKernelCreditInternal(dev, timeout, true);
}

uint16_t GetAicpuKernelCredit(const Device* const dev, const uint64_t timeout)
{
    return GetAicpuKernelCreditInternal(dev, timeout, false);
}

uint16_t GetCCUCredit(uint16_t customTimeout)
{
    if (customTimeout == 0) {
        return RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT;
    }

    // convert s to us
    uint64_t sTimeout = 0U;
    sTimeout = static_cast<uint64_t>(customTimeout) * 1000 * 1000;
    const float64_t kernelCreditScale = Runtime::Instance()->GetKernelCreditScaleUS();
    const float64_t maxTimeoutThreshold = RT_STARS_MAX_KERNEL_CREDIT * kernelCreditScale;

    if (sTimeout > maxTimeoutThreshold) {
        return RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT;
    }

    uint16_t kernelCredit = 0U;
    TransExeTimeoutCfgToKernelCredit(sTimeout, kernelCredit);
    RT_LOG(
        RT_LOG_DEBUG, "custom timeout=%" PRIu64 "us, kernelCredit=%u, kernelCreditScale=%.4lf .", sTimeout,
        kernelCredit, kernelCreditScale);
    return TransKernelCreditCreditByChip(kernelCredit);
}

} // namespace runtime
} // namespace cce
