/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef RUNTIME_UT_EXTERNAL_WAIT_CAPTURE_HANDLES_HPP
#define RUNTIME_UT_EXTERNAL_WAIT_CAPTURE_HANDLES_HPP

#include <cstddef>
#include "gtest/gtest.h"
#include "runtime/rt.h"

namespace rt_ut {
template <std::size_t EventCount>
struct ExternalWaitCaptureHandles {
    ExternalWaitCaptureHandles() = default;
    ExternalWaitCaptureHandles(const ExternalWaitCaptureHandles&) = delete;
    ExternalWaitCaptureHandles& operator=(const ExternalWaitCaptureHandles&) = delete;

    void Create()
    {
        ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
        for (auto& event : events) {
            ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
        }
    }

    rtError_t Begin()
    {
        const rtError_t error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
        capturing_ = error == RT_ERROR_NONE;
        return error;
    }

    rtError_t End()
    {
        capturing_ = false;
        return rtStreamEndCapture(stream, &model);
    }

    ~ExternalWaitCaptureHandles()
    {
        if (capturing_) {
            EXPECT_EQ(End(), RT_ERROR_NONE);
        }
        if (model != nullptr) {
            EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
        }
        for (auto event : events) {
            if (event != nullptr) {
                EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
            }
        }
        if (stream != nullptr) {
            EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
        }
    }

    rtStream_t stream = nullptr;
    rtModel_t model = nullptr;
    rtEvent_t events[EventCount] = {};

private:
    bool capturing_ = false;
};
} // namespace rt_ut

#endif // RUNTIME_UT_EXTERNAL_WAIT_CAPTURE_HANDLES_HPP
