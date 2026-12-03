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
#include <stdlib.h>

#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#define private public
#define protected public
#include "engine.hpp"
#include "event.hpp"
#include "task_res.hpp"
#include "task.hpp"
#include "ctrl_stream.hpp"
#include "coprocessor_stream.hpp"
#include "engine_stream_observer.hpp"
#include "stream_sqcq_manage.hpp"
#include "scheduler.hpp"
#include "runtime.hpp"
#include "raw_device.hpp"
#include "task_info.hpp"
#include "async_hwts_engine.hpp"
#undef private
#undef protected
#include "ffts_task.h"
#include "context.hpp"
#include "securec.h"
#include "api.hpp"
#include "npu_driver.hpp"
#include "task_submit.hpp"
#include "capture_model_utils.hpp"
#include "rt_unwrap.h"
#include "thread_local_container.hpp"
#include "capture_adapt.hpp"
#include "memory_task.h"
#include "task.hpp"
using namespace testing;
using namespace cce::runtime;

static uint16_t ind = 0;

class CloudV2StreamTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "CloudV2StreamTest start" << std::endl; }

    static void TearDownTestCase() { std::cout << "CloudV2StreamTest end" << std::endl; }

    virtual void SetUp()
    {
        (void)rtSetDevice(0);
        rtError_t error;
        Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
        EXPECT_NE(rtInstance, nullptr);

        GlobalContainer::SetHardwareSocVersion("");
        std::cout << "ut test start." << std::endl;
    }

    virtual void TearDown()
    {
        std::cout << "ut test end." << std::endl;
        ind = 0;
        GlobalMockObject::verify();
        rtDeviceReset(0);
        Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
        EXPECT_NE(rtInstance, nullptr);
    }

public:
    static Api* oldApi_;
    static rtEvent_t event_;
    static void* binHandle_;
    static char function_;
    static uint32_t binary_[32];

private:
    rtChipType_t originType;
};

Api* CloudV2StreamTest::oldApi_ = nullptr;
rtEvent_t CloudV2StreamTest::event_ = nullptr;
void* CloudV2StreamTest::binHandle_ = nullptr;
char CloudV2StreamTest::function_ = 'a';
uint32_t CloudV2StreamTest::binary_[32] = {};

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

TEST_F(CloudV2StreamTest, stream_set_attribute2)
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

    // 销毁流
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    device->SetTschVersion(version);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, stream_get_attribute2)
{
    rtError_t error;
    rtStreamAttrValue_t setvalue;
    rtStreamAttrValue_t stmModeRet;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    int32_t version = device->GetTschVersion();
    device->SetTschVersion(TS_VERSION_SET_STREAM_MODE);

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
    EXPECT_EQ(stmModeRet.overflowSwitch, 1);

    setvalue = {0};
    setvalue.userCustomTag = 0; // 关闭溢出检测
    error = rtsStreamSetAttribute(stm, RT_STREAM_ATTR_USER_CUSTOM_TAG, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stmModeRet = {0};
    error = rtsStreamGetAttribute(stm, RT_STREAM_ATTR_USER_CUSTOM_TAG, &stmModeRet);
    EXPECT_EQ(stmModeRet.userCustomTag, 0);

    error = rtStreamDestroy(stm);
    device->SetTschVersion(version);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, rtsLaunchHostFunc01)
{
    rtError_t error;
    rtStream_t stream;
    uint32_t cqId = 0;
    uint32_t sqId = 0;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLaunchHostFunc(stream, ApiTest_Stream_Cb, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLaunchHostFunc(stream, ApiTest_Stream_Cb, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(stream);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StreamTest, Query_test)
{
    std::unique_ptr<RawDevice> device = std::make_unique<RawDevice>(0);
    device->Init();
    std::unique_ptr<Stream> stream = std::make_unique<Stream>(device.get(), 0);

    rtChipType_t oldChipType = device->chipType_;
    uint16_t sqHead = 0U;
    uint16_t sqTail = 1U;
    device->chipType_ = CHIP_910_B_93;
    rtError_t ret = stream->Query();
    EXPECT_NE(ret, RT_ERROR_NONE);

    device->chipType_ = oldChipType;
    GlobalMockObject::verify();
}

TEST_F(CloudV2StreamTest, QueryUsesHostTailWhileHardwareTailIsStale)
{
    auto* const runtime = const_cast<Runtime*>(Runtime::Instance());
    auto* const device = runtime->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { runtime->DeviceRelease(device); });
    ASSERT_TRUE(device->IsStarsPlatform());

    const bool disableThread = runtime->GetDisableThread();
    runtime->SetDisableThread(true);
    const ScopeGuard restoreMode([&]() { runtime->SetDisableThread(disableThread); });
    Stream stream(device, 0U);
    stream.sqId_ = 1U;
    uint16_t submittedPos = 1U;
    stream.taskPosTail_.Set(submittedPos);

    // Immediately after submission, the hardware head and tail can both still be 0.
    // The Host tail must be captured before sampling the hardware head.
    MOCKER_CPP_VIRTUAL(&stream, &Stream::GetTaskPosTail)
        .expects(once())
        .will(returnValue(static_cast<uint32_t>(submittedPos)))
        .id("query_host_tail");
    uint16_t staleHead = 0U;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqHead)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(stream.GetSqId()), outBound(staleHead), mockcpp::any())
        .after("query_host_tail")
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqTail).expects(never());
    EXPECT_EQ(stream.Query(), RT_ERROR_STREAM_NOT_COMPLETE);
    GlobalMockObject::verify();

    // Once the head reaches the submitted position, the hardware tail is still irrelevant.
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqHead)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(stream.GetSqId()), outBound(submittedPos), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqTail).expects(never());
    EXPECT_EQ(stream.Query(), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CloudV2StreamTest, QueryWaitsForHardwareHeadToWrap)
{
    auto* const runtime = const_cast<Runtime*>(Runtime::Instance());
    auto* const device = runtime->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { runtime->DeviceRelease(device); });
    ASSERT_TRUE(device->IsStarsPlatform());

    const bool disableThread = runtime->GetDisableThread();
    runtime->SetDisableThread(true);
    const ScopeGuard restoreMode([&]() { runtime->SetDisableThread(disableThread); });
    Stream stream(device, 0U);
    stream.sqId_ = 1U;
    ASSERT_GT(stream.GetSqDepth(), 1U);

    // The Host tail has wrapped; the last SQE is pending until the hardware head wraps too.
    stream.taskPosTail_.Set(0U);
    uint16_t hardwareHead = static_cast<uint16_t>(stream.GetSqDepth() - 1U);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqHead)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(stream.GetSqId()), outBound(hardwareHead), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqTail).expects(never());
    EXPECT_EQ(stream.Query(), RT_ERROR_STREAM_NOT_COMPLETE);
    GlobalMockObject::verify();

    hardwareHead = 0U;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqHead)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(stream.GetSqId()), outBound(hardwareHead), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqTail).expects(never());
    EXPECT_EQ(stream.Query(), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CloudV2StreamTest, QuerySelectsTailByPersistentFlag)
{
    auto* const runtime = const_cast<Runtime*>(Runtime::Instance());
    auto* const device = runtime->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { runtime->DeviceRelease(device); });
    ASSERT_TRUE(device->IsStarsPlatform());

    const bool disableThread = runtime->GetDisableThread();
    runtime->SetDisableThread(true);
    const ScopeGuard restoreMode([&]() { runtime->SetDisableThread(disableThread); });
    Stream modelStream(device, 0U, RT_STREAM_PERSISTENT);
    modelStream.sqId_ = 1U;
    modelStream.taskPosTail_.Set(1U);

    uint16_t hardwarePos = 0U;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqHead)
        .expects(exactly(3))
        .with(mockcpp::any(), mockcpp::any(), eq(modelStream.GetSqId()), outBound(hardwarePos), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqTail)
        .expects(exactly(3))
        .with(mockcpp::any(), mockcpp::any(), eq(modelStream.GetSqId()), outBound(hardwarePos))
        .will(returnValue(RT_ERROR_NONE));

    // The creation flag selects the hardware tail even before the first binding.
    EXPECT_EQ(modelStream.Query(), RT_ERROR_NONE);
    modelStream.SetBindFlag(true);
    EXPECT_EQ(modelStream.Query(), RT_ERROR_NONE);
    modelStream.SetBindFlag(false);
    EXPECT_EQ(modelStream.Query(), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CloudV2StreamTest, TestIsTaskLimitedWithTaskFinished)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    Stream stream(device, 0);
    stream.waitTaskList_.push_back(512);
    TaskInfo task = {};
    stream.SynchronizeDelayTime(0, 2);
    bool ret = stream.IsTaskLimited(&task);
    ASSERT_EQ(ret, false);
}

TEST_F(CloudV2StreamTest, TestIsTaskLimitedWithTaskTypeUnexpected)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    Stream stream(device, 0);
    stream.waitTaskList_.push_back(512);
    TaskInfo aicoreTask = {};
    aicoreTask.type = TS_TASK_TYPE_KERNEL_AICORE;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&aicoreTask));
    TaskInfo task = {};
    bool ret = stream.IsTaskLimited(&task);
    ASSERT_EQ(ret, false);
}

TEST_F(CloudV2StreamTest, EngineStreamObserver_TaskSubmited)
{
    std::shared_ptr<RawDevice> device = std::make_shared<RawDevice>(0);
    MOCKER_CPP_VIRTUAL(device.get(), &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));
    device->Init();
    std::shared_ptr<Stream> stream = std::make_shared<Stream>(device.get(), 0);
    stream->SetNeedSubmitTask(true);
    std::shared_ptr<Model> model = std::make_shared<Model>();
    stream->SetModel(model.get());
    TaskInfo task = {0};
    task.stream = stream.get();

    std::shared_ptr<EngineStreamObserver> streamObserver = std::make_shared<EngineStreamObserver>();
    EXPECT_EQ(stream->GetPendingNum(), 0);
    streamObserver->TaskSubmited(device.get(), &task);
    EXPECT_EQ(stream->GetPendingNum(), 1);
}

TEST_F(CloudV2StreamTest, rtGetAvailStreamNum)
{
    rtError_t error;
    uint32_t avaliStrCount;

    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtGetAvailStreamNum(RT_HUGE_STREAM, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetAvailStreamNum(RT_HUGE_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halResourceInfoQuery).stubs().will(returnValue(code));
    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2StreamTest, GetCurrentRunningTaskInfo_01)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    rtStream_t stm;
    rtError_t error = rtStreamCreate(&stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(stm);

    ASSERT_NE(stream, nullptr);
    ASSERT_NE(stream->posToTaskIdMap_, nullptr);
    (void)memset_s(
        stream->posToTaskIdMap_, stream->posToTaskIdMapSize_ * sizeof(uint16_t), 0xFF,
        stream->posToTaskIdMapSize_ * sizeof(uint16_t));
    MOCKER_CPP(&Stream::IsSoftwareSqEnable).stubs().will(returnValue(true));
    uint16_t taskId = 0U;
    tsTaskType_t taskType = TS_TASK_TYPE_RESERVED;
    const char_t* taskTypeName = nullptr;
    stream->GetCurrentRunningTaskInfo(taskId, taskType, taskTypeName);

    EXPECT_EQ(taskId, MAX_UINT16_NUM);
    EXPECT_EQ(taskType, TS_TASK_TYPE_RESERVED);

    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stm), RT_ERROR_NONE);
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, GetCurrentRunningTaskInfo_02)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    rtStream_t stm;
    rtError_t error = rtStreamCreate(&stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(stm);

    ASSERT_NE(stream, nullptr);
    ASSERT_NE(stream->posToTaskIdMap_, nullptr);
    stream->taskHead_ = 0U;
    (void)memset_s(
        stream->posToTaskIdMap_, stream->posToTaskIdMapSize_ * sizeof(uint16_t), 0xFF,
        stream->posToTaskIdMapSize_ * sizeof(uint16_t));
    MOCKER_CPP(&Stream::IsSoftwareSqEnable).stubs().will(returnValue(true));
    uint16_t taskId = 0U;
    tsTaskType_t taskType = TS_TASK_TYPE_RESERVED;
    const char_t* taskTypeName = nullptr;
    stream->GetCurrentRunningTaskInfo(taskId, taskType, taskTypeName);

    EXPECT_EQ(taskId, MAX_UINT16_NUM);
    EXPECT_EQ(taskType, TS_TASK_TYPE_RESERVED);

    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stm), RT_ERROR_NONE);
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, GetCurrentRunningTaskInfo_03)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    rtStream_t stm;
    rtError_t error = rtStreamCreate(&stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(stm);

    ASSERT_NE(stream, nullptr);
    ASSERT_NE(stream->posToTaskIdMap_, nullptr);
    stream->taskHead_ = 0U;
    (void)memset_s(
        stream->posToTaskIdMap_, stream->posToTaskIdMapSize_ * sizeof(uint16_t), 0U,
        stream->posToTaskIdMapSize_ * sizeof(uint16_t));
    MOCKER_CPP(&Device::IsDavidPlatform).stubs().will(returnValue(true));
    MOCKER_CPP(&Stream::IsSoftwareSqEnable).stubs().will(returnValue(false));
    MOCKER_CPP(&Stream::IsAutoSplitSq).stubs().will(returnValue(false));
    uint16_t taskId = 0U;
    tsTaskType_t taskType = TS_TASK_TYPE_RESERVED;
    const char_t* taskTypeName = nullptr;
    tagTaskInfoStru mockTaskInfo = {};
    mockTaskInfo.typeName = "KERNEL_AICORE";
    mockTaskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    MOCKER_CPP_VIRTUAL(stream->taskResMang_, &TaskResManage::GetTaskInfo).stubs().will(returnValue(&mockTaskInfo));

    stream->GetCurrentRunningTaskInfo(taskId, taskType, taskTypeName);
    EXPECT_EQ(taskId, 0U);
    EXPECT_EQ(taskType, TS_TASK_TYPE_KERNEL_AICORE);

    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stm), RT_ERROR_NONE);
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, NeedUpdateMemcpyTaskInfoForSnapshot_1D_NotOnlineMode_Skip)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.stream = stream;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_OFFLINE));

    EXPECT_FALSE(NeedUpdateMemcpyTaskInfoForSnapshot(&taskInfo));

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, UpdateMemcpyTaskInfoForSnapshot_1D_MemConvertAddrSuccess)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.stream = stream;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.src = reinterpret_cast<void*>(0x1000);
    taskInfo.u.memcpyAsyncTaskInfo.desPtr = reinterpret_cast<void*>(0x2000);
    taskInfo.u.memcpyAsyncTaskInfo.copySize = 512;
    taskInfo.u.memcpyAsyncTaskInfo.size = 512;
    taskInfo.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemConvertAddr).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = UpdateMemcpyTaskInfoForSnapshot(&taskInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, UpdateMemcpyTaskInfoForSnapshot_2D_MemCopy2DFailed)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.stream = stream;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    taskInfo.u.memcpyAsyncTaskInfo.dstPitch = 256;
    taskInfo.u.memcpyAsyncTaskInfo.srcPitch = 256;
    taskInfo.u.memcpyAsyncTaskInfo.width = 128;
    taskInfo.u.memcpyAsyncTaskInfo.height = 2;
    taskInfo.u.memcpyAsyncTaskInfo.fixedSize = 256;
    taskInfo.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_HOST_TO_DEVICE;

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopy2D).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    rtError_t error = UpdateMemcpyTaskInfoForSnapshot(&taskInfo);
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, StreamUpdateSnapShotSqe_RoutingToSoftwareSq)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    stream->SetSoftWareSqEnable();
    MOCKER_CPP(&Stream::UpdateHostSqeForSnapshot).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = stream->UpdateSnapShotSqe();
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, StreamUpdateSnapShotSqe_RoutingToDeviceSq)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    MOCKER_CPP(&Stream::UpdateDeviceSqeForSnapshot).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = stream->UpdateSnapShotSqe();
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, StreamUpdateHostSqeForSnapshot_EmptyTaskList)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    rtError_t error = stream->UpdateHostSqeForSnapshot();
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, StreamUpdateSnapShotSqe_RoutingToSoftwareSq_EmptyList)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    stream->SetSoftWareSqEnable();

    rtError_t error = stream->UpdateSnapShotSqe();
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, StreamUpdateSnapShotSqe_RoutingToDeviceSq_EmptyList)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    MOCKER_CPP(&Stream::UpdateDeviceSqeForSnapshot).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = stream->UpdateSnapShotSqe();
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, ReBuildDriverStreamResource_RebindSoftwareSqLogicCqSuccess)
{
    Runtime* rtInstance = Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 3U);
    ASSERT_NE(stream, nullptr);
    stream->streamId_ = 17;
    stream->SetLogicalCqId(23U);
    stream->SetSoftWareSqEnable();

    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdReservedFree)
        .expects(once())
        .with(eq(17), eq(device->Id_()), eq(device->DevGetTsId()))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::ReAllocResourceId)
        .expects(once())
        .with(eq(device->Id_()), eq(device->DevGetTsId()), eq(3U), eq(17U), eq(DRV_STREAM_ID), eq(0U))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqAllocateV2).expects(never());
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq)
        .expects(once())
        .with(eq(device->Id_()), eq(device->DevGetTsId()), eq(17U), eq(23U), eq(0U))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(stream->ReBuildDriverStreamResource(), RT_ERROR_NONE);

    GlobalMockObject::verify();
    stream->device_ = nullptr;
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, ReBuildDriverStreamResource_LogicCqBindFailed)
{
    Runtime* rtInstance = Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0U);
    ASSERT_NE(stream, nullptr);
    stream->streamId_ = 17;
    stream->SetLogicalCqId(23U);
    stream->SetSoftWareSqEnable();

    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdReservedFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::ReAllocResourceId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqAllocateV2).expects(never());
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq).expects(once()).will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    EXPECT_EQ(stream->ReBuildDriverStreamResource(), RT_ERROR_DRV_NOT_SUPPORT);

    GlobalMockObject::verify();
    stream->device_ = nullptr;
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, ReBuildDriverStreamResource_NonSoftwareSqSkipsLogicCqRestore)
{
    Runtime* rtInstance = Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0U);
    ASSERT_NE(stream, nullptr);
    stream->streamId_ = 17;
    stream->SetLogicalCqId(23U);

    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdReservedFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::ReAllocResourceId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqAllocateV2).expects(never());
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq).expects(never());

    EXPECT_EQ(stream->ReBuildDriverStreamResource(), RT_ERROR_NONE);

    GlobalMockObject::verify();
    stream->device_ = nullptr;
    delete stream;
    rtInstance->DeviceRelease(device);
}

TEST_F(CloudV2StreamTest, ReBuildDriverStreamResource_UnassignedLogicCqSkipsRebind)
{
    Runtime* rtInstance = Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stream = new Stream(device, 0U);
    ASSERT_NE(stream, nullptr);
    stream->streamId_ = 17;
    stream->SetSoftWareSqEnable();

    Driver* driver = device->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamIdReservedFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::ReAllocResourceId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqAllocateV2).expects(never());
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq).expects(never());

    EXPECT_EQ(stream->ReBuildDriverStreamResource(), RT_ERROR_NONE);

    GlobalMockObject::verify();
    stream->device_ = nullptr;
    delete stream;
    rtInstance->DeviceRelease(device);
}
