/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include <memory>
#include "runtime/rts/rts_stream.h"

#define private public
#include "stream_launch_manager.hpp"
#include "raw_device.hpp"
#include "runtime.hpp"
#include "stream.hpp"
#undef private

using cce::runtime::RawDevice;
using cce::runtime::Runtime;
using cce::runtime::Stream;
using cce::runtime::StreamLaunchManager;

namespace {
constexpr uint32_t TEST_DEVICE_ID = 3U;
int32_t g_synchronizeCount = 0;
rtError_t g_synchronizeResult = RT_ERROR_NONE;

class LaunchBlockingStream : public Stream {
public:
    explicit LaunchBlockingStream(RawDevice* device) : Stream(device, 0U) {}

    rtError_t Synchronize(bool = false, int32_t = -1, uint32_t = RT_DEVICE_SCHEDULE_AUTO) override
    {
        ++g_synchronizeCount;
        return g_synchronizeResult;
    }

    void DetachDevice() { device_ = nullptr; }
};
} // namespace

class LaunchBlockingTest : public testing::Test {
protected:
    void SetUp() override
    {
        g_synchronizeCount = 0;
        g_synchronizeResult = RT_ERROR_NONE;
        launchBlockingEnvEnabledBefore_ = Runtime::Instance()->launchBlockingEnvEnabled_;
        Runtime::Instance()->launchBlockingEnvEnabled_ = false;
        device_.properties_ = {};
        device_.featureSet_[static_cast<size_t>(cce::runtime::RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)] =
            true;
        stream_ = std::make_unique<LaunchBlockingStream>(&device_);
    }

    void TearDown() override
    {
        Runtime::Instance()->launchBlockingEnvEnabled_ = launchBlockingEnvEnabledBefore_;
        StreamLaunchManager::ReleaseLaunchManager(stream_.get());
        stream_->DetachDevice();
        stream_.reset();
    }

    void SetMode(const uint32_t mode)
    {
        StreamLaunchManager* launchManager = nullptr;
        ASSERT_EQ(StreamLaunchManager::GetOrCreateLaunchManager(stream_.get(), launchManager), RT_ERROR_NONE);
        ASSERT_NE(launchManager, nullptr);
        launchManager->SetMode(mode);
    }

    RawDevice device_{TEST_DEVICE_ID};
    std::unique_ptr<LaunchBlockingStream> stream_;
    bool launchBlockingEnvEnabledBefore_ = false;
};

TEST_F(LaunchBlockingTest, DisabledDoesNotSync)
{
    EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
    EXPECT_EQ(g_synchronizeCount, 0);
}

TEST_F(LaunchBlockingTest, StateIsCreatedOnlyWhenNeeded)
{
    EXPECT_EQ(stream_->launchManager_.Value(), nullptr);

    SetMode(RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING);
    StreamLaunchManager* const launchManager = stream_->launchManager_.Value();
    ASSERT_NE(launchManager, nullptr);
    EXPECT_EQ(launchManager->GetMode(), RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING);
}

TEST_F(LaunchBlockingTest, EnabledNonCaptureSyncsOnce)
{
    Runtime::Instance()->launchBlockingEnvEnabled_ = true;
    const bool shouldBlock = StreamLaunchManager::ShouldLaunchBlock(stream_.get());
    EXPECT_TRUE(shouldBlock);
    EXPECT_EQ(StreamLaunchManager::SynchronizeIfNeeded(stream_.get()), RT_ERROR_NONE);
    EXPECT_EQ(g_synchronizeCount, 1);
}

TEST_F(LaunchBlockingTest, EnabledGraphCaptureSkipsSync)
{
    Runtime::Instance()->launchBlockingEnvEnabled_ = true;
    stream_->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
    EXPECT_EQ(g_synchronizeCount, 0);
}

TEST_F(LaunchBlockingTest, EnabledBoundStreamSkipsSync)
{
    Runtime::Instance()->launchBlockingEnvEnabled_ = true;
    stream_->SetBindFlag(true);

    EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
    EXPECT_EQ(g_synchronizeCount, 0);
    stream_->SetBindFlag(false);
}

TEST_F(LaunchBlockingTest, SpecialPurposeStreamsSkipBlocking)
{
    Runtime::Instance()->launchBlockingEnvEnabled_ = true;
    SetMode(RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING);
    const uint32_t originalFlags = stream_->flags_;
    const uint32_t unsupportedFlags[] = {
        RT_STREAM_PERSISTENT, RT_STREAM_AICPU, RT_STREAM_FORBIDDEN_DEFAULT, RT_STREAM_CP_PROCESS_USE};

    for (const uint32_t flags : unsupportedFlags) {
        stream_->flags_ = flags;
        EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
    }
    stream_->flags_ = originalFlags;
    EXPECT_EQ(g_synchronizeCount, 0);
}

TEST_F(LaunchBlockingTest, RegularStreamFlagsSupportBlocking)
{
    Runtime::Instance()->launchBlockingEnvEnabled_ = true;
    const uint32_t originalFlags = stream_->flags_;
    const uint32_t supportedFlags[] = {RT_STREAM_FAST_LAUNCH, RT_STREAM_FAST_SYNC, RT_STREAM_HUGE};

    for (const uint32_t flags : supportedFlags) {
        stream_->flags_ = flags;
        EXPECT_TRUE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
    }
    stream_->flags_ = originalFlags;
}

TEST_F(LaunchBlockingTest, SyncErrorPropagates)
{
    Runtime::Instance()->launchBlockingEnvEnabled_ = true;
    g_synchronizeResult = cce::runtime::RT_ERROR_STREAM_ABORT;
    EXPECT_EQ(StreamLaunchManager::SynchronizeIfNeeded(stream_.get()), cce::runtime::RT_ERROR_STREAM_ABORT);
    EXPECT_EQ(g_synchronizeCount, 1);
}

TEST_F(LaunchBlockingTest, AsyncModeOverridesEnabledEnvironment)
{
    Runtime::Instance()->launchBlockingEnvEnabled_ = true;
    SetMode(RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING);
    EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
}

TEST_F(LaunchBlockingTest, SyncModeOverridesDisabledEnvironment)
{
    SetMode(RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING);
    EXPECT_TRUE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
}

TEST_F(LaunchBlockingTest, UnsupportedDeviceIgnoresSyncMode)
{
    device_.featureSet_[static_cast<size_t>(cce::runtime::RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)] = false;
    SetMode(RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING);
    EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
}

TEST_F(LaunchBlockingTest, NonBlockingSectionOverridesSyncMode)
{
    SetMode(RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING);
    EXPECT_EQ(StreamLaunchManager::NonBlockingLaunchBegin(stream_.get()), RT_ERROR_NONE);
    EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));

    EXPECT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(stream_.get()), RT_ERROR_NONE);
    EXPECT_EQ(g_synchronizeCount, 1);
    EXPECT_TRUE(StreamLaunchManager::ShouldLaunchBlock(stream_.get()));
}
