/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef RT_UTEST_TASK_STATE_ERRMSG_FIXTURE_HPP
#define RT_UTEST_TASK_STATE_ERRMSG_FIXTURE_HPP

#include <array>
#include <memory>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "api_impl.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "context.hpp"
#include "raw_device.hpp"
#include "runtime_task_manager.h"
#include "rt_utest_errmsg_helper.hpp"

// These admission-only tests do not initialize a device or allocate an execution SQ.
// Minimal model/context wiring reuses the target's existing private-access UT setup.
class RtUtestTaskStateErrmsgFixture : public testing::Test {
protected:
    void SetUp() override
    {
        ownedModel_ = std::make_unique<cce::runtime::CaptureModel>();
        model_ = ownedModel_.get();
        model_->context_ = &context_;
        model_->SetCaptureModelStatus(cce::runtime::RtCaptureModelStatus::READY);
        model_->streams_.push_back(&stream_);
        stream_.SetModel(model_);
        task_.stream = &stream_;
        task_.type = cce::runtime::TS_TASK_TYPE_KERNEL_AICORE;
        task_.taskOwner = static_cast<uint8_t>(cce::runtime::TaskOwner::RT_TASK_USER);
        task_.isEnabled = 1U;
        task_.updateInfo = new cce::runtime::TaskUpdateInfo{};
        MOCKER(cce::runtime::CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    }

    void TearDown() override
    {
        model_->ClearGraphUpdateTask();
        model_->streams_.clear();
        cce::runtime::TaskUpdateInfoFree(&task_);
        stream_.SetModel(nullptr);
        ownedModel_.reset();
        stream_.device_ = nullptr;
        context_.device_ = nullptr;
        GlobalMockObject::verify();
    }

    cce::runtime::RawDevice device_{0U};
    cce::runtime::Context context_{&device_, false};
    cce::runtime::Stream stream_{&device_, 0U};
    std::unique_ptr<cce::runtime::CaptureModel> ownedModel_;
    cce::runtime::CaptureModel* model_{nullptr};
    cce::runtime::TaskInfo task_{};
    std::array<cce::runtime::TaskInfo*, 1> tasks_{&task_};
    cce::runtime::ApiImpl api_;
};
#endif
