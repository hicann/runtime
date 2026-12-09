/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "soma_driver.hpp"
#include "npu_driver.hpp"
#include "npu_driver_base.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {
namespace soma_driver {

rtError_t StreamMemPoolTrim(
    const uint32_t deviceId, const uint64_t poolId, uint64_t* size, const uint64_t poolUsedSize,
    const uint64_t poolFreeSize)
{
    COND_RETURN_WARN(
        static_cast<drvError_t (*)(soma_mem_pool_t, uint64_t*, uint64_t, uint64_t)>(&halMemPoolTrim) == nullptr,
        RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemPoolTrim does not exist");
    COND_RETURN_ERROR(size == nullptr, RT_ERROR_INVALID_VALUE, "StreamMemPoolTrim: size is null.");

    soma_mem_pool_t pool = {.poolId = poolId, .devId = deviceId};
    const drvError_t drvRet = halMemPoolTrim(pool, size, poolUsedSize, poolFreeSize);
    DRV_PROCESS_ERROR_RETURN(
        drvRet, "Call driver api halMemPoolTrim failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
    return RT_ERROR_NONE;
}

rtError_t StreamMemPoolTrimV2(const uint32_t deviceId, const uint64_t poolId, mem_pool_trim_arg_t* trimArg)
{
    COND_RETURN_WARN(
        static_cast<drvError_t (*)(soma_mem_pool_t, mem_pool_trim_arg_t*)>(&halMemPoolTrimV2) == nullptr,
        RT_ERROR_FEATURE_NOT_SUPPORT, "[drv api] halMemPoolTrimV2 does not exist");
    COND_RETURN_ERROR(trimArg == nullptr, RT_ERROR_INVALID_VALUE, "StreamMemPoolTrimV2: trimArg is null.");

    soma_mem_pool_t pool = {.poolId = poolId, .devId = deviceId};
    const drvError_t drvRet = halMemPoolTrimV2(pool, trimArg);
    DRV_PROCESS_ERROR_RETURN(
        drvRet, "Call driver api halMemPoolTrimV2 failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
    return RT_ERROR_NONE;
}

} // namespace soma_driver
} // namespace runtime
} // namespace cce
