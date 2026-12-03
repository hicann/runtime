/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <functional>
#include <mutex>
#include "rdma_task.h"
#include "api_impl.hpp"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "task_info.hpp"
#include "task.hpp"

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "runtime/rt_external_mem.h"
#include "runtime.hpp"
#include "device.hpp"
#include "context.hpp"
#include "stream.hpp"
#include "rt_unwrap.h"

using namespace cce::runtime;

namespace {
std::mutex g_sqMsgObserverMutex;
std::function<void(uint32_t, const halSqMsgInfo&, const rtCommand_t&)> g_sqMsgObserver;
} // namespace

void StubSetSqMsgObserver(const std::function<void(uint32_t, const halSqMsgInfo&, const rtCommand_t&)>& observer)
{
    const std::lock_guard<std::mutex> lock(g_sqMsgObserverMutex);
    g_sqMsgObserver = observer;
}

void StubNotifySqMsgObserver(uint32_t deviceId, const halSqMsgInfo& info, const rtCommand_t& command)
{
    const std::lock_guard<std::mutex> lock(g_sqMsgObserverMutex);
    if (g_sqMsgObserver) {
        g_sqMsgObserver(deviceId, info, command);
    }
}

namespace {
class RtUtestRdmaLaunch : public testing::Test {
protected:
    static constexpr int32_t DEVICE_ID = 0;
    static constexpr int32_t SYNC_TIMEOUT_MS = 5000;

    void SetUp() override
    {
        savedTaskId_ = InnerThreadLocalContainer::GetLastTaskId();
        savedStreamId_ = InnerThreadLocalContainer::GetLastStreamId();
        ASSERT_EQ(rtSetDevice(DEVICE_ID), ACL_RT_SUCCESS);
        deviceSet_ = true;
        ASSERT_EQ(rtStreamCreate(&stream_, 0), ACL_RT_SUCCESS);
        const auto* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
        ASSERT_NE(stream, nullptr);
        streamId_ = static_cast<uint16_t>(stream->Id_());
        sqId_ = stream->GetSqId();
        tsId_ = stream->Device_()->DevGetTsId();

        StubSetSqMsgObserver([this](uint32_t deviceId, const halSqMsgInfo& info, const rtCommand_t& command) {
            if (command.streamID == streamId_ &&
                (command.type == TS_TASK_TYPE_RDMA_SEND || command.type == TS_TASK_TYPE_RDMA_DB_SEND)) {
                ++sendCount_;
                submittedDeviceId_ = deviceId;
                submittedTsId_ = info.tsId;
                submittedSqId_ = info.sqId;
                submittedCmdCount_ = info.cmdCount;
                command_ = command;
            }
        });
    }

    void TearDown() override
    {
        StubSetSqMsgObserver({});
        GlobalMockObject::verify();
        if (stream_ != nullptr) {
            EXPECT_EQ(rtStreamDestroy(stream_), ACL_RT_SUCCESS);
        }
        if (deviceSet_) {
            EXPECT_EQ(rtDeviceReset(DEVICE_ID), ACL_RT_SUCCESS);
        }
        InnerThreadLocalContainer::SetLastTaskId(savedTaskId_);
        InnerThreadLocalContainer::SetLastStreamId(savedStreamId_);
    }

    rtError_t Launch(bool doorbell, Stream* stream)
    {
        ApiImpl impl;
        return doorbell ? impl.RdmaDbSend(1U, 2ULL, stream) : impl.RDMASend(1U, 2U, stream);
    }

    void CheckTaskLifecycle(bool doorbell, bool initFailure, rtError_t submitResult)
    {
        Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
        TaskInfo task = {};
        InitByStream(&task, stream);
        task.id = 37U;
        task.flipNum = 2U;
        const auto type = doorbell ? TS_TASK_TYPE_RDMA_DB_SEND : TS_TASK_TYPE_RDMA_SEND;
        MOCKER_CPP(&Stream::AllocTask).expects(once()).with(mockcpp::any(), eq(type)).will(returnValue(&task));
        if (initFailure) {
            if (doorbell) {
                MOCKER(RdmaDbSendTaskInit)
                    .expects(once())
                    .with(eq(&task), eq(1U), eq(static_cast<uint64_t>(2U)))
                    .will(returnValue(RT_ERROR_INVALID_VALUE));
            } else {
                MOCKER(RdmaSendTaskInit)
                    .expects(once())
                    .with(eq(&task), eq(1U), eq(2U))
                    .will(returnValue(RT_ERROR_INVALID_VALUE));
            }
            MOCKER_CPP_VIRTUAL(stream->Device_(), &Device::SubmitTask).expects(never());
        } else {
            MOCKER_CPP_VIRTUAL(stream->Device_(), &Device::SubmitTask)
                .expects(once())
                .with(eq(&task))
                .will(returnValue(submitResult));
        }
        const bool failed = initFailure || submitResult != RT_ERROR_NONE;
        if (failed) {
            MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&task)).will(returnValue(RT_ERROR_NONE));
        } else {
            MOCKER_CPP(&TaskFactory::Recycle).expects(never());
        }
        InnerThreadLocalContainer::SetLastTaskId(101U);
        InnerThreadLocalContainer::SetLastStreamId(102U);
        EXPECT_EQ(Launch(doorbell, stream), initFailure ? RT_ERROR_INVALID_VALUE : submitResult);
        EXPECT_EQ(InnerThreadLocalContainer::GetLastTaskId(), failed ? 101U : GetFlipTaskId(37U, 2U));
        EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), failed ? 102U : static_cast<uint32_t>(stream->Id_()));
        if (!initFailure) {
            EXPECT_EQ(task.type, type);
            if (doorbell) {
                EXPECT_EQ(task.u.rdmaDbSendTask.taskDbIndex.value, 1U);
                EXPECT_EQ(task.u.rdmaDbSendTask.taskDbInfo.value, 2ULL);
            } else {
                EXPECT_EQ(task.u.rdmaSendTask.sqIndex, 1U);
                EXPECT_EQ(task.u.rdmaSendTask.wqeIndex, 2U);
            }
        }
        GlobalMockObject::verify();
    }

    void CheckSubmission(tsTaskType_t expectedType)
    {
        ASSERT_EQ(rtStreamSynchronizeWithTimeout(stream_, SYNC_TIMEOUT_MS), ACL_RT_SUCCESS);
        // Unregister under the HAL stub lock before reading the captured command.
        StubSetSqMsgObserver({});
        ASSERT_EQ(sendCount_, 1U);
        ASSERT_EQ(command_.type, expectedType);
        EXPECT_EQ(command_.streamID, streamId_);
        EXPECT_EQ(submittedDeviceId_, static_cast<uint32_t>(DEVICE_ID));
        EXPECT_EQ(submittedTsId_, tsId_);
        EXPECT_EQ(submittedSqId_, sqId_);
        EXPECT_EQ(submittedCmdCount_, 1U);
    }

    void CheckNoSubmission()
    {
        EXPECT_EQ(rtStreamSynchronizeWithTimeout(stream_, SYNC_TIMEOUT_MS), ACL_RT_SUCCESS);
        StubSetSqMsgObserver({});
        EXPECT_EQ(sendCount_, 0U);
    }

    rtStream_t stream_ = nullptr;
    rtCommand_t command_ = {};

    uint32_t savedTaskId_ = 0U;
    uint32_t savedStreamId_ = 0U;
    bool deviceSet_ = false;
    uint16_t streamId_ = 0U;
    uint32_t sqId_ = 0U;
    uint32_t tsId_ = 0U;
    uint32_t sendCount_ = 0U;
    uint32_t submittedDeviceId_ = 0U;
    uint32_t submittedTsId_ = 0U;
    uint32_t submittedSqId_ = 0U;
    uint32_t submittedCmdCount_ = 0U;
};
} // namespace

TEST_F(RtUtestRdmaLaunch, RdmaSendSubmitsSqAndWqeIndices)
{
    constexpr uint32_t SQ_INDEX = 0x11223344U;
    constexpr uint32_t WQE_INDEX = 0x55667788U;

    ASSERT_EQ(rtRDMASend(SQ_INDEX, WQE_INDEX, stream_), ACL_RT_SUCCESS);
    ASSERT_NO_FATAL_FAILURE(CheckSubmission(TS_TASK_TYPE_RDMA_SEND));
    EXPECT_EQ(command_.u.rdmaSendTask.sqIndex, SQ_INDEX);
    EXPECT_EQ(command_.u.rdmaSendTask.wqeIndex, WQE_INDEX);
}

TEST_F(RtUtestRdmaLaunch, RdmaDbSendSubmitsDoorbellIndexAndValue)
{
    constexpr uint32_t DB_INDEX = 0x10203040U;
    constexpr uint64_t DB_INFO = 0x1122334455667788ULL;

    ASSERT_EQ(rtRDMADBSend(DB_INDEX, DB_INFO, stream_), ACL_RT_SUCCESS);
    ASSERT_NO_FATAL_FAILURE(CheckSubmission(TS_TASK_TYPE_RDMA_DB_SEND));
    EXPECT_EQ(command_.u.rdmaDbSendTask.dbIndex, DB_INDEX);
    EXPECT_EQ(command_.u.rdmaDbSendTask.dbInfo, DB_INFO);
}

TEST_F(RtUtestRdmaLaunch, RdmaSendDefaultStreamSubmitsPayloadToItsOwnQueue)
{
    const auto* context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    const auto* stream = context->DefaultStream_();
    ASSERT_NE(stream, nullptr);
    streamId_ = static_cast<uint16_t>(stream->Id_());
    sqId_ = stream->GetSqId();
    tsId_ = stream->Device_()->DevGetTsId();
    ASSERT_EQ(rtRDMASend(0x10203040U, 0x55667788U, nullptr), ACL_RT_SUCCESS);
    ASSERT_EQ(rtStreamSynchronizeWithTimeout(nullptr, SYNC_TIMEOUT_MS), ACL_RT_SUCCESS);
    ASSERT_NO_FATAL_FAILURE(CheckSubmission(TS_TASK_TYPE_RDMA_SEND));
    EXPECT_EQ(command_.u.rdmaSendTask.sqIndex, 0x10203040U);
    EXPECT_EQ(command_.u.rdmaSendTask.wqeIndex, 0x55667788U);
}

TEST_F(RtUtestRdmaLaunch, RdmaDbSendDefaultStreamSubmitsPayloadToItsOwnQueue)
{
    const auto* context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    const auto* stream = context->DefaultStream_();
    ASSERT_NE(stream, nullptr);
    streamId_ = static_cast<uint16_t>(stream->Id_());
    sqId_ = stream->GetSqId();
    tsId_ = stream->Device_()->DevGetTsId();
    ASSERT_EQ(rtRDMADBSend(0x10203040U, 0x1122334455667788ULL, nullptr), ACL_RT_SUCCESS);
    ASSERT_EQ(rtStreamSynchronizeWithTimeout(nullptr, SYNC_TIMEOUT_MS), ACL_RT_SUCCESS);
    ASSERT_NO_FATAL_FAILURE(CheckSubmission(TS_TASK_TYPE_RDMA_DB_SEND));
    EXPECT_EQ(command_.u.rdmaDbSendTask.dbIndex, 0x10203040U);
    EXPECT_EQ(command_.u.rdmaDbSendTask.dbInfo, 0x1122334455667788ULL);
}

TEST_F(RtUtestRdmaLaunch, RdmaSendRejectsStreamFromAnotherContextWithoutSubmission)
{
    rtContext_t original = nullptr;
    rtContext_t other = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&original), ACL_RT_SUCCESS);
    ASSERT_EQ(rtCtxCreate(&other, 0, DEVICE_ID), ACL_RT_SUCCESS);
    EXPECT_EQ(rtRDMASend(0x10203040U, 0x55667788U, stream_), ACL_ERROR_RT_STREAM_CONTEXT);
    EXPECT_EQ(rtCtxSetCurrent(original), ACL_RT_SUCCESS);
    EXPECT_EQ(rtCtxDestroy(other), ACL_RT_SUCCESS);
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, RdmaDbSendRejectsStreamFromAnotherContextWithoutSubmission)
{
    rtContext_t original = nullptr;
    rtContext_t other = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&original), ACL_RT_SUCCESS);
    ASSERT_EQ(rtCtxCreate(&other, 0, DEVICE_ID), ACL_RT_SUCCESS);
    EXPECT_EQ(rtRDMADBSend(0x10203040U, 0x1122334455667788ULL, stream_), ACL_ERROR_RT_STREAM_CONTEXT);
    EXPECT_EQ(rtCtxSetCurrent(original), ACL_RT_SUCCESS);
    EXPECT_EQ(rtCtxDestroy(other), ACL_RT_SUCCESS);
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, LogicCqLifecycleReleasesAllocatedIndices)
{
    // Exceed the stub's 1024-entry pool to catch leaks across repeated test runs.
    for (uint32_t i = 0U; i < 1025U; ++i) {
        halSqCqInputInfo input = {};
        input.type = DRV_LOGIC_TYPE;
        input.tsId = tsId_;
        input.info[0] = streamId_;
        halSqCqOutputInfo output = {};
        ASSERT_EQ(halSqCqAllocate(DEVICE_ID, &input, &output), DRV_ERROR_NONE);
        EXPECT_LT(output.cqId, 1024U);
        halSqCqFreeInfo release = {};
        release.type = DRV_LOGIC_TYPE;
        release.tsId = tsId_;
        release.sqId = UINT32_MAX;
        release.cqId = output.cqId;
        ASSERT_EQ(halSqCqFree(DEVICE_ID, &release), DRV_ERROR_NONE);
    }
}

TEST_F(RtUtestRdmaLaunch, RdmaSendPreservesZeroAndMaximumValuesAcrossRepeatedCalls)
{
    for (const uint64_t value : {0ULL, 0xFFFFFFFFFFFFFFFFULL}) {
        sendCount_ = 0U;
        const uint32_t index = static_cast<uint32_t>(value);
        // Keep the observer installed across both independent submissions.
        ASSERT_EQ(rtRDMASend(index, static_cast<uint32_t>(value), stream_), ACL_RT_SUCCESS);
        ASSERT_EQ(rtStreamSynchronizeWithTimeout(stream_, SYNC_TIMEOUT_MS), ACL_RT_SUCCESS);
        EXPECT_EQ(sendCount_, 1U);
        EXPECT_EQ(command_.type, TS_TASK_TYPE_RDMA_SEND);
        EXPECT_EQ(command_.u.rdmaSendTask.sqIndex, index);
        EXPECT_EQ(command_.u.rdmaSendTask.wqeIndex, static_cast<uint32_t>(value));
    }
    StubSetSqMsgObserver({});
}

TEST_F(RtUtestRdmaLaunch, RdmaDbSendPreservesZeroAndMaximumValuesAcrossRepeatedCalls)
{
    for (const uint64_t value : {0ULL, 0xFFFFFFFFFFFFFFFFULL}) {
        sendCount_ = 0U;
        const uint32_t index = static_cast<uint32_t>(value);
        // Keep the observer installed across both independent submissions.
        ASSERT_EQ(rtRDMADBSend(index, value, stream_), ACL_RT_SUCCESS);
        ASSERT_EQ(rtStreamSynchronizeWithTimeout(stream_, SYNC_TIMEOUT_MS), ACL_RT_SUCCESS);
        EXPECT_EQ(sendCount_, 1U);
        EXPECT_EQ(command_.type, TS_TASK_TYPE_RDMA_DB_SEND);
        EXPECT_EQ(command_.u.rdmaDbSendTask.dbIndex, index);
        EXPECT_EQ(command_.u.rdmaDbSendTask.dbInfo, value);
    }
    StubSetSqMsgObserver({});
}

TEST_F(RtUtestRdmaLaunch, RdmaSendRejectsUnsupportedChipWithoutSubmission)
{
    const rtChipType_t saved = GlobalContainer::GetRtChipType();
    const ScopeGuard restoreChip([=] { GlobalContainer::SetRtChipType(saved); });
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    EXPECT_EQ(rtRDMASend(0x10203040U, 0x55667788U, stream_), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    GlobalContainer::SetRtChipType(saved);
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, RdmaDbSendRejectsUnsupportedChipWithoutSubmission)
{
    const rtChipType_t saved = GlobalContainer::GetRtChipType();
    const ScopeGuard restoreChip([=] { GlobalContainer::SetRtChipType(saved); });
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    EXPECT_EQ(rtRDMADBSend(0x10203040U, 0x1122334455667788ULL, stream_), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    GlobalContainer::SetRtChipType(saved);
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, RdmaSendRejectsMissingCurrentContextWithoutSubmission)
{
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    EXPECT_EQ(rtRDMASend(0x10203040U, 0x55667788U, nullptr), ACL_ERROR_RT_CONTEXT_NULL);
    GlobalMockObject::verify();
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, RdmaDbSendRejectsMissingCurrentContextWithoutSubmission)
{
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    EXPECT_EQ(rtRDMADBSend(0x10203040U, 0x1122334455667788ULL, nullptr), ACL_ERROR_RT_CONTEXT_NULL);
    GlobalMockObject::verify();
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, RDMASendInitializationFailureDoesNotSubmit)
{
    CheckTaskLifecycle(false, true, RT_ERROR_NONE);
}

TEST_F(RtUtestRdmaLaunch, RDMADBSendInitializationFailureDoesNotSubmit)
{
    CheckTaskLifecycle(true, true, RT_ERROR_NONE);
}

TEST_F(RtUtestRdmaLaunch, InvalidContextRejectsBothInterfacesBeforeAllocation)
{
    Context untracked(nullptr, false);
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&untracked));
    MOCKER_CPP(&Stream::AllocTask).expects(never());
    for (const bool doorbell : {false, true}) {
        SCOPED_TRACE(doorbell);
        EXPECT_EQ(Launch(doorbell, rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_CONTEXT_NULL);
    }
    GlobalMockObject::verify();
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, MissingDefaultStreamRejectsBothInterfacesBeforeAllocation)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    Stream* const saved = context->DefaultStream_();
    const ScopeGuard restoreDefaultStream([=] { context->SetDefaultStream(saved); });
    context->SetDefaultStream(nullptr);
    MOCKER_CPP(&Stream::AllocTask).expects(never());
    for (const bool doorbell : {false, true}) {
        SCOPED_TRACE(doorbell);
        EXPECT_EQ(Launch(doorbell, nullptr), RT_ERROR_STREAM_NULL);
    }
    context->SetDefaultStream(saved);
    GlobalMockObject::verify();
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, AllocationFailurePropagatesWithoutSubmissionOrRecycle)
{
    for (const bool doorbell : {false, true}) {
        SCOPED_TRACE(doorbell);
        Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
        const auto type = doorbell ? TS_TASK_TYPE_RDMA_DB_SEND : TS_TASK_TYPE_RDMA_SEND;
        MOCKER_CPP(&Stream::AllocTask)
            .expects(once())
            .with(mockcpp::any(), eq(type), outBound(RT_ERROR_STREAM_FULL))
            .will(returnValue(static_cast<TaskInfo*>(nullptr)));
        MOCKER(RdmaSendTaskInit).expects(never());
        MOCKER(RdmaDbSendTaskInit).expects(never());
        MOCKER_CPP_VIRTUAL(stream->Device_(), &Device::SubmitTask).expects(never());
        MOCKER_CPP(&TaskFactory::Recycle).expects(never());
        InnerThreadLocalContainer::SetLastTaskId(101U);
        InnerThreadLocalContainer::SetLastStreamId(102U);
        EXPECT_EQ(Launch(doorbell, stream), RT_ERROR_STREAM_FULL);
        EXPECT_EQ(InnerThreadLocalContainer::GetLastTaskId(), 101U);
        EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), 102U);
        GlobalMockObject::verify();
    }
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, SubmissionFailurePropagatesAndRecyclesExactlyOnce)
{
    for (const bool doorbell : {false, true}) {
        SCOPED_TRACE(doorbell);
        CheckTaskLifecycle(doorbell, false, RT_ERROR_DRV_ERR);
    }
    CheckNoSubmission();
}

TEST_F(RtUtestRdmaLaunch, SuccessfulSubmissionUpdatesThreadTaskAndStreamIds)
{
    for (const bool doorbell : {false, true}) {
        SCOPED_TRACE(doorbell);
        CheckTaskLifecycle(doorbell, false, RT_ERROR_NONE);
    }
}
