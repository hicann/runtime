/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_SOC_INFO_H
#define CCE_RUNTIME_SOC_INFO_H
#include <cstdint>
#include "base.hpp"
#include "driver/ascend_hal.h"
#include "thread_local_container.hpp"

namespace cce {
namespace runtime {
std::string GetSocVersionStr(const int32_t isHeterogenous);
rtError_t GetChipTypeFromPlatform(const char_t* const socName, rtChipType_t& chipType);
rtError_t GetNpuArchByName(const char_t* const socName, int32_t* hardwareNpuArch);
} // namespace runtime
} // namespace cce
#endif
