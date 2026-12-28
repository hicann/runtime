/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef CCE_RUNTIME_ATOMIC_CAPABILITIES_DAVID_HPP
#define CCE_RUNTIME_ATOMIC_CAPABILITIES_DAVID_HPP

#include <array>
#include <cstdint>
#include "device_properties.h"

namespace cce {
namespace runtime {
constexpr std::array<uint32_t, RT_ATOMIC_OPERATION_MAX_VAL> GetDavidAtomicCaps()
{
    constexpr uint32_t RT_ATOMIC_CAPS_TYPE1 =
        static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SIGNED) | static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_UNSIGNED) |
        static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR32) | static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR64);
    constexpr uint32_t RT_ATOMIC_CAPS_TYPE2 = static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_UNSIGNED) |
                                              static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR32) |
                                              static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR64);
    constexpr uint32_t RT_ATOMIC_CAPS_TYPE3 =
        static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR16) | static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR32);
    constexpr uint32_t RT_ATOMIC_CAPS_TYPE4 =
        static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SIGNED) | static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR8) |
        static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR16) | static_cast<uint32_t>(RT_ATOMIC_CAPABILITY_SCALAR32);

    std::array<uint32_t, RT_ATOMIC_OPERATION_MAX_VAL> caps{};
    caps[RT_ATOMIC_OPERATION_INTEGER_ADD] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_INTEGER_MIN] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_INTEGER_MAX] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_AND] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_OR] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_XOR] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_EXCHANGE] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_CAS] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_SIMD_SCALAR_ADD] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_SIMD_SCALAR_MIN] = RT_ATOMIC_CAPS_TYPE1;
    caps[RT_ATOMIC_OPERATION_SIMD_SCALAR_MAX] = RT_ATOMIC_CAPS_TYPE1;

    caps[RT_ATOMIC_OPERATION_INTEGER_INCREMENT] = RT_ATOMIC_CAPS_TYPE2;
    caps[RT_ATOMIC_OPERATION_INTEGER_DECREMENT] = RT_ATOMIC_CAPS_TYPE2;
    caps[RT_ATOMIC_OPERATION_SIMD_SCALAR_CAS] = RT_ATOMIC_CAPS_TYPE2;
    caps[RT_ATOMIC_OPERATION_SIMD_SCALAR_EXCH] = RT_ATOMIC_CAPS_TYPE2;

    caps[RT_ATOMIC_OPERATION_FLOAT_ADD] = RT_ATOMIC_CAPS_TYPE3;
    caps[RT_ATOMIC_OPERATION_FLOAT_MIN] = RT_ATOMIC_CAPS_TYPE3;
    caps[RT_ATOMIC_OPERATION_FLOAT_MAX] = RT_ATOMIC_CAPS_TYPE3;

    caps[RT_ATOMIC_OPERATION_DMA_ADD] = RT_ATOMIC_CAPS_TYPE4;
    caps[RT_ATOMIC_OPERATION_DMA_MIN] = RT_ATOMIC_CAPS_TYPE4;
    caps[RT_ATOMIC_OPERATION_DMA_MAX] = RT_ATOMIC_CAPS_TYPE4;

    return caps;
}

} // namespace runtime
} // namespace cce

#endif // CCE_RUNTIME_ATOMIC_CAPABILITIES_DAVID_HPP
