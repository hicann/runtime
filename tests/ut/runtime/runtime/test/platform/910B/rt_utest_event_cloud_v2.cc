/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <limits>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "runtime/event.h"
#define private public
#define protected public
#include "event.hpp"
#include "stars_engine.hpp"
#include "raw_device.hpp"
#include "engine.hpp"
#include "scheduler.hpp"
#include "task_info.hpp"
#include "runtime.hpp"
#include "context.hpp"
#include "npu_driver.hpp"
#include "event_task.h"
#include "notify_task.h"
#undef protected
#undef private
#include "stream_sqcq_manage.hpp"
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "../../common/rt_utest_context_reset_helper.hpp"
#include "capture_model.hpp"
using namespace testing;
using namespace cce::runtime;

namespace {
using NothrowArrayNewFunc = void* (*)(std::size_t, const std::nothrow_t&);
std::size_t eventPoolArraySize = 0U;
uint32_t eventPoolArrayFailures = 0U;

void* FailEventPoolArrayNew(std::size_t size, const std::nothrow_t&) noexcept
{
    if (size == eventPoolArraySize) {
        ++eventPoolArrayFailures;
        return nullptr;
    }
    return ::operator new[](size);
}

rtError_t AllocEventPoolId(EventPool*, int32_t* const eventId)
{
    *eventId = 17;
    return RT_ERROR_NONE;
}

void ClearEnginePending(Device* const device)
{
    if (device == nullptr) {
        return;
    }
    RawDevice* const rawDevice = static_cast<RawDevice*>(device);
    Engine* const engine = rawDevice->Engine_();
    if (engine != nullptr) {
        engine->pendingNum_.Set(0U);
    }
}
} // namespace

class EventTest910B : public testing::Test {
public:
    Device* device_ = nullptr;
    rtChipType_t oldChipType;

protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        (void)rtSetSocVersion("Ascend910B1");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        (void)rtSetDevice(0);
        ut::ClearCurrentContextStatusForReset();
        ut::ClearCurrentDefaultStreamPending();
        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    }

    virtual void TearDown()
    {
        RawDevice* rd = (RawDevice*)device_;
        while ((rd != nullptr) && rd->IsNeedFreeEventId()) {
            rd->PopNextPoolFreeEventId();
        }
        ClearEnginePending(device_);
        if (device_ != nullptr) {
            ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
            device_ = nullptr;
        }
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }
};

TEST_F(EventTest910B, eventEx)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamWaitEvent(stream, event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventSynchronize(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, SwitchToSoftwareModeFailsAfterRecord)
{
    Event event(device_, RT_EVENT_DEFAULT, nullptr);
    EXPECT_EQ(event.TrySwitchToSoftwareMode(), RT_ERROR_NONE);
    EXPECT_FALSE(event.IsHardwareMode());

    Event recorded(device_, RT_EVENT_DEFAULT, nullptr);
    recorded.SetRecord(true);
    EXPECT_NE(recorded.TrySwitchToSoftwareMode(), RT_ERROR_NONE);
    EXPECT_TRUE(recorded.IsHardwareMode());

    const rtEventState_t invalidStates[] = {RECORDING, RECORDED, static_cast<rtEventState_t>(RECORDED + 1)};
    for (const auto state : invalidStates) {
        Event eventWithInvalidState(device_, RT_EVENT_DEFAULT, nullptr);
        eventWithInvalidState.latestRecord_.state = state;
        EXPECT_EQ(eventWithInvalidState.TrySwitchToSoftwareMode(), RT_ERROR_INVALID_VALUE);
    }
}

TEST_F(EventTest910B, EndGraphNotifyWaitTaskUnInitClearsExternalWaitRetainedOwner)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard releaseStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    TaskInfo task = {};
    task.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    auto* resources = new std::vector<EventResource>;
    resources->push_back({nullptr, 0U, INVALID_EVENT_ID});
    task.u.endGraphNotifyWaitTask.externalEventsRes = resources;

    EndGraphNotifyWaitTaskUnInit(&task);

    EXPECT_EQ(task.u.endGraphNotifyWaitTask.externalEventsRes, nullptr);
}

TEST_F(EventTest910B, EndGraphNotifyWaitTaskUnInitPreservesUpdatesWithoutModel)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard releaseStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    TaskUpdateInfo updateInfo = {};
    TaskUpdateItem updateItem = {};
    updateItem.hasParams = true;
    Event* const expectedEvent = RtValueToPtr<Event*>(0x1000U);
    updateItem.launchNo = 1U;
    updateItem.u.eventRecordInfo.event = expectedEvent;
    updateInfo.updateQueue.push(updateItem);

    TaskInfo updateTask = {};
    updateTask.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    updateTask.updateInfo = &updateInfo;

    TaskInfo endGraphTask = {};
    endGraphTask.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    endGraphTask.u.endGraphNotifyWaitTask.endGraphModel = nullptr;
    endGraphTask.u.endGraphNotifyWaitTask.launchNo = 1U;
    endGraphTask.u.endGraphNotifyWaitTask.updateTask = new std::set<TaskInfo*>({&updateTask});

    EndGraphNotifyWaitTaskUnInit(&endGraphTask);

    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
    ASSERT_EQ(updateInfo.updateQueue.size(), 1U);
    EXPECT_EQ(updateInfo.updateQueue.front().u.eventRecordInfo.event, expectedEvent);
    EXPECT_EQ(updateTask.u.writeValTask.event, nullptr);
}

TEST_F(EventTest910B, EndGraphNotifyWaitCompletionReleasesRetainedEventsAndUninitIsIdempotent)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Event event(device_, RT_EVENT_DEFAULT, nullptr);
    event.SoftwareModeEnable();
    event.PublishSoftwareRecordResource(RtValueToPtr<void*>(0x12340000U), 1004, 0, 0U, 0U);
    event.EventIdCountAdd(1004);
    event.EventIdCountAdd(1004);
    event.SetRecord(true);
    event.SetHasReset(false);

    TaskInfo task = {};
    auto* resources = new std::vector<EventResource>;
    resources->push_back({&event, 0x12340000U, 1004});
    resources->push_back({&event, 0x12340000U, 1004});
    task.u.endGraphNotifyWaitTask.externalEventsRes = resources;
    CaptureModel captureModel;
    captureModel.context_ = rt_ut::UnwrapOrNull<Stream>(stream)->Context_();
    task.u.endGraphNotifyWaitTask.endGraphModel = &captureModel;
    task.u.endGraphNotifyWaitTask.isSoftwareSqCaptureModel = true;
    task.stream = rt_ut::UnwrapOrNull<Stream>(stream);

    DoCompleteSuccessForEndGraphNotifyWaitTask(&task, device_->Id_());

    EXPECT_EQ(task.u.endGraphNotifyWaitTask.externalEventsRes, nullptr);
    EXPECT_EQ(event.EventId_(), 1004);
    EXPECT_TRUE(event.idMap_.empty());
    EndGraphNotifyWaitTaskUnInit(&task);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(EventTest910B, EndGraphNotifyWaitTaskUnInitSkipsRetainedEventWhenLaunchEventAddrIsZero)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Event event(device_, RT_EVENT_DEFAULT, nullptr);
    event.isNewMode_ = true;
    event.isIdAllocFromDrv_ = true;
    event.SetEventId(1004);
    event.EventIdCountAdd(1004);

    TaskInfo task = {};
    task.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    auto* resources = new std::vector<EventResource>;
    resources->push_back({&event, 0U, 1004});
    task.u.endGraphNotifyWaitTask.externalEventsRes = resources;

    EndGraphNotifyWaitTaskUnInit(&task);

    EXPECT_EQ(task.u.endGraphNotifyWaitTask.externalEventsRes, nullptr);
    EXPECT_EQ(event.EventId_(), 1004);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(EventTest910B, reset_submitfailed_rollback)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_STREAM_FULL));

    error = rtEventReset(event, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_TASK_FULL);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    mmSleep(10);
    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, query)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventQueryStatus(event, &status);
    if (status == RT_EVENT_RECORDED) {
        EXPECT_EQ(status, RT_EVENT_RECORDED);
    } else {
        EXPECT_EQ(status, RT_EVENT_INIT);
    }

    // Consume the event task report before destroying the stream.
    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, querytest)
{
    rtError_t error;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
    stm->taskPosTail_.Set(2);
    stm->JudgeHeadTailPos(&status, 1);

    Device* dev = stm->Device_();
    stm->device_ = nullptr;
    stm->JudgeHeadTailPos(&status, 3);
    stm->device_ = dev;

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, querytest1)
{
    rtError_t error;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
    stm->taskPosTail_.Set(2);
    stm->JudgeHeadTailPos(&status, 3);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, stubDevice)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    rtContext_t ctx;
    MOCKER_CPP(&Stream::AllocExecutedTimesSvm).stubs().will(returnValue(RT_ERROR_NONE));
    rtContext_t curCtx;
    error = rtCtxGetCurrent(&curCtx);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxCreate(&ctx, RT_CTX_NORMAL_MODE, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamWaitEvent(stream, event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventSynchronize(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtCtxSetCurrent(curCtx);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(EventTest910B, QueryEventTask_TimeLine)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateWithFlag(&event, RT_EVENT_TIME_LINE);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    rtEventStatus_t status1 = RT_EVENT_RECORDED;
    MOCKER_CPP_VIRTUAL(rt_ut::UnwrapOrNull<Stream>(stream), &Stream::JudgeHeadTailPos)
        .stubs()
        .with(outBoundP(&status1, sizeof(status1)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    Device* dev = ((Runtime*)Runtime::Instance())->GetDevice(0, 0);
    MOCKER_CPP_VIRTUAL(dev, &Device::TaskReclaim).stubs().will(returnValue(RT_ERROR_NONE));

    Stream* const streamPtr = rt_ut::UnwrapOrNull<Stream>(stream);
    Event* const eventPtr = rt_ut::UnwrapOrNull<Event>(event);
    eventPtr->latestRecord_.state = RECORDING;
    eventPtr->latestRecord_.streamId = streamPtr->Id_();
    eventPtr->latestRecord_.taskId = 0;
    eventPtr->SetRecord(true);
    error = rtEventQueryStatus(event, &status);
    eventPtr->SetRecord(false);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    stm->pendingNum_.Sub(stm->pendingNum_.Value());

    MOCKER_CPP(&Engine::ProcessTask)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(true));

    Device* device = ((Runtime*)Runtime::Instance())->GetDevice(0, 0);
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(returnValue(0));

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, TestInsertToNotifierMapWithDisableThread)
{
    rtError_t error;
    rtEvent_t event;

    error = rtEventCreate(&event);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    eventObj->InsertToNotifierMap(0, 0, nullptr);
    eventObj->DeleteFromNotifierMap(0, 0);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, TestWaitForBusy)
{
    rtError_t error;
    rtEvent_t event;

    error = rtEventCreate(&event);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP(&Event::IsEventTaskEmpty).stubs().will(returnValue(false)).then(returnValue(true));
    MOCKER_CPP_VIRTUAL(eventObj, &Event::ReclaimTask).stubs().will(returnValue(RT_ERROR_END_OF_SEQUENCE));

    error = eventObj->WaitForBusy();
    EXPECT_EQ(error, RT_ERROR_END_OF_SEQUENCE);
    GlobalMockObject::verify();

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(EventTest910B, TestWaitForBusy_device_down)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamWaitEvent(stream, event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    MOCKER_CPP(&Event::IsEventTaskEmpty).stubs().will(returnValue(false)).then(returnValue(true));
    MOCKER_CPP(&Event::GetFailureStatus).stubs().will(returnValue(RT_ERROR_END_OF_SEQUENCE));

    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Device* dev = stm->Device_();
    MOCKER_CPP_VIRTUAL(dev, &Device::GetDevRunningState).stubs().will(returnValue((uint32_t)DEV_RUNNING_DOWN));
    error = eventObj->WaitForBusy();

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, TestElapsedTime)
{
    rtError_t error;
    Event event1;
    Event event2;
    float32_t timeInterval;

    RawDevice* stub = new RawDevice(0);
    stub->properties_.eventTimestampFreq = 48000.0F;
    event1.device_ = stub;
    event2.device_ = stub;
    error = event1.ElapsedTime(&timeInterval, &event2);
    EXPECT_EQ(error, RT_ERROR_EVENT_RECORDER_NULL);

    event1.SetRecord(true);
    event2.SetRecord(true);
    error = event1.ElapsedTime(&timeInterval, &event2);
    EXPECT_EQ(error, RT_ERROR_EVENT_TIMESTAMP_INVALID);

    event1.timestamp_ = 20480000;
    event2.timestamp_ = 10240000;
    error = event1.ElapsedTime(&timeInterval, &event2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NEAR(timeInterval, 10240000.0F / 48000.0F, 1e-4F);
    event1.device_ = nullptr;
    event2.device_ = nullptr;
    delete stub;
}

TEST_F(EventTest910B, TestElapsedTimeInvalidFreq)
{
    rtError_t error;
    Event event1;
    Event event2;
    float32_t timeInterval;

    RawDevice* stub = new RawDevice(0);
    event1.device_ = stub;
    event2.device_ = stub;
    event1.SetRecord(true);
    event2.SetRecord(true);
    event1.timestamp_ = 20480000;
    event2.timestamp_ = 10240000;

    stub->properties_.eventTimestampFreq = 0.0F;
    error = event1.ElapsedTime(&timeInterval, &event2);
    EXPECT_EQ(error, RT_ERROR_EVENT_BASE);

    stub->properties_.eventTimestampFreq = std::numeric_limits<float32_t>::quiet_NaN();
    error = event1.ElapsedTime(&timeInterval, &event2);
    EXPECT_EQ(error, RT_ERROR_EVENT_BASE);

    stub->properties_.eventTimestampFreq = 48000.0F;
    error = event1.ElapsedTime(&timeInterval, &event2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NEAR(timeInterval, 10240000.0F / 48000.0F, 1e-4F);
    event1.device_ = nullptr;
    event2.device_ = nullptr;
    delete stub;
}

TEST_F(EventTest910B, TestGetTimeStampBeforeRecordComplete)
{
    Event event(device_, RT_EVENT_TIME_LINE, nullptr);
    RecordTaskInfo recordInfo = {0, 1U, RECORDING};
    event.UpdateLatestRecord(recordInfo);
    uint64_t recTimestamp = 123U;

    EXPECT_EQ(event.GetTimeStamp(&recTimestamp), RT_ERROR_EVENT_TIMESTAMP_INVALID);
    EXPECT_EQ(recTimestamp, 123U);
    EXPECT_TRUE(event.HasRecord());
    EXPECT_EQ(event.GetLatestRecord().state, RECORDING);
    EXPECT_EQ(event.TimeStamp(), UINT64_MAX);
}

TEST_F(EventTest910B, TestGetTimeStampInvalidFreq)
{
    rtError_t error;
    Event event1;
    uint64_t recTimestamp = 0UL;

    RawDevice* stub = new RawDevice(0);
    event1.device_ = stub;
    event1.SetRecord(true);
    event1.timestamp_ = 20480000;

    stub->properties_.eventTimestampFreq = 0.0F;
    error = event1.GetTimeStamp(&recTimestamp);
    EXPECT_EQ(error, RT_ERROR_EVENT_BASE);

    stub->properties_.eventTimestampFreq = std::numeric_limits<float32_t>::infinity();
    error = event1.GetTimeStamp(&recTimestamp);
    EXPECT_EQ(error, RT_ERROR_EVENT_BASE);

    stub->properties_.eventTimestampFreq = 999.0F;
    error = event1.GetTimeStamp(&recTimestamp);
    EXPECT_EQ(error, RT_ERROR_EVENT_BASE);

    stub->properties_.eventTimestampFreq = 48000.0F;
    error = event1.GetTimeStamp(&recTimestamp);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(recTimestamp, 426666UL);
    event1.device_ = nullptr;
    delete stub;
}

TEST_F(EventTest910B, EventPoolArrayAllocationFailureCleansUpDevice)
{
    RawDevice device(1);
    eventPoolArraySize = static_cast<std::size_t>(device_->GetDevProperties().eventPoolSize) * sizeof(int32_t);
    eventPoolArrayFailures = 0U;
    MOCKER(static_cast<NothrowArrayNewFunc>(&operator new[])).stubs().will(invoke(FailEventPoolArrayNew));

    EXPECT_EQ(device.Init(), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(eventPoolArrayFailures, 1U);
    EXPECT_EQ(device.eventPool_, nullptr);
    EXPECT_EQ(device.spmPool_, nullptr);
    EXPECT_EQ(device.engine_, nullptr);
    EXPECT_EQ(device.driver_, nullptr);
}

TEST_F(EventTest910B, EventPoolArrayAllocationFailureDestroysEmptyPool)
{
    eventPoolArraySize = static_cast<std::size_t>(device_->GetDevProperties().eventPoolSize) * sizeof(int32_t);
    eventPoolArrayFailures = 0U;
    MOCKER(static_cast<NothrowArrayNewFunc>(&operator new[])).expects(once()).will(invoke(FailEventPoolArrayNew));
    MOCKER_CPP_VIRTUAL(device_, &Device::FreeEventIdFromDrv).expects(never());
    {
        EventPool eventPool(device_, 0U);
        EXPECT_EQ(eventPool.Init(), RT_ERROR_MEMORY_ALLOCATION);
        EXPECT_EQ(eventPool.eventQueue_, nullptr);
        EXPECT_EQ(eventPool.eventQueueHead_, eventPool.eventQueueTail_);
    }
    EXPECT_EQ(eventPoolArrayFailures, 1U);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(EventTest910B, EventPoolArrayAllocationFailureCanRetry)
{
    EventPool eventPool(device_, 0U);
    eventPoolArraySize = static_cast<std::size_t>(device_->GetDevProperties().eventPoolSize) * sizeof(int32_t);
    eventPoolArrayFailures = 0U;
    MOCKER(static_cast<NothrowArrayNewFunc>(&operator new[])).expects(once()).will(invoke(FailEventPoolArrayNew));
    EXPECT_EQ(eventPool.Init(), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(eventPoolArrayFailures, 1U);
    GlobalMockObject::verify();
    GlobalMockObject::reset();

    EXPECT_EQ(eventPool.Init(), RT_ERROR_NONE);
    EXPECT_NE(eventPool.eventQueue_, nullptr);
    EXPECT_EQ(eventPool.GetQueueAvilableNum(), 0U);
}

TEST_F(EventTest910B, EventPoolAllocFreeAgingAndRestore)
{
    EventPool eventPool(device_, 0U);
    ASSERT_EQ(eventPool.Init(), RT_ERROR_NONE);
    MOCKER_CPP(&EventPool::AllocEventIdFromDrv).expects(exactly(3)).will(invoke(AllocEventPoolId));
    MOCKER_CPP_VIRTUAL(device_, &Device::FreeEventIdFromDrv).expects(exactly(3)).will(returnValue(RT_ERROR_NONE));

    int32_t eventId = INVALID_EVENT_ID;
    EXPECT_EQ(eventPool.AllocEventId(&eventId), RT_ERROR_NONE);
    EXPECT_EQ(eventId, 17);
    EXPECT_EQ(eventPool.FreeEventId(eventId), RT_ERROR_NONE);
    EXPECT_EQ(eventPool.GetQueueAvilableNum(), 1U);
    eventId = INVALID_EVENT_ID;
    EXPECT_EQ(eventPool.AllocEventId(&eventId), RT_ERROR_NONE);
    EXPECT_EQ(eventId, 17);
    EXPECT_EQ(eventPool.GetQueueAvilableNum(), 0U);

    EXPECT_EQ(eventPool.FreeEventId(eventId), RT_ERROR_NONE);
    Driver* const driver = device_->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::ReAllocResourceId)
        .expects(exactly(2))
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), eq(17U), eq(DRV_EVENT_ID), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(eventPool.EventIdReAlloc(), RT_ERROR_DRV_ERR);
    EXPECT_EQ(eventPool.GetQueueAvilableNum(), 1U);
    EXPECT_EQ(eventPool.EventIdReAlloc(), RT_ERROR_NONE);
    EXPECT_EQ(eventPool.FreeAllEvent(), RT_ERROR_NONE);
    EXPECT_EQ(eventPool.GetQueueAvilableNum(), 0U);
    EXPECT_TRUE(eventPool.isAging_);
    EXPECT_EQ(eventPool.EventIdReAlloc(), RT_ERROR_NONE);
    EXPECT_FALSE(eventPool.AllocEventIdFromPool(&eventId));
    EXPECT_FALSE(eventPool.isAging_);
}

TEST_F(EventTest910B, TestGetQueueSize)
{
    EventPool* eventPool = new (std::nothrow) EventPool(device_, 0);
    ASSERT_EQ(eventPool->Init(), RT_ERROR_NONE);
    eventPool->poolSize_ = 100;
    eventPool->eventQueueHead_ = 0;
    eventPool->eventQueueTail_ = 10;
    uint32_t queueSize = eventPool->GetQueueAvilableNum();
    EXPECT_EQ(queueSize, 10);
    delete eventPool;
}

TEST_F(EventTest910B, TestTryAllocEventIdForPool)
{
    EventPool* eventPool = new (std::nothrow) EventPool(device_, 0);
    ASSERT_EQ(eventPool->Init(), RT_ERROR_NONE);
    eventPool->eventQueueHead_ = 0;
    eventPool->eventQueueTail_ = 99;
    eventPool->isAging_ = true;
    eventPool->TryAllocEventIdForPool();
    EXPECT_EQ(eventPool->eventQueueTail_, 99);
    EXPECT_EQ(eventPool->eventQueueHead_, 0);

    eventPool->eventQueueTail_ = 99;
    eventPool->poolSize_ = 100;
    eventPool->isAging_ = false;
    eventPool->TryAllocEventIdForPool();
    EXPECT_EQ(eventPool->eventQueueTail_, 99);
    EXPECT_EQ(eventPool->eventQueueHead_, 0);

    eventPool->eventQueueHead_ = 0;
    eventPool->eventQueueTail_ = 2;
    eventPool->eventQueue_[0] = 1;
    eventPool->eventQueue_[1] = 2;
    eventPool->eventQueue_[2] = 3;

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::NotifyIdAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    eventPool->TryAllocEventIdForPool();
    EXPECT_EQ(eventPool->eventQueueHead_, 0);
    EXPECT_EQ(eventPool->eventQueueTail_, 3);

    MOCKER_CPP(&EventPool::IsNeedAllocIdForPool).stubs().will(returnValue(true)).then(returnValue(false));
    eventPool->TryAllocEventIdForPool();
    EXPECT_EQ(eventPool->eventQueueHead_, 0);
    EXPECT_EQ(eventPool->eventQueueTail_, 3);
    rtError_t err = eventPool->FreeEventId(0);
    EXPECT_EQ(err, RT_ERROR_NONE);
    delete eventPool;
}

TEST_F(EventTest910B, TestFreeAllEvent)
{
    EventPool* eventPool = new (std::nothrow) EventPool(device_, 0);
    ASSERT_EQ(eventPool->Init(), RT_ERROR_NONE);

    eventPool->eventQueueHead_ = 0;
    eventPool->eventQueueTail_ = 2;
    eventPool->eventQueue_[0] = 1;
    eventPool->eventQueue_[1] = 2;

    MOCKER_CPP_VIRTUAL(device_, &Device::FreeEventIdFromDrv).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = eventPool->FreeAllEvent();
    EXPECT_EQ(eventPool->eventQueueHead_, eventPool->eventQueueTail_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete eventPool;
}

TEST_F(EventTest910B, TestAllocEventIdFromPool)
{
    EventPool* eventPool = new (std::nothrow) EventPool(device_, 0);
    ASSERT_EQ(eventPool->Init(), RT_ERROR_NONE);
    eventPool->eventQueueHead_ = 0;
    eventPool->eventQueueTail_ = 2;
    eventPool->eventQueue_[0] = 1;
    eventPool->eventQueue_[1] = 2;
    eventPool->poolSize_ = 100;
    MOCKER_CPP_VIRTUAL(device_, &Device::SetLastUsagePoolTimeStamp).stubs().will(returnValue(RT_ERROR_NONE));
    int res;
    bool result = eventPool->AllocEventIdFromPool(&res);
    EXPECT_EQ(eventPool->eventQueueHead_, 1);
    EXPECT_EQ(eventPool->eventQueueTail_, 2);
    EXPECT_EQ(result, true);
    EXPECT_EQ(res, 1);

    eventPool->eventQueueHead_ = 1;
    eventPool->eventQueueTail_ = 1;
    result = eventPool->AllocEventIdFromPool(&res);
    EXPECT_EQ(result, false);
    delete eventPool;
}

TEST_F(EventTest910B, TestEventSynchronizeWithEventInModel)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    EXPECT_NE(stm, nullptr);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    if (stm != nullptr) {
        EXPECT_TRUE(stm->GetBindFlag());
    }

    error = rtEventSynchronize(event);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventSynchronize(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910B, CrossDeviceEventWaitDeviceNull)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Event* evt = rt_ut::UnwrapOrNull<Event>(event);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    evt->SetRecord(true);
    evt->eventId_ = 1;
    RawDevice* srcDevice = new RawDevice(1);
    evt->device_ = srcDevice;
    Device* deviceNull = nullptr;
    MOCKER_CPP(&Runtime::GetDevice).stubs().will(returnValue(deviceNull));

    error = evt->Wait(stm, 0);
    EXPECT_EQ(error, RT_ERROR_DEVICE_NULL);

    delete srcDevice;
    evt->device_ = nullptr;
    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(EventTest910B, CrossDeviceEventWaitAllocTaskFail)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Event* evt = rt_ut::UnwrapOrNull<Event>(event);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    evt->SetRecord(true);
    evt->eventId_ = 1;
    RawDevice* srcDevice = new RawDevice(1);
    evt->device_ = srcDevice;
    TaskInfo* tsk = nullptr;
    MOCKER_CPP(&Runtime::GetDevice).stubs().will(returnValue((Device*)srcDevice));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tsk));

    error = evt->Wait(stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete srcDevice;
    evt->device_ = nullptr;
    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(EventTest910B, CrossDeviceEventWaitSuccess)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Event* evt = rt_ut::UnwrapOrNull<Event>(event);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    evt->SetRecord(true);
    evt->eventId_ = 1;
    RawDevice* srcDevice = new RawDevice(1);
    evt->device_ = srcDevice;
    MOCKER_CPP(&Runtime::GetDevice).stubs().will(returnValue((Device*)srcDevice));
    MOCKER(MemWaitValueTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    Device* waitDev = stm->Device_();
    MOCKER_CPP_VIRTUAL(waitDev, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));

    error = evt->Wait(stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete srcDevice;
    evt->device_ = nullptr;
    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    GlobalMockObject::verify();
}
