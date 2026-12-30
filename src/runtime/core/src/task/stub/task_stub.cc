/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "base.hpp"
#include "memset_common.h"
#include "task_to_sqe.hpp"
#include "sq_exec_times_addr_task.h"

namespace cce {
namespace runtime {

rtError_t ConstructSqeByTaskInput(const rtTaskInput_t* const taskInput, uint32_t* taskLen)
{
    UNUSED(taskInput);
    UNUSED(taskLen);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t SendTaskToSetSqExecTimesAddr(Device* const dev)
{
    UNUSED(dev);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t SendTaskToUnsetSqExecTimesAddr(Device* const dev)
{
    UNUSED(dev);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CreateMemsetD32HostBuffer(
    const Device& device, const uint64_t count, const uint32_t fillVal, std::shared_ptr<void>& buffer)
{
    UNUSED(device);
    UNUSED(count);
    UNUSED(fillVal);
    UNUSED(buffer);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

} // namespace runtime
} // namespace cce
