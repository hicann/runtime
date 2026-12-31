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
#include "capture_adapt.hpp"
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
#include "task_info_v100.h"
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
#include "logic_sq_utils.hpp"
#include "buffer_allocator.hpp"
#include "stream_jetty_handler.h"
#include "model_execute_task.h"
#include "aclgraph_cond_task.h"
#include "task_launch_c.hpp"
#include "memcpy_c.hpp"
#include "stars_cond_isa_define.hpp"
#include "stars_cond_isa_helper.hpp"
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
    void CheckFlattenedLogicSqBuild(
        const std::vector<std::vector<uint32_t>>& taskSqeNums, const std::vector<uint32_t>& expectedPayloads);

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

TEST_F(CloudV2CaptureModelTest, DwqeModeIsUnsupportedOnV100)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    model.context_ = context;
    EXPECT_EQ(model.PrepareDwqeJetty(), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());
    EXPECT_EQ(StreamJettyHandler::PrepareDwqeJetty(&model), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    uint32_t released = 1U;
    EXPECT_EQ(model.RecycleJettyByType(1U << static_cast<uint32_t>(type), type, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
}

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
    EXPECT_EQ(queue.front().u.hostInfo.fn, OriginalCallback);
    EXPECT_EQ(queue.front().u.hostInfo.userData, &nextResult);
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
    bool supportDecoupling_ = true;
    void CheckNonMainConditionFlattening(
        rtCondTaskType_t type, uint32_t branchCount, bool nested = false, bool cascadeBeforeCondition = false);
    void CheckIndexedRangesAcrossCaptureCascade(rtCondTaskType_t type, uint32_t branchCount);
    void CheckChildMemWaitUpdate(bool cascade = false);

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
        const uint32_t requiredLen = TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING / ONE_BYTE_BITS + 1U;
        const bool hasCapability = previousCapability_ != nullptr && previousCapabilityDepth_ != 0U;
        const uint32_t depth = hasCapability ? previousCapabilityDepth_ : requiredLen;
        capability_.resize(std::max(previousCapabilityLen_, std::min(requiredLen, depth)), 0U);
        if (hasCapability) {
            std::copy_n(previousCapability_, previousCapabilityLen_, capability_.begin());
        } else {
            // Preserve the legacy feature results when no TSCH capability table is installed.
            for (uint32_t feature = 0U; feature <= TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING; ++feature) {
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
        const uint32_t decouplingByte = (TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING / ONE_BYTE_BITS) % depth;
        const uint8_t decouplingBit = 1U << (TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING % ONE_BYTE_BITS);
        if (supportDecoupling_) {
            capability_[decouplingByte] |= decouplingBit;
        } else {
            capability_[decouplingByte] &= ~decouplingBit;
        }
        device_->tschCapability_ = capability_.data();
        device_->tschCapaLen_ = static_cast<uint32_t>(capability_.size());
        device_->tschCapaDepth_ = depth;
        engine->CreateRecycleThread();
        const uint32_t pcieBar = RT_CAPABILITY_SUPPORT;
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
            .stubs()
            .with(mockcpp::any(), outBound(pcieBar), mockcpp::any())
            .will(returnValue(RT_ERROR_NONE));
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

constexpr uint32_t RANGE_TEST_CAPTURE_CASCADE_THRESHOLD = 8U;

static bool NeedShortCaptureCascadeForRanges(Stream* stream)
{
    return stream->GetCaptureSqeNum() >= RANGE_TEST_CAPTURE_CASCADE_THRESHOLD;
}

class CloudV2OneToOneCondTest : public CloudV2CondHandleTest {
protected:
    void SetUp() override
    {
        supportDecoupling_ = false;
        CloudV2CondHandleTest::SetUp();
    }

    void CheckLayout(rtCondTaskType_t type, uint32_t branches, bool cascade = false);
};

void CloudV2CondHandleTest::CheckChildMemWaitUpdate(bool cascade)
{
    // 驱动桩按指定 ID 重分配时不恢复位图，保留占用以免辅助流复用仍存活的源流 ID。
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::StreamIdReservedFree).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = nullptr;
    rtStream_t childStream = nullptr;
    rtModel_t graph = nullptr;
    void* data = nullptr;
    const ScopeGuard cleanup([&]() {
        if (graph != nullptr) {
            (void)rtModelDestroy(graph);
        }
        if (childStream != nullptr) {
            (void)rtStreamDestroy(childStream);
        }
        if (stream != nullptr) {
            (void)rtStreamDestroy(stream);
        }
        if (data != nullptr) {
            (void)rtFree(data);
        }
    });
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    ASSERT_EQ(rtMalloc(&data, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&childStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &graph), RT_ERROR_NONE);
    rtCondHandle_t handle = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(graph, 0U, static_cast<rtCondHandleFlag_t>(0), &handle), RT_ERROR_NONE);
    rtModel_t child = nullptr;
    rtCondTaskParams params = {};
    params.handle = handle;
    params.type = RT_COND_TASK_TYPE_IF;
    params.size = 1U;
    params.modelRIArray = &child;
    ASSERT_EQ(rtStreamAddCondTask(params, stream, 0U), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCaptureToModel(childStream, child, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    if (cascade) {
        for (uint32_t i = 0U; i < 33000U; ++i) {
            ASSERT_EQ(rtsValueWrite(data, i, 0U, childStream), RT_ERROR_NONE);
        }
    }
    ASSERT_EQ(rtsValueWait(data, 1U, 1U, childStream), RT_ERROR_NONE);
    Stream* const childCapture = rt_ut::UnwrapOrNull<Stream>(childStream)->GetCaptureStream();
    TaskInfo* const childWait = device_->GetTaskFactory()->GetTask(childCapture->Id_(), childCapture->GetLastTaskId());
    ASSERT_NE(childWait, nullptr);
    ASSERT_EQ(rtsValueWrite(data, 3U, 0U, childStream), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(childStream, &child), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWait(data, 1U, 1U, stream), RT_ERROR_NONE);
    Stream* const parentCapture = rt_ut::UnwrapOrNull<Stream>(stream)->GetCaptureStream();
    TaskInfo* const parentWait =
        device_->GetTaskFactory()->GetTask(parentCapture->Id_(), parentCapture->GetLastTaskId());
    ASSERT_NE(parentWait, nullptr);
    ASSERT_EQ(rtStreamEndCapture(stream, &graph), RT_ERROR_NONE);
    auto* const model = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(graph));

    for (uint32_t update = 0U; update < 2U; ++update) {
        LogicSq* const childSq = childCapture->GetLogicSqByPos(childWait->pos);
        ASSERT_NE(childSq, nullptr);
        EXPECT_EQ(
            std::find(model->GetLogicSqs().begin(), model->GetLogicSqs().end(), childSq) != model->GetLogicSqs().end(),
            supportDecoupling_);
        if (cascade) {
            ASSERT_GT(model->GetLogicSqs().size(), 1U);
        }
        // 只更新父图 wait；子图保留的 ValueWrite 必须仍能从旧 LogicSq 读取 SQE。
        rtTaskParams taskParams = {};
        ASSERT_EQ(rtModelTaskGetParams(parentWait, &taskParams), RT_ERROR_NONE);
        taskParams.valueWaitTaskParams.value = update + 2U;
        ASSERT_EQ(rtModelTaskSetParams(parentWait, &taskParams), RT_ERROR_NONE);
        ASSERT_EQ(rtModelUpdate(graph), RT_ERROR_NONE);
        ASSERT_NE(childCapture->GetHostSqeAddrByPos(childWait->pos), nullptr);
        EXPECT_EQ(childWait->u.memWaitValueTask.value, 1U);
        EXPECT_EQ(parentWait->u.memWaitValueTask.value, update + 2U);
    }
}

TEST_F(CloudV2CondHandleTest, UpdatePreservesFlattenedChildMemWait) { CheckChildMemWaitUpdate(); }
TEST_F(CloudV2CondHandleTest, UpdatePreservesCascadedChildMemWait) { CheckChildMemWaitUpdate(true); }
TEST_F(CloudV2OneToOneCondTest, UpdatePreservesIndependentChildMemWait) { CheckChildMemWaitUpdate(); }

TEST_F(CloudV2CaptureModelTest, FlattenedNotifyRefreshSkipsConditionNotifyWait)
{
    CaptureModel model;
    model.context_ = Runtime::Instance()->CurrentContext();
    model.SetSupportDecouplingEnable();
    MOCKER_CPP(&CaptureModel::UpdateNotifyIdForAllModels).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::UpdateCondTaskNotifyWaitSqe).expects(never());
    EXPECT_EQ(model.UpdateNotifyIdAll(nullptr), RT_ERROR_NONE);
}

void CloudV2OneToOneCondTest::CheckLayout(rtCondTaskType_t type, uint32_t branches, bool cascade)
{
    if (cascade) {
        MOCKER(NeedCascadeExpandStream).stubs().will(invoke(NeedShortCaptureCascadeForRanges));
    }
    rtStream_t stream = nullptr;
    rtStream_t childStream = nullptr;
    rtModel_t graph = nullptr;
    void* data = nullptr;
    const ScopeGuard cleanup([&]() {
        if (graph != nullptr) {
            (void)rtModelDestroy(graph);
        }
        if (childStream != nullptr) {
            (void)rtStreamDestroy(childStream);
        }
        if (stream != nullptr) {
            (void)rtStreamDestroy(stream);
        }
        if (data != nullptr) {
            (void)rtFree(data);
        }
    });
    ASSERT_EQ(rtMalloc(&data, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&childStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &graph), RT_ERROR_NONE);
    auto* const model = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(graph));
    ASSERT_FALSE(model->IsSupportDecoupling());
    Stream* const head = rt_ut::UnwrapOrNull<Stream>(stream)->GetCaptureStream();
    if (cascade) {
        for (uint32_t i = 0U; i < RANGE_TEST_CAPTURE_CASCADE_THRESHOLD; ++i) {
            ASSERT_EQ(rtMemsetAsync(data, 64U, i, 64U, stream), RT_ERROR_NONE);
        }
    }
    rtCondHandle_t handle = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(graph, 0U, static_cast<rtCondHandleFlag_t>(0), &handle), RT_ERROR_NONE);
    std::vector<rtModel_t> children(branches, nullptr);
    rtCondTaskParams params = {};
    params.handle = handle;
    params.type = type;
    params.size = branches;
    params.modelRIArray = children.data();
    ASSERT_EQ(rtStreamAddCondTask(params, stream, 0U), RT_ERROR_NONE);
    ASSERT_EQ(model->condHandleTaskMap_.size(), 1U);
    const auto& entry = *model->condHandleTaskMap_.begin();
    TaskInfo* const task = device_->GetTaskFactory()->GetTask(std::get<0>(entry.first), std::get<1>(entry.first));
    ASSERT_NE(task, nullptr);
    CondHandle* const condition = entry.second;
    ASSERT_NE(condition->GetSubModelNotify(), nullptr);
    EXPECT_EQ(task->sqeNum, type == RT_COND_TASK_TYPE_WHILE ? 3U : 2U);
    EXPECT_EQ(task->u.captureConditionTask.controlTaskCount, 0U);
    EXPECT_EQ(task->u.captureConditionTask.branchTargets, nullptr);
    if (cascade) {
        EXPECT_NE(task->stream, head);
    }
    for (uint32_t i = 0U; i < branches; ++i) {
        ASSERT_EQ(
            rtStreamBeginCaptureToModel(childStream, children[i], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
        // 最后一条分支为空业务子图，也必须保留 EndGraph 和独立入口。
        if (i + 1U < branches) {
            ASSERT_EQ(rtMemsetAsync(data, 64U, i + 1U, 64U, childStream), RT_ERROR_NONE);
        }
        ASSERT_EQ(rtStreamEndCapture(childStream, &children[i]), RT_ERROR_NONE);
        auto* const child = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(children[i]));
        EXPECT_FALSE(child->IsSupportDecoupling());
        ASSERT_EQ(child->GetLogicSqs().size(), 1U);
        ASSERT_EQ(child->GetHeadLogicSqs().size(), 1U);
        EXPECT_EQ(child->GetEndGraphNotify(), condition->GetSubModelNotify());
        Stream* const childCapture = child->GetOriginalCaptureStream();
        TaskInfo* const endTask =
            device_->GetTaskFactory()->GetTask(childCapture->Id_(), childCapture->GetLastTaskId());
        ASSERT_NE(endTask, nullptr);
        EXPECT_EQ(endTask->type, TS_TASK_TYPE_NOTIFY_RECORD);
        EXPECT_EQ(endTask->u.notifyrecordTask.uPtr.notify, condition->GetSubModelNotify());
    }
    ASSERT_EQ(rtStreamEndCapture(stream, &graph), RT_ERROR_NONE);
    // 本用例聚焦条件后的 NotifyWait；EndGraph Record 由原有路径处理。
    MOCKER_CPP(&CaptureModel::UpdateNotifyIdForAllModels).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcopyAsync)
        .stubs()
        .will(invoke(
            +[](void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t, Stream*, uint64_t*,
                const std::shared_ptr<void>&, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*,
                MemcpyCaptureArgs*) -> rtError_t {
                return (memcpy_s(dst, destMax, src, size) == EOK) ? RT_ERROR_NONE : RT_ERROR_SEC_HANDLE;
            }));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync)
        .stubs()
        .will(invoke(
            +[](Driver*, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t, bool,
                uint32_t) -> rtError_t {
                return (memcpy_s(dst, destMax, src, size) == EOK) ? RT_ERROR_NONE : RT_ERROR_SEC_HANDLE;
            }));

    for (uint32_t update = 0U; update < 2U; ++update) {
        EXPECT_EQ(model->GetLogicSqs().size(), cascade ? 2U : 1U);
        LogicSq* const source = task->stream->GetLogicSqByPos(task->pos);
        ASSERT_NE(source, nullptr);
        EXPECT_EQ(source->GetStreamId(), static_cast<uint32_t>(task->stream->Id_()));
        EXPECT_EQ(task->stream->GetHwPosByPos(task->pos), task->pos);
        for (uint32_t i = 0U; i < task->sqeNum; ++i) {
            EXPECT_EQ(task->stream->GetLogicSqByPos(task->pos + i), source);
            EXPECT_EQ(task->stream->GetHwPosByPos(task->pos + i), task->pos + i);
        }
        if (cascade) {
            LogicSq* const first = head->GetLogicSqByPos(0U);
            ASSERT_NE(first, nullptr);
            EXPECT_NE(first, source);
            EXPECT_EQ(first->GetNextLogicSqId(), source->Id_());
            EXPECT_EQ(model->GetHeadLogicSqs().size(), 1U);
            const auto* const sqes = reinterpret_cast<const rtStarsSqe_t*>(first->GetHostSqeAddr());
            const auto* const original = reinterpret_cast<const rtStarsSqe_t*>(head->GetSqeBuffer());
            EXPECT_EQ(memcmp(sqes, original, first->GetSqeNum() * SQE_SIZE_UNIT), 0);
        }
        source->SetRtsqId(100U + update);
        ASSERT_EQ(source->AllocDeviceSqeAddr(0U), RT_ERROR_NONE);
        // 模拟绑定时已下发的条件 SQE，刷新只应改动其中的 NotifyWait。
        std::vector<uint8_t> original(task->sqeNum * SQE_SIZE_UNIT);
        memcpy(original.data(), task->stream->GetHostSqeAddrByPos(task->pos), original.size());
        memcpy(task->stream->GetDeviceSqeAddrByPos(task->pos), original.data(), original.size());
        condition->GetSubModelNotify()->notifyid_ = 40U + update;
        for (uint32_t i = 0U; i < branches; ++i) {
            auto* const child = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(children[i]));
            ASSERT_EQ(child->GetHeadLogicSqs().size(), 1U);
            LogicSq* const childSq = child->GetHeadLogicSqs()[0];
            EXPECT_NE(childSq, source);
            childSq->SetRtsqId(200U + i + update);
        }
        ASSERT_EQ(model->UpdateNotifyIdAll(rt_ut::UnwrapOrNull<Stream>(stream)), RT_ERROR_NONE);
        ASSERT_EQ(ReConstructCaptureConditionTaskFc(task, condition), RT_ERROR_NONE);
        const auto& info = task->u.captureConditionTask;
        ASSERT_NE(info.transferTargetsSvmMem, nullptr);
        EXPECT_EQ(info.transferTargetsSvmMemSize, sizeof(CaptureTransferTargetParam));
        const auto* const targets = static_cast<const CaptureTransferTargetParam*>(info.transferTargetsSvmMem);
        const uint32_t nextPos = (task->pos + task->sqeNum) % source->GetLogicSqDepth();
        EXPECT_EQ(
            targets[0].gotoValue, static_cast<uint64_t>(source->GetRtsqId()) | (static_cast<uint64_t>(nextPos) << 16U));
        EXPECT_EQ(info.funCallMemSize, sizeof(RtStarsCaptureConditionDynamicFc));
        const auto* const conditionFc = static_cast<const RtStarsCaptureConditionDynamicFc*>(info.funcCallSvmMem);
        EXPECT_EQ(conditionFc->transfer.lhwiInvalidTarget.immd, 0x7FFFU);
        EXPECT_EQ(conditionFc->transfer.llwiInvalidTarget.immdHigh, 0x1FFFFU);
        EXPECT_EQ(conditionFc->transfer.llwiInvalidTarget.immdLow, UINT32_MAX);
        EXPECT_EQ(conditionFc->firstResolve.llwiPhIndex.immdLow, 0U);
        EXPECT_EQ(conditionFc->firstResolve.llwiModelCount.immdLow, branches);
        const uint64_t endOffset = (offsetof(RtStarsCaptureConditionDynamicFc, transfer) +
                                    offsetof(RtStarsCaptureConditionDynamicTransferFc, end)) /
                                   sizeof(uint32_t);
        EXPECT_EQ(conditionFc->modelExecute.scanSq.llwi3.immdLow, endOffset >> 4U);
        EXPECT_EQ(conditionFc->modelExecute.scanSq.bgeu.jumpInstrOffset, endOffset & 0xFU);
        const auto* const counts = static_cast<const uint64_t*>(info.modelSqCountArrSvmMem);
        const auto* const ids = static_cast<const uint64_t*>(info.headSqArrDataSvmMem);
        for (uint32_t i = 0U; i < branches; ++i) {
            EXPECT_EQ(counts[i], 1U);
            EXPECT_EQ(ids[i], 200U + i + update);
        }
        const auto* const sqes = reinterpret_cast<const rtStarsSqe_t*>(task->stream->GetDeviceSqeAddrByPos(task->pos));
        EXPECT_EQ(sqes[1U].notifySqe.header.type, RT_STARS_SQE_TYPE_NOTIFY_WAIT);
        EXPECT_EQ(sqes[1U].notifySqe.notify_id, 40U + update);
        EXPECT_EQ(sqes[1U].notifySqe.header.task_id, task->id);
        EXPECT_EQ(memcmp(&sqes[0U], original.data(), SQE_SIZE_UNIT), 0);
        if (task->sqeNum == 3U) {
            EXPECT_EQ(memcmp(&sqes[2U], original.data() + 2U * SQE_SIZE_UNIT, SQE_SIZE_UNIT), 0);
        }
        EXPECT_EQ(memcmp(task->stream->GetHostSqeAddrByPos(task->pos), original.data(), original.size()), 0);
        if (type == RT_COND_TASK_TYPE_WHILE) {
            const auto* const fc =
                static_cast<const RtStarsCaptureConditionJumpBackTransferFc*>(info.jumpBackFuncCallSvmMem);
            EXPECT_EQ(info.jumpBackFunCallMemSize, sizeof(*fc));
            EXPECT_EQ(fc->trueTransfer.llwiTarget.immdLow, source->GetRtsqId() | (task->pos << 16U));
            RtStarsCaptureConditionTransferFc fallthrough = {};
            auto* instructions = reinterpret_cast<RtStarsCondOpNop*>(&fallthrough);
            for (size_t i = 0U; i < sizeof(fallthrough) / sizeof(RtStarsCondOpNop); ++i) {
                ConstructNop(instructions[i]);
            }
            EXPECT_EQ(memcmp(&fc->falseTransfer, &fallthrough, sizeof(fallthrough)), 0);
        }
        if (update == 0U) {
            ASSERT_EQ(rtModelUpdate(graph), RT_ERROR_NONE);
        }
    }
}

TEST_F(CloudV2OneToOneCondTest, IfElseKeepsChildQueuesAndRefreshesNotify) { CheckLayout(RT_COND_TASK_TYPE_IF, 2U); }

TEST_F(CloudV2OneToOneCondTest, IfKeepsEmptyChildQueue) { CheckLayout(RT_COND_TASK_TYPE_IF, 1U); }
TEST_F(CloudV2OneToOneCondTest, SwitchKeepsChildQueues) { CheckLayout(RT_COND_TASK_TYPE_SWITCH, 3U); }
TEST_F(CloudV2OneToOneCondTest, WhileRefreshesJumpBack) { CheckLayout(RT_COND_TASK_TYPE_WHILE, 1U); }
TEST_F(CloudV2OneToOneCondTest, WhileAfterCascadePreservesSourceActive)
{
    CheckLayout(RT_COND_TASK_TYPE_WHILE, 1U, true);
}

TEST_F(CloudV2OneToOneCondTest, NonMainNestedConditionsKeepIndependentQueues)
{
    rtStream_t streams[4] = {};
    rtEvent_t forkEvent = nullptr;
    rtEvent_t joinEvent = nullptr;
    rtModel_t graph = nullptr;
    const ScopeGuard cleanup([&]() {
        if (graph != nullptr) {
            (void)rtModelDestroy(graph);
        }
        for (const auto stream : streams) {
            if (stream != nullptr) {
                (void)rtStreamDestroy(stream);
            }
        }
        if (forkEvent != nullptr) {
            (void)rtEventDestroy(forkEvent);
        }
        if (joinEvent != nullptr) {
            (void)rtEventDestroy(joinEvent);
        }
    });
    for (auto& stream : streams) {
        ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtEventCreateExWithFlag(&forkEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&joinEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(streams[0], RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecord(forkEvent, streams[0]), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(streams[1], forkEvent), RT_ERROR_NONE);
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamGetCaptureInfo(streams[0], &status, &graph), RT_ERROR_NONE);

    rtModel_t models[3] = {graph, nullptr, nullptr};
    CondHandle* conditions[2] = {};
    for (uint32_t level = 0U; level < 2U; ++level) {
        rtCondHandle_t handle = nullptr;
        ASSERT_EQ(
            rtModelCondHandleCreate(models[level], 0U, static_cast<rtCondHandleFlag_t>(0), &handle), RT_ERROR_NONE);
        rtCondTaskParams params = {};
        params.handle = handle;
        params.type = level == 0U ? RT_COND_TASK_TYPE_IF : RT_COND_TASK_TYPE_WHILE;
        params.size = 1U;
        params.modelRIArray = &models[level + 1U];
        ASSERT_EQ(rtStreamAddCondTask(params, streams[level + 1U], 0U), RT_ERROR_NONE);
        auto* const model = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(models[level]));
        ASSERT_EQ(model->condHandleTaskMap_.size(), 1U);
        conditions[level] = model->condHandleTaskMap_.begin()->second;
        ASSERT_EQ(
            rtStreamBeginCaptureToModel(streams[level + 2U], models[level + 1U], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL),
            RT_ERROR_NONE);
    }
    ASSERT_EQ(rtStreamEndCapture(streams[3], &models[2]), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(streams[2], &models[1]), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecord(joinEvent, streams[1]), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(streams[0], joinEvent), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(streams[0], &graph), RT_ERROR_NONE);

    for (uint32_t update = 0U; update < 2U; ++update) {
        std::set<LogicSq*> queues;
        for (uint32_t level = 0U; level < 3U; ++level) {
            auto* const model = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(models[level]));
            EXPECT_FALSE(model->IsSupportDecoupling());
            EXPECT_EQ(model->GetLogicSqs().size(), level == 0U ? 2U : 1U);
            EXPECT_EQ(model->GetHeadLogicSqs().size(), level == 0U ? 2U : 1U);
            for (auto* const queue : model->GetHeadLogicSqs()) {
                EXPECT_TRUE(queues.insert(queue).second);
                EXPECT_NE(queue->GetStreamId(), UINT32_MAX);
            }
            if (level != 0U) {
                EXPECT_EQ(model->GetEndGraphNotify(), conditions[level - 1U]->GetSubModelNotify());
            }
        }
        EXPECT_EQ(queues.size(), 4U);
        EXPECT_NE(conditions[0]->GetSubModelNotify(), conditions[1]->GetSubModelNotify());
        if (update == 0U) {
            ASSERT_EQ(rtModelUpdate(graph), RT_ERROR_NONE);
        }
    }
}

// 从真实捕获入口构造隐式非主流条件，验证子图主流延迟构建、当前层合并和双向位置映射。
void CloudV2CondHandleTest::CheckNonMainConditionFlattening(
    const rtCondTaskType_t type, const uint32_t branchCount, const bool nested, const bool cascadeBeforeCondition)
{
    if (cascadeBeforeCondition) {
        MOCKER(NeedCascadeExpandStream).stubs().will(invoke(NeedShortCaptureCascadeForRanges));
    }
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    rtStream_t mainStream = nullptr;
    rtStream_t nonMainStream = nullptr;
    ASSERT_EQ(rtStreamCreate(&mainStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&nonMainStream, 0), RT_ERROR_NONE);
    rtEvent_t forkEvent = nullptr;
    rtEvent_t joinEvent = nullptr;
    ASSERT_EQ(rtEventCreateExWithFlag(&forkEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&joinEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    void* data = nullptr;
    ASSERT_EQ(rtMalloc(&data, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);

    ASSERT_EQ(rtStreamBeginCapture(mainStream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecord(forkEvent, mainStream), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(nonMainStream, forkEvent), RT_ERROR_NONE);
    Stream* const mainCapture = rt_ut::UnwrapOrNull<Stream>(mainStream)->GetCaptureStream();
    Stream* const nonMainCapture = rt_ut::UnwrapOrNull<Stream>(nonMainStream)->GetCaptureStream();
    ASSERT_NE(nonMainCapture, nullptr);
    ASSERT_FALSE(StreamCapture::Get(nonMainCapture)->IsOrigCaptureStream());
    EXPECT_FALSE(nonMainCapture->HasConditionTasks());
    if (cascadeBeforeCondition) {
        for (uint32_t i = 0U; i < RANGE_TEST_CAPTURE_CASCADE_THRESHOLD; ++i) {
            ASSERT_EQ(rtMemsetAsync(data, 64U, 1U, 64U, nonMainStream), RT_ERROR_NONE);
        }
    }
    rtStreamCaptureStatus status;
    rtModel_t parentHandle = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(mainStream, &status, &parentHandle), RT_ERROR_NONE);
    auto* const parent = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentHandle));

    rtCondHandle_t condition = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(parentHandle, 0U, static_cast<rtCondHandleFlag_t>(0), &condition), RT_ERROR_NONE);
    std::vector<rtModel_t> children(branchCount, nullptr);
    rtCondTaskParams params = {};
    params.handle = condition;
    params.type = type;
    params.size = branchCount;
    params.modelRIArray = children.data();
    ASSERT_EQ(rtStreamAddCondTask(params, nonMainStream, 0U), RT_ERROR_NONE);
    ASSERT_EQ(parent->condHandleTaskMap_.size(), 1U);
    const auto& conditionKey = parent->condHandleTaskMap_.begin()->first;
    TaskInfo* const conditionTask =
        nonMainCapture->Device_()->GetTaskFactory()->GetTask(std::get<0>(conditionKey), std::get<1>(conditionKey));
    ASSERT_NE(conditionTask, nullptr);
    EXPECT_TRUE(conditionTask->stream->HasConditionTasks());
    EXPECT_EQ(conditionTask->stream->GetConditionTaskIds(), std::vector<uint16_t>({conditionTask->id}));
    if (cascadeBeforeCondition) {
        EXPECT_NE(conditionTask->stream, nonMainCapture);
        EXPECT_FALSE(nonMainCapture->HasConditionTasks());
    }
    EXPECT_FALSE(mainCapture->HasConditionTasks());
    EXPECT_FALSE(rt_ut::UnwrapOrNull<Stream>(nonMainStream)->HasConditionTasks());
    ASSERT_EQ(conditionTask->sqeNum, 1U);
    ASSERT_EQ(conditionTask->u.captureConditionTask.branchTargetCount, branchCount);
    ASSERT_NE(conditionTask->u.captureConditionTask.branchTargets, nullptr);

    std::vector<rtStream_t> childStreams;
    std::vector<Stream*> childCaptures;
    Stream* grandchildCapture = nullptr;
    for (uint32_t i = 0U; i < branchCount; ++i) {
        rtStream_t childStream = nullptr;
        ASSERT_EQ(rtStreamCreate(&childStream, 0), RT_ERROR_NONE);
        childStreams.push_back(childStream);
        auto* const child = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(children[i]));
        // 创建条件分支时已登记子模型身份，主流统一交给父条件所在流拼接。
        ASSERT_TRUE(child->IsSubCaptureModel());
        ASSERT_EQ(
            rtStreamBeginCaptureToModel(childStream, children[i], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
        childCaptures.push_back(rt_ut::UnwrapOrNull<Stream>(childStream)->GetCaptureStream());
        ASSERT_EQ(rtMemsetAsync(data, 64U, i + 1U, 64U, childStream), RT_ERROR_NONE);
        if (nested && (i == 0U)) {
            rtCondHandle_t innerCondition = nullptr;
            ASSERT_EQ(
                rtModelCondHandleCreate(children[i], 0U, static_cast<rtCondHandleFlag_t>(0), &innerCondition),
                RT_ERROR_NONE);
            rtModel_t grandchild = nullptr;
            rtCondTaskParams innerParams = {};
            innerParams.handle = innerCondition;
            innerParams.type = RT_COND_TASK_TYPE_IF;
            innerParams.size = 1U;
            innerParams.modelRIArray = &grandchild;
            ASSERT_EQ(rtStreamAddCondTask(innerParams, childStream, 0U), RT_ERROR_NONE);
            rtStream_t grandchildStream = nullptr;
            ASSERT_EQ(rtStreamCreate(&grandchildStream, 0), RT_ERROR_NONE);
            childStreams.push_back(grandchildStream);
            ASSERT_EQ(
                rtStreamBeginCaptureToModel(grandchildStream, grandchild, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL),
                RT_ERROR_NONE);
            grandchildCapture = rt_ut::UnwrapOrNull<Stream>(grandchildStream)->GetCaptureStream();
            ASSERT_EQ(rtMemsetAsync(data, 64U, 7U, 64U, grandchildStream), RT_ERROR_NONE);
            ASSERT_EQ(rtStreamEndCapture(grandchildStream, &grandchild), RT_ERROR_NONE);
        }
        rtModel_t result = nullptr;
        ASSERT_EQ(rtStreamEndCapture(childStream, &result), RT_ERROR_NONE);
        EXPECT_TRUE(child->GetLogicSqs().empty());
        EXPECT_FALSE(child->GetFlattenedMainRanges().empty());
        EXPECT_NE(childCaptures.back()->GetSqeBuffer(), nullptr);
        EXPECT_TRUE(child->GetHeadLogicSqs().empty()); // 被父条件消费的主流不再作为独立模型入口。
    }

    ASSERT_EQ(rtEventRecord(joinEvent, nonMainStream), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(mainStream, joinEvent), RT_ERROR_NONE);
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    ASSERT_EQ(rtStreamEndCapture(mainStream, &parentHandle), RT_ERROR_NONE);
    // 无深度溢出时仅保留主流和合并后的非主流两条 LogicSq，不再为分支主流重复建 SQ。
    ASSERT_EQ(parent->GetLogicSqs().size(), 2U);
    LogicSq* const nonMainSq = conditionTask->stream->GetLogicSqByPos(conditionTask->pos);
    ASSERT_NE(nonMainSq, nullptr);
    EXPECT_NE(mainCapture->GetLogicSqByPos(0U), nonMainSq);
    const auto& parentHeads = parent->GetHeadLogicSqs();
    ASSERT_EQ(parentHeads.size(), 2U);
    EXPECT_NE(std::find(parentHeads.begin(), parentHeads.end(), nonMainSq), parentHeads.end());
    EXPECT_NE(std::find(parentHeads.begin(), parentHeads.end(), mainCapture->GetLogicSqByPos(0U)), parentHeads.end());
    for (Stream* const childCapture : childCaptures) {
        EXPECT_EQ(childCapture->GetLogicSqByPos(0U), nonMainSq);
        const uint32_t hwPos = childCapture->GetHwPosByPos(0U);
        uint32_t sourceStreamId = UINT32_MAX;
        uint32_t sourcePos = UINT32_MAX;
        ASSERT_TRUE(nonMainSq->GetStreamIdAndPosByHwPos(hwPos, sourceStreamId, sourcePos));
        EXPECT_EQ(sourceStreamId, static_cast<uint32_t>(childCapture->Id_()));
        EXPECT_EQ(sourcePos, 0U);
    }
    if (nested) {
        ASSERT_NE(grandchildCapture, nullptr);
        EXPECT_EQ(grandchildCapture->GetLogicSqByPos(0U), nonMainSq);
    }
    EXPECT_NE(conditionTask->u.captureConditionTask.defaultTarget.taskId, UINT32_MAX);
    for (const StreamRange& range : parent->GetFlattenedMainRanges()) {
        EXPECT_EQ(range.streamId, static_cast<uint32_t>(mainCapture->Id_()));
    }

    ASSERT_EQ(rtModelDestroy(parentHandle), RT_ERROR_NONE);
    for (rtStream_t childStream : childStreams) {
        EXPECT_EQ(rtStreamDestroy(childStream), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtEventDestroy(forkEvent), RT_ERROR_NONE);
    EXPECT_EQ(rtEventDestroy(joinEvent), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(nonMainStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(mainStream), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(data), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, NonMainIfFlattensAndBuildsLogicSqAtParentEndCapture)
{
    CheckNonMainConditionFlattening(RT_COND_TASK_TYPE_IF, 2U);
}

TEST_F(CloudV2CondHandleTest, NonMainSwitchFlattensAndBuildsLogicSqAtParentEndCapture)
{
    CheckNonMainConditionFlattening(RT_COND_TASK_TYPE_SWITCH, 3U);
}

TEST_F(CloudV2CondHandleTest, NonMainWhileFlattensAndBuildsLogicSqAtParentEndCapture)
{
    CheckNonMainConditionFlattening(RT_COND_TASK_TYPE_WHILE, 1U);
}

TEST_F(CloudV2CondHandleTest, NonMainConditionConsumesPreparedNestedRanges)
{
    CheckNonMainConditionFlattening(RT_COND_TASK_TYPE_IF, 2U, true);
}

TEST_F(CloudV2CondHandleTest, NonMainConditionInCascadeSuccessorStillFlattens)
{
    CheckNonMainConditionFlattening(RT_COND_TASK_TYPE_IF, 2U, false, true);
}

TEST_F(CloudV2CondHandleTest, TaskQueriesHideConditionControlTasks)
{
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    void* data = nullptr;
    ASSERT_EQ(rtMalloc(&data, 256U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    const struct {
        rtCondTaskType_t type;
        uint32_t branches;
    } cases[] = {
        {RT_COND_TASK_TYPE_IF, 1U},
        {RT_COND_TASK_TYPE_IF, 2U},
        {RT_COND_TASK_TYPE_SWITCH, 3U},
        {RT_COND_TASK_TYPE_WHILE, 1U}};

    for (const auto& testCase : cases) {
        SCOPED_TRACE(::testing::Message() << "type=" << testCase.type << ", branches=" << testCase.branches);
        rtStream_t stream = nullptr;
        ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
        rtStreamCaptureStatus status = RT_STREAM_CAPTURE_STATUS_NONE;
        rtModel_t model = nullptr;
        ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
        rtCondHandle_t condition = nullptr;
        ASSERT_EQ(rtModelCondHandleCreate(model, 0U, static_cast<rtCondHandleFlag_t>(0), &condition), RT_ERROR_NONE);
        std::vector<rtModel_t> children(testCase.branches, nullptr);
        rtCondTaskParams params = {};
        params.handle = condition;
        params.type = testCase.type;
        params.size = testCase.branches;
        params.modelRIArray = children.data();
        ASSERT_EQ(rtStreamAddCondTask(params, stream, 0U), RT_ERROR_NONE);
        std::vector<rtStream_t> childStreams(testCase.branches, nullptr);
        for (uint32_t i = 0U; i < testCase.branches; ++i) {
            ASSERT_EQ(rtStreamCreate(&childStreams[i], 0), RT_ERROR_NONE);
            ASSERT_EQ(
                rtStreamBeginCaptureToModel(childStreams[i], children[i], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL),
                RT_ERROR_NONE);
            ASSERT_EQ(rtMemsetAsync(data, 256U, i + 1U, 256U, childStreams[i]), RT_ERROR_NONE);
            ASSERT_EQ(rtStreamEndCapture(childStreams[i], &children[i]), RT_ERROR_NONE);
        }
        ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);

        // 平铺改变物理布局，父模型及其流仍只对用户暴露一个 Condition。
        uint32_t streamCount = 0U;
        ASSERT_EQ(rtModelGetStreams(model, nullptr, &streamCount), RT_ERROR_NONE);
        ASSERT_EQ(streamCount, 1U);
        rtStream_t captureStream = nullptr;
        ASSERT_EQ(rtModelGetStreams(model, &captureStream, &streamCount), RT_ERROR_NONE);
        uint32_t count = 0U;
        ASSERT_EQ(rtModelGetTasks(model, nullptr, &count), RT_ERROR_NONE);
        EXPECT_EQ(count, 1U);
        rtTask_t tasks[8] = {};
        count = 8U;
        ASSERT_EQ(rtModelGetTasks(model, tasks, &count), RT_ERROR_NONE);
        EXPECT_EQ(count, 1U);
        rtTask_t conditionTask = tasks[0];
        rtTaskType type = RT_TASK_DEFAULT;
        ASSERT_EQ(rtTaskGetType(conditionTask, &type), RT_ERROR_NONE);
        EXPECT_EQ(type, RT_TASK_COND);
        ASSERT_EQ(rtStreamGetTasks(captureStream, nullptr, &count), RT_ERROR_NONE);
        EXPECT_EQ(count, 1U);
        count = 8U;
        ASSERT_EQ(rtStreamGetTasks(captureStream, tasks, &count), RT_ERROR_NONE);
        EXPECT_EQ(count, 1U);
        EXPECT_EQ(tasks[0], conditionTask);
        EXPECT_EQ(tasks[1], nullptr);

        // 隐藏的是辅助跳转和 PH，子模型自身的业务任务仍可查询。
        for (rtModel_t child : children) {
            ASSERT_EQ(rtModelGetTasks(child, nullptr, &count), RT_ERROR_NONE);
            EXPECT_EQ(count, 1U);
            count = 8U;
            ASSERT_EQ(rtModelGetTasks(child, tasks, &count), RT_ERROR_NONE);
            EXPECT_EQ(count, 1U);
            EXPECT_NE(tasks[0], conditionTask);
        }
        ASSERT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
        for (rtStream_t childStream : childStreams) {
            EXPECT_EQ(rtStreamDestroy(childStream), RT_ERROR_NONE);
        }
        EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtFree(data), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, ConditionTaskIdsFollowSubmissionOrderOnCaptureStream)
{
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    rtStream_t stream = nullptr;
    rtStream_t childStream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&childStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    Stream* const originalStream = rt_ut::UnwrapOrNull<Stream>(stream);
    Stream* const captureStream = originalStream->GetCaptureStream();
    ASSERT_NE(captureStream, nullptr);
    EXPECT_FALSE(captureStream->HasConditionTasks());

    rtStreamCaptureStatus status = RT_STREAM_CAPTURE_STATUS_NONE;
    rtModel_t parentModel = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &parentModel), RT_ERROR_NONE);
    std::vector<uint16_t> expectedTaskIds;
    for (uint32_t i = 0U; i < 2U; ++i) {
        rtCondHandle_t condition = nullptr;
        ASSERT_EQ(
            rtModelCondHandleCreate(parentModel, 0U, static_cast<rtCondHandleFlag_t>(0), &condition), RT_ERROR_NONE);
        rtModel_t childModel = nullptr;
        rtCondTaskParams params = {};
        params.handle = condition;
        params.type = RT_COND_TASK_TYPE_IF;
        params.size = 1U;
        params.modelRIArray = &childModel;
        ASSERT_EQ(rtStreamAddCondTask(params, stream, 0U), RT_ERROR_NONE);
        const auto& taskIds = captureStream->GetConditionTaskIds();
        ASSERT_EQ(taskIds.size(), i + 1U);
        TaskInfo* const task =
            captureStream->Device_()->GetTaskFactory()->GetTask(captureStream->Id_(), taskIds.back());
        ASSERT_NE(task, nullptr);
        EXPECT_EQ(task->type, TS_TASK_TYPE_CAPTURE_CONDITION);
        EXPECT_EQ(task->u.captureConditionTask.condHandle, rt_ut::UnwrapOrNull<CondHandle>(condition));
        expectedTaskIds.push_back(task->id);
        EXPECT_EQ(taskIds, expectedTaskIds);
        EXPECT_FALSE(originalStream->HasConditionTasks());
        ASSERT_EQ(
            rtStreamBeginCaptureToModel(childStream, childModel, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamEndCapture(childStream, &childModel), RT_ERROR_NONE);
    }

    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    ASSERT_EQ(rtStreamEndCapture(stream, &parentModel), RT_ERROR_NONE);
    EXPECT_TRUE(captureStream->HasConditionTasks());
    EXPECT_EQ(captureStream->GetConditionTaskIds(), expectedTaskIds);
    EXPECT_EQ(rtModelDestroy(parentModel), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(childStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE);
}

// 缩小捕获期扩流阈值，首个 Condition 放在首段最后一个槽位，控制组最多跨两段，最终布局仍使用正常深度。
void CloudV2CondHandleTest::CheckIndexedRangesAcrossCaptureCascade(
    const rtCondTaskType_t type, const uint32_t branchCount)
{
    MOCKER(NeedCascadeExpandStream).stubs().will(invoke(NeedShortCaptureCascadeForRanges));
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    void* data = nullptr;
    ASSERT_EQ(rtMalloc(&data, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    Stream* const mainHead = rt_ut::UnwrapOrNull<Stream>(stream)->GetCaptureStream();
    std::vector<Stream*> sourceHeads{mainHead};
    std::vector<rtStream_t> childStreams;
    rtStreamCaptureStatus status = RT_STREAM_CAPTURE_STATUS_NONE;
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    auto* const captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));

    for (uint32_t task = 0U; task < RANGE_TEST_CAPTURE_CASCADE_THRESHOLD - 1U; ++task) {
        ASSERT_EQ(rtMemsetAsync(data, 64U, 1U, 64U, stream), RT_ERROR_NONE);
    }
    // 同一父流链连续包含两个条件节点；普通前后缀不能漏掉，也不能重复加入已处理的控制任务。
    for (uint32_t index = 0U; index < 2U; ++index) {
        rtCondHandle_t condition = nullptr;
        ASSERT_EQ(rtModelCondHandleCreate(model, 0U, static_cast<rtCondHandleFlag_t>(0), &condition), RT_ERROR_NONE);
        std::vector<rtModel_t> children(branchCount, nullptr);
        rtCondTaskParams params = {};
        params.handle = condition;
        params.type = type;
        params.size = branchCount;
        params.modelRIArray = children.data();
        ASSERT_EQ(rtStreamAddCondTask(params, stream, 0U), RT_ERROR_NONE);

        // 在任何子图或父图 EndCapture 之前核对：引用已完整记录，且来自实际任务所属 Stream。
        TaskInfo* conditionTask = nullptr;
        for (const auto& entry : captureModel->GetCondHandleTaskMap()) {
            if (entry.second == rt_ut::UnwrapOrNull<CondHandle>(condition)) {
                conditionTask =
                    mainHead->Device_()->GetTaskFactory()->GetTask(std::get<0>(entry.first), std::get<1>(entry.first));
                break;
            }
        }
        ASSERT_NE(conditionTask, nullptr);
        Stream* const conditionSource = conditionTask->stream;
        const auto& conditionInfo = conditionTask->u.captureConditionTask;
        ASSERT_NE(conditionInfo.controlTaskRefs, nullptr);
        const uint32_t expectedControlCount = (type == RT_COND_TASK_TYPE_WHILE)                   ? 2U :
                                              (type == RT_COND_TASK_TYPE_IF && branchCount == 1U) ? 1U :
                                                                                                    branchCount + 1U;
        ASSERT_EQ(conditionInfo.controlTaskCount, expectedControlCount);
        std::vector<TaskInfo*> capturedControls;
        for (Stream* source = conditionSource; source != nullptr;) {
            Stream* const child = StreamCapture::Get(source)->GetChildCaptureStream();
            for (const uint16_t taskId : source->GetDelayRecycleTaskId()) {
                TaskInfo* const task = source->Device_()->GetTaskFactory()->GetTask(source->Id_(), taskId);
                ASSERT_NE(task, nullptr);
                if (((source == conditionSource) && (task->pos <= conditionTask->pos)) ||
                    ((task->type == TS_TASK_TYPE_STREAM_ACTIVE) && (task->u.streamactiveTask.activeStream == child))) {
                    continue;
                }
                capturedControls.push_back(task);
            }
            source = child;
        }
        ASSERT_EQ(capturedControls.size(), expectedControlCount);
        Stream* const phSource = capturedControls.back()->stream;
        ASSERT_TRUE(
            (phSource == conditionSource) ||
            (phSource == StreamCapture::Get(conditionSource)->GetChildCaptureStream()));
        for (uint32_t controlIndex = 0U; controlIndex < expectedControlCount; ++controlIndex) {
            TaskInfo* const controlTask = capturedControls[controlIndex];
            const auto& ref = conditionInfo.controlTaskRefs[controlIndex];
            EXPECT_EQ(ref.streamId, static_cast<uint32_t>(controlTask->stream->Id_()));
            EXPECT_EQ(ref.taskId, static_cast<uint32_t>(controlTask->id));
            const tsTaskType_t expectedType =
                (controlIndex + 1U == expectedControlCount) ? TS_TASK_TYPE_NOP :
                (type == RT_COND_TASK_TYPE_WHILE)           ? TS_TASK_TYPE_CAPTURE_CONDITION_JUMP_BACK :
                                                              TS_TASK_TYPE_CAPTURE_CONDITION_GOTO;
            EXPECT_EQ(controlTask->type, expectedType);
        }
        for (rtModel_t child : children) {
            rtStream_t childStream = nullptr;
            ASSERT_EQ(rtStreamCreate(&childStream, 0), RT_ERROR_NONE);
            childStreams.push_back(childStream);
            ASSERT_EQ(
                rtStreamBeginCaptureToModel(childStream, child, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
            sourceHeads.push_back(rt_ut::UnwrapOrNull<Stream>(childStream)->GetCaptureStream());
            for (uint32_t task = 0U; task < RANGE_TEST_CAPTURE_CASCADE_THRESHOLD + 1U; ++task) {
                ASSERT_EQ(rtMemsetAsync(data, 64U, 2U, 64U, childStream), RT_ERROR_NONE);
            }
            ASSERT_EQ(rtStreamEndCapture(childStream, &child), RT_ERROR_NONE);
        }
        for (uint32_t task = 0U; task < 3U; ++task) {
            ASSERT_EQ(rtMemsetAsync(data, 64U, 3U, 64U, stream), RT_ERROR_NONE);
        }
    }
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    ASSERT_EQ(captureModel->GetLogicSqs().size(), 1U);

    // 独立核对源任务覆盖：每个业务/控制 SQE 恰好出现一次，旧 Active 不出现，源任务相对顺序不变。
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> coverage;
    for (const StreamRange& range : captureModel->GetFlattenedMainRanges()) {
        for (uint32_t pos = range.beginPos; pos < range.beginPos + range.num; ++pos) {
            ++coverage[std::make_pair(range.streamId, pos)];
        }
    }
    uint32_t expectedSqeNum = 0U;
    uint32_t oldActiveCount = 0U;
    for (Stream* head : sourceHeads) {
        uint32_t previousEnd = 0U;
        for (Stream* source = head; source != nullptr;) {
            const StreamCapture* const capture = StreamCapture::Get(source);
            Stream* const child = capture->GetChildCaptureStream();
            for (uint16_t taskId : source->GetDelayRecycleTaskId()) {
                TaskInfo* const task = source->Device_()->GetTaskFactory()->GetTask(source->Id_(), taskId);
                ASSERT_NE(task, nullptr);
                const bool oldActive = (task->type == TS_TASK_TYPE_STREAM_ACTIVE) &&
                                       (task->u.streamactiveTask.activeStream == child) && (child != nullptr);
                const uint32_t sqeNum = GetSendSqeNum(task);
                for (uint32_t pos = task->pos; pos < task->pos + sqeNum; ++pos) {
                    EXPECT_EQ(coverage[std::make_pair(static_cast<uint32_t>(source->Id_()), pos)], oldActive ? 0U : 1U);
                }
                if (oldActive) {
                    EXPECT_TRUE(task->u.streamactiveTask.isFlattenedOut);
                    ++oldActiveCount;
                    continue;
                }
                EXPECT_EQ(source->GetLogicSqByPos(task->pos), captureModel->GetLogicSqs().front());
                const uint32_t hwPos = source->GetHwPosByPos(task->pos);
                EXPECT_GE(hwPos, previousEnd);
                previousEnd = hwPos + sqeNum;
                expectedSqeNum += sqeNum;
            }
            source = child;
        }
    }
    EXPECT_GT(oldActiveCount, sourceHeads.size());
    EXPECT_EQ(captureModel->GetLogicSqs().front()->GetSqeNum(), expectedSqeNum);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    for (rtStream_t childStream : childStreams) {
        EXPECT_EQ(rtStreamDestroy(childStream), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(data), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE);
}

TEST_F(CloudV2CondHandleTest, IndexedIfRangesAcrossCaptureCascade)
{
    CheckIndexedRangesAcrossCaptureCascade(RT_COND_TASK_TYPE_IF, 1U);
}

TEST_F(CloudV2CondHandleTest, IndexedIfElseRangesAcrossCaptureCascade)
{
    CheckIndexedRangesAcrossCaptureCascade(RT_COND_TASK_TYPE_IF, 2U);
}

TEST_F(CloudV2CondHandleTest, IndexedSwitchRangesAcrossCaptureCascade)
{
    CheckIndexedRangesAcrossCaptureCascade(RT_COND_TASK_TYPE_SWITCH, 5U);
}

TEST_F(CloudV2CondHandleTest, IndexedWhileRangesAcrossCaptureCascade)
{
    CheckIndexedRangesAcrossCaptureCascade(RT_COND_TASK_TYPE_WHILE, 1U);
}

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
        25.5F);
    ASSERT_EQ(debugRecords.size(), 5U);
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
    // 平铺后的回跳、占位和图结束通知属于父图；子图只保留捕获的写任务。
    EXPECT_EQ(debugRecords[2].args.taskType, "CAPTURE_CONDITION_JUMP_BACK");
    EXPECT_EQ(debugRecords[3].args.taskType, "NOP");
    EXPECT_EQ(debugRecords[4].args.taskType, "NOTIFY_RECORD");
    for (size_t i = 2U; i < debugRecords.size(); ++i) {
        EXPECT_EQ(debugRecords[i].args.modelId, debugModel->Id_());
        EXPECT_EQ(debugRecords[i].args.parentGraphId, MAX_UINT32_NUM);
    }
    const nlohmann::json childJson = nlohmann::json::parse(Stream::TraceEventToJson(debugRecords[1]));
    EXPECT_EQ(childJson["args"]["Parent model id"].get<uint32_t>(), debugModel->Id_());
    EXPECT_FLOAT_EQ(debugRecords[0].ts, 10.0F);
    EXPECT_FLOAT_EQ(debugRecords[0].dur, 9.5F);
    EXPECT_FLOAT_EQ(debugRecords[1].ts, 10.0F);
    EXPECT_EQ(debugRecords[1].args.modelId, rt_ut::UnwrapOrNull<Model>(subModels[0])->Id_());
    EXPECT_FLOAT_EQ(debugRecords[2].ts, 20.0F);
    EXPECT_FLOAT_EQ(debugRecords[3].ts, 30.0F);
    EXPECT_FLOAT_EQ(debugRecords[4].ts, 31.0F);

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
    // 空子图没有任务轨迹，后续占位及结束通知都在父图上。
    EXPECT_EQ(debugRecords[1].args.taskType, "NOP");
    EXPECT_EQ(debugRecords[2].args.taskType, "NOTIFY_RECORD");
    EXPECT_EQ(debugRecords[1].args.modelId, debugModel->Id_());
    EXPECT_EQ(debugRecords[1].args.parentGraphId, MAX_UINT32_NUM);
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
        36.0F);
    ASSERT_EQ(debugRecords.size(), switchSize + 3U);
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
    EXPECT_FLOAT_EQ(debugRecords[0].dur, 0.0F);
    // 三个空分支各有一个父图 GOTO，随后是公共占位和图结束通知。
    for (uint32_t i = 0U; i < switchSize; ++i) {
        EXPECT_EQ(debugRecords[i + 1U].args.taskType, "CAPTURE_CONDITION_GOTO");
        EXPECT_EQ(debugRecords[i + 1U].args.modelId, debugModel->Id_());
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].ts, 10.5F + 10.0F * i);
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].dur, 9.5F);
        EXPECT_EQ(debugRecords[i + 1U].args.parentGraphId, MAX_UINT32_NUM);
    }
    EXPECT_EQ(debugRecords[switchSize + 1U].args.taskType, "NOP");
    EXPECT_EQ(debugRecords.back().args.taskType, "NOTIFY_RECORD");
    EXPECT_FLOAT_EQ(debugRecords.back().ts, 41.5F);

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
    ASSERT_EQ(records.size(), 12U);
    EXPECT_FLOAT_EQ(duration, 76.5F);
    // 嵌套子图结束后回到 true 分支的占位，再经过父图 GOTO 和公共占位。
    const float expectedTs[] = {100.0F, 110.0F, 110.0F, 120.0F, 120.0F, 130.0F,
                                140.0F, 141.0F, 151.0F, 161.0F, 162.0F, 172.0F};
    const float expectedDur[] = {9.5F, 30.5F, 9.5F, 19.5F, 9.5F, 9.5F, 0.5F, 9.5F, 9.5F, 0.5F, 9.5F, 4.5F};
    const uint32_t expectedModels[] = {parentModel->Id_(), parentModel->Id_(), trueModel->Id_(),   trueModel->Id_(),
                                       nestedModel->Id_(), nestedModel->Id_(), trueModel->Id_(),   parentModel->Id_(),
                                       parentModel->Id_(), parentModel->Id_(), parentModel->Id_(), parentModel->Id_()};
    const uint32_t expectedParents[] = {MAX_UINT32_NUM,   MAX_UINT32_NUM,   parentModel->Id_(), parentModel->Id_(),
                                        trueModel->Id_(), trueModel->Id_(), parentModel->Id_(), MAX_UINT32_NUM,
                                        MAX_UINT32_NUM,   MAX_UINT32_NUM,   MAX_UINT32_NUM,     MAX_UINT32_NUM};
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
    EXPECT_EQ(records[6].args.taskType, "NOP");
    EXPECT_EQ(records[7].args.taskType, "CAPTURE_CONDITION_GOTO");
    EXPECT_EQ(records[8].args.taskType, "CAPTURE_CONDITION_GOTO");
    EXPECT_EQ(records[9].args.taskType, "NOP");
    EXPECT_EQ(records.back().args.taskType, "NOTIFY_RECORD");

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
    ASSERT_EQ(sortRecords.size(), 3U);
    const size_t streamRecordIndices[] = {0U, 2U, 4U};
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
    EXPECT_EQ(childTaskCount, 5U);

    const double largeStartTs = 100000001.5;
    std::vector<TraceEvent> largeRecords;
    EXPECT_DOUBLE_EQ(
        parentModel->StreamList_().front()->CollectTraceEventsForModelStm(
            largeRecords, parentModel->Id_(), largeStartTs, 0U),
        76.5);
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

    ASSERT_EQ(records.size(), 10U);
    EXPECT_DOUBLE_EQ(duration, 65.5);
    EXPECT_EQ(records[0].args.conditionalNodeType, "IF");
    EXPECT_EQ(records[0].args.conditionalNodeSize, 2U);
    // The two streams span 29.5 and 9.5; the condition takes MAX, not their sum.
    EXPECT_DOUBLE_EQ(records[0].ts, 10.0);
    EXPECT_DOUBLE_EQ(records[0].dur, 29.5);
    const double expectedTs[] = {10.0, 10.0, 20.0, 30.0, 10.0, 40.0, 50.0, 60.0, 61.0, 71.0};
    const double expectedDur[] = {29.5, 9.5, 9.5, 9.5, 9.5, 9.5, 9.5, 0.5, 9.5, 4.5};
    for (size_t i = 0U; i < records.size(); ++i) {
        EXPECT_DOUBLE_EQ(records[i].ts, expectedTs[i]);
        EXPECT_DOUBLE_EQ(records[i].dur, expectedDur[i]);
        EXPECT_EQ(records[i].args.modelId, (i >= 1U && i <= 4U) ? firstModel->Id_() : parentModel->Id_());
    }
    EXPECT_EQ(records[1].args.streamId, secondStream->Id_());
    EXPECT_EQ(records[4].args.streamId, firstStream->Id_());
    EXPECT_EQ(records[5].args.taskType, "CAPTURE_CONDITION_GOTO");
    EXPECT_EQ(records[6].args.taskType, "CAPTURE_CONDITION_GOTO");
    EXPECT_EQ(records[7].args.taskType, "NOP");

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
    ASSERT_EQ(taskRecords.size(), 10U);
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
    EXPECT_EQ(taskRecords[7]["args"]["Stream Id"].get<int32_t>(), secondStream->Id_());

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

    // 先检查回收前的引用交接，避免后台已完成 EndGraph wait 回收而使计数提前归零。
    auto* const device = static_cast<RawDevice*>(Runtime::Instance()->CurrentContext()->Device_());
    auto* const engine = static_cast<StarsEngine*>(device->Engine_());
    engine->DestroyRecycleThread();
    ScopeGuard restartRecycler([engine]() { engine->CreateRecycleThread(); });

    MOCKER(ModelSerialSchedPostProc).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(rtModelExecute(model, executeStream, 0), ACL_ERROR_RT_PARAM_INVALID);

    CaptureModel* const captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    ASSERT_NE(captureModel, nullptr);
    EXPECT_EQ(captureModel->refCount_, 1U);

    engine->CreateRecycleThread();
    restartRecycler.ReleaseGuard();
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

    // 本用例完全 mock SubmitTask，只模拟捕获计数触发扩流，不会生成真实源 SQE/入口位置映射。
    // 捕获结束可以成功，但没有最终 LogicSq 的模型应在执行资源检查时被拒绝。
    CaptureModel* captureMdl = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    EXPECT_TRUE(captureMdl->GetLogicSqs().empty());
    ret = rtModelExecute(model, streamExe, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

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
    // 源 Stream 列表为空时仍按实际 LogicSq 数量检查资源容量。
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

    model.logicSqs_.clear();
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelTest, BuildSqCqRejectsSourceStreamsWithoutLogicSqs)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    Stream exeStream(static_cast<Device*>(nullptr), 0U);
    exeStream.streamId_ = 1;
    exeStream.SetContext(ctx);
    model.streams_.push_back(&exeStream);
    MOCKER_CPP(&CaptureModel::BindJettyForUbdma).stubs().will(returnValue(RT_ERROR_NONE));

    // 登记了源 Stream 不等于存在最终执行队列，应在申请 SQ/CQ 前拦截。
    EXPECT_EQ(model.BuildSqCq(&exeStream), RT_ERROR_INVALID_VALUE);

    model.streams_.clear();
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
    managedSq->SetHwPosMapping(1U, 2U, 3U);
    EXPECT_EQ(manager.BindRtsqToLogicSq(4U, managedSq->Id_()), RT_ERROR_NONE);
    EXPECT_EQ(manager.GetStreamIdAndPosBySqIdAndHwPos(4U, 1U, streamId, pos), RT_ERROR_NONE);
    EXPECT_EQ(streamId, 2U);
    EXPECT_EQ(pos, 3U);
    manager.UnbindRtsqFromLogicSq(4U);
    EXPECT_EQ(manager.GetStreamIdAndPosBySqIdAndHwPos(4U, 1U, streamId, pos), RT_ERROR_NOT_FOUND);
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

TEST_F(CloudV2CaptureModelTest, ModelUpdateResetsSqeSendStateForRootAndSubModel)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel subModel;
    CaptureModel rootModel;
    subModel.context_ = context;
    rootModel.context_ = context;
    rootModel.cachedAllSubModels_.push_back(&subModel);
    LogicSqManage* const manager = context->Device_()->GetLogicSqManage();

    for (CaptureModel* model : {&rootModel, &subModel}) {
        model->SetSoftwareSqEnable();
        LogicSq* logicSq = nullptr;
        ASSERT_EQ(manager->CreateLogicSq(logicSq), RT_ERROR_NONE);
        model->logicSqs_.push_back(logicSq);
        model->SetIsSendSqe(true);
    }

    ASSERT_EQ(rootModel.Update(), RT_ERROR_NONE);
    EXPECT_FALSE(rootModel.IsSendSqe());
    EXPECT_FALSE(subModel.IsSendSqe());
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

TEST_F(CloudV2CaptureModelTest, CaptureStreamLeavesSqIdMemoryToLogicSq)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    Device* const dev = ctx->Device_();
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    Stream* source = nullptr;
    LogicSq* sq = nullptr;
    const ScopeGuard cleanup([&]() {
        if (sq != nullptr) {
            dev->GetLogicSqManage()->FreeLogicSq(sq->Id_());
        }
        if (source != nullptr) {
            source->SetModel(nullptr);
            (void)ctx->StreamDestroy(source, true);
        }
    });
    ASSERT_EQ(ctx->StreamCreate(0U, RT_STREAM_PERSISTENT, &source, nullptr, true), RT_ERROR_NONE);
    ASSERT_TRUE(source->IsSoftwareSqEnable());
    EXPECT_EQ(source->GetSqIdMemAddr(), 0UL);
    EXPECT_EQ(source->GetSqIdMemAddrByPos(0U), 0UL);
    ASSERT_EQ(dev->GetLogicSqManage()->CreateLogicSq(sq), RT_ERROR_NONE);
    EXPECT_NE(sq->GetSqIdMemAddr(), 0UL);
    EXPECT_EQ(source->GetSqIdMemAddr(), 0UL);
    source->SetModel(&model);
    source->SetPosToHwPos(0U, sq->Id_(), 0U);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    EXPECT_EQ(source->GetSqIdMemAddrByPos(0U), sq->GetSqIdMemAddr());

    TaskInfo task = {};
    task.stream = source;
    task.type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    task.sqeNum = 1U;
    RtStarsMemWaitValueInstrFcPara fcPara = {};
    InitFuncCallParaForMemWaitTask(&task, fcPara);
    EXPECT_EQ(fcPara.sqIdMemAddr, sq->GetSqIdMemAddr());
}

TEST_F(CloudV2CaptureModelTest, CaptureStreamRejectsMissingLogicSqPosition)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    CaptureModel model;
    model.context_ = context;
    model.SetSoftwareSqEnable();
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    Stream stream(context->Device_(), 0);
    stream.SetSoftWareSqEnable();
    stream.SetModel(&model);
    EXPECT_EQ(stream.GetSqIdByPos(17U), UINT32_MAX);
    EXPECT_EQ(stream.GetSqDepthByPos(17U), UINT32_MAX);
    stream.SetPosToHwPos(17U, UINT32_MAX, 0U);
    EXPECT_EQ(stream.GetSqIdByPos(17U), UINT32_MAX);
    EXPECT_EQ(stream.GetSqDepthByPos(17U), UINT32_MAX);
    stream.SetModel(nullptr);
}

TEST_F(CloudV2CaptureModelTest, LogicSqCounterAllocationFailureReleasesSqId)
{
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device, &Device::AllocSqIdMemAddr).stubs().will(returnValue(123UL));
    MOCKER_CPP_VIRTUAL(device, &Device::FreeSqIdMemAddr).expects(once()).with(eq(123UL));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    LogicSq sq(device);
    EXPECT_EQ(sq.SetUp(0U, 0U), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(sq.GetSqIdMemAddr(), 0UL);
    EXPECT_EQ(sq.GetExecutedTimesSvm(), nullptr);
    EXPECT_EQ(sq.hostSqeAddr_, nullptr);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(CloudV2CaptureModelTest, LogicSqCounterResetFailureRollsBackAllocations)
{
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device, &Device::AllocSqIdMemAddr).stubs().will(returnValue(123UL));
    MOCKER_CPP_VIRTUAL(device, &Device::FreeSqIdMemAddr).expects(once()).with(eq(123UL));
    uint16_t counter = 0U;
    void* address = &counter;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&address, sizeof(address)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemSetSync).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemFree)
        .expects(once())
        .with(eq(address))
        .will(returnValue(RT_ERROR_NONE));
    LogicSq sq(device);
    EXPECT_EQ(sq.SetUp(0U, 0U), RT_ERROR_DRV_ERR);
    EXPECT_EQ(sq.GetSqIdMemAddr(), 0UL);
    EXPECT_EQ(sq.GetExecutedTimesSvm(), nullptr);
    EXPECT_EQ(sq.hostSqeAddr_, nullptr);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(CloudV2CaptureModelTest, BuildLogicSqsReturnsPoolEntriesOnFailure)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    auto* const dev = static_cast<RawDevice*>(ctx->Device_());
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    BufferAllocator pool(sizeof(uint64_t), 2U, 2U, BufferAllocator::LINEAR);
    BufferAllocator* const savedPool = dev->sqIdMemAddrPool_;
    dev->sqIdMemAddrPool_ = &pool;
    std::vector<Stream*> sources;
    const size_t initialSqCount = dev->GetLogicSqManage()->logicSqIdToLogicSqMap_.size();
    const ScopeGuard cleanup([&]() {
        model.headStreams_.clear();
        model.headLogicSqs_.clear();
        for (LogicSq* const sq : model.GetLogicSqs()) {
            dev->GetLogicSqManage()->FreeLogicSq(sq->Id_());
        }
        model.GetLogicSqs().clear();
        for (Stream* const stream : sources) {
            (void)ctx->StreamDestroy(stream, true);
        }
        dev->sqIdMemAddrPool_ = savedPool;
    });
    for (uint32_t i = 0U; i < 3U; ++i) {
        Stream* source = nullptr;
        ASSERT_EQ(ctx->StreamCreate(0U, RT_STREAM_PERSISTENT, &source, nullptr, true), RT_ERROR_NONE);
        sources.push_back(source);
        source->SetBindFlag(true);
        rtError_t error = RT_ERROR_NONE;
        TaskInfo* const task = dev->GetTaskFactory()->Alloc(source, TS_TASK_TYPE_NOP, error);
        ASSERT_NE(task, nullptr);
        TaskCommonInfoInit(task);
        task->type = TS_TASK_TYPE_NOP;
        task->sqeNum = 1U;
        dev->GetTaskFactory()->SetSerialId(source, task);
        ASSERT_EQ(source->StarsAddTaskToStream(task, 1U), RT_ERROR_NONE);
        model.headStreams_.push_back(source);
    }

    EXPECT_EQ(model.BuildLogicSqs(), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_TRUE(model.GetLogicSqs().empty());
    EXPECT_TRUE(model.GetHeadLogicSqs().empty());
    EXPECT_EQ(dev->GetLogicSqManage()->logicSqIdToLogicSqMap_.size(), initialSqCount);
    // 构建失败后两个池条目都应归还。
    const uint64_t firstAddr = dev->AllocSqIdMemAddr();
    const uint64_t secondAddr = dev->AllocSqIdMemAddr();
    EXPECT_NE(firstAddr, 0UL);
    EXPECT_NE(secondAddr, 0UL);
    if (firstAddr != 0UL) {
        dev->FreeSqIdMemAddr(firstAddr);
    }
    if (secondAddr != 0UL) {
        dev->FreeSqIdMemAddr(secondAddr);
    }
}

TEST_F(CloudV2CaptureModelTest, HeadLogicSqsAreRegisteredWithBuiltSegments)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    Device* const dev = ctx->Device_();
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    Stream head(static_cast<Device*>(nullptr), 0U);
    head.device_ = dev;
    head.streamId_ = 30000;
    LogicSq* entry = nullptr;
    LogicSq* next = nullptr;
    LogicSq* parallel = nullptr;
    const ScopeGuard cleanup([&]() {
        model.headLogicSqs_.clear();
        model.logicSqs_.clear();
        model.headStreams_.clear();
        if (entry != nullptr) {
            dev->GetLogicSqManage()->FreeLogicSq(entry->Id_());
        }
        if (next != nullptr) {
            dev->GetLogicSqManage()->FreeLogicSq(next->Id_());
        }
        if (parallel != nullptr) {
            dev->GetLogicSqManage()->FreeLogicSq(parallel->Id_());
        }
        head.device_ = nullptr;
    });
    ASSERT_EQ(dev->GetLogicSqManage()->CreateLogicSq(entry), RT_ERROR_NONE);
    ASSERT_EQ(dev->GetLogicSqManage()->CreateLogicSq(next), RT_ERROR_NONE);
    ASSERT_EQ(dev->GetLogicSqManage()->CreateLogicSq(parallel), RT_ERROR_NONE);
    entry->SetStreamId(30000U);
    next->SetStreamId(30000U); // 两段旧载体相同，不能据此将后继段也标成入口。
    parallel->SetStreamId(30000U);
    entry->SetNextLogicSqId(next->Id_());
    // 最终布局包含两条独立执行链：entry -> next，以及 parallel；空 Range 无可执行 SQE。
    // 收尾时直接登记入口身份，不依赖模型列表顺序或源 Head Stream 的首任务位置。
    head.SetPosToHwPos(0U, next->Id_(), 5U);
    model.headStreams_ = {&head};
    BuildOneLogicSqEndProc(next, 10U, &model, false);
    BuildOneLogicSqEndProc(entry, 10U, &model, true);
    BuildOneLogicSqEndProc(parallel, 5U, &model, true);
    // 构建入口会跳过空 Range，不会为它调用收尾登记。
    ASSERT_EQ(BuildOneLogicSq({{30000U, 0U, 0U}}, &model, dev, true), RT_ERROR_NONE);
    const auto& heads = model.GetHeadLogicSqs();
    ASSERT_EQ(heads.size(), 2U);
    EXPECT_EQ(heads.front(), entry);
    EXPECT_EQ(heads.back(), parallel);

    // 后续消费只读取已登记入口，不访问 Head Stream 或源位置映射。
    head.ClearPosToHwPos();
    model.headStreams_.clear();
    ASSERT_EQ(heads.size(), 2U);
    EXPECT_EQ(heads[0], entry);
    EXPECT_EQ(heads[1], parallel);

    // FC 中应写入口 LogicSq 的资源，而非源流中的旧 SQ ID；后继段不能进入初始激活数组。
    entry->SetRtsqId(111U);
    next->SetRtsqId(112U);
    parallel->SetRtsqId(113U);
    TaskInfo task = {};
    task.stream = ctx->DefaultStream_();
    task.u.modelExecuteTaskInfo.model = &model;
    rtStarsModelExeFuncCallPara_t para = {};
    EXPECT_EQ(AllocFuncCallMemForModelExecuteTask(&task, para), RT_ERROR_NONE);
    EXPECT_EQ(para.headSqArrMax, 2U);
    EXPECT_EQ(para.streamSvmArrMax, 2U);
    ASSERT_NE(model.GetFuncCallHostMem(), nullptr);
    const uint64_t* const data = static_cast<const uint64_t*>(model.GetFuncCallHostMem());
    EXPECT_EQ(data[0], 111U);
    EXPECT_EQ(data[1], 113U);
    EXPECT_EQ(data[2], RtPtrToValue(entry->GetExecutedTimesSvm()));
    EXPECT_EQ(data[3], RtPtrToValue(parallel->GetExecutedTimesSvm()));
    EXPECT_EQ(FreeFuncCallHostMemAndSvmMem(&task), RT_ERROR_NONE);

    // Condition 的参数表也消费同一份入口集合：即使源 Head Stream 已清空，仍有两个入口。
    // next 是级联后继，空 Range 无业务 SQE，均不能进入激活表；另一个子模型没有独立入口。
    model.SetSupportDecouplingEnable();
    CaptureModel emptyChild;
    emptyChild.context_ = ctx;
    CondHandle condition(&model, static_cast<rtCondHandleFlag_t>(0));
    condition.SetCondType(RT_COND_TASK_TYPE_IF);
    condition.PushBackSubModel(&model);
    condition.PushBackSubModel(&emptyChild);
    TaskInfo conditionTask = {};
    conditionTask.stream = ctx->DefaultStream_();
    const ScopeGuard conditionCleanup([&]() {
        CaptureConditionTaskUnInit(&conditionTask);
        EXPECT_EQ(conditionTask.u.captureConditionTask.controlTaskRefs, nullptr);
        EXPECT_EQ(conditionTask.u.captureConditionTask.controlTaskCount, 0U);
        condition.GetSubCaptureModels().clear(); // 子模型为本例栈对象，不交由 CondHandle 销毁。
    });
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::MemCopySync)
        .stubs()
        .will(invoke(
            +[](Driver*, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t, bool,
                uint32_t) -> rtError_t {
                return (memcpy_s(dst, destMax, src, size) == EOK) ? RT_ERROR_NONE : RT_ERROR_SEC_HANDLE;
            }));
    ASSERT_EQ(CaptureConditionTaskInit(&conditionTask, &condition), RT_ERROR_NONE);
    ASSERT_EQ(conditionTask.u.captureConditionTask.controlTaskCount, 3U);
    ASSERT_NE(conditionTask.u.captureConditionTask.controlTaskRefs, nullptr);
    EXPECT_EQ(conditionTask.u.captureConditionTask.funCallMemSize, sizeof(RtStarsCaptureConditionDynamicFc));
    for (uint32_t i = 0U; i < conditionTask.u.captureConditionTask.controlTaskCount; ++i) {
        EXPECT_EQ(conditionTask.u.captureConditionTask.controlTaskRefs[i].streamId, UINT32_MAX);
        EXPECT_EQ(conditionTask.u.captureConditionTask.controlTaskRefs[i].taskId, UINT32_MAX);
    }
    EXPECT_EQ(ReConstructCaptureConditionTaskFc(&conditionTask, &condition), RT_ERROR_INVALID_VALUE);
    const auto& conditionInfo = conditionTask.u.captureConditionTask;
    ASSERT_NE(conditionInfo.modelSqCountArrSvmMem, nullptr);
    const uint64_t* const counts = static_cast<const uint64_t*>(conditionInfo.modelSqCountArrSvmMem);
    EXPECT_EQ(counts[0], 2U);
    EXPECT_EQ(counts[1], 0U);
    EXPECT_EQ(conditionInfo.headSqArrDataSvmMemSize, 2U * sizeof(uint64_t));
    EXPECT_EQ(conditionInfo.streamSvmDataSvmMemSize, 2U * sizeof(uint64_t));
    EXPECT_EQ(conditionInfo.transferTargetsSvmMemSize, 3U * sizeof(CaptureTransferTargetParam));
    const uint64_t* const sqIds = static_cast<const uint64_t*>(conditionInfo.headSqArrDataSvmMem);
    EXPECT_EQ(sqIds[0], 111U);
    EXPECT_EQ(sqIds[1], 113U);
    const uint64_t* const counters = static_cast<const uint64_t*>(conditionInfo.streamSvmDataSvmMem);
    EXPECT_EQ(counters[0], RtPtrToValue(entry->GetExecutedTimesSvm()));
    EXPECT_EQ(counters[1], RtPtrToValue(parallel->GetExecutedTimesSvm()));

    // 所有子模型都无独立入口时，仅分配一项存储占位，实际激活数量仍然为零。
    model.headLogicSqs_.clear();
    EXPECT_EQ(ReConstructCaptureConditionTaskFc(&conditionTask, &condition), RT_ERROR_INVALID_VALUE);
    const uint64_t* const emptyCounts = static_cast<const uint64_t*>(conditionInfo.modelSqCountArrSvmMem);
    EXPECT_EQ(emptyCounts[0], 0U);
    EXPECT_EQ(emptyCounts[1], 0U);
    EXPECT_EQ(conditionInfo.headSqArrDataSvmMemSize, sizeof(uint64_t));
    EXPECT_EQ(conditionInfo.streamSvmDataSvmMemSize, sizeof(uint64_t));
    EXPECT_EQ(*static_cast<const uint64_t*>(conditionInfo.headSqArrDataSvmMem), 0U);
    EXPECT_EQ(*static_cast<const uint64_t*>(conditionInfo.streamSvmDataSvmMem), 0U);
}

TEST_F(CloudV2CaptureModelTest, OrdinaryNonMainStreamPreservesCascadeOnUpdate)
{
    rtStream_t mainStream = nullptr;
    rtStream_t nonMainStream = nullptr;
    rtEvent_t forkEvent = nullptr;
    rtEvent_t joinEvent = nullptr;
    rtModel_t modelHandle = nullptr;
    void* data = nullptr;
    const ScopeGuard cleanup([&]() {
        if (modelHandle != nullptr) {
            (void)rtModelDestroy(modelHandle);
        }
        if (forkEvent != nullptr) {
            (void)rtEventDestroy(forkEvent);
        }
        if (joinEvent != nullptr) {
            (void)rtEventDestroy(joinEvent);
        }
        if (nonMainStream != nullptr) {
            (void)rtStreamDestroy(nonMainStream);
        }
        if (mainStream != nullptr) {
            (void)rtStreamDestroy(mainStream);
        }
        if (data != nullptr) {
            (void)rtFree(data);
        }
    });
    MOCKER_CPP(&Context::CreateNotify).stubs().will(invoke(StubCreateNotifyForCondHandle));
    MOCKER(NeedCascadeExpandStream).stubs().will(invoke(NeedShortCaptureCascadeForRanges));
    ASSERT_EQ(rtStreamCreate(&mainStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&nonMainStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&forkEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtEventCreateExWithFlag(&joinEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    ASSERT_EQ(rtMalloc(&data, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(mainStream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecord(forkEvent, mainStream), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(nonMainStream, forkEvent), RT_ERROR_NONE);
    Stream* const mainCapture = rt_ut::UnwrapOrNull<Stream>(mainStream)->GetCaptureStream();
    Stream* const nonMainCapture = rt_ut::UnwrapOrNull<Stream>(nonMainStream)->GetCaptureStream();
    ASSERT_NE(mainCapture, nullptr);
    ASSERT_NE(nonMainCapture, nullptr);
    for (uint32_t i = 0U; i < RANGE_TEST_CAPTURE_CASCADE_THRESHOLD + 4U; ++i) {
        ASSERT_EQ(rtMemsetAsync(data, 64U, 7U, 64U, nonMainStream), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtEventRecord(joinEvent, nonMainStream), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(mainStream, joinEvent), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(mainStream, &modelHandle), RT_ERROR_NONE);
    auto* const model = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(modelHandle));
    ASSERT_TRUE(model->condHandleTaskMap_.empty());

    std::vector<Stream*> sources{mainCapture};
    for (Stream* stream = nonMainCapture; stream != nullptr;) {
        sources.push_back(stream);
        stream = StreamCapture::Get(stream)->GetChildCaptureStream();
    }
    ASSERT_GT(sources.size(), 2U);
    // 两条独立链各自构建；每个旧源段独立生成 LogicSq，Update 后仍保留旧 Active。
    for (uint32_t rebuild = 0U; rebuild < 2U; ++rebuild) {
        ASSERT_EQ(model->GetLogicSqs().size(), sources.size());
        ASSERT_EQ(model->GetHeadLogicSqs().size(), 2U);
        EXPECT_EQ(model->logicSqActiveTaskStream_, nullptr);
        EXPECT_NE(mainCapture->GetLogicSqByPos(0U), nonMainCapture->GetLogicSqByPos(0U));
        for (Stream* const source : sources) {
            ASSERT_NE(source->GetSqeBuffer(), nullptr);
            LogicSq* const logicSq = source->GetLogicSqByPos(0U);
            ASSERT_NE(logicSq, nullptr);
            const bool isHead = (source == mainCapture) || (source == nonMainCapture);
            EXPECT_EQ(
                std::find(model->GetHeadLogicSqs().begin(), model->GetHeadLogicSqs().end(), logicSq) !=
                    model->GetHeadLogicSqs().end(),
                isHead);
            const uint32_t sourceSqeNum = source->GetDelayRecycleTaskSqeNum();
            ASSERT_GT(sourceSqeNum, 0U);
            EXPECT_EQ(logicSq->GetSqeNum(), sourceSqeNum);
            for (uint32_t pos = 0U; pos < sourceSqeNum; ++pos) {
                uint32_t logicSqId = UINT32_MAX;
                uint32_t hwPos = UINT32_MAX;
                ASSERT_TRUE(source->GetHwPosByPos(pos, logicSqId, hwPos));
                EXPECT_EQ(logicSqId, logicSq->Id_());
                EXPECT_EQ(hwPos, pos);
                uint32_t sourceId = UINT32_MAX;
                uint32_t sourcePos = UINT32_MAX;
                ASSERT_TRUE(logicSq->GetStreamIdAndPosByHwPos(hwPos, sourceId, sourcePos));
                EXPECT_EQ(sourceId, static_cast<uint32_t>(source->Id_()));
                EXPECT_EQ(sourcePos, pos);
            }
            Stream* const child = StreamCapture::Get(source)->GetChildCaptureStream();
            if (child != nullptr) {
                EXPECT_EQ(logicSq->GetNextLogicSqId(), child->GetLogicSqByPos(0U)->Id_());
                TaskInfo* const activeTask = source->Device_()->GetTaskFactory()->GetTask(
                    source->Id_(), static_cast<uint16_t>(source->GetLastTaskId()));
                ASSERT_NE(activeTask, nullptr);
                ASSERT_EQ(activeTask->type, TS_TASK_TYPE_STREAM_ACTIVE);
                EXPECT_FALSE(activeTask->u.streamactiveTask.isFlattenedOut);
            }
        }
        if (rebuild == 0U) {
            ASSERT_EQ(rtModelUpdate(modelHandle), RT_ERROR_NONE);
        }
    }
}

TEST_F(CloudV2CaptureModelTest, RootMainWithoutConditionPreservesCascadeOnUpdate)
{
    // 捕获期形成旧级联；根主流没有 Condition，应保留源分段和旧 Active，而非重新切段。
    MOCKER(NeedCascadeExpandStream).stubs().will(invoke(NeedShortCaptureCascadeForRanges));
    MOCKER_CPP(&CaptureModel::CreateLogicSqActiveTask).expects(never());
    rtStream_t stream = nullptr;
    rtModel_t modelHandle = nullptr;
    void* data = nullptr;
    const ScopeGuard cleanup([&]() {
        if (modelHandle != nullptr) {
            (void)rtModelDestroy(modelHandle);
        }
        if (stream != nullptr) {
            (void)rtStreamDestroy(stream);
        }
        if (data != nullptr) {
            (void)rtFree(data);
        }
    });
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtMalloc(&data, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    Stream* const captureStream = rt_ut::UnwrapOrNull<Stream>(stream)->GetCaptureStream();
    ASSERT_NE(captureStream, nullptr);
    for (uint32_t i = 0U; i < 12U; ++i) {
        ASSERT_EQ(rtMemsetAsync(data, 64U, 7U, 64U, stream), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    auto* const model = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(modelHandle));
    ASSERT_TRUE(model->IsSoftwareSqEnable());
    ASSERT_TRUE(model->condHandleTaskMap_.empty());
    std::vector<Stream*> sources;
    for (Stream* source = captureStream; source != nullptr;) {
        sources.push_back(source);
        source = StreamCapture::Get(source)->GetChildCaptureStream();
    }
    ASSERT_GT(sources.size(), 1U);

    // EndCapture 和每次 Update 都保留一对一布局、旧 Active 和双向映射，只登记首段为入口。
    for (uint32_t rebuild = 0U; rebuild < 3U; ++rebuild) {
        const auto& heads = model->GetHeadLogicSqs();
        ASSERT_EQ(model->GetLogicSqs().size(), sources.size());
        ASSERT_EQ(heads.size(), 1U);
        EXPECT_EQ(heads.front(), captureStream->GetLogicSqByPos(0U));
        EXPECT_NE(std::find(model->logicSqs_.begin(), model->logicSqs_.end(), heads.front()), model->logicSqs_.end());
        EXPECT_EQ(model->logicSqActiveTaskStream_, nullptr);
        const auto& ranges = model->GetFlattenedMainRanges();
        ASSERT_EQ(ranges.size(), sources.size());
        for (size_t index = 0U; index < sources.size(); ++index) {
            Stream* const source = sources[index];
            LogicSq* const logicSq = source->GetLogicSqByPos(0U);
            ASSERT_NE(logicSq, nullptr);
            const uint32_t sqeNum = source->GetDelayRecycleTaskSqeNum();
            EXPECT_EQ(ranges[index].streamId, static_cast<uint32_t>(source->Id_()));
            EXPECT_EQ(ranges[index].beginPos, 0U);
            EXPECT_EQ(ranges[index].num, sqeNum);
            EXPECT_EQ(logicSq->GetSqeNum(), sqeNum);
            ASSERT_NE(source->GetSqeBuffer(), nullptr);
            EXPECT_EQ(memcmp(logicSq->GetHostSqeAddr(), source->GetSqeBuffer(), sqeNum * SQE_SIZE_UNIT), 0);
            for (const uint16_t taskId : source->GetDelayRecycleTaskId()) {
                TaskInfo* const task = source->Device_()->GetTaskFactory()->GetTask(source->Id_(), taskId);
                ASSERT_NE(task, nullptr);
                uint32_t logicSqId = UINT32_MAX;
                uint32_t hwPos = UINT32_MAX;
                ASSERT_TRUE(source->GetHwPosByPos(task->pos, logicSqId, hwPos));
                EXPECT_EQ(logicSqId, logicSq->Id_());
                EXPECT_EQ(hwPos, task->pos);
                uint32_t sourceId = UINT32_MAX;
                uint32_t sourcePos = UINT32_MAX;
                ASSERT_TRUE(logicSq->GetStreamIdAndPosByHwPos(hwPos, sourceId, sourcePos));
                EXPECT_EQ(sourceId, static_cast<uint32_t>(source->Id_()));
                EXPECT_EQ(sourcePos, task->pos);
            }
            if (index + 1U < sources.size()) {
                EXPECT_EQ(logicSq->GetNextLogicSqId(), sources[index + 1U]->GetLogicSqByPos(0U)->Id_());
                TaskInfo* const activeTask = source->Device_()->GetTaskFactory()->GetTask(
                    source->Id_(), static_cast<uint16_t>(source->GetLastTaskId()));
                ASSERT_NE(activeTask, nullptr);
                ASSERT_EQ(activeTask->type, TS_TASK_TYPE_STREAM_ACTIVE);
                EXPECT_FALSE(activeTask->u.streamactiveTask.isFlattenedOut);
            }
        }
        if (rebuild < 2U) {
            ASSERT_EQ(rtModelUpdate(modelHandle), RT_ERROR_NONE);
        }
    }
}

void CloudV2CaptureModelTest::CheckFlattenedLogicSqBuild(
    const std::vector<std::vector<uint32_t>>& taskSqeNums, const std::vector<uint32_t>& expectedPayloads)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    Device* const dev = ctx->Device_();
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    std::vector<Stream*> sources;
    const ScopeGuard cleanup([&]() {
        model.ReleaseLogicSqActiveTaskStream();
        model.headLogicSqs_.clear();
        for (LogicSq* const sq : model.GetLogicSqs()) {
            dev->GetLogicSqManage()->FreeLogicSq(sq->Id_());
        }
        model.GetLogicSqs().clear();
        for (Stream* const source : sources) {
            (void)ctx->StreamDestroy(source, true);
        }
    });
    const uint32_t reserve = MODEL_STREAM_RESERVED_SQE_NUM + dev->GetDevProperties().expandStreamRsvTaskNum;
    constexpr uint32_t threshold = 4U;
    MOCKER_CPP(&LogicSq::GetLogicSqDepth).stubs().will(returnValue(reserve + threshold));
    MOCKER(GetSendSqeNum).stubs().will(invoke(+[](TaskInfo* task) { return static_cast<uint32_t>(task->sqeNum); }));

    std::vector<StreamRange> ranges{{UINT32_MAX, 0U, 0U}};
    std::vector<TaskInfo*> expectedTasks;
    std::vector<uint8_t> expectedSqes;
    uint8_t pattern = 1U;
    for (const auto& sourceTaskSqeNums : taskSqeNums) {
        Stream* source = nullptr;
        ASSERT_EQ(ctx->StreamCreate(0U, RT_STREAM_PERSISTENT, &source, nullptr, true), RT_ERROR_NONE);
        sources.push_back(source);
        source->SetBindFlag(true);
        uint32_t sqeNum = 0U;
        for (const uint32_t taskSqeNum : sourceTaskSqeNums) {
            rtError_t error = RT_ERROR_NONE;
            TaskInfo* const task = dev->GetTaskFactory()->Alloc(source, TS_TASK_TYPE_NOP, error);
            ASSERT_NE(task, nullptr);
            TaskCommonInfoInit(task);
            task->type = TS_TASK_TYPE_NOP;
            task->sqeNum = taskSqeNum;
            dev->GetTaskFactory()->SetSerialId(source, task);
            ASSERT_EQ(source->StarsAddTaskToStream(task, taskSqeNum), RT_ERROR_NONE);
            expectedTasks.insert(expectedTasks.end(), taskSqeNum, task);
            sqeNum += taskSqeNum;
        }
        ASSERT_NE(source->GetSqeBuffer(), nullptr);
        for (uint32_t pos = 0U; pos < sqeNum; ++pos) {
            ASSERT_EQ(
                memset_s(source->GetSqeBuffer() + pos * SQE_SIZE_UNIT, SQE_SIZE_UNIT, pattern, SQE_SIZE_UNIT), EOK);
            expectedSqes.insert(expectedSqes.end(), SQE_SIZE_UNIT, pattern++);
        }
        ranges.push_back({static_cast<uint32_t>(source->Id_()), 0U, sqeNum});
        ranges.push_back({UINT32_MAX, 0U, 0U});
    }

    ASSERT_EQ(BuildOneLogicSq(ranges, &model, dev, true), RT_ERROR_NONE);
    ASSERT_EQ(model.GetLogicSqs().size(), expectedPayloads.size());
    const std::vector<LogicSq*> logicSqs(model.GetLogicSqs().begin(), model.GetLogicSqs().end());
    ASSERT_EQ(model.GetHeadLogicSqs().size(), 1U);
    EXPECT_EQ(model.GetHeadLogicSqs().front(), model.GetLogicSqs().front());
    size_t copied = 0U;
    for (size_t index = 0U; index < expectedPayloads.size(); ++index) {
        LogicSq* const sq = logicSqs[index];
        const uint32_t payload = expectedPayloads[index];
        const bool hasNext = index + 1U < expectedPayloads.size();
        EXPECT_EQ(sq->GetSqeNum(), payload + static_cast<uint32_t>(hasNext));
        ASSERT_LT(copied, expectedTasks.size());
        // 平铺 SQ 可包含多个源流，源流身份由每个 SQE 的映射提供。
        EXPECT_EQ(sq->GetStreamId(), UINT32_MAX);
        EXPECT_EQ(
            memcmp(sq->GetHostSqeAddr(), expectedSqes.data() + copied * SQE_SIZE_UNIT, payload * SQE_SIZE_UNIT), 0);
        for (uint32_t hwPos = 0U; hwPos < payload; ++hwPos) {
            ASSERT_LT(copied + hwPos, expectedTasks.size());
            TaskInfo* const task = expectedTasks[copied + hwPos];
            uint32_t sourceId = UINT32_MAX;
            uint32_t sourcePos = UINT32_MAX;
            ASSERT_TRUE(sq->GetStreamIdAndPosByHwPos(hwPos, sourceId, sourcePos));
            EXPECT_EQ(sourceId, static_cast<uint32_t>(task->stream->Id_()));
            uint32_t mappedSqId = UINT32_MAX;
            uint32_t mappedHwPos = UINT32_MAX;
            ASSERT_TRUE(task->stream->GetHwPosByPos(sourcePos, mappedSqId, mappedHwPos));
            EXPECT_EQ(mappedSqId, sq->Id_());
            EXPECT_EQ(mappedHwPos, hwPos);
            uint32_t logicSqId = UINT32_MAX;
            uint32_t taskHwPos = UINT32_MAX;
            ASSERT_TRUE(task->stream->GetHwPosByPos(task->pos, logicSqId, taskHwPos));
            EXPECT_EQ(logicSqId, sq->Id_());
            EXPECT_LE(taskHwPos, hwPos);
            EXPECT_LE(taskHwPos + task->sqeNum, payload);
            EXPECT_EQ(sourcePos, task->pos + hwPos - taskHwPos);
        }
        if (hasNext) {
            LogicSq* const next = logicSqs[index + 1U];
            EXPECT_EQ(sq->GetNextLogicSqId(), next->Id_());
            ASSERT_NE(model.logicSqActiveTaskStream_, nullptr);
            uint32_t streamId = UINT32_MAX;
            uint32_t pos = UINT32_MAX;
            ASSERT_TRUE(sq->GetStreamIdAndPosByHwPos(payload, streamId, pos));
            EXPECT_EQ(streamId, static_cast<uint32_t>(model.logicSqActiveTaskStream_->Id_()));
            uint32_t taskId = UINT32_MAX;
            ASSERT_EQ(model.logicSqActiveTaskStream_->GetTaskIdByPos(pos, taskId), RT_ERROR_NONE);
            TaskInfo* const active = dev->GetTaskFactory()->GetTask(static_cast<int32_t>(streamId), taskId);
            ASSERT_NE(active, nullptr);
            EXPECT_EQ(active->type, TS_TASK_TYPE_STREAM_ACTIVE);
            EXPECT_EQ(active->u.streamactiveTask.activeLogicSqId, next->Id_());
        } else {
            EXPECT_FALSE(sq->HasActiveSqe());
        }
        copied += payload;
    }
    EXPECT_EQ(copied, expectedTasks.size());
    if (expectedPayloads.size() == 1U) {
        EXPECT_EQ(model.logicSqActiveTaskStream_, nullptr);
    } else {
        EXPECT_EQ(model.logicSqActiveTaskStream_->GetDelayRecycleTaskId().size(), expectedPayloads.size() - 1U);
    }
}

TEST_F(CloudV2CaptureModelTest, FlattenedFinalThresholdDoesNotCreateEmptyCascade)
{
    CheckFlattenedLogicSqBuild({{1U, 1U, 1U, 1U}}, {4U});
}

TEST_F(CloudV2CaptureModelTest, CascadeActiveStreamOwnedAndRestoredByCaptureModel)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    Device* const dev = ctx->Device_();
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    const size_t contextStreamCount = ctx->StreamList_().size();
    LogicSq* current = nullptr;
    LogicSq* next = nullptr;
    ASSERT_EQ(dev->GetLogicSqManage()->CreateLogicSq(current), RT_ERROR_NONE);
    model.logicSqs_.push_back(current);
    ASSERT_EQ(dev->GetLogicSqManage()->CreateLogicSq(next), RT_ERROR_NONE);
    model.logicSqs_.push_back(next);

    ASSERT_EQ(model.CreateLogicSqActiveTask(current, next, 0U), RT_ERROR_NONE);
    Stream* const activeStream = model.logicSqActiveTaskStream_;
    ASSERT_NE(activeStream, nullptr);
    EXPECT_EQ(activeStream->Model_(), &model);
    EXPECT_TRUE(activeStream->IsSoftwareSqEnable());
    EXPECT_TRUE(activeStream->GetBindFlag());
    EXPECT_EQ(activeStream->GetSqId(), UINT32_MAX);
    EXPECT_EQ(ctx->StreamList_().size(), contextStreamCount);
    const auto contextStreams = ctx->StreamList_();
    EXPECT_EQ(std::find(contextStreams.begin(), contextStreams.end(), activeStream), contextStreams.end());
    EXPECT_TRUE(model.StreamList_().empty());

    // Context 恢复不应触及专用流，捕获模型通过软件流恢复入口处理它。
    MOCKER_CPP(&Stream::RestoreForSoftwareSq).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(ctx->StreamsRestore(), RT_ERROR_NONE);
    EXPECT_EQ(model.RestoreForSoftwareSqForOneModels(dev), RT_ERROR_NONE);
    model.ReleaseLogicSqActiveTaskStream();
    EXPECT_EQ(model.logicSqActiveTaskStream_, nullptr);
    EXPECT_TRUE(model.streamActiveTaskList_.empty());
    EXPECT_EQ(ctx->StreamList_().size(), contextStreamCount);
}

TEST_F(CloudV2CaptureModelTest, CascadeActiveStreamSetupFailureLeavesNoOwner)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    CaptureModel model;
    model.context_ = ctx;
    const size_t contextStreamCount = ctx->StreamList_().size();
    LogicSq current(ctx->Device_());
    LogicSq next(ctx->Device_());
    MOCKER_CPP(&Stream::AllocExecutedTimesSvm).expects(once()).will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    EXPECT_EQ(model.CreateLogicSqActiveTask(&current, &next, 0U), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(model.logicSqActiveTaskStream_, nullptr);
    EXPECT_TRUE(model.streamActiveTaskList_.empty());
    EXPECT_EQ(ctx->StreamList_().size(), contextStreamCount);
}

TEST_F(CloudV2CaptureModelTest, FlattenedCascadeAtNextRangeUsesActualSource)
{
    CheckFlattenedLogicSqBuild({{1U, 1U, 1U, 1U}, {1U, 1U}}, {4U, 2U});
}

TEST_F(CloudV2CaptureModelTest, FlattenedCascadeKeepsMultiSqeTaskTogether)
{
    CheckFlattenedLogicSqBuild({{1U, 1U, 3U, 1U, 1U, 1U, 1U}}, {5U, 4U});
}

TEST_F(CloudV2CaptureModelTest, FlattenedRangesShareLogicSqUntilThreshold)
{
    CheckFlattenedLogicSqBuild({{1U, 1U}, {1U, 1U, 1U, 1U}}, {4U, 2U});
}

TEST_F(CloudV2CaptureModelTest, RdmaSinkKeepsModelCounterAfterFlattenAndUpdate)
{
    Device* const dev = Runtime::Instance()->CurrentContext()->Device_();
    const uint32_t pcieBar = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(pcieBar), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_ACLGRAPH_COND_OP))
        .will(returnValue(true));
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    const uint32_t testDepth = MODEL_STREAM_RESERVED_SQE_NUM + dev->GetDevProperties().expandStreamRsvTaskNum + 2U;
    MOCKER_CPP(&LogicSq::GetLogicSqDepth).stubs().will(returnValue(testDepth));
    MOCKER_CPP(&CaptureModel::CreateLogicSqActiveTask).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = nullptr;
    rtStream_t childStream = nullptr;
    rtModel_t modelHandle = nullptr;
    const ScopeGuard cleanup([&modelHandle, &stream, &childStream]() {
        if (modelHandle != nullptr) {
            (void)rtModelDestroy(modelHandle);
        }
        if (stream != nullptr) {
            (void)rtStreamDestroy(stream);
        }
        if (childStream != nullptr) {
            (void)rtStreamDestroy(childStream);
        }
    });
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    Stream* const source = rt_ut::UnwrapOrNull<Stream>(stream)->GetCaptureStream();
    ASSERT_NE(source, nullptr);
    Model* const sourceModel = source->Model_();
    ASSERT_NE(sourceModel, nullptr);
    ASSERT_NE(sourceModel->GetExecutedTimesSvm(), nullptr);
    const uint64_t modelCounter = RtPtrToValue(sourceModel->GetExecutedTimesSvm());
    rtRdmaDbIndex_t dbIndex = {};
    rtRdmaDbInfo_t dbInfo = {};
    dbIndex.dbIndexStars.sqDepthBitWidth = 6U;
    dbInfo.cmd.sqProducerIdx = 5U;
    ASSERT_EQ(RdmaDbSend(dbIndex.value, dbInfo.value, source), RT_ERROR_NONE);
    ASSERT_EQ(RdmaDbSend(dbIndex.value, dbInfo.value, source), RT_ERROR_NONE);
    ASSERT_EQ(source->GetDelayRecycleTaskSqeNum(), 4U);
    const auto* const initialSqe = reinterpret_cast<const rtStarsSqe_t*>(source->GetSqeBuffer());
    EXPECT_EQ(initialSqe[0].rdmaSinkSqe1.lhu.immdAddrLow, modelCounter & MASK_32_BIT);
    EXPECT_EQ(initialSqe[0].rdmaSinkSqe1.lhu.immdAddrHigh, modelCounter >> UINT32_BIT_NUM);
    // 最新基线仅对含条件任务的执行链重新平铺；追加空 IF 保留前面两对 RDMA 的源位置。
    rtStreamCaptureStatus status = RT_STREAM_CAPTURE_STATUS_NONE;
    rtModel_t captureModel = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &captureModel), RT_ERROR_NONE);
    rtCondHandle_t condition = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(captureModel, 0U, static_cast<rtCondHandleFlag_t>(0), &condition), RT_ERROR_NONE);
    rtModel_t childModel = nullptr;
    rtCondTaskParams params = {};
    params.handle = condition;
    params.type = RT_COND_TASK_TYPE_IF;
    params.size = 1U;
    params.modelRIArray = &childModel;
    ASSERT_EQ(rtStreamAddCondTask(params, stream, 0U), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&childStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCaptureToModel(childStream, childModel, RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(childStream, &childModel), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &modelHandle), RT_ERROR_NONE);
    auto* const model = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(modelHandle));
    MOCKER_CPP(&Model::SendSqe).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::BindSqCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::BindStreamToModel).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::ConfigLogicSqTail).stubs().will(returnValue(RT_ERROR_NONE));
    for (uint32_t rebuild = 0U; rebuild < 2U; ++rebuild) {
        ASSERT_EQ(model->BindSqCqAndSendSqe(), RT_ERROR_NONE);
        // EndCapture 还会追加收尾任务；这里只约束两对 RDMA 所在的执行段。
        ASSERT_GE(model->GetLogicSqs().size(), 2U);
        EXPECT_NE(source->GetLogicSqByPos(0U), source->GetLogicSqByPos(2U));
        for (uint32_t pos : {0U, 2U}) {
            LogicSq* const logicSq = source->GetLogicSqByPos(pos);
            ASSERT_NE(logicSq, nullptr);
            EXPECT_EQ(source->GetLogicSqByPos(pos + 1U), logicSq);
            uint32_t logicSqId = UINT32_MAX;
            uint32_t hwPos = UINT32_MAX;
            ASSERT_TRUE(source->GetHwPosByPos(pos, logicSqId, hwPos));
            const auto* const sqes = reinterpret_cast<const rtStarsSqe_t*>(logicSq->GetHostSqeAddr());
            const auto& first = sqes[hwPos].rdmaSinkSqe1;
            const auto& second = sqes[hwPos + 1U].rdmaSinkSqe2;
            EXPECT_NE(RtPtrToValue(logicSq->GetExecutedTimesSvm()), modelCounter);
            EXPECT_EQ(first.lhu.immdAddrLow, modelCounter & MASK_32_BIT);
            EXPECT_EQ(first.lhu.immdAddrHigh, modelCounter >> UINT32_BIT_NUM);
            EXPECT_EQ(first.slli1.shamt, 6U);
            EXPECT_EQ(first.addi.immd, 5U);
            EXPECT_EQ(first.sqeHeader.l1_lock, 1U);
            EXPECT_EQ(first.sqeHeader.l1_unlock, 0U);
            EXPECT_EQ(first.csc, 1U);
            EXPECT_EQ(second.sqeHeader.l1_lock, 0U);
            EXPECT_EQ(second.sqeHeader.l1_unlock, 1U);
            EXPECT_EQ(second.csc, 0U);
            EXPECT_EQ(CopySqeSegment(logicSq, hwPos, source, pos, 2U), RT_ERROR_NONE);
            EXPECT_EQ(first.lhu.immdAddrLow, modelCounter & MASK_32_BIT);
            EXPECT_EQ(first.lhu.immdAddrHigh, modelCounter >> UINT32_BIT_NUM);
            ASSERT_EQ(model->BindSqCqAndSendSqe(), RT_ERROR_NONE);
            EXPECT_EQ(first.lhu.immdAddrLow, modelCounter & MASK_32_BIT);
            EXPECT_EQ(first.lhu.immdAddrHigh, modelCounter >> UINT32_BIT_NUM);
        }
        if (rebuild == 0U) {
            ASSERT_EQ(rtModelUpdate(modelHandle), RT_ERROR_NONE);
        }
    }
}

TEST_F(CloudV2CaptureModelTest, LoadCompleteKeepsStreamTailForNonSoftwareSq)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    Device* const dev = ctx->Device_();
    Stream* const source = ctx->DefaultStream_();
    CaptureModel model;
    model.context_ = ctx;
    model.streams_.push_back(source);
    auto* const rawDevice = static_cast<RawDevice*>(dev);
    const uint32_t featureIndex =
        static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_MODEL_STREAM_LOAD_COMPLETE_TO_RTSQ);
    const bool oldFeature = rawDevice->featureSet_[featureIndex];
    rawDevice->featureSet_[featureIndex] = true;
    const ScopeGuard cleanup([&]() {
        model.streams_.clear();
        rawDevice->featureSet_[featureIndex] = oldFeature;
    });
    EXPECT_FALSE(model.IsSoftwareSqEnable());
    MOCKER_CPP_VIRTUAL(source, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::GetSqTail)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(source->GetSqId()), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    EXPECT_EQ(model.LoadCompleteByStreamPostp(source), RT_ERROR_NONE);
    EXPECT_TRUE(model.IsModelLoadComplete());
}

TEST_F(CloudV2CaptureModelTest, LoadCompleteSyncFailureKeepsLoadingState)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    Device* const dev = ctx->Device_();
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    model.SetFirstExecute(false);
    Stream* const source = ctx->DefaultStream_();
    MOCKER_CPP_VIRTUAL(source, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::GetSqTail).expects(never());
    EXPECT_EQ(model.LoadCompleteByStreamPostp(source), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_FALSE(model.IsModelLoadComplete());
    EXPECT_FALSE(model.GetFirstExecute());
}

TEST_F(CloudV2CaptureModelTest, LogicSqTracksCqThroughBindUnbindAndRestore)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    Device* const dev = ctx->Device_();
    CaptureModel model;
    model.context_ = ctx;
    model.SetSoftwareSqEnable();
    LogicSq* logicSq = nullptr;
    const ScopeGuard cleanup([&]() {
        model.logicSqs_.clear();
        model.sqCqNum_ = 0U;
        DELETE_A(model.sqCqArray_);
        if (logicSq != nullptr) {
            dev->GetLogicSqManage()->FreeLogicSq(logicSq->Id_());
        }
    });
    ASSERT_EQ(dev->GetLogicSqManage()->CreateLogicSq(logicSq), RT_ERROR_NONE);
    EXPECT_EQ(logicSq->GetCqId(), UINT32_MAX);
    logicSq->SetStreamId(static_cast<uint32_t>(ctx->DefaultStream_()->Id_()));
    model.logicSqs_.push_back(logicSq);
    model.sqCqArray_ = new rtDeviceSqCqInfo_t[1U]{{111U, 222U, 0ULL}};
    model.sqCqNum_ = 1U;
    MOCKER_CPP(&Stream::UpdateSqCq).stubs();
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::GetSqRegVirtualAddrBySqid).stubs().will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(model.BindSqCq(), RT_ERROR_NONE);
    EXPECT_EQ(logicSq->GetRtsqId(), 111U);
    EXPECT_EQ(logicSq->GetCqId(), 222U);
    EXPECT_EQ(model.UnBindSqCq(), RT_ERROR_NONE);
    EXPECT_EQ(logicSq->GetRtsqId(), UINT16_MAX);
    EXPECT_EQ(logicSq->GetCqId(), UINT32_MAX);

    logicSq->SetCqId(333U);
    EXPECT_EQ(model.RestoreForSoftwareSqForOneModels(dev), RT_ERROR_NONE);
    EXPECT_EQ(logicSq->GetCqId(), UINT32_MAX);
}
