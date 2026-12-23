/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <chrono>
#include <future>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include <cstdlib>
#include <cstring>
#include "runtime/rt.h"
#include "runtime/event.h"
#include "runtime/rt_inner_event.h"
#include "runtime/rt_inner_stream.h"
#define private public
#define protected public
#include "runtime.hpp"
#include "api_impl.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "event.hpp"
#include "memcpy_c.hpp"
#include "notify.hpp"
#include "raw_device.hpp"
#include "stars.hpp"
#include "stream.hpp"
#include "stub_task.hpp"
#include "task.hpp"
#include "common_task.h"
#include "event_task.h"
#include "memory_task.h"
#include "notify_task.h"
#include "task_info_v100.h"
#include "rt_unwrap.h"
#include "stars_external_event_cond_isa_helper.hpp"
#undef protected
#undef private
#include "external_wait_capture_handles.hpp"

using namespace testing;
using namespace cce::runtime;

namespace {
using NothrowNewFunc = void* (*)(size_t, const std::nothrow_t&);

void* NothrowNewFail(size_t size, const std::nothrow_t& tag)
{
    UNUSED(size);
    UNUSED(tag);
    return nullptr;
}

rtError_t AcceptRefreshBufferThenFail(
    void*, uint64_t, const void* src, uint64_t size, rtMemcpyKind_t kind, Stream*, uint64_t*,
    const std::shared_ptr<void>& guardMem, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*)
{
    EXPECT_EQ(size, sizeof(uint64_t));
    EXPECT_EQ(kind, RT_MEMCPY_HOST_TO_DEVICE_EX);
    EXPECT_EQ(src, guardMem.get());
    return RT_ERROR_DRV_ERR;
}

void MockWaitResourceRelease(const TaskInfo& waitTask, uint32_t& releaseCount)
{
    auto checkSnapshot = [&waitTask, &releaseCount](Event** event) mutable {
        EXPECT_EQ(waitTask.u.memWaitValueTask.event, *event);
        const auto& queue = waitTask.updateInfo->updateQueue;
        EXPECT_EQ(queue.size(), 1U);
        if (!queue.empty()) {
            EXPECT_EQ(queue.front().launchNo, 2U);
        }
        ++releaseCount;
        return true;
    };
    MOCKER(TryToFreeEventIdAndDestroyEvent).expects(once()).with(checkWith(checkSnapshot), eq(7), eq(false), eq(false));
}

rtError_t CopyNormalEventValue(
    Driver*, void* dst, uint64_t, const void* src, uint64_t size, rtMemcpyKind_t kind, bool, uint32_t)
{
    EXPECT_EQ(size, sizeof(uint8_t));
    EXPECT_EQ(kind, RT_MEMCPY_DEVICE_TO_HOST);
    *static_cast<uint8_t*>(dst) = *static_cast<const uint8_t*>(src);
    return RT_ERROR_NONE;
}

void EnableSoftwareRecord(Event* event, uint8_t* recordValue, int32_t eventId)
{
    ASSERT_EQ(event->TrySwitchToSoftwareMode(), RT_ERROR_NONE);
    event->SetEventAddr(recordValue);
    event->SetEventId(eventId);
    event->SetRecord(true);
    event->SetHasReset(false);
}

CaptureModel* UnwrapCaptureModel(rtModel_t modelHandle)
{
    Model* modelBase = rt_ut::UnwrapOrNull<Model>(modelHandle);
    return dynamic_cast<CaptureModel*>(modelBase);
}

template <std::size_t N>
void CaptureSingleWait(rt_ut::ExternalWaitCaptureHandles<N>& capture, CaptureModel*& model, TaskInfo*& task)
{
    ASSERT_EQ(capture.Begin(), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEventWithFlag(capture.stream, capture.events[0], 0U, RT_EVENT_WAIT_EXTERNAL), RT_ERROR_NONE);
    ASSERT_EQ(capture.End(), RT_ERROR_NONE);
    model = UnwrapCaptureModel(capture.model);
    ASSERT_NE(model, nullptr);
    ASSERT_EQ(model->externalWaitEventItems_.size(), 1U);
    const auto key = model->externalWaitEventItems_.begin()->first;
    task = GetTaskInfo(model->Context_()->Device_(), std::get<0>(key), std::get<1>(key));
    ASSERT_NE(task, nullptr);
}

void CreateRecordedSoftwareEvent(
    rtStream_t& stream, rtEvent_t& event, Stream*& streamObj, Event*& eventObj, uint8_t& recordValue,
    const int32_t eventId)
{
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);
    streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(streamObj, nullptr);
    ASSERT_NE(eventObj, nullptr);
    EnableSoftwareRecord(eventObj, &recordValue, eventId);
}

void InitExternalRecordUpdateTask(
    TaskInfo& taskInfo, TaskUpdateInfo& taskUpdate, Stream* stream, const uint16_t taskId, Event* oldEvent,
    Event* updatedEvent)
{
    taskInfo.stream = stream;
    taskInfo.id = taskId;
    taskInfo.pos = taskId;
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.sqeNum = static_cast<uint8_t>(GetSendSqeNum(&taskInfo));
    taskInfo.updateInfo = &taskUpdate;
    taskInfo.isEnabled = 1U;
    taskInfo.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    taskInfo.u.writeValTask.event = oldEvent;
    taskInfo.u.writeValTask.cqeFlag = oldEvent->IsEventWithTimeline() ? TASK_WR_CQE_ALWAYS : TASK_WR_CQE_NEVER;
    taskUpdate.latestParams.type = RT_TASK_EVENT_RECORD;
    taskUpdate.latestParams.isValid = 1U;
    taskUpdate.latestParams.u.eventRecordUpdateParams.event = updatedEvent;
}

rtError_t AllocateGraphUpdateHostMemory(Driver*, void** addr, uint64_t size, uint32_t, uint16_t, uint32_t)
{
    *addr = std::malloc(size);
    return (*addr == nullptr) ? RT_ERROR_MEMORY_ALLOCATION : RT_ERROR_NONE;
}

rtError_t FreeGraphUpdateHostMemory(Driver*, void* addr)
{
    std::free(addr);
    return RT_ERROR_NONE;
}

rtError_t BuildGraphUpdateSqes(TaskInfo* taskInfo, std::shared_ptr<void>& hostCopyBuffer)
{
    EXPECT_EQ(taskInfo->u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);
    Device* const device = taskInfo->stream->Device_();
    Driver* const driver = device->Driver_();
    const size_t copySize = sizeof(rtStarsSqe_t) * GetSendSqeNum(taskInfo);
    void* hostAddr = nullptr;
    const rtError_t error = driver->HostMemAlloc(&hostAddr, copySize, device->Id_());
    if (error != RT_ERROR_NONE) {
        return error;
    }
    if (hostAddr == nullptr) {
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    hostCopyBuffer = std::shared_ptr<void>(hostAddr, [driver](void* addr) { (void)driver->HostMemFree(addr); });
    std::memset(hostAddr, taskInfo->id, copySize);
    return RT_ERROR_NONE;
}

rtError_t VerifyIndependentGraphUpdateCopies(
    void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t count, Stream*)
{
    EXPECT_EQ(count, 2U);
    if (count != 2U) {
        return RT_ERROR_INVALID_VALUE;
    }
    EXPECT_NE(srcs[0], srcs[1]);
    for (size_t index = 0U; index < count; ++index) {
        EXPECT_NE(srcs[index], nullptr);
        EXPECT_NE(dsts[index], nullptr);
        EXPECT_EQ(reinterpret_cast<uint64_t>(dsts[index]), 0x1000ULL + index * sizeof(rtStarsSqe_t) * 2U);
        EXPECT_EQ(sizes[index], sizeof(rtStarsSqe_t) * 2U);
        EXPECT_EQ(destMaxs[index], sizes[index]);
        EXPECT_EQ(*static_cast<uint8_t*>(srcs[index]), 7U + index);
    }
    return RT_ERROR_NONE;
}
} // namespace

class ExternalEventTaskTest910B : public testing::Test {
protected:
    void SetUp() override
    {
        GlobalMockObject::verify();
        (void)rtSetSocVersion("Ascend910B1");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
    }
};

TEST_F(ExternalEventTaskTest910B, QueryExternalStatusReadsHostWhenPcieBarSupported)
{
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    uint8_t recordValue = 1U;
    eventObj->SetEventAddr(&recordValue);
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::IsEventExpandingPoolSupportBar).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(eventObj->Device_()->Driver_(), &Driver::MemCopySync).expects(never());

    rtEventStatus_t status = RT_EVENT_INIT;
    EXPECT_EQ(eventObj->QueryExternalEventStatus(&status), RT_ERROR_NONE);
    EXPECT_EQ(status, RT_EVENT_RECORDED);
    eventObj->SetEventAddr(nullptr);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, QueryExternalStatusCopiesWhenPcieBarUnsupported)
{
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    uint8_t recordValue = 1U;
    eventObj->SetEventAddr(&recordValue);
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::IsEventExpandingPoolSupportBar).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(eventObj->Device_()->Driver_(), &Driver::MemCopySync)
        .expects(once())
        .will(invoke(CopyNormalEventValue));

    rtEventStatus_t status = RT_EVENT_INIT;
    EXPECT_EQ(eventObj->QueryExternalEventStatus(&status), RT_ERROR_NONE);
    EXPECT_EQ(status, RT_EVENT_RECORDED);
    eventObj->SetEventAddr(nullptr);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalEventItemsOrderedByTaskKey)
{
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = Runtime::Instance()->CurrentContext();
    Event events[2];
    Event* const firstEvent = &events[0];
    Event* const secondEvent = &events[1];
    constexpr uint32_t firstStreamId = 1U;
    constexpr uint32_t firstTaskId = 2U;
    constexpr uint32_t secondStreamId = 2U;
    constexpr uint32_t secondTaskId = 1U;
    const auto firstKey = std::make_tuple(firstStreamId, firstTaskId);
    const auto secondKey = std::make_tuple(secondStreamId, secondTaskId);

    ASSERT_EQ(model.AddExternalRecordEvent(secondEvent, secondStreamId, secondTaskId), RT_ERROR_NONE);
    ASSERT_EQ(model.AddExternalRecordEvent(firstEvent, firstStreamId, firstTaskId), RT_ERROR_NONE);
    ASSERT_EQ(model.AddExternalWaitEvent(secondEvent, secondStreamId, secondTaskId), RT_ERROR_NONE);
    ASSERT_EQ(model.AddExternalWaitEvent(firstEvent, firstStreamId, firstTaskId), RT_ERROR_NONE);

    auto recordIter = model.externalRecordEventItems_.cbegin();
    ASSERT_NE(recordIter, model.externalRecordEventItems_.cend());
    EXPECT_EQ(recordIter->first, firstKey);
    EXPECT_EQ(recordIter->second, firstEvent);
    recordIter++;
    ASSERT_NE(recordIter, model.externalRecordEventItems_.cend());
    EXPECT_EQ(recordIter->first, secondKey);
    EXPECT_EQ(recordIter->second, secondEvent);

    auto waitIter = model.externalWaitEventItems_.cbegin();
    ASSERT_NE(waitIter, model.externalWaitEventItems_.cend());
    EXPECT_EQ(waitIter->first, firstKey);
    EXPECT_EQ(waitIter->second, firstEvent);
    waitIter++;
    ASSERT_NE(waitIter, model.externalWaitEventItems_.cend());
    EXPECT_EQ(waitIter->first, secondKey);
    EXPECT_EQ(waitIter->second, secondEvent);
}

TEST_F(ExternalEventTaskTest910B, QueryWaitStatusRejectsExternalWaitFlag)
{
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);

    // Exercise the wait flag check independently of the rejection for new-mode events.
    eventObj->SetWaitFlag(RT_EVENT_WAIT_EXTERNAL);
    rtEventWaitStatus_t status = EVENT_STATUS_NOT_READY;
    EXPECT_EQ(rtEventQueryWaitStatus(event, &status), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(status, EVENT_STATUS_NOT_READY);

    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitPlaceholderMaterializesMemWaitResourceAtFinalize)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    rtModel_t captureMdlHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, nullptr, &captureMdlHandle), RT_ERROR_NONE);

    Model* modelBase = rt_ut::UnwrapOrNull<Model>(captureMdlHandle);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(modelBase, nullptr);
    ASSERT_NE(streamObj, nullptr);
    auto* model = dynamic_cast<CaptureModel*>(modelBase);
    ASSERT_NE(model, nullptr);
    Stream* captureStream = streamObj->GetCaptureStream();
    ASSERT_NE(captureStream, nullptr);

    ASSERT_EQ(rtStreamWaitEventWithFlag(stream, event, 0U, RT_EVENT_WAIT_EXTERNAL), RT_ERROR_NONE);
    ASSERT_EQ(model->externalWaitEventItems_.size(), 1U);
    const uint32_t waitTaskId = std::get<1>(model->externalWaitEventItems_.begin()->first);
    TaskInfo* waitTask =
        captureStream->Device_()->GetTaskFactory()->GetTask(captureStream->Id_(), static_cast<uint16_t>(waitTaskId));
    ASSERT_NE(waitTask, nullptr);
    EXPECT_EQ(waitTask->type, TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL);
    EXPECT_EQ(GetSendSqeNum(waitTask), MEM_WAIT_V2_SQE_NUM);

    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    rtEventWaitStatus_t status = EVENT_STATUS_NOT_READY;
    EXPECT_EQ(rtEventQueryWaitStatus(event, &status), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(status, EVENT_STATUS_NOT_READY);
    EXPECT_EQ(waitTask->type, TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL);
    EXPECT_EQ(waitTask->sqeNum, MEM_WAIT_V2_SQE_NUM);
    EXPECT_EQ(waitTask->updateInfo, nullptr);
    EXPECT_NE(waitTask->u.memWaitValueTask.profDisableStatusAddr, 0U);
    EXPECT_FALSE(model->devAddrList_.empty());

    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordLaunchCommitPublishesSoftwareResource)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecordWithFlag(event, stream, RT_EVENT_RECORD_EXTERNAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);

    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    CaptureModel* model = UnwrapCaptureModel(modelHandle);
    ASSERT_NE(eventObj, nullptr);
    ASSERT_NE(model, nullptr);
    ASSERT_EQ(model->externalRecordEventItems_.size(), 1U);
    const auto& recordTaskKey = model->externalRecordEventItems_.begin()->first;
    TaskInfo* const recordTask = model->Context_()->Device_()->GetTaskFactory()->GetTask(
        std::get<0>(recordTaskKey), static_cast<uint16_t>(std::get<1>(recordTaskKey)));
    ASSERT_NE(recordTask, nullptr);
    EXPECT_EQ(recordTask->type, TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL);
    EXPECT_EQ(recordTask->sqeNum, 2U);
    EXPECT_EQ(recordTask->u.writeValTask.cqeFlag, TASK_WR_CQE_NEVER);
    EXPECT_EQ(model->GetCurReplayExternalEventsRes(), nullptr);
    ExternalEventRefreshInfo launch;
    ASSERT_EQ(model->PrepareExternalEventRefreshInfo(&launch), RT_ERROR_NONE);
    ASSERT_EQ(launch.preparedRecords.size(), 1U);

    CommitExternalEventRecords(&launch);

    EXPECT_NE(eventObj->GetEventAddr(), nullptr);
    EXPECT_NE(eventObj->EventId_(), INVALID_EVENT_ID);
    EXPECT_EQ(launch.retainedEventResources.size(), 1U);
    EXPECT_EQ(eventObj->idMap_[eventObj->EventId_()], 1U);
    EXPECT_TRUE(eventObj->HasRecord());
    EXPECT_FALSE(eventObj->HasReset());
    RollbackExternalEventRefreshInfo(&launch);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordPrepareFailureReleasesAllocatedResource)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecordWithFlag(event, stream, RT_EVENT_RECORD_EXTERNAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    CaptureModel* const model = UnwrapCaptureModel(modelHandle);
    Event* const eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(eventObj, nullptr);
    uint8_t recordValue = 0U;
    void* recordAddr = &recordValue;
    int32_t eventId = 7;
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::AllocExpandingPoolEvent)
        .expects(once())
        .with(outBoundP(&recordAddr, sizeof(recordAddr)), outBoundP(&eventId, sizeof(eventId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::FreeExpandingPoolEvent).expects(once()).with(eq(eventId));
    MOCKER(FillExternalRecordRefreshEntry).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));

    ExternalEventRefreshInfo launch;
    EXPECT_EQ(model->PrepareExternalEventRefreshInfo(&launch), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(launch.preparedRecords.empty());
    EXPECT_EQ(launch.hostRefresh, nullptr);

    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitLaunchRetainsRecordedProducerOnly)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    uint8_t recordValue = 1U;
    rt_ut::ExternalWaitCaptureHandles<2> capture;
    ASSERT_NO_FATAL_FAILURE(capture.Create());
    ASSERT_NO_FATAL_FAILURE(EnableSoftwareRecord(rt_ut::UnwrapOrNull<Event>(capture.events[0]), &recordValue, 7));
    ASSERT_NO_FATAL_FAILURE(EnableSoftwareRecord(rt_ut::UnwrapOrNull<Event>(capture.events[1]), &recordValue, 8));
    rt_ut::UnwrapOrNull<Event>(capture.events[1])->SetHasReset(true);
    ASSERT_EQ(capture.Begin(), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEventWithFlag(capture.stream, capture.events[0], 0U, RT_EVENT_WAIT_EXTERNAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEventWithFlag(capture.stream, capture.events[1], 0U, RT_EVENT_WAIT_EXTERNAL), RT_ERROR_NONE);
    ASSERT_EQ(capture.End(), RT_ERROR_NONE);

    CaptureModel* model = UnwrapCaptureModel(capture.model);
    ASSERT_NE(model, nullptr);
    model->updateInfo_.launchCnt = 1U;
    ExternalEventRefreshInfo launch;
    const ScopeGuard rollback([&launch]() { RollbackExternalEventRefreshInfo(&launch); });
    ASSERT_EQ(model->PrepareExternalEventRefreshInfo(&launch), RT_ERROR_NONE);
    auto* waitEntries = RtPtrToPtr<uint64_t*>(launch.hostRefresh.get() + model->externalEventRefreshLayout_.waitOffset);
    Event* const recordedEventObj = rt_ut::UnwrapOrNull<Event>(capture.events[0]);
    Event* const resetEventObj = rt_ut::UnwrapOrNull<Event>(capture.events[1]);
    const Event* const expectedEvents[] = {recordedEventObj, resetEventObj};
    const uint64_t expectedHostEntries[] = {RtPtrToValue(&recordValue), 0U};
    ASSERT_EQ(model->externalWaitEventItems_.size(), 2U);
    size_t index = 0U;
    for (const auto& item : model->externalWaitEventItems_) {
        EXPECT_EQ(item.second, expectedEvents[index]);
        const uint32_t captureStreamId = std::get<0>(item.first);
        const uint32_t taskId = std::get<1>(item.first);
        TaskInfo* const waitTask =
            model->Context_()->Device_()->GetTaskFactory()->GetTask(captureStreamId, static_cast<uint16_t>(taskId));
        ASSERT_NE(waitTask, nullptr);
        EXPECT_EQ(waitTask->updateInfo, nullptr);
        EXPECT_EQ(model->updateInfo_.curApplyUpdateTask.count(waitTask), 0U);
        EXPECT_EQ(waitTask->u.memWaitValueTask.event, expectedEvents[index]);
        EXPECT_EQ(
            waitTask->u.memWaitValueTask.devAddr, RtPtrToValue(model->externalEventRefreshDeviceBase_) +
                                                      model->externalEventRefreshLayout_.waitOffset +
                                                      index * EXTERNAL_WAIT_REFRESH_ENTRY_SIZE);
        EXPECT_EQ(waitEntries[index], expectedHostEntries[index]);
        index++;
    }
    EXPECT_EQ(launch.retainedEventResources.size(), 1U);
}

namespace {
struct WaitReplayLaunches {
    void* values[3] = {};
    int32_t eventIds[3] = {INVALID_EVENT_ID, INVALID_EVENT_ID, INVALID_EVENT_ID};
    ExternalEventRefreshInfo launches[3];

    void AllocateRecordValues(const Event& event)
    {
        for (size_t index = 0U; index < 3U; ++index) {
            ASSERT_EQ(event.Device_()->AllocExpandingPoolEvent(&values[index], &eventIds[index]), RT_ERROR_NONE);
        }
        EXPECT_NE(eventIds[0], eventIds[1]);
        EXPECT_NE(eventIds[1], eventIds[2]);
    }

    void CheckAndRollback(const CaptureModel& model, TaskInfo& task, const rtEvent_t (&events)[3])
    {
        Event* const eventB = rt_ut::UnwrapOrNull<Event>(events[1]);
        Event* const eventC = rt_ut::UnwrapOrNull<Event>(events[2]);
        const Event* const expectedEvents[] = {eventB, eventC, eventC};
        EXPECT_EQ(model.externalEventRefreshLayout_.totalSize, sizeof(uint64_t));
        EXPECT_EQ(task.u.memWaitValueTask.event, rt_ut::UnwrapOrNull<Event>(events[0]));
        EXPECT_TRUE(model.updateInfo_.curApplyUpdateTask.empty());
        ASSERT_EQ(task.updateInfo->updateQueue.size(), 2U);
        auto snapshots = task.updateInfo->updateQueue;
        for (size_t index = 0U; index < 3U; index++) {
            EXPECT_EQ(*RtPtrToPtr<uint64_t*>(launches[index].hostRefresh.get()), RtPtrToValue(values[index]));
            EXPECT_EQ(launches[index].retainedEventResources.size(), 1U);
            if (!launches[index].retainedEventResources.empty()) {
                EXPECT_EQ(launches[index].retainedEventResources.front().event, expectedEvents[index]);
                EXPECT_EQ(launches[index].retainedEventResources.front().eventId, eventIds[index]);
            }
            if (!snapshots.empty()) {
                EXPECT_EQ(snapshots.front().launchNo, index + 1U);
                EXPECT_EQ(snapshots.front().u.eventWaitInfo.event, expectedEvents[index]);
                snapshots.pop();
            }
        }
        EXPECT_EQ(eventB->idMap_[eventIds[0]], 1U);
        EXPECT_EQ(eventC->idMap_[eventIds[1]], 1U);
        EXPECT_EQ(eventC->idMap_[eventIds[2]], 1U);
        RollbackExternalEventRefreshInfo(&launches[0]);
        EXPECT_TRUE(eventB->idMap_.empty());
        EXPECT_EQ(eventC->idMap_[eventIds[1]], 1U);
        EXPECT_EQ(eventC->idMap_[eventIds[2]], 1U);
        RollbackExternalEventRefreshInfo(&launches[1]);
        EXPECT_EQ(eventC->idMap_.count(eventIds[1]), 0U);
        EXPECT_EQ(eventC->idMap_[eventIds[2]], 1U);
        RollbackExternalEventRefreshInfo(&launches[2]);
        EXPECT_TRUE(eventC->idMap_.empty());
    }
};
} // namespace

TEST_F(ExternalEventTaskTest910B, ExternalWaitReplayFreezesEachLaunchAndRefreshesRerecordedEvent)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rt_ut::ExternalWaitCaptureHandles<3> capture;
    WaitReplayLaunches replay;
    ASSERT_NO_FATAL_FAILURE(capture.Create());
    Event* const eventB = rt_ut::UnwrapOrNull<Event>(capture.events[1]);
    Event* const eventC = rt_ut::UnwrapOrNull<Event>(capture.events[2]);
    ASSERT_NO_FATAL_FAILURE(replay.AllocateRecordValues(*eventB));
    ASSERT_NO_FATAL_FAILURE(EnableSoftwareRecord(eventB, static_cast<uint8_t*>(replay.values[0]), replay.eventIds[0]));
    ASSERT_NO_FATAL_FAILURE(EnableSoftwareRecord(eventC, static_cast<uint8_t*>(replay.values[1]), replay.eventIds[1]));
    CaptureModel* model = nullptr;
    TaskInfo* task = nullptr;
    ASSERT_NO_FATAL_FAILURE(CaptureSingleWait(capture, model, task));
    EXPECT_EQ(task->updateInfo, nullptr);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(capture.stream);
    rtTaskParams params = {};
    ASSERT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
    params.eventWaitTaskParams.event = capture.events[1];
    ASSERT_EQ(rtModelTaskSetParams(task, &params), RT_ERROR_NONE);
    ASSERT_NE(task->updateInfo, nullptr);
    EXPECT_EQ(model->PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
    ASSERT_EQ(task->updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(task->updateInfo->updateQueue.front().u.eventWaitInfo.event, eventB);
    params.eventWaitTaskParams.event = capture.events[2];
    ASSERT_EQ(rtModelTaskSetParams(task, &params), RT_ERROR_NONE);

    EXPECT_EQ(model->PrepareExternalEventRefreshInfo(&replay.launches[0]), RT_ERROR_NONE);
    EXPECT_EQ(model->PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
    EXPECT_EQ(model->PrepareExternalEventRefreshInfo(&replay.launches[1]), RT_ERROR_NONE);
    eventC->RefreshEventId(replay.eventIds[2], replay.values[2]);
    EXPECT_EQ(model->PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
    EXPECT_EQ(model->PrepareExternalEventRefreshInfo(&replay.launches[2]), RT_ERROR_NONE);

    replay.CheckAndRollback(*model, *task, capture.events);
}

TEST_F(ExternalEventTaskTest910B, SetParamsChecksRegisteredEventsForBothUpdateOrders)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    for (const bool recordFirst : {false, true}) {
        SCOPED_TRACE(recordFirst);
        rt_ut::ExternalWaitCaptureHandles<3> capture;
        ASSERT_NO_FATAL_FAILURE(capture.Create());
        ASSERT_EQ(capture.Begin(), RT_ERROR_NONE);
        ASSERT_EQ(rtEventRecordWithFlag(capture.events[0], capture.stream, RT_EVENT_RECORD_EXTERNAL), RT_ERROR_NONE);
        ASSERT_EQ(
            rtStreamWaitEventWithFlag(capture.stream, capture.events[1], 0U, RT_EVENT_WAIT_EXTERNAL), RT_ERROR_NONE);
        ASSERT_EQ(capture.End(), RT_ERROR_NONE);
        CaptureModel* const model = UnwrapCaptureModel(capture.model);
        ASSERT_NE(model, nullptr);
        ASSERT_EQ(model->externalRecordEventItems_.size(), 1U);
        ASSERT_EQ(model->externalWaitEventItems_.size(), 1U);
        const auto recordKey = model->externalRecordEventItems_.begin()->first;
        const auto waitKey = model->externalWaitEventItems_.begin()->first;
        Device* const device = model->Context_()->Device_();
        TaskInfo* const record = GetTaskInfo(device, std::get<0>(recordKey), std::get<1>(recordKey));
        TaskInfo* const wait = GetTaskInfo(device, std::get<0>(waitKey), std::get<1>(waitKey));
        ASSERT_NE(record, nullptr);
        ASSERT_NE(wait, nullptr);
        rtTaskParams recordParams = {};
        rtTaskParams waitParams = {};
        ASSERT_EQ(rtModelTaskGetParams(record, &recordParams), RT_ERROR_NONE);
        ASSERT_EQ(rtModelTaskGetParams(wait, &waitParams), RT_ERROR_NONE);
        recordParams.eventRecordTaskParams.event = capture.events[2];
        waitParams.eventWaitTaskParams.event = capture.events[2];
        if (recordFirst) {
            ASSERT_EQ(rtModelTaskSetParams(record, &recordParams), RT_ERROR_NONE);
            EXPECT_EQ(rtModelTaskSetParams(wait, &waitParams), RT_ERROR_NONE);
        } else {
            ASSERT_EQ(rtModelTaskSetParams(wait, &waitParams), RT_ERROR_NONE);
            EXPECT_EQ(rtModelTaskSetParams(record, &recordParams), RT_ERROR_NONE);
        }
        EXPECT_EQ(model->updateInfo_.updateTask.size(), 2U);
    }
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordSetRejectsForeignContextWithoutChangingParams)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rtContext_t originalContext = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&originalContext), RT_ERROR_NONE);
    for (const int32_t deviceId : {0, 1}) {
        SCOPED_TRACE(deviceId);
        rt_ut::ExternalWaitCaptureHandles<2> capture;
        ASSERT_NO_FATAL_FAILURE(capture.Create());
        ASSERT_EQ(capture.Begin(), RT_ERROR_NONE);
        ASSERT_EQ(rtEventRecordWithFlag(capture.events[0], capture.stream, RT_EVENT_RECORD_EXTERNAL), RT_ERROR_NONE);
        ASSERT_EQ(capture.End(), RT_ERROR_NONE);
        CaptureModel* const model = UnwrapCaptureModel(capture.model);
        ASSERT_NE(model, nullptr);
        ASSERT_EQ(model->externalRecordEventItems_.size(), 1U);
        const auto key = model->externalRecordEventItems_.begin()->first;
        TaskInfo* const task = GetTaskInfo(model->Context_()->Device_(), std::get<0>(key), std::get<1>(key));
        ASSERT_NE(task, nullptr);

        rtTaskParams params = {};
        ASSERT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
        params.eventRecordTaskParams.event = capture.events[1];
        ASSERT_EQ(rtModelTaskSetParams(task, &params), RT_ERROR_NONE);

        rtContext_t otherContext = nullptr;
        ASSERT_EQ(rtCtxCreate(&otherContext, 0U, deviceId), RT_ERROR_NONE);
        const ScopeGuard restoreContext([&]() {
            EXPECT_EQ(rtCtxSetCurrent(originalContext), RT_ERROR_NONE);
            EXPECT_EQ(rtCtxDestroy(otherContext), RT_ERROR_NONE);
        });
        rtEvent_t otherEvent = nullptr;
        ASSERT_EQ(rtEventCreateExWithFlag(&otherEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
        const ScopeGuard destroyEvent([&]() {
            EXPECT_EQ(rtCtxSetCurrent(otherContext), RT_ERROR_NONE);
            EXPECT_EQ(rtEventDestroy(otherEvent), RT_ERROR_NONE);
        });
        Event* const candidate = rt_ut::UnwrapOrNull<Event>(otherEvent);
        ASSERT_NE(candidate, nullptr);
        const uint32_t previousRecordFlag = candidate->GetRecordFlag();
        ASSERT_EQ(rtCtxSetCurrent(originalContext), RT_ERROR_NONE);

        params.eventRecordTaskParams.event = otherEvent;
        EXPECT_EQ(rtModelTaskSetParams(task, &params), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(candidate->GetRecordFlag(), previousRecordFlag);
        EXPECT_EQ(task->u.writeValTask.event, rt_ut::UnwrapOrNull<Event>(capture.events[0]));
        rtTaskParams result = {};
        EXPECT_EQ(rtModelTaskGetParams(task, &result), RT_ERROR_NONE);
        EXPECT_EQ(result.type, RT_TASK_EVENT_RECORD);
        EXPECT_EQ(result.eventRecordTaskParams.event, capture.events[1]);
        EXPECT_EQ(result.eventRecordTaskParams.eventFlag, RT_EVENT_DDSYNC_NS);
        EXPECT_EQ(result.eventRecordTaskParams.recordFlag, RT_EVENT_RECORD_EXTERNAL);
    }
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitTimelineUpdateDoesNotScheduleCqeOrSqe)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    const ScopeGuard destroyStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    Event oldEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    Event timelineEvent(nullptr, RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE, nullptr);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = Runtime::Instance()->CurrentContext();
    TaskUpdateInfo taskUpdate = {};
    TaskInfo task = {};
    task.stream = streamObj;
    task.id = 7U;
    task.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    task.isEnabled = 1U;
    task.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    task.updateInfo = &taskUpdate;
    taskUpdate.latestParams.isValid = 1U;
    taskUpdate.latestParams.type = RT_TASK_EVENT_WAIT;
    taskUpdate.latestParams.u.eventWaitUpdateParams.event = &timelineEvent;
    ASSERT_EQ(model.AddExternalWaitEvent(&oldEvent, static_cast<uint32_t>(streamObj->Id_()), task.id), RT_ERROR_NONE);
    model.InsertGraphUpdateTask(&task);
    model.updateInfo_.totalNeedCqeCnt = 5U;
    MOCKER_CPP_VIRTUAL(streamObj->Device_()->Driver_(), &Driver::HostMemAlloc).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    MOCKER_CPP(&CaptureModel::PrepareExternalRecordReplayInfo)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_INVALID_VALUE))
        .then(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
    EXPECT_EQ(model.updateInfo_.launchCnt, 0U);
    EXPECT_TRUE(model.updateInfo_.updateTask.empty());

    EXPECT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
    ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
    EXPECT_EQ(taskUpdate.updateQueue.front().launchNo, 1U);
    EXPECT_EQ(taskUpdate.updateQueue.front().u.eventWaitInfo.event, &timelineEvent);
    EXPECT_EQ(model.externalWaitEventItems_.cbegin()->second, &timelineEvent);
    EXPECT_EQ(model.updateInfo_.totalNeedCqeCnt, 5U);
    EXPECT_EQ(streamObj->GetCqePendingCnt(), 0U);
}

TEST_F(ExternalEventTaskTest910B, SoftwareRecordAllocatesExpectedSqesAndOwnsEventId)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    const struct {
        uint32_t flags;
        uint32_t sqes;
        uint8_t hasTimestamp;
    } cases[] = {{RT_EVENT_WITH_FLAG, 1U, 0U}, {RT_EVENT_TIME_LINE, 2U, 1U}, {RT_EVENT_DEFAULT, 2U, 1U}};
    for (const auto& test : cases) {
        SCOPED_TRACE(test.flags);
        rtEvent_t handle = nullptr;
        ASSERT_EQ(rtEventCreateExWithFlag(&handle, test.flags), RT_ERROR_NONE);
        Event* const event = rt_ut::UnwrapOrNull<Event>(handle);
        ASSERT_NE(event, nullptr);
        ASSERT_EQ(event->TrySwitchToSoftwareMode(), RT_ERROR_NONE);
        TaskInfo task = {};
        InitByStream(&task, stm);
        task.sqeNum = static_cast<uint8_t>(test.sqes);
        // Intercept submission so task inspection cannot race asynchronous recycling.
        MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                       &Stream::AllocTask))
            .expects(once())
            .with(mockcpp::any(), eq(TS_TASK_TYPE_EVENT_RECORD), mockcpp::any(), eq(test.sqes), mockcpp::any())
            .will(returnValue(&task));
        MOCKER_CPP_VIRTUAL(stm->Device_(), &Device::SubmitTask)
            .expects(once())
            .with(eq(&task), mockcpp::any(), mockcpp::any())
            .will(returnValue(RT_ERROR_NONE));
        ASSERT_EQ(rtEventRecord(handle, stream), RT_ERROR_NONE);
        EXPECT_EQ(task.type, TS_TASK_TYPE_MEM_WRITE_VALUE);
        EXPECT_EQ(task.sqeNum, test.sqes);
        EXPECT_EQ(task.u.memWriteValueTask.hasTimestamp, test.hasTimestamp);
        // Submission is mocked; emulate final task ID assignment and SQE construction.
        task.id = 1U;
        rtStarsSqe_t sqes[2] = {};
        ToConstructSqe(&task, sqes, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(event->GetLatestRecord().taskId, task.id);
        ASSERT_NE(event->GetEventAddr(), nullptr);
        EXPECT_EQ(task.u.memWriteValueTask.devAddr, RtPtrToValue(event->GetEventAddr()));
        EXPECT_EQ(task.u.memWriteValueTask.value, 1U);
        EXPECT_EQ(task.u.memWriteValueTask.awSize, RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT);
        EXPECT_EQ(task.u.memWriteValueTask.ownedEventId, event->EventId_());
        ASSERT_EQ(event->idMap_.count(event->EventId_()), 1U);
        EXPECT_EQ(event->idMap_.at(event->EventId_()), 1U);
        GlobalMockObject::verify();
        DoCompleteSuccessForMemWriteValueTask(&task, stm->Device_()->Id_());
        EXPECT_EQ(event->GetLatestRecord().state, RECORDED);
        EXPECT_EQ(task.u.memWriteValueTask.ownedEventId, INVALID_EVENT_ID);
        EXPECT_TRUE(event->idMap_.empty());
        MemWriteTaskUnInit(&task);
        EXPECT_EQ(rtEventDestroy(handle), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, TimelineMemWriteValueBuildsWriteValueAndCqePlaceholder)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    Event timelineEvent(streamObj->Device_(), RT_EVENT_TIME_LINE, nullptr);
    TaskInfo taskInfo = {};
    InitByStream(&taskInfo, streamObj);
    taskInfo.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    taskInfo.u.memWriteValueTask.devAddr = 0x1000ULL;
    taskInfo.u.memWriteValueTask.awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT;
    taskInfo.u.memWriteValueTask.event = &timelineEvent;
    taskInfo.u.memWriteValueTask.ownedEventId = 17;
    taskInfo.u.memWriteValueTask.hasTimestamp = 1U;
    rtStarsSqe_t sqes[2] = {};

    for (const uint64_t addr : {0ULL, 0x1000ULL}) {
        SCOPED_TRACE(addr);
        taskInfo.u.memWriteValueTask.devAddr = addr;
        EXPECT_EQ(GetSendSqeNum(&taskInfo), 2U);
        ToConstructSqe(&taskInfo, sqes, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(
            sqes[0].writeValueSqe.header.type,
            addr == 0ULL ? RT_STARS_SQE_TYPE_INVALID : RT_STARS_SQE_TYPE_WRITE_VALUE);
        EXPECT_EQ(sqes[0].writeValueSqe.header.wr_cqe, 0U);
        EXPECT_EQ(sqes[1].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(sqes[1].phSqe.wr_cqe, 1U);
    }

    taskInfo.u.memWriteValueTask.ownedEventId = INVALID_EVENT_ID;
    EXPECT_EQ(GetSendSqeNum(&taskInfo), 1U);
    taskInfo.u.memWriteValueTask.ownedEventId = 17;
    taskInfo.u.memWriteValueTask.hasTimestamp = 0U;
    EXPECT_EQ(GetSendSqeNum(&taskInfo), 1U);
    taskInfo.u.memWriteValueTask.event = nullptr;
    EXPECT_EQ(GetSendSqeNum(&taskInfo), 1U);

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, NormalWaitSoftwareEventUsesMemWaitValueTask)
{
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    uint8_t recordValue = 0U;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(streamObj, nullptr);
    ASSERT_NE(eventObj, nullptr);
    EnableSoftwareRecord(eventObj, &recordValue, 7);

    // This test checks task construction, not asynchronous HAL execution/recycling.
    TaskInfo taskInfo = {};
    InitByStream(&taskInfo, streamObj);
    constexpr uint32_t sqeNum = MEM_WAIT_SQE_NUM;
    taskInfo.sqeNum = static_cast<uint8_t>(sqeNum);
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .expects(once())
        .with(mockcpp::any(), eq(TS_TASK_TYPE_MEM_WAIT_VALUE), mockcpp::any(), eq(sqeNum), mockcpp::any())
        .will(returnValue(&taskInfo));
    MOCKER_CPP_VIRTUAL(streamObj->Device_(), &Device::SubmitTask)
        .expects(once())
        .with(eq(&taskInfo), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(rtStreamWaitEvent(stream, event), RT_ERROR_NONE);
    TaskInfo* const waitTask = &taskInfo;
    EXPECT_EQ(waitTask->type, TS_TASK_TYPE_MEM_WAIT_VALUE);
    EXPECT_EQ(waitTask->u.memWaitValueTask.devAddr, RtPtrToValue(eventObj->GetEventAddr()));
    EXPECT_EQ(waitTask->u.memWaitValueTask.value, 1U);
    EXPECT_EQ(waitTask->u.memWaitValueTask.awSize, RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT);
    EXPECT_EQ(waitTask->u.memWaitValueTask.ownedEventId, 7);
    ASSERT_EQ(eventObj->idMap_.count(7), 1U);
    EXPECT_EQ(eventObj->idMap_.at(7), 1U);

    GlobalMockObject::verify();
    DoCompleteSuccessForMemWaitValueTask(waitTask, streamObj->Device_()->Id_());
    EXPECT_EQ(waitTask->u.memWaitValueTask.ownedEventId, 7);
    MemWaitTaskUnInit(waitTask);
    EXPECT_EQ(waitTask->u.memWaitValueTask.ownedEventId, INVALID_EVENT_ID);
    EXPECT_TRUE(eventObj->idMap_.empty());
    MemWaitTaskUnInit(waitTask);
    EXPECT_TRUE(eventObj->idMap_.empty());
    // The event value is a stack buffer, not an allocation from the expanding pool.
    eventObj->SetEventAddr(nullptr);
    eventObj->SetEventId(INVALID_EVENT_ID);

    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, WaitUnInitReleasesCurrentAndSharedEventReferences)
{
    rtStream_t handle = nullptr;
    ASSERT_EQ(rtStreamCreate(&handle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(handle);
    ASSERT_NE(stream, nullptr);
    for (const bool current : {true, false}) {
        SCOPED_TRACE(current);
        Event event(stream->Device_(), RT_EVENT_DEFAULT, nullptr);
        event.SoftwareModeEnable();
        constexpr int32_t id = 65537;
        const uint32_t references = current ? 1U : 2U;
        TaskInfo tasks[2] = {};
        for (uint32_t i = 0; i < references; ++i) {
            InitByStream(&tasks[i], stream);
            tasks[i].type = TS_TASK_TYPE_MEM_WAIT_VALUE;
            tasks[i].u.memWaitValueTask.event = &event;
            tasks[i].u.memWaitValueTask.ownedEventId = id;
            event.EventIdCountAdd(id);
        }
        if (current) {
            event.PublishSoftwareRecordResource(nullptr, id, stream->Id_(), 0U, 0U);
        }
        ASSERT_EQ(event.EventId_(), current ? id : INVALID_EVENT_ID);
        MOCKER_CPP_VIRTUAL(stream->Device_(), &Device::FreeExpandingPoolEvent).expects(never());
        for (uint32_t i = 0; i < references; ++i) {
            if (i == 1U) {
                GlobalMockObject::verify();
                MOCKER_CPP_VIRTUAL(stream->Device_(), &Device::FreeExpandingPoolEvent).expects(once()).with(eq(id));
            }
            DoCompleteSuccessForMemWaitValueTask(&tasks[i], stream->Device_()->Id_());
            EXPECT_EQ(tasks[i].u.memWaitValueTask.ownedEventId, id);
            MemWaitTaskUnInit(&tasks[i]);
            EXPECT_EQ(tasks[i].u.memWaitValueTask.ownedEventId, INVALID_EVENT_ID);
            if (i + 1U < references) {
                ASSERT_EQ(event.idMap_.count(id), 1U);
                EXPECT_EQ(event.idMap_.at(id), references - i - 1U);
            } else {
                EXPECT_TRUE(event.idMap_.empty());
            }
            MemWaitTaskUnInit(&tasks[i]);
        }
        GlobalMockObject::verify();
    }
    EXPECT_EQ(rtStreamDestroy(handle), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, MemWriteCqeCompletionAndReferenceLifetime)
{
    rtStream_t handle = nullptr;
    ASSERT_EQ(rtStreamCreate(&handle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(handle);
    ASSERT_NE(stream, nullptr);
    for (const uint32_t flags : {RT_EVENT_WITH_FLAG, RT_EVENT_TIME_LINE}) {
        SCOPED_TRACE(flags);
        for (const bool error : {false, true}) {
            SCOPED_TRACE(error);
            const uint32_t originalError = stream->GetErrCode();
            const ScopeGuard restoreError([&]() { stream->SetErrCode(originalError); });
            Event event(stream->Device_(), flags, nullptr);
            event.SoftwareModeEnable();
            TaskInfo task = {};
            InitByStream(&task, stream);
            ASSERT_EQ(MemWriteValueTaskInit(&task, nullptr, 1U), RT_ERROR_NONE);
            task.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
            task.u.memWriteValueTask.event = &event;
            task.u.memWriteValueTask.ownedEventId = 17;
            task.u.memWriteValueTask.hasTimestamp = (flags == RT_EVENT_TIME_LINE) ? 1U : 0U;
            event.EventIdCountAdd(17);
            event.PublishSoftwareRecordResource(nullptr, 17, stream->Id_(), task.id, 0U);
            rtCqReport_t report = {};
            report.u.timeStamp = 123U;
            report.errorType = error ? RT_STARS_EXIST_ERROR : 0U;
            report.errorCode = error ? TS_ERROR_END_OF_SEQUENCE : 0U;
            auto setResult = g_taskFuncArrays[CHIP_910_B_93].setStarsResultFunc[task.type];
            auto complete = g_taskFuncArrays[CHIP_910_B_93].doCompleteSuccFunc[task.type];
            ASSERT_EQ(setResult, &SetStarsResultForMemWriteValueTask);
            ASSERT_EQ(complete, &DoCompleteSuccessForMemWriteValueTask);
            setResult(&task, report);
            const uint64_t expected = !error && flags == RT_EVENT_TIME_LINE ? 123U : UINT64_MAX;
            EXPECT_EQ(task.u.memWriteValueTask.timestamp, expected);
            EXPECT_EQ(task.errorCode, error ? TS_ERROR_END_OF_SEQUENCE : 0U);
            complete(&task, stream->Device_()->Id_());
            EXPECT_EQ(event.TimeStamp(), expected);
            if (!error) {
                EXPECT_EQ(event.GetLatestRecord().state, RECORDED);
            }
            EXPECT_EQ(task.u.memWriteValueTask.ownedEventId, INVALID_EVENT_ID);
            EXPECT_TRUE(event.idMap_.empty());
            event.SetTimeStamp(UINT64_MAX);
            complete(&task, stream->Device_()->Id_());
            EXPECT_EQ(event.TimeStamp(), UINT64_MAX);
            MemWriteTaskUnInit(&task);
            EXPECT_TRUE(event.idMap_.empty());
            task.u.memWriteValueTask.event = nullptr;
            EXPECT_NO_THROW(complete(&task, stream->Device_()->Id_()));
        }
    }
    EXPECT_EQ(rtStreamDestroy(handle), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, MemWriteCompleteReleasesPendingDestroy)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    rtEvent_t eventHandle = nullptr;
    ASSERT_EQ(rtEventCreate(&eventHandle), RT_ERROR_NONE);
    Event* event = rt_ut::UnwrapOrNull<Event>(eventHandle);
    ASSERT_NE(event, nullptr);
    ASSERT_EQ(event->TrySwitchToSoftwareMode(), RT_ERROR_NONE);
    constexpr int32_t eventId = 41;
    event->PublishSoftwareRecordResource(nullptr, eventId, streamObj->Id_(), 0U, 0U);
    event->EventIdCountAdd(eventId);
    Event* owner = event;
    TryToFreeEventIdAndDestroyEvent(&owner, eventId, true);
    ASSERT_EQ(owner, event);
    TaskInfo task = {};
    InitByStream(&task, streamObj);
    ASSERT_EQ(MemWriteValueTaskInit(&task, nullptr, 1U), RT_ERROR_NONE);
    task.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    task.u.memWriteValueTask.event = event;
    task.u.memWriteValueTask.ownedEventId = eventId;
    auto uninit = g_taskFuncArrays[CHIP_910_B_93].taskUnInitFunc[task.type];
    ASSERT_EQ(uninit, &MemWriteTaskUnInit);
    RawDevice* device = static_cast<RawDevice*>(event->Device_());
    DoCompleteSuccessForMemWriteValueTask(&task, device->Id_());
    EXPECT_EQ(task.u.memWriteValueTask.event, nullptr);
    EXPECT_EQ(task.u.memWriteValueTask.ownedEventId, INVALID_EVENT_ID);
    EXPECT_EQ(device->events_.find(event), device->events_.end());
    uninit(&task);
    EXPECT_EQ(task.u.memWriteValueTask.event, nullptr);
    EXPECT_EQ(task.u.memWriteValueTask.ownedEventId, INVALID_EVENT_ID);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, NormalResetSoftwareEventUsesMemWriteValueTask)
{
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    uint8_t recordValue = 1U;
    Stream* streamObj = nullptr;
    Event* eventObj = nullptr;
    ASSERT_NO_FATAL_FAILURE(CreateRecordedSoftwareEvent(stream, event, streamObj, eventObj, recordValue, 7));

    ASSERT_EQ(rtEventReset(event, stream), RT_ERROR_NONE);
    TaskInfo* resetTask = streamObj->Device_()->GetTaskFactory()->GetTask(
        streamObj->Id_(), static_cast<uint16_t>(streamObj->GetLastTaskId()));
    ASSERT_NE(resetTask, nullptr);
    EXPECT_EQ(resetTask->type, TS_TASK_TYPE_MEM_WRITE_VALUE);
    EXPECT_EQ(resetTask->u.memWriteValueTask.value, 0U);
    EXPECT_EQ(resetTask->u.memWriteValueTask.awSize, RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT);
    EXPECT_TRUE(eventObj->HasReset());

    eventObj->SetEventAddr(nullptr);
    eventObj->SetEventId(INVALID_EVENT_ID);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, NormalWaitSoftwareEventWithoutProducerRejects)
{
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);

    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    ASSERT_EQ(eventObj->TrySwitchToSoftwareMode(), RT_ERROR_NONE);

    EXPECT_NE(rtStreamWaitEvent(stream, event), RT_ERROR_NONE);

    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, PublishSoftwareRecordResourceLifetime)
{
    rtEvent_t event = nullptr;
    uint8_t oldRecordValue = 1U;
    uint8_t newRecordValue = 1U;
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DEFAULT), RT_ERROR_NONE);

    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    EnableSoftwareRecord(eventObj, &oldRecordValue, 7);
    eventObj->EventIdCountAdd(7);

    eventObj->PublishSoftwareRecordResource(&newRecordValue, 8, 0, 0U, 0U);

    EXPECT_EQ(eventObj->GetEventAddr(), &newRecordValue);
    EXPECT_EQ(eventObj->EventId_(), 8);
    eventObj->EventIdCountSub(7);
    EXPECT_EQ(eventObj->GetEventAddr(), &newRecordValue);
    EXPECT_EQ(eventObj->EventId_(), 8);

    eventObj->SetEventAddr(nullptr);
    eventObj->SetEventId(INVALID_EVENT_ID);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, CompleteReleaseFreesOldSoftwareGenerationOnly)
{
    rtEvent_t eventHandle = nullptr;
    uint8_t oldRecordValue = 1U;
    uint8_t currentRecordValue = 1U;
    ASSERT_EQ(rtEventCreateExWithFlag(&eventHandle, RT_EVENT_DEFAULT), RT_ERROR_NONE);
    Event* event = rt_ut::UnwrapOrNull<Event>(eventHandle);
    ASSERT_NE(event, nullptr);
    ASSERT_EQ(event->TrySwitchToSoftwareMode(), RT_ERROR_NONE);
    event->PublishSoftwareRecordResource(&oldRecordValue, 7, 0, 0U, 0U);
    event->EventIdCountAdd(7);
    event->PublishSoftwareRecordResource(&currentRecordValue, 8, 0, 0U, 0U);
    MOCKER_CPP_VIRTUAL(event->Device_(), &Device::FreeExpandingPoolEvent).expects(once()).with(eq(7));
    Event* owner = event;
    TryToFreeEventIdAndDestroyEvent(&owner, 7, false);
    EXPECT_EQ(event->idMap_.find(7), event->idMap_.end());
    EXPECT_EQ(event->GetEventAddr(), &currentRecordValue);
    EXPECT_EQ(event->EventId_(), 8);
    event->SetEventAddr(nullptr);
    event->SetEventId(INVALID_EVENT_ID);
    EXPECT_EQ(rtEventDestroy(eventHandle), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, PublishSoftwareRecordResourceFreesStaleEvent)
{
    rtEvent_t event = nullptr;
    uint8_t oldRecordValue = 1U;
    uint8_t newRecordValue = 1U;
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DEFAULT), RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    EnableSoftwareRecord(eventObj, &oldRecordValue, 7);
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::FreeExpandingPoolEvent).stubs().will(ignoreReturnValue());

    eventObj->PublishSoftwareRecordResource(&newRecordValue, 8, 0, 0U, 0U);

    EXPECT_EQ(eventObj->GetEventAddr(), &newRecordValue);
    EXPECT_EQ(eventObj->EventId_(), 8);
    eventObj->SetEventAddr(nullptr);
    eventObj->SetEventId(INVALID_EVENT_ID);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, EventIdCountSubFreesCurrentHardwareId)
{
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DEFAULT), RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    eventObj->SetEventId(9);
    eventObj->isHardwareMode_ = true;
    eventObj->isNewMode_ = true;
    eventObj->isIdAllocFromDrv_ = true;
    eventObj->idMap_[9] = 0U;
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::IsSupportEventPool).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::FreeEventIdFromDrv).stubs().will(returnValue(RT_ERROR_NONE));

    eventObj->EventIdCountSub(9, true);

    EXPECT_EQ(eventObj->EventId_(), INVALID_EVENT_ID);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, EventBusyAndFreeBranchesUseIdMap)
{
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DEFAULT), RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    eventObj->SetEventId(11);
    eventObj->isIdAllocFromDrv_ = true;
    eventObj->idMap_[11] = 0U;
    MOCKER_CPP_VIRTUAL(eventObj->Device_(), &Device::FreeEventIdFromDrv).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_TRUE(eventObj->HasPendingBusyWork());
    EXPECT_FALSE(eventObj->TryFreeEventIdAndCheckCanBeDelete(11, false));
    EXPECT_EQ(eventObj->EventId_(), INVALID_EVENT_ID);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, SoftwareEventWaitFirstReturnsSuccess)
{
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);
    eventObj->SoftwareModeEnable();
    eventObj->isNewMode_ = true;

    EXPECT_EQ(eventObj->Wait(rt_ut::UnwrapOrNull<Stream>(stream), static_cast<uint32_t>(-1)), RT_ERROR_NONE);

    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, SoftwareEventWaitSubmitFailureRecyclesTask)
{
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    uint8_t recordValue = 1U;
    Stream* streamObj = nullptr;
    Event* eventObj = nullptr;
    ASSERT_NO_FATAL_FAILURE(CreateRecordedSoftwareEvent(stream, event, streamObj, eventObj, recordValue, 7));
    MOCKER_CPP_VIRTUAL(streamObj->Device_(), &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_NE(eventObj->Wait(streamObj, static_cast<uint32_t>(-1)), RT_ERROR_NONE);
    EXPECT_TRUE(eventObj->idMap_.empty());

    eventObj->SetEventAddr(nullptr);
    eventObj->SetEventId(INVALID_EVENT_ID);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, EndGraphNotifyWaitOwnerAllocationFailureKeepsReplayResources)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Notify notify(0, 0U);
    notify.notifyid_ = 0U;
    CaptureModel captureModel;
    captureModel.context_ = streamObj->Context_();
    captureModel.SetSoftwareSqEnable();
    std::vector<EventResource> retainedResources;
    retainedResources.push_back({nullptr, 0U, INVALID_EVENT_ID});
    captureModel.curReplayExternalEventsRes_ = &retainedResources;
    notify.SetEndGraphModel(&captureModel);
    MOCKER(static_cast<NothrowNewFunc>(&operator new)).expects(once()).will(invoke(NothrowNewFail));

    EXPECT_EQ(notify.EndGraphWait(streamObj, 0U), RT_ERROR_MEMORY_ALLOCATION);

    EXPECT_EQ(retainedResources.size(), 1U);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, EndGraphNotifyWaitSubmitFailureReleasesExternalWaitRetainedOwner)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Notify notify(0, 0U);
    notify.notifyid_ = 0U;
    Event event(streamObj->Device_(), RT_EVENT_DEFAULT, nullptr);
    CaptureModel captureModel;
    captureModel.context_ = streamObj->Context_();
    captureModel.SetSoftwareSqEnable();
    uint8_t eventStatus = 1U;
    const int32_t eventId = 7;
    EnableSoftwareRecord(&event, &eventStatus, eventId);
    event.EventIdCountAdd(eventId);
    std::vector<EventResource> retainedResources;
    retainedResources.push_back({&event, reinterpret_cast<uint64_t>(&eventStatus), eventId});
    captureModel.curReplayExternalEventsRes_ = &retainedResources;
    notify.SetEndGraphModel(&captureModel);
    MOCKER_CPP_VIRTUAL(streamObj->Device_(), &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(notify.EndGraphWait(streamObj, 0U), RT_ERROR_DRV_ERR);

    EXPECT_TRUE(retainedResources.empty());
    EXPECT_EQ(event.idMap_.find(eventId), event.idMap_.end());
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordRefreshSlotUsesStarsWriteValuePtr)
{
    rtStream_t stream = nullptr;
    rtModel_t captureMdlHandle = nullptr;
    rtModel_t modelHandle = nullptr;
    RtStarsWriteValuePtrDst slot = {};
    const uint64_t eventAddr = 0x123456789ABCU;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, nullptr, &captureMdlHandle), RT_ERROR_NONE);
    CaptureModel* model = UnwrapCaptureModel(captureMdlHandle);
    ASSERT_NE(model, nullptr);

    EXPECT_EQ(FillExternalRecordRefreshEntry(nullptr, eventAddr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(FillExternalRecordRefreshEntry(&slot, eventAddr), RT_ERROR_NONE);

    EXPECT_EQ(slot.awcache, 2U);
    EXPECT_EQ(slot.va, 1U);
    EXPECT_EQ(slot.awsize, RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT);
    EXPECT_EQ(slot.write_addr_low, static_cast<uint32_t>(eventAddr & 0xFFFFFFFFU));
    EXPECT_EQ(slot.write_addr_high, static_cast<uint32_t>((eventAddr >> 32U) & 0x1FFFFU));
    EXPECT_EQ(slot.write_value_part[0], 1U);
    EXPECT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalRefreshRejectsInvalidLaunchInputs)
{
    rtStream_t stream = nullptr;
    rtModel_t captureMdlHandle = nullptr;
    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, nullptr, &captureMdlHandle), RT_ERROR_NONE);
    CaptureModel* model = UnwrapCaptureModel(captureMdlHandle);
    ASSERT_NE(model, nullptr);
    ExternalEventRefreshInfo launch;
    uint8_t deviceTable = 0U;
    model->externalEventRefreshLayout_.totalSize = sizeof(deviceTable);

    EXPECT_EQ(
        SubmitExternalEventRefreshInfo(nullptr, &launch, nullptr, sizeof(deviceTable), model->Id_()),
        RT_ERROR_STREAM_NULL);
    EXPECT_EQ(
        SubmitExternalEventRefreshInfo(
            rt_ut::UnwrapOrNull<Stream>(stream), nullptr, nullptr, sizeof(deviceTable), model->Id_()),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        SubmitExternalEventRefreshInfo(
            rt_ut::UnwrapOrNull<Stream>(stream), &launch, nullptr, sizeof(deviceTable), model->Id_()),
        RT_ERROR_INVALID_VALUE);
    model->externalEventRefreshDeviceBase_ = &deviceTable;
    EXPECT_EQ(
        SubmitExternalEventRefreshInfo(
            rt_ut::UnwrapOrNull<Stream>(stream), &launch, model->externalEventRefreshDeviceBase_, sizeof(deviceTable),
            model->Id_()),
        RT_ERROR_INVALID_VALUE);

    launch.hostRefresh.reset(new uint8_t[sizeof(deviceTable)](), std::default_delete<uint8_t[]>());
    MOCKER(MemcopyAsync).stubs().will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        SubmitExternalEventRefreshInfo(
            rt_ut::UnwrapOrNull<Stream>(stream), &launch, model->externalEventRefreshDeviceBase_, sizeof(deviceTable),
            model->Id_()),
        RT_ERROR_NONE);
    model->externalEventRefreshDeviceBase_ = nullptr;
    EXPECT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalEventRefreshLayoutAllocationFailureResetsState)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    rtModel_t captureMdlHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&event, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, nullptr, &captureMdlHandle), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecordWithFlag(event, stream, RT_EVENT_RECORD_EXTERNAL), RT_ERROR_NONE);

    CaptureModel* model = UnwrapCaptureModel(captureMdlHandle);
    ASSERT_NE(model, nullptr);
    MOCKER_CPP_VIRTUAL(model->context_->Device_()->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_NE(model->FinalizeExternalRefreshTable(), RT_ERROR_NONE);

    EXPECT_EQ(model->externalEventRefreshDeviceBase_, nullptr);
    EXPECT_EQ(model->externalEventRefreshLayout_.totalSize, 0U);
    rtModel_t modelHandle = nullptr;
    EXPECT_NE(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalLaunchRollbackAndPrepareRejectInvalidEntries)
{
    rtStream_t stream = nullptr;
    rtEvent_t event = nullptr;
    rtModel_t captureMdlHandle = nullptr;
    rtModel_t modelHandle = nullptr;
    uint8_t recordValue = 1U;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreate(&event), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, nullptr, &captureMdlHandle), RT_ERROR_NONE);
    CaptureModel* model = UnwrapCaptureModel(captureMdlHandle);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(eventObj, nullptr);
    ExternalEventRefreshInfo launch;
    launch.hostRefresh.reset(new uint8_t[sizeof(uint64_t)](), std::default_delete<uint8_t[]>());

    launch.preparedRecords.push_back({eventObj, RtPtrToValue(&recordValue), 7});
    RollbackExternalEventRefreshInfo(&launch);
    launch.preparedRecords.push_back({nullptr, 0U, INVALID_EVENT_ID});
    CommitExternalEventRecords(&launch);
    launch.preparedRecords.push_back({eventObj, 0U, INVALID_EVENT_ID});
    CommitExternalEventRecords(&launch);
    model->externalEventRefreshLayout_.totalSize = sizeof(uint64_t);
    model->externalEventRefreshHostTemplate_.reset(new uint8_t[sizeof(uint64_t)](), std::default_delete<uint8_t[]>());
    ASSERT_EQ(model->AddExternalRecordEvent(nullptr, 0U, 0U), RT_ERROR_NONE);
    EXPECT_EQ(model->PrepareExternalEventRefreshInfo(&launch), RT_ERROR_INVALID_VALUE);
    model->externalRecordEventItems_.clear();
    ASSERT_EQ(model->AddExternalWaitEvent(nullptr, 0U, 0U), RT_ERROR_NONE);
    EXPECT_EQ(model->PrepareExternalEventRefreshInfo(&launch), RT_ERROR_EVENT_NULL);
    model->externalWaitEventItems_.clear();

    EXPECT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(event), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalTaskSqeBuildRejectsInvalidTaskRefs)
{
    rtStream_t stream = nullptr;
    rtModel_t captureMdlHandle = nullptr;
    rtModel_t modelHandle = nullptr;
    TaskInfo taskInfo = {};
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, nullptr, &captureMdlHandle), RT_ERROR_NONE);
    CaptureModel* model = UnwrapCaptureModel(captureMdlHandle);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(streamObj, nullptr);
    Stream* captureStream = streamObj->GetCaptureStream();
    ASSERT_NE(captureStream, nullptr);

    EXPECT_EQ(UpdateHostSqeBufferByTask(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_INVALID_VALUE);
    taskInfo.stream = streamObj;
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(model->AddExternalRecordEvent(nullptr, streamObj->Id_(), 0U), RT_ERROR_NONE);
    EXPECT_EQ(model->RebuildAllExternalTaskSqes(), RT_ERROR_INVALID_VALUE);
    model->externalRecordEventItems_.clear();
    ASSERT_EQ(model->AddExternalWaitEvent(nullptr, streamObj->Id_(), 0U), RT_ERROR_NONE);
    EXPECT_EQ(model->RebuildAllExternalTaskSqes(), RT_ERROR_INVALID_VALUE);
    model->externalWaitEventItems_.clear();

    EXPECT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalTaskSqeBuildSkipsNullBuffer)
{
    rtStream_t stream = nullptr;
    rtModel_t captureMdlHandle = nullptr;
    rtModel_t modelHandle = nullptr;
    TaskInfo taskInfo = {};
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, nullptr, &captureMdlHandle), RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(UnwrapCaptureModel(captureMdlHandle), nullptr);
    ASSERT_NE(streamObj, nullptr);
    Stream* captureStream = streamObj->GetCaptureStream();
    ASSERT_NE(captureStream, nullptr);

    uint8_t sqeBuffer[sizeof(rtStarsSqe_t) * MEM_WAIT_SQE_NUM] = {};
    uint8_t funcCallMem[sizeof(RtStarsExternalWaitFuncCall)] = {};
    uint32_t oldSqeBufferSize = captureStream->sqeBufferSize_;
    uint8_t* oldSqeBuffer = captureStream->sqeBuffer_;
    taskInfo.stream = captureStream;
    ASSERT_EQ(CaptureWaitExternalTaskInit(&taskInfo, nullptr, &sqeBuffer[0]), RT_ERROR_NONE);
    taskInfo.u.memWaitValueTask.funcCallSvmMem2 = funcCallMem;
    taskInfo.u.memWaitValueTask.funCallMemSize2 = sizeof(funcCallMem);
    EXPECT_TRUE(NeedReBuildSqe(&taskInfo));
    captureStream->SetSqeBuffer(sqeBuffer);
    captureStream->SetSqeBufferSize(0U);
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_INVALID_VALUE);
    captureStream->SetSqeBufferSize(sizeof(sqeBuffer));
    ASSERT_EQ(memset_s(sqeBuffer, sizeof(sqeBuffer), 0x5A, sizeof(sqeBuffer)), EOK);
    MOCKER_CPP_VIRTUAL(captureStream->Device_()->Driver_(), &Driver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    taskInfo.sqeNum = MEM_WAIT_V2_SQE_NUM;
    captureStream->SetSqeBufferSize(sizeof(sqeBuffer));
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_NONE);
    EXPECT_EQ(GetSendSqeNum(&taskInfo), MEM_WAIT_V2_SQE_NUM);
    const size_t untouchedOffset = sizeof(rtStarsSqe_t) * MEM_WAIT_V2_SQE_NUM;
    for (size_t i = untouchedOffset; i < sizeof(sqeBuffer); ++i) {
        EXPECT_EQ(sqeBuffer[i], 0x5A);
    }
    captureStream->SetSqeBuffer(oldSqeBuffer);
    captureStream->SetSqeBufferSize(oldSqeBufferSize);
    TaskUnInitProc(&taskInfo);

    EXPECT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitPlaceholderSqeSkipsFuncCallCopy)
{
    rtStream_t stream = nullptr;
    TaskInfo taskInfo = {};
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    taskInfo.stream = streamObj;
    taskInfo.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    taskInfo.typeName = "CAPTURE_WAIT_EXTERNAL";
    taskInfo.sqeNum = static_cast<uint8_t>(GetSendSqeNum(&taskInfo));
    rtStarsSqe_t sqes[MEM_WAIT_V2_SQE_NUM] = {};
    MOCKER_CPP_VIRTUAL(streamObj->Device_()->Driver_(), &Driver::MemCopySync).expects(never());
    ToConstructSqe(&taskInfo, sqes, TaskSqeInfo{0ULL, 0ULL});
    for (uint32_t i = 0U; i < MEM_WAIT_V2_SQE_NUM; ++i) {
        EXPECT_EQ(sqes[i].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(sqes[i].phSqe.task_type, TS_TASK_TYPE_NOP);
    }

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordCapturePlaceholderKeepsDefaultCqe)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    TaskInfo taskInfo = {};
    taskInfo.stream = streamObj;
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.typeName = "CAPTURE_RECORD_EXTERNAL";
    taskInfo.u.writeValTask.cqeFlag = TASK_WR_CQE_ALWAYS;
    taskInfo.sqeNum = static_cast<uint8_t>(GetSendSqeNum(&taskInfo));
    rtStarsSqe_t sqes[2] = {};

    EXPECT_EQ(GetSendSqeNum(&taskInfo), 2U);
    ToConstructSqe(&taskInfo, sqes, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqes[0].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqes[0].phSqe.wr_cqe, 0U);
    EXPECT_EQ(sqes[1].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqes[1].phSqe.wr_cqe, 0U);
    EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);

    taskInfo.u.writeValTask.cqeFlag = TASK_WR_CQE_NEVER;
    ToConstructSqe(&taskInfo, sqes, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqes[0].phSqe.wr_cqe, 0U);
    EXPECT_EQ(sqes[1].phSqe.wr_cqe, 0U);
    EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_NEVER);

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordMaterializedBuildsWriteValueThenCqePlaceholder)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    TaskInfo taskInfo = {};
    taskInfo.stream = streamObj;
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.typeName = "CAPTURE_RECORD_EXTERNAL";
    taskInfo.u.writeValTask.sqeAddr = 0x1000ULL;
    taskInfo.u.writeValTask.ptrFlag = 1U;
    taskInfo.u.writeValTask.cqeFlag = TASK_WR_CQE_NEVER;
    rtStarsSqe_t sqes[2] = {};

    EXPECT_EQ(GetSendSqeNum(&taskInfo), 2U);
    ToConstructSqe(&taskInfo, sqes, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqes[0].writeValuePtrSqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqes[0].writeValuePtrSqe.header.wr_cqe, 0U);
    EXPECT_EQ(sqes[1].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqes[1].phSqe.wr_cqe, 0U);
    EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_NEVER);

    taskInfo.u.writeValTask.cqeFlag = TASK_WR_CQE_ALWAYS;
    ToConstructSqe(&taskInfo, sqes, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqes[0].writeValuePtrSqe.header.wr_cqe, 0U);
    EXPECT_EQ(sqes[1].phSqe.wr_cqe, 1U);
    EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, TimelineCqeDoesNotConsumeNonTimelineUpdateItem)
{
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = Runtime::Instance()->CurrentContext();
    TaskInfo taskInfo = {};
    TaskUpdateInfo updateInfo = {};
    TaskUpdateItem updateItem = {};
    updateItem.hasParams = true;
    const rtCqReport_t logicCq = {};

    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.updateInfo = &updateInfo;
    updateItem.launchNo = 2U;
    updateItem.u.eventRecordInfo.event = nullptr;
    updateItem.u.eventRecordInfo.expectCqeNo = 0U;
    updateInfo.updateQueue.push(updateItem);

    model.ProcessExternalRecordNormalCqe(&taskInfo, logicCq);

    EXPECT_EQ(taskInfo.u.writeValTask.recvCqeNo, 0U);
    EXPECT_EQ(updateInfo.updateQueue.size(), 1U);
    EXPECT_EQ(taskInfo.u.writeValTask.event, nullptr);
    EXPECT_EQ(model.updateInfo_.totalRecvCqeCnt.Value(), 0U);
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordUpdateBuildsSqeRefreshAndConsumesTimelineCqe)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    rtStarsSqe_t deviceSqes[2] = {};
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(deviceSqes)));

    Event oldEvent(nullptr, RT_EVENT_DEFAULT, nullptr);
    Event timelineEvent(nullptr, RT_EVENT_TIME_LINE, nullptr);
    Event waitEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = Runtime::Instance()->CurrentContext();

    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    taskInfo.stream = streamObj;
    taskInfo.id = 7U;
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.sqeNum = static_cast<uint8_t>(GetSendSqeNum(&taskInfo));
    taskInfo.updateInfo = &taskUpdate;
    taskInfo.isEnabled = 1U;
    taskInfo.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    taskInfo.u.writeValTask.cqeFlag = TASK_WR_CQE_NEVER;
    taskUpdate.latestParams.type = RT_TASK_EVENT_RECORD;
    taskUpdate.latestParams.isValid = 1U;
    taskUpdate.latestParams.u.eventRecordUpdateParams.event = &timelineEvent;

    const uint32_t streamId = static_cast<uint32_t>(streamObj->Id_());
    ASSERT_EQ(model.AddExternalRecordEvent(&oldEvent, streamId, taskInfo.id), RT_ERROR_NONE);
    ASSERT_EQ(model.AddExternalWaitEvent(&waitEvent, streamId, taskInfo.id + 1U), RT_ERROR_NONE);
    model.InsertGraphUpdateTask(&taskInfo);

    ASSERT_EQ(model.CheckUpdateTask(), RT_ERROR_NONE);
    EXPECT_EQ(model.externalRecordEventItems_.begin()->second, &oldEvent);
    EXPECT_EQ(model.updateInfo_.updateTask.count(&taskInfo), 1U);
    model.SwapUpdateTask();
    EXPECT_TRUE(model.updateInfo_.updateTask.empty());
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&taskInfo), 1U);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    MOCKER(UpdateSqeBufferAndInitCopyBuffer).expects(once()).will(invoke(BuildGraphUpdateSqes));
    ASSERT_EQ(model.PrepareTaskUpdate(&taskInfo, dsts, srcs, sizes), RT_ERROR_NONE);
    EXPECT_EQ(model.externalRecordEventItems_.begin()->second, &timelineEvent);
    taskUpdate.latestParams.u.eventRecordUpdateParams.event = &waitEvent;
    model.InsertGraphUpdateTask(&taskInfo);
    ASSERT_EQ(dsts.size(), 1U);
    ASSERT_EQ(srcs.size(), 1U);
    ASSERT_EQ(sizes.size(), 1U);
    ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
    EXPECT_EQ(srcs[0], taskUpdate.updateQueue.front().hostSqeBuffer.get());
    EXPECT_EQ(sizes[0], sizeof(rtStarsSqe_t) * 2U);
    EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);
    ASSERT_EQ(model.PrepareExternalRecordReplayInfo(), RT_ERROR_NONE);
    EXPECT_EQ(taskInfo.u.writeValTask.expectCqeCnt, 1U);
    EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);
    EXPECT_EQ(streamObj->GetCqePendingCnt(), 1U);
    ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
    EXPECT_EQ(taskUpdate.updateQueue.front().u.eventRecordInfo.event, &timelineEvent);
    EXPECT_EQ(model.updateInfo_.updateTask.count(&taskInfo), 1U);

    uint8_t eventValue = 0U;
    timelineEvent.PublishSoftwareRecordResource(&eventValue, 17, streamObj->Id_(), taskInfo.id, 1U);
    rtCqReport_t logicCq = {};
    logicCq.u.timeStamp = 123U;
    model.ProcessExternalRecordNormalCqe(&taskInfo, logicCq);

    EXPECT_EQ(taskInfo.u.writeValTask.recvCqeNo, 1U);
    EXPECT_EQ(taskInfo.u.writeValTask.event, &timelineEvent);
    EXPECT_TRUE(taskUpdate.updateQueue.empty());
    EXPECT_EQ(model.updateInfo_.totalRecvCqeCnt.Value(), 1U);
    EXPECT_EQ(streamObj->GetCqePendingCnt(), 0U);
    EXPECT_EQ(timelineEvent.TimeStamp(), 123U);

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, CompletedUpdateItemsStopAtFutureLaunch)
{
    Event firstEvent(nullptr, RT_EVENT_DEFAULT, nullptr);
    Event secondEvent(nullptr, RT_EVENT_DEFAULT, nullptr);
    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.updateInfo = &taskUpdate;

    TaskUpdateItem firstItem = {};
    firstItem.hasParams = true;
    firstItem.launchNo = 1U;
    firstItem.u.eventRecordInfo.event = &firstEvent;
    TaskUpdateItem secondItem = {};
    secondItem.hasParams = true;
    secondItem.launchNo = 3U;
    secondItem.u.eventRecordInfo.event = &secondEvent;
    taskUpdate.updateQueue.push(firstItem);
    taskUpdate.updateQueue.push(secondItem);

    PopCompletedUpdateItems(nullptr, 1U);
    PopCompletedUpdateItems(&taskInfo, 1U);
    EXPECT_EQ(taskInfo.u.writeValTask.event, &firstEvent);
    ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
    EXPECT_EQ(taskUpdate.updateQueue.front().launchNo, 3U);

    PopCompletedUpdateItems(&taskInfo, 3U);
    EXPECT_EQ(taskInfo.u.writeValTask.event, &secondEvent);
    EXPECT_TRUE(taskUpdate.updateQueue.empty());

    TaskInfo commonTask = {};
    commonTask.type = TS_TASK_TYPE_MEMCPY;
    TaskUpdateItemPostProc(&commonTask, firstItem);
}

namespace {
void QueueWaitSnapshots(TaskUpdateInfo& update, Event& firstEvent, Event& nextEvent)
{
    TaskUpdateItem first = {};
    first.hasParams = true;
    first.launchNo = 1U;
    first.u.eventWaitInfo.event = &firstEvent;
    TaskUpdateItem next = {};
    next.hasParams = true;
    next.launchNo = 2U;
    next.u.eventWaitInfo.event = &nextEvent;
    update.updateQueue.push(first);
    update.updateQueue.push(next);
}
} // namespace

TEST_F(ExternalEventTaskTest910B, EndGraphRetiresWaitSnapshotsBeforeReleaseAndUninitIsIdempotent)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    const ScopeGuard destroyStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    Event oldEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    Event firstEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    Event nextEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = streamObj->Context_();
    for (const bool complete : {true, false}) {
        SCOPED_TRACE(complete);
        TaskUpdateInfo update = {};
        TaskInfo waitTask = {};
        waitTask.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
        waitTask.updateInfo = &update;
        waitTask.u.memWaitValueTask.event = &oldEvent;
        update.latestParams.type = RT_TASK_EVENT_WAIT;
        update.latestParams.isValid = 1U;
        update.latestParams.u.eventWaitUpdateParams.event = &nextEvent;
        QueueWaitSnapshots(update, firstEvent, nextEvent);
        TaskInfo endGraph = {};
        endGraph.stream = streamObj;
        auto& end = endGraph.u.endGraphNotifyWaitTask;
        end.launchNo = 1U;
        end.endGraphModel = &model;
        end.isSoftwareSqCaptureModel = true;
        end.updateTask = new std::set<TaskInfo*>({&waitTask});
        end.externalEventsRes = new std::vector<EventResource>({{&firstEvent, 0x1000U, 7}});
        uint32_t waitResourceReleaseCount = 0U;
        MockWaitResourceRelease(waitTask, waitResourceReleaseCount);

        if (complete) {
            DoCompleteSuccessForEndGraphNotifyWaitTask(&endGraph, streamObj->Device_()->Id_());
        } else {
            MOCKER_CPP(&Context::ModelIsExistInContext)
                .stubs()
                .with(eq(static_cast<const Model*>(&model)))
                .will(returnValue(true));
            EndGraphNotifyWaitTaskUnInit(&endGraph);
        }

        EXPECT_EQ(waitResourceReleaseCount, 1U);
        EXPECT_EQ(waitTask.u.memWaitValueTask.event, &firstEvent);
        EXPECT_EQ(end.updateTask, nullptr);
        EXPECT_EQ(end.externalEventsRes, nullptr);
        EndGraphNotifyWaitTaskUnInit(&endGraph);
        EndGraphNotifyWaitTaskUnInit(&endGraph);
        EXPECT_EQ(waitResourceReleaseCount, 1U);
        ASSERT_EQ(update.updateQueue.size(), 1U);
        EXPECT_EQ(update.updateQueue.front().launchNo, 2U);
        EXPECT_EQ(waitTask.u.memWaitValueTask.event, &firstEvent);
        EXPECT_EQ(update.latestParams.u.eventWaitUpdateParams.event, &nextEvent);
        PopCompletedUpdateItems(&waitTask, 2U);
        EXPECT_TRUE(update.updateQueue.empty());
        EXPECT_EQ(waitTask.u.memWaitValueTask.event, &nextEvent);
        TaskUpdateItem empty = {};
        TaskUpdateItemPostProc(&waitTask, empty);
        EXPECT_EQ(waitTask.u.memWaitValueTask.event, &nextEvent);
        GlobalMockObject::verify();
    }
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitWithoutSetParamsReplaysWithoutUpdateInfo)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rt_ut::ExternalWaitCaptureHandles<1> capture;
    ASSERT_NO_FATAL_FAILURE(capture.Create());
    CaptureModel* model = nullptr;
    TaskInfo* waitTask = nullptr;
    ASSERT_NO_FATAL_FAILURE(CaptureSingleWait(capture, model, waitTask));
    model->SetSoftwareSqEnable();
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(capture.stream);
    EXPECT_EQ(waitTask->updateInfo, nullptr);
    Notify notify(0, 0U);
    notify.SetEndGraphModel(model);
    for (uint32_t round = 1U; round <= 20U; ++round) {
        SCOPED_TRACE(round);
        ASSERT_EQ(model->PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
        ExternalEventRefreshInfo launch;
        ASSERT_EQ(model->PrepareExternalEventRefreshInfo(&launch), RT_ERROR_NONE);
        EXPECT_EQ(model->updateInfo_.launchCnt, round);
        TaskInfo endGraph = {};
        endGraph.stream = streamObj;
        ASSERT_EQ(EndGraphNotifyWaitTaskInit(&endGraph, 0U, 0U, &notify), RT_ERROR_NONE);
        EXPECT_EQ(endGraph.u.endGraphNotifyWaitTask.updateTask, nullptr);
        EXPECT_TRUE(model->updateInfo_.curApplyUpdateTask.empty());

        DoCompleteSuccessForEndGraphNotifyWaitTask(&endGraph, streamObj->Device_()->Id_());

        EXPECT_EQ(waitTask->updateInfo, nullptr);
        EXPECT_EQ(waitTask->u.memWaitValueTask.event, rt_ut::UnwrapOrNull<Event>(capture.events[0]));
        EXPECT_EQ(endGraph.u.endGraphNotifyWaitTask.updateTask, nullptr);
        EndGraphNotifyWaitTaskUnInit(&endGraph);
        EndGraphNotifyWaitTaskUnInit(&endGraph);
    }
}

TEST_F(ExternalEventTaskTest910B, EndGraphPartialInitFailureUninitReleasesResourcesOnce)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    const ScopeGuard destroyStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    Event event(streamObj->Device_(), RT_EVENT_DDSYNC_NS, nullptr);
    void* value = nullptr;
    int32_t eventId = INVALID_EVENT_ID;
    ASSERT_EQ(streamObj->Device_()->AllocExpandingPoolEvent(&value, &eventId), RT_ERROR_NONE);
    EnableSoftwareRecord(&event, static_cast<uint8_t*>(value), eventId);
    event.EventIdCountAdd(eventId);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = streamObj->Context_();
    model.SetSoftwareSqEnable();
    TaskInfo waitTask = {};
    waitTask.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    model.updateInfo_.curApplyUpdateTask.insert(&waitTask);
    std::vector<EventResource> resources = {{&event, RtPtrToValue(value), eventId}};
    model.curReplayExternalEventsRes_ = &resources;
    Notify notify(0, 0U);
    notify.SetEndGraphModel(&model);
    TaskInfo endGraph = {};
    endGraph.stream = streamObj;
    MOCKER(static_cast<NothrowNewFunc>(&operator new))
        .expects(once())
        .with(eq(sizeof(std::vector<EventResource>)))
        .will(invoke(+[](size_t size, const std::nothrow_t&) { return ::operator new(size); }));
    MOCKER(static_cast<NothrowNewFunc>(&operator new))
        .expects(once())
        .with(eq(sizeof(std::set<TaskInfo*>)))
        .will(returnValue(static_cast<void*>(nullptr)));

    EXPECT_EQ(EndGraphNotifyWaitTaskInit(&endGraph, 0U, 0U, &notify), RT_ERROR_MEMORY_ALLOCATION);

    EXPECT_TRUE(resources.empty());
    EXPECT_EQ(event.idMap_[eventId], 1U);
    EXPECT_EQ(endGraph.u.endGraphNotifyWaitTask.updateTask, nullptr);
    ASSERT_NE(endGraph.u.endGraphNotifyWaitTask.externalEventsRes, nullptr);
    EndGraphNotifyWaitTaskUnInit(&endGraph);
    EXPECT_TRUE(event.idMap_.empty());
    EXPECT_EQ(endGraph.u.endGraphNotifyWaitTask.externalEventsRes, nullptr);
    EndGraphNotifyWaitTaskUnInit(&endGraph);
    EXPECT_TRUE(event.idMap_.empty());
}

TEST_F(ExternalEventTaskTest910B, NonTimelineExternalRecordUpdateItemIsNotEnqueuedOnFollowingLaunch)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    Event oldEvent(nullptr, 0U, nullptr);
    Event updatedEvent(nullptr, 0U, nullptr);
    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    taskInfo.stream = streamObj;
    taskInfo.id = 1U;
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.updateInfo = &taskUpdate;
    taskInfo.isEnabled = 1U;
    taskInfo.u.writeValTask.cqeFlag = TASK_WR_CQE_NEVER;
    taskUpdate.latestParams.u.eventRecordUpdateParams.event = &updatedEvent;
    taskUpdate.latestParams.isValid = 1U;
    taskInfo.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);

    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = Runtime::Instance()->CurrentContext();
    ASSERT_EQ(
        model.AddExternalRecordEvent(&oldEvent, static_cast<uint32_t>(streamObj->Id_()), taskInfo.id), RT_ERROR_NONE);
    model.InsertGraphUpdateTask(&taskInfo);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));

    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    ASSERT_EQ(model.PrepareGraphUpdateProc(nullptr), RT_ERROR_NONE);
    EXPECT_EQ(taskInfo.updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    EXPECT_EQ(taskUpdate.latestParams.isValid, 1U);
    ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
    ASSERT_EQ(model.updateInfo_.curApplyUpdateTask.count(&taskInfo), 1U);

    TaskInfo endGraphTask = {};
    endGraphTask.bindFlag = 1U;
    endGraphTask.u.endGraphNotifyWaitTask.launchNo = 1U;
    endGraphTask.u.endGraphNotifyWaitTask.updateTask = new std::set<TaskInfo*>();
    endGraphTask.u.endGraphNotifyWaitTask.updateTask->swap(model.updateInfo_.curApplyUpdateTask);
    DoCompleteSuccessForEndGraphNotifyWaitTask(&endGraphTask, 0U);
    EXPECT_TRUE(taskUpdate.updateQueue.empty());
    EXPECT_EQ(taskInfo.u.writeValTask.event, &updatedEvent);

    ASSERT_EQ(model.PrepareGraphUpdateProc(nullptr), RT_ERROR_NONE);
    EXPECT_TRUE(model.updateInfo_.curApplyUpdateTask.empty());
    EXPECT_TRUE(taskUpdate.updateQueue.empty());

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, UpdateHostSqeBufferCopiesEntireExternalRecordTask)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    TaskInfo taskInfo = {};
    taskInfo.stream = streamObj;
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.sqeNum = static_cast<uint8_t>(GetSendSqeNum(&taskInfo));
    uint8_t hostSqeBuffer[sizeof(rtStarsSqe_t) * 2U] = {};
    std::shared_ptr<void> copiedSqes;
    uint8_t* const oldSqeBuffer = streamObj->sqeBuffer_;
    const uint32_t oldSqeBufferSize = streamObj->sqeBufferSize_;
    streamObj->SetSqeBuffer(hostSqeBuffer);
    streamObj->SetSqeBufferSize(sizeof(hostSqeBuffer));

    Driver* const driver = streamObj->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).expects(once()).will(invoke(AllocateGraphUpdateHostMemory));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).expects(once()).will(invoke(FreeGraphUpdateHostMemory));
    ASSERT_EQ(UpdateSqeBufferAndInitCopyBuffer(&taskInfo, copiedSqes), RT_ERROR_NONE);
    ASSERT_NE(streamObj->GetHostSqeAddrByPos(taskInfo.pos), nullptr);
    EXPECT_EQ(memcmp(copiedSqes.get(), streamObj->GetHostSqeAddrByPos(taskInfo.pos), sizeof(hostSqeBuffer)), 0);
    copiedSqes.reset();

    streamObj->SetSqeBuffer(oldSqeBuffer);
    streamObj->SetSqeBufferSize(oldSqeBufferSize);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, SetParamsRejectsExternalEventsAlreadyInGraph)
{
    rtStream_t stream = nullptr;
    rtEvent_t oldEventHandle = nullptr;
    rtEvent_t updatedEventHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&oldEventHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&updatedEventHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Event* const oldEvent = rt_ut::UnwrapOrNull<Event>(oldEventHandle);
    Event* const updatedEvent = rt_ut::UnwrapOrNull<Event>(updatedEventHandle);
    ASSERT_NE(oldEvent, nullptr);
    ASSERT_NE(updatedEvent, nullptr);
    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    InitExternalRecordUpdateTask(taskInfo, taskUpdate, streamObj, 7U, oldEvent, oldEvent);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    model.context_ = streamObj->Context_();
    streamObj->SetModel(&model);
    const uint32_t streamId = static_cast<uint32_t>(streamObj->Id_());
    ASSERT_EQ(model.AddExternalRecordEvent(oldEvent, streamId, taskInfo.id), RT_ERROR_NONE);
    ASSERT_EQ(model.AddExternalRecordEvent(updatedEvent, streamId, 8U), RT_ERROR_NONE);
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Event::TrySwitchToSoftwareMode).expects(never());
    MOCKER_CPP_VIRTUAL(streamObj->Device_()->Driver_(), &Driver::HostMemAlloc).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());

    ApiImpl apiImpl;
    rtTaskParams params = {};
    params.type = RT_TASK_EVENT_RECORD;
    params.eventRecordTaskParams.event = updatedEventHandle;
    params.eventRecordTaskParams.eventFlag = RT_EVENT_DDSYNC_NS;
    params.eventRecordTaskParams.recordFlag = RT_EVENT_RECORD_EXTERNAL;
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    EXPECT_EQ(apiImpl.TaskSetParams(&taskInfo, &params, nullptr), RT_ERROR_INVALID_VALUE);
    model.externalRecordEventItems_.erase(std::make_tuple(streamId, 8U));
    ASSERT_EQ(model.AddExternalWaitEvent(updatedEvent, streamId, 8U), RT_ERROR_NONE);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    EXPECT_EQ(apiImpl.TaskSetParams(&taskInfo, &params, nullptr), RT_ERROR_INVALID_VALUE);
    params.eventRecordTaskParams.event = oldEventHandle;
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    EXPECT_EQ(apiImpl.TaskSetParams(&taskInfo, &params, nullptr), RT_ERROR_INVALID_VALUE);

    EXPECT_EQ(taskUpdate.latestParams.u.eventRecordUpdateParams.event, oldEvent);
    EXPECT_EQ(updatedEvent->GetRecordFlag(), UINT32_MAX);
    EXPECT_EQ(model.externalRecordEventItems_.begin()->second, oldEvent);
    EXPECT_TRUE(model.updateInfo_.updateTask.empty());
    EXPECT_TRUE(model.updateInfo_.curApplyUpdateTask.empty());
    EXPECT_TRUE(taskUpdate.updateQueue.empty());
    EXPECT_EQ(model.updateInfo_.launchCnt, 0U);
    streamObj->SetModel(nullptr);
    GlobalMockObject::verify();
    EXPECT_EQ(rtEventDestroy(updatedEventHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(oldEventHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, SetParamsRejectsExternalEventSwapBeforeGraphUpdate)
{
    rtStream_t stream = nullptr;
    rtEvent_t firstEventHandle = nullptr;
    rtEvent_t secondEventHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&firstEventHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&secondEventHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Event* const firstEvent = rt_ut::UnwrapOrNull<Event>(firstEventHandle);
    Event* const secondEvent = rt_ut::UnwrapOrNull<Event>(secondEventHandle);
    ASSERT_NE(firstEvent, nullptr);
    ASSERT_NE(secondEvent, nullptr);
    TaskInfo tasks[2] = {};
    TaskUpdateInfo updates[2] = {};
    InitExternalRecordUpdateTask(tasks[0], updates[0], streamObj, 7U, firstEvent, firstEvent);
    InitExternalRecordUpdateTask(tasks[1], updates[1], streamObj, 8U, secondEvent, secondEvent);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = streamObj->Context_();
    streamObj->SetModel(&model);
    const uint32_t streamId = static_cast<uint32_t>(streamObj->Id_());
    ASSERT_EQ(model.AddExternalRecordEvent(firstEvent, streamId, tasks[0].id), RT_ERROR_NONE);
    ASSERT_EQ(model.AddExternalRecordEvent(secondEvent, streamId, tasks[1].id), RT_ERROR_NONE);
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Event::TrySwitchToSoftwareMode).expects(never());

    ApiImpl apiImpl;
    rtTaskParams params = {};
    params.type = RT_TASK_EVENT_RECORD;
    params.eventRecordTaskParams.eventFlag = RT_EVENT_DDSYNC_NS;
    params.eventRecordTaskParams.recordFlag = RT_EVENT_RECORD_EXTERNAL;
    params.eventRecordTaskParams.event = secondEventHandle;
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    EXPECT_EQ(apiImpl.TaskSetParams(&tasks[0], &params, nullptr), RT_ERROR_INVALID_VALUE);
    params.eventRecordTaskParams.event = firstEventHandle;
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    EXPECT_EQ(apiImpl.TaskSetParams(&tasks[1], &params, nullptr), RT_ERROR_INVALID_VALUE);

    EXPECT_EQ(model.externalRecordEventItems_.at(std::make_tuple(streamId, tasks[0].id)), firstEvent);
    EXPECT_EQ(model.externalRecordEventItems_.at(std::make_tuple(streamId, tasks[1].id)), secondEvent);
    EXPECT_TRUE(model.updateInfo_.updateTask.empty());
    EXPECT_TRUE(model.updateInfo_.curApplyUpdateTask.empty());
    streamObj->SetModel(nullptr);
    GlobalMockObject::verify();
    EXPECT_EQ(rtEventDestroy(secondEventHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(firstEventHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, CacheExternalRecordUpdateAllowsRepeatedPendingEvents)
{
    rtStream_t stream = nullptr;
    rtEvent_t firstUpdatedHandle = nullptr;
    rtEvent_t secondUpdatedHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&firstUpdatedHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&secondUpdatedHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Event* const firstUpdatedEvent = rt_ut::UnwrapOrNull<Event>(firstUpdatedHandle);
    Event* const secondUpdatedEvent = rt_ut::UnwrapOrNull<Event>(secondUpdatedHandle);
    ASSERT_NE(firstUpdatedEvent, nullptr);
    ASSERT_NE(secondUpdatedEvent, nullptr);
    Event oldEvents[2] = {{nullptr, RT_EVENT_DDSYNC_NS, nullptr}, {nullptr, RT_EVENT_DDSYNC_NS, nullptr}};
    TaskInfo tasks[2] = {};
    TaskUpdateInfo updates[2] = {};
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = streamObj->Context_();
    streamObj->SetModel(&model);
    const uint32_t streamId = static_cast<uint32_t>(streamObj->Id_());
    for (size_t index = 0U; index < 2U; index++) {
        InitExternalRecordUpdateTask(
            tasks[index], updates[index], streamObj, 7U + index, &oldEvents[index], &oldEvents[index]);
        ASSERT_EQ(model.AddExternalRecordEvent(&oldEvents[index], streamId, tasks[index].id), RT_ERROR_NONE);
    }
    rtTaskParams params = {};
    params.eventRecordTaskParams.event = firstUpdatedHandle;
    params.eventRecordTaskParams.eventFlag = RT_EVENT_DDSYNC_NS;
    params.eventRecordTaskParams.recordFlag = RT_EVENT_RECORD_EXTERNAL;
    ASSERT_EQ(CacheEventRecordTaskParams(&tasks[0], &params), RT_ERROR_NONE);
    model.InsertGraphUpdateTask(&tasks[0]);
    EXPECT_EQ(model.externalRecordEventItems_.at(std::make_tuple(streamId, tasks[0].id)), &oldEvents[0]);
    EXPECT_EQ(CacheEventRecordTaskParams(&tasks[0], &params), RT_ERROR_NONE);
    EXPECT_EQ(CacheEventRecordTaskParams(&tasks[1], &params), RT_ERROR_NONE);
    EXPECT_EQ(updates[1].latestParams.u.eventRecordUpdateParams.event, firstUpdatedEvent);

    params.eventRecordTaskParams.event = secondUpdatedHandle;
    ASSERT_EQ(CacheEventRecordTaskParams(&tasks[0], &params), RT_ERROR_NONE);
    params.eventRecordTaskParams.event = firstUpdatedHandle;
    ASSERT_EQ(CacheEventRecordTaskParams(&tasks[1], &params), RT_ERROR_NONE);
    model.InsertGraphUpdateTask(&tasks[1]);
    MOCKER_CPP(&CaptureModel::CheckExternalEventConstraints).expects(never());
    ASSERT_EQ(model.CheckUpdateTask(), RT_ERROR_NONE);
    EXPECT_EQ(model.externalRecordEventItems_.at(std::make_tuple(streamId, tasks[0].id)), &oldEvents[0]);
    EXPECT_EQ(model.externalRecordEventItems_.at(std::make_tuple(streamId, tasks[1].id)), &oldEvents[1]);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(model.PrepareExternalRecordTaskUpdate(&tasks[0], dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(model.PrepareExternalRecordTaskUpdate(&tasks[1], dsts, srcs, sizes), RT_ERROR_NONE);
    EXPECT_EQ(model.externalRecordEventItems_.at(std::make_tuple(streamId, tasks[0].id)), secondUpdatedEvent);
    EXPECT_EQ(model.externalRecordEventItems_.at(std::make_tuple(streamId, tasks[1].id)), firstUpdatedEvent);
    EXPECT_EQ(model.updateInfo_.updateTask.size(), 2U);
    EXPECT_TRUE(model.updateInfo_.curApplyUpdateTask.empty());
    streamObj->SetModel(nullptr);
    GlobalMockObject::verify();
    EXPECT_EQ(rtEventDestroy(secondUpdatedHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(firstUpdatedHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, GraphUpdateRetainsLatestSqeBuffersAfterEndGraph)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Event oldEvents[2] = {{nullptr, RT_EVENT_DDSYNC_NS, nullptr}, {nullptr, RT_EVENT_DDSYNC_NS, nullptr}};
    Event updatedEvents[2] = {
        {nullptr, RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE, nullptr},
        {nullptr, RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE, nullptr}};
    TaskInfo tasks[2] = {};
    TaskUpdateInfo updates[2] = {};
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    model.context_ = streamObj->Context_();
    model.SetSoftwareSqEnable();
    for (size_t index = 0U; index < 2U; ++index) {
        InitExternalRecordUpdateTask(
            tasks[index], updates[index], streamObj, static_cast<uint16_t>(7U + index), &oldEvents[index],
            &updatedEvents[index]);
        ASSERT_EQ(
            model.AddExternalRecordEvent(&oldEvents[index], static_cast<uint32_t>(streamObj->Id_()), tasks[index].id),
            RT_ERROR_NONE);
        model.InsertGraphUpdateTask(&tasks[index]);
        MOCKER(GetTaskInfo)
            .stubs()
            .with(any(), any(), eq(static_cast<uint32_t>(tasks[index].id)), any())
            .will(returnValue(&tasks[index]));
    }
    Driver* const driver = streamObj->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).expects(exactly(2)).will(invoke(AllocateGraphUpdateHostMemory));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).expects(exactly(2)).will(invoke(FreeGraphUpdateHostMemory));
    MOCKER(UpdateSqeBufferAndInitCopyBuffer).expects(exactly(2)).will(invoke(BuildGraphUpdateSqes));
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(invoke(VerifyIndependentGraphUpdateCopies));
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos)
        .expects(once())
        .with(eq(7U))
        .will(returnValue(reinterpret_cast<void*>(0x1000ULL)));
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos)
        .expects(once())
        .with(eq(8U))
        .will(returnValue(reinterpret_cast<void*>(0x1080ULL)));

    ASSERT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
    ASSERT_EQ(updates[0].updateQueue.size(), 1U);
    ASSERT_EQ(updates[1].updateQueue.size(), 1U);
    EXPECT_TRUE(model.updateInfo_.updateTask.empty());
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.size(), 2U);
    EXPECT_EQ(model.updateInfo_.launchCnt, 1U);
    std::weak_ptr<void> firstBuffer = updates[0].updateQueue.front().hostSqeBuffer;
    std::weak_ptr<void> secondBuffer = updates[1].updateQueue.front().hostSqeBuffer;
    Notify notify(0, 0U);
    notify.SetEndGraphModel(&model);
    TaskInfo endGraphTask = {};
    endGraphTask.stream = streamObj;
    ASSERT_EQ(EndGraphNotifyWaitTaskInit(&endGraphTask, 0U, 0U, &notify), RT_ERROR_NONE);
    EXPECT_FALSE(firstBuffer.expired());
    EXPECT_FALSE(secondBuffer.expired());
    endGraphTask.bindFlag = 1U;
    endGraphTask.u.endGraphNotifyWaitTask.isSoftwareSqCaptureModel = false;

    DoCompleteSuccessForEndGraphNotifyWaitTask(&endGraphTask, 0U);
    EXPECT_FALSE(firstBuffer.expired());
    EXPECT_FALSE(secondBuffer.expired());
    updates[0].latestValidSqe.reset();
    updates[1].latestValidSqe.reset();
    EXPECT_TRUE(firstBuffer.expired());
    EXPECT_TRUE(secondBuffer.expired());
    EXPECT_TRUE(updates[0].updateQueue.empty());
    EXPECT_TRUE(updates[1].updateQueue.empty());
    EndGraphNotifyWaitTaskUnInit(&endGraphTask);
    streamObj->SubCqePendingCnt();
    streamObj->SubCqePendingCnt();
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, EndGraphTaskSetAllocationFailureRetainsQueuedBuffers)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = streamObj->Context_();
    model.SetSoftwareSqEnable();
    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.updateInfo = &taskUpdate;
    TaskUpdateItem currentItem = {};
    currentItem.launchNo = 7U;
    currentItem.hostSqeBuffer = std::make_shared<int>(0);
    std::weak_ptr<void> retainedBuffer = currentItem.hostSqeBuffer;
    TaskUpdateItem futureItem = {};
    futureItem.launchNo = 8U;
    taskUpdate.updateQueue.push(currentItem);
    currentItem.hostSqeBuffer.reset();
    taskUpdate.updateQueue.push(futureItem);
    model.updateInfo_.launchCnt = 7U;
    model.updateInfo_.totalNeedCqeCnt = 3U;
    model.updateInfo_.isCurExecuteNeedCqe = 1U;
    model.updateInfo_.curApplyUpdateTask.insert(&taskInfo);
    Notify notify(0, 0U);
    notify.SetEndGraphModel(&model);
    TaskInfo endGraphTask = {};
    endGraphTask.stream = streamObj;
    MOCKER(static_cast<NothrowNewFunc>(&operator new)).expects(once()).will(invoke(NothrowNewFail));

    EXPECT_EQ(EndGraphNotifyWaitTaskInit(&endGraphTask, 0U, 0U, &notify), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&taskInfo), 1U);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.launchNo, 7U);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.expectTotalRecvCqeCnt, 3U);
    EXPECT_TRUE(endGraphTask.u.endGraphNotifyWaitTask.isCurExecuteNeedCqe);
    EndGraphNotifyWaitTaskUnInit(&endGraphTask);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
    ASSERT_EQ(taskUpdate.updateQueue.size(), 2U);
    EXPECT_FALSE(retainedBuffer.expired());
    PopCompletedUpdateItems(&taskInfo, 7U);
    EXPECT_TRUE(retainedBuffer.expired());
    ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
    EXPECT_EQ(taskUpdate.updateQueue.front().launchNo, 8U);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, GraphUpdateAllocationFailureReleasesPreparedBuffersWithoutRollback)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    rtStarsSqe_t deviceSqes[2] = {};
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(deviceSqes)));
    Event oldEvents[2] = {{nullptr, RT_EVENT_DDSYNC_NS, nullptr}, {nullptr, RT_EVENT_DDSYNC_NS, nullptr}};
    Event updatedEvents[2] = {
        {nullptr, RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE, nullptr},
        {nullptr, RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE, nullptr}};
    TaskInfo tasks[2] = {};
    TaskUpdateInfo updates[2] = {};
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    model.context_ = streamObj->Context_();
    for (size_t index = 0U; index < 2U; ++index) {
        InitExternalRecordUpdateTask(
            tasks[index], updates[index], streamObj, static_cast<uint16_t>(7U + index), &oldEvents[index],
            &updatedEvents[index]);
        ASSERT_EQ(
            model.AddExternalRecordEvent(&oldEvents[index], static_cast<uint32_t>(streamObj->Id_()), tasks[index].id),
            RT_ERROR_NONE);
        model.InsertGraphUpdateTask(&tasks[index]);
    }
    Driver* const driver = streamObj->Device_()->Driver_();
    void* hostAddr = std::malloc(sizeof(rtStarsSqe_t) * 2U);
    ASSERT_NE(hostAddr, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc)
        .expects(exactly(2))
        .with(outBoundP(&hostAddr))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).expects(once()).will(invoke(FreeGraphUpdateHostMemory));
    MOCKER(UpdateSqeBufferAndInitCopyBuffer).expects(exactly(2)).will(invoke(BuildGraphUpdateSqes));
    MOCKER(BatchSendH2DAsyncTask).expects(never());

    EXPECT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_TRUE(model.updateInfo_.updateTask.empty());
    ASSERT_EQ(model.updateInfo_.curApplyUpdateTask.size(), 2U);
    EXPECT_EQ(model.updateInfo_.launchCnt, 0U);
    for (size_t index = 0U; index < 2U; ++index) {
        EXPECT_EQ(tasks[index].u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);
        EXPECT_EQ(tasks[index].u.writeValTask.expectCqeCnt, 0U);
        EXPECT_EQ(
            updates[index].updateQueue.size(),
            (&tasks[index] == *model.updateInfo_.curApplyUpdateTask.begin()) ? 1U : 0U);
        if (!updates[index].updateQueue.empty()) {
            updates[index].updateQueue.pop();
            updates[index].latestValidSqe.reset();
        }
        EXPECT_EQ(
            model.externalRecordEventItems_.at(
                std::make_tuple(static_cast<uint32_t>(streamObj->Id_()), tasks[index].id)),
            &updatedEvents[index]);
    }
    EXPECT_EQ(model.GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, GraphUpdateSqePreparationFailureDoesNotAllocateBuffer)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Event oldEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    Event updatedEvent(nullptr, RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE, nullptr);
    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    InitExternalRecordUpdateTask(taskInfo, taskUpdate, streamObj, 7U, &oldEvent, &updatedEvent);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    model.context_ = streamObj->Context_();
    ASSERT_EQ(
        model.AddExternalRecordEvent(&oldEvent, static_cast<uint32_t>(streamObj->Id_()), taskInfo.id), RT_ERROR_NONE);
    model.InsertGraphUpdateTask(&taskInfo);
    Driver* const driver = streamObj->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).expects(never());
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).expects(never());
    MOCKER(UpdateSqeBufferAndInitCopyBuffer).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER(BatchSendH2DAsyncTask).expects(never());

    EXPECT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_DRV_ERR);
    EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);
    EXPECT_EQ(model.externalRecordEventItems_.begin()->second, &updatedEvent);
    EXPECT_TRUE(model.updateInfo_.updateTask.empty());
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&taskInfo), 1U);
    EXPECT_TRUE(taskUpdate.updateQueue.empty());
    EXPECT_EQ(model.updateInfo_.launchCnt, 0U);
    EXPECT_EQ(model.GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, GraphUpdateBatchFailureRetainsBuffersWithoutRollback)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    rtStarsSqe_t deviceSqes[2] = {};
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(deviceSqes)));
    Event oldEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    Event updatedEvent(nullptr, RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE, nullptr);
    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    InitExternalRecordUpdateTask(taskInfo, taskUpdate, streamObj, 7U, &oldEvent, &updatedEvent);
    Driver* const driver = streamObj->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).expects(once()).will(invoke(AllocateGraphUpdateHostMemory));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).expects(once()).will(invoke(FreeGraphUpdateHostMemory));
    MOCKER(UpdateSqeBufferAndInitCopyBuffer).expects(once()).will(invoke(BuildGraphUpdateSqes));
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    std::weak_ptr<void> retainedBuffer;
    {
        CaptureModel model(RT_MODEL_CAPTURE_MODEL);
        model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
        model.context_ = streamObj->Context_();
        ASSERT_EQ(
            model.AddExternalRecordEvent(&oldEvent, static_cast<uint32_t>(streamObj->Id_()), taskInfo.id),
            RT_ERROR_NONE);
        model.InsertGraphUpdateTask(&taskInfo);

        EXPECT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_DRV_ERR);
        ASSERT_EQ(taskUpdate.updateQueue.size(), 1U);
        retainedBuffer = taskUpdate.updateQueue.front().hostSqeBuffer;
        EXPECT_FALSE(retainedBuffer.expired());
        EXPECT_EQ(model.externalRecordEventItems_.begin()->second, &updatedEvent);
        EXPECT_TRUE(model.updateInfo_.updateTask.empty());
        EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&taskInfo), 1U);
        EXPECT_EQ(taskInfo.u.writeValTask.cqeFlag, TASK_WR_CQE_ALWAYS);
        EXPECT_EQ(model.updateInfo_.launchCnt, 0U);
        EXPECT_EQ(model.GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
        EXPECT_EQ(model.GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    }
    EXPECT_FALSE(retainedBuffer.expired());
    taskUpdate.updateQueue.pop();
    EXPECT_FALSE(retainedBuffer.expired());
    taskUpdate.latestValidSqe.reset();
    EXPECT_TRUE(retainedBuffer.expired());
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, GraphUpdateIgnoresOrdinaryTaskWithoutPendingToggle)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    MOCKER_CPP_VIRTUAL(context->Device_()->Driver_(), &Driver::HostMemAlloc).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());

    for (const uint8_t enabled : {0U, 1U}) {
        CaptureModel model(RT_MODEL_CAPTURE_MODEL);
        model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
        model.context_ = context;
        TaskInfo taskInfo = {};
        taskInfo.type = TS_TASK_TYPE_EVENT_RECORD;
        taskInfo.isEnabled = enabled;
        model.InsertGraphUpdateTask(&taskInfo);

        EXPECT_EQ(model.CheckUpdateTask(), RT_ERROR_NONE);
        EXPECT_EQ(model.PrepareGraphUpdateProc(nullptr), RT_ERROR_NONE);
        EXPECT_EQ(taskInfo.isEnabled, enabled);
        EXPECT_EQ(taskInfo.updateInfo, nullptr);
        EXPECT_EQ(model.GetCaptureModelStatus(), RtCaptureModelStatus::READY);
        EXPECT_EQ(model.updateInfo_.updateTask.count(&taskInfo), 0U);
        EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&taskInfo), 1U);
        EXPECT_EQ(model.updateInfo_.launchCnt, 1U);
    }
}

TEST_F(ExternalEventTaskTest910B, ExternalRecordPreparationRejectsUnmappedTaskWithoutChangingMapping)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Event oldEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    Event updatedEvent(nullptr, RT_EVENT_DDSYNC_NS, nullptr);
    TaskInfo tasks[2] = {};
    TaskUpdateInfo updates[2] = {};
    InitExternalRecordUpdateTask(tasks[0], updates[0], streamObj, 7U, &oldEvent, &updatedEvent);
    InitExternalRecordUpdateTask(tasks[1], updates[1], streamObj, 8U, &oldEvent, &updatedEvent);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = streamObj->Context_();
    const uint32_t streamId = static_cast<uint32_t>(streamObj->Id_());
    const auto firstKey = std::make_tuple(streamId, tasks[0].id);
    ASSERT_EQ(model.AddExternalRecordEvent(&oldEvent, streamId, tasks[0].id), RT_ERROR_NONE);
    model.InsertGraphUpdateTask(&tasks[0]);
    model.InsertGraphUpdateTask(&tasks[1]);
    ASSERT_EQ(*model.updateInfo_.updateTask.begin(), &tasks[0]);

    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    tasks[1].type = TS_TASK_TYPE_EVENT_RECORD;
    // Unsupported parameter task types are rejected before pending requests are consumed.
    EXPECT_EQ(model.CheckUpdateTask(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model.PrepareTaskUpdate(&tasks[1], dsts, srcs, sizes), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model.externalRecordEventItems_.at(firstKey), &oldEvent);
    tasks[1].type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    EXPECT_EQ(model.CheckUpdateTask(), RT_ERROR_NONE);
    EXPECT_EQ(model.PrepareTaskUpdate(&tasks[1], dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model.externalRecordEventItems_.at(firstKey), &oldEvent);
    EXPECT_EQ(model.externalRecordEventItems_.size(), 1U);
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(sizes.empty());
    EXPECT_EQ(model.updateInfo_.updateTask.size(), 2U);
    EXPECT_TRUE(model.updateInfo_.curApplyUpdateTask.empty());
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, TimelineExternalRecordMaintainsCqeTrackingWithoutPendingUpdates)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    Event timelineEvent(nullptr, RT_EVENT_TIME_LINE, nullptr);
    TaskUpdateInfo taskUpdate = {};
    TaskInfo taskInfo = {};
    InitExternalRecordUpdateTask(taskInfo, taskUpdate, streamObj, 7U, &timelineEvent, &timelineEvent);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    model.context_ = streamObj->Context_();
    ASSERT_EQ(
        model.AddExternalRecordEvent(&timelineEvent, static_cast<uint32_t>(streamObj->Id_()), taskInfo.id),
        RT_ERROR_NONE);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    MOCKER_CPP_VIRTUAL(streamObj->Device_()->Driver_(), &Driver::HostMemAlloc).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());

    ASSERT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
    ASSERT_EQ(model.PrepareGraphUpdateProc(streamObj), RT_ERROR_NONE);
    EXPECT_EQ(model.updateInfo_.launchCnt, 2U);
    EXPECT_EQ(model.updateInfo_.totalNeedCqeCnt, 2U);
    EXPECT_EQ(taskInfo.u.writeValTask.expectCqeCnt, 2U);
    EXPECT_EQ(taskUpdate.updateQueue.size(), 2U);
    EXPECT_EQ(streamObj->GetCqePendingCnt(), 2U);
    EXPECT_TRUE(model.updateInfo_.curApplyUpdateTask.empty());
    const rtCqReport_t logicCq = {};
    model.ProcessExternalRecordNormalCqe(&taskInfo, logicCq);
    model.ProcessExternalRecordNormalCqe(&taskInfo, logicCq);
    EXPECT_TRUE(taskUpdate.updateQueue.empty());
    EXPECT_EQ(streamObj->GetCqePendingCnt(), 0U);
    EXPECT_EQ(model.updateInfo_.totalRecvCqeCnt.Value(), 2U);
    model.SetSoftwareSqEnable();
    Notify notify(0, 0U);
    notify.SetEndGraphModel(&model);
    TaskInfo endGraphTask = {};
    endGraphTask.stream = streamObj;
    MOCKER(static_cast<NothrowNewFunc>(&operator new)).expects(never());
    ASSERT_EQ(EndGraphNotifyWaitTaskInit(&endGraphTask, 0U, 0U, &notify), RT_ERROR_NONE);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.launchNo, 2U);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.expectTotalRecvCqeCnt, 2U);
    EXPECT_TRUE(endGraphTask.u.endGraphNotifyWaitTask.isCurExecuteNeedCqe);
    EndGraphNotifyWaitTaskUnInit(&endGraphTask);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, CacheExternalRecordUpdatePropagatesSoftwareModeFailure)
{
    rtStream_t stream = nullptr;
    rtEvent_t oldEventHandle = nullptr;
    rtEvent_t newEventHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&oldEventHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&newEventHandle, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    Event* const oldEvent = rt_ut::UnwrapOrNull<Event>(oldEventHandle);
    Event* const newEvent = rt_ut::UnwrapOrNull<Event>(newEventHandle);
    ASSERT_NE(oldEvent, nullptr);
    ASSERT_NE(newEvent, nullptr);
    newEvent->SetRecord(true);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = Runtime::Instance()->CurrentContext();

    TaskUpdateInfo updateInfo = {};
    updateInfo.latestParams.type = RT_TASK_VALUE_WRITE;
    TaskInfo taskInfo = {};
    taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    taskInfo.stream->SetModel(&model);
    taskInfo.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    taskInfo.updateInfo = &updateInfo;
    taskInfo.u.writeValTask.event = oldEvent;
    rtTaskParams params = {};
    params.eventRecordTaskParams.event = newEventHandle;
    params.eventRecordTaskParams.eventFlag = static_cast<uint32_t>(newEvent->GetEventFlag());
    params.eventRecordTaskParams.recordFlag = RT_EVENT_RECORD_EXTERNAL;

    EXPECT_EQ(CacheEventRecordTaskParams(&taskInfo, &params), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(updateInfo.latestParams.type, RT_TASK_VALUE_WRITE);
    EXPECT_EQ(newEvent->GetRecordFlag(), UINT32_MAX);

    taskInfo.stream->SetModel(nullptr);
    EXPECT_EQ(rtEventDestroy(newEventHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(oldEventHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(ExternalEventTaskTest910B, ExternalPlaceholderBuildFailuresReleaseRefreshTable)
{
    CaptureModel recordModel(RT_MODEL_CAPTURE_MODEL);
    CaptureModel waitModel(RT_MODEL_CAPTURE_MODEL);
    Event event(nullptr, RT_EVENT_DEFAULT, nullptr);
    uint8_t deviceTable = 0U;
    void* deviceTablePtr = &deviceTable;
    recordModel.context_ = Runtime::Instance()->CurrentContext();
    waitModel.context_ = Runtime::Instance()->CurrentContext();
    ASSERT_EQ(recordModel.AddExternalRecordEvent(&event, 0U, 0U), RT_ERROR_NONE);
    ASSERT_EQ(waitModel.AddExternalWaitEvent(nullptr, 0U, 0U), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(recordModel.context_->Device_()->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&deviceTablePtr, sizeof(deviceTablePtr)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(recordModel.context_->Device_()->Driver_(), &Driver::DevMemFree)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(static_cast<rtError_t (*)(TaskInfo*, Event*, const void*, TaskWrCqeFlag)>(WriteValuePtrTaskInit))
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(recordModel.FinalizeExternalRefreshTable(), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(recordModel.externalEventRefreshDeviceBase_, nullptr);

    MOCKER(CaptureWaitExternalTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(waitModel.FinalizeExternalRefreshTable(), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(waitModel.externalEventRefreshDeviceBase_, nullptr);
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitSetRejectsRegisteredEventEvenWithPendingUpdate)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    for (const bool otherWaitUpdated : {false, true}) {
        SCOPED_TRACE(otherWaitUpdated);
        rt_ut::ExternalWaitCaptureHandles<3> capture;
        ASSERT_NO_FATAL_FAILURE(capture.Create());
        ASSERT_EQ(capture.Begin(), RT_ERROR_NONE);
        for (const auto event : {capture.events[0], capture.events[1]}) {
            ASSERT_EQ(rtStreamWaitEventWithFlag(capture.stream, event, 0U, RT_EVENT_WAIT_EXTERNAL), RT_ERROR_NONE);
        }
        ASSERT_EQ(capture.End(), RT_ERROR_NONE);
        CaptureModel* model = UnwrapCaptureModel(capture.model);
        ASSERT_EQ(model->externalWaitEventItems_.size(), 2U);
        TaskInfo* tasks[2] = {};
        size_t index = 0U;
        for (const auto& entry : model->externalWaitEventItems_) {
            tasks[index] =
                GetTaskInfo(model->Context_()->Device_(), std::get<0>(entry.first), std::get<1>(entry.first));
            ASSERT_NE(tasks[index], nullptr);
            ++index;
        }
        rtTaskParams params = {};
        ASSERT_EQ(rtModelTaskGetParams(tasks[0], &params), RT_ERROR_NONE);
        const rtEvent_t occupied = params.eventWaitTaskParams.event;
        if (otherWaitUpdated) {
            params.eventWaitTaskParams.event = capture.events[2];
            ASSERT_EQ(rtModelTaskSetParams(tasks[0], &params), RT_ERROR_NONE);
        }
        params.eventWaitTaskParams.event = occupied;
        EXPECT_EQ(rtModelTaskSetParams(tasks[1], &params), ACL_ERROR_RT_PARAM_INVALID);
    }
}

namespace {
void SetWaitParamsDuringCompletion(rtContext_t context, TaskInfo& task, TaskInfo& endGraph, rtTaskParams& params)
{
    constexpr std::chrono::milliseconds lockWaitTimeout{100};
    std::unique_lock<std::mutex> queueLock(task.updateInfo->updateMutex);
    std::promise<void> apiStarted;
    auto api = std::async(std::launch::async, [context, &task, &apiStarted, &params]() {
        EXPECT_EQ(rtCtxSetCurrent(context), RT_ERROR_NONE);
        apiStarted.set_value();
        return rtModelTaskSetParams(&task, &params);
    });
    apiStarted.get_future().wait();
    const auto apiStatus = api.wait_for(lockWaitTimeout);
    EXPECT_EQ(apiStatus, std::future_status::timeout);
    if (apiStatus == std::future_status::timeout) {
        auto* model = static_cast<CaptureModel*>(endGraph.u.endGraphNotifyWaitTask.endGraphModel);
        const std::unique_lock<std::mutex> probe(model->GetGraphUpdateInfo().updateMutex, std::try_to_lock);
        EXPECT_FALSE(probe.owns_lock());
    }
    std::promise<void> completionStarted;
    auto completion = std::async(std::launch::async, [&task, &endGraph, &completionStarted]() {
        completionStarted.set_value();
        DoCompleteSuccessForEndGraphNotifyWaitTask(&endGraph, task.stream->Device_()->Id_());
    });
    completionStarted.get_future().wait();
    EXPECT_EQ(completion.wait_for(lockWaitTimeout), std::future_status::timeout);
    queueLock.unlock();
    EXPECT_EQ(api.get(), RT_ERROR_NONE);
    completion.get();
}

void CheckWaitSetDuringWriteback(rtContext_t context, TaskInfo& task, CaptureModel& model, const rtEvent_t (&events)[2])
{
    rtTaskParams params = {};
    params.type = RT_TASK_EVENT_WAIT;
    params.eventWaitTaskParams = {events[1], RT_EVENT_DDSYNC_NS, RT_EVENT_WAIT_EXTERNAL};
    ASSERT_EQ(rtModelTaskSetParams(&task, &params), RT_ERROR_NONE);
    ASSERT_EQ(model.PrepareGraphUpdateProc(task.stream), RT_ERROR_NONE);
    ASSERT_EQ(task.updateInfo->updateQueue.size(), 1U);
    params.eventWaitTaskParams.event = events[0];
    TaskInfo endGraph = {};
    endGraph.stream = task.stream;
    auto& end = endGraph.u.endGraphNotifyWaitTask;
    end.endGraphModel = &model;
    end.isSoftwareSqCaptureModel = true;
    end.launchNo = task.updateInfo->updateQueue.front().launchNo;
    end.updateTask = new std::set<TaskInfo*>({&task});

    SetWaitParamsDuringCompletion(context, task, endGraph, params);

    EXPECT_TRUE(task.updateInfo->updateQueue.empty());
    EXPECT_EQ(task.u.memWaitValueTask.event, rt_ut::UnwrapOrNull<Event>(events[1]));
    EXPECT_EQ(end.updateTask, nullptr);
    EndGraphNotifyWaitTaskUnInit(&endGraph);
    rtTaskParams result = {};
    EXPECT_EQ(rtModelTaskGetParams(&task, &result), RT_ERROR_NONE);
    EXPECT_EQ(result.eventWaitTaskParams.event, events[0]);
    EXPECT_EQ(result.eventWaitTaskParams.eventFlag, RT_EVENT_DDSYNC_NS);
    EXPECT_EQ(result.eventWaitTaskParams.waitFlag, RT_EVENT_WAIT_EXTERNAL);
}
} // namespace

TEST_F(ExternalEventTaskTest910B, ExternalWaitSetSerializesWithEndGraphWriteback)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rt_ut::ExternalWaitCaptureHandles<2> capture;
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&context), RT_ERROR_NONE);
    ASSERT_NO_FATAL_FAILURE(capture.Create());
    CaptureModel* model = nullptr;
    TaskInfo* task = nullptr;
    ASSERT_NO_FATAL_FAILURE(CaptureSingleWait(capture, model, task));
    CheckWaitSetDuringWriteback(context, *task, *model, capture.events);
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitRejectedUpdatesPreserveCacheAndOperationFlag)
{
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    rt_ut::ExternalWaitCaptureHandles<3> capture;
    ASSERT_NO_FATAL_FAILURE(capture.Create());
    CaptureModel* model = nullptr;
    TaskInfo* task = nullptr;
    ASSERT_NO_FATAL_FAILURE(CaptureSingleWait(capture, model, task));
    rtTaskParams valid = {};
    ASSERT_EQ(rtModelTaskGetParams(task, &valid), RT_ERROR_NONE);
    valid.eventWaitTaskParams.event = capture.events[1];
    ASSERT_EQ(rtModelTaskSetParams(task, &valid), RT_ERROR_NONE);

    valid.eventWaitTaskParams.event = capture.events[2];
    Event* candidate = rt_ut::UnwrapOrNull<Event>(capture.events[2]);
    auto checkRejected = [&](rtTaskParams& params, const Event& newEvent, rtError_t expected) {
        // A rejected update can fault the graph. Exercise each input with an updatable model.
        model->SetCaptureModelStatus(RtCaptureModelStatus::READY);
        const uint32_t previousWaitFlag = newEvent.GetWaitFlag();
        EXPECT_EQ(rtModelTaskSetParams(task, &params), expected);
        EXPECT_EQ(newEvent.GetWaitFlag(), previousWaitFlag);
        EXPECT_EQ(task->u.memWaitValueTask.event, rt_ut::UnwrapOrNull<Event>(capture.events[0]));
        rtTaskParams result = {};
        EXPECT_EQ(rtModelTaskGetParams(task, &result), RT_ERROR_NONE);
        EXPECT_EQ(result.type, RT_TASK_EVENT_WAIT);
        EXPECT_EQ(result.eventWaitTaskParams.event, capture.events[1]);
        EXPECT_EQ(result.eventWaitTaskParams.eventFlag, RT_EVENT_DDSYNC_NS);
        EXPECT_EQ(result.eventWaitTaskParams.waitFlag, RT_EVENT_WAIT_EXTERNAL);
    };
    auto reject = [&](const char* scenario, auto change, rtError_t expected = ACL_ERROR_RT_PARAM_INVALID) {
        SCOPED_TRACE(scenario);
        rtTaskParams params = valid;
        change(params);
        checkRejected(params, *candidate, expected);
    };
    reject("taskGrp", [](rtTaskParams& p) { p.taskGrp = &p; });
    reject("opInfoPtr", [](rtTaskParams& p) { p.opInfoPtr = &p; });
    reject("opInfoSize", [](rtTaskParams& p) { p.opInfoSize = 1U; });
    reject("defaultWait", [](rtTaskParams& p) { p.eventWaitTaskParams.waitFlag = RT_EVENT_WAIT_DEFAULT; });
    reject("eventFlag", [](rtTaskParams& p) { p.eventWaitTaskParams.eventFlag |= RT_EVENT_TIME_LINE; });
    reject("nullEvent", [](rtTaskParams& p) { p.eventWaitTaskParams.event = nullptr; });
    reject(
        "wrongHandle", [&](rtTaskParams& p) { p.eventWaitTaskParams.event = capture.stream; },
        ACL_ERROR_RT_INVALID_HANDLE);
    for (const auto type : {RT_TASK_VALUE_WRITE, RT_TASK_VALUE_WAIT}) {
        SCOPED_TRACE(type);
        reject("task type", [type](rtTaskParams& p) { p.type = type; });
    }

    reject("kernel", [](rtTaskParams& p) {
        p.type = RT_TASK_KERNEL;
        p.kernelTaskParams.funcHandle = nullptr;
    });

    auto rejectEvent = [&](const char* scenario, rtEvent_t handle, rtError_t expected = ACL_ERROR_RT_PARAM_INVALID) {
        SCOPED_TRACE(scenario);
        rtTaskParams params = valid;
        Event* event = rt_ut::UnwrapOrNull<Event>(handle);
        params.eventWaitTaskParams = {handle, static_cast<uint32_t>(event->GetEventFlag()), RT_EVENT_WAIT_EXTERNAL};
        checkRejected(params, *event, expected);
    };
    task->type = TS_TASK_TYPE_CAPTURE_WAIT;
    rejectEvent("normalWait", capture.events[2]);
    task->type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    model->isSubCaptureModel_ = true;
    rejectEvent("subgraph", capture.events[2], ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    model->isSubCaptureModel_ = false;
    candidate->SetRecord(true);
    rejectEvent("softwareMode", capture.events[2]);
    candidate->SetRecord(false);
    candidate->SetWaitFlag(RT_EVENT_WAIT_DEFAULT);
    rejectEvent("defaultOperation", capture.events[2]);

    rtEvent_t otherFlag = nullptr;
    ASSERT_EQ(rtEventCreateExWithFlag(&otherFlag, RT_EVENT_DDSYNC), RT_ERROR_NONE);
    rejectEvent("otherFlag", otherFlag);
    EXPECT_EQ(rtEventDestroy(otherFlag), RT_ERROR_NONE);

    rtContext_t originalContext = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&originalContext), RT_ERROR_NONE);
    for (const int32_t deviceId : {0, 1}) {
        SCOPED_TRACE(deviceId);
        rtContext_t otherContext = nullptr;
        ASSERT_EQ(rtCtxCreate(&otherContext, 0U, deviceId), RT_ERROR_NONE);
        const ScopeGuard restore([&]() {
            EXPECT_EQ(rtCtxSetCurrent(originalContext), RT_ERROR_NONE);
            EXPECT_EQ(rtCtxDestroy(otherContext), RT_ERROR_NONE);
        });
        rtEvent_t otherEvent = nullptr;
        ASSERT_EQ(rtEventCreateExWithFlag(&otherEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
        const ScopeGuard destroyEvent([&]() {
            EXPECT_EQ(rtCtxSetCurrent(otherContext), RT_ERROR_NONE);
            EXPECT_EQ(rtEventDestroy(otherEvent), RT_ERROR_NONE);
        });
        ASSERT_EQ(rtCtxSetCurrent(originalContext), RT_ERROR_NONE);
        rejectEvent("foreign context", otherEvent);
    }
}

namespace {
void CheckWaitStateAfterPrepareFailure(
    CaptureModel& model, TaskInfo& wait, TaskInfo& record, const Event& original, const Event& latest)
{
    const TaskUpdateInfo& update = *wait.updateInfo;
    ASSERT_EQ(update.updateQueue.size(), 3U);
    auto remaining = update.updateQueue;
    EXPECT_EQ(remaining.front().launchNo, 1U);
    remaining.pop();
    EXPECT_EQ(remaining.front().launchNo, 2U);
    remaining.pop();
    EXPECT_EQ(remaining.front().launchNo, 3U);
    EXPECT_EQ(wait.u.memWaitValueTask.event, &original);
    EXPECT_EQ(update.latestParams.u.eventWaitUpdateParams.event, &latest);
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&wait), 1U);
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&record), 1U);
    EXPECT_EQ(model.updateInfo_.updateTask.count(&wait), 0U);
    EXPECT_EQ(model.updateInfo_.launchCnt, 2U);
}

void InitWaitSnapshotsAroundFailedLaunch(TaskInfo& wait, TaskUpdateInfo& update, Event& original, Event& latest)
{
    wait.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    wait.isEnabled = 1U;
    wait.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    wait.updateInfo = &update;
    wait.u.memWaitValueTask.event = &original;
    update.latestParams.isValid = 1U;
    update.latestParams.u.eventWaitUpdateParams.event = &latest;
    for (const uint32_t launch : {1U, 2U, 3U}) {
        TaskUpdateItem item = {};
        item.hasParams = true;
        item.launchNo = launch;
        item.u.eventWaitInfo.event = &original;
        update.updateQueue.push(item);
    }
}
} // namespace

TEST_F(ExternalEventTaskTest910B, ExternalWaitPrepareFailurePreservesWaitUpdates)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    const ScopeGuard destroyStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Event original(stm->Device_(), RT_EVENT_DDSYNC_NS, nullptr);
    Event selected(stm->Device_(), RT_EVENT_DDSYNC_NS, nullptr);
    Event latest(stm->Device_(), RT_EVENT_DDSYNC_NS, nullptr);
    uint8_t value = 1U;
    EnableSoftwareRecord(&selected, &value, 7);
    selected.EventIdCountAdd(7); // The preceding launch still owns this generation.
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = stm->Context_();
    model.updateInfo_.launchCnt = 2U;
    model.externalEventRefreshLayout_.totalSize = 2U * sizeof(uint64_t);
    model.externalEventRefreshHostTemplate_.reset(new uint8_t[model.externalEventRefreshLayout_.totalSize]());
    TaskUpdateInfo update = {};
    TaskInfo wait = {};
    InitWaitSnapshotsAroundFailedLaunch(wait, update, original, latest);
    TaskInfo record = {};
    record.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    model.updateInfo_.curApplyUpdateTask = {&wait, &record};
    ASSERT_EQ(model.AddExternalWaitEvent(&selected, 1U, 1U), RT_ERROR_NONE);
    ASSERT_EQ(model.AddExternalWaitEvent(nullptr, 1U, 2U), RT_ERROR_NONE);
    ExternalEventRefreshInfo refresh;

    EXPECT_EQ(model.PrepareExternalEventRefreshInfo(&refresh), RT_ERROR_EVENT_NULL);

    CheckWaitStateAfterPrepareFailure(model, wait, record, original, latest);
    EXPECT_EQ(selected.idMap_[7], 1U);
    EXPECT_TRUE(refresh.retainedEventResources.empty());
    EXPECT_EQ(refresh.hostRefresh, nullptr);
    RollbackExternalEventRefreshInfo(&refresh);
    EXPECT_EQ(selected.idMap_[7], 1U);
    selected.EventIdCountSub(7);
    selected.SetEventAddr(nullptr);
    selected.SetEventId(INVALID_EVENT_ID);
}

namespace {
void MockWaitRefreshSubmission(TaskInfo& wait, CaptureModel& model, std::shared_ptr<void>& retainedBuffer)
{
    MOCKER_CPP(&CaptureModel::AddPreviousExecutionDependency).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::SetEventBeforeExecute).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::BuildSqCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::InitAllSubCaptureModelCondTaskByDefValue).stubs().will(returnValue(RT_ERROR_NONE));
    auto retainBuffer = [&retainedBuffer, &model, &wait](const std::shared_ptr<void>& buffer) mutable {
        retainedBuffer = buffer;
        // Simulate a later SetParams registration after this launch froze its selection.
        model.updateInfo_.updateTask.insert(&wait);
        return true;
    };
    using mockcpp::any;
    MOCKER(MemcopyAsync)
        .stubs()
        .with(any(), any(), any(), any(), any(), any(), any(), checkWith(retainBuffer))
        .will(invoke(AcceptRefreshBufferThenFail));
}

void CheckWaitStateAfterSubmitFailure(
    const CaptureModel& model, TaskInfo& wait, const Event& original, const ExternalEventRefreshInfo& refresh)
{
    const TaskUpdateInfo& update = *wait.updateInfo;
    ASSERT_EQ(update.updateQueue.size(), 2U);
    EXPECT_EQ(update.updateQueue.back().launchNo, 2U);
    EXPECT_EQ(update.updateQueue.front().launchNo, 1U);
    EXPECT_EQ(wait.u.memWaitValueTask.event, &original);
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&wait), 1U);
    EXPECT_EQ(model.updateInfo_.updateTask.count(&wait), 1U);
    EXPECT_EQ(refresh.hostRefresh, nullptr);
    EXPECT_EQ(model.updateInfo_.launchCnt, 2U);
}
} // namespace

TEST_F(ExternalEventTaskTest910B, ExternalWaitRefreshSubmitFailurePreservesWaitUpdates)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    const ScopeGuard destroyStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Event original(stm->Device_(), RT_EVENT_DDSYNC_NS, nullptr);
    Event selected(stm->Device_(), RT_EVENT_DDSYNC_NS, nullptr);
    uint8_t value = 1U;
    EnableSoftwareRecord(&selected, &value, 7);
    selected.EventIdCountAdd(7);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = stm->Context_();
    model.externalEventRefreshLayout_.totalSize = sizeof(uint64_t);
    model.externalEventRefreshHostTemplate_.reset(new uint8_t[model.externalEventRefreshLayout_.totalSize]());
    TaskUpdateInfo update = {};
    TaskInfo wait = {};
    wait.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    wait.isEnabled = 1U;
    wait.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    wait.updateInfo = &update;
    wait.u.memWaitValueTask.event = &original;
    TaskUpdateItem old = {};
    old.hasParams = true;
    old.launchNo = 1U;
    old.u.eventWaitInfo.event = &original;
    update.updateQueue.push(old);
    model.updateInfo_.launchCnt = 1U;
    wait.stream = stm;
    wait.id = 1U;
    update.latestParams.isValid = 1U;
    update.latestParams.type = RT_TASK_EVENT_WAIT;
    update.latestParams.u.eventWaitUpdateParams.event = &selected;
    model.InsertGraphUpdateTask(&wait);
    ASSERT_EQ(model.AddExternalWaitEvent(&original, static_cast<uint32_t>(stm->Id_()), wait.id), RT_ERROR_NONE);
    std::shared_ptr<void> retainedBuffer;
    MockWaitRefreshSubmission(wait, model, retainedBuffer);
    uint64_t deviceTable = 0U;
    model.externalEventRefreshDeviceBase_ = &deviceTable;
    ExternalEventRefreshInfo refresh;
    bool acquired = false;

    EXPECT_EQ(model.PreModelExecute(stm, &refresh, acquired), RT_ERROR_DRV_ERR);

    CheckWaitStateAfterSubmitFailure(model, wait, original, refresh);
    model.externalEventRefreshDeviceBase_ = nullptr;
    ASSERT_NE(retainedBuffer, nullptr);
    EXPECT_EQ(*static_cast<const uint64_t*>(retainedBuffer.get()), RtPtrToValue(&value));
    retainedBuffer.reset();
    EXPECT_EQ(selected.idMap_[7], 1U);
    EXPECT_TRUE(refresh.retainedEventResources.empty());
    RollbackExternalEventRefreshInfo(&refresh);
    EXPECT_EQ(selected.idMap_[7], 1U);
    selected.EventIdCountSub(7);
    selected.SetEventAddr(nullptr);
    selected.SetEventId(INVALID_EVENT_ID);
}

TEST_F(ExternalEventTaskTest910B, ExternalWaitRefreshAllocationFailurePreservesRegistration)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    const ScopeGuard destroyStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = stm->Context_();
    model.updateInfo_.launchCnt = 2U;
    model.externalEventRefreshLayout_.totalSize = sizeof(uint64_t);
    model.externalEventRefreshHostTemplate_.reset(new uint8_t[model.externalEventRefreshLayout_.totalSize]());
    TaskUpdateInfo update = {};
    TaskInfo wait = {};
    wait.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    wait.isEnabled = 1U;
    wait.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    wait.updateInfo = &update;
    TaskUpdateItem old = {};
    old.launchNo = 1U;
    update.updateQueue.push(old);
    model.updateInfo_.curApplyUpdateTask.insert(&wait);
    model.updateInfo_.updateTask.insert(&wait);
    MOCKER(static_cast<NothrowNewFunc>(&operator new[])).expects(once()).will(invoke(NothrowNewFail));
    ExternalEventRefreshInfo refresh;

    EXPECT_EQ(model.PrepareExternalEventRefreshInfo(&refresh), RT_ERROR_MEMORY_ALLOCATION);

    EXPECT_EQ(update.updateQueue.size(), 1U);
    EXPECT_EQ(update.updateQueue.front().launchNo, 1U);
    EXPECT_EQ(model.updateInfo_.curApplyUpdateTask.count(&wait), 1U);
    EXPECT_EQ(model.updateInfo_.updateTask.count(&wait), 1U);
    EXPECT_EQ(refresh.hostRefresh, nullptr);
    EXPECT_TRUE(refresh.retainedEventResources.empty());
}
