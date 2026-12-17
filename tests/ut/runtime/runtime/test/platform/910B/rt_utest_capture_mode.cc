/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "driver/ascend_hal.h"
#include <algorithm>
#include <atomic>
#include <memory>
#include <fstream>
#include <mutex>
#include <string>
#include <pthread.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include "nlohmann/json.hpp"
#include "rt_utest_stub.h"
#include "../../common/scoped_log_level.hpp"

#define private public
#define protected public
#include "api_impl.hpp"
#include "runtime.hpp"
#include "model.hpp"
#include "model_c.hpp"
#include "capture_model.hpp"
#include "runtime/feature/aclgraph/stream_capture.hpp"
#include "cond_handle/cond_handle.hpp"
#include "rt_unwrap.h"
#include "rt_capture_model_mock_helper.hpp"
#include "raw_device.hpp"
#include "stars_engine.hpp"
#include "stub_task.hpp"
#include "module.hpp"
#include "notify.hpp"
#include "notify_task.h"
#include "event.hpp"
#include "event_c.hpp"
#include "task_info.hpp"
#include "event_task.h"
#include "memory_task.h"
#include "ffts_task.h"
#include "device/device_error_proc.hpp"
#include "program.hpp"
#include "uma_arg_loader.hpp"
#include "npu_driver.hpp"
#include "ctrl_res_pool.hpp"
#include "stream_sqcq_manage.hpp"
#include "davinci_kernel_task.h"
#include "profiler.hpp"
#include "rdma_task.h"
#include "stream_task.h"
#include "thread_local_container.hpp"
#include "runtime/rt_inner_model.h"
#include "capture_model_utils.hpp"
#include "memcpy_c.hpp"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "sq_addr_memory_pool.hpp"
#include "stream_jetty_handler.h"
#undef private
#undef protected
#include "api.hpp"
#include "capture_adapt.hpp"

using namespace testing;
using namespace cce::runtime;

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

Notify* CreateStubNotifyForCondHandle(Context* ctx, uint32_t flag)
{
    if ((ctx == nullptr) || (ctx->Device_() == nullptr)) {
        return nullptr;
    }
    Device* device = ctx->Device_();
    Notify* notify = new (std::nothrow) Notify(device->Id_(), device->DevGetTsId());
    if (notify == nullptr) {
        return nullptr;
    }

    static uint32_t notifyId = 0U;
    notify->SetNotifyFlag(flag);
    notify->notifyid_ = notifyId++;
    notify->phyId_ = 0U;
    notify->dev_ = nullptr;
    notify->driver_ = nullptr;
    return notify;
}

rtError_t StubCreateNotifyForCondHandle(Context* ctx, Notify** notify, uint32_t flag)
{
    *notify = CreateStubNotifyForCondHandle(ctx, flag);
    if (*notify == nullptr) {
        return RT_ERROR_NOTIFY_NEW;
    }
    return RT_ERROR_NONE;
}

class CloudV2CaptureModelTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        isCfgOpWaitTaskTimeout = rtInstance->timeoutConfig_.isCfgOpWaitTaskTimeout;
        isCfgOpExcTaskTimeout = rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout;
        rtInstance->timeoutConfig_.isCfgOpWaitTaskTimeout = false;
        rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = false;
        rtSetDevice(0);
        Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SOFTWARE_SQ_ENABLE))
            .will(returnValue(true));
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SQ_DYNAMIC_ENABLE_CQE))
            .will(returnValue(true));
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
            .will(returnValue(true));
    }

    virtual void TearDown()
    {
        rtDeviceReset(0);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->timeoutConfig_.isCfgOpWaitTaskTimeout = isCfgOpWaitTaskTimeout;
        rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = isCfgOpExcTaskTimeout;
        GlobalMockObject::verify();
    }

private:
    rtChipType_t oldChipType;
    bool isCfgOpWaitTaskTimeout{false};
    bool isCfgOpExcTaskTimeout{false};
};

class CloudV2HostFuncUpdateTest : public CloudV2CaptureModelTest {
protected:
    void SetUp() override
    {
        CloudV2CaptureModelTest::SetUp();
        MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
        ASSERT_EQ(rtStreamCreate(&streamHandle_, 0), RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        ASSERT_NE(stream_, nullptr);
        model_ = std::make_unique<CaptureModel>(RT_MODEL_CAPTURE_MODEL);
        model_->context_ = stream_->Context_();
        model_->SetSoftwareSqEnable();
        model_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
        stream_->SetModel(model_.get());
        stream_->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_RUNTIME);

        task_.stream = stream_;
        task_.id = 7U;
        ASSERT_EQ(CallbackLaunchTaskInit(&task_, OriginalCallback, &originalResult_, true, 0), RT_ERROR_NONE);
        task_.sqeNum = 1U;
        MOCKER_CPP(&Stream::IsSoftwareSqEnable).stubs().will(returnValue(true));
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos).stubs().will(returnValue(reinterpret_cast<uint8_t*>(&hostSqe_)));
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(&deviceSqe_)));
        MOCKER(BatchSendH2DAsyncTask).stubs().will(returnValue(RT_ERROR_NONE));
        ToConstructSqe(&task_, &hostSqe_, TaskSqeInfo{0ULL, 0ULL});
        report_.streamId = static_cast<uint16_t>(stream_->Id_());
        report_.taskId = task_.id;
        report_.isBlock = 1U;
        report_.hostFuncCbPtr = RtPtrToValue(OriginalCallback);
        report_.fnDataPtr = RtPtrToValue(&originalResult_);
    }

    void TearDown() override
    {
        MOCKER_CPP(&Stream::IsSoftwareSqEnable).reset();
        if (stream_ != nullptr) {
            stream_->SetModel(nullptr);
            stream_->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_NONE);
        }
        model_.reset();
        delete task_.updateInfo;
        if (streamHandle_ != nullptr) {
            EXPECT_EQ(rtStreamDestroy(streamHandle_), RT_ERROR_NONE);
        }
        CloudV2CaptureModelTest::TearDown();
    }

    static void OriginalCallback(void* data) { ++*static_cast<uint32_t*>(data); }

    static void UpdatedCallback(void* data) { *static_cast<uint32_t*>(data) += 10U; }

    rtError_t SetHostParams(rtCallback_t fn, void* userData)
    {
        rtTaskParams params{};
        params.type = RT_TASK_HOST;
        params.hostTaskParams = {fn, userData};
        return api_.TaskSetParams(&task_, &params, nullptr);
    }

    rtHostFuncCqReport_t ReportFromSqe() const
    {
        auto report = report_;
        report.hostFuncCbPtr = static_cast<uint64_t>(hostSqe_.callbackSqe.hostfunc_addr_low) |
                               (static_cast<uint64_t>(hostSqe_.callbackSqe.hostfuncAddrHigh) << 32U);
        report.fnDataPtr = static_cast<uint64_t>(hostSqe_.callbackSqe.fndata_low) |
                           (static_cast<uint64_t>(hostSqe_.callbackSqe.fndata_high) << 32U);
        return report;
    }

    ApiImpl api_;
    rtStarsSqe_t hostSqe_{};
    rtStarsSqe_t deviceSqe_{};
    TaskInfo task_{};
    std::unique_ptr<CaptureModel> model_;
    rtStream_t streamHandle_{nullptr};
    Stream* stream_{nullptr};
    rtHostFuncCqReport_t report_{};
    uint32_t originalResult_{0U};
};

TEST_F(CloudV2HostFuncUpdateTest, ReplayUsesParametersCarriedByEachSqe)
{
    rtTaskParams queried{};
    uint32_t overwrittenResult = 0U;
    uint32_t updateResult = 0U;
    uint32_t nextResult = 0U;
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    const auto originalReport = ReportFromSqe();
    ASSERT_EQ(SetHostParams(OriginalCallback, &overwrittenResult), RT_ERROR_NONE);
    ASSERT_EQ(SetHostParams(UpdatedCallback, &updateResult), RT_ERROR_NONE);
    ASSERT_EQ(api_.TaskGetParams(&task_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.hostTaskParams.fn, UpdatedCallback);
    EXPECT_EQ(queried.hostTaskParams.userData, &updateResult);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    const auto updatedReport = ReportFromSqe();
    ASSERT_EQ(SetHostParams(OriginalCallback, &nextResult), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    const auto nextReport = ReportFromSqe();
    auto& queue = task_.updateInfo->updateQueue;
    ASSERT_EQ(queue.size(), 2U);
    ASSERT_NE(queue.front().hostSqeBuffer, nullptr);
    ASSERT_NE(queue.back().hostSqeBuffer, nullptr);
    EXPECT_EQ(task_.updateInfo->latestValidSqe, queue.back().hostSqeBuffer);
    api_.ProcessHostFunc(originalReport, stream_->Device_());
    api_.ProcessHostFunc(updatedReport, stream_->Device_());
    api_.ProcessHostFunc(nextReport, stream_->Device_());
    EXPECT_EQ(originalResult_, 1U);
    EXPECT_EQ(updateResult, 10U);
    EXPECT_EQ(nextResult, 1U);
    EXPECT_EQ(overwrittenResult, 0U);
    // Callbacks consume report values. Completion, not callbacks, reclaims update items.
    EXPECT_EQ(queue.size(), 2U);
    PopCompletedUpdateItems(&task_, 2U);
    EXPECT_EQ(queue.size(), 1U);
    PopCompletedUpdateItems(&task_, 3U);
    EXPECT_TRUE(queue.empty());
}

TEST_F(CloudV2HostFuncUpdateTest, EndGraphReclaimsCompletedUpdateAndKeepsFutureParams)
{
    uint32_t firstResult = 0U;
    uint32_t nextResult = 0U;
    TaskInfo endGraphTask{};
    endGraphTask.stream = stream_;
    endGraphTask.u.endGraphNotifyWaitTask.endGraphModel = model_.get();
    MOCKER_CPP(&Context::ModelIsExistInContext)
        .stubs()
        .with(eq(static_cast<const Model*>(model_.get())))
        .will(returnValue(true));
    ASSERT_EQ(SetHostParams(UpdatedCallback, &firstResult), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    ASSERT_EQ(AttachGraphUpdateRes(&endGraphTask, model_.get()), RT_ERROR_NONE);

    EXPECT_EQ(SetHostParams(OriginalCallback, &nextResult), RT_ERROR_NONE);
    EXPECT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EndGraphNotifyWaitTaskUnInit(&endGraphTask);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
    EXPECT_EQ(task_.u.callbackLaunchTask.callBackFunc, UpdatedCallback);
    EXPECT_EQ(task_.u.callbackLaunchTask.fnData, &firstResult);
    const auto& queue = task_.updateInfo->updateQueue;
    ASSERT_EQ(queue.size(), 1U);
    EXPECT_EQ(queue.front().launchNo, 2U);
    EXPECT_EQ(queue.front().u.hostInfo.params.fn, OriginalCallback);
    EXPECT_EQ(queue.front().u.hostInfo.params.userData, &nextResult);
}

TEST_F(CloudV2HostFuncUpdateTest, DisabledReplaysDeferParamsAndEnablePublishesLatestSqe)
{
    uint32_t updatedResult = 0U;
    ASSERT_EQ(SetHostParams(UpdatedCallback, &updatedResult), RT_ERROR_NONE);
    // Use a nonblocking callback here to isolate SQE state; the group tests cover wait/reset.
    task_.u.callbackLaunchTask.isBlock = false;
    ToConstructSqe(&task_, &hostSqe_, TaskSqeInfo{0ULL, 0ULL});
    ASSERT_EQ(api_.ModelTaskDisable(&task_), RT_ERROR_NONE);
    for (uint32_t i = 0U; i < 3U; ++i) {
        ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
        EXPECT_EQ(hostSqe_.phSqe.task_type, TS_TASK_TYPE_NOP);
    }
    ASSERT_EQ(api_.ModelTaskEnable(&task_), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    const auto updatedReport = ReportFromSqe();
    EXPECT_EQ(updatedReport.hostFuncCbPtr, RtPtrToValue(UpdatedCallback));
    EXPECT_EQ(updatedReport.fnDataPtr, RtPtrToValue(&updatedResult));
    api_.ProcessHostFunc(updatedReport, stream_->Device_());
    EXPECT_EQ(updatedResult, 10U);
    ASSERT_EQ(api_.ModelTaskDisable(&task_), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    ASSERT_EQ(api_.ModelTaskEnable(&task_), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    api_.ProcessHostFunc(ReportFromSqe(), stream_->Device_());
    EXPECT_EQ(updatedResult, 20U);
    EXPECT_EQ(originalResult_, 0U);
}

TEST_F(CloudV2HostFuncUpdateTest, CompletionBeforeDelayedCallbackKeepsReportParameters)
{
    uint32_t updatedResult = 0U;
    uint32_t nextResult = 0U;
    ASSERT_EQ(SetHostParams(UpdatedCallback, &updatedResult), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    const auto firstReport = ReportFromSqe();
    ASSERT_EQ(SetHostParams(OriginalCallback, &nextResult), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    PopCompletedUpdateItems(&task_, 2U);
    ASSERT_TRUE(task_.updateInfo->updateQueue.empty());
    api_.ProcessHostFunc(firstReport, stream_->Device_());
    EXPECT_EQ(updatedResult, 10U);
    EXPECT_EQ(nextResult, 0U);
    api_.ProcessHostFunc(ReportFromSqe(), stream_->Device_());
    EXPECT_EQ(nextResult, 1U);
}

TEST_F(CloudV2HostFuncUpdateTest, ValidationFailureDoesNotFaultOrConsumeUpdates)
{
    MOCKER_CPP(&CaptureModel::CheckUpdateTask).stubs().will(returnValue(RT_ERROR_MODEL_EXE_FAILED));
    EXPECT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 0U);
}

TEST_F(CloudV2HostFuncUpdateTest, ParameterPreparationFailureFaultsModel)
{
    uint32_t result = 0U;
    ASSERT_EQ(SetHostParams(UpdatedCallback, &result), RT_ERROR_NONE);
    MOCKER(UpdateSqeBufferAndInitCopyBuffer).expects(once()).will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    EXPECT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 0U);
}

TEST_F(CloudV2HostFuncUpdateTest, ReplayPreparationFailureFaultsWithoutStateUpdates)
{
    MOCKER_CPP(&CaptureModel::PrepareExternalRecordReplayInfo)
        .expects(once())
        .will(returnValue(RT_ERROR_MODEL_EXE_FAILED));
    EXPECT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 0U);
}

TEST_F(CloudV2HostFuncUpdateTest, RejectsNullCallback)
{
    EXPECT_EQ(SetHostParams(nullptr, &originalResult_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(CloudV2HostFuncUpdateTest, RejectsUserSubscribedStream)
{
    stream_->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_USER);
    EXPECT_EQ(SetHostParams(UpdatedCallback, &originalResult_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(CloudV2HostFuncUpdateTest, CallbackReportOutsideCaptureUsesOriginalParams)
{
    stream_->SetModel(nullptr);
    api_.ProcessHostFunc(report_, stream_->Device_());
    EXPECT_EQ(originalResult_, 1U);
}

TEST_F(CloudV2CaptureModelTest, SoftwareSqModelDeconstructTrimsPoolWithoutAllocatedSqCq)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&ctx), RT_ERROR_NONE);
    Context* const context = static_cast<Context*>(ctx);
    DeviceSqCqPool* const sqCqPool = context->Device_()->GetDeviceSqCqManage();
    const uint32_t totalResNumBefore = sqCqPool->GetSqCqPoolTotalResNum();
    const uint32_t freeResNumBefore = sqCqPool->GetSqCqPoolFreeResNum();
    sqCqPool->PreAllocSqCq();
    ASSERT_EQ(sqCqPool->GetSqCqPoolTotalResNum(), totalResNumBefore + 1U);
    ASSERT_EQ(sqCqPool->GetSqCqPoolFreeResNum(), freeResNumBefore + 1U);

    CaptureModel* const captureModel = new CaptureModel();
    captureModel->context_ = context;
    captureModel->SetSoftwareSqEnable();
    captureModel->logicSqs_.resize(1U, nullptr);
    EXPECT_EQ(captureModel->sqCqNum_, 0U);

    captureModel->DeconstructSqCq();
    EXPECT_EQ(sqCqPool->GetSqCqPoolTotalResNum(), totalResNumBefore);
    EXPECT_EQ(sqCqPool->GetSqCqPoolFreeResNum(), freeResNumBefore);

    captureModel->logicSqs_.clear();
    delete captureModel;
}

TEST_F(CloudV2CaptureModelTest, SoftwareSqModelReleaseKeepsPoolWithoutAllocatedSqCq)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&ctx), RT_ERROR_NONE);
    Context* const context = static_cast<Context*>(ctx);
    DeviceSqCqPool* const sqCqPool = context->Device_()->GetDeviceSqCqManage();
    sqCqPool->PreAllocSqCq();
    const uint32_t totalResNumBefore = sqCqPool->GetSqCqPoolTotalResNum();
    const uint32_t freeResNumBefore = sqCqPool->GetSqCqPoolFreeResNum();

    CaptureModel* const captureModel = new CaptureModel();
    captureModel->context_ = context;
    captureModel->SetSoftwareSqEnable();
    captureModel->logicSqs_.resize(1U, nullptr);
    uint32_t releaseSqNum = 1U;
    uint32_t releaseNtyNum = 1U;

    EXPECT_EQ(captureModel->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum), RT_ERROR_NONE);
    EXPECT_EQ(releaseSqNum, 0U);
    EXPECT_EQ(releaseNtyNum, 0U);
    EXPECT_EQ(sqCqPool->GetSqCqPoolTotalResNum(), totalResNumBefore);
    EXPECT_EQ(sqCqPool->GetSqCqPoolFreeResNum(), freeResNumBefore);

    captureModel->logicSqs_.clear();
    delete captureModel;
}

TEST_F(CloudV2CaptureModelTest, RunningSoftwareSqModelReleaseKeepsPool)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&ctx), RT_ERROR_NONE);
    Context* const context = static_cast<Context*>(ctx);
    DeviceSqCqPool* const sqCqPool = context->Device_()->GetDeviceSqCqManage();
    sqCqPool->PreAllocSqCq();
    const uint32_t totalResNumBefore = sqCqPool->GetSqCqPoolTotalResNum();
    const uint32_t freeResNumBefore = sqCqPool->GetSqCqPoolFreeResNum();

    CaptureModel* const captureModel = new CaptureModel();
    captureModel->context_ = context;
    captureModel->SetSoftwareSqEnable();
    captureModel->logicSqs_.resize(1U, nullptr);
    captureModel->refCount_ = 1U;
    uint32_t releaseSqNum = 1U;
    uint32_t releaseNtyNum = 1U;

    EXPECT_EQ(captureModel->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum), RT_ERROR_NONE);
    EXPECT_EQ(releaseSqNum, 0U);
    EXPECT_EQ(releaseNtyNum, 0U);
    EXPECT_EQ(sqCqPool->GetSqCqPoolTotalResNum(), totalResNumBefore);
    EXPECT_EQ(sqCqPool->GetSqCqPoolFreeResNum(), freeResNumBefore);

    captureModel->refCount_ = 0U;
    captureModel->logicSqs_.clear();
    delete captureModel;
}

TEST_F(CloudV2CaptureModelTest, NonSoftwareSqModelDestroyWithNoLogicSqKeepsSqCqPool)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&ctx), RT_ERROR_NONE);
    Context* const context = static_cast<Context*>(ctx);
    DeviceSqCqPool* const sqCqPool = context->Device_()->GetDeviceSqCqManage();
    sqCqPool->PreAllocSqCq();
    const uint32_t totalSqCqNumBefore = sqCqPool->GetSqCqPoolTotalResNum();
    const uint32_t freeSqCqNumBefore = sqCqPool->GetSqCqPoolFreeResNum();

    CaptureModel* const captureModel = new CaptureModel();
    captureModel->context_ = context;
    delete captureModel;

    EXPECT_EQ(sqCqPool->GetSqCqPoolTotalResNum(), totalSqCqNumBefore);
    EXPECT_EQ(sqCqPool->GetSqCqPoolFreeResNum(), freeSqCqNumBefore);
}

TEST_F(CloudV2CaptureModelTest, CheckCaptureModelForUpdateRefreshesSupportResult)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);

    MOCKER(CheckCaptureModelSupportSoftwareSq)
        .expects(exactly(6))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_DRV_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_DRV_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    EXPECT_EQ(CheckCaptureModelForUpdate(streamObj), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(CheckCaptureModelForUpdate(streamObj), RT_ERROR_DRV_NOT_SUPPORT);
    TaskInfo task = {};
    task.stream = streamObj;
    ApiImpl api;
    EXPECT_EQ(api.ModelTaskDisable(&task), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.ModelTaskDisable(&task), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(api.ModelTaskEnable(&task), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.ModelTaskEnable(&task), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, CaptureModelPreviousExecutionDependency)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    Event event;
    CaptureModel captureModel;
    captureModel.context_ = stream->Context_();
    captureModel.executionOrderEvent_ = &event;

    MOCKER(EvtWait).expects(once()).with(&event, stream, MAX_UINT32_NUM).will(returnValue(RT_ERROR_INVALID_VALUE));

    captureModel.SetExeStream(nullptr);
    EXPECT_EQ(captureModel.AddPreviousExecutionDependency(stream), RT_ERROR_NONE);
    captureModel.SetExeStream(stream);
    EXPECT_EQ(captureModel.AddPreviousExecutionDependency(stream), RT_ERROR_NONE);

    Stream previousStream(stream->Device_(), 0U);
    captureModel.SetExeStream(&previousStream);
    EXPECT_EQ(captureModel.AddPreviousExecutionDependency(stream), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureModel.GetExeStream(), &previousStream);

    captureModel.executionOrderEvent_ = nullptr;
    captureModel.SetExeStream(nullptr);
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, CaptureModelExecutionOrderEventUsesV100Event)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);

    CaptureModel captureModel;
    Model* const model = &captureModel;
    ASSERT_EQ(model->Setup(context), RT_ERROR_NONE);
    Event*& event = captureModel.executionOrderEvent_;
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->EventOwner_(), EventOwner::EVENT_INNER);
    EXPECT_TRUE(event->isNewMode_);

    TryToFreeEventIdAndDestroyEvent(&event, event->EventId_(), true);
    EXPECT_EQ(event, nullptr);
}

TEST_F(CloudV2CaptureModelTest, SubmitRdmaPiValueModifyTaskRecyclesTaskWhenCaptureModelIsMissing)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    Stream captureStream(device, 0U);
    Stream stream(device, 0U);
    stream.UpdateCaptureStream(&captureStream);
    rtFftsPlusWriteValueCtx_t writeValueCtx = {};
    writeValueCtx.contextType = RT_CTX_TYPE_WRITE_VALUE_RDMA;
    rtFftsPlusTaskInfo_t taskInfo = {};
    taskInfo.descBuf = &writeValueCtx;
    taskInfo.descBufLen = sizeof(writeValueCtx);
    taskInfo.descAddrType = RT_FFTS_PLUS_CTX_DESC_ADDR_TYPE_HOST;

    TaskInfo task = {};
    task.stream = &captureStream;
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER(RdmaPiValueModifyTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&task)).will(returnValue(0));
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).expects(never());

    EXPECT_EQ(SubmitRdmaPiValueModifyTask(&stream, &taskInfo, &writeValueCtx), RT_ERROR_MODEL_NULL);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, SUBMIT_RDMA_PI_VALUE_MODIFY_TASK)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream);

    rtFftsPlusTaskInfo_t fftsPlusTaskInfo;
    rtFftsPlusSqe_t sqe;
    fftsPlusTaskInfo.fftsPlusSqe = &sqe;
    rtFftsPlusWriteValueCtx_t writeValueCtx;
    writeValueCtx.contextType = RT_CTX_TYPE_WRITE_VALUE_RDMA;
    fftsPlusTaskInfo.descBuf = &writeValueCtx;
    fftsPlusTaskInfo.descBufLen = sizeof(rtFftsPlusWriteValueCtx_t);
    fftsPlusTaskInfo.descAddrType = RT_FFTS_PLUS_CTX_DESC_ADDR_TYPE_HOST;
    int32_t deviceDescAlignBuf = 1;
    Context* curCtx = static_cast<Context*>(ctx);
    MOCKER_CPP_VIRTUAL(curCtx->device_, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));
    ret = SubmitRdmaPiValueModifyTask(rt_ut::UnwrapOrNull<Stream>(stream), &fftsPlusTaskInfo, &deviceDescAlignBuf);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, PRINT_DFX_INFO)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    CaptureModel* captureModel = new CaptureModel();
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;
    int32_t piValueModifyStreamId = 1;
    uint16_t piValueModifyTaskId = 1;
    captureModel->InsertRdmaPiValueModifyInfo(piValueModifyStreamId, piValueModifyTaskId);

    TaskInfo piValueModifyTask = {};
    piValueModifyTask.type = TS_TASK_TYPE_RDMA_PI_VALUE_MODIFY;
    piValueModifyTask.u.rdmaPiValueModifyInfo.rdmaSubContextCount = 1;
    MOCKER_CPP(&TaskFactory::GetTask)
        .stubs()
        .with(mockcpp::any(), mockcpp::any())
        .will(returnValue(&piValueModifyTask));

    std::vector<uint64_t> rdmaPiValueInfo{1};
    MOCKER_CPP_VIRTUAL(stm->Device_()->Driver_(), &Driver::MemCopySync)
        .stubs()
        .with(
            outBoundP(static_cast<void*>(rdmaPiValueInfo.data()), sizeof(void*)), mockcpp::any(), mockcpp::any(),
            mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    Notify notify(0, 0);
    notify.endGraphModel_ = captureModel;

    TaskInfo taskInfo = {};
    taskInfo.errorCode = RT_ERROR_INVALID_VALUE;
    taskInfo.stream = stm;
    taskInfo.u.notifywaitTask.isCountNotify = false;
    taskInfo.u.notifywaitTask.u.notify = &notify;

    PrintDfxInfoForRdmaPiValueModifyTask(&taskInfo, 0);

    notify.Setup();
    notify.FreeId();
    notify.AllocId();
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureModel->UpdateNotifyId(stm);
    captureModel->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);

    captureModel->BuildSqCq(stm);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    captureModel->streams_.clear();
    delete captureModel;
    curCtx->models_.clear();
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, PRINT_DFX_DEBUG_INFO)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    CaptureModel* captureModel = new CaptureModel();
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;
    int32_t piValueModifyStreamId = 1;
    uint16_t piValueModifyTaskId = 1;
    captureModel->InsertRdmaPiValueModifyInfo(piValueModifyStreamId, piValueModifyTaskId);

    TaskInfo piValueModifyTask = {};
    piValueModifyTask.type = TS_TASK_TYPE_RDMA_PI_VALUE_MODIFY;
    piValueModifyTask.u.rdmaPiValueModifyInfo.rdmaSubContextCount = 1;
    MOCKER_CPP(&TaskFactory::GetTask)
        .stubs()
        .with(mockcpp::any(), mockcpp::any())
        .will(returnValue(&piValueModifyTask));

    std::vector<uint64_t> rdmaPiValueInfo{1};
    MOCKER_CPP_VIRTUAL(stm->Device_()->Driver_(), &Driver::MemCopySync)
        .stubs()
        .with(
            outBoundP(static_cast<void*>(rdmaPiValueInfo.data()), sizeof(void*)), mockcpp::any(), mockcpp::any(),
            mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    Notify notify(0, 0);
    notify.endGraphModel_ = captureModel;

    TaskInfo taskInfo = {};
    taskInfo.errorCode = RT_ERROR_NONE;
    taskInfo.stream = stm;
    taskInfo.u.notifywaitTask.isCountNotify = false;
    taskInfo.u.notifywaitTask.u.notify = &notify;

    PrintDfxInfoForRdmaPiValueModifyTask(&taskInfo, 0);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    captureModel->streams_.clear();
    delete captureModel;
    curCtx->models_.clear();
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, PRINT_DFX_INFO_FAIL)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    Model* captureModel = new Model();
    captureModel->modelType_ = RT_MODEL_CAPTURE_MODEL;
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;

    Notify notify(0, 0);
    notify.endGraphModel_ = captureModel;

    TaskInfo taskInfo = {};
    taskInfo.errorCode = RT_ERROR_NONE;
    taskInfo.stream = stm;
    taskInfo.u.notifywaitTask.isCountNotify = false;
    taskInfo.u.notifywaitTask.u.notify = &notify;

    PrintDfxInfoForRdmaPiValueModifyTask(&taskInfo, 0);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    captureModel->streams_.clear();
    delete captureModel;
    curCtx->models_.clear();
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, PRINT_DFX_DEBUG_INFO_NONE)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    CaptureModel* captureModel = new CaptureModel();
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;
    int32_t piValueModifyStreamId = 1;
    uint16_t piValueModifyTaskId = 1;
    captureModel->InsertRdmaPiValueModifyInfo(piValueModifyStreamId, piValueModifyTaskId);

    Notify notify(0, 0);
    notify.endGraphModel_ = captureModel;

    TaskInfo taskInfo = {};
    taskInfo.errorCode = RT_ERROR_NONE;
    taskInfo.stream = stm;
    taskInfo.u.notifywaitTask.isCountNotify = false;
    taskInfo.u.notifywaitTask.u.notify = &notify;

    PrintDfxInfoForRdmaPiValueModifyTask(&taskInfo, 0);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    captureModel->streams_.clear();
    delete captureModel;
    curCtx->models_.clear();
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, PRINT_DFX_DEBUG_ZERO)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    CaptureModel* captureModel = new CaptureModel();
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;
    int32_t piValueModifyStreamId = 1;
    uint16_t piValueModifyTaskId = 1;
    captureModel->InsertRdmaPiValueModifyInfo(piValueModifyStreamId, piValueModifyTaskId);

    TaskInfo piValueModifyTask = {};
    piValueModifyTask.type = TS_TASK_TYPE_RDMA_PI_VALUE_MODIFY;
    piValueModifyTask.u.rdmaPiValueModifyInfo.rdmaSubContextCount = 0;
    MOCKER_CPP(&TaskFactory::GetTask)
        .stubs()
        .with(mockcpp::any(), mockcpp::any())
        .will(returnValue(&piValueModifyTask));

    Notify notify(0, 0);
    notify.endGraphModel_ = captureModel;

    TaskInfo taskInfo = {};
    taskInfo.errorCode = RT_ERROR_NONE;
    taskInfo.stream = stm;
    taskInfo.u.notifywaitTask.isCountNotify = false;
    taskInfo.u.notifywaitTask.u.notify = &notify;

    PrintDfxInfoForRdmaPiValueModifyTask(&taskInfo, 0);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    captureModel->streams_.clear();
    delete captureModel;
    curCtx->models_.clear();
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, PRINT_DFX_DEBUG_INFO_COPY_FAIL)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    CaptureModel* captureModel = new CaptureModel();
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;
    int32_t piValueModifyStreamId = 1;
    uint16_t piValueModifyTaskId = 1;
    captureModel->InsertRdmaPiValueModifyInfo(piValueModifyStreamId, piValueModifyTaskId);

    TaskInfo piValueModifyTask = {};
    piValueModifyTask.type = TS_TASK_TYPE_RDMA_PI_VALUE_MODIFY;
    piValueModifyTask.u.rdmaPiValueModifyInfo.rdmaSubContextCount = 1;
    MOCKER_CPP(&TaskFactory::GetTask)
        .stubs()
        .with(mockcpp::any(), mockcpp::any())
        .will(returnValue(&piValueModifyTask));

    MOCKER_CPP_VIRTUAL(stm->Device_()->Driver_(), &Driver::MemCopySync)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    Notify notify(0, 0);
    notify.endGraphModel_ = captureModel;

    TaskInfo taskInfo = {};
    taskInfo.errorCode = RT_ERROR_NONE;
    taskInfo.stream = stm;
    taskInfo.u.notifywaitTask.isCountNotify = false;
    taskInfo.u.notifywaitTask.u.notify = &notify;

    PrintDfxInfoForRdmaPiValueModifyTask(&taskInfo, 0);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    captureModel->streams_.clear();
    delete captureModel;
    curCtx->models_.clear();
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, RDMA_PI_VALUE_MODIFY_TASK_INIT_FAILED)
{
    rtStream_t stream;
    auto ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    std::vector<uint64_t> rdmaPiValueDeviceAddrVec{1};

    MOCKER_CPP_VIRTUAL(stm->Device_()->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    ret = RdmaPiValueModifyTaskInit(&taskInfo, rdmaPiValueDeviceAddrVec);
    EXPECT_EQ(ret, RT_ERROR_DRV_MEMORY);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, RDMA_PI_VALUE_MODIFY_TASK_INIT_FAILED_2)
{
    rtStream_t stream;
    auto ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    std::vector<uint64_t> rdmaPiValueDeviceAddrVec{1};

    MOCKER(memcpy_s).stubs().will(returnValue(1));
    ret = RdmaPiValueModifyTaskInit(&taskInfo, rdmaPiValueDeviceAddrVec);
    EXPECT_EQ(ret, RT_ERROR_SEC_HANDLE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, RDMA_PI_VALUE_MODIFY_TASK_INIT_FAILED_3)
{
    rtStream_t stream;
    auto ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    std::vector<uint64_t> rdmaPiValueDeviceAddrVec{1};

    MOCKER(memcpy_s).stubs().will(returnValue(0)).then(returnValue(1));

    ret = RdmaPiValueModifyTaskInit(&taskInfo, rdmaPiValueDeviceAddrVec);
    EXPECT_EQ(ret, RT_ERROR_SEC_HANDLE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, RDMA_PI_VALUE_MODIFY_TASK_INIT_FAILED_4)
{
    rtStream_t stream;
    auto ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    std::vector<uint64_t> rdmaPiValueDeviceAddrVec{1};

    MOCKER(memcpy_s).stubs().will(returnValue(0));

    MOCKER_CPP_VIRTUAL(stm->Device_()->Driver_(), &Driver::MemCopySync)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    ret = RdmaPiValueModifyTaskInit(&taskInfo, rdmaPiValueDeviceAddrVec);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, GET_RDMA_TASK_INFO_EMPTY)
{
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo;
    fftsPlusTaskInfo.descAddrType = RT_FFTS_PLUS_CTX_DESC_ADDR_TYPE_DEVICE;
    std::vector<uint64_t> rdmaPiValueDeviceAddrVec;
    GetRdmaTaskInfoFromFftsPlusTask(&fftsPlusTaskInfo, nullptr, rdmaPiValueDeviceAddrVec);
    EXPECT_EQ(0, rdmaPiValueDeviceAddrVec.size());
}

TEST_F(CloudV2CaptureModelTest, GET_RDMA_TASK_INFO_EMPTY_2)
{
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo;
    fftsPlusTaskInfo.descAddrType = RT_FFTS_PLUS_CTX_DESC_ADDR_TYPE_HOST;
    fftsPlusTaskInfo.descBufLen = 1;
    std::vector<uint64_t> rdmaPiValueDeviceAddrVec;
    GetRdmaTaskInfoFromFftsPlusTask(&fftsPlusTaskInfo, nullptr, rdmaPiValueDeviceAddrVec);
    EXPECT_EQ(0, rdmaPiValueDeviceAddrVec.size());
}

TEST_F(CloudV2CaptureModelTest, PINRT_ERROR_INFO_RDMA_TASK)
{
    TaskInfo taskInfo = {};
    uint32_t devId = 0;
    PrintErrorInfoForRDMAPiValueModifyTask(&taskInfo, devId);
    EXPECT_EQ(0, devId);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_01)
{
    rtError_t error;
    rtStreamCaptureMode mode = RT_STREAM_CAPTURE_MODE_GLOBAL;

    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_GLOBAL);

    mode = RT_STREAM_CAPTURE_MODE_THREAD_LOCAL;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_GLOBAL);

    mode = RT_STREAM_CAPTURE_MODE_RELAXED;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);

    mode = RT_STREAM_CAPTURE_MODE_GLOBAL;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_RELAXED);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_02)
{
    rtError_t error;
    void* devPtr;

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStreamCaptureMode mode = RT_STREAM_CAPTURE_MODE_GLOBAL;

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_GLOBAL);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    mode = RT_STREAM_CAPTURE_MODE_THREAD_LOCAL;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_GLOBAL);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    mode = RT_STREAM_CAPTURE_MODE_RELAXED;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    mode = RT_STREAM_CAPTURE_MODE_GLOBAL;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_RELAXED);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_03)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model1;
    rtModel_t model2;
    rtModel_t model3;
    void* devPtr;

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream, &model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_RELAXED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream, &model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_04)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    rtStream_t stream3;
    rtModel_t model1;
    rtModel_t model2;
    rtModel_t model3;

    void* devPtr;

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqTail).stubs().will(returnValue(1));

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream3, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream2, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream3, RT_STREAM_CAPTURE_MODE_RELAXED);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream2, &model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream3, &model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_05)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    rtStream_t stream3;
    rtModel_t model1;
    rtModel_t model2;
    rtModel_t model3;

    void* devPtr;

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqTail).stubs().will(returnValue(1));

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream3, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_RELAXED);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream2, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream3, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream2, &model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream3, &model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_06)
{
    rtError_t error;
    rtStream_t stream1;
    rtModel_t model1;
    void* devPtr;
    rtStreamCaptureMode mode;

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream1);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    mode = RT_STREAM_CAPTURE_MODE_THREAD_LOCAL;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_GLOBAL);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    mode = RT_STREAM_CAPTURE_MODE_GLOBAL;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_07)
{
    rtError_t error;
    rtStream_t stream1;
    rtModel_t model1;
    void* devPtr;
    rtStreamCaptureMode mode;

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_RELAXED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream1);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    mode = RT_STREAM_CAPTURE_MODE_RELAXED;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_GLOBAL);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    mode = RT_STREAM_CAPTURE_MODE_GLOBAL;
    error = rtThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(mode, RT_STREAM_CAPTURE_MODE_RELAXED);

    error = rtMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_hardsq)
{
    rtError_t error;
    rtStream_t stream1;
    rtModel_t model1;

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halSupportFeature).stubs().will(returnValue(false)); // 不支持 FEATURE_TRSDRV_SQ_SUPPORT_DYNAMIC_BIND
    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_model_execute_with_null_stream)
{
    rtStream_t captureStream;
    rtModel_t model;
    void* devPtr;

    rtError_t error = rtMalloc(&devPtr, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID);
    ASSERT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&captureStream, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);
    error = rtStreamBeginCapture(captureStream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    ASSERT_EQ(error, RT_ERROR_NONE);
    error = rtsValueWrite(devPtr, 0U, 0U, captureStream);
    ASSERT_EQ(error, RT_ERROR_NONE);
    error = rtStreamEndCapture(captureStream, &model);
    ASSERT_EQ(error, RT_ERROR_NONE);

    EXPECT_EQ(rtModelExecute(model, nullptr, 0U), RT_ERROR_NONE);
    ASSERT_EQ(rtDeviceSynchronize(), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(captureStream), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(devPtr), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, AddedStreamReplayEventDirectionsAndReuse)
{
    rtStream_t stream = nullptr;
    rtStream_t addedStream = nullptr;
    rtStream_t executeStream = nullptr;
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&addedStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&executeStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamAddToModel(addedStream, model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    auto* captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    auto* added = rt_ut::UnwrapOrNull<Stream>(addedStream);
    auto* execute = rt_ut::UnwrapOrNull<Stream>(executeStream);
    EXPECT_EQ(captureModel->streamSyncEvent_, nullptr);
    MOCKER(EvtRecord).expects(exactly(2)).with(mockcpp::any(), eq(added)).will(returnValue(RT_ERROR_NONE));
    MOCKER(EvtWait)
        .expects(exactly(2))
        .with(mockcpp::any(), eq(execute), eq(MAX_UINT32_NUM))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(EvtRecord).expects(exactly(2)).with(mockcpp::any(), eq(execute)).will(returnValue(RT_ERROR_NONE));
    MOCKER(EvtWait)
        .expects(exactly(2))
        .with(mockcpp::any(), eq(added), eq(MAX_UINT32_NUM))
        .will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(captureModel->SetEventBeforeExecute(execute, captureModel), RT_ERROR_NONE);
    Event* const event = captureModel->streamSyncEvent_;
    ASSERT_NE(event, nullptr);
    EXPECT_TRUE(event->IsNewMode());
    EXPECT_NE(event, captureModel->executionOrderEvent_);
    EXPECT_EQ(captureModel->SetEventAfterExecute(execute, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->SetEventBeforeExecute(execute, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->SetEventAfterExecute(execute, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->streamSyncEvent_, event);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(executeStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(addedStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

class AddedStreamCaptureFailureTest : public CloudV2CaptureModelTest, public testing::WithParamInterface<bool> {};

TEST_P(AddedStreamCaptureFailureTest, RecordOrWaitFailureClearsModel)
{
    rtStream_t stream = nullptr;
    rtStream_t addedStream = nullptr;
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&addedStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamAddToModel(addedStream, model), RT_ERROR_NONE);
    if (GetParam()) {
        MOCKER_CPP(&Event::Record).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    } else {
        MOCKER_CPP(&Event::Wait).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    }
    EXPECT_EQ(rtStreamEndCapture(stream, &model), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(model, nullptr);
    EXPECT_EQ(rtStreamDestroy(addedStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

INSTANTIATE_TEST_SUITE_P(AddedStreamEvents, AddedStreamCaptureFailureTest, testing::Values(true, false));

class AddedStreamEventModeTest : public CloudV2CaptureModelTest, public testing::WithParamInterface<bool> {};

TEST_P(AddedStreamEventModeTest, MultipleAddedStreamsJoinWithEvents)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(GetParam()));
    if (GetParam()) {
        MOCKER(halSupportFeature).stubs().will(returnValue(false));
    }
    rtStream_t stream = nullptr;
    rtStream_t addedStreams[2] = {nullptr, nullptr};
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    for (auto& added : addedStreams) {
        ASSERT_EQ(rtStreamCreate(&added, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamAddToModel(added, model), RT_ERROR_NONE);
    }
    MOCKER_CPP(&Context::CreateNotify).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    auto* captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    EXPECT_EQ(captureModel->GetCaptureEvent().size(), 2U);
    for (Event* event : captureModel->GetCaptureEvent()) {
        EXPECT_EQ(event->IsHardwareMode(), GetParam());
        EXPECT_TRUE(event->IsCaptureStreamWaited());
    }
    Stream* const execute = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_EQ(captureModel->SetEventBeforeExecute(execute, captureModel), RT_ERROR_NONE);
    Event* const syncEvent = captureModel->streamSyncEvent_;
    ASSERT_NE(syncEvent, nullptr);
    EXPECT_EQ(syncEvent->IsHardwareMode(), GetParam());
    EXPECT_TRUE(syncEvent->IsNewMode());
    EXPECT_EQ(syncEvent->GetEventFlag(), RT_EVENT_DEFAULT);
    EXPECT_EQ(syncEvent->GetCaptureStream(), nullptr);
    EXPECT_EQ(captureModel->SetEventAfterExecute(execute, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->SetEventBeforeExecute(execute, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->SetEventAfterExecute(execute, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->streamSyncEvent_, syncEvent);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    for (auto added : addedStreams) {
        EXPECT_EQ(rtStreamDestroy(added), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

INSTANTIATE_TEST_SUITE_P(AddedStreamEvents, AddedStreamEventModeTest, testing::Values(true, false));

TEST_F(CloudV2CaptureModelTest, NoAddedStreamNeedsNoSyncEvent)
{
    rtStream_t stream = nullptr;
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    auto* captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    EXPECT_EQ(captureModel->SetEventBeforeExecute(nullptr, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->SetEventAfterExecute(nullptr, captureModel), RT_ERROR_NONE);
    EXPECT_EQ(captureModel->streamSyncEvent_, nullptr);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, AddedStreamJoinHandlesCascadeExpansion)
{
    rtStream_t stream = nullptr;
    rtStream_t addedStream = nullptr;
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&addedStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamAddToModel(addedStream, model), RT_ERROR_NONE);
    // Force the next captured record to extend the added stream, as on a full capture SQ.
    MOCKER(NeedCascadeExpandStream).stubs().will(returnValue(true)).then(returnValue(false));
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    auto* captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    auto* added = rt_ut::UnwrapOrNull<Stream>(addedStream);
    const auto& streams = captureModel->GetAddStreamMap();
    ASSERT_NE(streams.find(added), streams.end());
    EXPECT_EQ(streams.at(added).size(), 2U);
    EXPECT_EQ(captureModel->GetCaptureEvent().size(), 1U);
    for (Event* event : captureModel->GetCaptureEvent()) {
        EXPECT_TRUE(event->IsCaptureStreamWaited());
    }
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(addedStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, ExecuteRejectsForeignContextBeforePreprocessing)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    rtContext_t originalContext = nullptr;
    rtContext_t foreignContext = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&originalContext), RT_ERROR_NONE);
    ASSERT_EQ(rtCtxCreate(&foreignContext, 0, 0), RT_ERROR_NONE);
    Context* const foreign = Runtime::Instance()->CurrentContext();
    ASSERT_EQ(rtCtxSetCurrent(originalContext), RT_ERROR_NONE);
    Stream foreignStream(context->Device_(), 0);
    foreignStream.SetContext(foreign);
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    model.context_ = context;
    MOCKER_CPP(&CaptureModel::CheckExecuteReady).stubs().will(returnValue(RT_ERROR_NONE));
    // A failing stub keeps the unfixed path from submitting real tasks.
    MOCKER_CPP(&CaptureModel::PreModelExecute).expects(never()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(model.Execute(&foreignStream, -1), RT_ERROR_STREAM_CONTEXT);
    EXPECT_EQ(model.ExecuteAsync(&foreignStream), RT_ERROR_STREAM_CONTEXT);
    EXPECT_EQ(model.streamSyncEvent_, nullptr);
    EXPECT_EQ(model.GetExeStream(), nullptr);
    GlobalMockObject::verify();
    foreignStream.SetContext(nullptr);
    EXPECT_EQ(rtCtxDestroy(foreignContext), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, CaptureJoinRejectsMissingOrWrongModelBeforeAllocation)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    Stream original(context->Device_(), 0);
    Stream capture(context->Device_(), 0);
    Model normalModel;
    original.UpdateCaptureStream(&capture);
    MOCKER(CreateCaptureSyncEvent).expects(never()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(CaptureStreamRecordWait(context, &original, &original), RT_ERROR_MODEL_NULL);
    capture.SetModel(&normalModel);
    EXPECT_EQ(CaptureStreamRecordWait(context, &original, &original), RT_ERROR_MODEL_NULL);
    capture.SetModel(nullptr);
    original.UpdateCaptureStream(nullptr);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, AddedStreamReplayEventFailures)
{
    rtStream_t stream = nullptr;
    rtStream_t addedStream = nullptr;
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&addedStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamAddToModel(addedStream, model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    auto* captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    auto* execute = rt_ut::UnwrapOrNull<Stream>(stream);
    MOCKER(EvtRecord).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(captureModel->SetEventBeforeExecute(execute, captureModel), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureModel->SetEventAfterExecute(execute, captureModel), RT_ERROR_INVALID_VALUE);
    GlobalMockObject::verify();
    MOCKER(EvtRecord).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(EvtWait).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(captureModel->SetEventBeforeExecute(execute, captureModel), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureModel->SetEventAfterExecute(execute, captureModel), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(addedStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, AddedStreamReplayEventCreationFailure)
{
    rtStream_t stream = nullptr;
    rtStream_t addedStream = nullptr;
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&addedStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamAddToModel(addedStream, model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    auto* captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    auto* execute = rt_ut::UnwrapOrNull<Stream>(stream);
    MOCKER(CreateExecutionSyncEvent).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(captureModel->SetEventBeforeExecute(execute, captureModel), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureModel->streamSyncEvent_, nullptr);
    EXPECT_EQ(captureModel->SetEventAfterExecute(execute, captureModel), RT_ERROR_EVENT_NULL);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(addedStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, AddedStreamHardwareEventAllocationFailure)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Event* event = nullptr;
    Event prototype(context->Device_(), RT_EVENT_DEFAULT, context);
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(&prototype, &Event::GenEventId).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(CreateCaptureSyncEvent(context, &event), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(event, nullptr);
}

TEST_F(CloudV2CaptureModelTest, capture_mode_api_normal)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    rtStream_t streamExe;
    rtModel_t model1;
    void* srcPtr;
    void* dstPtr;
    void* devPtr;

    error = rtMalloc(&srcPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMalloc(&dstPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    rtPointerAttributes_t rtAttributes;
    rtAttributes.deviceID = 0;
    rtAttributes.memoryType = RT_MEMORY_TYPE_DEVICE;
    rtAttributes.locationType = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::PointerGetAttributes)
        .stubs()
        .with(outBoundP(&rtAttributes, sizeof(rtAttributes)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    error = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    error = rtStreamGetCaptureInfo(stream1, &status, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamAddToModel(stream2, model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsValueWrite(devPtr, 0, 0, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsValueWait(devPtr, 0, 0, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(dstPtr, 64, srcPtr, 64, RT_MEMCPY_DEVICE_TO_DEVICE, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model1, streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsModelExecuteAsync(model1, streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    CaptureModel* captureMdl1 = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1));
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl1->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);
    captureMdl1->BuildSqCq(rt_ut::UnwrapOrNull<Stream>(streamExe));
    captureMdl1->CaptureModelExecuteFinish(RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    rtFree(srcPtr);
    rtFree(dstPtr);
    rtFree(devPtr);
}
#include "stream_task.h"
TEST_F(CloudV2CaptureModelTest, capture_activestream)
{
    rtError_t error;
    CaptureModel cmodel(RT_MODEL_NORMAL);
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_STREAM_ACTIVE;
    StreamActiveTaskInfo* streamActiveTask = &(task.u.streamactiveTask);

    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    streamActiveTask->activeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    task.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    streamActiveTask->activeStreamSqId = 0;

    MOCKER(InitFuncCallParaForStreamActiveTask).stubs().will(returnValue(0));
    cmodel.MarkStreamActiveTask(&task);
    cmodel.context_ = rt_ut::UnwrapOrNull<Stream>(stream)->context_;
    cmodel.UpdateStreamActiveTaskFuncCallMem();

    MOCKER(ReConstructStreamActiveTaskFc).stubs().will(returnValue(1));
    cmodel.UpdateStreamActiveTaskFuncCallMem();

    rt_ut::UnwrapOrNull<Stream>(stream)->StarsCheckSqeFull(1);
    rt_ut::UnwrapOrNull<Stream>(stream)->StarsSqTailAdd();
    rt_ut::UnwrapOrNull<Stream>(stream)->StarsSqHeadSet(0);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

class CloudV2CondHandleTest : public testing::Test {
protected:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}

    std::string socVersion_;
    RawDevice* device_ = nullptr;
    const uint8_t* previousCapability_ = nullptr;
    uint32_t previousCapabilityLen_ = 0U;
    uint32_t previousCapabilityDepth_ = 0U;
    std::vector<uint8_t> capability_;

    virtual void SetUp()
    {
        rtSetDevice(0);
        socVersion_ = GlobalContainer::GetSocVersion();
        GlobalContainer::SetSocVersion("Ascend910B2");
        device_ = static_cast<RawDevice*>(Runtime::Instance()->GetDevice(0U, 0U));
        auto* engine = static_cast<StarsEngine*>(device_->Engine_());
        engine->DestroyRecycleThread();
        previousCapability_ = device_->tschCapability_;
        previousCapabilityLen_ = device_->tschCapaLen_;
        previousCapabilityDepth_ = device_->tschCapaDepth_;
        const uint32_t requiredLen = TS_FEATURE_AICORE_SYNC_MATCH_CHECK / ONE_BYTE_BITS + 1U;
        const bool hasCapability = previousCapability_ != nullptr && previousCapabilityDepth_ != 0U;
        const uint32_t depth = hasCapability ? previousCapabilityDepth_ : requiredLen;
        capability_.resize(std::max(previousCapabilityLen_, std::min(requiredLen, depth)), 0U);
        if (hasCapability) {
            std::copy_n(previousCapability_, previousCapabilityLen_, capability_.begin());
        } else {
            // Preserve the legacy feature results when no TSCH capability table is installed.
            for (uint32_t feature = 0U; feature <= TS_FEATURE_AICORE_SYNC_MATCH_CHECK; ++feature) {
                if (device_->CheckFeatureSupport(feature)) {
                    capability_[feature / ONE_BYTE_BITS] |= 1U << (feature % ONE_BYTE_BITS);
                }
            }
        }
        for (const auto feature :
             {TS_FEATURE_SOFTWARE_SQ_ENABLE, TS_FEATURE_ACLGRAPH_COND_OP, TS_FEATURE_SQ_DYNAMIC_ENABLE_CQE}) {
            capability_[(feature / ONE_BYTE_BITS) % depth] |= 1U << (feature % ONE_BYTE_BITS);
        }
        // Use real feature queries, including those made by the background recycler.
        device_->tschCapability_ = capability_.data();
        device_->tschCapaLen_ = static_cast<uint32_t>(capability_.size());
        device_->tschCapaDepth_ = depth;
        engine->CreateRecycleThread();
        Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SOFTWARE_SQ_ENABLE))
            .will(returnValue(true));
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_ACLGRAPH_COND_OP))
            .will(returnValue(true));
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SQ_DYNAMIC_ENABLE_CQE))
            .will(returnValue(true));
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
            .will(returnValue(true));
        MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    }

    virtual void TearDown()
    {
        auto* engine = static_cast<StarsEngine*>(device_->Engine_());
        engine->DestroyRecycleThread();
        device_->tschCapability_ = previousCapability_;
        device_->tschCapaLen_ = previousCapabilityLen_;
        device_->tschCapaDepth_ = previousCapabilityDepth_;
        GlobalContainer::SetSocVersion(socVersion_);
        engine->CreateRecycleThread();
        rtDeviceReset(0);
        GlobalMockObject::verify();
    }
};

TEST_F(CloudV2CondHandleTest, CondHandleWhileE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t subStream;
    ret = rtStreamCreate(&subStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    rtModel_t parentModel;
    ret = rtStreamGetCaptureInfo(stream, &status, &parentModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtCondHandle_t condHandle = nullptr;
    ret = rtModelCondHandleCreate(parentModel, 0, static_cast<rtCondHandleFlag_t>(0), &condHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_NE(condHandle, nullptr);

    uint64_t* condDevPtr = nullptr;
    ret = rtModelCondHandleGetCondPtr(condHandle, &condDevPtr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_NE(condDevPtr, nullptr);

    rtModel_t subModels[1] = {};
    rtCondTaskParams params;
    params.handle = condHandle;
    params.type = RT_COND_TASK_TYPE_WHILE;
    params.size = 1;
    params.modelRIArray = subModels;
    ret = rtStreamAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_NE(subModels[0], nullptr);

    ret = rtStreamBeginCaptureToModel(subStream, subModels[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    constexpr uint64_t capturedValue = 0U;
    ASSERT_EQ(rtsValueWrite(condDevPtr, capturedValue, 0U, subStream), RT_ERROR_NONE);

    rtModel_t subModelResult;
    ret = rtStreamEndCapture(subStream, &subModelResult);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    ASSERT_EQ(subModelResult, subModels[0]);

    uint32_t streamCount = 0U;
    ASSERT_EQ(rtModelGetStreams(subModelResult, nullptr, &streamCount), RT_ERROR_NONE);
    ASSERT_EQ(streamCount, 1U);
    rtStream_t capturedStream = nullptr;
    ASSERT_EQ(rtModelGetStreams(subModelResult, &capturedStream, &streamCount), RT_ERROR_NONE);
    ASSERT_NE(capturedStream, nullptr);

    uint32_t taskCount = 0U;
    ASSERT_EQ(rtModelGetTasks(subModelResult, nullptr, &taskCount), RT_ERROR_NONE);
    ASSERT_EQ(taskCount, 1U);
    rtTask_t modelTasks[2] = {};
    ASSERT_EQ(rtModelGetTasks(subModelResult, modelTasks, &taskCount), RT_ERROR_NONE);
    ASSERT_EQ(taskCount, 1U);
    rtTask_t streamTasks[2] = {};
    ASSERT_EQ(rtStreamGetTasks(capturedStream, streamTasks, &taskCount), RT_ERROR_NONE);
    ASSERT_EQ(taskCount, 1U);
    EXPECT_EQ(modelTasks[0], streamTasks[0]);
    EXPECT_EQ(streamTasks[1], nullptr);

    rtTaskType taskType = RT_TASK_DEFAULT;
    ASSERT_EQ(rtTaskGetType(modelTasks[0], &taskType), RT_ERROR_NONE);
    EXPECT_EQ(taskType, RT_TASK_VALUE_WRITE);
    uint32_t sequenceId = UINT32_MAX;
    ASSERT_EQ(rtTaskGetSeqId(modelTasks[0], &sequenceId), RT_ERROR_NONE);
    EXPECT_EQ(sequenceId, 0U);
    rtTaskParams taskParams = {};
    ASSERT_EQ(rtModelTaskGetParams(modelTasks[0], &taskParams), RT_ERROR_NONE);
    EXPECT_EQ(taskParams.type, RT_TASK_VALUE_WRITE);
    EXPECT_EQ(taskParams.valueWriteTaskParams.devAddr, condDevPtr);
    EXPECT_EQ(taskParams.valueWriteTaskParams.value, capturedValue);

    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* debugModel = rt_ut::UnwrapOrNull<Model>(parentModelResult);
    std::vector<TraceEvent> debugRecords;
    EXPECT_FLOAT_EQ(
        debugModel->StreamList_().front()->CollectTraceEventsForModelStm(debugRecords, debugModel->Id_(), 10.0F, 0U),
        19.5F);
    ASSERT_EQ(debugRecords.size(), 4U);
    EXPECT_EQ(debugRecords[0].name, "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(condDevPtr)));
    for (const TraceEvent& record : debugRecords) {
        EXPECT_EQ(
            record.tid,
            "model" + std::to_string(record.args.modelId) + "_stream" + std::to_string(record.args.streamId));
    }
    EXPECT_EQ(debugRecords[0].args.conditionalNodeType, "WHILE");
    EXPECT_EQ(debugRecords[0].args.conditionalNodeSize, 1U);
    EXPECT_EQ(debugRecords[0].args.subGraphIdList, std::to_string(rt_ut::UnwrapOrNull<Model>(subModels[0])->Id_()));
    EXPECT_EQ(debugRecords[0].args.parentGraphId, MAX_UINT32_NUM);
    EXPECT_EQ(debugRecords[1].args.parentGraphId, debugModel->Id_());
    EXPECT_EQ(debugRecords[2].args.parentGraphId, debugModel->Id_());
    const nlohmann::json childJson = nlohmann::json::parse(Stream::TraceEventToJson(debugRecords[1]));
    EXPECT_EQ(childJson["args"]["Parent model id"].get<uint32_t>(), debugModel->Id_());
    EXPECT_FLOAT_EQ(debugRecords[0].ts, 10.0F);
    EXPECT_FLOAT_EQ(debugRecords[0].dur, 14.5F);
    EXPECT_FLOAT_EQ(debugRecords[1].ts, 10.0F);
    EXPECT_EQ(debugRecords[1].args.modelId, rt_ut::UnwrapOrNull<Model>(subModels[0])->Id_());
    EXPECT_FLOAT_EQ(debugRecords[3].ts, 25.0F);

    rtStream_t exeStream;
    ret = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    void* memBase = (void*)0x1000;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentModelResult));
    captureMdl->isModelComplete_ = true;
    Notify* endGraphNotify = CreateStubNotifyForCondHandle(captureMdl->Context_(), RT_NOTIFY_DEFAULT);
    ASSERT_NE(endGraphNotify, nullptr);
    endGraphNotify->SetEndGraphModel(captureMdl);
    captureMdl->SetEndGraphNotify(endGraphNotify);

    ret = rtModelExecute(parentModelResult, exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    captureMdl->CaptureModelExecuteFinish(RT_ERROR_NONE);
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);

    delete rawDrv;
    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(exeStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleWhileWithAssignDefault)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t subStream;
    ret = rtStreamCreate(&subStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    rtModel_t parentModel;
    ret = rtStreamGetCaptureInfo(stream, &status, &parentModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtCondHandle_t condHandle = nullptr;
    ret = rtModelCondHandleCreate(parentModel, 1, RT_COND_HANDLE_ASSIGN_DEFAULT, &condHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint64_t* condDevPtr = nullptr;
    ret = rtModelCondHandleGetCondPtr(condHandle, &condDevPtr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t subModels[1] = {};
    rtCondTaskParams params;
    params.handle = condHandle;
    params.type = RT_COND_TASK_TYPE_WHILE;
    params.size = 1;
    params.modelRIArray = subModels;
    ret = rtStreamAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(subStream, subModels[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t subModelResult;
    ret = rtStreamEndCapture(subStream, &subModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t exeStream;
    ret = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    void* memBase = (void*)0x1000;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentModelResult));
    captureMdl->isModelComplete_ = true;
    Notify* endGraphNotify = CreateStubNotifyForCondHandle(captureMdl->Context_(), RT_NOTIFY_DEFAULT);
    ASSERT_NE(endGraphNotify, nullptr);
    endGraphNotify->SetEndGraphModel(captureMdl);
    captureMdl->SetEndGraphNotify(endGraphNotify);

    ret = rtModelExecute(parentModelResult, exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    captureMdl->CaptureModelExecuteFinish(RT_ERROR_NONE);
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);

    delete rawDrv;
    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(exeStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleIfE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t subStream1;
    ret = rtStreamCreate(&subStream1, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t subStream2;
    ret = rtStreamCreate(&subStream2, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    rtModel_t parentModel;
    ret = rtStreamGetCaptureInfo(stream, &status, &parentModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtCondHandle_t condHandle = nullptr;
    ret = rtModelCondHandleCreate(parentModel, 0, static_cast<rtCondHandleFlag_t>(0), &condHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint64_t* condDevPtr = nullptr;
    ret = rtModelCondHandleGetCondPtr(condHandle, &condDevPtr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t subModels[2] = {};
    rtCondTaskParams params;
    params.handle = condHandle;
    params.type = RT_COND_TASK_TYPE_IF;
    params.size = 2;
    params.modelRIArray = subModels;
    ret = rtStreamAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(subStream1, subModels[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtModel_t subModelResult1;
    ret = rtStreamEndCapture(subStream1, &subModelResult1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(subStream2, subModels[1], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtModel_t subModelResult2;
    ret = rtStreamEndCapture(subStream2, &subModelResult2);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t exeStream;
    ret = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    void* memBase = (void*)0x1000;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentModelResult));
    captureMdl->isModelComplete_ = true;
    Notify* endGraphNotify = CreateStubNotifyForCondHandle(captureMdl->Context_(), RT_NOTIFY_DEFAULT);
    ASSERT_NE(endGraphNotify, nullptr);
    endGraphNotify->SetEndGraphModel(captureMdl);
    captureMdl->SetEndGraphNotify(endGraphNotify);

    ret = rtModelExecute(parentModelResult, exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    captureMdl->CaptureModelExecuteFinish(RT_ERROR_NONE);
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);

    delete rawDrv;
    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(exeStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleIfSizeOneE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t subStream1;
    ret = rtStreamCreate(&subStream1, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    rtModel_t parentModel;
    ret = rtStreamGetCaptureInfo(stream, &status, &parentModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtCondHandle_t condHandle = nullptr;
    ret = rtModelCondHandleCreate(parentModel, 0, static_cast<rtCondHandleFlag_t>(0), &condHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint64_t* condDevPtr = nullptr;
    ret = rtModelCondHandleGetCondPtr(condHandle, &condDevPtr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t subModels[1] = {};
    rtCondTaskParams params;
    params.handle = condHandle;
    params.type = RT_COND_TASK_TYPE_IF;
    params.size = 1;
    params.modelRIArray = subModels;
    ret = rtStreamAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(subStream1, subModels[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtModel_t subModelResult1;
    ret = rtStreamEndCapture(subStream1, &subModelResult1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* const debugModel = rt_ut::UnwrapOrNull<Model>(parentModelResult);
    std::vector<TraceEvent> debugRecords;
    (void)debugModel->StreamList_().front()->CollectTraceEventsForModelStm(debugRecords, debugModel->Id_(), 0.0, 0U);
    ASSERT_EQ(debugRecords.size(), 3U);
    const std::string expectedSubGraph = std::to_string(rt_ut::UnwrapOrNull<Model>(subModels[0])->Id_());
    EXPECT_EQ(debugRecords[0].args.subGraphIdList, expectedSubGraph);
    EXPECT_EQ(debugRecords[1].args.parentGraphId, debugModel->Id_());
    const nlohmann::json conditionJson = nlohmann::json::parse(Stream::TraceEventToJson(debugRecords[0]));
    EXPECT_EQ(conditionJson["args"].value("Sub model id", std::string{}), expectedSubGraph);
    EXPECT_EQ(conditionJson["args"].value("Conditional node size", 0U), 1U);

    rtStream_t exeStream;
    ret = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    void* memBase = (void*)0x1000;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentModelResult));
    captureMdl->isModelComplete_ = true;
    Notify* endGraphNotify = CreateStubNotifyForCondHandle(captureMdl->Context_(), RT_NOTIFY_DEFAULT);
    ASSERT_NE(endGraphNotify, nullptr);
    endGraphNotify->SetEndGraphModel(captureMdl);
    captureMdl->SetEndGraphNotify(endGraphNotify);

    ret = rtModelExecute(parentModelResult, exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    captureMdl->CaptureModelExecuteFinish(RT_ERROR_NONE);
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);

    delete rawDrv;
    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(exeStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleSwitchE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    const uint32_t switchSize = 3;
    rtStream_t subStreams[switchSize];
    for (uint32_t i = 0; i < switchSize; i++) {
        ret = rtStreamCreate(&subStreams[i], 0);
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    rtModel_t parentModel;
    ret = rtStreamGetCaptureInfo(stream, &status, &parentModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtCondHandle_t condHandle = nullptr;
    ret = rtModelCondHandleCreate(parentModel, 0, static_cast<rtCondHandleFlag_t>(0), &condHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint64_t* condDevPtr = nullptr;
    ret = rtModelCondHandleGetCondPtr(condHandle, &condDevPtr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t subModels[switchSize] = {};
    rtCondTaskParams params;
    params.handle = condHandle;
    params.type = RT_COND_TASK_TYPE_SWITCH;
    params.size = switchSize;
    params.modelRIArray = subModels;
    ret = rtStreamAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    for (uint32_t i = 0; i < switchSize; i++) {
        ret = rtStreamBeginCaptureToModel(subStreams[i], subModels[i], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
        EXPECT_EQ(ret, RT_ERROR_NONE);
        rtModel_t subModelResult;
        ret = rtStreamEndCapture(subStreams[i], &subModelResult);
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }

    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* debugModel = rt_ut::UnwrapOrNull<Model>(parentModelResult);
    std::vector<TraceEvent> debugRecords;
    EXPECT_FLOAT_EQ(
        debugModel->StreamList_().front()->CollectTraceEventsForModelStm(debugRecords, debugModel->Id_(), 10.0F, 0U),
        9.5F);
    ASSERT_EQ(debugRecords.size(), switchSize + 2U);
    EXPECT_EQ(debugRecords[0].name, "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(condDevPtr)));
    for (const TraceEvent& record : debugRecords) {
        EXPECT_EQ(
            record.tid,
            "model" + std::to_string(record.args.modelId) + "_stream" + std::to_string(record.args.streamId));
    }
    EXPECT_EQ(debugRecords[0].args.conditionalNodeType, "SWITCH");
    EXPECT_EQ(debugRecords[0].args.conditionalNodeSize, switchSize);
    std::string expectedSubGraphs;
    for (uint32_t i = 0U; i < switchSize; ++i) {
        if (i != 0U) {
            expectedSubGraphs += " ";
        }
        expectedSubGraphs += std::to_string(rt_ut::UnwrapOrNull<Model>(subModels[i])->Id_());
    }
    EXPECT_EQ(debugRecords[0].args.subGraphIdList, expectedSubGraphs);
    const nlohmann::json conditionJson = nlohmann::json::parse(Stream::TraceEventToJson(debugRecords[0]));
    EXPECT_EQ(conditionJson["args"].value("Sub model id", std::string{}), expectedSubGraphs);
    EXPECT_EQ(conditionJson["args"].value("Conditional node types", std::string{}), "SWITCH");
    EXPECT_EQ(conditionJson["args"].count("Parent model id"), 0U);
    EXPECT_FLOAT_EQ(debugRecords[0].dur, 4.5F);
    for (uint32_t i = 0U; i < switchSize; ++i) {
        EXPECT_EQ(debugRecords[i + 1U].args.modelId, rt_ut::UnwrapOrNull<Model>(subModels[i])->Id_());
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].ts, 10.0F);
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].dur, 4.5F);
        EXPECT_EQ(debugRecords[i + 1U].args.parentGraphId, debugModel->Id_());
    }
    EXPECT_FLOAT_EQ(debugRecords.back().ts, 15.0F);

    rtStream_t exeStream;
    ret = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    void* memBase = (void*)0x1000;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentModelResult));
    captureMdl->isModelComplete_ = true;
    Notify* endGraphNotify = CreateStubNotifyForCondHandle(captureMdl->Context_(), RT_NOTIFY_DEFAULT);
    ASSERT_NE(endGraphNotify, nullptr);
    endGraphNotify->SetEndGraphModel(captureMdl);
    captureMdl->SetEndGraphNotify(endGraphNotify);

    ret = rtModelExecute(parentModelResult, exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    captureMdl->CaptureModelExecuteFinish(RT_ERROR_NONE);
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);

    delete rawDrv;
    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(exeStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    for (uint32_t i = 0; i < switchSize; i++) {
        ret = rtStreamDestroy(subStreams[i]);
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleIfNestedIfE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t parentStream;
    ret = rtStreamCreate(&parentStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t ifTrueSubStream;
    ret = rtStreamCreate(&ifTrueSubStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t ifFalseSubStream;
    ret = rtStreamCreate(&ifFalseSubStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t innerIfSubStream;
    ret = rtStreamCreate(&innerIfSubStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(parentStream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    rtModel_t parentModel;
    ret = rtStreamGetCaptureInfo(parentStream, &status, &parentModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtCondHandle_t outerCondHandle = nullptr;
    ret = rtModelCondHandleCreate(parentModel, 0, static_cast<rtCondHandleFlag_t>(0), &outerCondHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint64_t* outerCondDevPtr = nullptr;
    ret = rtModelCondHandleGetCondPtr(outerCondHandle, &outerCondDevPtr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t outerSubModels[2] = {};
    rtCondTaskParams outerParams;
    outerParams.handle = outerCondHandle;
    outerParams.type = RT_COND_TASK_TYPE_IF;
    outerParams.size = 2;
    outerParams.modelRIArray = outerSubModels;
    ret = rtStreamAddCondTask(outerParams, parentStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(ifTrueSubStream, outerSubModels[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStreamCaptureStatus innerStatus;
    rtModel_t ifTrueModel;
    ret = rtStreamGetCaptureInfo(ifTrueSubStream, &innerStatus, &ifTrueModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtCondHandle_t innerCondHandle = nullptr;
    ret = rtModelCondHandleCreate(ifTrueModel, 0, static_cast<rtCondHandleFlag_t>(0), &innerCondHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint64_t* innerCondDevPtr = nullptr;
    ret = rtModelCondHandleGetCondPtr(innerCondHandle, &innerCondDevPtr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t innerSubModels[1] = {};
    rtCondTaskParams innerParams;
    innerParams.handle = innerCondHandle;
    innerParams.type = RT_COND_TASK_TYPE_IF;
    innerParams.size = 1;
    innerParams.modelRIArray = innerSubModels;
    ret = rtStreamAddCondTask(innerParams, ifTrueSubStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(innerIfSubStream, innerSubModels[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtModel_t innerSubModelResult;
    ret = rtStreamEndCapture(innerIfSubStream, &innerSubModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t ifTrueModelResult;
    ret = rtStreamEndCapture(ifTrueSubStream, &ifTrueModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(ifFalseSubStream, outerSubModels[1], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtModel_t ifFalseModelResult;
    ret = rtStreamEndCapture(ifFalseSubStream, &ifFalseModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(parentStream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t exeStream;
    ret = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    void* memBase = (void*)0x1000;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentModelResult));
    captureMdl->isModelComplete_ = true;

    Stream* origCaptureStream = rt_ut::UnwrapOrNull<Stream>(parentStream);
    Notify* endGraphNotify = CreateStubNotifyForCondHandle(captureMdl->Context_(), RT_NOTIFY_DEFAULT);
    ASSERT_NE(endGraphNotify, nullptr);
    endGraphNotify->SetEndGraphModel(captureMdl);
    captureMdl->SetEndGraphNotify(endGraphNotify);

    ret = rtModelExecute(parentModelResult, exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    captureMdl->CaptureModelExecuteFinish(RT_ERROR_NONE);
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);

    delete rawDrv;
    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(exeStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(parentStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(ifTrueSubStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(ifFalseSubStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(innerIfSubStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleDebugJsonNestedIf)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxCreate(&ctx, 0, 0), RT_ERROR_NONE);
    rtStream_t streams[4] = {};
    for (uint32_t i = 0U; i < 4U; ++i) {
        ASSERT_EQ(rtStreamCreate(&streams[i], 0), RT_ERROR_NONE);
    }

    ASSERT_EQ(rtStreamBeginCapture(streams[0], RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    rtStreamCaptureStatus status;
    rtModel_t parent = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(streams[0], &status, &parent), RT_ERROR_NONE);
    rtCondHandle_t outerHandle = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(parent, 0U, static_cast<rtCondHandleFlag_t>(0), &outerHandle), RT_ERROR_NONE);
    uint64_t* condition = nullptr;
    ASSERT_EQ(rtModelCondHandleGetCondPtr(outerHandle, &condition), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWrite(condition, 1U, 0U, streams[0]), RT_ERROR_NONE);
    rtModel_t branches[2] = {};
    rtCondTaskParams outerParams = {outerHandle, RT_COND_TASK_TYPE_IF, 2U, branches};
    ASSERT_EQ(rtStreamAddCondTask(outerParams, streams[0], 0U), RT_ERROR_NONE);

    ASSERT_EQ(rtStreamBeginCaptureToModel(streams[1], branches[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWrite(condition, 1U, 0U, streams[1]), RT_ERROR_NONE);
    rtCondHandle_t innerHandle = nullptr;
    ASSERT_EQ(
        rtModelCondHandleCreate(branches[0], 0U, static_cast<rtCondHandleFlag_t>(0), &innerHandle), RT_ERROR_NONE);
    rtModel_t innerBranch[1] = {};
    rtCondTaskParams innerParams = {innerHandle, RT_COND_TASK_TYPE_IF, 1U, innerBranch};
    ASSERT_EQ(rtStreamAddCondTask(innerParams, streams[1], 0U), RT_ERROR_NONE);
    ASSERT_EQ(
        rtStreamBeginCaptureToModel(streams[3], innerBranch[0], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWrite(condition, 1U, 0U, streams[3]), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWrite(condition, 0U, 0U, streams[3]), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(streams[3], nullptr), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(streams[1], nullptr), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCaptureToModel(streams[2], branches[1], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(streams[2], nullptr), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWrite(condition, 0U, 0U, streams[0]), RT_ERROR_NONE);
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    ASSERT_EQ(rtStreamEndCapture(streams[0], &parent), RT_ERROR_NONE);

    Model* parentModel = rt_ut::UnwrapOrNull<Model>(parent);
    Model* trueModel = rt_ut::UnwrapOrNull<Model>(branches[0]);
    Model* falseModel = rt_ut::UnwrapOrNull<Model>(branches[1]);
    Model* nestedModel = rt_ut::UnwrapOrNull<Model>(innerBranch[0]);
    ASSERT_EQ(parentModel->StreamList_().size(), 1U);
    std::vector<TraceEvent> records;
    const float duration =
        parentModel->StreamList_().front()->CollectTraceEventsForModelStm(records, parentModel->Id_(), 100.0F, 0U);
    ASSERT_EQ(records.size(), 11U);
    EXPECT_FLOAT_EQ(duration, 64.5F);
    const float expectedTs[] = {100.0F, 110.0F, 110.0F, 120.0F, 120.0F, 130.0F, 140.0F, 145.0F, 110.0F, 150.0F, 160.0F};
    const float expectedDur[] = {9.5F, 39.5F, 9.5F, 24.5F, 9.5F, 9.5F, 4.5F, 4.5F, 4.5F, 9.5F, 4.5F};
    const uint32_t expectedModels[] = {parentModel->Id_(), parentModel->Id_(), trueModel->Id_(),   trueModel->Id_(),
                                       nestedModel->Id_(), nestedModel->Id_(), nestedModel->Id_(), trueModel->Id_(),
                                       falseModel->Id_(),  parentModel->Id_(), parentModel->Id_()};
    const uint32_t expectedParents[] = {MAX_UINT32_NUM,     MAX_UINT32_NUM,   parentModel->Id_(), parentModel->Id_(),
                                        trueModel->Id_(),   trueModel->Id_(), trueModel->Id_(),   parentModel->Id_(),
                                        parentModel->Id_(), MAX_UINT32_NUM,   MAX_UINT32_NUM};
    for (size_t i = 0U; i < records.size(); ++i) {
        EXPECT_EQ(records[i].args.parentGraphId, expectedParents[i]);
        EXPECT_FLOAT_EQ(records[i].ts, expectedTs[i]);
        EXPECT_FLOAT_EQ(records[i].dur, expectedDur[i]);
        EXPECT_EQ(records[i].args.modelId, expectedModels[i]);
    }
    EXPECT_EQ(records[1].name, "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(condition)));
    EXPECT_EQ(
        records[3].name,
        "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(rt_ut::UnwrapOrNull<CondHandle>(innerHandle)->GetDevAddr())));
    for (const TraceEvent& record : records) {
        EXPECT_EQ(
            record.tid,
            "model" + std::to_string(record.args.modelId) + "_stream" + std::to_string(record.args.streamId));
    }
    EXPECT_EQ(records[1].args.conditionalNodeType, "IF");
    EXPECT_EQ(records[1].args.conditionalNodeSize, 2U);
    EXPECT_EQ(records[3].args.conditionalNodeType, "IF");
    EXPECT_EQ(records[3].args.conditionalNodeSize, 1U);
    const std::string outerSubGraphs = std::to_string(trueModel->Id_()) + " " + std::to_string(falseModel->Id_());
    EXPECT_EQ(records[1].args.subGraphIdList, outerSubGraphs);
    EXPECT_EQ(records[3].args.subGraphIdList, std::to_string(nestedModel->Id_()));
    EXPECT_TRUE(records[0].args.subGraphIdList.empty());
    EXPECT_TRUE(records[2].args.subGraphIdList.empty());
    EXPECT_EQ(records[0].args.taskType, "MEM_WRITE_VALUE");
    EXPECT_EQ(records[6].args.taskType, "NOTIFY_RECORD");

    const char* path = "/tmp/rt_cond_debug_nested_910b.json";
    const std::string nestedDotBegin =
        "model dot print begin, device_id=0, model_id=" + std::to_string(nestedModel->Id_()) + ".";
    const ScopeGuard clearLogs([]() { ClearLastDlogRecordLine(); });
    {
        const ut::ScopedLogLevel eventLogs(static_cast<int>(RT_EVENT_LOG_MASK), DLOG_INFO);
        ClearLastDlogRecordLine();
        ASSERT_EQ(parentModel->ModelDebugJsonPrint(path, 0U), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains("model json print begin"));
        EXPECT_TRUE(DlogRecordContains("model json print end"));
        EXPECT_FALSE(DlogRecordContains("model dot print begin"));
        EXPECT_FALSE(DlogRecordContains("task_type=CONDITIONAL_NODE"));

        ClearLastDlogRecordLine();
        ASSERT_EQ(parentModel->ModelDebugDotPrint(), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains("model dot print begin"));
        EXPECT_TRUE(DlogRecordContains("task_type=CONDITIONAL_NODE"));
        EXPECT_TRUE(DlogRecordContains(nestedDotBegin));
    }
    {
        const ut::ScopedLogLevel debugLogs(static_cast<int>(RUNTIME), DLOG_DEBUG);
        ClearLastDlogRecordLine();
        ASSERT_EQ(parentModel->ModelDebugJsonPrint(path, 0U), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(nestedDotBegin));
        EXPECT_TRUE(DlogRecordContains("task_type=CONDITIONAL_NODE"));
        EXPECT_FALSE(DlogRecordContains("model json print begin"));
        EXPECT_FALSE(DlogRecordContains("model json print end"));
    }
    std::ifstream inputFile(path);
    nlohmann::json output;
    inputFile >> output;
    inputFile.close();
    (void)std::remove(path);
    ASSERT_TRUE(output.is_array());
    std::vector<nlohmann::json> sortRecords;
    std::vector<nlohmann::json> taskRecords;
    for (const auto& record : output) {
        if (record["ph"] == "M") {
            sortRecords.push_back(record);
        } else {
            taskRecords.push_back(record);
        }
    }
    ASSERT_EQ(sortRecords.size(), 4U);
    const size_t streamRecordIndices[] = {0U, 2U, 4U, 8U};
    for (size_t i = 0U; i < sortRecords.size(); ++i) {
        EXPECT_EQ(sortRecords[i]["name"].get<std::string>(), "thread_sort_index");
        EXPECT_EQ(sortRecords[i]["pid"].get<std::string>(), records[streamRecordIndices[i]].pid);
        EXPECT_EQ(sortRecords[i]["tid"].get<std::string>(), records[streamRecordIndices[i]].tid);
        EXPECT_EQ(sortRecords[i]["args"]["sort_index"].get<uint32_t>(), i);
    }
    ASSERT_EQ(taskRecords.size(), records.size());
    for (size_t i = 0U; i < records.size(); ++i) {
        EXPECT_FLOAT_EQ(taskRecords[i]["ts"].get<float>(), expectedTs[i] - 100.0F);
        EXPECT_FLOAT_EQ(taskRecords[i]["dur"].get<float>(), expectedDur[i]);
        EXPECT_EQ(taskRecords[i]["args"]["Model Id"].get<uint32_t>(), expectedModels[i]);
        EXPECT_EQ(taskRecords[i]["args"]["Stream Id"].get<int32_t>(), records[i].args.streamId);
        EXPECT_EQ(taskRecords[i]["args"]["Task Id"].get<uint16_t>(), records[i].args.taskId);
        EXPECT_EQ(taskRecords[i]["args"]["Task Type"].get<std::string>(), records[i].args.taskType);
        if (expectedParents[i] == MAX_UINT32_NUM) {
            EXPECT_EQ(taskRecords[i]["args"].count("Parent model id"), 0U);
        } else {
            EXPECT_TRUE(taskRecords[i]["args"]["Parent model id"].is_number_integer());
            EXPECT_EQ(taskRecords[i]["args"]["Parent model id"].get<uint32_t>(), expectedParents[i]);
        }
    }
    EXPECT_EQ(taskRecords[1]["args"].value("Conditional node types", std::string{}), "IF");
    EXPECT_EQ(taskRecords[1]["args"].value("Conditional node size", 0U), 2U);
    EXPECT_EQ(taskRecords[3]["args"].value("Conditional node size", 0U), 1U);
    EXPECT_EQ(taskRecords[0]["args"].count("Conditional node types"), 0U);
    EXPECT_EQ(taskRecords[0]["args"].count("Conditional node size"), 0U);
    EXPECT_EQ(taskRecords[0]["args"].count("Sub model id"), 0U);
    EXPECT_EQ(taskRecords[2]["args"].count("Sub model id"), 0U);
    EXPECT_EQ(taskRecords[1]["args"].value("Sub model id", std::string{}), outerSubGraphs);
    EXPECT_EQ(taskRecords[3]["args"].value("Sub model id", std::string{}), std::to_string(nestedModel->Id_()));
    EXPECT_EQ(taskRecords[1]["args"].count("conditionalNodeTypes"), 0U);
    EXPECT_EQ(taskRecords[1]["args"].count("conditionalNodeSize"), 0U);

    // A model id of zero is valid and must not be treated as a missing parent.
    TraceEvent zeroParent = records[2];
    zeroParent.args.parentGraphId = 0U;
    const nlohmann::json zeroParentJson = nlohmann::json::parse(Stream::TraceEventToJson(zeroParent));
    EXPECT_EQ(zeroParentJson["args"]["Parent model id"].get<uint32_t>(), 0U);

    // Exporting a submodel directly still reports its actual immediate parent.
    ASSERT_EQ(trueModel->ModelDebugJsonPrint(path, 0U), RT_ERROR_NONE);
    inputFile.open(path);
    nlohmann::json childOutput;
    inputFile >> childOutput;
    inputFile.close();
    (void)std::remove(path);
    uint32_t childTaskCount = 0U;
    for (const auto& childRecord : childOutput) {
        if (childRecord["ph"] != "X") {
            continue;
        }
        const uint32_t expectedParent =
            childRecord["args"]["Model Id"].get<uint32_t>() == trueModel->Id_() ? parentModel->Id_() : trueModel->Id_();
        EXPECT_EQ(childRecord["args"]["Parent model id"].get<uint32_t>(), expectedParent);
        ++childTaskCount;
    }
    EXPECT_EQ(childTaskCount, 6U);

    const double largeStartTs = 100000001.5;
    std::vector<TraceEvent> largeRecords;
    EXPECT_DOUBLE_EQ(
        parentModel->StreamList_().front()->CollectTraceEventsForModelStm(
            largeRecords, parentModel->Id_(), largeStartTs, 0U),
        64.5);
    ASSERT_EQ(largeRecords.size(), records.size());
    for (size_t i = 0U; i < largeRecords.size(); ++i) {
        const double expected = largeStartTs + static_cast<double>(expectedTs[i]) - 100.0;
        EXPECT_DOUBLE_EQ(largeRecords[i].ts, expected);
        const nlohmann::json serialized = nlohmann::json::parse(Stream::TraceEventToJson(largeRecords[i]));
        EXPECT_DOUBLE_EQ(serialized["ts"].get<double>(), expected);
    }
    TraceEvent largeDuration = largeRecords[0];
    largeDuration.dur = largeStartTs;
    const nlohmann::json serializedDuration = nlohmann::json::parse(Stream::TraceEventToJson(largeDuration));
    EXPECT_DOUBLE_EQ(serializedDuration["dur"].get<double>(), largeStartTs);

    EXPECT_EQ(rtModelDestroy(parent), RT_ERROR_NONE);
    for (uint32_t i = 0U; i < 4U; ++i) {
        EXPECT_EQ(rtStreamDestroy(streams[i]), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtCtxDestroy(ctx), RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleDebugDeepSubModels)
{
    constexpr size_t depth = 256U;
    char path[] = "/tmp/rt_cond_debug_deep_910b_XXXXXX";
    const int fd = mkstemp(path);
    ASSERT_GE(fd, 0);
    const ScopeGuard removeJson([&path]() { (void)std::remove(path); });
    ASSERT_EQ(close(fd), 0);
    rtContext_t ctx = nullptr;
    std::vector<rtStream_t> streams(depth + 1U, nullptr);
    ASSERT_EQ(rtCtxCreate(&ctx, 0, 0), RT_ERROR_NONE);
    ScopeGuard cleanup([&]() {
        // Balance active capture modes before the context destroys its streams.
        for (auto it = streams.rbegin(); it != streams.rend(); ++it) {
            Stream* const stream = rt_ut::UnwrapOrNull<Stream>(*it);
            if (stream != nullptr && stream->GetCaptureStatus() != RT_STREAM_CAPTURE_STATUS_NONE) {
                StreamCapture::Terminate(stream);
                rtModel_t model = nullptr;
                (void)rtStreamEndCapture(*it, &model);
                EXPECT_EQ(stream->GetCaptureStatus(), RT_STREAM_CAPTURE_STATUS_NONE);
            }
        }
        EXPECT_EQ(rtCtxDestroy(ctx), RT_ERROR_NONE);
    });
    ASSERT_EQ(rtStreamCreate(&streams[0], 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(streams[0], RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    rtStreamCaptureStatus status;
    rtModel_t parent = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(streams[0], &status, &parent), RT_ERROR_NONE);
    rtModel_t model = parent;
    uint64_t* condition = nullptr;
    for (size_t i = 0U; i < depth; ++i) {
        rtCondHandle_t handle = nullptr;
        ASSERT_EQ(rtModelCondHandleCreate(model, 0U, static_cast<rtCondHandleFlag_t>(0), &handle), RT_ERROR_NONE);
        ASSERT_EQ(rtModelCondHandleGetCondPtr(handle, &condition), RT_ERROR_NONE);
        rtCondTaskParams params = {handle, RT_COND_TASK_TYPE_IF, 1U, &model};
        ASSERT_EQ(rtStreamAddCondTask(params, streams[i], 0U), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamCreate(&streams[i + 1U], 0), RT_ERROR_NONE);
        ASSERT_EQ(
            rtStreamBeginCaptureToModel(streams[i + 1U], model, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtsValueWrite(condition, 0U, 0U, streams.back()), RT_ERROR_NONE);
    for (size_t i = depth; i != 0U; --i) {
        ASSERT_EQ(rtStreamEndCapture(streams[i], nullptr), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtStreamEndCapture(streams[0], &parent), RT_ERROR_NONE);

    struct DebugPrintArgs {
        Model* model;
        const char* path;
        rtError_t jsonResult;
        rtError_t dotResult;
    };
    DebugPrintArgs print = {rt_ut::UnwrapOrNull<Model>(parent), path, RT_ERROR_NONE, RT_ERROR_NONE};
    // Limit the stack of the worker that exports the graph. Capture and teardown use the test thread.
    pthread_attr_t attr;
    pthread_t worker;
    ASSERT_EQ(pthread_attr_init(&attr), 0);
    const size_t workerStackSize = std::max<size_t>(64U * 1024U, PTHREAD_STACK_MIN);
    const int stackResult = pthread_attr_setstacksize(&attr, workerStackSize);
    const int createResult = stackResult == 0 ?
                                 pthread_create(
                                     &worker, &attr,
                                     +[](void* data) -> void* {
                                         auto* args = static_cast<DebugPrintArgs*>(data);
                                         args->jsonResult = args->model->ModelDebugJsonPrint(args->path, 0U);
                                         args->dotResult = args->model->ModelDebugDotPrint();
                                         return nullptr;
                                     },
                                     &print) :
                                 stackResult;
    EXPECT_EQ(pthread_attr_destroy(&attr), 0);
    ASSERT_EQ(createResult, 0);
    ASSERT_EQ(pthread_join(worker, nullptr), 0);
    ASSERT_EQ(print.jsonResult, RT_ERROR_NONE);
    EXPECT_EQ(print.dotResult, RT_ERROR_NONE);

    std::ifstream inputFile(print.path);
    ASSERT_TRUE(inputFile.is_open());
    nlohmann::json output;
    inputFile >> output;
    inputFile.close();
    size_t tracks = 0U;
    size_t conditions = 0U;
    bool hasLeafTask = false;
    const uint32_t leafModelId = rt_ut::UnwrapOrNull<Model>(model)->Id_();
    for (const auto& record : output) {
        if (record["ph"] == "M") {
            ++tracks;
        } else if (record["args"]["Task Type"] == "CONDITIONAL_NODE") {
            ++conditions;
        } else if (record["args"]["Model Id"] == leafModelId) {
            hasLeafTask = true;
        }
    }
    EXPECT_EQ(tracks, depth + 1U);
    EXPECT_EQ(conditions, depth);
    EXPECT_TRUE(hasLeafTask);

    cleanup.ReleaseGuard();
    EXPECT_EQ(rtModelDestroy(parent), RT_ERROR_NONE);
    for (rtStream_t stream : streams) {
        EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtCtxDestroy(ctx), RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleDebugJsonMultipleStreamsUsesMaxSpan)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxCreate(&ctx, 0, 0), RT_ERROR_NONE);
    rtStream_t streams[3] = {};
    for (uint32_t i = 0U; i < 3U; ++i) {
        ASSERT_EQ(rtStreamCreate(&streams[i], 0), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtStreamBeginCapture(streams[0], RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    rtStreamCaptureStatus status;
    rtModel_t parent = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(streams[0], &status, &parent), RT_ERROR_NONE);
    rtCondHandle_t handle = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(parent, 0U, static_cast<rtCondHandleFlag_t>(0), &handle), RT_ERROR_NONE);
    uint64_t* condition = nullptr;
    ASSERT_EQ(rtModelCondHandleGetCondPtr(handle, &condition), RT_ERROR_NONE);
    rtModel_t branches[2] = {};
    rtCondTaskParams params = {handle, RT_COND_TASK_TYPE_IF, 2U, branches};
    ASSERT_EQ(rtStreamAddCondTask(params, streams[0], 0U), RT_ERROR_NONE);
    for (uint32_t i = 0U; i < 2U; ++i) {
        ASSERT_EQ(
            rtStreamBeginCaptureToModel(streams[i + 1U], branches[i], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL),
            RT_ERROR_NONE);
        for (uint32_t j = 0U; j < 1U + i * 2U; ++j) {
            ASSERT_EQ(rtsValueWrite(condition, 0U, 0U, streams[i + 1U]), RT_ERROR_NONE);
        }
        ASSERT_EQ(rtStreamEndCapture(streams[i + 1U], nullptr), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtsValueWrite(condition, 0U, 0U, streams[0]), RT_ERROR_NONE);
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    ASSERT_EQ(rtStreamEndCapture(streams[0], &parent), RT_ERROR_NONE);

    Model* firstModel = rt_ut::UnwrapOrNull<Model>(branches[0]);
    Model* secondModel = rt_ut::UnwrapOrNull<Model>(branches[1]);
    ASSERT_EQ(firstModel->StreamList_().size(), 1U);
    ASSERT_EQ(secondModel->StreamList_().size(), 1U);
    Stream* firstStream = firstModel->StreamList_().front();
    Stream* secondStream = secondModel->StreamList_().front();
    // Build a multi-stream child fixture from real captured streams. Child capture
    // currently prohibits adding streams through the public APIs.
    secondModel->ModelRemoveStream(secondStream);
    firstModel->ModelPushFrontStream(secondStream);
    secondStream->SetModel(firstModel);

    Model* parentModel = rt_ut::UnwrapOrNull<Model>(parent);
    std::vector<TraceEvent> records;
    const double duration =
        parentModel->StreamList_().front()->CollectTraceEventsForModelStm(records, parentModel->Id_(), 10.0, 0U);
    // Restore ownership before assertions that may abort the test or destroy models.
    firstModel->ModelRemoveStream(secondStream);
    secondModel->ModelPushFrontStream(secondStream);
    secondStream->SetModel(secondModel);

    ASSERT_EQ(records.size(), 9U);
    EXPECT_DOUBLE_EQ(duration, 49.5);
    EXPECT_EQ(records[0].args.conditionalNodeType, "IF");
    EXPECT_EQ(records[0].args.conditionalNodeSize, 2U);
    // The two streams span 34.5 and 14.5; the condition takes MAX, not their sum.
    EXPECT_DOUBLE_EQ(records[0].ts, 10.0);
    EXPECT_DOUBLE_EQ(records[0].dur, 34.5);
    const double expectedTs[] = {10.0, 10.0, 20.0, 30.0, 40.0, 10.0, 20.0, 45.0, 55.0};
    const double expectedDur[] = {34.5, 9.5, 9.5, 9.5, 4.5, 9.5, 4.5, 9.5, 4.5};
    for (size_t i = 0U; i < records.size(); ++i) {
        EXPECT_DOUBLE_EQ(records[i].ts, expectedTs[i]);
        EXPECT_DOUBLE_EQ(records[i].dur, expectedDur[i]);
        EXPECT_EQ(records[i].args.modelId, (i >= 1U && i <= 6U) ? firstModel->Id_() : parentModel->Id_());
    }
    EXPECT_EQ(records[1].args.streamId, secondStream->Id_());
    EXPECT_EQ(records[5].args.streamId, firstStream->Id_());

    // A parent stream and its child tracks form one group before the next parent stream.
    secondModel->ModelRemoveStream(secondStream);
    parentModel->streams_.push_back(secondStream);
    secondStream->SetModel(parentModel);
    const char* path = "/tmp/rt_cond_debug_parent_tracks_910b.json";
    const rtError_t printRet = parentModel->ModelDebugJsonPrint(path, 0U);
    parentModel->ModelRemoveStream(secondStream);
    secondModel->ModelPushFrontStream(secondStream);
    secondStream->SetModel(secondModel);
    ASSERT_EQ(printRet, RT_ERROR_NONE);

    std::ifstream inputFile(path);
    nlohmann::json output;
    inputFile >> output;
    inputFile.close();
    (void)std::remove(path);
    std::vector<nlohmann::json> sortRecords;
    std::vector<nlohmann::json> taskRecords;
    for (const auto& record : output) {
        if (record["ph"] == "M") {
            sortRecords.push_back(record);
        } else {
            taskRecords.push_back(record);
        }
    }
    ASSERT_EQ(sortRecords.size(), 3U);
    ASSERT_EQ(taskRecords.size(), 9U);
    const int32_t sortedStreamIds[] = {
        parentModel->StreamList_().front()->Id_(), firstStream->Id_(), secondStream->Id_()};
    const uint32_t sortedModelIds[] = {parentModel->Id_(), firstModel->Id_(), parentModel->Id_()};
    for (size_t i = 0U; i < sortRecords.size(); ++i) {
        EXPECT_EQ(sortRecords[i]["name"].get<std::string>(), "thread_sort_index");
        EXPECT_EQ(
            sortRecords[i]["tid"].get<std::string>(),
            "model" + std::to_string(sortedModelIds[i]) + "_stream" + std::to_string(sortedStreamIds[i]));
        EXPECT_EQ(sortRecords[i]["pid"].get<std::string>(), taskRecords[0]["pid"].get<std::string>());
        EXPECT_EQ(sortRecords[i]["args"]["sort_index"].get<uint32_t>(), i);
    }
    // DFS still emits child tasks before the second parent stream's tasks.
    EXPECT_EQ(taskRecords[1]["args"]["Stream Id"].get<int32_t>(), firstStream->Id_());
    EXPECT_EQ(taskRecords[5]["args"]["Stream Id"].get<int32_t>(), secondStream->Id_());

    EXPECT_EQ(rtModelDestroy(parent), RT_ERROR_NONE);
    for (uint32_t i = 0U; i < 3U; ++i) {
        EXPECT_EQ(rtStreamDestroy(streams[i]), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtCtxDestroy(ctx), RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, CondHandleDebugJsonGroupsEachParentStream)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxCreate(&ctx, 0, 0), RT_ERROR_NONE);
    rtStream_t streams[3] = {};
    for (uint32_t i = 0U; i < 3U; ++i) {
        ASSERT_EQ(rtStreamCreate(&streams[i], 0), RT_ERROR_NONE);
    }
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtModel_t parents[2] = {};
    std::vector<rtModel_t> branches[2];
    for (uint32_t parent = 0U; parent < 2U; ++parent) {
        ASSERT_EQ(rtStreamBeginCapture(streams[parent], RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
        rtStreamCaptureStatus status;
        ASSERT_EQ(rtStreamGetCaptureInfo(streams[parent], &status, &parents[parent]), RT_ERROR_NONE);
        for (uint32_t conditionIndex = 0U; conditionIndex < 2U; ++conditionIndex) {
            rtCondHandle_t handle = nullptr;
            ASSERT_EQ(
                rtModelCondHandleCreate(parents[parent], 0U, static_cast<rtCondHandleFlag_t>(0), &handle),
                RT_ERROR_NONE);
            uint64_t* condition = nullptr;
            ASSERT_EQ(rtModelCondHandleGetCondPtr(handle, &condition), RT_ERROR_NONE);
            rtModel_t subModels[2] = {};
            const uint32_t branchCount = conditionIndex == 0U ? 2U : 1U;
            rtCondTaskParams params = {handle, RT_COND_TASK_TYPE_IF, branchCount, subModels};
            ASSERT_EQ(rtStreamAddCondTask(params, streams[parent], 0U), RT_ERROR_NONE);
            for (uint32_t branch = 0U; branch < branchCount; ++branch) {
                ASSERT_EQ(
                    rtStreamBeginCaptureToModel(streams[2], subModels[branch], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL),
                    RT_ERROR_NONE);
                ASSERT_EQ(rtsValueWrite(condition, 0U, 0U, streams[2]), RT_ERROR_NONE);
                ASSERT_EQ(rtStreamEndCapture(streams[2], nullptr), RT_ERROR_NONE);
                branches[parent].push_back(subModels[branch]);
            }
            ASSERT_EQ(rtsValueWrite(condition, 0U, 0U, streams[parent]), RT_ERROR_NONE);
        }
        ASSERT_EQ(rtStreamEndCapture(streams[parent], &parents[parent]), RT_ERROR_NONE);
    }

    CaptureModel* firstModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parents[0]));
    CaptureModel* secondModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parents[1]));
    Stream* firstParentStream = firstModel->StreamList_().front();
    Stream* secondParentStream = secondModel->StreamList_().front();
    ASSERT_GT(secondParentStream->Id_(), firstParentStream->Id_());
    ASSERT_EQ(firstModel->GetCondHandleTaskMap().size(), 2U);
    ASSERT_EQ(secondModel->GetCondHandleTaskMap().size(), 2U);
    std::vector<TraceEvent> expectedRecords;
    (void)secondParentStream->CollectTraceEventsForModelStm(expectedRecords, firstModel->Id_(), 0.0, 0U);
    (void)firstParentStream->CollectTraceEventsForModelStm(expectedRecords, firstModel->Id_(), 0.0, 0U);

    // Combine captured parent streams in reverse stream-id order. Each parent has
    // two condition tasks, so grouping must use the stream list and then task order.
    secondModel->ModelRemoveStream(secondParentStream);
    firstModel->ModelPushFrontStream(secondParentStream);
    secondParentStream->SetModel(firstModel);
    const auto& secondConditions = secondModel->GetCondHandleTaskMap();
    firstModel->condHandleTaskMap_.insert(secondConditions.begin(), secondConditions.end());
    const char* path = "/tmp/rt_cond_debug_stream_groups_910b.json";
    const rtError_t printRet = firstModel->ModelDebugJsonPrint(path, 0U);
    // Restore the original tree before assertions or model destruction.
    for (const auto& condition : secondConditions) {
        firstModel->condHandleTaskMap_.erase(condition.first);
    }
    firstModel->ModelRemoveStream(secondParentStream);
    secondModel->ModelPushFrontStream(secondParentStream);
    secondParentStream->SetModel(secondModel);
    ASSERT_EQ(printRet, RT_ERROR_NONE);

    std::ifstream inputFile(path);
    nlohmann::json output;
    inputFile >> output;
    inputFile.close();
    (void)std::remove(path);
    std::vector<nlohmann::json> sortRecords;
    std::vector<nlohmann::json> taskRecords;
    for (const auto& record : output) {
        if (record["ph"] == "M") {
            sortRecords.push_back(record);
        } else {
            taskRecords.push_back(record);
        }
    }
    std::vector<int32_t> sortedStreamIds;
    std::vector<uint32_t> sortedModelIds;
    sortedStreamIds.push_back(secondParentStream->Id_());
    sortedModelIds.push_back(firstModel->Id_());
    for (rtModel_t branch : branches[1]) {
        sortedStreamIds.push_back(rt_ut::UnwrapOrNull<Model>(branch)->StreamList_().front()->Id_());
        sortedModelIds.push_back(rt_ut::UnwrapOrNull<Model>(branch)->Id_());
    }
    sortedStreamIds.push_back(firstParentStream->Id_());
    sortedModelIds.push_back(firstModel->Id_());
    for (rtModel_t branch : branches[0]) {
        sortedStreamIds.push_back(rt_ut::UnwrapOrNull<Model>(branch)->StreamList_().front()->Id_());
        sortedModelIds.push_back(rt_ut::UnwrapOrNull<Model>(branch)->Id_());
    }
    ASSERT_EQ(sortRecords.size(), 8U);
    ASSERT_EQ(sortRecords.size(), sortedStreamIds.size());
    for (size_t i = 0U; i < sortRecords.size(); ++i) {
        EXPECT_EQ(sortRecords[i]["name"].get<std::string>(), "thread_sort_index");
        EXPECT_EQ(sortRecords[i]["pid"].get<std::string>(), expectedRecords[0].pid);
        EXPECT_EQ(
            sortRecords[i]["tid"].get<std::string>(),
            "model" + std::to_string(sortedModelIds[i]) + "_stream" + std::to_string(sortedStreamIds[i]));
        EXPECT_EQ(sortRecords[i]["args"]["sort_index"].get<uint32_t>(), i);
    }
    ASSERT_EQ(taskRecords.size(), expectedRecords.size());
    for (size_t i = 0U; i < taskRecords.size(); ++i) {
        EXPECT_EQ(taskRecords[i]["ph"].get<std::string>(), "X");
        EXPECT_EQ(taskRecords[i]["pid"].get<std::string>(), expectedRecords[i].pid);
        EXPECT_EQ(taskRecords[i]["tid"].get<std::string>(), expectedRecords[i].tid);
        EXPECT_DOUBLE_EQ(taskRecords[i]["ts"].get<double>(), expectedRecords[i].ts);
        EXPECT_DOUBLE_EQ(taskRecords[i]["dur"].get<double>(), expectedRecords[i].dur);
        EXPECT_EQ(taskRecords[i]["args"]["Model Id"].get<uint32_t>(), expectedRecords[i].args.modelId);
        EXPECT_EQ(taskRecords[i]["args"]["Task Id"].get<uint16_t>(), expectedRecords[i].args.taskId);
        if (expectedRecords[i].args.parentGraphId == MAX_UINT32_NUM) {
            EXPECT_EQ(taskRecords[i]["args"].count("Parent model id"), 0U);
        } else {
            EXPECT_EQ(taskRecords[i]["args"]["Parent model id"].get<uint32_t>(), expectedRecords[i].args.parentGraphId);
        }
        if (expectedRecords[i].args.taskType == "CONDITIONAL_NODE") {
            EXPECT_EQ(
                taskRecords[i]["args"].value("Sub model id", std::string{}), expectedRecords[i].args.subGraphIdList);
        }
    }

    for (uint32_t i = 0U; i < 2U; ++i) {
        EXPECT_EQ(rtModelDestroy(parents[i]), RT_ERROR_NONE);
    }
    for (uint32_t i = 0U; i < 3U; ++i) {
        EXPECT_EQ(rtStreamDestroy(streams[i]), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtCtxDestroy(ctx), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, capture_activestream_nulltask)
{
    rtError_t error;
    rtContext_t currentCtx;
    CaptureModel cmodel(RT_MODEL_NORMAL);

    error = rtCtxGetCurrent(&currentCtx);
    cmodel.context_ = static_cast<Context*>(currentCtx);
    cmodel.MarkStreamActiveTask(nullptr);
    error = cmodel.UpdateStreamActiveTaskFuncCallMem();
}

TEST_F(CloudV2CaptureModelTest, capture_mode_try_recycle)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t streamExe;
    rtModel_t model1, model2, model3;
    void* srcPtr;
    void* dstPtr;

    error = rtMalloc(&srcPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMalloc(&dstPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(dstPtr, 64, srcPtr, 64, RT_MEMCPY_DEVICE_TO_DEVICE, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(dstPtr, 64, srcPtr, 64, RT_MEMCPY_DEVICE_TO_DEVICE, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(dstPtr, 64, srcPtr, 64, RT_MEMCPY_DEVICE_TO_DEVICE, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model1, streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halStreamTaskFill).stubs().will(returnValue(DRV_ERROR_COPY_USER_FAIL)).then(returnValue(DRV_ERROR_NONE));
    error = rtModelExecute(model2, streamExe, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_COPY_DATA);

    rtContext_t ctx;
    error = rtCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = (RtPtrToPtr<Context*>(ctx))
                ->TryRecycleModelResource(1, 1, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model3)));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = (RtPtrToPtr<Context*>(ctx))
                ->TryRecycleModelJettyResource(
                    static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model3)), JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model3);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtFree(srcPtr);
    rtFree(dstPtr);
}

TEST_F(CloudV2CaptureModelTest, execute_failure_after_end_graph_wait_does_not_release_ref_early)
{
    rtStream_t captureStream = nullptr;
    rtStream_t executeStream = nullptr;
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamCreate(&captureStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&executeStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(captureStream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(captureStream, &model), RT_ERROR_NONE);

    MOCKER(ModelSerialSchedPostProc).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(rtModelExecute(model, executeStream, 0), ACL_ERROR_RT_PARAM_INVALID);

    CaptureModel* const captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    ASSERT_NE(captureModel, nullptr);
    EXPECT_EQ(captureModel->refCount_, 1U);

    EXPECT_EQ(rtStreamSynchronize(executeStream), RT_ERROR_NONE);
    captureModel->CaptureModelExecuteFinish(RT_ERROR_NONE);
    EXPECT_EQ(captureModel->refCount_, 0U);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(captureStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(executeStream), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, poll_end_graph_notify)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t streamExe;
    rtModel_t model1, model2, model3;

    error = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* device = rtInstance->DeviceRetain(0, 0);
    RawDevice* rawDevice = RtPtrToPtr<RawDevice*>(device);

    rt_ut::UnwrapOrNull<Stream>(streamExe)->taskPosTail_.Set(5000);
    uint32_t streamId = (rt_ut::UnwrapOrNull<Stream>(streamExe))->Id_();
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 10, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 100, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model2)), 2, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model2)), 20, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model3)), 3, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model3)), 30, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDevice->DeleteEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model3)), 3, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->DeleteEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model3)), 30, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDevice->ClearEndGraphNotifyInfoByModel(rt_ut::UnwrapOrNull<Model>(model2));
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint16_t head_stub = 15;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(head_stub))
        .will(returnValue(RT_ERROR_NONE));
    rt_ut::UnwrapOrNull<Stream>(streamExe)->taskPosTail_.Set(15);
    rawDevice->PollEndGraphNotifyInfo();

    rt_ut::UnwrapOrNull<Stream>(streamExe)->taskPosTail_.Set(5);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 10, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 100, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t modelId;
    error = rtModelGetId(model1, &modelId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rawDevice->PollEndGraphNotifyInfoByModelId(1000);
    rawDevice->PollEndGraphNotifyInfoByModelId(modelId);
    rawDevice->PollEndGraphNotifyInfo();

    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 120, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDevice->StoreEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 49, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(streamExe)->taskPosTail_.Set(50);
    rawDevice->PollEndGraphNotifyInfo();

    error = rawDevice->DeleteEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 49, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDevice->DeleteEndGraphNotifyInfo(
        streamId, static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1)), 49, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model3);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

void StubAddCaptureSqeNum(Stream* ptr, uint32_t sqeNum)
{
    static uint32_t count = 1;
    if (count == 1) {
        ptr->captureSqeNum_ += 32736;
    } else {
        ptr->captureSqeNum_ += sqeNum;
    }

    count++;
}

TEST_F(CloudV2CaptureModelTest, cascade_stream)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = GlobalContainer::GetSocVersion();
    GlobalContainer::SetSocVersion("Ascend910B2");

    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t streamExe;
    ret = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtFftsPlusTaskInfo_t fftsPlusTaskInfo;
    rtFftsPlusSqe_t sqe;
    fftsPlusTaskInfo.fftsPlusSqe = &sqe;
    rtFftsPlusWriteValueCtx_t writeValueCtx;
    writeValueCtx.contextType = RT_CTX_TYPE_WRITE_VALUE_RDMA;
    fftsPlusTaskInfo.descBuf = &writeValueCtx;
    fftsPlusTaskInfo.descBufLen = sizeof(rtFftsPlusWriteValueCtx_t);
    fftsPlusTaskInfo.descAddrType = RT_FFTS_PLUS_CTX_DESC_ADDR_TYPE_HOST;
    int32_t deviceDescAlignBuf = 1;
    Context* curCtx = static_cast<Context*>(ctx);
    MOCKER_CPP_VIRTUAL(curCtx->device_, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP(&Stream::AddCaptureSqeNum).stubs().will(invoke(StubAddCaptureSqeNum));
    ret = SubmitRdmaPiValueModifyTask(rt_ut::UnwrapOrNull<Stream>(stream), &fftsPlusTaskInfo, &deviceDescAlignBuf);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = SubmitRdmaPiValueModifyTask(rt_ut::UnwrapOrNull<Stream>(stream), &fftsPlusTaskInfo, &deviceDescAlignBuf);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP(&CaptureModel::UpdateNotifyIdAll).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::UpdateStreamActiveTaskFuncCallMemAll).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::UpdateCondTaskFuncCallMemAll).stubs().will(returnValue(RT_ERROR_NONE));
    ret = rtModelExecute(model, streamExe, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    captureMdl->CaptureModelExecuteFinish(RT_ERROR_NONE);
    const std::list<Stream*> modelStreams(captureMdl->StreamList_());
    for (Stream* const modelStream : modelStreams) {
        ASSERT_EQ(curCtx->ModelDelStream(captureMdl, modelStream), RT_ERROR_NONE);
    }

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(streamExe);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalContainer::SetSocVersion(socVersion);
    GlobalMockObject::verify();
}

rtStream_t* createModelAndGetStreams(rtModel_t* model, rtStream_t* stream, rtEvent_t userEvent = nullptr)
{
    rtError_t error;
    rtStreamCaptureStatus status;

    rtContext_t current = NULL;
    error = rtCtxGetCurrent(&current);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxSetCurrent(static_cast<Context*>(current));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(*stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamGetCaptureInfo(*stream, &status, model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(status, RT_STREAM_CAPTURE_STATUS_ACTIVE);

    if (userEvent != nullptr) {
        EXPECT_EQ(rtEventRecord(userEvent, *stream), RT_ERROR_NONE);
    }

    // get model streams before end capture
    uint32_t numStreams = 0;
    error = rtModelGetStreams(*model, nullptr, &numStreams);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(numStreams, 1);

    rtStream_t addStream;
    error = rtStreamCreate(&addStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamAddToModel(addStream, *model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(*stream, model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // get model streams after end capture
    error = rtModelGetStreams(*model, nullptr, &numStreams);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStream_t* inputStreams = (rtStream_t*)malloc(sizeof(rtStream_t) * numStreams);
    error = rtModelGetStreams(*model, inputStreams, &numStreams);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(numStreams, 2);

    error = rtStreamDestroy(addStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    return inputStreams;
}

TEST_F(CloudV2CaptureModelTest, model_get_streams_abnormal)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStream_t* inputStreams = createModelAndGetStreams(&model, &stream);

    uint32_t numStreams = 0;
    error = rtModelGetStreams(nullptr, inputStreams, &numStreams);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelGetStreams(model, inputStreams, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(inputStreams);
}

TEST_F(CloudV2CaptureModelTest, model_get_streams_normal)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStream_t* inputStreams = createModelAndGetStreams(&model, &stream);

    // input numStreams = actual stream num
    uint32_t numStreams = 2;
    error = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(numStreams, 2);

    // input numStreams < actual stream num
    uint32_t numStreamsLess = 1;
    rtStream_t* inputStreamsLess = (rtStream_t*)malloc(sizeof(rtStream_t) * numStreamsLess);
    error = rtModelGetStreams(model, inputStreamsLess, &numStreamsLess);
    EXPECT_EQ(error, ACL_ERROR_RT_INSUFFICIENT_INPUT_ARRAY);
    EXPECT_EQ(numStreamsLess, 1);

    // input numStreams > actual stream num
    uint32_t numStreamsLarger = 5;
    rtStream_t* inputLargerStreams = (rtStream_t*)malloc(sizeof(rtStream_t) * numStreamsLarger);
    error = rtModelGetStreams(model, inputLargerStreams, &numStreamsLarger);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(numStreamsLarger, 2);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(inputStreams);
    free(inputStreamsLess);
    free(inputLargerStreams);
}

TEST_F(CloudV2CaptureModelTest, stream_get_tasks_abnormal)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // The stream is not bound to a model.
    uint32_t numTasks = 0;
    error = rtStreamGetTasks(stream, nullptr, &numTasks);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtStream_t* inputStreams = createModelAndGetStreams(&model, &stream);

    rtTask_t* tasks = (rtTask_t*)malloc(sizeof(rtTask_t));
    error = rtStreamGetTasks(nullptr, tasks, &numTasks);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamGetTasks(inputStreams[1], tasks, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(inputStreams);
    free(tasks);
}

TEST_F(CloudV2CaptureModelTest, stream_get_tasks_normal)
{
    // Select hardware events without changing the fixture's software-SQ capabilities.
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(true));
    rtError_t error;
    rtModel_t model;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtEvent_t userEvent = nullptr;
    ASSERT_EQ(rtEventCreateExWithFlag(&userEvent, RT_EVENT_WITH_FLAG), RT_ERROR_NONE);
    rtStream_t* inputStreams = createModelAndGetStreams(&model, &stream, userEvent);

    // The user Event Record and its Reset remain visible; internal Event tasks and Notify are hidden.
    rtStream_t recordStream = nullptr;
    uint32_t visibleTotal = 0U;
    for (uint32_t i = 0U; i < 2U; ++i) {
        uint32_t count = 0U;
        ASSERT_EQ(rtStreamGetTasks(inputStreams[i], nullptr, &count), RT_ERROR_NONE);
        visibleTotal += count;
        if (count == 0U) {
            rtTask_t hiddenTasks[2] = {};
            uint32_t capacity = 2U;
            ASSERT_EQ(rtStreamGetTasks(inputStreams[i], hiddenTasks, &capacity), RT_ERROR_NONE);
            EXPECT_EQ(capacity, 0U);
            EXPECT_EQ(hiddenTasks[0], nullptr);
            EXPECT_EQ(hiddenTasks[1], nullptr);
            continue;
        }
        ASSERT_EQ(count, 2U);
        rtTask_t userTasks[2] = {};
        ASSERT_EQ(rtStreamGetTasks(inputStreams[i], userTasks, &count), RT_ERROR_NONE);
        bool foundRecord = false;
        bool foundReset = false;
        for (rtTask_t task : userTasks) {
            ASSERT_NE(task, nullptr);
            EXPECT_EQ(static_cast<TaskInfo*>(task)->taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_USER));
            rtTaskType type = RT_TASK_DEFAULT;
            ASSERT_EQ(rtTaskGetType(task, &type), RT_ERROR_NONE);
            foundRecord = foundRecord || (type == RT_TASK_EVENT_RECORD);
            foundReset = foundReset || (type == RT_TASK_EVENT_RESET);
        }
        EXPECT_TRUE(foundRecord);
        EXPECT_TRUE(foundReset);
        recordStream = inputStreams[i];
    }
    ASSERT_EQ(visibleTotal, 2U);
    ASSERT_NE(recordStream, nullptr);

    uint32_t modelTaskCount = 3U;
    rtTask_t modelTasks[3] = {model, model, model};
    ASSERT_EQ(rtModelGetTasks(model, modelTasks, &modelTaskCount), RT_ERROR_NONE);
    ASSERT_EQ(modelTaskCount, visibleTotal);
    bool modelHasRecord = false;
    bool modelHasReset = false;
    for (uint32_t i = 0U; i < modelTaskCount; ++i) {
        ASSERT_NE(modelTasks[i], nullptr);
        EXPECT_EQ(static_cast<TaskInfo*>(modelTasks[i])->taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_USER));
        rtTaskType type = RT_TASK_DEFAULT;
        ASSERT_EQ(rtTaskGetType(modelTasks[i], &type), RT_ERROR_NONE);
        modelHasRecord = modelHasRecord || (type == RT_TASK_EVENT_RECORD);
        modelHasReset = modelHasReset || (type == RT_TASK_EVENT_RESET);
    }
    EXPECT_TRUE(modelHasRecord);
    EXPECT_TRUE(modelHasReset);
    EXPECT_EQ(modelTasks[2], nullptr);

    uint32_t numTasks = 0;
    error = rtStreamGetTasks(recordStream, nullptr, &numTasks);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(numTasks, 2);

    // input numTasks = actual task num
    rtTask_t* tasks = (rtTask_t*)malloc(sizeof(rtTask_t) * numTasks);
    error = rtStreamGetTasks(recordStream, tasks, &numTasks);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(numTasks, 2);

    // input numTasks < actual task num
    uint32_t numTasksLess = 0;
    rtTask_t* inputTasksLess = (rtTask_t*)malloc(sizeof(rtTask_t) * numTasksLess);
    error = rtStreamGetTasks(recordStream, inputTasksLess, &numTasksLess);
    EXPECT_EQ(error, ACL_ERROR_RT_INSUFFICIENT_INPUT_ARRAY);
    EXPECT_EQ(numTasksLess, 0);

    // input numTasks > actual task num
    uint32_t numTasksLarger = 5;
    rtTask_t* inputTasksLarger = (rtTask_t*)malloc(sizeof(rtTask_t) * numTasksLarger);
    error = rtStreamGetTasks(recordStream, inputTasksLarger, &numTasksLarger);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(numTasksLarger, 2);
    for (uint32_t i = numTasksLarger; i < 5U; ++i) {
        EXPECT_EQ(inputTasksLarger[i], nullptr);
    }

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    EXPECT_EQ(rtEventDestroy(userEvent), RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(inputStreams);
    free(tasks);
    free(inputTasksLess);
    free(inputTasksLarger);
}

TaskInfo* createTaskInfo()
{
    rtError_t error;
    rtContext_t current = NULL;
    rtStream_t stream;

    error = rtCtxGetCurrent(&current);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxSetCurrent(static_cast<Context*>(current));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // 必须清零：ConvertTaskType 经 IsPureSimtTask 读取 u.aicTaskInfo.simtParamOffset，
    // 真实任务由 TaskFactory::Alloc 做 memset_s 全清零，此处手工构造需与之等价，
    // 否则 simtParamOffset 为堆垃圾，AICORE/AIVEC 任务会被误判成 RT_TASK_SIMT_KERNEL
    TaskInfo* taskInfo = (TaskInfo*)calloc(1, sizeof(TaskInfo));
    taskInfo->id = 0;
    taskInfo->stream = rt_ut::UnwrapOrNull<Stream>(stream);
    taskInfo->taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);

    return taskInfo;
}

TEST_F(CloudV2CaptureModelTest, task_get_type_abnormal)
{
    rtError_t error;
    rtTaskType* type = (rtTaskType*)malloc(sizeof(rtTaskType));

    TaskInfo* taskInfo = createTaskInfo();
    taskInfo->type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo->typeName = "KERNEL_AICORE";

    rtTask_t task = (rtTask_t)taskInfo;

    error = rtTaskGetType(nullptr, type);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtTaskGetType(task, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    free(type);
    free(taskInfo);
}

TEST_F(CloudV2CaptureModelTest, task_get_type_normal_01)
{
    rtError_t error;
    rtTaskType* type = (rtTaskType*)malloc(sizeof(rtTaskType));

    TaskInfo* taskInfo = createTaskInfo();
    taskInfo->type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo->typeName = "KERNEL_AICORE";

    rtTask_t task = (rtTask_t)taskInfo;
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_KERNEL);

    taskInfo->type = TS_TASK_TYPE_KERNEL_AIVEC;
    taskInfo->typeName = "KERNEL_AIVEC";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_KERNEL);

    taskInfo->type = TS_TASK_TYPE_CAPTURE_WAIT;
    taskInfo->typeName = "CAPTURE_WAIT";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_EVENT_WAIT);

    taskInfo->type = TS_TASK_TYPE_STREAM_WAIT_EVENT;
    taskInfo->typeName = "EVENT_WAIT";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_EVENT_WAIT);

    taskInfo->type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    taskInfo->typeName = "MEM_WAIT_VALUE";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_VALUE_WAIT);

    free(type);
    free(taskInfo);
}

TEST_F(CloudV2CaptureModelTest, task_get_type_normal_02)
{
    rtError_t error;
    rtTaskType* type = (rtTaskType*)malloc(sizeof(rtTaskType));

    TaskInfo* taskInfo = createTaskInfo();
    taskInfo->type = TS_TASK_TYPE_EVENT_RECORD;
    taskInfo->typeName = "EVENT_RECORD";

    rtTask_t task = (rtTask_t)taskInfo;
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_EVENT_RECORD);

    taskInfo->type = TS_TASK_TYPE_CAPTURE_RECORD;
    taskInfo->typeName = "CAPTURE_RECORD";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_EVENT_RECORD);

    taskInfo->type = TS_TASK_TYPE_EVENT_RESET;
    taskInfo->typeName = "EVENT_RESET";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_EVENT_RESET);

    taskInfo->type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    taskInfo->typeName = "EVENT_RESET";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_EVENT_RESET);

    taskInfo->type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    taskInfo->typeName = "MEM_WRITE_VALUE";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_VALUE_WRITE);

    taskInfo->type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo->typeName = "KERNEL_AICPU";
    error = rtTaskGetType(task, type);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*type, RT_TASK_DEFAULT);

    free(type);
    free(taskInfo);
}

TEST_F(CloudV2CaptureModelTest, task_get_seq_id)
{
    TaskInfo* taskInfo = createTaskInfo();
    taskInfo->modelSeqId = 2;

    rtStream_t stream;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    taskInfo->stream = stm;

    Model model(RT_MODEL_CAPTURE_MODEL);
    stm->SetModel(&model);

    uint32_t id = 0;
    auto error = rtTaskGetSeqId(nullptr, &id);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtTask_t task = (rtTask_t)taskInfo;
    error = rtTaskGetSeqId(task, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtTaskGetSeqId(task, &id);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(id, 2);

    free(taskInfo);
    stm->SetModel(nullptr);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, RecordSoftwareEvent_Success)
{
    rtError_t error;
    rtStream_t stream;
    rtStream_t captureStream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    error = rtStreamCreate(&captureStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* capStm = rt_ut::UnwrapOrNull<Stream>(captureStream);

    rtEvent_t event;
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(event);

    evt->SetCaptureStream(capStm);

    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&taskInfo));
    MOCKER_CPP_VIRTUAL(stm->Device_(), &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));

    error = evt->RecordSoftwareEvent(stm);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // Submission is mocked; emulate final task ID assignment and SQE construction.
    taskInfo.id = 1U;
    rtStarsSqe_t sqes[2] = {};
    ToConstructSqe(&taskInfo, sqes, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_NE(evt->GetEventAddr(), nullptr);
    EXPECT_EQ(taskInfo.u.memWriteValueTask.devAddr, RtPtrToValue(evt->GetEventAddr()));
    EXPECT_EQ(evt->GetLatestRecord().taskId, taskInfo.id);
    TaskUnInitProc(&taskInfo);

    GlobalMockObject::verify();
    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(captureStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, RecordSoftwareEvent_AllocEventFail)
{
    rtError_t error;
    rtStream_t stream;
    rtStream_t captureStream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    error = rtStreamCreate(&captureStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* capStm = rt_ut::UnwrapOrNull<Stream>(captureStream);

    rtEvent_t event;
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(event);

    evt->SetCaptureStream(capStm);

    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&taskInfo));
    MOCKER_CPP_VIRTUAL(stm->Device_(), &Device::AllocExpandingPoolEvent)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));

    error = evt->RecordSoftwareEvent(stm);
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(captureStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, RecordSoftwareEvent_SubmitTaskFail)
{
    rtError_t error;
    rtStream_t stream;
    rtStream_t captureStream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    error = rtStreamCreate(&captureStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* capStm = rt_ut::UnwrapOrNull<Stream>(captureStream);

    rtEvent_t event;
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(event);

    evt->SetCaptureStream(capStm);

    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&taskInfo));
    MOCKER_CPP_VIRTUAL(stm->Device_(), &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_STREAM_FULL));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));

    error = evt->RecordSoftwareEvent(stm);
    EXPECT_EQ(error, RT_ERROR_STREAM_FULL);
    TaskUnInitProc(&taskInfo);

    GlobalMockObject::verify();
    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(captureStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, GetCaptureRecordTaskParams_Success)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(event);

    TaskInfo* taskInfo = createTaskInfo();
    taskInfo->type = TS_TASK_TYPE_CAPTURE_RECORD;
    taskInfo->typeName = "CAPTURE_RECORD";
    taskInfo->u.memWriteValueTask.event = evt;

    rtTaskParams params = {};
    error = GetCaptureRecordTaskParams(taskInfo, &params);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_EVENT_RECORD);
    EXPECT_EQ(params.eventRecordTaskParams.event, event);
    EXPECT_EQ(params.eventRecordTaskParams.recordFlag, RT_EVENT_RECORD_DEFAULT);

    free(taskInfo);
    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, GetCaptureWaitTaskParams_Success)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(event);

    TaskInfo* taskInfo = createTaskInfo();
    taskInfo->type = TS_TASK_TYPE_CAPTURE_WAIT;
    taskInfo->typeName = "CAPTURE_WAIT";
    taskInfo->u.memWaitValueTask.event = evt;

    rtTaskParams params = {};
    error = GetCaptureWaitTaskParams(taskInfo, &params);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_EVENT_WAIT);
    EXPECT_EQ(params.eventWaitTaskParams.event, event);
    EXPECT_EQ(params.eventWaitTaskParams.waitFlag, RT_EVENT_WAIT_DEFAULT);

    free(taskInfo);
    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, GetCaptureResetTaskParams_Success)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(event);

    TaskInfo* taskInfo = createTaskInfo();
    taskInfo->type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    taskInfo->typeName = "MEM_WRITE_VALUE";
    taskInfo->u.memWriteValueTask.event = evt;

    rtTaskParams params = {};
    error = GetCaptureResetTaskParams(taskInfo, &params);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_EVENT_RESET);
    EXPECT_EQ(params.eventResetTaskParams.event, event);
    EXPECT_EQ(params.eventResetTaskParams.resetFlag, RT_EVENT_WAIT_DEFAULT);

    free(taskInfo);
    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, CaptureModelEndGraphInnerError)
{
    Runtime* rtInstance = Runtime::Instance();
    Context* ctx = rtInstance->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    CaptureModel model;
    model.context_ = ctx;
    Stream stream(static_cast<Device*>(nullptr), 0U);
    stream.streamId_ = 1;
    stream.SetContext(ctx);
    StreamCapture* capture = StreamCapture::GetOrCreate(&stream);
    ASSERT_NE(capture, nullptr);
    capture->MarkOrigCaptureStream(true);
    model.streams_.push_back(&stream);
    Api* api = rtInstance->ApiImpl_();
    ASSERT_NE(api, nullptr);
    MOCKER_CPP_VIRTUAL(api, &Api::ModelEndGraph).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(model.ModelEndGraph(), RT_ERROR_INVALID_VALUE);

    model.streams_.clear();
}

TEST_F(CloudV2CaptureModelTest, CaptureModelEndGraphNotifyResourceFailure)
{
    Runtime* const runtime = Runtime::Instance();
    Context* const context = runtime->CurrentContext();
    ASSERT_NE(context, nullptr);
    Api* const api = runtime->ApiImpl_();
    ASSERT_NE(api, nullptr);
    CaptureModel model;
    model.context_ = context;
    Stream stream(static_cast<Device*>(nullptr), 0U);
    stream.SetContext(context);
    StreamCapture* const capture = StreamCapture::GetOrCreate(&stream);
    ASSERT_NE(capture, nullptr);
    capture->MarkOrigCaptureStream(true);
    model.streams_.push_back(&stream);
    MOCKER_CPP_VIRTUAL(api, &Api::ModelEndGraph).expects(once()).will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    ClearLastDlogRecordLine();
    EXPECT_EQ(model.ModelEndGraph(), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(model.GetEndGraphNotify(), nullptr);
    EXPECT_TRUE(DlogRecordContains("capture model end graph failed"));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("retCode=%#x.", static_cast<uint32_t>(RT_ERROR_DRV_NO_RESOURCES))));
    ClearLastDlogRecordLine();

    model.streams_.clear();
}

TEST_F(CloudV2CaptureModelTest, CreateNotifySetupNoResource)
{
    Runtime* rtInstance = Runtime::Instance();
    Context* ctx = rtInstance->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Notify* notify = nullptr;
    MOCKER_CPP(&Notify::Setup).expects(once()).will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    EXPECT_EQ(ctx->CreateNotify(&notify, RT_NOTIFY_DEFAULT), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(notify, nullptr);
}

TEST_F(CloudV2CaptureModelTest, BuildSqCqStreamResourceCapacityExceeded)
{
    constexpr uint32_t TEST_DEVICE_ID = 1U;
    Runtime* rtInstance = Runtime::Instance();
    Context* ctx = rtInstance->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* device = ctx->Device_();
    ASSERT_NE(device, nullptr);
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    Stream exeStream(static_cast<Device*>(nullptr), 0U);
    exeStream.streamId_ = 1;
    exeStream.SetContext(ctx);
    model.streams_.push_back(&exeStream);
    LogicSq logicSq(device);
    for (uint32_t i = 0U; i <= RT_DEVICE_SQCQ_RES_MAX_NUM; ++i) {
        model.logicSqs_.push_back(&logicSq);
    }
    MOCKER_CPP(&CaptureModel::BindJettyForUbdma).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device, &Device::Id_).stubs().will(returnValue(TEST_DEVICE_ID));

    const ut::ScopedLogLevel logLevel(1);
    const uint32_t poolTotal = device->GetDeviceSqCqManage()->GetSqCqPoolTotalResNum();
    ClearLastDlogRecordLine();
    EXPECT_EQ(model.BuildSqCq(&exeStream), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(model.sqCqArray_, nullptr);
    EXPECT_EQ(model.sqCqNum_, 0U);
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
        "exec stream_id=%d, model_id=%u, totalSqcqNum=%u, sqcqPoolResNum=%u, maxResNum=%u, device_id=%u.",
        exeStream.Id_(), model.Id_(), RT_DEVICE_SQCQ_RES_MAX_NUM + 1U, poolTotal, RT_DEVICE_SQCQ_RES_MAX_NUM,
        TEST_DEVICE_ID)));
    ClearLastDlogRecordLine();

    model.streams_.clear();
    model.logicSqs_.clear();
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, LogicSqHwPosMapping)
{
    Context* ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* device = ctx->Device_();
    ASSERT_NE(device, nullptr);
    LogicSq logicSq(device);
    uint32_t streamId = 0U;
    uint32_t pos = 0U;

    EXPECT_FALSE(logicSq.GetStreamIdAndPosByHwPos(1U, streamId, pos));
    logicSq.SetHwPosMapping(1U, 2U, 3U);
    EXPECT_TRUE(logicSq.GetStreamIdAndPosByHwPos(1U, streamId, pos));
    EXPECT_EQ(streamId, 2U);
    EXPECT_EQ(pos, 3U);

    LogicSqManage manager(device);
    LogicSq* managedSq = nullptr;
    ASSERT_EQ(manager.CreateLogicSq(managedSq), RT_ERROR_NONE);
    ASSERT_NE(managedSq, nullptr);
    uint32_t logicSqId = 0U;
    EXPECT_EQ(manager.BindRtsqToLogicSq(4U, managedSq->Id_()), RT_ERROR_NONE);
    EXPECT_EQ(manager.GetLogicSqIdByRtsqId(4U, logicSqId), RT_ERROR_NONE);
    EXPECT_EQ(logicSqId, managedSq->Id_());
    manager.UnbindRtsqFromLogicSq(4U);
    EXPECT_EQ(manager.GetLogicSqIdByRtsqId(4U, logicSqId), RT_ERROR_INVALID_VALUE);
    manager.FreeLogicSq(managedSq->Id_());
}

TEST_F(CloudV2CaptureModelTest, AllocDeviceSqeAddrConcurrentCallsAllocateOnce)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    LogicSq logicSq(context->Device_());
    uint64_t* deviceSqeAddr = reinterpret_cast<uint64_t*>(0x1000UL);
    MOCKER_CPP(&SqAddrMemoryOrder::AllocSqAddr)
        .expects(once())
        .with(mockcpp::any(), outBoundP(&deviceSqeAddr))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SqAddrMemoryOrder::FreeSqAddr).stubs().will(returnValue(RT_ERROR_NONE));

    std::unique_lock<std::mutex> allocationLock(logicSq.deviceSqeAddrMutex_);
    std::atomic<uint32_t> readyCount{0U};
    std::atomic<bool> start{false};
    rtError_t firstRet = RT_ERROR_INVALID_VALUE;
    rtError_t secondRet = RT_ERROR_INVALID_VALUE;
    const auto allocDeviceSqeAddr = [&](rtError_t& ret) {
        readyCount++;
        while (!start.load()) {
            std::this_thread::yield();
        }
        ret = logicSq.AllocDeviceSqeAddr(1U);
    };
    std::thread first([&]() { allocDeviceSqeAddr(firstRet); });
    std::thread second([&]() { allocDeviceSqeAddr(secondRet); });

    while (readyCount.load() != 2U) {
        std::this_thread::yield();
    }
    start = true;
    allocationLock.unlock();

    first.join();
    second.join();

    EXPECT_EQ(firstRet, RT_ERROR_NONE);
    EXPECT_EQ(secondRet, RT_ERROR_NONE);
    EXPECT_EQ(logicSq.GetDeviceSqeAddr(), deviceSqeAddr);
}

TEST_F(CloudV2CaptureModelTest, AllocSqCqAndBindInternalNoResource)
{
    Runtime* rtInstance = Runtime::Instance();
    Context* ctx = rtInstance->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* device = ctx->Device_();
    ASSERT_NE(device, nullptr);
    CaptureModel model;
    model.context_ = ctx;
    Stream stream(static_cast<Device*>(nullptr), 0U);
    stream.SetContext(ctx);
    model.streams_.push_back(&stream);
    LogicSq logicSq(device);
    model.logicSqs_.push_back(&logicSq);
    MOCKER_CPP(&CaptureModel::AllocSqCqProc).expects(once()).with(eq(1U)).will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    MOCKER_CPP(&DeviceSqCqPool::GetSqCqPoolFreeResNum).stubs().will(returnValue(0U));
    MOCKER_CPP(&DeviceSqCqPool::GetSqCqPoolTotalResNum).stubs().will(returnValue(4U));

    ClearLastDlogRecordLine();
    EXPECT_EQ(model.AllocSqCqAndBindInternal(), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(model.sqCqArray_, nullptr);
    EXPECT_EQ(model.sqCqNum_, 0U);
    EXPECT_TRUE(DlogRecordContains("required number=1, current available number=0, pool capacity=4,"));
    ClearLastDlogRecordLine();

    model.streams_.clear();
    model.logicSqs_.clear();
}

TEST_F(CloudV2CaptureModelTest, RollbackSqCqArrayReleasesAllocatedResources)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    model.context_ = context;
    model.sqCqArray_ = new rtDeviceSqCqInfo_t[1U]();
    model.sqCqNum_ = 1U;
    DeviceSqCqPool* const sqCqPool = context->Device_()->GetDeviceSqCqManage();
    MOCKER_CPP(&DeviceSqCqPool::FreeSqCq).expects(once()).will(returnValue(RT_ERROR_NONE));

    model.RollbackSqCqArray();

    EXPECT_EQ(model.sqCqArray_, nullptr);
    EXPECT_EQ(model.sqCqNum_, 0U);
}

TEST_F(CloudV2CaptureModelTest, RollbackSqCqArrayIgnoresEmptyResources)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    model.context_ = context;

    model.RollbackSqCqArray();

    EXPECT_EQ(model.sqCqArray_, nullptr);
    EXPECT_EQ(model.sqCqNum_, 0U);
}

TEST_F(CloudV2CaptureModelTest, RollbackAllSqCqReleasesRootAndSubModels)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel rootModel;
    CaptureModel subModel;
    rootModel.context_ = context;
    subModel.context_ = context;
    rootModel.cachedAllSubModels_.push_back(&subModel);
    MOCKER_CPP(&CaptureModel::ReleaseSqCqInternal).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));

    rootModel.RollbackAllSqCq();

    EXPECT_EQ(rootModel.cachedAllSubModels_.size(), 1U);
}

TEST_F(CloudV2CaptureModelTest, AllocSqCqAndBindInternalRollsBackWhenSqAddrAllocationFails)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    model.context_ = context;
    LogicSq logicSq(context->Device_());
    model.logicSqs_.push_back(&logicSq);
    MOCKER_CPP(&CaptureModel::AllocSqCqProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::AllocAllLogicSqDeviceAddr).stubs().will(returnValue(RT_ERROR_DRV_OUT_MEMORY));
    MOCKER_CPP(&DeviceSqCqPool::FreeSqCq).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(model.AllocSqCqAndBindInternal(), RT_ERROR_DRV_OUT_MEMORY);
    EXPECT_EQ(model.sqCqArray_, nullptr);
    EXPECT_EQ(model.sqCqNum_, 0U);

    model.logicSqs_.clear();
}

TEST_F(CloudV2CaptureModelTest, UnBindSqCqAllowsMissingSwitchInfo)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    model.context_ = context;

    EXPECT_EQ(model.UnBindSqCq(), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, BindSqPrepareDisablesSqWithoutQueryingSqEnable)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqEnable).expects(never());
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DisableSq)
        .expects(once())
        .with(eq(device->Id_()), eq(device->DevGetTsId()), eq(7U))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(BindSqPrepare(7U, device), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelTest, BindSqPreparePropagatesDisableSqFailure)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DisableSq)
        .expects(once())
        .with(eq(device->Id_()), eq(device->DevGetTsId()), eq(7U))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(BindSqPrepare(7U, device), RT_ERROR_DRV_ERR);
}

TEST_F(CloudV2CaptureModelTest, TryRecycleResourceSkipsRunningCaptureModel)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    model.context_ = context;
    model.SetSoftwareSqEnable();
    model.refCount_ = 1U;
    EXPECT_TRUE(model.IsSoftwareSqEnable());
    EXPECT_TRUE(model.IsCaptureModelRunning());
    MOCKER_CPP(&CaptureModel::ReleaseSqCqAndNotifyId).expects(never());

    uint32_t releaseSqNum = 1U;
    uint32_t releaseNtyNum = 1U;
    EXPECT_EQ(model.TryRecycleResource(releaseSqNum, releaseNtyNum), RT_ERROR_NONE);
    EXPECT_EQ(releaseSqNum, 0U);
    EXPECT_EQ(releaseNtyNum, 0U);
    GlobalMockObject::verify();
}
