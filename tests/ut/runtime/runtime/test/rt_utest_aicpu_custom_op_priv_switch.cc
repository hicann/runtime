/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <array>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#define private public
#include "runtime.hpp"
#undef private
#include "aicpu_c.hpp"
#include "aicpu_custom_op_priv_switch.hpp"
#include "aicpu_timeout_control.h"
#include "inner_thread_local.hpp"
#include "npu_driver.hpp"
#include "raw_device.hpp"
#include "stream.hpp"

using namespace cce::runtime;
using namespace mockcpp;

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

namespace {
constexpr const char* PRIV_SWITCH_ENV = "CANN_RT_ENABLE_CUSTOM_AICPU_KERNEL_SYSTEM_PRIVILEGE";
constexpr uint32_t DEVICE_ID = 3U;
constexpr uint32_t SAVED_TASK_ID = 123U;
constexpr uint32_t SAVED_STREAM_ID = 456U;
constexpr uint32_t LAUNCHED_TASK_ID = 789U;
constexpr uint32_t LAUNCHED_STREAM_ID = 987U;

// Override only the device dependencies used by the helper, without changing private state or SoC globals.
class PrivSwitchDevice : public RawDevice {
public:
    explicit PrivSwitchDevice(Driver* driver) : RawDevice(DEVICE_ID), driver(driver) {}
    Driver* Driver_() const override { return driver; }
    Stream* PrimaryStream_() const override { return primary; }
    bool IsSupportFeature(RtOptionalFeatureType feature) const override
    {
        return lazyStart && feature == RtOptionalFeatureType::RT_FEATURE_DEVICE_AICPUSD_LAZY_START;
    }
    Driver* driver;
    Stream* primary = nullptr;
    bool lazyStart = false;
};

struct PrivSwitchState {
    std::array<uint8_t, 4U> deviceArgs{};
    std::array<uint8_t, 4U> copiedArgs{};
    rtError_t queryResult = RT_ERROR_NONE;
    rtError_t h2dResult = RT_ERROR_NONE;
    rtError_t launchResult = RT_ERROR_NONE;
    rtError_t syncResult = RT_ERROR_NONE;
    bool supported = true;
    uint8_t kernelResult = 0U;
    uint32_t queryCount = 0U;
    uint32_t allocCount = 0U;
    uint32_t freeCount = 0U;
    uint32_t h2dCount = 0U;
    uint32_t launchCount = 0U;
    uint32_t syncCount = 0U;
    uint32_t d2hCount = 0U;
    Stream* expectedStream = nullptr;
};

PrivSwitchState* g_privSwitchState = nullptr;

rtError_t QueryPrivSwitchSupport(const Device* dev, const std::string& kernelName, bool& supported)
{
    EXPECT_EQ(dev->Id_(), DEVICE_ID);
    EXPECT_EQ(kernelName, "tsKernel:CustomOpPrivSwitch");
    ++g_privSwitchState->queryCount;
    supported = g_privSwitchState->supported;
    return g_privSwitchState->queryResult;
}

rtError_t AllocatePrivSwitchArgs(
    Driver*, void** address, uint64_t size, rtMemType_t type, uint32_t deviceId, DevMemBackupType backupType,
    const DevMemAllocConfig*)
{
    EXPECT_EQ(size, 4U);
    EXPECT_EQ(type, RT_MEMORY_DEFAULT);
    EXPECT_EQ(deviceId, DEVICE_ID);
    EXPECT_EQ(backupType, DevMemBackupType::SNAPSHOT_NO_BACKUP);
    ++g_privSwitchState->allocCount;
    *address = g_privSwitchState->deviceArgs.data();
    return RT_ERROR_NONE;
}

rtError_t FreePrivSwitchArgs(Driver*, void* address, uint32_t deviceId)
{
    EXPECT_EQ(address, g_privSwitchState->deviceArgs.data());
    EXPECT_EQ(deviceId, DEVICE_ID);
    ++g_privSwitchState->freeCount;
    return RT_ERROR_NONE;
}

rtError_t CopyPrivSwitchArgs(
    Driver*, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind, bool, uint32_t)
{
    EXPECT_EQ(size, 4U);
    EXPECT_EQ(destMax, size);
    if (size != g_privSwitchState->deviceArgs.size() || destMax < size || dst == nullptr || src == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    rtError_t result = RT_ERROR_NONE;
    if (kind == RT_MEMCPY_HOST_TO_DEVICE) {
        EXPECT_EQ(dst, g_privSwitchState->deviceArgs.data());
        ++g_privSwitchState->h2dCount;
        result = g_privSwitchState->h2dResult;
    } else {
        EXPECT_EQ(kind, RT_MEMCPY_DEVICE_TO_HOST);
        EXPECT_EQ(src, g_privSwitchState->deviceArgs.data());
        ++g_privSwitchState->d2hCount;
    }
    if (result == RT_ERROR_NONE) {
        std::memcpy(dst, src, static_cast<size_t>(size));
        if (kind == RT_MEMCPY_DEVICE_TO_HOST) {
            std::memcpy(g_privSwitchState->copiedArgs.data(), dst, static_cast<size_t>(size));
        }
    }
    return result;
}

rtError_t LaunchPrivSwitchKernel(
    const rtKernelLaunchNames_t* names, uint32_t coreDim, const rtArgsEx_t* args, Stream* stream, uint32_t flags,
    uint64_t)
{
    EXPECT_EQ(names->soName, nullptr);
    EXPECT_STREQ(names->kernelName, "CustomOpPrivSwitch");
    EXPECT_STREQ(names->opName, "CustomOpPrivSwitch");
    EXPECT_EQ(coreDim, 1U);
    EXPECT_EQ(flags, RT_KERNEL_DEFAULT);
    EXPECT_EQ(args->args, g_privSwitchState->deviceArgs.data());
    EXPECT_EQ(args->argsSize, 4U);
    EXPECT_EQ(args->isNoNeedH2DCopy, 1U);
    EXPECT_EQ(stream, g_privSwitchState->expectedStream);
    const std::array<uint8_t, 4U> expected{1U, UINT8_MAX, 0U, 0U};
    EXPECT_EQ(g_privSwitchState->deviceArgs, expected);
    ++g_privSwitchState->launchCount;
    InnerThreadLocalContainer::SetLastTaskId(LAUNCHED_TASK_ID);
    InnerThreadLocalContainer::SetLastStreamId(LAUNCHED_STREAM_ID);
    if (g_privSwitchState->launchResult == RT_ERROR_NONE) {
        g_privSwitchState->deviceArgs[1U] = g_privSwitchState->kernelResult;
    }
    return g_privSwitchState->launchResult;
}

rtError_t SynchronizePrivSwitchKernel(Stream* stream, bool waitSyncCq, int32_t timeout, uint32_t)
{
    EXPECT_EQ(stream, g_privSwitchState->expectedStream);
    EXPECT_FALSE(waitSyncCq);
    EXPECT_EQ(timeout, 1091 * 1000);
    ++g_privSwitchState->syncCount;
    return g_privSwitchState->syncResult;
}
} // namespace

class AicpuCustomOpPrivSwitchTest : public testing::Test {
protected:
    void SetUp() override
    {
        const char* const value = std::getenv(PRIV_SWITCH_ENV);
        hadEnvironment_ = value != nullptr;
        savedEnvironment_ = value == nullptr ? "" : value;
        ASSERT_EQ(setenv(PRIV_SWITCH_ENV, "1", 1), 0);
        savedSwitch_ = Runtime::Instance()->GetCustomOpPrivSwitch();
        Runtime::Instance()->InitCustomOpPrivSwitch();
        savedTaskId_ = InnerThreadLocalContainer::GetLastTaskId();
        savedStreamId_ = InnerThreadLocalContainer::GetLastStreamId();
        InnerThreadLocalContainer::SetLastTaskId(SAVED_TASK_ID);
        InnerThreadLocalContainer::SetLastStreamId(SAVED_STREAM_ID);
        g_privSwitchState = &state_;
        device_.primary = &primaryStream_;
        state_.expectedStream = &primaryStream_;
        MOCKER(AicpuTimeoutControl::CheckKernelSupported).stubs().will(invoke(QueryPrivSwitchSupport));
        MOCKER_CPP_VIRTUAL(driver_.get(), &Driver::DevMemAllocWithBackupFlag)
            .stubs()
            .will(invoke(AllocatePrivSwitchArgs));
        MOCKER_CPP_VIRTUAL(driver_.get(), &Driver::DevMemFree).stubs().will(invoke(FreePrivSwitchArgs));
        MOCKER_CPP_VIRTUAL(driver_.get(), &Driver::MemCopySync).stubs().will(invoke(CopyPrivSwitchArgs));
        MOCKER(StreamLaunchCpuKernel).stubs().will(invoke(LaunchPrivSwitchKernel));
        MOCKER_CPP_VIRTUAL(&primaryStream_, &Stream::Synchronize).stubs().will(invoke(SynchronizePrivSwitchKernel));
    }

    void TearDown() override
    {
        // The helper preserves the launch dependency's thread state, including on error paths.
        const uint32_t expectedTaskId = state_.launchCount == 0U ? SAVED_TASK_ID : LAUNCHED_TASK_ID;
        const uint32_t expectedStreamId = state_.launchCount == 0U ? SAVED_STREAM_ID : LAUNCHED_STREAM_ID;
        EXPECT_EQ(InnerThreadLocalContainer::GetLastTaskId(), expectedTaskId);
        EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), expectedStreamId);
        InnerThreadLocalContainer::SetLastTaskId(savedTaskId_);
        InnerThreadLocalContainer::SetLastStreamId(savedStreamId_);
        if (hadEnvironment_) {
            EXPECT_EQ(setenv(PRIV_SWITCH_ENV, savedEnvironment_.c_str(), 1), 0);
        } else {
            EXPECT_EQ(unsetenv(PRIV_SWITCH_ENV), 0);
        }
        Runtime::Instance()->customOpPrivSwitch_ = savedSwitch_;
        GlobalMockObject::verify();
        g_privSwitchState = nullptr;
    }

    PrivSwitchState state_;
    std::unique_ptr<Driver> driver_{NpuDriver::Instance_()};
    PrivSwitchDevice device_{driver_.get()};
    Stream primaryStream_{static_cast<Device*>(nullptr), 0U};
    uint8_t savedSwitch_ = 0U;
    bool hadEnvironment_ = false;
    std::string savedEnvironment_;
    uint32_t savedTaskId_ = 0U;
    uint32_t savedStreamId_ = 0U;
};

TEST_F(AicpuCustomOpPrivSwitchTest, LazyStartSkipsCapabilityQueryAndExecution)
{
    device_.lazyStart = true;
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_NONE);
    EXPECT_EQ(state_.queryCount, 0U);
    EXPECT_EQ(state_.allocCount, 0U);
}

TEST_F(AicpuCustomOpPrivSwitchTest, UnsupportedKernelSkipsExecution)
{
    state_.supported = false;
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_NONE);
    EXPECT_EQ(state_.queryCount, 1U);
    EXPECT_EQ(state_.allocCount, 0U);
}

TEST_F(AicpuCustomOpPrivSwitchTest, CapabilityQueryFailureReturnsError)
{
    state_.queryResult = RT_ERROR_DRV_ERR;
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(state_.queryCount, 1U);
    EXPECT_EQ(state_.allocCount, 0U);
    EXPECT_EQ(state_.launchCount, 0U);
}

TEST_F(AicpuCustomOpPrivSwitchTest, DisabledEnvironmentSkipsExecution)
{
    ASSERT_EQ(setenv(PRIV_SWITCH_ENV, "0", 1), 0);
    Runtime::Instance()->InitCustomOpPrivSwitch();
    ASSERT_EQ(setenv(PRIV_SWITCH_ENV, "1", 1), 0);
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_NONE);
    EXPECT_EQ(state_.queryCount, 0U);
    EXPECT_EQ(state_.allocCount, 0U);
}

TEST_F(AicpuCustomOpPrivSwitchTest, EnabledSwitchUsesProtocolAndReleasesBuffer)
{
    ASSERT_EQ(setenv(PRIV_SWITCH_ENV, "0", 1), 0);
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_NONE);
    EXPECT_EQ(state_.allocCount, 1U);
    EXPECT_EQ(state_.launchCount, 1U);
    EXPECT_EQ(state_.syncCount, 1U);
    EXPECT_EQ(state_.d2hCount, 1U);
    EXPECT_EQ(state_.freeCount, 1U);
    const std::array<uint8_t, 4U> expected{1U, 0U, 0U, 0U};
    EXPECT_EQ(state_.copiedArgs, expected);
}

TEST_F(AicpuCustomOpPrivSwitchTest, InputCopyFailureReleasesUnsubmittedBuffer)
{
    state_.h2dResult = RT_ERROR_DRV_ERR;
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(state_.launchCount, 0U);
    EXPECT_EQ(state_.freeCount, 1U);
}

TEST_F(AicpuCustomOpPrivSwitchTest, LaunchFailureReturnsErrorWithoutSynchronization)
{
    state_.launchResult = RT_ERROR_TASK_NEW;
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_TASK_NEW);
    EXPECT_EQ(state_.syncCount, 0U);
    EXPECT_EQ(state_.d2hCount, 0U);
    EXPECT_EQ(state_.freeCount, 1U);
}

TEST_F(AicpuCustomOpPrivSwitchTest, SynchronizationFailureIsPropagatedWithoutReadingResult)
{
    state_.syncResult = RT_ERROR_STREAM_SYNC_TIMEOUT;
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_EQ(state_.syncCount, 1U);
    EXPECT_EQ(state_.d2hCount, 0U);
    // This synchronous dependency stub cannot establish whether a timed-out device task has stopped.
    // Parameter lifetime after a real timeout remains a separate, known production issue.
}

TEST_F(AicpuCustomOpPrivSwitchTest, NonzeroKernelResultDoesNotFailInitialization)
{
    state_.kernelResult = 1U;
    EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_NONE);
    EXPECT_EQ(state_.copiedArgs[1U], 1U);
    EXPECT_EQ(state_.d2hCount, 1U);
    EXPECT_EQ(state_.freeCount, 1U);
}

TEST_F(AicpuCustomOpPrivSwitchTest, LogsKernelFailureDetailForEachReturnCode)
{
    const struct {
        uint8_t code;
        const char* detail;
    } cases[] = {
        {1U, ""},
        {2U, " because operator signature verification is still enabled"},
        {3U, " because the chip does not support privileged execution"},
        {UINT8_MAX, ""},
    };

    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    for (const auto& item : cases) {
        SCOPED_TRACE(std::to_string(item.code));
        ClearLastDlogRecordLine();
        state_.kernelResult = item.code;
        EXPECT_EQ(TrySetCustomOpPrivSwitch(&device_), RT_ERROR_NONE);
        const std::string expected = std::string("Privileged execution was not enabled for custom AICPU operators") +
                                     item.detail + ", deviceId=" + std::to_string(DEVICE_ID) +
                                     ", aicpuRetCode=" + std::to_string(item.code) + ".";
        EXPECT_TRUE(DlogRecordContains(expected)) << expected;
    }
    ClearLastDlogRecordLine();
}
