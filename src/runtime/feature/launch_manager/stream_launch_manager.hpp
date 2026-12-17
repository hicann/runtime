/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef CCE_RUNTIME_STREAM_LAUNCH_MANAGER_HPP
#define CCE_RUNTIME_STREAM_LAUNCH_MANAGER_HPP

#include <cstdint>
#include "base.hpp"
#include "osal.hpp"

namespace cce {
namespace runtime {

class Stream;

class StreamLaunchManager {
public:
    static rtError_t SetLaunchBlockingMode(Stream* const stm, const uint32_t mode);
    static rtError_t GetLaunchBlockingMode(const Stream* const stm, uint32_t* const mode);
    static rtError_t NonBlockingLaunchBegin(Stream* const stream);
    static rtError_t NonBlockingLaunchEnd(Stream* const stream);
    static rtError_t SynchronizeIfNeeded(Stream* const stream, const int32_t timeout = -1);
    static bool ShouldLaunchBlock(const Stream* const stm);

private:
    friend class Stream;
    StreamLaunchManager();

    void SetMode(uint32_t mode) { mode_.Set(mode); }
    uint32_t GetMode() const { return mode_.Value(); }
    void Begin() { nonBlockingActiveNum_.Add(1U); }
    void End() { nonBlockingActiveNum_.Sub(1U); }
    bool IsNonBlockingActive() const { return nonBlockingActiveNum_.Value() > 0U; }

    static rtError_t GetOrCreateLaunchManager(Stream* const stm, StreamLaunchManager*& launchManager);
    static void ReleaseLaunchManager(Stream* const stm);

    Atomic<uint32_t> mode_;
    Atomic<uint32_t> nonBlockingActiveNum_;
};

} // namespace runtime
} // namespace cce

#endif // CCE_RUNTIME_STREAM_LAUNCH_MANAGER_HPP
