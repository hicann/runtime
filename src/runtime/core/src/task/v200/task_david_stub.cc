/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "task_info.hpp"
#include "stream.hpp"
#include "stars_david.hpp"
#include "david_sqe_adapter.hpp"

namespace cce {
namespace runtime {
uint8_t GetHeadUpdateFlag(const uint64_t allocTimes)
{
    UNUSED(allocTimes);
    return 1U;
}

void ConstructDavidAsyncUbDbSqe(TaskInfo* const taskInfo, rtDavidSqe_t* const command)
{
    UNUSED(taskInfo);
    UNUSED(command);
}

void ConstructDavidPlaceHolderSqe(TaskInfo* const taskInfo, void* const sqe, const TaskSqeInfo& sqeInfo)
{
    UNUSED(taskInfo);
    UNUSED(sqe);
    UNUSED(sqeInfo);
}

} // namespace runtime
} // namespace cce
