/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef CCE_RUNTIME_SOMA_DRIVER_HPP
#define CCE_RUNTIME_SOMA_DRIVER_HPP

#include <cstdint>
#include "runtime/mem.h"
#include "runtime/rt_inner_mem.h"
#include "driver/ascend_hal_base.h"
#include "driver/ascend_hal_error.h"

extern "C" {
drvError_t __attribute__((weak))
halMemPoolTrim(soma_mem_pool_t pool, uint64_t* size, uint64_t poolUsedSize, uint64_t poolFreeSize);
// Keep the new protocol weak as well so the runtime still loads when the driver does not export it.
drvError_t __attribute__((weak)) halMemPoolTrimV2(soma_mem_pool_t pool, mem_pool_trim_arg_t* trimArg);
};

namespace cce {
namespace runtime {

// The trim driver wrappers keep no state, so group them in a namespace instead of a class.
namespace soma_driver {
rtError_t StreamMemPoolTrim(
    const uint32_t deviceId, const uint64_t poolId, uint64_t* size, const uint64_t poolUsedSize,
    const uint64_t poolFreeSize);
rtError_t StreamMemPoolTrimV2(const uint32_t deviceId, const uint64_t poolId, mem_pool_trim_arg_t* trimArg);
} // namespace soma_driver

} // namespace runtime
} // namespace cce
#endif // CCE_RUNTIME_SOMA_DRIVER_HPP
