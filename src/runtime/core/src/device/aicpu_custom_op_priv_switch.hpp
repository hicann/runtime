/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <base.h>
#ifndef CCE_RUNTIME_AICPU_CUSTOM_OP_PRIV_SWITCH_HPP
#define CCE_RUNTIME_AICPU_CUSTOM_OP_PRIV_SWITCH_HPP

namespace cce {
namespace runtime {
class Device;

rtError_t TrySetCustomOpPrivSwitch(const Device* const dev);

} // namespace runtime
} // namespace cce

#endif // CCE_RUNTIME_AICPU_CUSTOM_OP_PRIV_SWITCH_HPP
