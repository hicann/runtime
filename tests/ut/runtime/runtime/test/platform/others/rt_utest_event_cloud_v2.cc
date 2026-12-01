/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "runtime/event.h"
#include "gtest/gtest.h"
#include <string>
#define private public
#define protected public
#include "event.hpp"
#include "stars_engine.hpp"
#include "raw_device.hpp"
#include "engine.hpp"
#include "scheduler.hpp"
#include "task_info.hpp"
#include "runtime.hpp"
#include "api_impl.hpp"
#include "api_impl_event.hpp"
#include "context.hpp"
#include "npu_driver.hpp"
#undef protected
#undef private
#include "stream_sqcq_manage.hpp"
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "task.hpp"
#include "event_state_callback_manager.hpp"
using namespace testing;
using namespace cce::runtime;

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

namespace {
void CountEventStateCallback(Stream*, Event*, EventStatePeriod, void* args)
{
    auto* const invokeCount = static_cast<int32_t*>(args);
    ++(*invokeCount);
}
} // namespace

class EventTest910 : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        ((Runtime*)Runtime::Instance())->SetDisableThread(true);
        (void)rtSetSocVersion("Ascend910B1");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        oldChipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_CLOUD);
        GlobalContainer::SetRtChipType(CHIP_CLOUD);
        (void)rtSetDevice(0);
    }

    virtual void TearDown()
    {
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        ((Runtime*)Runtime::Instance())->SetDisableThread(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(oldChipType);
        GlobalContainer::SetRtChipType(oldChipType);
        GlobalMockObject::verify();
    }

private:
    rtChipType_t oldChipType;
};

TEST_F(EventTest910, newModel_waitnotsend)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    rtStream_t stream2;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    // just wait
    error = rtStreamWaitEvent(stream, event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventSynchronize(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    // record complete  wait not submit

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventSynchronize(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamWaitEvent(stream2, event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    // destroy obj
    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, query)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventQueryStatus(event, &status);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(status, RT_EVENT_INIT);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventQuery(event);
    if (error == RT_ERROR_EVENT_NOT_COMPLETE) {
        EXPECT_EQ(error, RT_ERROR_NONE);
    }

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventQueryStatus(event, &status);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(status, RT_EVENT_RECORDED);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, event_destroy_invalidates_handle_when_delete_is_delayed)
{
    ApiImpl apiImpl;
    Event* evt = new (std::nothrow) Event();
    ASSERT_NE(evt, nullptr);
    evt->RefreshEventId(1);
    evt->EventIdCountAdd(1);
    InitEmbeddedInnerHandle<Event>(evt);
    rtEvent_t eventHandle = reinterpret_cast<rtEvent_t>(evt->GetInnerHandle());

    const rtError_t error = apiImpl.EventDestroy(evt);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Event* destroyedEvent = nullptr;
    EXPECT_EQ(GetValidatedObject<Event>(eventHandle, destroyedEvent), RT_ERROR_INVALID_HANDLE);
    EXPECT_EQ(destroyedEvent, nullptr);

    delete evt;
}

TEST_F(EventTest910, event_elapsed_time_rejects_capture_stream)
{
    ApiImplEvent apiImpl;
    Event startEvent;
    Event endEvent;
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), ACL_RT_SUCCESS);
    Stream* captureStream = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(captureStream, nullptr);
    float32_t elapsedTime = 0.0F;

    EXPECT_FALSE(startEvent.IsCapturing());
    EXPECT_FALSE(endEvent.IsCapturing());
    startEvent.SetCaptureStream(captureStream);
    uint64_t timeStamp = 0;
    EXPECT_EQ(apiImpl.EventGetTimeStamp(&timeStamp, &startEvent), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.EventElapsedTime(&elapsedTime, &startEvent, &endEvent), RT_ERROR_INVALID_VALUE);
    startEvent.SetCaptureStream(nullptr);
    endEvent.SetCaptureStream(captureStream);
    EXPECT_EQ(apiImpl.EventElapsedTime(&elapsedTime, &startEvent, &endEvent), RT_ERROR_INVALID_VALUE);
    endEvent.SetCaptureStream(nullptr);

    MOCKER_CPP_VIRTUAL(&endEvent, &Event::ElapsedTime).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(apiImpl.EventElapsedTime(&elapsedTime, &startEvent, &endEvent), RT_ERROR_NONE);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), ACL_RT_SUCCESS);
}

TEST_F(EventTest910, event_elapse_arg)
{
    rtEvent_t start;
    rtEvent_t end;
    float time;
    rtError_t error;
    uint64_t timstamp;

    error = rtEventCreate(&start);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventGetTimeStamp(&timstamp, start);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    error = rtEventCreate(&end);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventElapsedTime(NULL, NULL, NULL);
    EXPECT_NE(error, ACL_ERROR_RT_INTERNAL_ERROR);

    error = rtEventRecord(start, NULL);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(end, NULL);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventElapsedTime(&time, start, end);
    EXPECT_NE(error, ACL_ERROR_RT_EVENT_TIMESTAMP_INVALID);

    error = rtEventDestroy(start);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventDestroy(end);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, QueryEventTask)
{
    rtError_t error;
    rtEvent_t event;
    rtEvent_t event2;
    rtStream_t stream;
    rtStream_t stream2;
    rtEventStatus_t status;
    rtEventWaitStatus_t status2;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateWithFlag(&event2, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamWaitEvent(stream, event2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventQueryWaitStatus(event2, &status2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventQueryStatus(event, &status);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event2, stream2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventQueryStatus(event, &status);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(status, RT_EVENT_RECORDED);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventDestroy(event2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, event_sync_timeout_invalid)
{
    rtError_t error;
    rtEvent_t event;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventSynchronizeWithTimeout(event, -3);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(EventTest910, TestElapsedTime)
{
    rtError_t error;
    Event event1, event2;
    float32_t timeInterval;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t curChipType = rtInstance->GetChipType();

    rtInstance->SetDisableThread(false);
    RawDevice* stub = new RawDevice(0);
    stub->properties_.eventTimestampFreq = 48000.0F;
    event1.device_ = stub;
    event2.device_ = stub;

    event1.SetRecord(true);
    event2.SetRecord(true);
    event1.timestamp_ = 20480000;
    event2.timestamp_ = 10240000;
    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);
    error = event1.ElapsedTime(&timeInterval, &event2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NEAR(timeInterval, 10240000.0F / 48000.0F, 1e-4F);

    rtInstance->SetDisableThread(true);
    rtInstance->SetChipType(curChipType);
    GlobalContainer::SetRtChipType(curChipType);
    event1.device_ = nullptr;
    event2.device_ = nullptr;
    delete stub;
}

TEST_F(EventTest910, UpdateTimelineWithNoTask)
{
    rtError_t error;
    rtEvent_t eventPtr;
    Event* event;
    rtStream_t stream;

    error = rtEventCreate(&eventPtr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    int32_t streamId = stm->Id_();
    event = rt_ut::UnwrapOrNull<Event>(eventPtr);

    RecordTaskInfo latestRecord = {streamId, 0, RECORDING};
    event->UpdateLatestRecord(latestRecord, 0);
    latestRecord.state = RECORDED;
    event->UpdateLatestRecord(latestRecord, 0);

    TaskInfo taskInfo = {0};
    taskInfo.stream = stm;
    taskInfo.id = 0;
    taskInfo.type = TS_TASK_TYPE_EVENT_RECORD;
    event->InsertRecordResetToMap(&taskInfo);

    std::shared_ptr<Stream> stmSharedPtr = stm->GetSharedPtr();
    MOCKER_CPP(&StreamSqCqManage::GetStreamSharedPtrById)
        .stubs()
        .with(mockcpp::any(), outBound(stmSharedPtr))
        .will(returnValue(RT_ERROR_NONE));

    event->UpdateTimeline();

    GlobalMockObject::verify();
    error = rtEventDestroy(eventPtr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, TestWaitSendCheck)
{
    rtError_t error;
    rtEvent_t eventPtr;
    Event* event;
    rtStream_t stream;

    error = rtEventCreate(&eventPtr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    event = rt_ut::UnwrapOrNull<Event>(eventPtr);

    stm->bindFlag_.Set(true);
    int32_t eventId = 0;
    bool ret = event->WaitSendCheck(stm, eventId);
    EXPECT_EQ(ret, true);

    event->EventIdCountSub(eventId);
    error = rtEventDestroy(eventPtr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, UpdateTimelineWithRecordTask)
{
    rtError_t error;
    rtEvent_t eventPtr;
    Event* event;
    rtStream_t stream;

    error = rtEventCreate(&eventPtr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtEventRecord(eventPtr, stream);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    int32_t streamId = stm->Id_();
    event = rt_ut::UnwrapOrNull<Event>(eventPtr);

    RecordTaskInfo latestRecord = {streamId, 1, RECORDING};
    event->UpdateLatestRecord(latestRecord, 0);
    latestRecord.state = RECORDED;
    event->UpdateLatestRecord(latestRecord, 0);

    TaskInfo taskInfo = {0};
    taskInfo.stream = stm;
    taskInfo.id = 0;
    taskInfo.type = TS_TASK_TYPE_EVENT_RECORD;
    event->InsertRecordResetToMap(&taskInfo);

    std::shared_ptr<Stream> stmSharedPtr = stm->GetSharedPtr();
    MOCKER_CPP(&StreamSqCqManage::GetStreamSharedPtrById)
        .stubs()
        .with(mockcpp::any(), outBound(stmSharedPtr))
        .will(returnValue(RT_ERROR_NONE));

    event->UpdateTimeline();

    GlobalMockObject::verify();
    error = rtEventDestroy(eventPtr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, UpdateTimeLine)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    uint64_t timstamp;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventCreateExWithFlag(&event, RT_EVENT_TIME_LINE);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventRecord(event, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    TaskInfo recordTask = {};
    recordTask.type = TS_TASK_TYPE_EVENT_RECORD;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&recordTask));
    error = rtEventGetTimeStamp(&timstamp, event);
    GlobalMockObject::verify();

    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

rtError_t QueryEventWaitStatusStub(Event* evt, const bool disableThread, bool& waitFlag)
{
    waitFlag = true;
    return RT_ERROR_NONE;
}

TEST_F(EventTest910, EventIdCountSub)
{
    Event evt;
    EXPECT_NE(sizeof(evt), 0);
    RawDevice* stub = new RawDevice(0);
    evt.device_ = stub;
    evt.EventIdCountSub(0, false);
    evt.EventIdCountAdd(1);

    evt.EventIdCountSub(1, false);
    evt.EventIdCountSub(1, false);
    delete stub;
}

TEST_F(EventTest910, EventIdclear)
{
    Event evt;
    RawDevice* stub = new RawDevice(0);
    evt.device_ = stub;
    rtError_t error = evt.ClearRecordStatus();
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete stub;
}

TEST_F(EventTest910, event_TimeStamp_arg)
{
    rtEvent_t start;
    rtError_t error;
    uint64_t timstamp;

    error = rtEventCreate(&start);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(start);
    eventObj->hasRecord_.Set(true);
    eventObj->timestamp_ = UINT64_MAX;
    eventObj->timeline_ = UINT64_MAX;
    error = eventObj->GetTimeStamp(&timstamp);
    EXPECT_EQ(error, RT_ERROR_EVENT_TIMESTAMP_INVALID);
    error = rtEventDestroy(start);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, event_sync_01)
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
    Event* evt = rt_ut::UnwrapOrNull<Event>(event);
    MOCKER_CPP_VIRTUAL(evt, &Event::WaitTask).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    error = rtEventSynchronize(event);
    EXPECT_EQ(error, ACL_ERROR_RT_EVENT_SYNC_TIMEOUT);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(EventTest910, AllocEventIdResourceSucceedsAfterRetry)
{
    Runtime* rtInstance = Runtime::Instance();
    Device* device = rtInstance->GetDevice(0, 0);
    ASSERT_NE(device, nullptr);
    Context* ctx = rtInstance->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Driver* driver = device->Driver_();
    ASSERT_NE(driver, nullptr);

    Stream stm(device, 0U);
    stm.SetContext(ctx);
    Event evt(device, RT_EVENT_DEFAULT, ctx);
    constexpr int32_t expectedEventId = 7;
    int32_t newEventId = INVALID_EVENT_ID;
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportEventPool).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(driver, &Driver::EventIdAlloc)
        .expects(exactly(3))
        .will(returnValue(RT_ERROR_DRV_NO_EVENT_RESOURCES))
        .then(returnValue(RT_ERROR_DRV_NO_EVENT_RESOURCES))
        .then(invoke(+[](Driver*, int32_t* id, uint32_t, uint32_t, uint32_t, bool) -> rtError_t {
            *id = expectedEventId;
            return RT_ERROR_NONE;
        }));
    MOCKER_CPP_VIRTUAL(device, &Device::TaskReclaimAllForNoRes).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&stm, &Stream::CheckContextStatus).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device, &Device::GetDevStatus).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(evt.AllocEventIdResource(&stm, newEventId), RT_ERROR_NONE);
    EXPECT_EQ(newEventId, expectedEventId);
    GlobalMockObject::verify();
}

TEST_F(EventTest910, RegisterEventStateCallbackRejectsInvalidType)
{
    int32_t invokeCount = 0;
    EventStateCallbackManager manager;
    ClearLastDlogRecordLine();
    const rtError_t ret = manager.RegEventStateCallback(
        "Stub#InvalidRegType", RtPtrToPtr<void*>(CountEventStateCallback), &invokeCount,
        EventStateCallbackType::RT_EVENT_STATE_CALLBACK_TYPE_MAX);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(manager.callbackMap_.empty());
    EXPECT_TRUE(
        DlogRecordContains("Register event state cbType=UNKNOWN(1) is invalid, expected=RT_EVENT_STATE_CALLBACK(0)."));
    ClearLastDlogRecordLine();
}

TEST_F(EventTest910, NotifyEventStateRejectsInvalidType)
{
    int32_t invokeCount = 0;
    EventStateCallbackManager manager;
    // Registration rejects invalid types, so inject one entry into the local manager for Notify.
    const EventStateCallbackInfo invalidCallback{
        EventStateCallbackType::RT_EVENT_STATE_CALLBACK_TYPE_MAX, CountEventStateCallback, &invokeCount};
    manager.callbackMap_.emplace("Stub#InvalidNotifyType", invalidCallback);

    ClearLastDlogRecordLine();
    manager.Notify(nullptr, nullptr, EventStatePeriod::EVENT_STATE_PERIOD_RECORD);
    EXPECT_EQ(invokeCount, 0);
    EXPECT_TRUE(
        DlogRecordContains("Notify event state type=UNKNOWN(1) is invalid, expected=RT_EVENT_STATE_CALLBACK(0)."));
    ClearLastDlogRecordLine();
}
