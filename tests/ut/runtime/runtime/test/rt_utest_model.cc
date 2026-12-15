/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include <array>
#include <unistd.h>
#include <memory>
#include <unordered_set>
#include "runtime/rt.h"
#include "runtime/rts/rts_stream.h"
#include "stream_launch_manager.hpp"
#define private public
#define protected public
#include "runtime.hpp"
#include "scheduler.hpp"
#include "event.hpp"
#include "raw_device.hpp"
#include "context.hpp"
#include "stream.hpp"
#include "model.hpp"
#include "capture_model.hpp"
#include "resource_id_allocator.hpp"
#include "profiler.hpp"
#include "profiler_struct.hpp"
#include "thread_local_container.hpp"
#include "profiling/prof_api.h"
#include "rt_unwrap.h"
#undef protected
#undef private
#include "model_c.hpp"
#include "rt_unwrap.h"
#include "model_maintaince_task.h"
#include "model_execute_task.h"
#include "data/elf.h"
#include "common/rt_utest_context_reset_helper.hpp"
#include "npu_driver.hpp"
#include "notify.hpp"
#include "task_david.hpp"
#include "model_to_aicpu_task.h"
#include "dev_info_manage.h"

using namespace testing;
using namespace cce::runtime;

namespace {
void FillFeatureSetFromArray(
    const std::array<bool, FEATURE_MAX_VALUE>& featureSet, std::unordered_set<RtOptionalFeatureType>& features)
{
    for (uint32_t index = 0U; index < FEATURE_MAX_VALUE; ++index) {
        if (featureSet[index]) {
            features.insert(static_cast<RtOptionalFeatureType>(index));
        }
    }
}

class LaunchBlockingChipFeatureGuard {
public:
    LaunchBlockingChipFeatureGuard() : globalChipType_(GlobalContainer::GetRtChipType())
    {
        (void)GET_CHIP_FEATURE_SET(CHIP_910_B_93, featureSet_);
        GlobalContainer::SetRtChipType(CHIP_910_B_93);

        std::unordered_set<RtOptionalFeatureType> features;
        FillFeatureSetFromArray(featureSet_, features);
        features.insert(RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING);
        (void)DevInfoManage::Instance().RegChipFeatureSet(CHIP_910_B_93, features);
    }

    ~LaunchBlockingChipFeatureGuard()
    {
        std::unordered_set<RtOptionalFeatureType> features;
        FillFeatureSetFromArray(featureSet_, features);
        (void)DevInfoManage::Instance().RegChipFeatureSet(CHIP_910_B_93, features);
        GlobalContainer::SetRtChipType(globalChipType_);
    }

private:
    rtChipType_t globalChipType_;
    std::array<bool, FEATURE_MAX_VALUE> featureSet_{};
};

uint32_t legacyModelSyncCalls = 0U;
thread_local timespec modelSyncTestTime{};

rtError_t RecordLegacyModelSync(Stream* stream, bool waitSyncCq, int32_t timeout, uint32_t mode)
{
    ++legacyModelSyncCalls;
    EXPECT_FALSE(waitSyncCq);
    EXPECT_EQ(timeout, 10);
    EXPECT_EQ(mode, stream->Context_()->GetDeviceFlags());
    return RT_ERROR_DRV_ERR;
}

rtError_t SubmitModelAfterSyncTimeout(Model*, Stream*)
{
    const timespec delay{0, 20000000};
    (void)nanosleep(&delay, nullptr);
    return RT_ERROR_NONE;
}

rtError_t ChangeModeAfterModelSubmit(Model*, Stream* const stream)
{
    stream->Context_()->SetDeviceFlags(RT_DEVICE_SCHEDULE_YIELD);
    return RT_ERROR_NONE;
}

void EnableLaunchBlockingFeature(Stream* const stream)
{
    RawDevice* const device = static_cast<RawDevice*>(stream->Device_());
    ASSERT_NE(device, nullptr);
    device->featureSet_[static_cast<size_t>(RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)] = true;
}
} // namespace

class ModelTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp() { rtSetDevice(0); }

    virtual void TearDown()
    {
        static_cast<Runtime*>(Runtime::Instance())->launchBlockingEnvEnabled_ = false;
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
    }

    void VerifyModelExecuteBlockingPolicy(const uint32_t mode, const bool envEnabled, const bool expectSync)
    {
        rtModel_t rtModel = nullptr;
        rtStream_t rtStream = nullptr;
        ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamCreate(&rtStream, 0), RT_ERROR_NONE);

        Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
        Stream* const stream = rt_ut::UnwrapOrNull<Stream>(rtStream);
        ASSERT_NE(model, nullptr);
        ASSERT_NE(stream, nullptr);
        EnableLaunchBlockingFeature(stream);
        ASSERT_EQ(StreamLaunchManager::SetLaunchBlockingMode(stream, mode), RT_ERROR_NONE);
        MOCKER_CPP_VIRTUAL(model, &Model::Execute)
            .expects(once())
            .with(eq(stream), eq(-1))
            .will(returnValue(RT_ERROR_NONE));
        if (expectSync) {
            MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize)
                .expects(once())
                .with(eq(false), eq(-1), eq(static_cast<uint32_t>(RT_DEVICE_SCHEDULE_AUTO)))
                .will(returnValue(RT_ERROR_NONE));
        } else {
            MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).expects(never());
        }

        static_cast<Runtime*>(Runtime::Instance())->launchBlockingEnvEnabled_ = envEnabled;
        EXPECT_EQ(rtModelExecute(rtModel, rtStream, 0), RT_ERROR_NONE);

        EXPECT_EQ(rtStreamDestroy(rtStream), RT_ERROR_NONE);
        EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
    }
};

TEST_F(ModelTest, AsyncExecuteIncompleteModelRejectsBeforeTaskSubmission)
{
    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    const ScopeGuard modelGuard([&]() { EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE); });
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ASSERT_NE(model, nullptr);
    Context* const context = model->Context_();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    Stream* const stream = context->DefaultStream_();
    ASSERT_NE(stream, nullptr);
    std::unique_ptr<Notify> endGraphNotify = std::make_unique<Notify>(device->Id_(), device->DevGetTsId());
    ASSERT_EQ(endGraphNotify->Setup(), RT_ERROR_NONE);
    model->SetEndGraphNotify(endGraphNotify.release());
    const DevProperties originalProperties = device->GetDevProperties();
    const ScopeGuard restoreState([&]() {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        device->RefreshDevProperties(originalProperties);
    });
    DevProperties properties = originalProperties;
    properties.isStars = true;
    device->RefreshDevProperties(properties);
    model->SetModelExecutorType(EXECUTOR_TS);
    model->SetModelLoadComplete(false);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_MODEL_EXE_DOT_NEED_LOAD_COMPLETE))
        .will(returnValue(true));
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(never());

    EXPECT_EQ(model->GetStreamToAsyncExecute(stream), RT_ERROR_MODEL_NOT_END);
    EXPECT_FALSE(model->IsModelLoadComplete());
}

TEST_F(ModelTest, PrintErrorInfoForModelToAicpuTaskCmdTypeName)
{
    Stream stream(static_cast<Device*>(nullptr), 1);
    TaskInfo task = {};
    task.stream = &stream;
    task.id = 2U;
    task.u.modelToAicpuTask.modelId = 3U;

    const auto verifyCmdType = [&stream, &task](const uint32_t type, const char* const name) {
        stream.errorMsg_.clear();
        task.u.modelToAicpuTask.cmdType = type;
        PrintErrorInfoForModelToAicpuTask(&task, 0U);

        ASSERT_FALSE(stream.errorMsg_.empty());
        const std::string expected = std::string("cmd_type=") + name + "(" + std::to_string(type) + ")";
        EXPECT_NE(stream.errorMsg_.back().second.find(expected), std::string::npos);
    };

    verifyCmdType(TS_AICPU_MODEL_LOAD, "TS_AICPU_MODEL_LOAD");
    verifyCmdType(TS_AICPU_MODEL_EXECUTE, "TS_AICPU_MODEL_EXECUTE");
    verifyCmdType(TS_AICPU_MODEL_DESTROY, "TS_AICPU_MODEL_DESTROY");
    verifyCmdType(TS_AICPU_MODEL_ABORT, "TS_AICPU_MODEL_ABORT");
    verifyCmdType(TS_AICPU_MODEL_RESERVED, "TS_AICPU_MODEL_RESERVED");
    verifyCmdType(MAX_UINT32_NUM, "UNKNOWN");
}

TEST_F(ModelTest, ModelExecuteUsesBlockingPathWhenLaunchBlockingEnabled)
{
    VerifyModelExecuteBlockingPolicy(RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV, true, true);
}

TEST_F(ModelTest, ModelExecuteKeepsAsyncPathWhenLaunchBlockingDisabled)
{
    VerifyModelExecuteBlockingPolicy(RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV, false, false);
}

TEST_F(ModelTest, ModelExecuteUsesAsyncPathForStreamAsyncMode)
{
    VerifyModelExecuteBlockingPolicy(RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING, true, false);
}

TEST_F(ModelTest, ModelExecuteUsesBlockingPathForStreamSyncMode)
{
    VerifyModelExecuteBlockingPolicy(RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING, false, true);
}

TEST_F(ModelTest, CaptureModelExecuteUsesConfiguredTimeoutForBlockingSynchronization)
{
    rtModel_t rtModel = nullptr;
    rtStream_t rtStream = nullptr;
    ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&rtStream, 0), RT_ERROR_NONE);

    Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(rtStream);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(stream, nullptr);
    model->modelType_ = RT_MODEL_CAPTURE_MODEL;
    EnableLaunchBlockingFeature(stream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(stream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(model, &Model::Execute)
        .expects(once())
        .with(eq(stream), eq(25))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize)
        .expects(once())
        .with(eq(false), eq(25), eq(static_cast<uint32_t>(RT_DEVICE_SCHEDULE_AUTO)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(rtModelExecuteSync(rtModel, rtStream, 0, 25), RT_ERROR_NONE);

    model->modelType_ = RT_MODEL_NORMAL;
    EXPECT_EQ(rtStreamDestroy(rtStream), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
}

TEST_F(ModelTest, ModelExecuteUsesAsyncPathInsideNonBlockingSection)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    rtModel_t rtModel = nullptr;
    rtStream_t rtStream = nullptr;
    ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&rtStream, 0), RT_ERROR_NONE);

    Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(rtStream);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(stream, nullptr);
    EnableLaunchBlockingFeature(stream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(stream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize)
        .expects(once())
        .with(eq(false), eq(-1), eq(static_cast<uint32_t>(RT_DEVICE_SCHEDULE_AUTO)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(model, &Model::Execute)
        .expects(once())
        .with(eq(stream), eq(-1))
        .will(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(rtNonBlockingLaunchBegin(rtStream, 0ULL), RT_ERROR_NONE);
    EXPECT_EQ(rtModelExecute(rtModel, rtStream, 0), RT_ERROR_NONE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(rtStream, 0ULL), RT_ERROR_NONE);

    EXPECT_EQ(rtStreamDestroy(rtStream), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
}

TEST_F(ModelTest, ModelExecuteWithNullStreamUsesDefaultStreamBlockingMode)
{
    rtModel_t rtModel = nullptr;
    ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);

    Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const defaultStream = context->DefaultStream_();
    ASSERT_NE(model, nullptr);
    ASSERT_NE(defaultStream, nullptr);
    EnableLaunchBlockingFeature(defaultStream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(defaultStream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING),
        RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(model, &Model::Execute)
        .expects(once())
        .with(eq(static_cast<Stream*>(nullptr)), eq(-1))
        .will(returnValue(RT_ERROR_NONE));
    model->SetExeStream(defaultStream);
    MOCKER_CPP_VIRTUAL(defaultStream, &Stream::Synchronize)
        .expects(once())
        .with(eq(false), eq(-1), eq(static_cast<uint32_t>(RT_DEVICE_SCHEDULE_AUTO)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(rtModelExecute(rtModel, nullptr, 0), RT_ERROR_NONE);

    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
}

TEST_F(ModelTest, ModelExecuteWithTemporaryAicpuStreamSkipsOuterBlocking)
{
    rtModel_t rtModel = nullptr;
    ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);

    Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const defaultStream = context->DefaultStream_();
    ASSERT_NE(model, nullptr);
    ASSERT_NE(defaultStream, nullptr);
    model->SetModelExecutorType(EXECUTOR_AICPU);
    uint32_t aicpuTaskInfo = 0U;
    model->aicpuTaskInfoPtr_ = &aicpuTaskInfo;
    EnableLaunchBlockingFeature(defaultStream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(defaultStream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING),
        RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(model, &Model::Execute)
        .expects(once())
        .with(eq(static_cast<Stream*>(nullptr)), eq(-1))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(defaultStream, &Stream::Synchronize).expects(never());

    EXPECT_EQ(rtModelExecute(rtModel, nullptr, 0), RT_ERROR_NONE);

    model->aicpuTaskInfoPtr_ = nullptr;
    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
}

TEST_F(ModelTest, TemporaryAicpuExecuteStreamsAreClearedAfterDestroy)
{
    rtModel_t rtModel = nullptr;
    ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
    ASSERT_NE(model, nullptr);
    model->SetModelExecutorType(EXECUTOR_AICPU);
    uint32_t aicpuTaskInfo = 0U;
    model->aicpuTaskInfoPtr_ = &aicpuTaskInfo;
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(model->Execute(nullptr, -1), RT_ERROR_NONE);
    EXPECT_EQ(model->GetExeStream(), nullptr);
    EXPECT_EQ(model->AiCpuModelSyncExecute(), RT_ERROR_NONE);
    EXPECT_EQ(model->GetExeStream(), nullptr);

    model->aicpuTaskInfoPtr_ = nullptr;
    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
}

TEST_F(ModelTest, ExecuteLeavesLaunchBlockingSynchronizationToApiImpl)
{
    rtModel_t rtModel = nullptr;
    rtStream_t rtStream = nullptr;
    ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&rtStream, 0), RT_ERROR_NONE);

    Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(rtStream);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(stream, nullptr);
    model->SetModelExecutorType(EXECUTOR_AICPU);
    EnableLaunchBlockingFeature(stream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(stream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).expects(never());

    EXPECT_EQ(model->Execute(stream, -1), RT_ERROR_NONE);

    EXPECT_EQ(rtStreamDestroy(rtStream), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
}

TEST_F(ModelTest, SynchronizeExecuteNonSeparatedModesKeepOriginalTimeoutAfterPreparation)
{
    rtModel_t modelHandle = nullptr;
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    Device* const device = stream->Device_();
    const bool previousRecycleThread = device->GetIsChipSupportRecycleThread();
    device->SetIsChipSupportRecycleThread(false);
    ASSERT_FALSE(stream->IsSeparateSendAndRecycle());
    model->SetModelExecutorType(EXECUTOR_AICPU);
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(exactly(3)).will(invoke(SubmitModelAfterSyncTimeout));
    legacyModelSyncCalls = 0U;
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).stubs().will(invoke(RecordLegacyModelSync));
    for (uint32_t mode : {RT_DEVICE_SCHEDULE_SPIN, RT_DEVICE_SCHEDULE_YIELD, RT_DEVICE_SCHEDULE_BLOCKING_SYNC}) {
        SCOPED_TRACE(testing::Message() << "mode=" << mode);
        stream->Context_()->SetDeviceFlags(mode);
        EXPECT_EQ(model->SynchronizeExecute(stream, 10), RT_ERROR_DRV_ERR);
        EXPECT_EQ(stream->Context_()->GetDeviceFlags(), mode);
    }
    EXPECT_EQ(legacyModelSyncCalls, 3U);
    stream->Context_()->SetDeviceFlags(RT_DEVICE_SCHEDULE_AUTO);
    device->SetIsChipSupportRecycleThread(previousRecycleThread);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
}

TEST_F(ModelTest, SynchronizeExecuteBoundSeparatedStreamKeepsOriginalTimeout)
{
    rtModel_t modelHandle = nullptr;
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    RawDevice* const device = static_cast<RawDevice*>(stream->Device_());
    Context* const context = stream->Context_();
    const bool previousRecycleThread = device->GetIsChipSupportRecycleThread();
    const bool previousIsStars = device->properties_.isStars;
    const uint32_t previousMode = context->GetDeviceFlags();
    device->SetIsChipSupportRecycleThread(true);
    device->properties_.isStars = true;
    context->SetDeviceFlags(RT_DEVICE_SCHEDULE_BLOCKING_SYNC);
    stream->SetBindFlag(true);
    ScopeGuard restoreState([=]() {
        stream->SetBindFlag(false);
        context->SetDeviceFlags(previousMode);
        device->SetIsChipSupportRecycleThread(previousRecycleThread);
        device->properties_.isStars = previousIsStars;
    });
    ASSERT_TRUE(stream->IsSeparateSendAndRecycle());
    model->SetModelExecutorType(EXECUTOR_AICPU);
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(once()).will(invoke(SubmitModelAfterSyncTimeout));
    legacyModelSyncCalls = 0U;
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).expects(once()).will(invoke(RecordLegacyModelSync));

    EXPECT_EQ(model->SynchronizeExecute(stream, 10), RT_ERROR_DRV_ERR);
    EXPECT_EQ(legacyModelSyncCalls, 1U);
    GlobalMockObject::verify();

    stream->SetBindFlag(false);
    context->SetDeviceFlags(previousMode);
    device->SetIsChipSupportRecycleThread(previousRecycleThread);
    device->properties_.isStars = previousIsStars;
    restoreState.ReleaseGuard();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
}

TEST_F(ModelTest, SynchronizeExecuteNonStarsKeepsOriginalTimeout)
{
    rtModel_t modelHandle = nullptr;
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    RawDevice* const device = static_cast<RawDevice*>(stream->Device_());
    Context* const context = stream->Context_();
    const bool previousRecycleThread = device->GetIsChipSupportRecycleThread();
    const bool previousIsStars = device->properties_.isStars;
    const uint32_t previousMode = context->GetDeviceFlags();
    device->SetIsChipSupportRecycleThread(true);
    device->properties_.isStars = false;
    context->SetDeviceFlags(RT_DEVICE_SCHEDULE_BLOCKING_SYNC);
    ScopeGuard restoreState([=]() {
        context->SetDeviceFlags(previousMode);
        device->SetIsChipSupportRecycleThread(previousRecycleThread);
        device->properties_.isStars = previousIsStars;
    });
    ASSERT_FALSE(stream->IsSeparateSendAndRecycle());
    model->SetModelExecutorType(EXECUTOR_AICPU);
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(once()).will(invoke(SubmitModelAfterSyncTimeout));
    legacyModelSyncCalls = 0U;
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).expects(once()).will(invoke(RecordLegacyModelSync));

    EXPECT_EQ(model->SynchronizeExecute(stream, 10), RT_ERROR_DRV_ERR);
    EXPECT_EQ(legacyModelSyncCalls, 1U);
    GlobalMockObject::verify();

    context->SetDeviceFlags(previousMode);
    device->SetIsChipSupportRecycleThread(previousRecycleThread);
    device->properties_.isStars = previousIsStars;
    restoreState.ReleaseGuard();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
}

TEST_F(ModelTest, SynchronizeExecuteSeparatedStreamKeepsModeSnapshot)
{
    rtModel_t modelHandle = nullptr;
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    RawDevice* const device = static_cast<RawDevice*>(stream->Device_());
    Context* const context = stream->Context_();
    const bool previousRecycleThread = device->GetIsChipSupportRecycleThread();
    const bool previousIsStars = device->properties_.isStars;
    const uint32_t previousMode = context->GetDeviceFlags();
    device->SetIsChipSupportRecycleThread(true);
    device->properties_.isStars = true;
    context->SetDeviceFlags(RT_DEVICE_SCHEDULE_BLOCKING_SYNC);
    ScopeGuard restoreState([=]() {
        context->SetDeviceFlags(previousMode);
        device->SetIsChipSupportRecycleThread(previousRecycleThread);
        device->properties_.isStars = previousIsStars;
    });
    EXPECT_TRUE(stream->IsSeparateSendAndRecycle());
    model->SetModelExecutorType(EXECUTOR_AICPU);
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(once()).will(invoke(ChangeModeAfterModelSubmit));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize)
        .expects(once())
        .with(eq(false), eq(-1), eq(static_cast<uint32_t>(RT_DEVICE_SCHEDULE_BLOCKING_SYNC)))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(model->SynchronizeExecute(stream, -1), RT_ERROR_DRV_ERR);
    EXPECT_EQ(context->GetDeviceFlags(), RT_DEVICE_SCHEDULE_YIELD);
    GlobalMockObject::verify();

    context->SetDeviceFlags(previousMode);
    device->SetIsChipSupportRecycleThread(previousRecycleThread);
    device->properties_.isStars = previousIsStars;
    restoreState.ReleaseGuard();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
}

TEST_F(ModelTest, SynchronizeExecutePreservesOriginalTimeoutAndModeSnapshot)
{
    rtModel_t modelHandle = nullptr;
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    RawDevice* const device = static_cast<RawDevice*>(stream->Device_());
    Context* const context = stream->Context_();
    const bool previousRecycleThread = device->GetIsChipSupportRecycleThread();
    const bool previousIsStars = device->properties_.isStars;
    const uint32_t previousMode = context->GetDeviceFlags();
    device->SetIsChipSupportRecycleThread(true);
    device->properties_.isStars = true;
    context->SetDeviceFlags(RT_DEVICE_SCHEDULE_BLOCKING_SYNC);
    ScopeGuard restoreState([=]() {
        context->SetDeviceFlags(previousMode);
        device->SetIsChipSupportRecycleThread(previousRecycleThread);
        device->properties_.isStars = previousIsStars;
        modelSyncTestTime = {};
    });
    EXPECT_TRUE(stream->IsSeparateSendAndRecycle());
    model->SetModelExecutorType(EXECUTOR_AICPU);
    modelSyncTestTime = {1, 0};
    MOCKER(clock_gettime).stubs().will(invoke(+[](clockid_t, timespec* current) -> int {
        *current = modelSyncTestTime;
        return 0;
    }));
    MOCKER_CPP(&Model::SubmitExecuteTask)
        .expects(exactly(2))
        .will(invoke(+[](Model* currentModel, Stream* current) -> rtError_t {
            modelSyncTestTime.tv_nsec += 7000000;
            return ChangeModeAfterModelSubmit(currentModel, current);
        }));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize)
        .expects(once())
        .with(eq(false), eq(100), eq(static_cast<uint32_t>(RT_DEVICE_SCHEDULE_BLOCKING_SYNC)))
        .will(returnValue(RT_ERROR_DRV_ERR));

    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize)
        .expects(once())
        .with(eq(false), eq(7), eq(static_cast<uint32_t>(RT_DEVICE_SCHEDULE_BLOCKING_SYNC)))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(model->SynchronizeExecute(stream, 100), RT_ERROR_DRV_ERR);
    EXPECT_EQ(context->GetDeviceFlags(), RT_DEVICE_SCHEDULE_YIELD);
    context->SetDeviceFlags(RT_DEVICE_SCHEDULE_BLOCKING_SYNC);
    EXPECT_EQ(model->SynchronizeExecute(stream, 7), RT_ERROR_DRV_ERR);
    EXPECT_EQ(context->GetDeviceFlags(), RT_DEVICE_SCHEDULE_YIELD);
    GlobalMockObject::verify();

    context->SetDeviceFlags(previousMode);
    device->SetIsChipSupportRecycleThread(previousRecycleThread);
    device->properties_.isStars = previousIsStars;
    modelSyncTestTime = {};
    restoreState.ReleaseGuard();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
}

TEST_F(ModelTest, CaptureModelExecuteWithoutBlockingDoesNotSynchronize)
{
    rtStream_t rtStream = nullptr;
    ASSERT_EQ(rtStreamCreate(&rtStream, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(rtStream);
    ASSERT_NE(stream, nullptr);
    CaptureModel model;
    model.context_ = stream->Context_();
    EnableLaunchBlockingFeature(stream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(stream, RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING), RT_ERROR_NONE);
    MOCKER_CPP(&CaptureModel::ExecuteCommon)
        .expects(once())
        .with(eq(stream), eq(25), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).expects(never());

    EXPECT_EQ(model.Execute(stream, 25), RT_ERROR_NONE);

    EXPECT_EQ(rtStreamDestroy(rtStream), RT_ERROR_NONE);
}

TEST_F(ModelTest, CaptureModelExecuteLeavesLaunchBlockingSynchronizationToApiImpl)
{
    rtStream_t rtStream = nullptr;
    ASSERT_EQ(rtStreamCreate(&rtStream, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(rtStream);
    ASSERT_NE(stream, nullptr);
    CaptureModel model;
    model.context_ = stream->Context_();
    EnableLaunchBlockingFeature(stream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(stream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    MOCKER_CPP(&CaptureModel::ExecuteCommon)
        .expects(once())
        .with(eq(stream), eq(25), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).expects(never());

    EXPECT_EQ(model.Execute(stream, 25), RT_ERROR_NONE);

    EXPECT_EQ(rtStreamDestroy(rtStream), RT_ERROR_NONE);
}

TEST_F(ModelTest, ModelExecuteWithForbiddenStreamDoesNotSynchronizeAgain)
{
    rtModel_t rtModel = nullptr;
    rtStream_t rtStream = nullptr;
    ASSERT_EQ(rtModelCreate(&rtModel, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreateWithFlags(&rtStream, 0, RT_STREAM_FORBIDDEN_DEFAULT), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(rtModel);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(rtStream);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(stream, nullptr);
    EnableLaunchBlockingFeature(stream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(stream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(model, &Model::Execute)
        .expects(once())
        .with(eq(stream), eq(-1))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).expects(never());

    EXPECT_EQ(rtModelExecute(rtModel, rtStream, 0), RT_ERROR_NONE);

    EXPECT_EQ(rtStreamDestroy(rtStream), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
}

TEST_F(ModelTest, CaptureModelExecuteWithNullStreamLeavesLaunchBlockingSynchronizationToApiImpl)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const defaultStream = context->DefaultStream_();
    ASSERT_NE(defaultStream, nullptr);
    CaptureModel model;
    model.context_ = context;
    EnableLaunchBlockingFeature(defaultStream);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(defaultStream, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING),
        RT_ERROR_NONE);
    MOCKER_CPP(&CaptureModel::ExecuteCommon)
        .expects(once())
        .with(eq(defaultStream), eq(25), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(defaultStream, &Stream::Synchronize).expects(never());

    EXPECT_EQ(model.Execute(nullptr, 25), RT_ERROR_NONE);
}

TEST_F(ModelTest, CaptureModelExecuteAsyncWithNullStreamUsesDefaultStream)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const defaultStream = context->DefaultStream_();
    ASSERT_NE(defaultStream, nullptr);
    CaptureModel model;
    model.context_ = context;
    MOCKER_CPP(&CaptureModel::ExecuteCommon)
        .expects(once())
        .with(eq(defaultStream), eq(-1), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(model.ExecuteAsync(nullptr), RT_ERROR_NONE);
}

TEST_F(ModelTest, CaptureModelFreeReturnsRuntimeManagedId)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    Context* const context = runtime->CurrentContext();
    ASSERT_NE(context, nullptr);

    std::unique_ptr<ResourceIdAllocator> allocator(CreateResourceIdAllocator());
    ASSERT_NE(allocator, nullptr);
    ASSERT_EQ(allocator->Init(4U, 4U), RT_ERROR_NONE);
    const int32_t modelId = allocator->AllocModelId();
    ASSERT_GE(modelId, 0);

    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_MODEL_CMO_BARRIER))
        .will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::GetResourceIdAllocator).stubs().will(returnValue(allocator.get()));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdFree).expects(never());

    {
        CaptureModel model;
        model.context_ = context;
        model.id_ = modelId;
        model.SetSoftwareSqEnable();
        model.SetIdAllocByRuntimeFlag(true);
    }
    EXPECT_EQ(allocator->AllocModelId(), modelId);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

TEST_F(ModelTest, ModelFreeReturnsDriverManagedId)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    Context* const context = runtime->CurrentContext();
    ASSERT_NE(context, nullptr);
    constexpr int32_t modelId = 1;

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdFree)
        .expects(once())
        .with(eq(modelId), eq(device->Id_()), eq(device->DevGetTsId()))
        .will(returnValue(RT_ERROR_NONE));

    Model model;
    model.context_ = context;
    model.id_ = modelId;
    model.ModelIdFree();

    EXPECT_EQ(model.id_, MODEL_ID_INVALID);
    model.context_ = nullptr;
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

TEST_F(ModelTest, CaptureModelFreeInvalidatesIdWithoutRuntimeAllocator)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    Context* const context = runtime->CurrentContext();
    ASSERT_NE(context, nullptr);

    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_MODEL_CMO_BARRIER))
        .will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::GetResourceIdAllocator)
        .stubs()
        .will(returnValue(static_cast<ResourceIdAllocator*>(nullptr)));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdFree).expects(never());

    {
        CaptureModel model;
        model.context_ = context;
        model.id_ = 1;
        model.SetSoftwareSqEnable();
        model.SetIdAllocByRuntimeFlag(true);
    }
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

namespace {
rtError_t ModelIdAllocByDriverStub(Driver* const drv, int32_t* const id, const uint32_t deviceId, const uint32_t tsId)
{
    (void)drv;
    (void)deviceId;
    (void)tsId;
    *id = 32;
    return RT_ERROR_NONE;
}
} // namespace

TEST_F(ModelTest, ModelIdAllocPropagatesDriverErrorWhenAllocByRuntime)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    Context* const context = runtime->CurrentContext();
    ASSERT_NE(context, nullptr);

    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .expects(once())
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(false));
    constexpr rtError_t drvError = RT_ERROR_DRV_ERR;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdAlloc).expects(once()).will(returnValue(drvError));

    Model model;
    model.context_ = context;
    EXPECT_EQ(model.ModelIdAlloc(), drvError);
    EXPECT_EQ(model.id_, MODEL_ID_INVALID);

    model.context_ = nullptr;
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

TEST_F(ModelTest, ModelIdAllocSucceedsWhenAllocByRuntime)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    Context* const context = runtime->CurrentContext();
    ASSERT_NE(context, nullptr);

    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .expects(once())
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdAlloc).expects(once()).will(invoke(ModelIdAllocByDriverStub));

    Model model;
    model.context_ = context;
    EXPECT_EQ(model.ModelIdAlloc(), RT_ERROR_NONE);
    EXPECT_EQ(model.id_, 32);

    model.context_ = nullptr;
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

TEST_F(ModelTest, TestModelSetupWithDevMemAllocFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_INPUT));
    error = rtModelCreate(&rtModel, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtModelDestroy(rtModel);
    EXPECT_NE(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestGetCmoIdWithMapMiss)
{
    Runtime* rtInstance = static_cast<Runtime*>(Runtime::Instance());
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);

    rtModel_t rtModel = nullptr;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = rtModelCreate(&rtModel, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    ASSERT_NE(model, nullptr);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_MODEL_CMO_BARRIER))
        .will(returnValue(true));

    uint16_t cmoId = 0U;
    error = model->GetCmoId(1U, cmoId);
    EXPECT_EQ(error, RT_ERROR_MODEL_EXIT_ID);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    rtInstance->DeviceRelease(device);
}

TEST_F(ModelTest, TestModelSetupWithMallocDevValueFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_INPUT));
    error = rtModelCreate(&rtModel, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtModelDestroy(rtModel);
    EXPECT_NE(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestModelSetupWithMallocDevStringEndGraphFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_INPUT));
    error = rtModelCreate(&rtModel, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtModelDestroy(rtModel);
    EXPECT_NE(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestModelSetupWithMallocDevStringAtiveEntryStreamFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::ModelIdAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_INPUT));
    error = rtModelCreate(&rtModel, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtModelDestroy(rtModel);
    EXPECT_NE(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestMallocDevStringFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_INPUT));

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    char* str = "demo";
    void* ptr = (void*)str;
    error = model->MallocDevString(str, &ptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestMallocDevStringWithMemSetFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemSetSync).stubs().will(returnValue(RT_ERROR_DRV_INPUT));

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    char* str = "demo";
    void* ptr = (void*)str;
    error = model->MallocDevString(str, &ptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestMallocDevStringWithMemSyncFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_DRV_INPUT));

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    char* str = "demo";
    void* ptr = (void*)str;
    error = model->MallocDevString(str, &ptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestMallocDevValueStringFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_INPUT));

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    char* str = "demo";
    void* ptr = (void*)str;
    error = model->MallocDevValue(ptr, 1, &ptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestMallocDevValueWithMemSetFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemSetSync).stubs().will(returnValue(RT_ERROR_DRV_INPUT));

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    char* str = "demo";
    void* ptr = (void*)str;
    error = model->MallocDevValue(ptr, 1, &ptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestMallocDevValueWithMemSyncFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_DRV_INPUT));

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    char* str = "demo";
    void* ptr = (void*)str;
    error = model->MallocDevValue(ptr, 1, &ptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestAicpuModelDestroyWithSubmitTaskFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    error = model->AicpuModelDestroy();
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestGetStreamToSyncExecute)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    rtStream_t rtStream;
    error = rtStreamCreate(&rtStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP(&Model::SynchronizeExecute).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    Stream* onlineStream = model->context_->onlineStream_;
    model->context_->onlineStream_ = nullptr;
    error = model->GetStreamToSyncExecute();
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    model->context_->onlineStream_ = onlineStream;
    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestExecuteSyncWithOnlineStream)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP(&Model::SynchronizeExecute).stubs().will(returnValue(RT_ERROR_NONE));
    error = model->ExecuteSync();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestExecuteSyncWithOnlineStreamFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP(&Model::SynchronizeExecute).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    error = model->ExecuteSync();
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestExecuteSyncWithDefaultStreamWhenNoOnlineStream)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP(&Model::SynchronizeExecute).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    Stream* savedOnlineStream = model->context_->onlineStream_;
    model->context_->onlineStream_ = nullptr;
    error = model->ExecuteSync();
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    model->context_->onlineStream_ = savedOnlineStream;
    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestMallocExecuteTask)
{
    rtError_t error;
    rtModel_t rtModel;
    rtStream_t rtStream;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtStreamCreate(&rtStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER(ModelExecuteTaskInit).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    error = model->SubmitExecuteTask(rt_ut::UnwrapOrNull<Stream>(rtStream));
    EXPECT_EQ(error, RT_ERROR_MODEL_EXECUTOR);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStreamDestroy(rtStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAllStreamInfoWithAllocFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_INPUT));

    rtAicpuModelInfo_t infoAicpuModel;
    error = model->PacketAllStreamInfo(&infoAicpuModel);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAllStreamInfoWithCopyFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));

    rtAicpuModelInfo_t infoAicpuModel;
    error = model->PacketAllStreamInfo(&infoAicpuModel);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAllStreamInfoWithFlushFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemFlushCache).stubs().will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));

    rtAicpuModelInfo_t infoAicpuModel;
    error = model->PacketAllStreamInfo(&infoAicpuModel);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAicpuModelInfoWithCopyFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemFlushCache).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));

    error = model->PacketAicpuModelInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAicpuModelInfoWithFlushFailed)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemFlushCache).stubs().will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));

    error = model->PacketAicpuModelInfo();
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAicpuModelInfoWithStreamNotNull)
{
    rtError_t error;
    rtModel_t rtModel;
    rtStream_t rtStream;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtStreamCreate(&rtStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);

    model->BindStream(rt_ut::UnwrapOrNull<Stream>(rtStream), 0);
    MOCKER_CPP(&Model::PacketAllStreamInfo).stubs().will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    error = model->PacketAicpuModelInfo();
    EXPECT_EQ(error, RT_ERROR_MEMORY_ALLOCATION);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStreamDestroy(rtStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAicpuModelInfoWithPackAicpuTaskError)
{
    rtError_t error;
    rtModel_t rtModel;
    rtStream_t rtStream;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtStreamCreate(&rtStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    rtCommand_t command = {};
    command.type = static_cast<uint16_t>(TS_TASK_TYPE_ACTIVE_AICPU_STREAM);
    model->SaveAicpuStreamTask(rt_ut::UnwrapOrNull<Stream>(rtStream), &command);
    MOCKER_CPP(&Model::PacketAicpuTaskInfo).stubs().will(returnValue(RT_ERROR_MEMORY_ALLOCATION));

    error = model->PacketAicpuModelInfo();
    EXPECT_EQ(error, RT_ERROR_MEMORY_ALLOCATION);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStreamDestroy(rtStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, TestPacketAicpuModelInfoWithQueueNotEmpty)
{
    rtError_t error;
    rtModel_t rtModel;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(rtModel);
    model->BindQueue(0, RT_MODEL_INPUT_QUEUE);

    error = model->PacketAicpuModelInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(rtModel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, model_create_fail)
{
    rtError_t error;
    rtModel_t model;

    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtModelCreate(&model, 0);
    EXPECT_NE(error, RT_ERROR_NONE);
}

rtError_t task_gen_callback(rtModel_t model, rtTaskInfo_t* taskInfo) { return RT_ERROR_NONE; }

namespace {
struct ModelDestroyCallbackReentrantArgs {
    Model* model{nullptr};
    bool unregisterCalled{false};
    bool registerCalled{false};
};

struct RuntimeExitingGuard {
    explicit RuntimeExitingGuard(Runtime* runtime) : rt(runtime), oldIsExiting(runtime->isExiting_)
    {
        rt->isExiting_ = true;
    }

    ~RuntimeExitingGuard() { rt->isExiting_ = oldIsExiting; }

    Runtime* rt{nullptr};
    bool oldIsExiting{false};
};

struct ModelDestroyCallbackExitArgs {
    bool called{false};
};

void SecondaryModelDestroyCallback(void* ptr) { (void)ptr; }

void MarkModelDestroyCallback(void* ptr)
{
    ModelDestroyCallbackExitArgs* const args = static_cast<ModelDestroyCallbackExitArgs*>(ptr);
    if (args != nullptr) {
        args->called = true;
    }
}

void ReentrantModelDestroyCallback(void* ptr)
{
    ModelDestroyCallbackReentrantArgs* const args = static_cast<ModelDestroyCallbackReentrantArgs*>(ptr);
    if (args == nullptr || args->model == nullptr) {
        return;
    }
    args->unregisterCalled =
        (args->model->ModelDestroyUnregisterCallback(ReentrantModelDestroyCallback) == RT_ERROR_NONE);
    args->registerCalled =
        (args->model->ModelDestroyRegisterCallback(SecondaryModelDestroyCallback, nullptr) == RT_ERROR_NONE);
}
} // namespace

TEST_F(ModelTest, ModelDestroyCallbackAllowsReentrantRegisterOps)
{
    Model model;
    ModelDestroyCallbackReentrantArgs args{&model, false, false};

    rtError_t error = model.ModelDestroyRegisterCallback(ReentrantModelDestroyCallback, &args);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model.ModelDestroyCallback();
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_TRUE(args.unregisterCalled);
    EXPECT_TRUE(args.registerCalled);

    error = model.ModelDestroyUnregisterCallback(SecondaryModelDestroyCallback);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, ModelDestroyCallbackSkippedWhenRuntimeExiting)
{
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    ASSERT_NE(rtInstance, nullptr);
    RuntimeExitingGuard guard(rtInstance);

    Model model;
    ModelDestroyCallbackExitArgs args;
    rtError_t error = model.ModelDestroyRegisterCallback(MarkModelDestroyCallback, &args);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model.ModelDestroyCallback();
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_FALSE(args.called);
}

TEST_F(ModelTest, ModelFinalizeHostStateOnExitClearsOnlyHostReferences)
{
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    ASSERT_NE(rtInstance, nullptr);
    RuntimeExitingGuard guard(rtInstance);

    Model model;
    model.streams_.push_back(nullptr);
    model.headStreams_.push_back(nullptr);
    model.argLoaderRecord_[1U] = nullptr;
    model.dmaAddrRecord_.push_back({});
    model.argActiveStreamRecord_.push_back(nullptr);
    model.mapAicpuTask_[3U] = {};
    model.jettyInfoList_.push_back({});

    model.FinalizeHostStateOnExit();

    EXPECT_EQ(model.context_, nullptr);
    EXPECT_EQ(model.notifier_, nullptr);
    EXPECT_EQ(model.labelAllocator_, nullptr);
    EXPECT_EQ(model.endGraphNotify_, nullptr);
    EXPECT_TRUE(model.streams_.empty());
    EXPECT_TRUE(model.headStreams_.empty());
    EXPECT_TRUE(model.argLoaderRecord_.empty());
    EXPECT_TRUE(model.dmaAddrRecord_.empty());
    EXPECT_TRUE(model.argActiveStreamRecord_.empty());
    EXPECT_TRUE(model.mapAicpuTask_.empty());
    EXPECT_TRUE(model.jettyInfoList_.empty());
    EXPECT_EQ(model.aicpuModelInfo_, nullptr);
    EXPECT_EQ(model.streamInfoPtr_, nullptr);
    EXPECT_EQ(model.aicpuTaskInfoPtr_, nullptr);
    EXPECT_EQ(model.queueInfoPtr_, nullptr);
}

TEST_F(ModelTest, CaptureModelFinalizeHostStateOnExitClearsCaptureContainers)
{
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    ASSERT_NE(rtInstance, nullptr);
    RuntimeExitingGuard guard(rtInstance);

    CaptureModel model;
    model.singleOperStmIdAndCaptureStmIdMap_[1].insert(2);
    model.singleOperEvents_.insert(nullptr);
    model.captureEvents_.insert(nullptr);
    model.addStreamMap_[nullptr].push_back(nullptr);
    Event syncEvent;
    model.streamSyncEvent_ = &syncEvent;
    model.taskGroupStmIds_.insert(7U);
    model.rdmaPiValueModifyTaskInfoMap_[8U] = {};
    model.isNeedUpdateEndGraph_ = true;
    model.trackDataReportFlag_ = true;

    model.FinalizeHostStateOnExit();

    EXPECT_TRUE(model.singleOperStmIdAndCaptureStmIdMap_.empty());
    EXPECT_TRUE(model.singleOperEvents_.empty());
    EXPECT_TRUE(model.captureEvents_.empty());
    EXPECT_TRUE(model.addStreamMap_.empty());
    EXPECT_EQ(model.streamSyncEvent_, nullptr);
    EXPECT_TRUE(model.taskGroupStmIds_.empty());
    EXPECT_TRUE(model.rdmaPiValueModifyTaskInfoMap_.empty());
    EXPECT_FALSE(model.isNeedUpdateEndGraph_);
    EXPECT_FALSE(model.trackDataReportFlag_);
}

#if 1

TEST_F(ModelTest, CacheTaskTrackReport)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;
    rtContext_t ctx;
    rtStream_t syncStream;
    rtEvent_t event;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* device = (RawDevice*)((Context*)ctx)->Device_();
    device->chipType_ = CHIP_CLOUD; // 1980

    Profiler* profilerPtr = Runtime::Instance()->Profiler_();
    profilerPtr->SetTrackProfEnable(false);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&syncStream, 0, RT_STREAM_FORBIDDEN_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* const syncStreamPtr = rt_ut::UnwrapOrNull<Stream>(syncStream);
    ASSERT_NE(syncStreamPtr, nullptr);
    MOCKER_CPP_VIRTUAL(syncStreamPtr, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventCreateWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEndGraph(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);

    // synchronize execute
    error = rtModelExecute(model, syncStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    profilerPtr->SetTrackProfEnable(true);

    rt_ut::UnwrapOrNull<Model>(model)->UnbindStream(stream_var, false);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(syncStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->chipType_ = CHIP_BEGIN;
    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_stream_aicpu_bind)
{
    rtError_t error;
    rtStream_t stream;
    rtStream_t exe_stream;
    rtModel_t model;

    error = rtStreamCreateWithFlags(&stream, 1, RT_STREAM_AICPU);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&exe_stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEndGraph(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model, exe_stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(exe_stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

rtError_t rtGetIsHeterogenousStub(int32_t* heterogenous)
{
    *heterogenous = 1;
    return RT_ERROR_NONE;
}

TEST_F(ModelTest, model_end_graph)
{
    MOCKER(&rtGetIsHeterogenous).stubs().will(invoke(rtGetIsHeterogenousStub));
    rtStream_t stream;
    rtStream_t exe_stream;
    rtModel_t model;
    std::string oldSocVersion = Runtime::Instance()->GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend310P1");
    rtError_t error = rtStreamCreateWithFlags(&stream, 1, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&exe_stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEndGraph(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model, exe_stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    error = rtStreamDestroy(exe_stream);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalContainer::SetSocVersion(oldSocVersion);
}
#if 0
TEST_F(ModelTest, model_stream_unbind_task_pool)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t  model;
    int32_t devId;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RefObject<Context*> *refObject = NULL;
    refObject = (RefObject<Context*> *)((Runtime *)Runtime::Instance())->PrimaryContextRetain(devId);
    Context *ctx = refObject->GetVal();

    error = rtStreamCreateWithFlags(&stream, 0, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);

    rt_ut::UnwrapOrNull<Model>(model)->SetNeedSubmitTask(true);

    //MOCKER_CPP_VIRTUAL( (*(((Context **)&ctx)))->Device_(), &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    Stream *stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    rt_ut::UnwrapOrNull<Model>(model)->UnbindStream(stream_var, false);

    error = rtStreamDestroy(stream);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    //error = rtModelUnbindStream(model, stream);

    ((Runtime *)Runtime::Instance())->PrimaryContextRelease(devId);
}
#endif

TEST_F(ModelTest, datadumploadinfo)
{
    rtError_t error;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtModel_t model;
    rtStream_t stream;
    rtDevBinary_t devBin;
    void* binHandle_;
    char function_;
    uint32_t binary_[32];
    void* args[] = {&error, NULL};
    devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
    devBin.version = 2;
    devBin.data = (void*)elf_o;
    devBin.length = elf_o_len;
    uint32_t datdumpinfo[32];

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryRegister(&devBin, &binHandle_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtBinaryRegisterToFastMemory(binHandle_);

    error = rtFunctionRegister(binHandle_, &function_, "foo", NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* laodstream = (Stream*)(((Context*)ctx)->DefaultStream_());
    laodstream->SetErrCode(1);
    error = rtDatadumpInfoLoad(datdumpinfo, sizeof(datdumpinfo));
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtDatadumpInfoLoad(datdumpinfo, sizeof(datdumpinfo));
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtArgsEx_t argsInfo = {};
    argsInfo.args = args;
    argsInfo.argsSize = sizeof(args);
    error = rtKernelLaunchWithFlag(&function_, 1, &argsInfo, NULL, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(binHandle_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, datadumploadinfo_2)
{
    rtError_t error;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtModel_t model;
    rtStream_t stream;
    rtDevBinary_t devBin;
    void* binHandle_;
    char function_;
    uint32_t binary_[32];
    void* args[] = {&error, NULL};
    devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
    devBin.version = 2;
    devBin.data = (void*)elf_o;
    devBin.length = elf_o_len;
    uint32_t datdumpinfo[32];

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryRegister(&devBin, &binHandle_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtBinaryRegisterToFastMemory(binHandle_);

    error = rtFunctionRegister(binHandle_, &function_, "foo", NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* laodstream = (Stream*)(((Context*)ctx)->DefaultStream_());
    laodstream->SetErrCode(1);
    error = rtDatadumpInfoLoad(datdumpinfo, sizeof(datdumpinfo));
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtDatadumpInfoLoad(datdumpinfo, sizeof(datdumpinfo));
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtArgsEx_t argsInfo = {};
    argsInfo.args = args;
    argsInfo.argsSize = sizeof(args);
    rtTaskCfgInfo_t taskCfgInfo = {};
    taskCfgInfo.qos = 1;
    taskCfgInfo.partId = 1;

    error = rtKernelLaunchWithFlagV2(&function_, 1, &argsInfo, NULL, stream, 0, &taskCfgInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(binHandle_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, IsActiveTaskExceed)
{
    rtError_t error;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtStream_t aicpuStream;
    rtStream_t activeStream;
    rtModel_t model;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&aicpuStream, 0, 0x8);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&activeStream, 0, 0x1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, aicpuStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, activeStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamActive(activeStream, aicpuStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(aicpuStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(activeStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_stream_unbind_stream_fail_01)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);

    rt_ut::UnwrapOrNull<Model>(model)->SetNeedSubmitTask(true);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);

    error = rtModelDestroy(model);

    error = rtStreamDestroy(stream);

    // error = rtModelUnbindStream(model, stream);

    error = rtCtxDestroy(ctx);
}

TEST_F(ModelTest, model_stream_unbind_stream_fail_02)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);

    rt_ut::UnwrapOrNull<Model>(model)->SetNeedSubmitTask(true);

    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);

    // Model model;
    rt_ut::UnwrapOrNull<Model>(model)->UnbindStream(nullptr, false);

    error = rtModelDestroy(model);
    error = rtStreamDestroy(stream);
    error = rtCtxDestroy(ctx);
}

TEST_F(ModelTest, model_stream_unbind_stream_fail_03)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();

    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    MOCKER_CPP_VIRTUAL(stream_var, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = rt_ut::UnwrapOrNull<Model>(model)->UnbindStream(stream_var, false);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    GlobalMockObject::verify();

    error = rtModelDestroy(model);
    error = rtStreamDestroy(stream);
    error = rtCtxDestroy(ctx);
}

#endif

TEST_F(ModelTest, model_stream_excute_task_fail)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0), RT_ERROR_NONE);
    const ScopeGuard contextGuard([&]() { EXPECT_EQ(rtCtxDestroy(ctx), RT_ERROR_NONE); });
    rtStream_t executeStream = nullptr;
    ASSERT_EQ(rtStreamCreate(&executeStream, 0), RT_ERROR_NONE);
    const ScopeGuard executeStreamGuard([&]() { EXPECT_EQ(rtStreamDestroy(executeStream), RT_ERROR_NONE); });
    rtStream_t modelStream = nullptr;
    ASSERT_EQ(rtStreamCreateWithFlags(&modelStream, 0, RT_STREAM_PERSISTENT), RT_ERROR_NONE);
    const ScopeGuard modelStreamGuard([&]() { EXPECT_EQ(rtStreamDestroy(modelStream), RT_ERROR_NONE); });
    rtModel_t model = nullptr;
    ASSERT_EQ(rtModelCreate(&model, 0), RT_ERROR_NONE);
    const ScopeGuard modelGuard([&]() { EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE); });
    ASSERT_EQ(rtModelBindStream(model, modelStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtModelLoadComplete(model), RT_ERROR_NONE);

    const ScopeGuard mockGuard([]() { GlobalMockObject::reset(); });
    MOCKER_CPP_VIRTUAL(static_cast<Context*>(ctx)->Device_(), &Device::SubmitTask)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(rtModelExecute(model, executeStream, 0), ACL_ERROR_RT_PARAM_INVALID);
    GlobalMockObject::verify();
}

TEST_F(ModelTest, save_aicpu_stream_task)
{
    rtError_t error;
    rtStream_t stream;
    rtCommand_t command;
    std::unique_ptr<Model> model = std::make_unique<Model>();

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);

    command.taskID = 1;

    command.type = TS_TASK_TYPE_ACTIVE_AICPU_STREAM;
    error = model->SaveAicpuStreamTask(stream_var, &command);
    EXPECT_EQ(error, RT_ERROR_NONE);

    command.type = TS_TASK_TYPE_KERNEL_AICPU;
    error = model->SaveAicpuStreamTask(stream_var, &command);
    EXPECT_EQ(error, RT_ERROR_NONE);

    command.type = TS_TASK_TYPE_MODEL_END_GRAPH;
    error = model->SaveAicpuStreamTask(stream_var, &command);
    EXPECT_EQ(error, RT_ERROR_NONE);

    command.type = TS_TASK_TYPE_KERNEL_AICORE;
    error = model->SaveAicpuStreamTask(stream_var, &command);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_abort)
{
    rtModel_t model;
    rtContext_t ctx;
    rtError_t error;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model_var = rt_ut::UnwrapOrNull<Model>(model);
    error = model_var->ModelAbort();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, bind_queue)
{
    rtModel_t model;
    rtError_t error;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* model_var = rt_ut::UnwrapOrNull<Model>(model);
    error = model_var->BindQueue(1, RT_MODEL_INPUT_QUEUE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, AicpuModelSetExtId)
{
    rtModel_t model;

    rtError_t error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Model* model_var = rt_ut::UnwrapOrNull<Model>(model);
    error = model_var->AicpuModelSetExtId(0U, 1U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_head_stream)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;
    uint32_t modelId;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* tmpMdl = rt_ut::UnwrapOrNull<Model>(model);
    uint16_t num = tmpMdl->IsModelHeadStream(rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(num, 1);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_stream_not_dc_not_support_reuse)
{
    rtError_t error;
    rtContext_t ctx;
    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Device* device = (Device*)((Context*)ctx)->Device_();
    rtModel_t model[2];
    rtStream_t stream;
    uint32_t modelId;
    for (uint16_t i = 0; i < 2; i++) {
        error = rtModelCreate(&model[i], 0);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    for (uint16_t i = 0; i < 2; i++) {
        error = rtModelBindStream(model[i], stream, 0);
    }
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_MODEL);

    error = rtModelUnbindStream(model[0], stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    for (uint16_t i = 0; i < 2; i++) {
        error = rtModelDestroy(model[i]);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_stream_get_head_stream)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;
    uint32_t modelId;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Model* tmpMdl = rt_ut::UnwrapOrNull<Model>(model);

    EXPECT_EQ(tmpMdl->IsModelHeadStream(rt_ut::UnwrapOrNull<Stream>(stream)), 1);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_stream_dup_bind)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;
    uint32_t modelId;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_MODEL);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_maintain_init_fail)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;
    uint32_t modelId;
    MOCKER(ModelMaintainceTaskInit).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtModelUnbindStream(model, stream); // bind fail
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_MODEL);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_aicpu_stream_reuse)
{
    rtError_t error;
    rtModel_t modelA;
    rtModel_t modelB;
    rtStream_t stream;
    error = rtModelCreate(&modelA, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&modelB, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_AICPU);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(modelA, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(modelB, stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_MODEL);

    error = rtModelUnbindStream(modelA, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(modelA);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(modelB);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, model_del_aicpu_stream_clears_model)
{
    rtModel_t model = nullptr;
    rtStream_t stream = nullptr;
    rtError_t error = rtModelCreate(&model, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_AICPU);
    ASSERT_EQ(error, RT_ERROR_NONE);

    Model* modelObj = rt_ut::UnwrapOrNull<Model>(model);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(modelObj, nullptr);
    ASSERT_NE(streamObj, nullptr);

    error = modelObj->AddStream(streamObj, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(streamObj->Model_(), modelObj);

    error = modelObj->DelStream(streamObj);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(streamObj->Model_(), nullptr);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, load_comple_81)
{
    rtError_t error = RT_ERROR_NONE;
    rtModel_t model;
    rtStream_t stream;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqTail).stubs().will(returnValue(1));
    bool temp = device->IsAddrFlatDev();
    device->SetDevType(true);
    error = rtModelLoadComplete(model);
    device->SetDevType(temp);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ModelTest, model_disable_sq)
{
    rtError_t error;
    rtModel_t model;
    rtContext_t ctx;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Model* model_var = rt_ut::UnwrapOrNull<Model>(model);
    error = model_var->DisableSq(stream_var);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

static void acl_reg_func(rtStream_t stream, void** binHandle)
{
    rtError_t error;
    rtDevBinary_t devBin;
    char function_;
    uint32_t binary_[32];
    void* args[] = {&error, NULL};
    devBin.magic = RT_DEV_BINARY_MAGIC_PLAIN_AICPU;
    devBin.version = 1;
    devBin.length = sizeof(binary_);
    devBin.data = binary_;
    error = rtDevBinaryRegister(&devBin, binHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFunctionRegister(*binHandle, &function_, "foo", NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

static void acl_unreg_func(void* binHandle)
{
    rtError_t error;
    error = rtDevBinaryUnRegister(binHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

/*
 * 1.模型绑定的首流为RT_STREAM_AICPU,此情形，不支持执行器为TS
 * 2.模型绑定的首流非RT_STREAM_AICPU时，才支持执行器为TS
 * uint8_t executorFlags:执行器标志
 * uint32_t exeStreamFlags:执行流标志,不支持AICPU流
 * uint32_t headStreamFlags:模型首流标志
 * bool exeStreamIsNull:执行流是否为空
 */
rtError_t utest_model_stream_setup_sub(Stream* stream)
{
    stream->streamId_ = 0;
    return RT_ERROR_NONE;
}

static void acl_sink_model_exe(
    uint8_t executorFlags, uint32_t exeStreamFlags, uint32_t headStreamFlags, bool exeStreamIsNull = false)
{
    MOCKER_CPP(&Stream::Setup).stubs().will(invoke(utest_model_stream_setup_sub));

    rtError_t error;
    rtStream_t streamTs;
    rtStream_t streamHead;
    rtStream_t streamExe;
    rtModel_t model;
    void* binHandle = NULL;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    if (!exeStreamIsNull) {
        error = rtStreamCreateWithFlags(&streamExe, 0, exeStreamFlags);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }

    error = rtStreamCreateWithFlags(&streamHead, 0, headStreamFlags);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&streamTs, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);
    if (executorFlags != EXECUTOR_NONE) {
        error = rtModelExecutorSet(model, executorFlags);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }
    error = rtModelBindStream(model, streamTs, RT_INVALID_FLAG);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindStream(model, streamHead, RT_HEAD_STREAM);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamActive(streamTs, streamHead);
    EXPECT_EQ(error, RT_ERROR_NONE);
    acl_reg_func(streamHead, &binHandle);

    error = rtEndGraphEx(model, streamTs, 2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExit(model, streamTs);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model, exeStreamIsNull ? NULL : streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelAbort(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, streamHead);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, streamTs);
    EXPECT_EQ(error, RT_ERROR_NONE);

    if (!exeStreamIsNull) {
        error = rtStreamDestroy(streamExe);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }
    error = rtStreamDestroy(streamHead);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamTs);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    acl_unreg_func(binHandle);
}

/*
 * 1.模型首流为AICPU
 * 2.执行器为EXECUTOR_NONE
 * 3.执行流为RT_STREAM_FORBIDDEN_DEFAULT
 */
TEST_F(ModelTest, model_handle_invalid_after_destroy)
{
    rtError_t error;
    rtModel_t model = nullptr;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* destroyedModel = nullptr;
    error = GetValidatedObject<Model>(model, destroyedModel);
    EXPECT_EQ(error, RT_ERROR_INVALID_HANDLE);
    EXPECT_EQ(destroyedModel, nullptr);
}

#if 0
TEST_F(ModelTest, acl_001_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_NONE;
    uint32_t exeStreamFlags = RT_STREAM_FORBIDDEN_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_AICPU;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}

/*
* 1.模型首流为AICPU
* 2.执行器为EXECUTOR_AICPU
* 3.执行流为RT_STREAM_FORBIDDEN_DEFAULT
*/
TEST_F(ModelTest, acl_002_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_AICPU;
    uint32_t exeStreamFlags = RT_STREAM_FORBIDDEN_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_AICPU;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}
/*
* 1.模型首流为AICPU
* 2.执行器为EXECUTOR_NONE
* 3.执行流为RT_STREAM_DEFAULT
*/
TEST_F(ModelTest, acl_003_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_NONE;
    uint32_t exeStreamFlags = RT_STREAM_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_AICPU;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}

/*
* 1.模型首流为AICPU
* 2.执行器为EXECUTOR_AICPU
* 3.执行流为RT_STREAM_DEFAULT
*/
TEST_F(ModelTest, acl_004_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_AICPU;
    uint32_t exeStreamFlags = RT_STREAM_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_AICPU;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}
/*
* 1.模型首流为AICPU
* 2.执行器为EXECUTOR_AICPU
* 3.执行流为NULL
*/
TEST_F(ModelTest, acl_005_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_AICPU;
    uint32_t exeStreamFlags = RT_STREAM_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_AICPU;
    bool exeStreamIsNull = true;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags, exeStreamIsNull);
}

/*
* 执行器为TS的情形，小海思都不支持，而DC是支持的，2020-01-04,小海思的单线程开关还没有适配，DC场景无法测试
* 1.模型首流为RT_STREAM_DEFAULT
* 2.执行器为EXECUTOR_NONE
* 3.执行流为RT_STREAM_FORBIDDEN_DEFAULT
*/
TEST_F(ModelTest, acl_006_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_NONE;
    uint32_t exeStreamFlags = RT_STREAM_FORBIDDEN_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_DEFAULT;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}

/*
* 执行器为TS的情形，小海思都不支持，而DC是支持的，2020-01-04,小海思的单线程开关还没有适配，DC场景无法测试
* 1.模型首流为RT_STREAM_DEFAULT
* 2.执行器为EXECUTOR_TS
* 3.执行流为RT_STREAM_FORBIDDEN_DEFAULT
*/
TEST_F(ModelTest, acl_007_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_TS;
    uint32_t exeStreamFlags = RT_STREAM_FORBIDDEN_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_DEFAULT;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}

/*
* 执行器为TS的情形，小海思都不支持，而DC是支持的，2020-01-04,UT场景可以覆盖到
* 1.模型首流为RT_STREAM_DEFAULT
* 2.执行器为EXECUTOR_NONE
* 3.执行流为RT_STREAM_DEFAULT
*/
TEST_F(ModelTest, acl_008_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_NONE;
    uint32_t exeStreamFlags = RT_STREAM_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_DEFAULT;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}

/*
* 执行器为TS的情形，小海思都不支持，而DC是支持的，2020-01-04,UT场景可以覆盖到
* 1.模型首流为RT_STREAM_DEFAULT
* 2.执行器为EXECUTOR_TS
* 3.执行流为RT_STREAM_DEFAULT
*/
TEST_F(ModelTest, acl_009_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_TS;
    uint32_t exeStreamFlags = RT_STREAM_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_DEFAULT;
    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}

/*
* 覆盖AICPU流上挂载AICPU算子和endGraph场景
* 没有调用LoadComplete和ModelExe,仅仅覆盖Model::SaveAicpuStreamTask函数
*/
TEST_F(ModelTest, acl_010_sink_model_coverage)
{
    MOCKER_CPP(&Stream::Setup)
        .stubs()
        .will(invoke(utest_model_stream_setup_sub));

    rtError_t error;
    rtStream_t streamTs;
    rtStream_t streamHead;
    rtStream_t streamExe;
    rtModel_t  model;
    void *binHandle = NULL;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&streamExe, 0, RT_STREAM_FORBIDDEN_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&streamHead, 0, RT_STREAM_AICPU);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&streamTs, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecutorSet(model, EXECUTOR_AICPU);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, streamTs, RT_INVALID_FLAG);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindStream(model, streamHead, RT_HEAD_STREAM);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamActive(streamTs, streamHead);
    EXPECT_EQ(error, RT_ERROR_NONE);
    acl_reg_func(streamHead, &binHandle);

    error = rtEndGraphEx(model, streamHead, 2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, streamHead);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, streamTs);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamHead);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamTs);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    acl_unreg_func(binHandle);
}

/*
* 1.模型首流为AICPU
* 2.执行器为EXECUTOR_AICPU
* 3.执行流为NULL
* 4.设置 IsSupportSingleThread 返回 true
*/
TEST_F(ModelTest, acl_011_sink_model_exe)
{
    uint8_t executorFlags = EXECUTOR_AICPU;
    uint32_t exeStreamFlags = RT_STREAM_DEFAULT;
    uint32_t headStreamFlags = RT_STREAM_AICPU;

//    MOCKER_CPP(&Config::IsSupportSingleThread).stubs().will(returnValue(true));

    acl_sink_model_exe(executorFlags, exeStreamFlags, headStreamFlags);
}

TEST_F(ModelTest, model_bind_queue)
{
    rtError_t error;
    rtModel_t model;
    rtModelCreate(&model, 0);
    error = rtModelBindQueue(model, 0, RT_MODEL_INPUT_QUEUE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindQueue(model, 1, RT_MODEL_OUTPUT_QUEUE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindQueue(NULL, 2, RT_MODEL_OUTPUT_QUEUE);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ModelTest, get_model_id)
{
    rtError_t error;
    rtModel_t model;
    uint32_t modelId;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelGetId(model, &modelId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelGetId(model, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtModelGetId(NULL, &modelId);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

#if 0
TEST_F(ModelTest, cancel_surport_single_thread)
{
    rtError_t error;
    rtModel_t model;
    uint32_t  modelId;
    rtStream_t exeStream;
    int32_t  devId;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RefObject<Context*> *refObject = NULL;
    refObject = (RefObject<Context*> *)((Runtime *)Runtime::Instance())->PrimaryContextRetain(devId);
    Context *ctx = refObject->GetVal();

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&exeStream, 0, RT_STREAM_FORBIDDEN_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((RawDevice*)(((Context*)ctx)->device_))->chipType_ =
        static_cast<rtChipType_t>(PLAT_GET_CHIP(static_cast<uint64_t>(0x300)));
    error = rtModelExecute(model, exeStream, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtModelExecute(model, NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(exeStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime *)Runtime::Instance())->PrimaryContextRelease(0);
}
#endif
#endif
TEST_F(ModelTest, model_destroy_when_capturing)
{
    rtError_t error;
    Model* model = nullptr;
    Context* ctx = (Context*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(0)->GetVal();
    ASSERT_NE(ctx, nullptr);
    Device* const device = ctx->Device_();
    ASSERT_NE(device, nullptr);
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).defaults().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature).defaults().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_DEVICE_TSCH_PACAGE_COMPATABLE))
        .will(returnValue(false));

    error = ctx->ModelCreate(&model, RT_MODEL_CAPTURE_MODEL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(model);
    EXPECT_NE(captureModel, nullptr);
    EXPECT_NE(captureModel->GetExecutedTimesSvm(), nullptr);

    captureModel->SetCaptureModelStatus(RtCaptureModelStatus::CAPTURE_ACTIVE);

    error = ctx->ModelDestroy(captureModel);
    EXPECT_EQ(error, RT_ERROR_MODEL_CAPTURED);

    captureModel->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    error = ctx->ModelDestroy(captureModel);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->PrimaryContextRelease(0);
}

TEST_F(ModelTest, TestBuildSqCqForAutoSplit_EmptyStreamList)
{
    rtError_t error;
    Model* model = nullptr;
    Context* ctx = (Context*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(0)->GetVal();

    error = ctx->ModelCreate(&model, RT_MODEL_NORMAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model->BuildSqCqForAutoSplit();
    EXPECT_EQ(error, RT_ERROR_MODEL_STREAM);

    error = ctx->ModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->PrimaryContextRelease(0);
}

TEST_F(ModelTest, TestBuildSqCqForAutoSplit_OnlyAicpuStreams)
{
    rtError_t error;
    Model* model = nullptr;
    Stream* stream = nullptr;
    Context* ctx = (Context*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(0)->GetVal();

    error = ctx->ModelCreate(&model, RT_MODEL_NORMAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamCreate(0, RT_STREAM_AICPU, &stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model->AddStream(stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model->BuildSqCqForAutoSplit();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->ModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->PrimaryContextRelease(0);
}

TEST_F(ModelTest, TestBuildSqCqForAutoSplit_ModelCompleteStream)
{
    rtError_t error;
    Model* model = nullptr;
    Stream* stream = nullptr;
    Stream* stream2 = nullptr;
    Context* ctx = (Context*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(0)->GetVal();

    error = ctx->ModelCreate(&model, RT_MODEL_NORMAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamCreate(0, 0, &stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamCreate(0, 0, &stream2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stream->isModelComplete = true;
    stream2->isModelComplete = true;

    error = model->AddStream(stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model->AddStream(stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model->BuildSqCqForAutoSplit();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->ModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamDestroy(stream2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->PrimaryContextRelease(0);
}

TEST_F(ModelTest, TestBuildSqCqForAutoSplit_TsBindStream)
{
    rtError_t error;
    Model* model = nullptr;
    Stream* stream = nullptr;
    Stream* stream2 = nullptr;
    Context* ctx = (Context*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(0)->GetVal();
    Device* dev = ctx->Device_();

    SqAddrMemoryOrder* sqAddrMgr = reinterpret_cast<SqAddrMemoryOrder*>(0x1000);
    MOCKER_CPP_VIRTUAL(dev, &Device::GetSqAddrMemoryManage).stubs().will(returnValue(sqAddrMgr));
    MOCKER_CPP(&SqAddrMemoryOrder::AllocSqAddr).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)dev->Driver_(), &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)dev->Driver_(), &NpuDriver::StreamTaskFill).stubs().will(returnValue(0));
    MOCKER_CPP(&Model::EnterBindStream).stubs().will(returnValue(RT_ERROR_NONE));

    error = ctx->ModelCreate(&model, RT_MODEL_NORMAL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    model->SetAutoSplitSq(true);

    error = ctx->StreamCreate(0, 0, &stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream->sqId_ = 1;
    stream->SetSqDepth(1024);
    stream->SetSqBaseAddr(0x1000);

    error = ctx->StreamCreate(0, 0, &stream2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream2->sqId_ = 2;
    stream2->SetSqDepth(1024);
    stream2->SetSqBaseAddr(0x2000);
    stream2->SetIsTsBind(true);

    error = model->AddStream(stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model->AddStream(stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = model->BuildSqCqForAutoSplit();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->ModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->StreamDestroy(stream2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->PrimaryContextRelease(0);
}

TEST_F(ModelTest, mdl_abort_aicpu_success)
{
    RawDevice* dev = new RawDevice(0);
    NpuDriver* drv = new NpuDriver();
    dev->driver_ = drv;
    dev->Init();
    Context* ctx = new Context(dev, false);
    ctx->Init();
    Stream* defStm = new Stream(dev, 0);
    ctx->SetDefaultStream(defStm);
    Stream* newStm = new Stream(dev, 1);
    Model* model = new Model();
    model->context_ = ctx;
    model->SetModelExecutorType(EXECUTOR_AICPU);
    TaskInfo task = {};
    task.stream = newStm;
    TaskInfo* tmpTask = &task;

    MOCKER_CPP_VIRTUAL(ctx, &Context::StreamCreate)
        .stubs()
        .with(
            mockcpp::any(), mockcpp::any(), outBoundP(&newStm), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(ctx, &Context::StreamDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER(SaveTaskCommonInfo).stubs();
    MOCKER(ModelToAicpuTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(newStm, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = MdlAbort(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete model;
    delete ctx;
    delete defStm;
    delete newStm;
    delete dev;
    delete drv;
}

class ModelExecTimesSvmTest : public ModelTest {
protected:
    void SetUp() override
    {
        ModelTest::SetUp();
        ctx_ = Runtime::Instance()->CurrentContext();
        ASSERT_NE(ctx_, nullptr);
        dev_ = ctx_->Device_();
        MOCKER_CPP_VIRTUAL(dev_, &Device::CheckFeatureSupport).stubs().will(returnValue(false));
        ASSERT_EQ(ctx_->ModelCreate(&model_, RT_MODEL_NORMAL), RT_ERROR_NONE);
        ASSERT_NE(model_, nullptr);
        ASSERT_NE(model_->GetExecutedTimesSvm(), nullptr);
    }

    void TearDown() override
    {
        if (model_ != nullptr) {
            EXPECT_EQ(ctx_->ModelDestroy(model_), RT_ERROR_NONE);
        }
        ModelTest::TearDown();
    }

    Context* ctx_ = nullptr;
    Device* dev_ = nullptr;
    Model* model_ = nullptr;
};

TEST_F(ModelExecTimesSvmTest, AllocInitializesCounterAndRepeatedAllocKeepsAddress)
{
    model_->FreeExecutedTimesSvm();
    ASSERT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync)
        .expects(once())
        .with(mockcpp::any(), eq(sizeof(uint64_t)), eq(0xFFU), eq(sizeof(uint64_t)))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(model_->AllocExecutedTimesSvm(), RT_ERROR_NONE);
    uint64_t* const address = model_->GetExecutedTimesSvm();
    ASSERT_NE(address, nullptr);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag).expects(never());
    EXPECT_EQ(model_->AllocExecutedTimesSvm(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetExecutedTimesSvm(), address);
    GlobalMockObject::verify();
}

TEST_F(ModelExecTimesSvmTest, AllocFailureDoesNotInitializeCounter)
{
    model_->FreeExecutedTimesSvm();
    ASSERT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .expects(once())
        .will(returnValue(RT_ERROR_DRV_MEMORY));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync).expects(never());
    EXPECT_EQ(model_->AllocExecutedTimesSvm(), RT_ERROR_DRV_MEMORY);
    EXPECT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    GlobalMockObject::verify();
}

TEST_F(ModelExecTimesSvmTest, InitializeFailureFreesCounterAndAllowsRetry)
{
    model_->FreeExecutedTimesSvm();
    ASSERT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    uint64_t counter = 0ULL;
    void* allocatedAddress = &counter;
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .expects(once())
        .with(
            outBoundP(&allocatedAddress), eq(sizeof(counter)), mockcpp::any(), eq(dev_->Id_()),
            eq(DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync)
        .expects(once())
        .with(mockcpp::any(), eq(sizeof(uint64_t)), eq(0xFFU), eq(sizeof(uint64_t)))
        .will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemFree)
        .expects(once())
        .with(eq(static_cast<void*>(&counter)), eq(dev_->Id_()))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(model_->AllocExecutedTimesSvm(), RT_ERROR_DRV_ERR);
    EXPECT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    GlobalMockObject::verify();
    EXPECT_EQ(model_->AllocExecutedTimesSvm(), RT_ERROR_NONE);
    EXPECT_NE(model_->GetExecutedTimesSvm(), nullptr);
}

TEST_F(ModelExecTimesSvmTest, FreeReleasesCounterOnceWithoutCopyingItToHost)
{
    ASSERT_EQ(model_->AllocExecutedTimesSvm(), RT_ERROR_NONE);
    uint64_t* const address = model_->GetExecutedTimesSvm();
    ASSERT_NE(address, nullptr);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemFree)
        .expects(once())
        .with(eq(static_cast<void*>(address)), eq(dev_->Id_()))
        .will(returnValue(RT_ERROR_NONE));
    model_->FreeExecutedTimesSvm();
    EXPECT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    model_->FreeExecutedTimesSvm();
    EXPECT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    GlobalMockObject::verify();
}

TEST_F(ModelExecTimesSvmTest, ClearMemoryFreesCounterWhenDecouplingIsDisabled)
{
    ASSERT_EQ(model_->AllocExecutedTimesSvm(), RT_ERROR_NONE);
    ASSERT_NE(model_->GetExecutedTimesSvm(), nullptr);
    void* const hostMemory = malloc(sizeof(RtStarsModelExeFuncCall));
    ASSERT_NE(hostMemory, nullptr);
    model_->SetFuncCallHostMem(hostMemory);
    uint64_t funcCallMemory = 0ULL;
    model_->SetBaseFuncCallSvmMem(&funcCallMemory);
    model_->SetFuncCallSvmMem(RtPtrToValue(&funcCallMemory));
    model_->SetDfxPtr(&funcCallMemory);
    // Device memory is represented by a caller-owned buffer in this LLT.
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemFree).defaults().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemFree)
        .expects(once())
        .with(eq(static_cast<void*>(&funcCallMemory)), eq(dev_->Id_()))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(model_->ClearMemory(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetExecutedTimesSvm(), nullptr);
    EXPECT_EQ(model_->GetFuncCallHostMem(), nullptr);
    EXPECT_EQ(model_->GetBaseFuncCallSvmMem(), nullptr);
    EXPECT_EQ(model_->GetFuncCallSvmMem(), 0ULL);
    EXPECT_EQ(model_->GetDfxPtr(), nullptr);
    GlobalMockObject::verify();
}
