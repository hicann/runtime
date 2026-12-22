/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <cstdio>
#include <cstdlib>
#include <stdlib.h>
#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <unordered_set>
#include <unistd.h>

#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "runtime/rts/rts_stream.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#define private public
#define protected public
#include "stream_launch_manager.hpp"
#include "engine.hpp"
#include "event.hpp"
#include "model.hpp"
#include "capture_model.hpp"
#include "rt_unwrap.h"
#include "task_res.hpp"
#include "ctrl_stream.hpp"
#include "coprocessor_stream.hpp"
#include "dvpp_grp.hpp"
#include "engine_stream_observer.hpp"
#include "shm_cq.hpp"
#include "stream_sqcq_manage.hpp"
#include "scheduler.hpp"
#include "runtime.hpp"
#include "raw_device.hpp"
#include "resource_id_allocator.hpp"
#include "task_info.hpp"
#include "davinci_kernel_task.h"
#include "async_hwts_engine.hpp"
#include "runtime_exit_test_helper.h"
#include "subscribe.hpp"
#undef private
#undef protected
#include "ffts_task.h"
#include "stream_task.h"
#include "maintenance_task.h"
#include "context.hpp"
#include "securec.h"
#include "api.hpp"
#include "api_handle_guard.h"
#include "npu_driver.hpp"
#include "task_submit.hpp"
#include "task.hpp"
#include "capture_model_utils.hpp"
#include "runtime/feature/aclgraph/stream_capture.hpp"
#include "thread_local_container.hpp"
#include "capture_adapt.hpp"
#include "data/elf.h"
#include "task_test_helper.h"
#include "dev_info_manage.h"
#include "common/rt_utest_context_reset_helper.hpp"
#include "common/rt_utest_errmsg_helper.hpp"
using namespace testing;
using namespace cce::runtime;

extern "C" rtError_t rtGetStreamProfilingIdentity(rtStream_t stream, uint32_t* deviceId, uint32_t* streamId);

static uint16_t ind = 0;

namespace {
struct StreamDestroyPreCallbackCheck {
    bool called = false;
    rtError_t validationResult = RT_ERROR_INVALID_HANDLE;
    Stream* stream = nullptr;
};

class LaunchBlockingFlagGuard {
public:
    explicit LaunchBlockingFlagGuard(bool enabled)
        : launchBlockingEnvEnabled_(Runtime::Instance()->launchBlockingEnvEnabled_)
    {
        Runtime::Instance()->launchBlockingEnvEnabled_ = enabled;
    }

    ~LaunchBlockingFlagGuard() { Runtime::Instance()->launchBlockingEnvEnabled_ = launchBlockingEnvEnabled_; }

private:
    bool launchBlockingEnvEnabled_;
};

void EnableLaunchBlockingFeature(Stream* const stream)
{
    RawDevice* const device = static_cast<RawDevice*>(stream->Device_());
    ASSERT_NE(device, nullptr);
    device->featureSet_[static_cast<size_t>(RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)] = true;
}

const std::string LAUNCH_BLOCKING_UNSUPPORTED_STREAM_REASON =
    "RT_STREAM_PERSISTENT(0x1), RT_STREAM_AICPU(0x8), RT_STREAM_FORBIDDEN_DEFAULT(0x10), or "
    "RT_STREAM_CP_PROCESS_USE(0x800)";

bool IsNonBlockingActive(const Stream* const stream)
{
    if (stream == nullptr) {
        return false;
    }
    const StreamLaunchManager* const launchManager = stream->launchManager_.Value();
    return (launchManager != nullptr) && launchManager->IsNonBlockingActive();
}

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

class UnsupportedLaunchBlockingChipGuard {
public:
    UnsupportedLaunchBlockingChipGuard() : globalChipType_(GlobalContainer::GetRtChipType())
    {
        GlobalContainer::SetRtChipType(CHIP_X90);
    }

    ~UnsupportedLaunchBlockingChipGuard() { GlobalContainer::SetRtChipType(globalChipType_); }

private:
    rtChipType_t globalChipType_;
};

void ValidateStreamDestroyPreCallback(rtStream_t stm, rtStreamState state, void* args)
{
    if (state != RT_STREAM_STATE_DESTROY_PRE) {
        return;
    }
    auto* const check = static_cast<StreamDestroyPreCallbackCheck*>(args);
    if (check == nullptr) {
        return;
    }

    Stream* stream = nullptr;
    check->validationResult = GetValidatedObject<Stream>(stm, stream);
    check->stream = stream;
    check->called = true;
}
} // namespace

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

class StreamTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "stream test start" << std::endl; }

    static void TearDownTestCase() { std::cout << "stream test end" << std::endl; }

    virtual void SetUp()
    {
        GlobalContainer::SetHardwareSocVersion("Ascend910B1");
        ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);
        ASSERT_EQ(ut::WaitForCurrentDeviceInitialization(), RT_ERROR_NONE);
        std::cout << "ut test start." << std::endl;
    }

    virtual void TearDown()
    {
        ind = 0;
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
        std::cout << "ut test end." << std::endl;
    }

public:
    static Api* oldApi_;
    static rtStream_t stream_;
    static rtEvent_t event_;
    static void* binHandle_;
    static char function_;
    static uint32_t binary_[32];
};

Api* StreamTest::oldApi_ = NULL;
rtStream_t StreamTest::stream_ = NULL;
rtEvent_t StreamTest::event_ = NULL;
void* StreamTest::binHandle_ = NULL;
char StreamTest::function_ = 'a';
uint32_t StreamTest::binary_[32] = {};

class StreamExecTimesSvmTest : public StreamTest {
protected:
    void SetUp() override
    {
        StreamTest::SetUp();
        Context* const ctx = Runtime::Instance()->CurrentContext();
        ASSERT_NE(ctx, nullptr);
        dev_ = ctx->Device_();
        svmStream_.reset(new Stream(dev_, 0U, RT_STREAM_PERSISTENT));
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        svmStream_.reset();
        StreamTest::TearDown();
    }

    rtError_t AllocCounter(const bool softwareSq = true, const bool decoupling = true, const bool compatible = false)
    {
        if (softwareSq) {
            svmStream_->SetSoftWareSqEnable();
        }
        MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
        MOCKER_CPP_VIRTUAL(dev_, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
            .will(returnValue(decoupling));
        MOCKER_CPP_VIRTUAL(dev_, &Device::IsSupportFeature)
            .stubs()
            .with(eq(RtOptionalFeatureType::RT_FEATURE_DEVICE_TSCH_PACAGE_COMPATABLE))
            .will(returnValue(compatible));
        MOCKER_CPP_VIRTUAL(dev_, &Device::GetSqExecTimesSvmBaseAddr_).stubs().will(returnValue(poolBase_));
        if (softwareSq && decoupling) {
            MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag).expects(never());
            MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemFree).expects(never());
        }
        return svmStream_->AllocExecutedTimesSvm();
    }

    void ExpectPoolReset(const uint32_t sqId, const rtError_t result = RT_ERROR_NONE)
    {
        MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync)
            .expects(once())
            .with(
                eq(static_cast<const void*>(counters_.data() + sqId)), eq(sizeof(uint16_t)), eq(0xFFU),
                eq(sizeof(uint16_t)))
            .will(returnValue(result));
    }

    void BindSq(const uint32_t sqId)
    {
        rtDeviceSqCqInfo_t sqCqInfo = {};
        sqCqInfo.sqId = sqId;
        svmStream_->UpdateSqCq(&sqCqInfo);
    }

    Device* dev_ = nullptr;
    std::unique_ptr<Stream> svmStream_;
    std::array<uint16_t, RT_SQ_EXEC_TIMES_SVM_4K / sizeof(uint16_t)> counters_{};
    void* poolBase_ = counters_.data();
};

class StreamExecTimesSvmRoutingTest : public StreamExecTimesSvmTest,
                                      public testing::WithParamInterface<std::array<bool, 3>> {};

TEST_P(StreamExecTimesSvmRoutingTest, SelectsStorageFromSoftwareSqAndDeviceFeatures)
{
    const auto mode = GetParam();
    const bool useDevicePool = mode[0] && mode[1];
    ASSERT_EQ(AllocCounter(mode[0], mode[1], mode[2]), RT_ERROR_NONE);
    if (useDevicePool) {
        EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), nullptr);
    } else {
        EXPECT_NE(svmStream_->GetExecutedTimesSvm(), nullptr);
    }
    BindSq(7U);
    if (useDevicePool) {
        EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), counters_.data() + 7U);
    } else {
        uint16_t* const counter = svmStream_->GetExecutedTimesSvm();
        EXPECT_NE(counter, counters_.data() + 7U);
        MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync).expects(never());
        svmStream_->ResetSqCq();
        EXPECT_EQ(svmStream_->GetSqId(), UINT32_MAX);
        EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), counter);
        EXPECT_EQ(svmStream_->FreeExecutedTimesSvm(), RT_ERROR_NONE);
        EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), nullptr);
    }
}

INSTANTIATE_TEST_SUITE_P(
    StorageModes, StreamExecTimesSvmRoutingTest,
    testing::Values(
        std::array<bool, 3>{false, true, false}, std::array<bool, 3>{true, false, false},
        std::array<bool, 3>{true, true, true}, std::array<bool, 3>{true, true, false}));

TEST_F(StreamExecTimesSvmTest, PoolAddressTracksSqBindingAndReset)
{
    ASSERT_EQ(AllocCounter(), RT_ERROR_NONE);
    BindSq(3U);
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), counters_.data() + 3U);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync).expects(never());
    svmStream_->ResetSqCq();
    EXPECT_EQ(svmStream_->GetSqId(), UINT32_MAX);
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), nullptr);
    EXPECT_EQ(svmStream_->FreeExecutedTimesSvm(), RT_ERROR_NONE);
    BindSq(9U);
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), counters_.data() + 9U);
}

TEST_F(StreamExecTimesSvmTest, PoolGetterRejectsMissingBase)
{
    poolBase_ = nullptr;
    ASSERT_EQ(AllocCounter(), RT_ERROR_NONE);
    BindSq(3U);
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), nullptr);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync).expects(never());
    EXPECT_EQ(svmStream_->FreeExecutedTimesSvm(), RT_ERROR_NONE);
    svmStream_->ResetSqCq();
    EXPECT_EQ(svmStream_->GetSqId(), UINT32_MAX);
}

TEST_F(StreamExecTimesSvmTest, RestoreResetsPoolSlotBeforeUnbinding)
{
    ASSERT_EQ(AllocCounter(), RT_ERROR_NONE);
    BindSq(5U);
    ExpectPoolReset(5U);

    EXPECT_EQ(svmStream_->RestoreForSoftwareSq(), RT_ERROR_NONE);
    EXPECT_EQ(svmStream_->GetSqId(), UINT32_MAX);
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), nullptr);
}

TEST_F(StreamExecTimesSvmTest, PoolGetterChecksSqSlotCapacity)
{
    ASSERT_EQ(AllocCounter(), RT_ERROR_NONE);
    BindSq(static_cast<uint32_t>(counters_.size() - 1U));
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), counters_.data() + counters_.size() - 1U);
    BindSq(static_cast<uint32_t>(counters_.size()));
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), nullptr);
    EXPECT_EQ(svmStream_->FreeExecutedTimesSvm(), RT_ERROR_NONE);
}

class StreamExecTimesSvmResultTest : public StreamExecTimesSvmTest, public testing::WithParamInterface<rtError_t> {};

TEST_P(StreamExecTimesSvmResultTest, ResetsPoolSlotWithoutFreeingDeviceMemory)
{
    ASSERT_EQ(AllocCounter(), RT_ERROR_NONE);
    BindSq(5U);
    ExpectPoolReset(5U, GetParam());
    EXPECT_EQ(svmStream_->FreeExecutedTimesSvm(), GetParam());
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), counters_.data() + 5U);
}

TEST_P(StreamExecTimesSvmResultTest, RestoresOwnCounterAndPropagatesInitializationFailure)
{
    ASSERT_EQ(AllocCounter(true, false, true), RT_ERROR_NONE);
    uint16_t* const counter = svmStream_->GetExecutedTimesSvm();
    ASSERT_NE(counter, nullptr);
    BindSq(5U);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemSetSync)
        .expects(once())
        .with(eq(static_cast<const void*>(counter)), eq(sizeof(uint16_t)), eq(0xFFU), eq(sizeof(uint16_t)))
        .will(returnValue(GetParam()));

    EXPECT_EQ(svmStream_->RestoreForSoftwareSq(), GetParam());
    if (GetParam() == RT_ERROR_NONE) {
        EXPECT_EQ(svmStream_->GetSqId(), UINT32_MAX);
    }
    EXPECT_EQ(svmStream_->GetExecutedTimesSvm(), counter);
}

INSTANTIATE_TEST_SUITE_P(ResetResults, StreamExecTimesSvmResultTest, testing::Values(RT_ERROR_NONE, RT_ERROR_DRV_ERR));

class SubmitFailSchedulerT : public FifoScheduler {
public:
    Scheduler* test;

    void set(Scheduler* fifoScheduler) { test = fifoScheduler; }

    virtual rtError_t PushTask(TaskInfo* task)
    {
        std::cout << "PushTask begin taskType = " << task->type << "ind = " << ind << std::endl;
        if (0 == ind) {
            ind = 1;
            std::cout << "PushTask begin taskType = " << task->type << "ind = " << ind << std::endl;
            return test->PushTask(task);
            // return  FifoScheduler::PushTask(task);
        }
        return RT_ERROR_INVALID_VALUE;
    }

    virtual TaskInfo* PopTask() { return test->PopTask(); }
};

static void ApiTest_Stream_Cb(void* arg) {}

#if 0
TEST_F(StreamTest, stream_create_and_destroy)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroyForce(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_with_flag_create_and_destroy)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreateWithFlags(&stream, 0, 8); /* flag = AICPU */
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroyForce(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_wait_event_null)
{
    rtError_t error;
    int32_t streamId;

    Device *dev = ((Runtime *)Runtime::Instance())->DeviceRetain(0);
    EXPECT_NE(dev, (Device*)NULL);

    error = rtStreamWaitEvent(NULL, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtGetStreamId(NULL, &streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime *)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(StreamTest, get_max_stream_and_test)
{
    rtError_t error;
    uint32_t MaxStrCount;
    uint32_t MaxTaskCount;

    error = rtGetMaxStreamAndTask(RT_NORMAL_STREAM, NULL, &MaxTaskCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetMaxStreamAndTask(RT_NORMAL_STREAM, &MaxStrCount, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetMaxStreamAndTask(RT_NORMAL_STREAM, &MaxStrCount, &MaxTaskCount);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetMaxStreamAndTask(RT_HUGE_STREAM, NULL, &MaxTaskCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetMaxStreamAndTask(RT_HUGE_STREAM, &MaxStrCount, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetMaxStreamAndTask(RT_HUGE_STREAM, &MaxStrCount, &MaxTaskCount);
    EXPECT_EQ(error,  ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

}

TEST_F(StreamTest, stream_wait_event_no_record)
{
    rtError_t error;
    rtEvent_t event;

    Device *dev = ((Runtime *)Runtime::Instance())->DeviceRetain(0);
    EXPECT_NE(dev, (Device*)NULL);

    Stream stream(dev, 0);

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = stream.WaitEvent(rt_ut::UnwrapOrNull<Event>(event));
    EXPECT_EQ(error, RT_ERROR_EVENT_RECORDER_NULL);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime *)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(StreamTest, stream_create_alloc_no_id)
{
    rtError_t error;
    rtStream_t stream;

    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamCreate(&stream, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    //MOCKER(rtDeviceReset).stubs().will(returnValue(RT_ERROR_NONE));
}

TEST_F(StreamTest, stream_fusion_destroy)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelFusionEnd(stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelFusionStart(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_get_id)
{
    rtError_t error;
    rtStream_t stream;
    int32_t streamId;

    error = rtGetStreamId(stream, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetStreamId(stream, &streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_get_id_other_device)
{
    rtError_t error;
    rtStream_t streamHandle;
    int32_t streamId;

    Device *dev = ((Runtime *)Runtime::Instance())->DeviceRetain(0);
    EXPECT_NE(dev, (Device*)NULL);

    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream *stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    Context *tmp_ctx = stream->context_;
    stream->context_ = NULL;
    error = rtGetStreamId(stream, &streamId);
    EXPECT_NE(error, RT_ERROR_NONE);

    stream->context_ = tmp_ctx;
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime *)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(StreamTest, stream_set_l2_addr_mem_alloc_failed)
{
    rtError_t error;
    rtStream_t stream;

    MOCKER(drvMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_set_l2_addr_mem_copy_failed)
{
    rtError_t error;
    rtStream_t stream;

    MOCKER(drvModelMemcpy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_set_l2_addr_addr_trans_failed)
{
    rtError_t error;
    rtStream_t stream;

    MOCKER(drvMemAddressTranslate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_set_l2_addr_task_submit_failed)
{
    rtError_t error;
    RawDevice* device= (RawDevice*)((Runtime *)Runtime::Instance())->DeviceRetain(0);
    // device->WaitCompletion();

    Scheduler *oldScheduler = device->engine_->scheduler_;
    SubmitFailSchedulerT scheduler1;
    scheduler1.set(oldScheduler);

    device->engine_->scheduler_ = &scheduler1;
    //stream create
    rtStream_t streamTest;
    error = rtStreamCreate(&streamTest, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    //recover
    device->engine_->scheduler_ = oldScheduler;
    error = rtStreamDestroy(streamTest);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // device->WaitCompletion();
    ((Runtime *)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, stream_set_l2_addr_mem_alloc_release_l2_buffer_failed)
{
    rtError_t error;
    rtStream_t stream;

    MOCKER(drvMemAllocL2buffAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemReleaseL2buffAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

//for llt exception
TEST_F(StreamTest, stream_set_l2_addr_kernel_launch_translate_addr_failed)
{
    rtError_t error;
    void *args[] = {&error, NULL};

    oldApi_ = Runtime::runtime_->api_;
    ApiDecorator *apiDecorator_ = new ApiDecorator(oldApi_);
    Runtime::runtime_->api_ = apiDecorator_;

    rtError_t error1 = rtStreamCreate(&stream_, 0);
    rtError_t error2 = rtEventCreate(&event_);

    for (uint32_t i = 0; i < sizeof(binary_)/sizeof(uint32_t); i++)
    {
        binary_[i] = i;
    }

    rtDevBinary_t devBin;
    devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
    devBin.version = 2;
    devBin.data = (void*)elf_o;
    devBin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&devBin, &binHandle_);

    rtError_t error4 = rtFunctionRegister(binHandle_, &function_, "foo", NULL, 0);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    MOCKER(drvMemAddressTranslate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtKernelLaunch(&function_, 1, (void *)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error1 = rtStreamDestroy(stream_);
    error2 = rtEventDestroy(event_);
    error3 = rtDevBinaryUnRegister(binHandle_);
    std::cout<<"api test start end : "<<error1<<", "<<error2<<", "<<error3<<std::endl;

    Api *apiDecorator = Runtime::runtime_->api_;
    Runtime::runtime_->api_ = oldApi_;
    delete apiDecorator;
}
#endif

TEST_F(StreamTest, stream_get_profiling_identity)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);

    int32_t expectedStreamId = -1;
    uint32_t deviceId = UINT32_MAX;
    uint32_t streamId = UINT32_MAX;
    EXPECT_EQ(rtGetStreamId(stream, &expectedStreamId), RT_ERROR_NONE);
    EXPECT_EQ(rtGetStreamProfilingIdentity(stream, &deviceId, &streamId), RT_ERROR_NONE);
    EXPECT_EQ(deviceId, 0U);
    EXPECT_EQ(streamId, static_cast<uint32_t>(expectedStreamId));

    EXPECT_EQ(rtGetStreamProfilingIdentity(nullptr, &deviceId, &streamId), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(rtGetStreamProfilingIdentity(stream, nullptr, &streamId), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(rtGetStreamProfilingIdentity(stream, &deviceId, nullptr), RT_ERROR_INVALID_VALUE);

    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    if (streamObj != nullptr) {
        Stream uninitializedStream(streamObj->Device_(), 0U);
        const rtStream_t uninitializedHandle = rt_ut::InitAndExportHandle<rtStream_t>(&uninitializedStream);
        EXPECT_EQ(rtGetStreamProfilingIdentity(uninitializedHandle, &deviceId, &streamId), RT_ERROR_INVALID_VALUE);
    }
    EXPECT_NE(streamObj, nullptr);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_get_profiling_identity_rejects_event_handle)
{
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);

    uint32_t deviceId = UINT32_MAX;
    uint32_t streamId = UINT32_MAX;
    EXPECT_EQ(rtGetStreamProfilingIdentity(event, &deviceId, &streamId), RT_ERROR_INVALID_HANDLE);

    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(StreamTest, StreamCreateAicpuServiceFailureCallsStartOnce)
{
    rtStream_t stream = nullptr;
    MOCKER_CPP(&Runtime::StartAicpuSd).expects(exactly(1)).will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    EXPECT_EQ(
        rtStreamCreateWithFlags(&stream, RT_STREAM_PRIORITY_DEFAULT, RT_STREAM_AICPU),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    GlobalMockObject::verify();
}

TEST_F(StreamTest, StreamSqCqManageGetStreamIdBySqIdNotExist)
{
    Runtime* rtInstance = static_cast<Runtime*>(Runtime::Instance());
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);

    uint32_t streamId = 0U;
    rtError_t error = device->GetStreamSqCqManage()->GetStreamIdBySqId(UINT32_MAX, streamId);
    EXPECT_EQ(error, RT_ERROR_STREAM_NOT_EXIST);

    rtInstance->DeviceRelease(device);
}

TEST_F(StreamTest, StreamSqCqManageDeAllocMissSqRef)
{
    Runtime* rtInstance = static_cast<Runtime*>(Runtime::Instance());
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);

    StreamSqCqManage* manage = device->GetStreamSqCqManage();
    ASSERT_NE(manage, nullptr);

    const uint32_t streamId = UINT32_MAX - 1U;
    const uint32_t sqId = UINT32_MAX - 2U;
    manage->streamIdToSqIdMap_[streamId] = sqId;
    manage->sqIdToStreamIdMap_[sqId] = streamId;
    manage->sqIdRefMap_.erase(sqId);

    EXPECT_EQ(manage->DeAllocStreamSqCq(streamId, 0U, 0U), RT_ERROR_STREAM_NOT_EXIST);
    EXPECT_EQ(manage->streamIdToSqIdMap_.count(streamId), 0U);
    EXPECT_EQ(manage->sqIdToStreamIdMap_.count(sqId), 0U);

    rtInstance->DeviceRelease(device);
}

// for llt exception
#if 0
TEST_F(StreamTest, stream_fusion_end)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelFusionStart(stream);
    Engine *engine = new Engine(NULL);
    MOCKER_CPP_VIRTUAL(engine, &Engine::SubmitTask)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    error = rtKernelFusionEnd(stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete engine;

    error = rtKernelFusionEnd(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
#endif

TEST_F(StreamTest, stream_create_with_flag_alloc_no_id)
{
    rtError_t error;
    rtStream_t stream;

    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamCreateWithFlags(&stream, 0, 0); /*flag = 3*/
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_create_with_flag_fast)
{
    rtError_t error;
    rtStream_t stream;

    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtStreamCreateWithFlags(&stream, 0, (0x200 | 0x400));
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_set_proc_stream_task_fail)
{
    rtError_t error;
    RawDevice* device = (RawDevice*)((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    // device->WaitCompletion();

    MOCKER(CreateStreamTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    // ((RawDevice *)device)->platformConfig_ = 0x300;

    // stream create
    rtStream_t streamTest;
    error = rtStreamCreateWithFlags(&streamTest, 5, 1);
    EXPECT_NE(error, RT_ERROR_NONE);

    // device->WaitCompletion();
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, stream_set_proc_l2_task_fail)
{
    rtError_t error;
    RawDevice* device = (RawDevice*)((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    // device->WaitCompletion();

    MOCKER(CreateL2AddrTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    //((RawDevice *)device)->platformConfig_ = 0x300;

    // stream create
    rtStream_t streamTest;
    error = rtStreamCreateWithFlags(&streamTest, 5, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // device->WaitCompletion();
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, stream_sync_fail)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;
    rtContext_t ctx;
    rtEvent_t event;
    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP(&Stream::IsPersistentTaskFull).stubs().will(returnValue(true));
    rt_ut::UnwrapOrNull<Stream>(stream)->GetTaskRevFlag(true);

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);

    stream_var->SetErrCode(1);
    stream_var->SetNeedSyncFlag(false);
    EXPECT_EQ(stream_var->GetNeedSyncFlag(), false);

    stream_var->SetModel(rt_ut::UnwrapOrNull<Model>(model));

    stream_var->Synchronize();

    // Model model;
    rt_ut::UnwrapOrNull<Model>(model)->UnbindStream(NULL, false);
    stream_var->SetModel(nullptr);

    error = rtModelDestroy(model);
    error = rtEventDestroy(event);
    error = rtStreamDestroy(stream);
    error = rtCtxDestroy(ctx);
}
#if 0
TEST_F(StreamTest, stream_insert_free_persist_task_id_01)
{
    rtError_t error;

    MOCKER_CPP(&PersistTaskPool::FreeId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskAllocator::FreeById).stubs();

    Device *dev = ((Runtime *)Runtime::Instance())->DeviceRetain(0);
    EXPECT_NE(dev, (Device*)NULL);
    Stream stream(dev, 0);

    stream.PushPersistentTaskID(7500);
    TaskAllocator *allocator = (TaskAllocator *)(&error);
    error = stream.FreePersistentTaskID(allocator);

    ((Runtime *)Runtime::Instance())->DeviceRelease(dev);

}

TEST_F(StreamTest, end_of_sequence)
{
    rtError_t error;
    rtStream_t stream;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream *stream_var = rt_ut::UnwrapOrNull<Stream>(stream);

    stream_var->SetErrCode(0x95);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_ERROR_RT_END_OF_SEQUENCE);

    error = rtStreamDestroy(stream);
    error = rtCtxDestroy(ctx);
}

void STREAM_cb2(void *arg)
{
}

TEST_F(StreamTest, SubscribeReport_CB)
{
    rtError_t error;
    rtStream_t stream;
    uint32_t cqId = 0;
    uint32_t sqId = 0;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rt_ut::UnwrapOrNull<Stream>(stream)->GetCbRptCqid();
    rt_ut::UnwrapOrNull<Stream>(stream)->IsHostFuncCbReg();

    error = rtSubscribeReport((uint64_t)pthread_self(), stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime *)Runtime::Instance())->GetCqIdByStreamId(rt_ut::UnwrapOrNull<Stream>(stream)->Device_()->Id_(),
        rt_ut::UnwrapOrNull<Stream>(stream)->Id_(), &cqId);

    ((Runtime *)Runtime::Instance())->GetSqIdByStreamId(rt_ut::UnwrapOrNull<Stream>(stream)->Device_()->Id_(),
        rt_ut::UnwrapOrNull<Stream>(stream)->Id_(), &sqId);

    error = rtProcessReport(0);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtUnSubscribeReport((uint64_t)pthread_self(), stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
#endif

TEST_F(StreamTest, UpdateAllPersistentTaskPreservesV100MultiSqeReportCount)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    uint16_t posToTaskIdMap[8] = {};
    constexpr uint8_t sentinel = 0xA5U;
    uint8_t sqeBuffer[SQE_SIZE_PER_TASK_MAX];
    (void)memset_s(sqeBuffer, sizeof(sqeBuffer), sentinel, sizeof(sqeBuffer));
    uint16_t* const oldPosToTaskIdMap = stream->posToTaskIdMap_;
    const uint32_t oldPosToTaskIdMapSize = stream->posToTaskIdMapSize_;
    uint8_t* const oldSqeBuffer = stream->sqeBuffer_;
    const uint32_t oldSqeBufferSize = stream->sqeBufferSize_;
    TaskInfo task = {};
    {
        const ScopeGuard restoreStreamBuffers([&]() {
            stream->posToTaskIdMap_ = oldPosToTaskIdMap;
            stream->posToTaskIdMapSize_ = oldPosToTaskIdMapSize;
            stream->sqeBuffer_ = oldSqeBuffer;
            stream->sqeBufferSize_ = oldSqeBufferSize;
        });
        stream->posToTaskIdMap_ = posToTaskIdMap;
        stream->posToTaskIdMapSize_ = sizeof(posToTaskIdMap) / sizeof(posToTaskIdMap[0]);
        stream->sqeBuffer_ = sqeBuffer;
        stream->sqeBufferSize_ = sizeof(sqeBuffer);
        CaptureModel captureModel(RT_MODEL_CAPTURE_MODEL);
        captureModel.context_ = stream->Context_();
        stream->SetModel(&captureModel);

        InitByStream(&task, stream);
        task.id = 1U;
        task.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
        task.typeName = "CAPTURE_WAIT_EXTERNAL";
        task.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP);
        task.sqeNum = 1U;
        task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 7U;
        stream->delayRecycleTaskid_.push_back(task.id);

        MOCKER_CPP(&TaskFactory::GetTask).expects(once()).will(returnValue(&task));

        EXPECT_EQ(stream->UpdateAllPersistentTask(), RT_ERROR_NONE);
        EXPECT_EQ(task.sqeNum, MEM_WAIT_V2_SQE_NUM);
        EXPECT_EQ(task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, MEM_WAIT_V2_SQE_NUM);
        const rtStarsSqe_t* const rebuiltSqes = reinterpret_cast<const rtStarsSqe_t*>(sqeBuffer);
        for (uint32_t i = 0U; i < MEM_WAIT_V2_SQE_NUM; ++i) {
            EXPECT_EQ(rebuiltSqes[i].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        }
        EXPECT_EQ(sqeBuffer[GetTaskSqeBytes(MEM_WAIT_V2_SQE_NUM)], sentinel);
        stream->delayRecycleTaskid_.clear();
        stream->SetModel(nullptr);
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

namespace {
void CheckStreamTearDownWithDeviceDown(const bool force)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&ctx), RT_ERROR_NONE);
    auto* const context = static_cast<Context*>(ctx);
    ASSERT_NE(context, nullptr);
    auto* const device = static_cast<RawDevice*>(context->Device_());
    ASSERT_NE(device, nullptr);
    Engine* const engine = device->Engine_();
    ASSERT_NE(engine, nullptr);

    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamPtr = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamPtr, nullptr);
    constexpr int32_t syncTimeoutMs = 5000;
    // Let the receive thread finish the create task before setting up synthetic pending work.
    ASSERT_EQ(rtStreamSynchronizeWithTimeout(nullptr, syncTimeoutMs), RT_ERROR_NONE);
    streamPtr->pendingNum_.Set(force ? 1U : 0U);
    if (force) {
        TaskFactory* const factory = device->GetTaskFactory();
        rtError_t allocationError = RT_ERROR_NONE;
        TaskInfo* const delayedTask = factory->Alloc(streamPtr, TS_TASK_TYPE_MAINTENANCE, allocationError);
        ASSERT_NE(delayedTask, nullptr);
        ASSERT_EQ(
            MaintenanceTaskInit(delayedTask, MT_STREAM_RECYCLE_TASK, static_cast<uint32_t>(streamPtr->Id_()), false),
            RT_ERROR_NONE);
        ASSERT_EQ(factory->GetTask(streamPtr->Id_(), delayedTask->id), delayedTask);
        streamPtr->delayRecycleTaskid_.push_back(delayedTask->id);
    }

    engine->SetDevRunningState(DEV_RUNNING_DOWN, true);
    (void)(force ? rtStreamDestroyForce(stream) : rtStreamDestroy(stream));
    // The HWTS receive thread processes the destroy report before this sync event.
    EXPECT_EQ(rtStreamSynchronizeWithTimeout(nullptr, syncTimeoutMs), RT_ERROR_NONE);
}

void ExpectStreamTearDownWithDeviceDown(const bool force)
{
    const std::string originalStyle = GTEST_FLAG_GET(death_test_style);
    const ScopeGuard restoreStyle([&]() { GTEST_FLAG_SET(death_test_style, originalStyle); });
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
        {
            alarm(15U);
            CheckStreamTearDownWithDeviceDown(force);
            // Keep the Engine in the simulated down state until the child exits.
            std::_Exit(::testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
        },
        ExitedWithCode(EXIT_SUCCESS), "");
}
} // namespace

TEST_F(StreamTest, stream_tearDown_fail) { ExpectStreamTearDownWithDeviceDown(false); }

TEST_F(StreamTest, stream_tearDownforce_test) { ExpectStreamTearDownWithDeviceDown(true); }

TEST_F(StreamTest, stream_freePersistentTaskId_test)
{
    RawDevice* device = new RawDevice(0);
    EXPECT_NE(device, nullptr);
    device->Init();
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    CtrlStream* cstream = new CtrlStream(device);
    EXPECT_NE(cstream, nullptr);
    stream->FreePersistentTaskID(cstream);

    DELETE_O(stream);
    DELETE_O(cstream);
    DELETE_O(device);
}

TEST_F(StreamTest, stream_StreamSqCqManage)
{
    rtError_t error;
    uint32_t sqId;
    uint32_t cqId;
    uint32_t info = 1;
    uint32_t msg[1] = {0};
    StreamSqCqManage manage(nullptr);
    MOCKER_CPP(&StreamSqCqManage::Add).stubs().will(returnValue(RT_ERROR_SQID_FULL));
    error = manage.Add(1, 0, sqId, cqId, &info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(error, RT_ERROR_SQID_FULL);
    manage.GetDefaultCqId(&cqId);
    bool isNeedFast = false;
    bool isFastCq = false;
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    manage.device_ = dev;
    manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    MOCKER(PidTidFetcher::GetCurrentUserTid).stubs().will(returnValue(1));
    manage.GetLogicCqId(1, &cqId, &isFastCq);
    delete dev;
}

TEST_F(StreamTest, stream_StreamSqCqManage_add_full)
{
    rtError_t error;
    StreamSqCqManage manage(nullptr);
    uint32_t sqId = 0;
    uint32_t cqId = 0;
    manage.streamIdToSqIdMap_[0] = sqId;
    uint32_t info[10] = {0};
    uint32_t msg[1] = {0};
    uint32_t stream_Id = 100;
    info[0] = stream_Id;

    manage.sqIdRefMap_[0] = 5;
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    manage.device_ = dev;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(dev->Driver_()), &NpuDriver::NormalSqCqAllocate)
        .stubs()
        .will(returnValue((int32_t)RT_ERROR_SQID_FULL));
    error = manage.Add(stream_Id, 0, sqId, cqId, info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(error, RT_ERROR_SQID_FULL);
    uint32_t getCqId = 0;
    error = manage.GetSqId(stream_Id, getCqId);
    EXPECT_EQ(error, RT_ERROR_STREAM_NOT_EXIST);
    delete dev;
}

TEST_F(StreamTest, stream_StreamSqCqManage_add_full_retry_success)
{
    rtError_t error;
    StreamSqCqManage manage(nullptr);
    uint32_t sqId = 0;
    uint32_t cqId = 0;
    manage.streamIdToSqIdMap_[0] = sqId;
    uint32_t info[10] = {0};
    uint32_t msg[1] = {0};
    uint32_t stream_Id = 100;
    info[0] = stream_Id;

    manage.sqIdRefMap_[0] = 5;
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    manage.device_ = dev;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(dev->Driver_()), &NpuDriver::NormalSqCqAllocate)
        .stubs()
        .will(returnObjectList((int32_t)RT_ERROR_SQID_FULL, (int32_t)RT_ERROR_NONE));
    error = manage.Add(stream_Id, 0, sqId, cqId, info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t getCqId = 0;
    error = manage.GetSqId(stream_Id, getCqId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete dev;
}

TEST_F(StreamTest, stream_StreamSqCqManage_add)
{
    rtError_t error;
    StreamSqCqManage manage(nullptr);
    uint32_t sqId;
    uint32_t cqId;
    uint32_t info[10] = {0};
    uint32_t msg[1] = {0};
    uint32_t stream_Id = 100;
    info[0] = stream_Id;

    RawDevice* dev = new RawDevice(0);
    dev->Init();
    manage.device_ = dev;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(dev->Driver_()), &NpuDriver::NormalSqCqAllocate)
        .stubs()
        .will(returnValue((int32_t)RT_ERROR_NONE));
    error = manage.Add(stream_Id, 0, sqId, cqId, info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete dev;
}

TEST_F(StreamTest, stream_StreamSqCqManage_AllocLogicCq)
{
    rtError_t error;
    uint32_t sqId;
    uint32_t cqId;
    uint32_t info = 1;
    MOCKER_CPP(&StreamSqCqManage::Add).stubs().will(returnValue(RT_ERROR_SQID_FULL));
    MOCKER_CPP(&StreamSqCqManage::GetLogicCqIdWithoutLock).stubs().will(returnValue(RT_ERROR_STREAM_NOT_EXIST));
    StreamSqCqManage manage(nullptr);
    std::shared_ptr<RawDevice> dev = std::make_shared<RawDevice>(0);
    dev->Init();
    manage.device_ = dev.get();
    bool isNeedFast = false;
    bool isFastCq = true;
    // fast cq first success
    error = manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const uint64_t threadId = PidTidFetcher::GetCurrentUserTid();
    MOCKER(PidTidFetcher::GetCurrentUserTid)
        .stubs()
        .will(returnValue(threadId + 1))
        .then(returnValue(threadId + 2))
        .then(returnValue(threadId + 3));
    // normal cq first success
    isFastCq = false;
    error = manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // fast cq alloc twice success
    isFastCq = true;
    error = manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // normal cq alloc twice fail, just alloc once
    isFastCq = false;
    error = manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_StreamSqCqManage_UnbindandFreeLogicCq)
{
    MOCKER_CPP(&StreamSqCqManage::Add).stubs().will(returnValue(RT_ERROR_SQID_FULL));
    MOCKER_CPP(&StreamSqCqManage::GetLogicCqIdWithoutLock).stubs().will(returnValue(RT_ERROR_STREAM_NOT_EXIST));
    rtError_t error;
    uint32_t sqId;
    uint32_t cqId;
    uint32_t info = 1;
    StreamSqCqManage manage(nullptr);
    std::shared_ptr<RawDevice> dev = std::make_shared<RawDevice>(0);
    dev->Init();
    manage.device_ = dev.get();
    bool isNeedFast = false;
    bool isFastCq = true;

    // stream is not exist
    error = manage.UnbindandFreeLogicCq(1);
    EXPECT_EQ(error, RT_ERROR_STREAM_NOT_EXIST);

    // stream exist but thread id not exist
    error = manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const uint64_t threadId = PidTidFetcher::GetCurrentUserTid();
    MOCKER(PidTidFetcher::GetCurrentUserTid).stubs().will(returnValue(threadId + 1)).then(returnValue(threadId + 2));
    error = manage.UnbindandFreeLogicCq(1);
    EXPECT_EQ(error, RT_ERROR_ENGINE_THREAD);

    // normal free
    error = manage.AllocLogicCq(1, isNeedFast, cqId, isFastCq, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = manage.UnbindandFreeLogicCq(1);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

#if 0
TEST_F(StreamTest, SubscribeReport_CB_2)
{
    rtError_t error;
    rtStream_t stream;
    rtContext_t ctx;

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSubscribeReport((uint64_t)pthread_self(), stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCallbackLaunch(ApiTest_Stream_Cb, NULL, stream, true);

    error = rtProcessReport(1);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtUnSubscribeReport((uint64_t)pthread_self(), stream);

    error = rtStreamDestroy(stream);
    error = rtCtxDestroy(ctx);
}
#endif

TEST_F(StreamTest, WaitForTask)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream((Device*)device, 0);
    stream->streamId_ = 1;
    uint32_t currentId = UINT32_MAX;
    MOCKER_CPP_VIRTUAL(device, &RawDevice::TaskReclaim)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(currentId))
        .will(returnValue(RT_ERROR_NONE));

    rtError_t error = stream->WaitForTask(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete stream;
    delete device;
}

TEST_F(StreamTest, WaitForTask_Timeout2)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;
    uint32_t currentId = UINT32_MAX;
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::TaskReclaim)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(currentId))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = stream->WaitForTask(0, false, 1);
    const bool curResult = (error == RT_ERROR_NONE) || (error == RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_EQ(curResult, true);
    delete stream;
    delete stubDevice;
}

TEST_F(StreamTest, WaitForTask_Timeout3)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;
    uint32_t currentId = UINT32_MAX;
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::TaskReclaim)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(currentId))
        .will(returnValue(RT_ERROR_NONE));

    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    rtError_t error = stream->WaitForTask(0, false, 1);
    const bool curResult = (error == RT_ERROR_NONE) || (error == RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_EQ(curResult, true);
    delete stream;
    delete stubDevice;
}

TEST_F(StreamTest, ReportDestroyFlipTask)
{
    RawDevice* stubDevice = new RawDevice(0);
    rtError_t error = stubDevice->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;

    MOCKER_CPP_VIRTUAL(stream, &Stream::IsNeedSendFlipTask).stubs().will(returnValue(true));
    stream->ReportDestroyFlipTask();
    DELETE_O(stream);
    DELETE_O(stubDevice);
}

TEST_F(StreamTest, AllocAndSendFlipTask)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stm = new Stream((Device*)stubDevice, 0);
    stm->streamId_ = 1;
    MOCKER_CPP_VIRTUAL(stm, &Stream::IsNeedSendFlipTask).stubs().will(returnValue(true));
    MOCKER(AllocTaskAndSendDc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Engine::AddPendingNum).stubs();
    uint16_t taskId = 0;
    rtError_t ret = AllocAndSendFlipTask(stm->GetMaxTaskId(), stm);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    DELETE_O(stm);
    DELETE_O(stubDevice);
}

TEST_F(StreamTest, AllocAndSendFlipTaskAbort)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stm = new Stream((Device*)stubDevice, 0);
    stm->streamId_ = 1;
    MOCKER_CPP_VIRTUAL(stm, &Stream::IsNeedSendFlipTask).stubs().will(returnValue(true));
    MOCKER(AllocTaskAndSendDc).stubs().will(returnValue(RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL));
    MOCKER_CPP(&Engine::AddPendingNum).stubs();
    MOCKER_CPP(&Engine::TaskFinished).stubs();
    uint16_t taskId = 0;
    rtError_t ret = AllocAndSendFlipTask(stm->GetMaxTaskId(), stm);
    EXPECT_EQ(ret, RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL);
    DELETE_O(stm);
    DELETE_O(stubDevice);
}

TEST_F(StreamTest, stream_ProcFlipTask)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stream = new Stream((Device*)stubDevice, 0);
    TaskInfo tsk = {};
    stream->streamId_ = 1;
    tsk.stream = stream;
    TaskInfo* task1 = &tsk;
    uint16_t flipNum = 1;
    rtError_t error = stream->ProcFlipTask(task1, flipNum);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(stream, task1->stream);
    EXPECT_EQ(TS_TASK_TYPE_FLIP, task1->type);
    EXPECT_EQ(flipNum, task1->u.flipTask.flipNumReport);
    DELETE_O(stream);
    DELETE_O(stubDevice);
}

TEST_F(StreamTest, SendFlipTask)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stm = new Stream((Device*)stubDevice, 0);
    stm->streamId_ = 1;
    MOCKER_CPP_VIRTUAL(stm, &Stream::IsNeedSendFlipTask).stubs().will(returnValue(true));
    uint16_t taskId = 0;
    std::unique_ptr<Engine> engine_var = std::make_unique<AsyncHwtsEngine>(stubDevice);
    stm->SetTaskIdFlipNum(1U);
    rtError_t ret = engine_var->SendFlipTask(stm->GetMaxTaskId(), stm);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    DELETE_O(stm);
    DELETE_O(stubDevice);
}

TEST_F(StreamTest, SendFlipTaskAbort)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stm = new Stream((Device*)stubDevice, 0);
    stm->streamId_ = 1;
    MOCKER_CPP_VIRTUAL(stm, &Stream::IsNeedSendFlipTask).stubs().will(returnValue(true));
    uint16_t taskId = 0;
    std::unique_ptr<Engine> engine_var = std::make_unique<AsyncHwtsEngine>(stubDevice);
    MOCKER_CPP_VIRTUAL(engine_var.get(), &Engine::SendTask)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL))
        .then(returnValue(RT_ERROR_COMMON_BASE));
    stm->SetTaskIdFlipNum(1U);
    rtError_t ret = engine_var->SendFlipTask(stm->GetMaxTaskId(), stm);
    EXPECT_EQ(ret, RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL);
    DELETE_O(stm);
    DELETE_O(stubDevice);
}

TEST_F(StreamTest, StreamExitTearDownAndDestructorSkipDriverRelease)
{
    RawDevice dev(0U);
    DevProperties props = {};
    props.rtsqDepth = 16U;
    dev.RefreshDevProperties(props);
    Stream* const stream = new Stream(&dev, 0U);
    stream->streamId_ = 7;
    void* const fakeArgsHandle = reinterpret_cast<void*>(0x1234U);
    stream->argsHandle_ = fakeArgsHandle;
    stream->dvppRRTaskAddr_.Set(reinterpret_cast<void*>(0x2345U));
    stream->timelineAddr_ = reinterpret_cast<uint64_t*>(0x3456U);
    stream->memContainOverflowAddr_ = reinterpret_cast<void*>(0x4567U);
    stream->switchNArg_.push_back(reinterpret_cast<void*>(0x5678U));
    stream->recordDevMemAddr_.push_back(reinterpret_cast<void*>(0x6789U));

    RuntimeExitStateGuard guard(static_cast<Runtime*>(Runtime::Instance()), true);

    EXPECT_EQ(stream->TearDown(), RT_ERROR_NONE);
    EXPECT_EQ(stream->argsHandle_, fakeArgsHandle);
    delete stream;
}

TEST_F(StreamTest, TaskResReleaseHostStateOnExitIsIdempotent)
{
    TaskResManage taskRes;
    taskRes.taskPoolNum_ = 2U;
    const uint32_t poolSize = static_cast<uint32_t>(sizeof(TaskRes) * taskRes.taskPoolNum_);
    taskRes.CreateTaskResBaseAddr(poolSize);
    taskRes.taskRes_ = reinterpret_cast<TaskRes*>(taskRes.GetTaskResBaseAddr());
    taskRes.pcieBaseAddr_ = reinterpret_cast<uint8_t*>(0x1234U);

    taskRes.ReleaseHostStateOnExit();
    EXPECT_EQ(taskRes.GetTaskResBaseAddr(), nullptr);
    EXPECT_EQ(taskRes.taskRes_, nullptr);
    EXPECT_EQ(taskRes.pcieBaseAddr_, nullptr);

    taskRes.ReleaseHostStateOnExit();
    EXPECT_EQ(taskRes.GetTaskResBaseAddr(), nullptr);
    EXPECT_EQ(taskRes.taskRes_, nullptr);
    EXPECT_EQ(taskRes.pcieBaseAddr_, nullptr);
}

TEST_F(StreamTest, CbSubscribeHostOnlyDeleteClearsMapsWithoutDriverRelease)
{
    RuntimeExitStateGuard guard(static_cast<Runtime*>(Runtime::Instance()), true);
    RawDevice dev(0U);
    dev.DevSetTsId(0U);
    Stream stream(&dev, 0U);
    stream.streamId_ = 9;
    CbSubscribe subscribe(4U);
    constexpr uint64_t threadId = 0x88U;
    constexpr uint32_t groupId = 1U;
    constexpr uint32_t sqId = 2U;
    constexpr uint32_t cqId = 3U;
    const uint32_t devTsKey = RT_CB_SUBSCRIBE_MK_INFO_KEY(dev.DevGetTsId(), dev.Id_());
    const uint64_t streamKey = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(dev.Id_(), stream.Id_());
    cbSubscribeInfo info = {};
    info.threadId = threadId;
    info.stream = &stream;
    info.sqId = sqId;
    info.cqId = cqId;
    info.groupId = static_cast<int32_t>(groupId);
    subscribe.subscribeMapByThreadId_[threadId][devTsKey][stream.Id_()] = info;
    subscribe.subscribeMapByStreamId_[streamKey] = info;
    subscribe.grpIdBitmap_.OccupyId(static_cast<int32_t>(groupId));

    subscribe.DeleteStreamHostOnly(&stream);
    EXPECT_TRUE(subscribe.subscribeMapByThreadId_.empty());
    EXPECT_TRUE(subscribe.subscribeMapByStreamId_.empty());

    subscribe.subscribeMapByThreadId_[threadId][devTsKey][stream.Id_()] = info;
    subscribe.subscribeMapByStreamId_[streamKey] = info;
    subscribe.DeleteAllHostOnly();
    EXPECT_TRUE(subscribe.subscribeMapByThreadId_.empty());
    EXPECT_TRUE(subscribe.subscribeMapByStreamId_.empty());
}

TEST_F(StreamTest, PushFlipTask)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stm = new Stream((Device*)stubDevice, 0);
    stm->streamId_ = 1;
    MOCKER_CPP_VIRTUAL(stm, &Stream::IsNeedSendFlipTask).stubs().will(returnValue(true));
    MOCKER_CPP(&AsyncHwtsEngine::SubmitPush).stubs().will(returnValue(RT_ERROR_NONE));
    std::unique_ptr<AsyncHwtsEngine> engine_var = std::make_unique<AsyncHwtsEngine>(stubDevice);
    stm->SetTaskIdFlipNum(1U);
    rtError_t ret = engine_var->PushFlipTask(stm->GetMaxTaskId(), stm);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    DELETE_O(stm);
    DELETE_O(stubDevice);
}

TEST_F(StreamTest, stream_GetRecycleTaskHeadId)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;
    uint32_t currentId = UINT32_MAX;
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::TaskReclaim)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(currentId))
        .will(returnValue(RT_ERROR_NONE));

    uint16_t tailTaskId = 10;
    uint16_t recycleTaskId = 0;
    rtError_t error = stream->GetRecycleTaskHeadId(tailTaskId, recycleTaskId);
    EXPECT_EQ(error, RT_ERROR_STREAM_EMPTY);
    delete stream;
    delete stubDevice;
}

TEST_F(StreamTest, GetLastTaskIdFromCqShm_notNull)
{
    rtError_t error;
    rtEvent_t event;

    Device* dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(dev, (Device*)NULL);

    Stream stream(dev, 0);
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t taskId = 0;
    error = stream.GetLastTaskIdFromCqShm(taskId);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(StreamTest, TaskFactoryFreeById)
{
    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();

    Stream* stm = new Stream((Device*)stubDevice, 0);
    EXPECT_NE(stm, nullptr);
    stm->streamId_ = 1;
    TaskAllocator* allocator = new (std::nothrow) TaskAllocator(128);
    allocator->FreeById(stm, 0, 0);

    delete allocator;
    stm->streamId_ = 65536;
    delete stm;
    delete stubDevice;
}

TEST_F(StreamTest, davinci_task_add_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    stream->davinciTaskListSize_ = STREAM_PUBLIC_TASK_BUFF_SIZE;
    stream->davinciTaskList_ = new (std::nothrow) uint32_t[STREAM_PUBLIC_TASK_BUFF_SIZE];
    stream->taskPublicBuffSize_ = STREAM_PUBLIC_TASK_BUFF_SIZE;
    stream->taskPublicBuff_ = new (std::nothrow) uint32_t[STREAM_PUBLIC_TASK_BUFF_SIZE];
    EXPECT_NE(stream->davinciTaskList_, nullptr);

    stream->SetIsSupportASyncRecycle(true);

    EXPECT_EQ(stream->GetIsSupportASyncRecycle(), true);

    // DavinciKernelTask
    TaskInfo task = {};
    InitByStream(&task, stream);
    AicpuTaskInit(&task, 1, 0);
    task.u.aicpuTaskInfo.aicpuKernelType = (static_cast<uint32_t>(TS_AICPU_KERNEL_AICPU));
    stream->AddTaskToStream(&task);
    EXPECT_EQ(stream->davinciTaskTail_, 1);

    delete stream;
    delete device;
}

TEST_F(StreamTest, davinci_task_add_full_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    stream->davinciTaskListSize_ = STREAM_PUBLIC_TASK_BUFF_SIZE;
    stream->davinciTaskList_ = new (std::nothrow) uint32_t[STREAM_PUBLIC_TASK_BUFF_SIZE];
    stream->taskPublicBuffSize_ = STREAM_PUBLIC_TASK_BUFF_SIZE;
    stream->taskPublicBuff_ = new (std::nothrow) uint32_t[STREAM_PUBLIC_TASK_BUFF_SIZE];
    EXPECT_NE(stream->davinciTaskList_, nullptr);

    stream->SetIsSupportASyncRecycle(true);

    EXPECT_EQ(stream->GetIsSupportASyncRecycle(), true);

    // DavinciKernelTask
    TaskInfo task = {};
    InitByStream(&task, stream);
    AicpuTaskInit(&task, 1, 0);
    task.u.aicpuTaskInfo.aicpuKernelType = static_cast<uint32_t>(TS_AICPU_KERNEL_AICPU);

    for (int i = 0; i < STREAM_PUBLIC_TASK_BUFF_SIZE; i++) {
        stream->AddTaskToStream(&task);
    }

    EXPECT_EQ((stream->davinciTaskTail_ + 1) % STREAM_PUBLIC_TASK_BUFF_SIZE, stream->taskHead_);

    delete stream;
    delete device;
}

TEST_F(StreamTest, davinci_task_recycle_test)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    // stream->isLite = false;
    stream->SetStreamAsyncRecycleFlag(true);
    EXPECT_NE(stream->davinciTaskList_, nullptr);
    EXPECT_NE(stream->taskPublicBuff_, nullptr);
    EXPECT_EQ(stream->GetIsSupportASyncRecycle(), true);

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* task = device->GetTaskFactory()->Alloc(stream, TS_TASK_TYPE_KERNEL_AICORE, errCode);
    EXPECT_NE(task, nullptr);

    Kernel* kernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(task, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    delete kernel;
    stream->AddTaskToStream(task);
    EXPECT_EQ(stream->davinciTaskTail_, 1);
    stream->SetIsSupportASyncRecycle(false);

    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(task));

    uint32_t taskId = task->id;
    bool result = device->engine_->ProcessTask(task, 0);
    EXPECT_EQ(result, false);

    uint32_t pendNumOld = device->engine_->GetPendingNum();
    device->engine_->pendingNum_.Add(1);
    EXPECT_EQ(device->engine_->GetPendingNum(), 1 + pendNumOld);
    ((Runtime*)Runtime::Instance())->SetDisableThread(true);
    result = device->engine_->ProcessTaskDavinciList(stream, taskId, 0);
    EXPECT_EQ(device->engine_->GetPendingNum(), pendNumOld);
    ((Runtime*)Runtime::Instance())->SetDisableThread(false);

    delete stream;
    delete device;
}

TEST_F(StreamTest, davinci_task_list_excption_test)
{
    RawDevice* device = new RawDevice(0);
    bool disableThreadFlag = ((Runtime*)Runtime::Instance())->GetDisableThread();

    device->Init();
    uint16_t taskId;
    uint16_t delTaskId;
    rtError_t result;
    Stream* stream = new Stream(device, 0);
    result = stream->TryDelDavinciRecordedTask(taskId, &delTaskId);
    EXPECT_EQ(result, RT_ERROR_STREAM_EMPTY);

    ((Runtime*)Runtime::Instance())->SetDisableThread(true);
    result = stream->TryDelDavinciRecordedTask(taskId, &delTaskId);
    EXPECT_EQ(result, RT_ERROR_STREAM_EMPTY);

    ((Runtime*)Runtime::Instance())->SetDisableThread(disableThreadFlag);

    delete stream;
    delete device;
}

TEST_F(StreamTest, davinci_task_del_test)
{
    RawDevice* device = new RawDevice(0);
    bool disableThreadFlag = ((Runtime*)Runtime::Instance())->GetDisableThread();

    NpuDriver drv;
    Engine* engine = new AsyncHwtsEngine(device);
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
    MOCKER_CPP_VIRTUAL(engine, &Engine::Start).stubs().will(returnValue((uint32_t)RT_ERROR_NONE));
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    EXPECT_EQ(stream->GetIsSupportASyncRecycle(), true);

    // DavinciKernelTask
    TaskInfo task = {};
    InitByStream(&task, stream);
    Kernel* kernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    delete kernel;
    task.id = 1;
    stream->AddTaskToStream(&task);
    EXPECT_EQ(stream->davinciTaskTail_, 1);

    ((Runtime*)Runtime::Instance())->SetDisableThread(true);

    uint16_t taskId = stream->davinciTaskTail_;
    uint16_t delTaskId;
    rtError_t result;

    result = stream->TryDelDavinciRecordedTask(0, &delTaskId);
    EXPECT_EQ(result, RT_ERROR_STREAM_INVALID);

    result = stream->TryDelDavinciRecordedTask(taskId, &delTaskId);
    EXPECT_EQ(result, RT_ERROR_NONE);

    result = stream->TryDelDavinciRecordedTask(taskId, &delTaskId);
    EXPECT_EQ(result, RT_ERROR_STREAM_EMPTY);

    ((Runtime*)Runtime::Instance())->SetDisableThread(disableThreadFlag);

    delete stream;
    delete engine;
    delete device;
}

TEST_F(StreamTest, stream_sync_failure)
{
    RawDevice* device = new RawDevice(0);
    bool disableThreadFlag = ((Runtime*)Runtime::Instance())->GetDisableThread();

    MOCKER_CPP(&Stream::WaitForTask).stubs().will(returnValue(RT_ERROR_END_OF_SEQUENCE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    Stream* stream = new Stream(device, 0);
    Context* ctx = new Context(device, 0);
    ctx->Init();

    stream->SetFailureMode(ABORT_ON_FAILURE);
    stream->context_ = ctx;
    stream->SetErrCode(0x95);
    stream->context_ = nullptr;
    ((Runtime*)Runtime::Instance())->SetDisableThread(true);
    rtError_t error = stream->Synchronize();
    EXPECT_EQ(error, RT_ERROR_END_OF_SEQUENCE);

    ((Runtime*)Runtime::Instance())->SetDisableThread(disableThreadFlag);

    delete ctx;
    delete stream;
    delete device;
}

TEST_F(StreamTest, stream_EnterFailureAbort)
{
    RawDevice* device = new RawDevice(0);
    bool disableThreadFlag = ((Runtime*)Runtime::Instance())->GetDisableThread();

    MOCKER_CPP(&Stream::WaitForTask).stubs().will(returnValue(RT_ERROR_END_OF_SEQUENCE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    Stream* stream = new Stream(device, 0);
    stream->failureMode_.Set(STOP_ON_FAILURE);
    stream->EnterFailureAbort();
    EXPECT_EQ(stream->GetFailureMode(), 2);

    delete stream;
    MOCKER_CPP(&DeviceErrorProc::SendTaskToStopUseRingBuffer)
        .stubs()
        .will(returnValue(static_cast<rtError_t>(RT_ERROR_NONE)));
    (void)device->Stop();
    delete device;
}

TEST_F(StreamTest, public_task_recycle_test)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::WakeUpRecycleThread).stubs();

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    // stream->isLite = false;
    stream->SetStreamAsyncRecycleFlag(true);
    EXPECT_NE(stream->davinciTaskList_, nullptr);
    EXPECT_NE(stream->taskPublicBuff_, nullptr);
    EXPECT_EQ(stream->GetIsSupportASyncRecycle(), true);

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* task = device->GetTaskFactory()->Alloc(stream, TS_TASK_TYPE_KERNEL_AICORE, errCode);
    EXPECT_NE(task, nullptr);
    Kernel* kernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(task, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    delete kernel;
    stream->AddTaskToStream(task);
    EXPECT_EQ(stream->davinciTaskTail_, 1);

    uint32_t taskId = task->id;
    uint16_t recycleTaskNum = 0;
    bool result = device->engine_->ProcessPublicTask(task, 0, &recycleTaskNum);
    EXPECT_EQ(result, false);

    device->GetTaskFactory()->Recycle(task);

    delete stream;
    delete device;
}

TEST_F(StreamTest, process_task_test)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Engine::ProcessPublicTask).stubs().will(returnValue(true));
    MOCKER_CPP(&Engine::ProcessTaskDavinciList).stubs().will(returnValue(false));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->SetStreamAsyncRecycleFlag(false);
    stream->SetIsSupportASyncRecycle(true);
    EXPECT_EQ(stream->GetIsSupportASyncRecycle(), true);

    TaskInfo task = {};
    InitByStream(&task, stream);
    Kernel* kernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    delete kernel;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    task.stream = stream;

    bool result = device->engine_->ProcessTask(&task, 0);
    EXPECT_EQ(result, true);

    task.stream = nullptr;

    delete stream;
    delete device;
}

TEST_F(StreamTest, StreamSetupTest)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream = new Stream(device, 0);

    MOCKER_CPP(&StreamSqCqManage::AllocStreamSqCq).stubs().will(returnValue(RT_ERROR_SQ_NO_EXIST_SQ_TO_REUSE));
    rtError_t ret = stream->Setup();
    ASSERT_EQ(ret, RT_ERROR_SQ_NO_EXIST_SQ_TO_REUSE);

    delete stream;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, stream_setup_fail)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);

    MOCKER(memset_s).stubs().will(returnValue(~EOK));
    stream->Setup();

    delete stream;
    delete device;
}

TEST_F(StreamTest, stream_delete_postotaskidmap)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    stream->DelPosToTaskIdMap(4097);
    stream->DelPosToTaskIdMap(0);

    delete stream;
    delete device;
}

TEST_F(StreamTest, get_max_trycount_test)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->SetStreamFastSync(true);
    stream->isModelExcel = true;
    stream->isModelComplete = true;

    EXPECT_EQ(stream->GetMaxTryCount(), 20);

    delete stream;
    delete device;
}

TEST_F(StreamTest, stars_get_max_trycount_test_1)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->pendingNum_.Add(1U);
    stream->SetStreamFastSync(true);
    stream->isModelExcel = true;
    stream->isModelComplete = true;

    EXPECT_EQ(stream->StarsGetMaxTryCount(), 10);

    stream->pendingNum_.Sub(1U);

    delete stream;
    delete device;
}

TEST_F(StreamTest, stars_get_max_trycount_test_2)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->pendingNum_.Add(1U);
    stream->SetStreamFastSync(true);
    stream->isModelExcel = false;
    stream->isModelComplete = false;

    EXPECT_EQ(stream->StarsGetMaxTryCount(), 200000);

    stream->pendingNum_.Sub(1U);

    delete stream;
    delete device;
}

TEST_F(StreamTest, IsDavinciTask)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    TaskInfo task = {};
    InitByStream(&task, stream);
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo = {};
    rtFftsPlusSqe_t sqe = {};
    fftsPlusTaskInfo.fftsPlusSqe = &sqe;
    FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(stream->IsDavinciTask(&task), false);
    stream->CreateArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);
    stream->DestroyArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);

    delete stream;
    delete device;
}

TEST_F(StreamTest, AddArgToRecycleList)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    task.u.aicTaskInfo.mixOpt = true;
    stream->CreateArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);
    stream->AddArgToRecycleList(&task);

    TaskInfo task1 = {};
    task1.type = TS_TASK_TYPE_KERNEL_AICORE;
    task1.u.aicTaskInfo.mixOpt = false;
    stream->AddArgToRecycleList(&task1);

    TaskInfo task2 = {};
    task2.type = TS_TASK_TYPE_FUSION_KERNEL;
    stream->AddArgToRecycleList(&task2);
    stream->DestroyArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);

    delete stream;
    delete device;
}

TEST_F(StreamTest, AddArgToRecycleListNoMix)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    TaskInfo task = {};
    task.u.aicTaskInfo.mixOpt = false;
    stream->CreateArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);
    stream->AddArgToRecycleList(&task);
    stream->DestroyArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);

    delete stream;
    delete device;
}

TEST_F(StreamTest, ProcArgRecycleList)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    TaskInfo task = {};
    task.u.aicTaskInfo.mixOpt = false;
    stream->CreateArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);
    stream->AddArgToRecycleList(&task);
    stream->ProcArgRecycleList();
    ;
    stream->DestroyArgRecycleList(STREAM_PUBLIC_TASK_BUFF_SIZE);

    delete stream;
    delete device;
}

TEST_F(StreamTest, GetStarsVersion)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    MOCKER_CPP(&TaskFactory::Alloc).stubs().will(returnValue((TaskInfo*)nullptr));

    stream->taskResMang_ = nullptr;
    rtError_t error = stream->GetStarsVersion();
    EXPECT_EQ(error, RT_ERROR_TASK_NEW);

    TaskResManage taskResMng;
    stream->taskResMang_ = &taskResMng;

    MOCKER_CPP_VIRTUAL(device, &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));

    stream->taskResMang_ = nullptr;

    delete stream;
    delete device;
}

TEST_F(StreamTest, GetErrorForAbortOnFailure)
{
    RawDevice* device = new RawDevice(0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    rtError_t error = stream->GetErrorForAbortOnFailure(RT_ERROR_STREAM_FULL);
    EXPECT_EQ(error, RT_ERROR_STREAM_FULL);

    stream->SetErrCode(RT_ERROR_TASK_NEW);
    error = stream->GetErrorForAbortOnFailure(RT_ERROR_STREAM_FULL);
    EXPECT_NE(error, RT_ERROR_STREAM_FULL);

    delete stream;
    delete device;
}

TEST_F(StreamTest, GetHostFuncExecuteError)
{
    Stream stream(static_cast<Device*>(nullptr), 0U);
    stream.SetErrCode(static_cast<uint32_t>(RT_ERROR_HOST_FUNC_EXE_FAILED));

    EXPECT_EQ(stream.GetError(), RT_ERROR_HOST_FUNC_EXE_FAILED);
    EXPECT_EQ(stream.GetErrCode(), static_cast<uint32_t>(RT_ERROR_NONE));
}

TEST_F(StreamTest, return_if_devstatus_not_normal_and_bindflag_true)
{
    RawDevice* device = new RawDevice(0);

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    device->SetDevStatus(RT_ERROR_SOCKET_CLOSE);
    stream->SetBindFlag(true);

    delete stream;
    delete device;
}

TEST_F(StreamTest, StarsStmDfxCheck_test)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::WakeUpRecycleThread).stubs();

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    stream->SetStreamAsyncRecycleFlag(true);
    EXPECT_NE(stream->davinciTaskList_, nullptr);
    EXPECT_NE(stream->taskPublicBuff_, nullptr);
    EXPECT_EQ(stream->GetIsSupportASyncRecycle(), true);

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* task = device->GetTaskFactory()->Alloc(stream, TS_TASK_TYPE_KERNEL_AICORE, errCode);
    EXPECT_NE(task, nullptr);
    Kernel* kernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(task, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    delete kernel;
    stream->AddTaskToStream(task);
    EXPECT_EQ(stream->davinciTaskTail_, 1);

    uint64_t beginCnt = 0ULL;
    uint64_t endCnt = 0ULL;
    uint16_t checkCount = 0U;
    stream->StarsStmDfxCheck(beginCnt, endCnt, checkCount);
    EXPECT_NE(beginCnt, 0ULL);

    stream->StarsStmDfxCheck(beginCnt, endCnt, checkCount);
    EXPECT_NE(endCnt, 0ULL);

    stream->StarsShowStmDfxInfo();
    TaskResManage taskResMng;
    stream->taskResMang_ = &taskResMng;
    stream->ResetStreamConstruct();
    uint32_t taskId = task->id;
    uint16_t recycleTaskNum = 0;
    bool result = device->engine_->ProcessPublicTask(task, 0, &recycleTaskNum);
    EXPECT_EQ(result, false);

    device->GetTaskFactory()->Recycle(task);
    stream->taskResMang_ = nullptr;
    delete stream;
    delete device;
}

TEST_F(StreamTest, ShowDfxInfo_test)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::WakeUpRecycleThread).stubs();

    Stream* stream = new Stream(device, 0);
    TaskResManage* taskRes = new (std::nothrow) TaskResManage();

    uint32_t taskPoolSize = taskRes->taskPoolNum_ * sizeof(TaskRes);
    uint8_t* taskResBaseAddr_ = new (std::nothrow) uint8_t[taskPoolSize];

    memset_s(taskResBaseAddr_, taskPoolSize, 0U, taskPoolSize);
    taskRes->taskRes_ = (TaskRes*)taskResBaseAddr_;
    stream->taskResMang_ = taskRes;
    (stream->taskResMang_)->ShowDfxInfo();
    stream->taskResMang_ = nullptr;
    taskRes->taskRes_ = nullptr;

    delete[] taskResBaseAddr_;
    delete taskRes;
    delete stream;
    delete device;
}

TEST_F(StreamTest, report_error_message_checks_capacity_while_holding_lock)
{
    Stream stream(static_cast<Device*>(nullptr), 0U);
    for (uint32_t i = 0U; i < 10U; ++i) {
        stream.ReportErrorMessage(i, "error");
    }

    std::unique_lock<std::mutex> lock(stream.errorMsgLock_);
    std::promise<void> started;
    std::future<void> startedFuture = started.get_future();
    std::future<void> reportFuture = std::async(std::launch::async, [&stream, &started]() {
        started.set_value();
        stream.ReportErrorMessage(10U, "ignored");
    });
    startedFuture.wait();

    EXPECT_EQ(reportFuture.wait_for(std::chrono::milliseconds(100)), std::future_status::timeout);
    lock.unlock();
    EXPECT_EQ(reportFuture.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    reportFuture.get();
    EXPECT_EQ(stream.errorMsg_.size(), 10U);
}

TEST_F(StreamTest, reset_stream_construct_clears_error_messages_while_holding_lock)
{
    RawDevice device(0U);
    Stream stream(&device, 0U);
    stream.ReportErrorMessage(1U, "error");

    std::unique_lock<std::mutex> lock(stream.errorMsgLock_);
    std::promise<void> started;
    std::future<void> startedFuture = started.get_future();
    std::future<void> resetFuture = std::async(std::launch::async, [&stream, &started]() {
        started.set_value();
        stream.ResetStreamConstruct();
    });
    startedFuture.wait();

    EXPECT_EQ(resetFuture.wait_for(std::chrono::milliseconds(100)), std::future_status::timeout);
    lock.unlock();
    EXPECT_EQ(resetFuture.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    resetFuture.get();
    EXPECT_TRUE(stream.errorMsg_.empty());
    stream.device_ = nullptr;
}

TEST_F(StreamTest, Apply_CntValue)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));
    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::WakeUpRecycleThread).stubs();
    Stream* stream = new Stream(device, 0);
    uint32_t cntValue = 0U;
    rtError_t error = stream->ApplyCntValue(cntValue);
    EXPECT_EQ(cntValue, 0);
    delete stream;
    delete device;
}

TEST_F(StreamTest, rtResClear_01)
{
    RawDevice* device = new RawDevice(0);

    device->Init();
    Stream* stream = new Stream(device, 0);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(device, &RawDevice::TaskReclaim).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::GetDevRunningState).stubs().will(returnValue(0U)).then(returnValue(1U));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::DelStreamFromMessageQueue).stubs().will(returnValue(0));
    stream->pendingNum_.Set(1);
    stream->SetIsSupportASyncRecycle(true);
    rtError_t error = stream->ResClear();
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    delete stream;
    delete device;
}

TEST_F(StreamTest, Query_test)
{
    const bool olgFlag = Runtime::Instance()->GetDisableThread();

    std::unique_ptr<RawDevice> device = std::make_unique<RawDevice>(0);
    device->Init();
    std::unique_ptr<Stream> stream = std::make_unique<Stream>(device.get(), 0);

    Runtime::Instance()->SetDisableThread(false);
    rtError_t ret = stream->Query();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Runtime::Instance()->SetDisableThread(true);
    rtChipType_t oldchipType = device->chipType_;
    uint16_t sqHead = 0U;
    uint16_t sqTail = 1U;

    device->chipType_ = CHIP_CLOUD;
    uint32_t lastTaskId = 1U;
    MOCKER_CPP_VIRTUAL(device.get(), &RawDevice::QueryLatestTaskId)
        .stubs()
        .with(mockcpp::any(), outBound(lastTaskId))
        .will(returnValue(RT_ERROR_NONE));
    ret = stream->Query();
    EXPECT_EQ(ret, RT_ERROR_STREAM_NOT_COMPLETE);

    device->chipType_ = oldchipType;
    Runtime::Instance()->SetDisableThread(olgFlag);
    GlobalMockObject::verify();
}

TEST_F(StreamTest, FailureModeTransitionsPreserveAbort)
{
    Stream stream(static_cast<Device*>(nullptr), 0U);
    EXPECT_EQ(stream.GetFailureMode(), CONTINUE_ON_FAILURE);
    stream.SetFailureMode(STOP_ON_FAILURE);
    EXPECT_EQ(stream.GetFailureMode(), STOP_ON_FAILURE);
    stream.SetFailureMode(CONTINUE_ON_FAILURE);
    EXPECT_EQ(stream.GetFailureMode(), CONTINUE_ON_FAILURE);
    stream.SetFailureMode(ABORT_ON_FAILURE);
    stream.SetFailureMode(STOP_ON_FAILURE);
    EXPECT_EQ(stream.GetFailureMode(), ABORT_ON_FAILURE);
    stream.SetFailureMode(CONTINUE_ON_FAILURE);
    EXPECT_EQ(stream.GetFailureMode(), ABORT_ON_FAILURE);
}

TEST_F(StreamTest, ConcurrentFailureModeUpdatesPreserveAbort)
{
    Stream stream(static_cast<Device*>(nullptr), 0U);
    for (uint32_t round = 0U; round < 16U; ++round) {
        stream.failureMode_.Set(CONTINUE_ON_FAILURE);
        std::promise<void> start;
        const std::shared_future<void> ready = start.get_future().share();
        auto updateMode = [&stream, ready](const uint64_t mode) {
            ready.wait();
            for (uint32_t i = 0U; i < 10000U; ++i) {
                stream.SetFailureMode(mode);
            }
        };
        auto stop = std::async(std::launch::async, updateMode, STOP_ON_FAILURE);
        auto resume = std::async(std::launch::async, updateMode, CONTINUE_ON_FAILURE);
        auto abort = std::async(std::launch::async, [&stream, ready]() {
            ready.wait();
            stream.SetFailureMode(ABORT_ON_FAILURE);
        });
        auto reader = std::async(std::launch::async, [&stream, ready]() {
            ready.wait();
            bool sawAbort = false;
            for (uint32_t i = 0U; i < 10000U; ++i) {
                const uint64_t mode = stream.GetFailureMode();
                if ((mode != CONTINUE_ON_FAILURE) && (mode != STOP_ON_FAILURE) && (mode != ABORT_ON_FAILURE)) {
                    return false;
                }
                if (sawAbort && (mode != ABORT_ON_FAILURE)) {
                    return false;
                }
                sawAbort = (mode == ABORT_ON_FAILURE);
            }
            return true;
        });
        start.set_value();
        stop.get();
        resume.get();
        abort.get();
        EXPECT_TRUE(reader.get());
        EXPECT_EQ(stream.GetFailureMode(), ABORT_ON_FAILURE);
    }
}

TEST_F(StreamTest, ResetStreamConstructRestoresFailureModeAfterAbort)
{
    RawDevice device(0U);
    Stream stream(&device, 0U);
    for (const uint64_t mode : {CONTINUE_ON_FAILURE, STOP_ON_FAILURE}) {
        stream.SetMode(mode);
        stream.SetFailureMode(ABORT_ON_FAILURE);
        EXPECT_EQ(stream.GetFailureMode(), ABORT_ON_FAILURE);
        stream.SetStopped(true);
        stream.ResetStreamConstruct();
        EXPECT_EQ(stream.GetFailureMode(), mode);
        EXPECT_FALSE(stream.IsStopped());
    }
    stream.device_ = nullptr;
}

TEST_F(StreamTest, SetFailureMode)
{
    uint32_t num = Runtime::maxProgramNum_;
    std::unique_ptr<RawDevice> device = std::make_unique<RawDevice>(0);
    rtChipType_t oldChipType = device->chipType_;
    device->Init();
    std::unique_ptr<Stream> stream = std::make_unique<Stream>(device.get(), 0);
    device->chipType_ = CHIP_DC;
    Context* context = new Context(device.get(), true);
    stream->context_ = context;
    stream->taskResMang_ = nullptr;
    TaskInfo kernTask = {};
    kernTask.stream = stream.get();
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&kernTask));
    MOCKER_CPP_VIRTUAL(device.get(), &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));
    Runtime::maxProgramNum_ = 0;
    rtError_t error = stream->SetFailMode(STOP_ON_FAILURE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    device->chipType_ = oldChipType;
    delete context;
    Runtime::maxProgramNum_ = num;
    GlobalMockObject::verify();
}

TEST_F(StreamTest, GetTimeLineValue_err_01)
{
    rtError_t error;
    uint64_t ret;
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::WakeUpRecycleThread).stubs();

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue((int32_t)RT_ERROR_DRV_MEMORY));
    Stream* stream = new Stream(device, 0);
    stream->timelineOffset_.insert(0);
    ret = stream->GetTimelineValue(0, 0);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete stream;
    delete device;
}

TEST_F(StreamTest, GetLastFinishTaskId_err)
{
    rtError_t error;
    uint64_t ret;
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(true));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);
    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::WakeUpRecycleThread).stubs();

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue((uint32_t)RT_ERROR_DRV_MEMORY));
    Stream* stream = new Stream(device, 0);
    uint32_t currId = 0;
    error = stream->GetLastFinishTaskId(0, currId, 100);
    EXPECT_NE(ret, RT_ERROR_NONE);
    delete stream;
    delete device;
}

namespace {
void CheckTimelineInitializationRetry(const bool translateFailure, const bool cleanupFailure)
{
    constexpr uint64_t expectedBase = 0x12345000ULL;
    uint64_t translatedBase = expectedBase;
    std::array<uint64_t, 512U> buffer{};
    void* bufferAddr = buffer.data();
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    auto* const driver = static_cast<NpuDriver*>(device->Driver_());
    Stream stream(device, 0U);

    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemAllocWithBackupFlag)
        .expects(exactly(2))
        .with(outBoundP(&bufferAddr), mockcpp::eq(sizeof(buffer)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemSetSync)
        .expects(exactly(2))
        .with(
            mockcpp::eq(static_cast<const void*>(bufferAddr)), mockcpp::eq(sizeof(buffer)), mockcpp::eq(0xFFU),
            mockcpp::eq(sizeof(buffer)))
        .will(returnValue(translateFailure ? RT_ERROR_NONE : RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemAddressTranslate)
        .expects(exactly(translateFailure ? 2 : 1))
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&translatedBase))
        .will(returnValue(translateFailure ? RT_ERROR_DRV_ERR : RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemFree)
        .expects(exactly(2))
        .with(mockcpp::eq(bufferAddr), mockcpp::eq(device->Id_()))
        .will(returnValue(cleanupFailure ? RT_ERROR_DRV_MEMORY : RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE));

    uint64_t base = UINT64_MAX;
    uint32_t offset = UINT32_MAX;
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_DRV_ERR);
    EXPECT_EQ(base, UINT64_MAX);
    EXPECT_EQ(offset, UINT32_MAX);
    EXPECT_EQ(stream.timelineBase_, 0U);
    EXPECT_TRUE(stream.timelineOffset_.empty());
    EXPECT_EQ(stream.timelineAddr_, nullptr);

    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_NONE);
    EXPECT_EQ(base, expectedBase);
    EXPECT_EQ(offset, 0U);
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_NONE);
    EXPECT_EQ(base, expectedBase);
    EXPECT_EQ(offset, 1U);
    EXPECT_EQ(stream.ReleaseTimeline(base, 0U), RT_ERROR_NONE);
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_NONE);
    EXPECT_EQ(offset, 0U);
}
} // namespace

TEST_F(StreamTest, AcquireTimeline_MemsetFailureRetry) { CheckTimelineInitializationRetry(false, false); }

TEST_F(StreamTest, AcquireTimeline_TranslateFailureRetry) { CheckTimelineInitializationRetry(true, false); }

TEST_F(StreamTest, AcquireTimeline_MemsetAndCleanupFailureRetry) { CheckTimelineInitializationRetry(false, true); }

TEST_F(StreamTest, AcquireTimeline_TranslateAndCleanupFailureRetry) { CheckTimelineInitializationRetry(true, true); }

TEST_F(StreamTest, AcquireTimeline_AllocationFailureRetry)
{
    constexpr uint64_t expectedBase = 0x12345000ULL;
    uint64_t translatedBase = expectedBase;
    std::array<uint64_t, 512U> buffer{};
    void* bufferAddr = buffer.data();
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    auto* const driver = static_cast<NpuDriver*>(device->Driver_());
    Stream stream(device, 0U);
    void* nullAddr = nullptr;
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemAllocWithBackupFlag)
        .expects(once())
        .with(outBoundP(&nullAddr))
        .will(returnValue(RT_ERROR_DRV_MEMORY));

    uint64_t base = UINT64_MAX;
    uint32_t offset = UINT32_MAX;
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_DRV_MEMORY);
    EXPECT_EQ(base, UINT64_MAX);
    EXPECT_EQ(offset, UINT32_MAX);
    EXPECT_EQ(stream.timelineAddr_, nullptr);
    EXPECT_TRUE(stream.timelineOffset_.empty());
    GlobalMockObject::verify();
    GlobalMockObject::reset();

    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemAllocWithBackupFlag)
        .expects(once())
        .with(outBoundP(&bufferAddr))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemSetSync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&translatedBase))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemFree)
        .expects(once())
        .with(mockcpp::eq(bufferAddr))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_NONE);
    EXPECT_EQ(base, expectedBase);
    EXPECT_EQ(offset, 0U);
    for (uint32_t i = 1U; i < buffer.size(); ++i) {
        EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_NONE);
        EXPECT_EQ(base, expectedBase);
        EXPECT_EQ(offset, i);
    }
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_DEVICE_LIMIT);
}

TEST_F(StreamTest, AcquireTimeline_AllocationFailureDoesNotRetainOutput)
{
    constexpr uint64_t expectedBase = 0x12345000ULL;
    uint64_t translatedBase = expectedBase;
    std::array<uint64_t, 512U> buffer{};
    void* bufferAddr = buffer.data();
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    auto* const driver = static_cast<NpuDriver*>(device->Driver_());
    Stream stream(device, 0U);
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemAllocWithBackupFlag)
        .expects(exactly(2))
        .with(outBoundP(&bufferAddr))
        .will(returnValue(RT_ERROR_DRV_MEMORY))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemSetSync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&translatedBase))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemFree)
        .expects(once())
        .with(mockcpp::eq(bufferAddr))
        .will(returnValue(RT_ERROR_NONE));

    uint64_t base = UINT64_MAX;
    uint32_t offset = UINT32_MAX;
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_DRV_MEMORY);
    EXPECT_EQ(stream.timelineAddr_, nullptr);
    EXPECT_EQ(base, UINT64_MAX);
    EXPECT_EQ(offset, UINT32_MAX);
    EXPECT_TRUE(stream.timelineOffset_.empty());
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_NONE);
    EXPECT_EQ(base, expectedBase);
    EXPECT_EQ(offset, 0U);
}

TEST_F(StreamTest, AcquireTimeline_RepeatedSetupAndCleanupFailures)
{
    constexpr uint64_t expectedBase = 0x12345000ULL;
    uint64_t translatedBase = expectedBase;
    std::array<uint64_t, 512U> buffer{};
    void* bufferAddr = buffer.data();
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    auto* const driver = static_cast<NpuDriver*>(device->Driver_());
    Stream stream(device, 0U);
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemAllocWithBackupFlag)
        .expects(exactly(3))
        .with(outBoundP(&bufferAddr))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemSetSync)
        .expects(exactly(3))
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&translatedBase))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::DevMemFree)
        .expects(exactly(3))
        .with(mockcpp::eq(bufferAddr))
        .will(returnValue(RT_ERROR_DRV_MEMORY))
        .then(returnValue(RT_ERROR_DRV_MEMORY))
        .then(returnValue(RT_ERROR_NONE));

    uint64_t base = UINT64_MAX;
    uint32_t offset = UINT32_MAX;
    for (uint32_t i = 0U; i < 2U; ++i) {
        EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_DRV_ERR);
        EXPECT_EQ(base, UINT64_MAX);
        EXPECT_EQ(offset, UINT32_MAX);
        EXPECT_EQ(stream.timelineAddr_, nullptr);
        EXPECT_EQ(stream.timelineBase_, 0U);
        EXPECT_TRUE(stream.timelineOffset_.empty());
    }
    EXPECT_EQ(stream.AcquireTimeline(base, offset), RT_ERROR_NONE);
    EXPECT_EQ(base, expectedBase);
    EXPECT_EQ(offset, 0U);
}

TEST_F(StreamTest, IsStreamFull_True)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    bool ret;
    uint32_t head = 5;
    uint32_t tail = 1;
    uint32_t depth = 8;
    uint32_t addCnt = 5;
    ret = stream->IsStreamFull(head, tail, depth, addCnt);
    EXPECT_EQ(ret, true);

    tail = 5;
    head = 0;
    addCnt = 3;
    ret = stream->IsStreamFull(head, tail, depth, addCnt);
    EXPECT_EQ(ret, true);

    delete stream;
    delete device;
}

TEST_F(StreamTest, GetTaskEventIdOrNotifyId)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);

    TaskInfo task = {};
    int32_t eventId = -1;
    uint32_t notifyId = MAX_UINT32_NUM;
    uint64_t devAddr = MAX_UINT64_NUM;
    InitByStream(&task, stream);

    task.type = TS_TASK_TYPE_EVENT_RECORD;
    task.u.eventRecordTaskInfo.eventid = 1;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(eventId, 1);

    task.type = TS_TASK_TYPE_STREAM_WAIT_EVENT;
    task.u.eventWaitTaskInfo.eventId = 2;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(eventId, 2);

    task.type = TS_TASK_TYPE_EVENT_RESET;
    task.u.eventResetTaskInfo.eventid = 3;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(eventId, 3);

    task.type = TS_TASK_TYPE_NOTIFY_WAIT;
    task.u.notifywaitTask.notifyId = 4;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(notifyId, 4);

    task.type = TS_TASK_TYPE_NOTIFY_RECORD;
    task.u.notifyrecordTask.notifyId = 5;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(notifyId, 5);

    task.type = TS_TASK_TYPE_CAPTURE_RECORD;
    task.u.memWriteValueTask.devAddr = 5;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(devAddr, 5);

    task.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    task.u.memWriteValueTask.devAddr = 6;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(devAddr, 6);

    task.type = TS_TASK_TYPE_CAPTURE_WAIT;
    task.u.memWaitValueTask.devAddr = 7;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(devAddr, 7);

    task.type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    task.u.memWaitValueTask.devAddr = 8;
    stream->GetTaskEventIdOrNotifyId(&task, eventId, notifyId, devAddr);
    EXPECT_EQ(devAddr, 8);

    delete stream;
    delete device;
}

TEST_F(StreamTest, GetUnsupportedCaptureStreamFlag)
{
    EXPECT_STREQ("RT_STREAM_AICPU(0x08U)", GetUnsupportedCaptureStreamFlag(RT_STREAM_AICPU));
    EXPECT_STREQ("RT_STREAM_FORBIDDEN_DEFAULT(0x10U)", GetUnsupportedCaptureStreamFlag(RT_STREAM_FORBIDDEN_DEFAULT));
    EXPECT_STREQ("RT_STREAM_CP_PROCESS_USE(0x800U)", GetUnsupportedCaptureStreamFlag(RT_STREAM_CP_PROCESS_USE));
    EXPECT_STREQ("RT_STREAM_VECTOR_CORE_USE(0x1000U)", GetUnsupportedCaptureStreamFlag(RT_STREAM_VECTOR_CORE_USE));
    EXPECT_STREQ("RT_STREAM_PERSISTENT(0x01U)", GetUnsupportedCaptureStreamFlag(RT_STREAM_PERSISTENT));
    EXPECT_STREQ("RT_STREAM_ACSQ_LOCK(0x2000U)", GetUnsupportedCaptureStreamFlag(RT_STREAM_ACSQ_LOCK));
    EXPECT_STREQ("RT_STREAM_AICPU(0x08U)", GetUnsupportedCaptureStreamFlag(RT_STREAM_AICPU | RT_STREAM_PERSISTENT));
    EXPECT_STREQ(
        "RT_STREAM_CP_PROCESS_USE(0x800U)",
        GetUnsupportedCaptureStreamFlag(RT_STREAM_CP_PROCESS_USE | RT_STREAM_VECTOR_CORE_USE));
    EXPECT_EQ(nullptr, GetUnsupportedCaptureStreamFlag(RT_STREAM_DEFAULT));
    EXPECT_EQ(nullptr, GetUnsupportedCaptureStreamFlag(RT_STREAM_FAST_LAUNCH));
    EXPECT_EQ(nullptr, GetUnsupportedCaptureStreamFlag(0x80000000U));
}

TEST_F(StreamTest, stream_taskGrp_status)
{
    rtError_t error;
    bool flag;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::BUTT);
    EXPECT_EQ(error, RT_ERROR_STREAM_TASKGRP_STATUS);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::SAMPLE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::SAMPLE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::UPDATE);
    EXPECT_EQ(error, RT_ERROR_STREAM_TASKGRP_STATUS);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::NONE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::UPDATE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::UPDATE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    flag = stm->IsTaskGrouping();
    EXPECT_EQ(flag, false);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::SAMPLE);
    EXPECT_EQ(error, RT_ERROR_STREAM_TASKGRP_STATUS);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::NONE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    flag = stm->IsTaskGrouping();
    EXPECT_EQ(flag, false);

    error = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::SAMPLE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    flag = stm->IsTaskGrouping();
    EXPECT_EQ(flag, true);

    stm->SetTaskGroupErrCode(RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamDestroy_default)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(rtDeviceReset(0), RT_ERROR_NONE);
    EXPECT_EQ(rtSetDevice(0), RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_handle_invalid_after_destroy)
{
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* destroyedStream = nullptr;
    EXPECT_EQ(GetValidatedObject<Stream>(stream, destroyedStream), RT_ERROR_INVALID_HANDLE);
    EXPECT_EQ(rtDeviceReset(0), RT_ERROR_NONE);
    EXPECT_EQ(rtSetDevice(0), RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_destroy_pre_callback_receives_valid_handle)
{
    const char_t* const regName = "ValidateDestroyPreHandle";
    StreamDestroyPreCallbackCheck check;
    EXPECT_EQ(rtsRegStreamStateCallback(regName, ValidateStreamDestroyPreCallback, &check), RT_ERROR_NONE);

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* createdStream = rt_ut::UnwrapOrNull<Stream>(stream);
    EXPECT_NE(createdStream, nullptr);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_TRUE(check.called);
    EXPECT_EQ(check.validationResult, RT_ERROR_NONE);
    EXPECT_EQ(check.stream, createdStream);

    Stream* destroyedStream = nullptr;
    EXPECT_EQ(GetValidatedObject<Stream>(stream, destroyedStream), RT_ERROR_INVALID_HANDLE);
    EXPECT_EQ(rtsRegStreamStateCallback(regName, nullptr, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(rtDeviceReset(0), RT_ERROR_NONE);
    EXPECT_EQ(rtSetDevice(0), RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_destroy_bound_stream_keeps_handle_valid)
{
    rtStream_t stream = nullptr;
    rtModel_t model = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);
    error = rtModelCreate(&model, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    Model* modelObj = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(streamObj, nullptr);
    ASSERT_NE(modelObj, nullptr);
    streamObj->SetModel(modelObj);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_MODEL);
    Stream* validatedStream = nullptr;
    EXPECT_EQ(GetValidatedObject<Stream>(stream, validatedStream), RT_ERROR_NONE);

    streamObj->SetModel(nullptr);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(rtDeviceReset(0), RT_ERROR_NONE);
    EXPECT_EQ(rtSetDevice(0), RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamDestroy_force)
{
    rtError_t error;
    rtStream_t stream;
    ASSERT_EQ(rtDeviceReset(0), RT_ERROR_NONE);
    ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamDestroy(stream, 0x1);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamDestroy_invalidFlags)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamDestroy(stream, 0x2);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(StreamTest, rtsStreamAbort_normal)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ts_ctrl_msg_body_t ack;
    ack.u.query_task_ack_info.status = 3;
    size_t count;
    count = sizeof(ts_ctrl_msg_body_t);
    MOCKER(halTsdrvCtl)
        .stubs()
        .with(
            mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP((void*)&ack, sizeof(ack)),
            outBoundP(&count, sizeof(count)))
        .will(returnValue(DRV_ERROR_NONE));

    MOCKER_CPP(&Context::IsStreamAbortSupported).stubs().will(returnValue(true));

    MOCKER(halSqCqFree).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER_CPP(&StreamSqCqManage::UpdateStreamSqCq).stubs().will(returnValue(RT_ERROR_NONE));

    error = rtsStreamAbort(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamSynchronize_noTimeLimit)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 5);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamSynchronize(stream, -1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamSynchronize_withTimeout)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 5);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamSynchronize(stream, 100);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamSynchronize_invalidTime1)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 5);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamSynchronize(stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamSynchronize_invalidTime2)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 5);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamSynchronize(stream, -2);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

class LaunchBlockingDfxStream : public Stream {
public:
    explicit LaunchBlockingDfxStream(Context* const context) : Stream(context->Device_(), 0U) { SetContext(context); }
    ~LaunchBlockingDfxStream() override { device_ = nullptr; }

    rtError_t Synchronize(bool = false, int32_t = -1, uint32_t = RT_DEVICE_SCHEDULE_AUTO) override
    {
        ++synchronizeCount;
        return synchronizeResult;
    }

    uint32_t synchronizeCount = 0U;
    rtError_t synchronizeResult = RT_ERROR_NONE;
};

class LaunchBlockingDfxTest : public StreamTest {
protected:
    void SetUp() override
    {
        StreamTest::SetUp();
        Context* const context = Runtime::Instance()->CurrentContext();
        ASSERT_NE(context, nullptr);
        stream_.reset(new LaunchBlockingDfxStream(context));
        streamObj_ = stream_.get();
        EnableLaunchBlockingFeature(streamObj_);
        MOCKER(CheckLogLevel).stubs().will(returnValue(1));
        ClearLastDlogRecordLine();
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        stream_.reset();
        ClearLastDlogRecordLine();
        StreamTest::TearDown();
    }

    std::unique_ptr<LaunchBlockingDfxStream> stream_;
    LaunchBlockingDfxStream* streamObj_ = nullptr;
};

TEST_F(LaunchBlockingDfxTest, ModeNamesAndSectionStateAppearInDebugLogs)
{
    LaunchBlockingFlagGuard envGuard(false);
    const struct {
        uint32_t mode;
        const char* description;
        bool blocking;
    } cases[] = {
        {RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV, "CTRL_BY_ENV(0)", false},
        {RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING, "NON_BLOCKING(1)", false},
        {RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING, "BLOCKING(2)", true},
        {100U, "UNKNOWN(100)", false},
    };

    for (const auto& testCase : cases) {
        SCOPED_TRACE(testCase.description);
        ClearLastDlogRecordLine();
        // Inject the unknown mode below the public API validation to check the DFX fallback.
        ASSERT_EQ(StreamLaunchManager::SetLaunchBlockingMode(streamObj_, testCase.mode), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
            "Set launch blocking mode, stream_id=%d, mode=%s, non_blocking_active_num=0, launch_blocking=%d.",
            streamObj_->Id_(), testCase.description, testCase.blocking)));
        EXPECT_EQ(StreamLaunchManager::ShouldLaunchBlock(streamObj_), testCase.blocking);

        ClearLastDlogRecordLine();
        ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchBegin(streamObj_), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
            "NonBlockingLaunchBegin, stream_id=%d, mode=%s, non_blocking_active_num=1, launch_blocking=0.",
            streamObj_->Id_(), testCase.description)));
        EXPECT_TRUE(IsNonBlockingActive(streamObj_));

        ClearLastDlogRecordLine();
        ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(streamObj_), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
            "NonBlockingLaunchEnd, stream_id=%d, mode=%s, non_blocking_active_num=0.", streamObj_->Id_(),
            testCase.description)));
        EXPECT_FALSE(IsNonBlockingActive(streamObj_));
    }
    EXPECT_EQ(streamObj_->synchronizeCount, 1U);
}

TEST_F(LaunchBlockingDfxTest, NestedEndLogsRemainingActiveCountWithoutSynchronizing)
{
    LaunchBlockingFlagGuard envGuard(false);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(streamObj_, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchBegin(streamObj_), RT_ERROR_NONE);
    ClearLastDlogRecordLine();
    ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchBegin(streamObj_), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("mode=BLOCKING(2), non_blocking_active_num=2, launch_blocking=0."));

    ClearLastDlogRecordLine();
    ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(streamObj_), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("mode=BLOCKING(2), non_blocking_active_num=1."));
    EXPECT_TRUE(IsNonBlockingActive(streamObj_));
    EXPECT_EQ(streamObj_->synchronizeCount, 0U);

    ClearLastDlogRecordLine();
    ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(streamObj_), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("mode=BLOCKING(2), non_blocking_active_num=0."));
    EXPECT_FALSE(IsNonBlockingActive(streamObj_));
    EXPECT_EQ(streamObj_->synchronizeCount, 1U);
}

TEST_F(LaunchBlockingDfxTest, ImplicitSyncFailureLogsEndPhaseAndOriginalError)
{
    LaunchBlockingFlagGuard envGuard(false);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(streamObj_, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    streamObj_->synchronizeResult = RT_ERROR_DRV_ERR;
    ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchBegin(streamObj_), RT_ERROR_NONE);
    ClearLastDlogRecordLine();

    EXPECT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(streamObj_), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(DlogRecordContains("mode=BLOCKING(2), non_blocking_active_num=0."));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
        "Implicit synchronization triggered by NonBlockingLaunchEnd failed, stream_id=%d, retCode=%#x.",
        streamObj_->Id_(), RT_ERROR_DRV_ERR)));
    EXPECT_FALSE(IsNonBlockingActive(streamObj_));
    EXPECT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(streamObj_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(streamObj_->synchronizeCount, 1U);
}

TEST_F(LaunchBlockingDfxTest, DisabledDebugLoggingPreservesBlockingBehavior)
{
    LaunchBlockingFlagGuard envGuard(false);
    GlobalMockObject::reset();
    ClearLastDlogRecordLine();

    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(streamObj_, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);
    ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchBegin(streamObj_), RT_ERROR_NONE);
    EXPECT_TRUE(IsNonBlockingActive(streamObj_));
    ASSERT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(streamObj_), RT_ERROR_NONE);
    EXPECT_FALSE(IsNonBlockingActive(streamObj_));
    EXPECT_TRUE(StreamLaunchManager::ShouldLaunchBlock(streamObj_));
    EXPECT_EQ(streamObj_->synchronizeCount, 1U);
    EXPECT_FALSE(DlogRecordContains("Set launch blocking mode,"));
    EXPECT_FALSE(DlogRecordContains("NonBlockingLaunchBegin,"));
    EXPECT_FALSE(DlogRecordContains("NonBlockingLaunchEnd,"));
}

TEST_F(StreamTest, rtNonBlockingLaunch_flagIgnored)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);

    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 1ULL), RT_ERROR_NONE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 1ULL), RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_nullStream)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    LaunchBlockingFlagGuard launchBlockingFlagGuard(false);
    Context* const ctx = Runtime::Instance()->CurrentContext(true, DEFAULT_DEVICE_ID);
    ASSERT_NE(ctx, nullptr);
    Stream* const defaultStream = ctx->DefaultStream_();
    ASSERT_NE(defaultStream, nullptr);

    EXPECT_FALSE(IsNonBlockingActive(defaultStream));
    EXPECT_EQ(rtNonBlockingLaunchBegin(nullptr, 0ULL), RT_ERROR_NONE);
    EXPECT_TRUE(IsNonBlockingActive(defaultStream));
    EXPECT_EQ(rtNonBlockingLaunchEnd(nullptr, 0ULL), RT_ERROR_NONE);
    EXPECT_FALSE(IsNonBlockingActive(defaultStream));
}

TEST_F(StreamTest, rtNonBlockingLaunch_featureNotSupport)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 5), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    {
        UnsupportedLaunchBlockingChipGuard guard;
        EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        uint32_t launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING + 1U;
        EXPECT_EQ(StreamLaunchManager::GetLaunchBlockingMode(streamObj, &launchBlockingMode), RT_ERROR_NONE);
        EXPECT_EQ(launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV);
        EXPECT_FALSE(IsNonBlockingActive(streamObj));
    }

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_destroyedStreamInvalidHandle)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    ASSERT_EQ(error, RT_ERROR_NONE);

    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), ACL_ERROR_RT_INVALID_HANDLE);
}

TEST_F(StreamTest, launchBlockingAllowsModelPointerWithoutBind)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    LaunchBlockingFlagGuard launchBlockingFlagGuard(true);
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 5), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    EnableLaunchBlockingFeature(streamObj);
    Model model;
    streamObj->SetModel(&model);

    EXPECT_TRUE(StreamLaunchManager::ShouldLaunchBlock(streamObj));

    rtStreamAttrValue_t value = {};
    value.launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING;
    EXPECT_EQ(rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), RT_ERROR_NONE);
    value = {};
    EXPECT_EQ(rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value.launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING);

    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), RT_ERROR_NONE);

    streamObj->SetModel(nullptr);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_rejectsUnsupportedStreams)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 5), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    streamObj->SetBindFlag(true);
    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_FALSE(IsNonBlockingActive(streamObj));

    streamObj->SetBindFlag(false);
    const uint32_t originalFlags = streamObj->flags_;
    const std::array<uint32_t, 4U> unsupportedFlags = {
        RT_STREAM_PERSISTENT, RT_STREAM_AICPU, RT_STREAM_FORBIDDEN_DEFAULT, RT_STREAM_CP_PROCESS_USE};
    for (const uint32_t flags : unsupportedFlags) {
        streamObj->flags_ = flags;
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        ut::ExpectErrMsgIfEnabled("EE1016", LAUNCH_BLOCKING_UNSUPPORTED_STREAM_REASON);
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        ut::ExpectErrMsgIfEnabled("EE1016", LAUNCH_BLOCKING_UNSUPPORTED_STREAM_REASON);
        EXPECT_FALSE(IsNonBlockingActive(streamObj));
    }
    streamObj->flags_ = originalFlags;

    streamObj->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), ACL_ERROR_RT_STREAM_CAPTURED);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), ACL_ERROR_RT_STREAM_CAPTURED);
    EXPECT_FALSE(IsNonBlockingActive(streamObj));

    streamObj->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_endWithoutBegin)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);

    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_nestedEndSynchronizeOnce)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    LaunchBlockingFlagGuard guard(true);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    EnableLaunchBlockingFeature(streamObj);

    MOCKER_CPP_VIRTUAL(streamObj, &Stream::Synchronize)
        .expects(once())
        .with(mockcpp::eq(false), mockcpp::eq(-1))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_FALSE(IsNonBlockingActive(streamObj));
    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_TRUE(IsNonBlockingActive(streamObj));
    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_TRUE(IsNonBlockingActive(streamObj));

    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_TRUE(IsNonBlockingActive(streamObj));
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_FALSE(IsNonBlockingActive(streamObj));

    GlobalMockObject::verify();
    GlobalMockObject::reset();

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_defaultModeEndDoesNotSynchronizeWhenEnvOff)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    LaunchBlockingFlagGuard guard(false);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    EnableLaunchBlockingFeature(streamObj);

    MOCKER_CPP_VIRTUAL(streamObj, &Stream::Synchronize).expects(never());

    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), RT_ERROR_NONE);

    GlobalMockObject::verify();
    GlobalMockObject::reset();

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_syncModeEndSynchronizesWhenEnvOff)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    LaunchBlockingFlagGuard guard(false);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    EnableLaunchBlockingFeature(streamObj);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(streamObj, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(streamObj, &Stream::Synchronize)
        .expects(once())
        .with(mockcpp::eq(false), mockcpp::eq(-1))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), RT_ERROR_NONE);

    GlobalMockObject::verify();
    GlobalMockObject::reset();

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_asyncModeEndDoesNotSynchronizeWhenEnvOn)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    LaunchBlockingFlagGuard guard(true);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    EnableLaunchBlockingFeature(streamObj);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(streamObj, RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING),
        RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(streamObj, &Stream::Synchronize).expects(never());

    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), RT_ERROR_NONE);

    GlobalMockObject::verify();
    GlobalMockObject::reset();

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtNonBlockingLaunch_outerEndReturnsSynchronizeError)
{
    LaunchBlockingChipFeatureGuard chipFeatureGuard;
    LaunchBlockingFlagGuard guard(false);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 5);
    ASSERT_EQ(error, RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    EnableLaunchBlockingFeature(streamObj);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(streamObj, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING), RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(streamObj, &Stream::Synchronize)
        .expects(once())
        .with(mockcpp::eq(false), mockcpp::eq(-1))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(rtNonBlockingLaunchBegin(stream, 0ULL), RT_ERROR_NONE);
    EXPECT_EQ(rtNonBlockingLaunchEnd(stream, 0ULL), ACL_ERROR_RT_DRV_INTERNAL_ERROR);

    GlobalMockObject::verify();
    GlobalMockObject::reset();

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamLaunchBlockingAttribute)
{
    LaunchBlockingChipFeatureGuard guard;

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);

    rtStreamAttrValue_t value = {0};
    error = rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(value.launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV);

    value = {0};
    value.launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING;
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    value = {0};
    error = rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(value.launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING);

    value = {0};
    value.launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING;
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    value = {0};
    error = rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(value.launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING);

    value = {0};
    value.launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING + 1U;
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    value = {0};
    value.launchBlockingMode = 0x100U;
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamLaunchBlockingAttribute_nullStreamUsesDefaultStream)
{
    LaunchBlockingChipFeatureGuard guard;

    Context* const ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Stream* const defaultStream = ctx->DefaultStream_();
    ASSERT_NE(defaultStream, nullptr);
    ASSERT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(defaultStream, RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV),
        RT_ERROR_NONE);

    rtStreamAttrValue_t value = {};
    value.launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING;
    EXPECT_EQ(rtsStreamSetAttribute(nullptr, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), RT_ERROR_NONE);
    uint32_t launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV;
    EXPECT_EQ(StreamLaunchManager::GetLaunchBlockingMode(defaultStream, &launchBlockingMode), RT_ERROR_NONE);
    EXPECT_EQ(launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING);

    value = {};
    EXPECT_EQ(rtsStreamGetAttribute(nullptr, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value.launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING);

    EXPECT_EQ(
        StreamLaunchManager::SetLaunchBlockingMode(defaultStream, RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV),
        RT_ERROR_NONE);

    // Finish device initialization tasks before the fixture resets stream counters.
    ctx->Device_()->WaitCompletion();
}

TEST_F(StreamTest, rtsStreamLaunchBlockingAttribute_rejectsUnsupportedStreams)
{
    LaunchBlockingChipFeatureGuard guard;

    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    rtStreamAttrValue_t value = {};
    value.launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING;
    uint32_t launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING + 1U;
    streamObj->SetBindFlag(true);
    EXPECT_EQ(
        rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(StreamLaunchManager::GetLaunchBlockingMode(streamObj, &launchBlockingMode), RT_ERROR_NONE);
    EXPECT_EQ(launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV);

    streamObj->SetBindFlag(false);
    const uint32_t originalFlags = streamObj->flags_;
    const std::array<uint32_t, 4U> unsupportedFlags = {
        RT_STREAM_PERSISTENT, RT_STREAM_AICPU, RT_STREAM_FORBIDDEN_DEFAULT, RT_STREAM_CP_PROCESS_USE};
    for (const uint32_t flags : unsupportedFlags) {
        streamObj->flags_ = flags;
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(
            rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value),
            ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        ut::ExpectErrMsgIfEnabled("EE1016", LAUNCH_BLOCKING_UNSUPPORTED_STREAM_REASON);
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(
            rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value),
            ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        ut::ExpectErrMsgIfEnabled("EE1016", LAUNCH_BLOCKING_UNSUPPORTED_STREAM_REASON);
        EXPECT_EQ(StreamLaunchManager::GetLaunchBlockingMode(streamObj, &launchBlockingMode), RT_ERROR_NONE);
        EXPECT_EQ(launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV);
    }
    streamObj->flags_ = originalFlags;

    streamObj->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    EXPECT_EQ(rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_STREAM_CAPTURED);
    EXPECT_EQ(rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_STREAM_CAPTURED);
    EXPECT_EQ(StreamLaunchManager::GetLaunchBlockingMode(streamObj, &launchBlockingMode), RT_ERROR_NONE);
    EXPECT_EQ(launchBlockingMode, RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV);

    streamObj->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamLaunchBlockingAttribute_featureNotSupport)
{
    UnsupportedLaunchBlockingChipGuard guard;

    rtStreamAttrValue_t value = {};
    value.launchBlockingMode = RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING;
    EXPECT_EQ(
        rtsStreamSetAttribute(nullptr, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    value = {};
    EXPECT_EQ(
        rtsStreamGetAttribute(nullptr, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(StreamTest, rtsStreamLaunchBlockingAttribute_destroyedStreamInvalidHandle)
{
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    ASSERT_EQ(error, RT_ERROR_NONE);

    rtStreamAttrValue_t value = {0};
    EXPECT_EQ(rtsStreamSetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(rtsStreamGetAttribute(stream, RT_STREAM_ATTR_LAUNCH_BLOCKING_MODE, &value), ACL_ERROR_RT_INVALID_HANDLE);
}

TEST_F(StreamTest, rtsStreamQuery_normal)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;

    error = rtStreamCreate(&stream, 0);
    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::StreamQuery).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtsStreamQuery(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamGetAvailableNum_normal)
{
    Runtime* const runtime = Runtime::Instance();
    ASSERT_NE(runtime, nullptr);
    const rtChipType_t originalRuntimeChipType = runtime->GetChipType();
    const rtChipType_t originalGlobalChipType = GlobalContainer::GetRtChipType();
    std::array<bool, FEATURE_MAX_VALUE> originalFeatureSet{};
    (void)GET_CHIP_FEATURE_SET(CHIP_910_B_93, originalFeatureSet);
    std::unordered_set<RtOptionalFeatureType> features;
    FillFeatureSetFromArray(originalFeatureSet, features);
    features.insert(RtOptionalFeatureType::RT_FEATURE_STREAM_GET_AVILIABLE_NUM);
    (void)DevInfoManage::Instance().RegChipFeatureSet(CHIP_910_B_93, features);
    runtime->SetChipType(CHIP_910_B_93);
    GlobalContainer::SetRtChipType(CHIP_910_B_93);

    rtError_t error;
    uint32_t avaliStrCount1;
    error = rtsStreamGetAvailableNum(&avaliStrCount1);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    runtime->SetChipType(originalRuntimeChipType);
    GlobalContainer::SetRtChipType(originalGlobalChipType);
    features.clear();
    FillFeatureSetFromArray(originalFeatureSet, features);
    (void)DevInfoManage::Instance().RegChipFeatureSet(CHIP_910_B_93, features);
}

TEST_F(StreamTest, rtsStreamSynchronize_aicpu_flag)
{
    rtError_t error;
    rtStream_t stream;
    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_AICPU);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamSynchronize(stream, -1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamSynchronize_cp_process_use_flag)
{
    rtError_t error;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(exeStream, nullptr);
    const uint32_t oldFlags = exeStream->flags_;
    exeStream->flags_ = RT_STREAM_CP_PROCESS_USE;
    error = rtsStreamSynchronize(stream, -1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    exeStream->flags_ = oldFlags;
    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamSynchronize_persistent_flag)
{
    rtError_t error;
    rtStream_t stream;
    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamSynchronize(stream, -1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamQuery_aicpu_flag)
{
    rtError_t error;
    rtStream_t stream;
    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_AICPU);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamQuery(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, rtsStreamQuery_persistent_flag)
{
    rtError_t error;
    rtStream_t stream;
    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamQuery(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_create_with_invalid_config)
{
    rtError_t error;
    rtStream_t stream;
    rtStreamCreateConfig_t config;
    rtStreamCreateAttr_t attrs[1];

    // 配置无效id
    attrs[0].id = RT_STREAM_CREATE_ATTR_MAX;
    attrs[0].value.flags = 0; // 任意值，因为属性ID未知，值不会被使用

    config.attrs = attrs;
    config.numAttrs = 1;

    error = rtsStreamCreate(&stream, &config);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(StreamTest, stream_create_with_valid_config)
{
    rtError_t error;
    rtStream_t stream;
    rtStreamCreateConfig_t config;
    rtStreamCreateAttr_t attrs[2];

    // 配置有效的FLAGS和PRIORITY
    attrs[0].id = RT_STREAM_CREATE_ATTR_FLAGS;
    attrs[0].value.flags = 8;    // 假设8是有效的FLAGS值
    attrs[1].id = RT_STREAM_CREATE_ATTR_PRIORITY;
    attrs[1].value.priority = 5; // 有效PRIORITY值

    config.attrs = attrs;
    config.numAttrs = 2;

    error = rtsStreamCreate(&stream, &config);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // 清理资源
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_create_with_priority_out_of_range)
{
    rtError_t error;
    rtStream_t stream;
    rtStreamCreateConfig_t config;
    rtStreamCreateAttr_t attrs[2];

    attrs[0].id = RT_STREAM_CREATE_ATTR_FLAGS;
    attrs[0].value.flags = 8;
    attrs[1].id = RT_STREAM_CREATE_ATTR_PRIORITY;
    attrs[1].value.priority = 8; // Out of range [0, 7]

    config.attrs = attrs;
    config.numAttrs = 2;

    error = rtsStreamCreate(&stream, &config);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, get_priority_range)
{
    rtError_t error;
    int32_t leastPriority;
    int32_t greatestPriority;

    error = rtDeviceGetStreamPriorityRange(&leastPriority, &greatestPriority);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, get_priority_range_with_nullptr)
{
    rtError_t error;
    int32_t leastPriority;
    int32_t greatestPriority;

    error = rtDeviceGetStreamPriorityRange(NULL, &greatestPriority);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDeviceGetStreamPriorityRange(&leastPriority, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDeviceGetStreamPriorityRange(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_set_attribute1)
{
    rtStream_t stream;
    rtError_t error;
    rtStreamAttrValue_t value;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    int32_t version = device->GetTschVersion();
    device->SetTschVersion(TS_VERSION_SET_STREAM_MODE);
    value.failureMode = RT_STREAM_FAILURE_MODE_CONTINUE_ON_FAILURE; // 假设这是一个有效的失败模式值

    // 创建流
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // 设置属性
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_FAILURE_MODE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    value.overflowSwitch = false; // 关闭溢出检测
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_FLOAT_OVERFLOW_CHECK, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    value.userCustomTag = 0; // 不使用自定义标签
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_USER_CUSTOM_TAG, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_MAX, &value);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_MAX, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtStreamAttrValue_t setvalue;
    setvalue = {0};
    setvalue.streamPriority = 8; // 修改流优先级的值
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_PRIORITY, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // 销毁流
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    device->SetTschVersion(version);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, stream_get_attribute1)
{
    rtError_t error;
    rtStreamAttrValue_t setvalue;
    rtStreamAttrValue_t stmModeRet;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    int32_t version = device->GetTschVersion();
    device->SetTschVersion(TS_VERSION_SET_STREAM_MODE);

    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(true));

    Stream* stream = nullptr;
    error = rtsStreamGetAttribute(stream, RT_STREAM_ATTR_MAX, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtsStreamGetAttribute(nullptr, RT_STREAM_ATTR_MAX, &stmModeRet);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtStream_t stm;
    error = rtStreamCreate(&stm, 0);
    stream = rt_ut::UnwrapOrNull<Stream>(stm);

    setvalue.failureMode = RT_STREAM_FAILURE_MODE_CONTINUE_ON_FAILURE; // 假设这是一个有效的失败模式值
    error = rtsStreamSetAttribute(stm, RT_STREAM_ATTR_FAILURE_MODE, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamGetAttribute(stm, RT_STREAM_ATTR_FAILURE_MODE, &stmModeRet);
    EXPECT_EQ(stmModeRet.failureMode, RT_STREAM_FAILURE_MODE_CONTINUE_ON_FAILURE);

    setvalue = {0};
    setvalue.overflowSwitch = true; // 关闭溢出检测
    error = rtsStreamSetAttribute(stm, RT_STREAM_ATTR_FLOAT_OVERFLOW_CHECK, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stmModeRet = {0};
    error = rtsStreamGetAttribute(stm, RT_STREAM_ATTR_FLOAT_OVERFLOW_CHECK, &stmModeRet);
    EXPECT_EQ(stmModeRet.overflowSwitch, true);

    setvalue = {0};
    setvalue.userCustomTag = 0; // 关闭溢出检测
    error = rtsStreamSetAttribute(stm, RT_STREAM_ATTR_USER_CUSTOM_TAG, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stmModeRet = {0};
    error = rtsStreamGetAttribute(stm, RT_STREAM_ATTR_USER_CUSTOM_TAG, &stmModeRet);
    EXPECT_EQ(stmModeRet.userCustomTag, 0);

    setvalue = {0};
    setvalue.streamPriority = 2; // 修改流优先级的值
    error = rtsStreamSetAttribute(stm, RT_STREAM_ATTR_PRIORITY, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stmModeRet = {0};
    error = rtsStreamGetAttribute(stm, RT_STREAM_ATTR_PRIORITY, &stmModeRet);
    EXPECT_EQ(stmModeRet.streamPriority, 0);

    error = rtStreamDestroy(stm);
    device->SetTschVersion(version);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, stream_set_priority_updates_cached_priority_on_success)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0U), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    Driver* const driver = stream->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::SetStreamPriorityValue)
        .expects(once())
        .with(mockcpp::eq(stream), mockcpp::eq(5U))
        .will(returnValue(RT_ERROR_NONE));

    rtStreamAttrValue_t value = {};
    value.streamPriority = 5U;
    EXPECT_EQ(rtsStreamSetAttribute(streamHandle, RT_STREAM_ATTR_PRIORITY, &value), RT_ERROR_NONE);
    EXPECT_EQ(stream->GetPriority(), 5U);

    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_set_priority_keeps_cached_priority_on_failure)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0U), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    stream->SetPriority(5U);

    Driver* const driver = stream->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::SetStreamPriorityValue)
        .expects(once())
        .with(mockcpp::eq(stream), mockcpp::eq(3U))
        .will(returnValue(RT_ERROR_DRV_ERR));

    rtStreamAttrValue_t value = {};
    value.streamPriority = 3U;
    EXPECT_NE(rtsStreamSetAttribute(streamHandle, RT_STREAM_ATTR_PRIORITY, &value), RT_ERROR_NONE);
    EXPECT_EQ(stream->GetPriority(), 5U);

    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

TEST_F(StreamTest, stream_update_stream_sqcq)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    StreamSqCqManage manage(nullptr);
    std::shared_ptr<RawDevice> dev = std::make_shared<RawDevice>(0);
    dev->Init();
    manage.device_ = dev.get();
    Stream* streamPtr = rt_ut::UnwrapOrNull<Stream>(stream);
    manage.UpdateStreamSqCq(streamPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    streamPtr->SetSqBaseAddr(1);
    MOCKER_CPP_VIRTUAL((NpuDriver*)(dev->Driver_()), &NpuDriver::GetSqAddrInfo)
        .stubs()
        .will(returnValue((int32_t)RT_ERROR_NONE));
    manage.UpdateStreamSqCq(streamPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsStreamDestroy(stream, 0x0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamTest, StreamSetupCreateRecycleListTest)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream = new Stream(device, 0);

    MOCKER_CPP(&StreamSqCqManage::AllocStreamSqCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::AllocLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
    stream->isSupportASyncRecycle_ = true;
    stream->isHasPcieBar_ = true;
    ((Runtime*)Runtime::Instance())->disableThread_ = false;
    MOCKER_CPP(&Stream::SubmitCreateStreamTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t ret = stream->Setup();
    ASSERT_EQ(ret, RT_ERROR_INVALID_VALUE);

    delete stream;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, Test_CreateStreamAndGet)
{
    rtError_t error;
    RawDevice* device = (RawDevice*)((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);

    MOCKER_CPP(&StreamSqCqManage::AllocStreamSqCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::AllocLogicCq).stubs().will(returnValue(RT_ERROR_NONE));

    // stream create
    rtStream_t streamTest;
    error = rtStreamCreateWithFlags(&streamTest, 0, RT_STREAM_CP_PROCESS_USE);
    EXPECT_NE(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, public_queue)
{
    RawDevice* device = (RawDevice*)((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);

    Stream stream(device, 0);
    uint16_t delTaskPos;
    uint16_t endRecyclePos = 10;
    TaskInfo workTask = {};
    stream.finishTaskId_ = 10;
    EXPECT_EQ(stream.StarsGetPublicTaskHead(&workTask, true, endRecyclePos, &delTaskPos), RT_ERROR_STREAM_EMPTY);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(StreamTest, rtsLaunchHostFunc00)
{
    rtError_t error;
    Stream streamObj(static_cast<Device*>(nullptr), 0U);
    InitEmbeddedInnerHandle<Stream>(&streamObj);
    rtStream_t stream = ExportEmbeddedHandle<rtStream_t>(&streamObj);
    ASSERT_NE(stream, nullptr);

    Api* const api = Api::Instance();
    ASSERT_NE(api, nullptr);
    MOCKER_CPP_VIRTUAL(api, &Api::LaunchHostFunc)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), eq(true))
        .will(returnValue(RT_ERROR_NONE));

    error = rtsLaunchHostFunc(stream, ApiTest_Stream_Cb, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLaunchHostFunc(NULL, ApiTest_Stream_Cb, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(StreamTest, SendFlipTaskWithStreamId_SuccessPath)
{
    RawDevice* stubDevice = new RawDevice(0);
    rtError_t error = stubDevice->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;
    stream->device_ = stubDevice;
    Stream* ctrlStream = new Stream((Device*)stubDevice, 0);
    ctrlStream->streamId_ = 2;
    ctrlStream->device_ = stubDevice;
    TaskInfo flipTask = {};
    TaskInfo* flipTaskPtr = &flipTask;
    flipTask.type = TS_TASK_TYPE_FLIP;
    flipTask.stream = ctrlStream;
    Runtime::Instance()->SetTrackProfFlag(true);
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::GetCtrlStream)
        .stubs()
        .with(mockcpp::any())
        .will(returnValue(ctrlStream));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(flipTaskPtr));
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::SubmitTask)
        .stubs()
        .with(mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(ctrlStream, &Stream::Synchronize)
        .stubs()
        .with(mockcpp::eq(false), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    stream->SetTaskIdFlipNum(10U);
    stream->SetSoftWareSqEnable();
    rtError_t ret = SendFlipTaskWithStreamId(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(flipTaskPtr->type, TS_TASK_TYPE_FLIP);
    EXPECT_EQ(flipTaskPtr->u.flipTask.streamId, static_cast<uint16_t>(stream->Id_()));
    EXPECT_EQ(flipTaskPtr->u.flipTask.subType, 1U);
    Runtime::Instance()->SetTrackProfFlag(false); // 恢复默认值
    DELETE_O(stream);
    DELETE_O(ctrlStream);
    DELETE_O(stubDevice);
    GlobalMockObject::verify();
}

TEST_F(StreamTest, SendFlipTaskWithStreamId_GateCond2_TsNotSupport)
{
    RawDevice* stubDevice = new RawDevice(0);
    rtError_t error = stubDevice->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;
    stream->device_ = stubDevice;
    Runtime::Instance()->SetTrackProfFlag(true);
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(false));
    rtError_t ret = SendFlipTaskWithStreamId(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Runtime::Instance()->SetTrackProfFlag(false);
    DELETE_O(stream);
    DELETE_O(stubDevice);
    GlobalMockObject::verify();
}

TEST_F(StreamTest, SendFlipTaskWithStreamId_CtrlStreamNull)
{
    RawDevice* stubDevice = new RawDevice(0);
    rtError_t error = stubDevice->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;
    stream->device_ = stubDevice;
    Runtime::Instance()->SetTrackProfFlag(true);
    StreamCapture* const streamCapture = StreamCapture::GetOrCreate(stream);
    ASSERT_NE(streamCapture, nullptr);
    streamCapture->SetCacheOpInfoSwitch(1U);
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::GetCtrlStream)
        .stubs()
        .with(mockcpp::any())
        .will(returnValue(static_cast<Stream*>(nullptr)));
    stream->SetSoftWareSqEnable();
    rtError_t ret = SendFlipTaskWithStreamId(stream);
    EXPECT_EQ(ret, RT_ERROR_STREAM_NULL);
    Runtime::Instance()->SetTrackProfFlag(false);
    DELETE_O(stream);
    DELETE_O(stubDevice);
    GlobalMockObject::verify();
}

TEST_F(StreamTest, SendFlipTaskWithStreamId_AllocTaskFail)
{
    RawDevice* stubDevice = new RawDevice(0);
    rtError_t error = stubDevice->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream((Device*)stubDevice, 0);
    stream->streamId_ = 1;
    stream->device_ = stubDevice;
    Stream* ctrlStream = new Stream((Device*)stubDevice, 0);
    ctrlStream->streamId_ = 2;
    ctrlStream->device_ = stubDevice;
    Runtime::Instance()->SetTrackProfFlag(true);
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(stubDevice, &RawDevice::GetCtrlStream)
        .stubs()
        .with(mockcpp::any())
        .will(returnValue(ctrlStream));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(RT_ERROR_TASK_NOT_SUPPORT), mockcpp::any(), mockcpp::any())
        .will(returnValue(static_cast<TaskInfo*>(nullptr)));
    stream->SetSoftWareSqEnable();
    rtError_t ret = SendFlipTaskWithStreamId(stream);
    EXPECT_NE(ret, RT_ERROR_NONE);
    Runtime::Instance()->SetTrackProfFlag(false);
    DELETE_O(stream);
    DELETE_O(ctrlStream);
    DELETE_O(stubDevice);
    GlobalMockObject::verify();
}
TEST_F(StreamTest, recycle_model_delay_recycle_task_cannot_find_task)
{
    RawDevice* device = new RawDevice(0);
    EXPECT_EQ(device->Init(), RT_ERROR_NONE);

    Stream* stream = new Stream(device, 0);
    EXPECT_EQ(stream->Setup(), RT_ERROR_NONE);
    stream->SetBindFlag(true);
    stream->streamId_ = 1;

    stream->delayRecycleTaskid_.push_back(100);

    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue((TaskInfo*)nullptr));

    stream->RecycleModelDelayRecycleTask();

    EXPECT_EQ(stream->TearDown(), RT_ERROR_NONE);
    delete stream;
    EXPECT_EQ(device->Stop(), RT_ERROR_NONE);
    delete device;
}

TEST_F(StreamTest, ShmCqInitVirtualCqNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::VirtualCqAllocate).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    {
        ShmCq shmCq;
        EXPECT_EQ(shmCq.Init(device), RT_ERROR_DRV_NO_RESOURCES);
    }

    delete device;
}

TEST_F(StreamTest, DvppGrpSetupLogicCqNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqAllocateV2).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    {
        DvppGrp grp(device, 0U);
        EXPECT_EQ(grp.Setup(), RT_ERROR_DRV_NO_RESOURCES);
    }

    delete device;
}

TEST_F(StreamTest, StreamSetupAllocSqCqNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    Stream* stream = new Stream(device, 0U);
    int32_t streamId = 1;
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdAlloc)
        .stubs()
        .with(outBoundP(&streamId, sizeof(streamId)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdFree).stubs().will(returnValue(RT_ERROR_NONE));
    void* executedTimes = reinterpret_cast<void*>(0x1000);
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&executedTimes, sizeof(executedTimes)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::NormalSqCqAllocate).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    EXPECT_EQ(stream->Setup(), RT_ERROR_DRV_NO_RESOURCES);

    delete stream;
    delete device;
}

TEST_F(StreamTest, FreeStreamIdReturnsRuntimeManagedId)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    std::unique_ptr<ResourceIdAllocator> allocator(CreateResourceIdAllocator());
    ASSERT_NE(allocator, nullptr);
    ASSERT_EQ(allocator->Init(4U, 4U), RT_ERROR_NONE);
    const int32_t streamId = allocator->AllocStreamId();
    ASSERT_GE(streamId, 0);

    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::GetResourceIdAllocator).stubs().will(returnValue(allocator.get()));

    Stream stream(device, 0U);
    stream.streamId_ = streamId;
    stream.SetSoftWareSqEnable();
    stream.SetIdAllocByRuntimeFlag(true);
    stream.FreeStreamId();

    EXPECT_EQ(allocator->AllocStreamId(), streamId);
    stream.streamId_ = -1;
    stream.device_ = nullptr;
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

TEST_F(StreamTest, FreeStreamIdPreservesDriverManagedRelease)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    std::unique_ptr<ResourceIdAllocator> allocator(CreateResourceIdAllocator());
    ASSERT_NE(allocator, nullptr);
    ASSERT_EQ(allocator->Init(4U, 4U), RT_ERROR_NONE);
    const int32_t streamId = allocator->AllocStreamId();
    ASSERT_GE(streamId, 0);

    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID))
        .will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::StreamIdFree)
        .expects(once())
        .with(eq(streamId), eq(device->Id_()), eq(device->DevGetTsId()), eq(0U))
        .will(returnValue(RT_ERROR_NONE));

    Stream stream(device, 0U);
    stream.streamId_ = streamId;
    stream.SetSoftWareSqEnable();
    stream.FreeStreamId();

    EXPECT_NE(allocator->AllocStreamId(), streamId);
    stream.streamId_ = -1;
    stream.device_ = nullptr;
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

TEST_F(StreamTest, FreeStreamIdHandlesNullRuntimeAllocator)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    Device* const device = runtime->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);

    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::GetResourceIdAllocator)
        .stubs()
        .will(returnValue(static_cast<ResourceIdAllocator*>(nullptr)));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::StreamIdFree).expects(never());

    Stream stream(device, 0U);
    stream.streamId_ = 1;
    stream.SetSoftWareSqEnable();
    stream.SetIdAllocByRuntimeFlag(true);
    stream.FreeStreamId();

    stream.streamId_ = -1;
    stream.device_ = nullptr;
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    runtime->DeviceRelease(device);
}

TEST_F(StreamTest, CoprocessorStreamSetupStreamIdNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdAlloc).stubs().will(returnValue(RT_ERROR_DRV_NO_STREAM_RESOURCES));

    {
        CoprocessorStream stream(device, 0U, 0U);
        EXPECT_EQ(stream.Setup(), RT_ERROR_DRV_NO_STREAM_RESOURCES);
        device->GetStreamSqCqManage()->DelStreamIdToStream(static_cast<uint32_t>(stream.streamId_));
    }

    delete device;
}

TEST_F(StreamTest, CoprocessorStreamSetupAllocSqCqNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    int32_t streamId = 1;
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdAlloc)
        .stubs()
        .with(outBoundP(&streamId, sizeof(streamId)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::NormalSqCqAllocate).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    {
        CoprocessorStream stream(device, 0U, 0U);
        EXPECT_EQ(stream.Setup(), RT_ERROR_DRV_NO_RESOURCES);
    }

    delete device;
}

TEST_F(StreamTest, CoprocessorStreamSetupRetryAllocSqCqSuccess)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    int32_t streamId = 1;
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdAlloc)
        .stubs()
        .with(outBoundP(&streamId, sizeof(streamId)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdFree).stubs().will(returnValue(RT_ERROR_NONE));

    DeviceSqCqPool* sqCqPool = device->GetDeviceSqCqManage();
    sqCqPool->PreAllocSqCq();
    ASSERT_EQ(sqCqPool->GetSqCqPoolFreeResNum(), 1U);
    MOCKER_CPP(&StreamSqCqManage::AllocStreamSqCq)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_DRV_NO_RESOURCES))
        .then(returnValue(RT_ERROR_NONE));

    {
        CoprocessorStream stream(device, 0U, 0U);
        EXPECT_EQ(stream.Setup(), RT_ERROR_NONE);
        EXPECT_EQ(sqCqPool->GetSqCqPoolFreeResNum(), 0U);
    }

    GlobalMockObject::verify();
    delete device;
}

TEST_F(StreamTest, AllocStreamIdForAutoSplitNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdAlloc).stubs().will(returnValue(RT_ERROR_DRV_NO_STREAM_RESOURCES));

    {
        Stream stream(device, 0U);
        EXPECT_EQ(stream.AllocStreamIdForAutoSplit(), RT_ERROR_DRV_NO_STREAM_RESOURCES);
        device->GetStreamSqCqManage()->DelStreamIdToStream(static_cast<uint32_t>(stream.streamId_));
    }

    delete device;
}

TEST_F(StreamTest, SetupForAutoSplitAllocStreamIdErrors)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdAlloc)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_NO_STREAM_RESOURCES))
        .then(returnValue(RT_ERROR_INVALID_VALUE));

    {
        Stream stream(device, 0U);
        EXPECT_EQ(stream.SetupForAutoSplit(), RT_ERROR_DRV_NO_STREAM_RESOURCES);
        device->GetStreamSqCqManage()->DelStreamIdToStream(static_cast<uint32_t>(stream.streamId_));
    }
    {
        Stream stream(device, 0U);
        EXPECT_EQ(stream.SetupForAutoSplit(), RT_ERROR_INVALID_VALUE);
        device->GetStreamSqCqManage()->DelStreamIdToStream(static_cast<uint32_t>(stream.streamId_));
    }

    delete device;
}

TEST_F(StreamTest, AllocSqCqForAutoSplitWithRetryNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::NormalSqCqAllocate).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    {
        Stream stream(device, 0U);
        EXPECT_EQ(stream.AllocSqCqForAutoSplitWithRetry(), RT_ERROR_DRV_NO_RESOURCES);
    }

    delete device;
}

static rtError_t CheckAutoSplitSqCqPriority(
    Driver* const, const uint32_t, const uint32_t, const uint32_t, uint32_t* const, uint32_t* const,
    uint32_t* const info, const uint32_t len, uint32_t* const, const uint32_t, const int32_t, const uint32_t)
{
    EXPECT_NE(info, nullptr);
    EXPECT_GE(len, sizeof(rtStreamAllocInfo_t));
    if ((info != nullptr) && (len >= sizeof(rtStreamAllocInfo_t))) {
        EXPECT_EQ(reinterpret_cast<const rtStreamAllocInfo_t*>(info)->priority, 5U);
    }
    return RT_ERROR_DRV_NO_RESOURCES;
}

TEST_F(StreamTest, AutoSplitSqCqUsesStreamPriority)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::NormalSqCqAllocate).stubs().will(invoke(CheckAutoSplitSqCqPriority));

    {
        Stream stream(device, 5U);
        EXPECT_EQ(stream.AllocSqCqForAutoSplitWithRetry(), RT_ERROR_DRV_NO_RESOURCES);
    }

    delete device;
}

TEST_F(StreamTest, StreamSqCqManageAllocLogicCqNoResource)
{
    RawDevice* device = new RawDevice(0);
    ASSERT_EQ(device->Init(), RT_ERROR_NONE);
    Driver* driver = device->Driver_();
    uint32_t logicCqId = 0U;
    bool isFastCq = false;
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqAllocate).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqAllocateV2).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    {
        StreamSqCqManage manage(device);
        EXPECT_EQ(manage.AllocLogicCq(1U, false, logicCqId, isFastCq, false), RT_ERROR_DRV_NO_RESOURCES);
    }

    delete device;
}

TEST_F(StreamTest, PackingTaskGroup_UnsupportedTaskType_ReturnsNotSupport)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    auto taskGroup = std::make_unique<TaskGroup>();
    StreamCapture* const streamCapture = StreamCapture::GetOrCreate(stm);
    ASSERT_NE(streamCapture, nullptr);
    streamCapture->UpdateCurrentTaskGroup(taskGroup);

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_MEMCPY;
    task.typeName = "TS_TASK_TYPE_MEMCPY";

    EXPECT_EQ(stm->PackingTaskGroup(&task, 0U), RT_ERROR_TASK_NOT_SUPPORT);

    streamCapture->ResetTaskGroup();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(StreamTest, PackingTaskGroup_StreamActiveTask_Skipped)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    auto taskGroup = std::make_unique<TaskGroup>();
    StreamCapture* const streamCapture = StreamCapture::GetOrCreate(stm);
    ASSERT_NE(streamCapture, nullptr);
    streamCapture->UpdateCurrentTaskGroup(taskGroup);

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_STREAM_ACTIVE;
    task.typeName = "TS_TASK_TYPE_STREAM_ACTIVE";

    EXPECT_EQ(stm->PackingTaskGroup(&task, 0U), RT_ERROR_NONE);

    streamCapture->ResetTaskGroup();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(StreamTest, AllocTask_UnsupportedTaskTypeInUpdateMode_ReturnsNotSupport)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    auto taskGroup = std::make_unique<TaskGroup>();
    StreamCapture* const streamCapture = StreamCapture::GetOrCreate(stm);
    ASSERT_NE(streamCapture, nullptr);
    streamCapture->UpdateCurrentTaskGroup(taskGroup);
    ASSERT_EQ(stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::UPDATE), RT_ERROR_NONE);

    TaskInfo task = {};
    rtError_t errorReason = RT_ERROR_NONE;
    TaskInfo* result = stm->AllocTask(&task, TS_TASK_TYPE_MEMCPY, errorReason, 1U, UpdateTaskFlag::NOT_SUPPORT);
    EXPECT_EQ(errorReason, RT_ERROR_TASK_NOT_SUPPORT);
    EXPECT_EQ(result, nullptr);

    streamCapture->ResetTaskGroup();
    ASSERT_EQ(stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::NONE), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}
