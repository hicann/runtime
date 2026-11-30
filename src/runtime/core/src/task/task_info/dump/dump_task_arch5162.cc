/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "runtime_dump_task.h"

namespace cce {
namespace runtime {

// DebugRegisterTask
rtError_t DebugRegisterTaskInit(
    TaskInfo* taskInfo, const uint32_t mdlId, const void* const address, const uint32_t curFlag)
{
    UNUSED(taskInfo);
    UNUSED(mdlId);
    UNUSED(address);
    UNUSED(curFlag);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

// DebugUnRegisterTask
rtError_t DebugUnRegisterTaskInit(TaskInfo* taskInfo, const uint32_t mdlId)
{
    UNUSED(taskInfo);
    UNUSED(mdlId);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

// DebugRegisterForStreamTask
rtError_t DebugRegisterForStreamTaskInit(
    TaskInfo* taskInfo, const uint32_t stmId, const void* const address, const uint32_t curFlag)
{
    UNUSED(taskInfo);
    UNUSED(stmId);
    UNUSED(address);
    UNUSED(curFlag);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

// DebugUnRegisterForStreamTask
rtError_t DebugUnRegisterForStreamTaskInit(TaskInfo* taskInfo, const uint32_t stmId)
{
    UNUSED(taskInfo);
    UNUSED(stmId);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

} // namespace runtime
} // namespace cce
