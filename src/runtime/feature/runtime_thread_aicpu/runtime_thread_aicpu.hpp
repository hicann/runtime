/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_THREAD_AICPU_HPP
#define CCE_RUNTIME_THREAD_AICPU_HPP

#include <cstdint>

#include "runtime/runtime/kernel.h"

namespace cce {
namespace runtime {

class Api;
class Kernel;
class Stream;

struct RuntimeThreadAicpuCallbackChannel {
    uint16_t callbackCqId;
    uint16_t callbackGroupId;
};

rtError_t SetRuntimeThreadAicpuExecuteTimeout(Api* const api, const uint64_t timeoutUs);

rtError_t LaunchRuntimeThreadAicpuKernel(
    Api* const api, const Kernel* const kernel, const uint32_t blockDim, const rtCpuKernelArgs_t* const argsInfo,
    Stream* const stream);

rtError_t LoadRuntimeThreadAicpuDumpInfo(
    Api* const api, const uint32_t deviceId, const uint32_t tsId, const void* const dumpInfo, const uint32_t length);

rtError_t StartRuntimeThreadAicpuWorker(
    Api* const api, const uint32_t deviceId, const uint32_t tsId, RuntimeThreadAicpuCallbackChannel& channel);

rtError_t StopRuntimeThreadAicpuWorker(const uint32_t deviceId, const uint32_t tsId);

} // namespace runtime
} // namespace cce

#endif
