/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_FATBIN_ARCH_MAP_HPP__
#define __CCE_RUNTIME_FATBIN_ARCH_MAP_HPP__

#include <cstdint>

namespace cce {
namespace runtime {
struct FatbinArchMapping {
    int64_t npuArch;
    uint32_t binaryArch;
};

inline uint32_t GetFatbinArch(const int64_t npuArch)
{
    static constexpr FatbinArchMapping archMap[] = {
        {2002, 0x008A0000U}, {2201, 0x00940000U}, {3510, 0x009A0000U}, {9201, 0x00A60000U}, {9202, 0x00A60000U},
    };
    for (const FatbinArchMapping& mapping : archMap) {
        if (mapping.npuArch == npuArch) {
            return mapping.binaryArch;
        }
    }
    return 0U;
}
} // namespace runtime
} // namespace cce
#endif // __CCE_RUNTIME_FATBIN_ARCH_MAP_HPP__
