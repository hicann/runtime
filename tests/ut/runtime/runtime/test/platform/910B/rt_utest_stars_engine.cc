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
#include "base.hpp"
#include "securec.h"
#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "npu_driver.hpp"
#define private public
#define protected public
#include "engine.hpp"
#include "stars_engine.hpp"
#include "runtime.hpp"
#include "event.hpp"
#include "logger.hpp"
#include "raw_device.hpp"
#include "aicpu_timeout_control.h"
#include "profiling_task.h"
#include "maintenance_task.h"
#undef private
#undef protected
#include "scheduler.hpp"
#include "stars.hpp"
#include "davinci_kernel_task.h"
#include "davinci_multiple_task.h"
#include "hwts.hpp"
#include "npu_driver.hpp"
#include "context.hpp"
#include "device/device_error_proc.hpp"
#include "stream_sqcq_manage.hpp"
#include "task_submit.hpp"
#include <map>
#include <utility> // For std::pair and std::make_pair.
#include "rt_stars_define.h"
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "task_res.hpp"
#include "task_execute_time.h"
#include "model.hpp"
#include "capture_model.hpp"
#include "rt_utest_stub.h"
#include "../../common/scoped_log_level.hpp"
#include "stub_task.hpp"
#include "task.hpp"
#include "model_execute_task.h"
#include "event_task.h"
#include "runtime_dump_task.h"
#include "stream_task.h"
#include "osal.hpp"
#include "../../task_test_helper.h"
#include <cstdlib>
#include <string>
#include <unistd.h>
#include "logic_sq.hpp"
#include "cq_adapter.hpp"

using namespace testing;
using namespace cce::runtime;

namespace cce {
namespace runtime {
namespace {
constexpr uint32_t TS_SDMA_STATUS_DDRC_ERROR = 0x8U;
constexpr uint32_t TS_SDMA_STATUS_LINK_ERROR = 0x9U;
constexpr uint32_t TS_SDMA_STATUS_POISON_ERROR = 0xAU;

class ScopedMonitorPause {
public:
    explicit ScopedMonitorPause(StarsEngine* engine)
        : engine_(engine),
          wasRunning_(engine->monitorThread_ != nullptr && engine->monitorThreadRunFlag_.load()),
          wasMonitoring_(engine->monitorIsRunning_)
    {
        // The synchronous CQ tests share heartbeat hooks with the real monitor.
        if (engine_->monitorThread_ != nullptr) {
            engine_->monitorThreadRunFlag_ = false;
            engine_->monitorThread_->Join();
        }
    }

    ~ScopedMonitorPause()
    {
        // Also remove the hooks before restarting on early returns or exceptions.
        GlobalMockObject::reset();
        if (wasRunning_) {
            engine_->monitorIsRunning_ = wasMonitoring_;
            engine_->monitorThreadRunFlag_ = true;
            const int32_t error = engine_->monitorThread_->Start();
            if (error != EN_OK) {
                engine_->monitorThreadRunFlag_ = false;
                engine_->monitorIsRunning_ = false;
            }
            EXPECT_EQ(error, EN_OK);
        }
    }

private:
    StarsEngine* const engine_;
    const bool wasRunning_;
    const bool wasMonitoring_;
};

enum class NormalSyncTaskKind : uint8_t {
    NOP,
    EVENT_RECORD_ASYNC,
    EVENT_RECORD_SYNC,
    MAINTENANCE,
    GET_STARS_VERSION,
    SET_STREAM_GE_OP_TAG,
};

rtError_t InitNormalSyncTask(TaskInfo* task, Stream* stm, Event* event, NormalSyncTaskKind kind, int32_t syncTimeout)
{
    InitByStream(task, stm);
    switch (kind) {
        case NormalSyncTaskKind::NOP:
            return NopTaskInit(task);
        case NormalSyncTaskKind::EVENT_RECORD_ASYNC:
        case NormalSyncTaskKind::EVENT_RECORD_SYNC: {
            const rtError_t error = EventRecordTaskInit(task, event, false, event->EventId_());
            if ((error == RT_ERROR_NONE) && (kind == NormalSyncTaskKind::EVENT_RECORD_SYNC)) {
                task->u.eventRecordTaskInfo.waitCqflag = true;
                task->u.eventRecordTaskInfo.timeout = syncTimeout;
                task->isNeedStreamSync = true;
            }
            return error;
        }
        case NormalSyncTaskKind::MAINTENANCE:
            return MaintenanceTaskInit(task, MT_STREAM_RECYCLE_TASK, 0U, false);
        case NormalSyncTaskKind::GET_STARS_VERSION:
            return StarsVersionTaskInit(task);
        case NormalSyncTaskKind::SET_STREAM_GE_OP_TAG:
            return StreamTagSetTaskInit(task, stm, 0U);
        default:
            return RT_ERROR_INVALID_VALUE;
    }
}
} // namespace

} // namespace runtime
} // namespace cce

using std::make_pair;
using std::pair;

extern int32_t reportRasProcFlag;
extern int32_t faultEventFlag;
extern int32_t checkProcessStatusFlag;

class CloudV2StarsEngineTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "StarsTaskTest SetUP" << std::endl; }

    static void TearDownTestCase() { std::cout << "StarsTaskTest Tear Down" << std::endl; }

    virtual void SetUp()
    {
        MockDriverApi();
        ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);

        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        ASSERT_NE(device_, nullptr);
        engine_ = ((RawDevice*)device_)->engine_;
        originalRecycleMode_ = device_->GetIsChipSupportRecycleThread();
        Stream* const controlStream = device_->GetCtrlStream(device_->PrimaryStream_());
        if (controlStream != nullptr && controlStream->IsSeparateSendAndRecycle()) {
            // Device initialization can leave a completed timeout task on the control stream.
            controlStream->StreamRecycleLock();
            const ScopeGuard unlock([&]() { controlStream->StreamRecycleUnlock(); });
            ASSERT_EQ(static_cast<StarsEngine*>(engine_)->TaskReclaimForSeparatedStm(controlStream), RT_ERROR_NONE);
        }
        device_->SetIsChipSupportRecycleThread(false);

        rtError_t res = rtStreamCreate(&streamHandle_, 0);
        EXPECT_EQ(res, RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);

        grp_ = new DvppGrp(device_, 0);
        rtDvppGrp_t grp_t = (rtDvppGrp_t*)grp_;
        rtError_t ret = rtStreamCreateByGrp(&streamHandleDvpp_, 0, 0, grp_t);
        streamDvpp_ = rt_ut::UnwrapOrNull<Stream>(streamHandleDvpp_);
        streamDvpp_->SetLimitFlag(true);
        EXPECT_EQ(res, RT_ERROR_NONE);
    }

    virtual void TearDown()
    {
        if (device_ != nullptr) {
            device_->SetIsChipSupportRecycleThread(false);
        }
        ((Runtime*)Runtime::Instance())->DestroyReportRasThread();
        reportRasProcFlag = 0;
        faultEventFlag = 0;
        checkProcessStatusFlag = 0;
        Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_WORKING;

        ClearStreamState(stream_);
        ClearStreamState(streamDvpp_);
        if ((device_ != nullptr) && (device_->GetTaskFactory() != nullptr)) {
            if (stream_ != nullptr) {
                device_->GetTaskFactory()->ClearSerialVecId(stream_);
            }
            if (streamDvpp_ != nullptr) {
                device_->GetTaskFactory()->ClearSerialVecId(streamDvpp_);
            }
        }
        if ((engine_ != nullptr) && (engine_->GetPendingNum() > 0)) {
            engine_->pendingNum_.Set(0U);
        }
        rtStreamDestroy(streamHandle_);
        rtStreamDestroy(streamHandleDvpp_);
        if ((engine_ != nullptr) && (engine_->GetPendingNum() > 0)) {
            engine_->pendingNum_.Set(0U);
        }
        delete grp_;
        stream_ = nullptr;
        streamDvpp_ = nullptr;
        engine_ = nullptr;
        if (device_ != nullptr) {
            // The device's control and primary streams were created in its original mode.
            device_->SetIsChipSupportRecycleThread(originalRecycleMode_);
        }
        ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
        rtDeviceReset(0);
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }

protected:
    static void ClearStreamState(Stream* const stream)
    {
        if (stream == nullptr) {
            return;
        }
        stream->SetAbortStatus(RT_ERROR_NONE);
        stream->SetBeingAbortedFlag(false);
        stream->SetIsSubmitTaskFailFlag(false);
        stream->SetRecycleFlag(false);
        stream->pendingNum_.Set(0U);
        if (stream->Context_() != nullptr) {
            stream->Context_()->SetFailureError(RT_ERROR_NONE);
            stream->Context_()->SetStreamsStatus(RT_ERROR_NONE);
        }
        if (stream->Device_() != nullptr) {
            stream->Device_()->SetDeviceStatus(RT_ERROR_NONE);
        }
    }

    void MockDriverApi()
    {
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::StreamUnBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER(AicpuTimeoutControl::CheckKernelSupported).stubs().will(returnValue(RT_ERROR_NONE));

        bool enable = false;
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqEnable)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
            .will(returnValue(RT_ERROR_NONE));

        MOCKER_CPP_VIRTUAL(driver, &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));
    }

    Device* device_ = nullptr;
    bool originalRecycleMode_ = false;
    Stream* stream_ = nullptr;
    Stream* streamDvpp_ = nullptr;
    Engine* engine_ = nullptr;
    DvppGrp* grp_ = nullptr;
    rtStream_t streamHandle_ = 0;
    rtStream_t streamHandleDvpp_ = 0;
};

TEST_F(CloudV2StarsEngineTest, StateDown)
{
    rtError_t error = RT_ERROR_NONE;
    TaskInfo task0 = {};
    task0.stream = stream_;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    Kernel* aicKernel1 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task0, aicKernel1, aicKernel1->GetKernelAttrType(), 1, nullptr);
    delete aicKernel1;
    task0.u.aicTaskInfo.kernel = kernel;
    EXPECT_EQ(task0.type, TS_TASK_TYPE_KERNEL_AICORE);
    device_->SetDevStatus(RT_ERROR_LOST_HEARTBEAT);
    error = engine_->SubmitTask(&task0);
    EXPECT_EQ(error, RT_ERROR_LOST_HEARTBEAT);
    device_->SetDevStatus(RT_ERROR_NONE);

    delete kernel;
}

TEST_F(CloudV2StarsEngineTest, SubmitNormalTask_01)
{
    rtError_t error = RT_ERROR_NONE;
    TaskInfo task0 = {};
    task0.stream = stream_;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    Kernel* aicKernel2 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task0, aicKernel2, aicKernel2->GetKernelAttrType(), 1, nullptr);
    delete aicKernel2;
    task0.u.aicTaskInfo.kernel = kernel;
    EXPECT_EQ(task0.type, TS_TASK_TYPE_KERNEL_AICORE);

    MOCKER(WaitAsyncCopyComplete).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = engine_->ProcessTaskWait(&task0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    GlobalMockObject::reset();
    MockDriverApi();

    delete kernel;
}

TEST_F(CloudV2StarsEngineTest, timeout1)
{
    Runtime::Instance()->timeoutConfig_.isInit = false;
    Runtime::Instance()->timeoutConfig_.interval = cce::runtime::RT_STARS_TASK_KERNEL_CREDIT_SCALE_US;
    uint16_t ret = GetAicpuKernelCredit(nullptr, 10 * 1000000UL);
    EXPECT_EQ(ret, 7);
}

TEST_F(CloudV2StarsEngineTest, SendingWaitProc)
{
    ((StarsEngine*)engine_)->SendingWaitProc(stream_);
    auto flag = stream_->GetRecycleFlag();
    EXPECT_EQ(flag, false);
}

TEST_F(CloudV2StarsEngineTest, SendingWaitStreamAbort)
{
    stream_->abortStatus_ = RT_ERROR_STREAM_ABORT;
    ((StarsEngine*)engine_)->SendingWaitProc(stream_);
    auto flag = stream_->GetRecycleFlag();
    EXPECT_EQ(flag, false);
    stream_->abortStatus_ = RT_ERROR_NONE;
}

TEST_F(CloudV2StarsEngineTest, SendingWait_dvpp)
{
    ((StarsEngine*)engine_)->SendingWaitProc(streamDvpp_);
    auto flag = streamDvpp_->GetLimitFlag();
    EXPECT_EQ(flag, false);
}

TEST_F(CloudV2StarsEngineTest, ProfilingEnableTask)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_PROFILING_ENABLE;

    rtStarsSqe_t sqe = {};
    RtStarsPhSqe& placeHolderSqe = sqe.phSqe;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    // head task_type
    EXPECT_EQ(placeHolderSqe.task_type, 27);
}

TEST_F(CloudV2StarsEngineTest, ProfilingDisableTask)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_PROFILING_DISABLE;

    rtStarsSqe_t sqe = {};
    RtStarsPhSqe& placeHolderSqe = sqe.phSqe;

    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    // head task_type
    EXPECT_EQ(placeHolderSqe.task_type, 28);
}

TEST_F(CloudV2StarsEngineTest, AddTaskToStream)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    StarsEngine engine(device_);
    TaskInfo workTask = {};
    rtProfCfg_t profCfg = {};
    workTask.stream = stream_;
    ProfilingEnableTaskInit(&workTask, 1, &profCfg);

    MOCKER_CPP_VIRTUAL(stream_, &Stream::StarsAddTaskToStream).stubs().will(returnValue(1)).then(returnValue(0));
    error = engine.AddTaskToStream(&workTask, sendSqeNum);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, AddTaskToStream2)
{
    rtError_t error;
    uint32_t sendSqeNum = 4096;

    StarsEngine engine(device_);
    TaskInfo workTask = {};
    stream_->SetBindFlag(true);
    workTask.stream = stream_;
    rtProfCfg_t profCfg = {};
    ProfilingEnableTaskInit(&workTask, 1, &profCfg);

    error = engine.AddTaskToStream(&workTask, sendSqeNum);
    EXPECT_EQ(error, RT_ERROR_STREAM_FULL);
    stream_->SetBindFlag(false);
}

TEST_F(CloudV2StarsEngineTest, RecycleSeparatedStreamAdvancesTaskResHead)
{
    TaskResManage* taskResMng = stream_->taskResMang_;
    ASSERT_NE(taskResMng, nullptr);
    ASSERT_NE(taskResMng->taskRes_, nullptr);
    taskResMng->ResetTaskRes();

    TaskInfo* task0 = taskResMng->AllocTaskInfoByTaskResId(stream_, 0U, 0U, TS_TASK_TYPE_NOP);
    TaskInfo* task1 = taskResMng->AllocTaskInfoByTaskResId(stream_, 1U, 1U, TS_TASK_TYPE_NOP);
    ASSERT_NE(task0, nullptr);
    ASSERT_NE(task1, nullptr);
    task0->pos = 0U;
    task1->pos = 1U;

    engine_->pendingNum_.Set(2U);
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(0));

    EXPECT_EQ(engine_->RecycleSeparatedStmByFinishedId(stream_, 1U), RT_ERROR_NONE);
    EXPECT_EQ(taskResMng->GetResHead(), 2U);
    EXPECT_EQ(taskResMng->GetResTail(), 2U);
    EXPECT_TRUE(taskResMng->IsEmpty());
    EXPECT_EQ(engine_->GetPendingNum(), 0U);
}

TEST_F(CloudV2StarsEngineTest, SubmitTaskRoutesByPlatformAndTaskRes)
{
    const DevProperties properties = device_->GetDevProperties();
    TaskResManage* const taskRes = stream_->taskResMang_;
    const ScopeGuard cleanup([&]() {
        stream_->taskResMang_ = taskRes;
        device_->RefreshDevProperties(properties);
    });
    for (uint32_t scenario = 0U; scenario < 4U; ++scenario) {
        SCOPED_TRACE(scenario);
        TaskInfo task = {};
        InitByStream(&task, stream_);
        DevProperties current = properties;
        current.isStars = scenario < 2U;
        device_->RefreshDevProperties(current);
        stream_->taskResMang_ = ((scenario & 1U) != 0U) ? taskRes : nullptr;
        if (current.isStars) {
            MOCKER(StarsSubmitTask).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
        } else if (stream_->taskResMang_ == nullptr) {
            MOCKER_CPP_VIRTUAL(engine_, &Engine::SubmitSend).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
        } else {
            MOCKER(SubmitTaskDc).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
        }
        EXPECT_EQ(engine_->SubmitTask(&task), RT_ERROR_INVALID_VALUE);
        stream_->taskResMang_ = taskRes;
        device_->RefreshDevProperties(properties);
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        MockDriverApi();
    }
}

TEST_F(CloudV2StarsEngineTest, SubmitTaskHwtsRoutesTaskRes)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t flipTaskId = 0U;
    constexpr int32_t timeout = 123;
    ASSERT_NE(stream_->taskResMang_, nullptr);
    const DevProperties properties = device_->GetDevProperties();
    const ScopeGuard cleanup([&]() { device_->RefreshDevProperties(properties); });
    DevProperties legacyProperties = properties;
    legacyProperties.isStars = false;
    device_->RefreshDevProperties(legacyProperties);
    MOCKER_CPP_VIRTUAL(engine_, &Engine::SubmitSend).expects(never());
    MOCKER(SubmitTaskDc)
        .expects(once())
        .with(eq(&task), eq(stream_), eq(&flipTaskId), eq(timeout))
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(engine_->SubmitTask(&task, &flipTaskId, timeout), RT_ERROR_INVALID_VALUE);
}

TEST_F(CloudV2StarsEngineTest, SubmitTaskCompletesLegacyAicpuWithoutSending)
{
    TaskResManage* const taskRes = stream_->taskResMang_;
    const uint32_t flags = stream_->flags_;
    const DevProperties properties = device_->GetDevProperties();
    TaskInfo task = {};
    InitByStream(&task, stream_);
    const ScopeGuard cleanup([&]() {
        stream_->flags_ = flags;
        stream_->taskResMang_ = taskRes;
        device_->RefreshDevProperties(properties);
    });
    DevProperties legacyProperties = properties;
    legacyProperties.isStars = false;
    device_->RefreshDevProperties(legacyProperties);
    stream_->taskResMang_ = nullptr;
    stream_->flags_ = flags | RT_STREAM_AICPU;
    MOCKER_CPP(&Stream::NeedSaveTask).expects(once()).will(returnValue(false));
    MOCKER_CPP_VIRTUAL(engine_, &Engine::HwtsSubmitTask).expects(never());
    MOCKER(StarsSubmitTask).expects(never());
    MOCKER(Complete).expects(once()).with(eq(&task), eq(RT_MAX_DEV_NUM));
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&task)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(engine_->SubmitTask(&task), RT_ERROR_NONE);
    GlobalMockObject::verify();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, SubmitTaskAicpuSaveRequiresModel)
{
    TaskResManage* const taskRes = stream_->taskResMang_;
    const uint32_t flags = stream_->flags_;
    const ScopeGuard cleanup([&]() {
        stream_->flags_ = flags;
        stream_->taskResMang_ = taskRes;
    });
    TaskInfo task = {};
    InitByStream(&task, stream_);
    ASSERT_EQ(MaintenanceTaskInit(&task, MT_STREAM_RECYCLE_TASK, 0U, false), RT_ERROR_NONE);
    ASSERT_EQ(stream_->Model_(), nullptr);
    stream_->taskResMang_ = nullptr;
    stream_->flags_ = flags | RT_STREAM_AICPU;
    MOCKER_CPP(&Stream::NeedSaveTask).expects(once()).will(returnValue(true));
    MOCKER(StarsSubmitTask).expects(never());
    MOCKER_CPP_VIRTUAL(engine_, &Engine::HwtsSubmitTask).expects(never());
    MOCKER(Complete).expects(never());
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(engine_->SubmitTask(&task), RT_ERROR_MODEL_NULL);
    GlobalMockObject::verify();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, SubmitTaskRejectsInvalidStreamIds)
{
    Runtime* const runtime = Runtime::Instance();
    const bool disableThread = runtime->GetDisableThread();
    const bool streamSubmitFail = stream_->isSubmitTaskFail_;
    const bool engineSubmitFail = engine_->isSubmitTaskFail_;
    const int32_t streamId = stream_->streamId_;
    const ScopeGuard cleanup([&]() {
        runtime->SetDisableThread(disableThread);
        stream_->isSubmitTaskFail_ = streamSubmitFail;
        engine_->isSubmitTaskFail_ = engineSubmitFail;
        stream_->streamId_ = streamId;
    });
    runtime->SetDisableThread(true);
    stream_->isSubmitTaskFail_ = false;
    engine_->isSubmitTaskFail_ = false;
    for (const int32_t invalidId : {-1, MAX_INT32_NUM}) {
        SCOPED_TRACE(invalidId);
        TaskInfo task = {};
        InitByStream(&task, stream_);
        stream_->streamId_ = invalidId;
        MOCKER(StarsSubmitTask).expects(never());
        EXPECT_EQ(engine_->SubmitTask(&task), RT_ERROR_STREAM_INVALID);
        EXPECT_EQ(task.error, TASK_ERROR_SUBMIT_FAIL);
        EXPECT_FALSE(stream_->isSubmitTaskFail_);
        EXPECT_FALSE(engine_->isSubmitTaskFail_);
        stream_->streamId_ = streamId;
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        MockDriverApi();
    }
}

TEST_F(CloudV2StarsEngineTest, StarsSubmitTaskNormalProductionSyncMatrix)
{
    TaskResManage* const taskRes = stream_->taskResMang_;
    struct SyncScenario {
        NormalSyncTaskKind kind;
        bool expectSourceSync;
        bool expectSync;
        int32_t eventTimeout;
        int32_t callTimeout;
        int32_t expectTimeout;
    };
    const SyncScenario scenarios[] = {
        {NormalSyncTaskKind::NOP, false, false, 0, -1, 0},
        {NormalSyncTaskKind::EVENT_RECORD_ASYNC, false, false, 0, -1, 0},
        {NormalSyncTaskKind::EVENT_RECORD_SYNC, true, true, 123, 123, 123},
        {NormalSyncTaskKind::MAINTENANCE, true, true, 0, -1, -1},
        {NormalSyncTaskKind::GET_STARS_VERSION, true, true, 0, -1, -1},
        {NormalSyncTaskKind::SET_STREAM_GE_OP_TAG, true, true, 0, -1, -1}};
    const ScopeGuard cleanup([&]() { stream_->taskResMang_ = taskRes; });
    stream_->taskResMang_ = nullptr;
    for (const auto& scenario : scenarios) {
        SCOPED_TRACE(static_cast<uint32_t>(scenario.kind));
        TaskInfo task = {};
        Event event(device_, 0U, nullptr);
        ASSERT_EQ(InitNormalSyncTask(&task, stream_, &event, scenario.kind, scenario.eventTimeout), RT_ERROR_NONE);
        EXPECT_EQ(task.isNeedStreamSync != 0U, scenario.expectSourceSync);
        task.id = 17U;
        MOCKER(StarsAllocTaskAndSend).expects(once()).will(returnValue(RT_ERROR_NONE));
        if (scenario.expectSync) {
            MOCKER_CPP_VIRTUAL(engine_, &Engine::SyncTask)
                .expects(once())
                .with(
                    eq(stream_), eq(static_cast<uint32_t>(task.id)), eq(false), eq(scenario.expectTimeout),
                    mockcpp::any())
                .will(returnValue(RT_ERROR_NONE));
        } else {
            MOCKER_CPP_VIRTUAL(engine_, &Engine::SyncTask).expects(never());
        }
        MOCKER(AllocAndSendFlipTask).expects(once()).will(returnValue(RT_ERROR_NONE));
        EXPECT_EQ(StarsSubmitTask(&task, stream_, nullptr, scenario.callTimeout), RT_ERROR_NONE);
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        MockDriverApi();
    }
}

TEST_F(CloudV2StarsEngineTest, StarsSubmitTaskSetStreamGeOpTagUsesCallTimeoutForBothResourceModes)
{
    TaskResManage* const taskRes = stream_->taskResMang_;
    const ScopeGuard cleanup([&]() { stream_->taskResMang_ = taskRes; });
    for (const bool useTaskRes : {false, true}) {
        SCOPED_TRACE(useTaskRes);
        TaskInfo task = {};
        InitByStream(&task, stream_);
        ASSERT_EQ(StreamTagSetTaskInit(&task, stream_, 0U), RT_ERROR_NONE);
        stream_->taskResMang_ = useTaskRes ? taskRes : nullptr;
        task.id = 17U;
        MOCKER(StarsAllocTaskAndSend).expects(once()).will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(engine_, &Engine::SyncTask)
            .expects(once())
            .with(eq(stream_), eq(static_cast<uint32_t>(task.id)), eq(false), eq(456), mockcpp::any())
            .will(returnValue(RT_ERROR_NONE));
        MOCKER(AllocAndSendFlipTask).expects(once()).will(returnValue(RT_ERROR_NONE));

        EXPECT_EQ(StarsSubmitTask(&task, stream_, nullptr, 456), RT_ERROR_NONE);
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        MockDriverApi();
    }
}

TEST_F(CloudV2StarsEngineTest, StarsSubmitTaskNormalSyncFailureSkipsFlip)
{
    TaskResManage* const taskRes = stream_->taskResMang_;
    const ScopeGuard cleanup([&]() { stream_->taskResMang_ = taskRes; });
    stream_->taskResMang_ = nullptr;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    ASSERT_EQ(MaintenanceTaskInit(&task, MT_STREAM_RECYCLE_TASK, 0U, false), RT_ERROR_NONE);
    MOCKER(StarsAllocTaskAndSend).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(engine_, &Engine::SyncTask).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER(AllocAndSendFlipTask).expects(never());

    EXPECT_EQ(StarsSubmitTask(&task, stream_, nullptr, -1), RT_ERROR_INVALID_VALUE);
}

TEST_F(CloudV2StarsEngineTest, StarsSubmitTaskNormalFailureDoesNotForgeFinished)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    TaskResManage* const taskRes = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    MOCKER_CPP(&Engine::TaskFinished).expects(never());
    MOCKER(StarsAllocTaskAndSend).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(engine_, &Engine::SyncTask).expects(never());
    MOCKER(AllocAndSendFlipTask).expects(never());

    EXPECT_EQ(StarsSubmitTask(&task, stream_, nullptr, -1), RT_ERROR_INVALID_VALUE);
    stream_->taskResMang_ = taskRes;
}

TEST_F(CloudV2StarsEngineTest, AddTaskToStream3)
{
    rtError_t error;
    uint32_t sendSqeNum = 4096;
    stream_->SetBeingAbortedFlag(true);
    StarsEngine engine(device_);
    TaskInfo workTask = {};
    workTask.stream = stream_;
    rtProfCfg_t profCfg = {};
    ProfilingEnableTaskInit(&workTask, 1, &profCfg);

    MOCKER_CPP_VIRTUAL(stream_, &Stream::StarsAddTaskToStream).stubs().will(returnValue(1)).then(returnValue(0));
    error = engine.AddTaskToStream(&workTask, sendSqeNum);
    EXPECT_EQ(error, RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL);
    stream_->SetBeingAbortedFlag(false);
}

TEST_F(CloudV2StarsEngineTest, FinishedTaskReclaim)
{
    uint16_t taskHead = 100U;
    uint16_t sqHead = 200U;
    uint16_t recycleHead = 0U;
    uint32_t taskId = 1U;

    rtError_t error = ((StarsEngine*)engine_)->FinishedTaskReclaim(stream_, true, taskHead, sqHead, taskId);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    sqHead = 100U;
    error = ((StarsEngine*)engine_)->FinishedTaskReclaim(stream_, true, taskHead, sqHead, taskId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    taskHead = 0xffffU;
    sqHead = 0U;
    error = ((StarsEngine*)engine_)->FinishedTaskReclaim(stream_, true, taskHead, sqHead, taskId);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(CloudV2StarsEngineTest, FinishedTaskReclaim1)
{
    uint16_t taskHead = 100U;
    uint16_t sqHead = 200U;
    uint16_t recycleHead = 0U;
    uint32_t taskId = 1U;
    rtError_t error;
    for (uint32_t i = 0; i < 500; i++) {
        error = ((StarsEngine*)engine_)->FinishedTaskReclaim(stream_, true, taskHead, sqHead, taskId);
        EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    }

    sqHead = 100U;
    error = ((StarsEngine*)engine_)->FinishedTaskReclaim(stream_, true, taskHead, sqHead, taskId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    for (uint32_t i = 0; i < 500; i++) {
        taskHead = 0xffffU;
        sqHead = 0U;
        error = ((StarsEngine*)engine_)->FinishedTaskReclaim(stream_, true, taskHead, sqHead, taskId);
        EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    }
}

TEST_F(CloudV2StarsEngineTest, StartAndStopEngine)
{
    rtError_t error;

    StarsEngine engine(device_);

    error = engine.Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = engine.Start();
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = engine.Stop();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, TaskReclaimByStreamId)
{
    rtError_t error;
    const uint32_t streamId = UINT32_MAX;
    const bool limited = true;
    uint32_t taskId = 0;

    StarsEngine engine(device_);

    error = engine.TaskReclaimByStreamId(streamId, limited, taskId);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, TaskReclaim)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    uint32_t recycleTaskId = 0;
    MOCKER_CPP(&StarsEngine::SendingProcReport)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(recycleTaskId))
        .will(returnValue(RT_ERROR_NONE));

    error = ((StarsEngine*)engine_)->TaskReclaim(0xffffffffU, true, taskId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ((StarsEngine*)engine_)->TaskReclaim(stream_->Id_(), true, taskId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stream_->SetFailureMode(ABORT_ON_FAILURE);
    error = ((StarsEngine*)engine_)->TaskReclaim(stream_->Id_(), true, taskId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, MonitorTaskReclaim_01)
{
    rtError_t error;
    StarsEngine engine(device_);

    error = engine.MonitorTaskReclaim(0xFFFFU);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, MonitorTaskReclaim_02)
{
    rtError_t error;
    StarsEngine engine(device_);
    device_->SetMonitorExitFlag(true);
    error = engine.MonitorTaskReclaim(0xFFFFU);
    EXPECT_EQ(error, RT_ERROR_TASK_MONITOR);
    device_->SetMonitorExitFlag(false);
}

TEST_F(CloudV2StarsEngineTest, MonitorForWatchDog_01)
{
    rtError_t error;
    StarsEngine engine(device_);

    DeviceErrorProc* errorProc = new DeviceErrorProc(device_);
    EXPECT_NE(errorProc, nullptr);
    MOCKER_CPP_VIRTUAL((RawDevice*)device_, &RawDevice::ReportRingBuffer).stubs().will(returnValue(RT_ERROR_NONE));
    engine.MonitorForWatchDog(device_);
    delete errorProc;
}

TEST_F(CloudV2StarsEngineTest, MonitorForWatchDog_03)
{
    rtError_t error;
    uint16_t streamId;
    StarsEngine engine(device_);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device_);
    EXPECT_NE(errorProc, nullptr);
    MOCKER_CPP_VIRTUAL((RawDevice*)device_, &RawDevice::ReportRingBuffer)
        .stubs()
        .will(returnValue(RT_ERROR_TASK_MONITOR));
    error = device_->ReportRingBuffer(&streamId);
    EXPECT_EQ(error, RT_ERROR_TASK_MONITOR);
    engine.MonitorForWatchDog(device_);
    delete errorProc;
}

TEST_F(CloudV2StarsEngineTest, SyncTask)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo workTask = {};
    workTask.stream = stream_;
    rtProfCfg_t profCfg = {};
    ProfilingEnableTaskInit(&workTask, 1, &profCfg);

    stream_->SetAbortStatus(RT_ERROR_STREAM_ABORT);
    error = ((StarsEngine*)engine_)->SyncTask(stream_, 0, false, 1);
    EXPECT_EQ(error, RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL);

    stream_->SetAbortStatus(RT_ERROR_DEVICE_TASK_ABORT);
    stream_->Device_()->SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    error = ((StarsEngine*)engine_)->SyncTask(stream_, 0, false, 1);

    EXPECT_EQ(error, RT_ERROR_DEVICE_ABORT_SYNC_TASK_FAIL);
    stream_->Device_()->SetDeviceStatus(0);
    stream_->SetAbortStatus(0);
}

TEST_F(CloudV2StarsEngineTest, SyncTask_with_async_recycle_thread)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo workTask = {};
    workTask.stream = stream_;
    stream_->Device_()->SetIsChipSupportRecycleThread(true);
    rtProfCfg_t profCfg = {};
    ProfilingEnableTaskInit(&workTask, 1, &profCfg);

    stream_->SetAbortStatus(RT_ERROR_STREAM_ABORT);
    error = ((StarsEngine*)engine_)->SyncTask(stream_, 0, false, 10);
    EXPECT_EQ(error, RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL);

    stream_->SetAbortStatus(RT_ERROR_DEVICE_TASK_ABORT);
    stream_->Device_()->SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    error = ((StarsEngine*)engine_)->SyncTask(stream_, 0, false, 10);

    EXPECT_EQ(error, RT_ERROR_DEVICE_ABORT_SYNC_TASK_FAIL);
    stream_->Device_()->SetDeviceStatus(0);
    stream_->SetAbortStatus(0);
    stream_->Device_()->SetIsChipSupportRecycleThread(false);
}
TEST_F(CloudV2StarsEngineTest, ProcessHeadTaskByStreamId_01)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    TaskInfo* const tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_PROFILING_ENABLE, error);
    rtProfCfg_t profCfg = {};
    ProfilingEnableTaskInit(tsk, 1, &profCfg);
    ((StarsEngine*)engine_)->AddTaskToStream(tsk, sendSqeNum);

    device_->GetTaskFactory()->SetSerialId(stream_, tsk);
    tsk->pkgStat[static_cast<uint16_t>(RT_PACKAGE_TYPE_TASK_REPORT)].receivePackage++;

    uint16_t stream_id = stream_->Id_();
    stream_->SetSyncRemainTime(5);
    error = ((StarsEngine*)engine_)->ProcessHeadTaskByStreamId(stream_id);
    EXPECT_EQ(error, RT_ERROR_TASK_NULL);
}

TEST_F(CloudV2StarsEngineTest, ProcessHeadTaskByStreamId_02)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    TaskInfo* const tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MODEL_EXECUTE, error);
    ModelExecuteTaskInit(tsk, nullptr, 0, 0);

    ((StarsEngine*)engine_)->AddTaskToStream(tsk, sendSqeNum);

    uint16_t stream_id = stream_->Id_();
    error = ((StarsEngine*)engine_)->ProcessHeadTaskByStreamId(stream_id);
    EXPECT_EQ(error, RT_ERROR_TASK_NULL);
}

TEST_F(CloudV2StarsEngineTest, ProcessHeadTaskByStreamId_03)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    TaskInfo* tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MODEL_EXECUTE, error);
    tsk->errorCode = 0x221;
    tsk->mte_error = 0x221;
    ModelExecuteTaskInit(tsk, nullptr, 0, 0);

    uint16_t stream_id = stream_->Id_();
    uint32_t taskId = tsk->id;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::GetTaskIdByPos)
        .stubs()
        .with(mockcpp::any(), outBound(taskId))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(tsk));
    MOCKER(&ReportErrorInfoForModelExecuteTask).stubs();
    error = ((StarsEngine*)engine_)->ProcessHeadTaskByStreamId(stream_id);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, ProcessHeadTaskByStreamId_04)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    TaskInfo* tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MODEL_EXECUTE, error);
    tsk->errorCode = 0x220;
    tsk->mte_error = 0x220;
    ModelExecuteTaskInit(tsk, nullptr, 0, 0);

    uint16_t stream_id = stream_->Id_();
    uint32_t taskId = tsk->id;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::GetTaskIdByPos)
        .stubs()
        .with(mockcpp::any(), outBound(taskId))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(tsk));
    MOCKER(&ReportErrorInfoForModelExecuteTask).stubs();
    error = ((StarsEngine*)engine_)->ProcessHeadTaskByStreamId(stream_id);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, ProcessHeadTaskByStreamId_05)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    TaskInfo* tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MODEL_EXECUTE, error);
    tsk->errorCode = 0x58;
    tsk->mte_error = 0x58;
    ModelExecuteTaskInit(tsk, nullptr, 0, 0);

    uint16_t stream_id = stream_->Id_();
    uint32_t taskId = tsk->id;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::GetTaskIdByPos)
        .stubs()
        .with(mockcpp::any(), outBound(taskId))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(tsk));
    MOCKER(&ReportErrorInfoForModelExecuteTask).stubs();
    error = ((StarsEngine*)engine_)->ProcessHeadTaskByStreamId(stream_id);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, ProcessHeadTaskByStreamId_06)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    TaskInfo* tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MODEL_EXECUTE, error);
    tsk->errorCode = 0x57;
    tsk->mte_error = 0x57;
    ModelExecuteTaskInit(tsk, nullptr, 0, 0);

    uint16_t stream_id = stream_->Id_();
    uint32_t taskId = tsk->id;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::GetTaskIdByPos)
        .stubs()
        .with(mockcpp::any(), outBound(taskId))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(tsk));
    MOCKER(&ReportErrorInfoForModelExecuteTask).stubs();
    error = ((StarsEngine*)engine_)->ProcessHeadTaskByStreamId(stream_id);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, buffAllocer_t)
{
    BufferAllocator alloc(4, 1024, 5 * 1024 * 1024, BufferAllocator::EXPONENTIAL);
    BufferAllocator::OpenHugeBuff();

    for (uint32_t i = 0; i < 5 * 1024 * 1024 + 1; i++) {
        int32_t id = alloc.AllocId();
        void* ptr = alloc.GetItemById(id);
        if (id == 4 * 1024 * 1024 - 1) {
            printf("This is a keypoint\r\n");
        }

        if (id < 0) {
            break;
        }
    }
}

TEST_F(CloudV2StarsEngineTest, ReportsNormalCaptureModelCqe)
{
    ASSERT_NE(stream_, nullptr);
    ASSERT_NE(stream_->Context_(), nullptr);
    CaptureModel model;
    ASSERT_EQ(model.Setup(stream_->Context_()), RT_ERROR_NONE);
    TaskUpdateInfo update = {};
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    task.typeName = "CAPTURE_RECORD_EXTERNAL";
    task.updateInfo = &update;
    task.u.writeValTask.expectCqeCnt = 1U;
    stream_->SetModel(&model);
    stream_->AddCqePendingCnt();
    rtCqReport_t report = {};
    report.sqeType = RT_STARS_SQE_TYPE_EVENT_RECORD;

    const ut::ScopedLogLevel infoLogs(RUNTIME, DLOG_INFO);
    ClearLastDlogRecordLine();
    static_cast<StarsEngine*>(engine_)->ProcLogicCqReport(report, false, &task);
    stream_->SetModel(nullptr);

    EXPECT_EQ(task.u.writeValTask.recvCqeNo, 1U);
    EXPECT_EQ(stream_->GetCqePendingCnt(), 0U);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains(", sq_head=0, sqe_type=EVENT_RECORD(4), err_type=0, err_code=0."));
#else
    EXPECT_TRUE(DlogRecordContains(", sq_head=0, sqe_type=4, err_type=0, err_code=0."));
#endif
}

TEST_F(CloudV2StarsEngineTest, ProcLogicCqReport)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    rtCqReport_t logicCq = {0};
    logicCq.errorType = (RT_STARS_EXIST_ERROR | RT_STARS_EXIST_WARNING);
    TaskInfo* const workTask = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MODEL_EXECUTE, error);
    ModelExecuteTaskInit(workTask, nullptr, 0, 0);
    device_->GetTaskFactory()->SetSerialId(stream_, workTask);
    logicCq.taskId = workTask->id;
    logicCq.streamId = workTask->stream->Id_();
    workTask->mte_error = 0x221;

    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, nullptr);
    logicCq.errorCode = 0x221;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, nullptr);
    logicCq.errorCode = 0x2F;
    bool reterr = device_->GetHasTaskError();
    device_->SetHasTaskError(true);
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, nullptr);
    device_->SetHasTaskError(reterr);
    logicCq.errorCode = 0x33;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x34;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x35;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x97;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x205a0000;
    logicCq.sqeType = 7;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x105a0000;
    logicCq.sqeType = 7;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x95;
    logicCq.sqeType = 5;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);

    TaskInfo* const workTask1 = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_GET_STARS_VERSION, error);
    StarsVersionTaskInit(workTask1);
    device_->GetTaskFactory()->SetSerialId(stream_, workTask1);

    logicCq.errorCode = 16;
    logicCq.sqeType = 3;
    auto ret = ((StarsEngine*)engine_)->ProcReportIsException(logicCq, workTask1);
    EXPECT_EQ(ret, false);
}

TEST_F(CloudV2StarsEngineTest, ProcLogicCqReport_with_async_recycle_thread)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    device_->SetIsChipSupportRecycleThread(true);
    rtCqReport_t logicCq = {0};
    logicCq.errorType = (RT_STARS_EXIST_ERROR | RT_STARS_EXIST_WARNING);
    cce::runtime::Model model;
    TaskInfo* reportTask = stream_->taskResMang_->AllocTaskInfoByTaskResId(stream_, 0, 0, TS_TASK_TYPE_MODEL_EXECUTE);
    ModelExecuteTaskInit(reportTask, &model, 0, 0);
    logicCq.taskId = reportTask->id;
    logicCq.streamId = reportTask->stream->Id_();
    reportTask->mte_error = 0x221;

    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, reportTask);
    logicCq.errorCode = 0x221;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, reportTask);
    logicCq.errorCode = 0x2F;
    bool reterr = device_->GetHasTaskError();
    device_->SetHasTaskError(true);
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, reportTask);
    device_->SetHasTaskError(reterr);
    logicCq.errorCode = 0x33;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x34;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x35;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x97;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x205a0000;
    logicCq.sqeType = 7;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x105a0000;
    logicCq.sqeType = 7;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x95;
    logicCq.sqeType = 5;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);

    TaskInfo* const workTask1 = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_GET_STARS_VERSION, error);
    StarsVersionTaskInit(workTask1);
    device_->GetTaskFactory()->SetSerialId(stream_, workTask1);

    logicCq.errorCode = 16;
    logicCq.sqeType = 3;
    auto ret = ((StarsEngine*)engine_)->ProcReportIsException(logicCq, workTask1);
    EXPECT_EQ(ret, false);

    device_->SetIsChipSupportRecycleThread(false);
}

TEST_F(CloudV2StarsEngineTest, ProcLogicCqReport_with_limit_flag)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    device_->SetIsChipSupportRecycleThread(false);
    stream_->SetLimitFlag(true);
    rtCqReport_t logicCq = {0};
    logicCq.errorType = (RT_STARS_EXIST_ERROR | RT_STARS_EXIST_WARNING);
    cce::runtime::Model model;
    TaskInfo* reportTask = stream_->taskResMang_->AllocTaskInfoByTaskResId(stream_, 0, 0, TS_TASK_TYPE_MODEL_EXECUTE);
    ModelExecuteTaskInit(reportTask, &model, 0, 0);
    logicCq.taskId = reportTask->id;
    logicCq.streamId = reportTask->stream->Id_();
    reportTask->mte_error = 0x221;

    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, reportTask);
    logicCq.errorCode = 0x221;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, reportTask);
    logicCq.errorCode = 0x2F;
    bool reterr = device_->GetHasTaskError();
    device_->SetHasTaskError(true);
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    ((StarsEngine*)engine_)->ProcLogicCqReport(logicCq, false, reportTask);
    device_->SetHasTaskError(reterr);
    logicCq.errorCode = 0x33;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x34;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x35;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x97;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x205a0000;
    logicCq.sqeType = 7;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x105a0000;
    logicCq.sqeType = 7;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);
    logicCq.errorCode = 0x95;
    logicCq.sqeType = 5;
    ((StarsEngine*)engine_)->ProcReportIsException(logicCq);

    TaskInfo* const workTask1 = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_GET_STARS_VERSION, error);
    StarsVersionTaskInit(workTask1);
    device_->GetTaskFactory()->SetSerialId(stream_, workTask1);

    logicCq.errorCode = 16;
    logicCq.sqeType = 3;
    auto ret = ((StarsEngine*)engine_)->ProcReportIsException(logicCq, workTask1);
    EXPECT_EQ(ret, false);

    device_->SetIsChipSupportRecycleThread(false);
    stream_->SetLimitFlag(false);
}

TEST_F(CloudV2StarsEngineTest, GetLastTaskIdFromRtsq)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    error = stream_->GetLastTaskIdFromRtsq(taskId);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Device* devicetmp = stream_->device_;
    stream_->device_ = nullptr;
    error = stream_->GetLastTaskIdFromRtsq(taskId);
    stream_->device_ = devicetmp;
    devicetmp = nullptr;
}

TEST_F(CloudV2StarsEngineTest, GetLastTaskIdFromRtsqInvalidPosition)
{
    uint16_t sqHead = 1U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::GetTaskIdByPos).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    uint32_t taskId = 0U;
    EXPECT_EQ(stream_->GetLastTaskIdFromRtsq(taskId), RT_ERROR_INVALID_VALUE);
    GlobalMockObject::reset();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, SubmitRecordTaskSendFail)
{
    MOCKER_CPP_VIRTUAL(device_, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL));

    EXPECT_EQ(stream_->SubmitRecordTask(200), RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL);
    GlobalMockObject::reset();
    MockDriverApi();
}

TEST_F(CloudV2StarsEngineTest, TryRecycleTask)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo workTask = {};
    workTask.stream = stream_;
    ((StarsEngine*)engine_)->AddTaskToStream(&workTask, 1024);
    error = ((StarsEngine*)engine_)->TryRecycleTask(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, TryRecycleTaskStreamAbort)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo workTask = {};
    workTask.stream = stream_;
    ((StarsEngine*)engine_)->AddTaskToStream(&workTask, 1024);
    stream_->abortStatus_ = RT_ERROR_STREAM_ABORT;
    stream_->pendingNum_.Set(1U);
    error = ((StarsEngine*)engine_)->TryRecycleTask(stream_);
    EXPECT_EQ(error, RT_ERROR_STREAM_ABORT);
    stream_->abortStatus_ = RT_ERROR_NONE;
    stream_->pendingNum_.Set(0U);
}

TEST_F(CloudV2StarsEngineTest, MaintenanceTask)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;
    // MaintenanceTask
    TaskInfo task = {};
    task.stream = stream_;
    MaintenanceTaskInit(&task, MT_STREAM_DESTROY, 0, 0);

    rtStarsSqe_t sqe = {};
    RtStarsPhSqe& placeHolderSqe = sqe.phSqe;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    // head check
    EXPECT_EQ(placeHolderSqe.rt_streamID, (0x8000 | stream_->Id_()));
}

TEST_F(CloudV2StarsEngineTest, RecycleEventRecordTask)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t sendSqeNum = 1;

    TaskInfo* const workTask = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_EVENT_RECORD, error);
    Event* evt = new (std::nothrow) Event(device_, 0x14, nullptr);
    EventRecordTaskInit(workTask, evt, false, evt->EventId_());
    device_->GetTaskFactory()->SetSerialId(stream_, workTask);
    workTask->u.eventRecordTaskInfo.waitCqflag = false;
    workTask->isCqeNeedConcern = true;
    rtStarsSqe_t sqe = {};
    RtStarsEventSqe& eventSqe = sqe.eventSqe;

    std::pair<uint32_t, uint32_t> taskInfo;
    taskInfo.first = 12;
    taskInfo.second = 0;

    ToConstructSqe(workTask, &sqe, TaskSqeInfo{0ULL, 0ULL});
    workTask->stream = stream_;
    stream_->SetSyncRemainTime(5);

    ((StarsEngine*)engine_)->AddTaskToStream(workTask, sendSqeNum);

    rtCqReport_t logicCq = {};
    logicCq.streamId = stream_->Id_();
    logicCq.taskId = workTask->id;
    logicCq.errorType = 0x80U;

    ((StarsEngine*)engine_)->StarsCqeReceive(logicCq, workTask);

    uint16_t recycleTaskNum = 0;
    ((StarsEngine*)engine_)->ProcessPublicTask(workTask, 0, &recycleTaskNum);

    TaskInfo* tsk = device_->GetTaskFactory()->GetTask(logicCq.streamId, logicCq.taskId);
    EXPECT_EQ(true, tsk == nullptr);
    delete evt;
}

TEST_F(CloudV2StarsEngineTest, RecycleEventRecordTask_01)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t sendSqeNum = 1;

    TaskInfo* const workTask = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_EVENT_RECORD, error);
    Event* evt = new (std::nothrow) Event(device_, 0x14, nullptr);
    EventRecordTaskInit(workTask, evt, false, evt->EventId_());
    device_->GetTaskFactory()->SetSerialId(stream_, workTask);
    workTask->u.eventRecordTaskInfo.waitCqflag = false;
    workTask->isCqeNeedConcern = true;
    rtStarsSqe_t sqe = {};
    RtStarsEventSqe& eventSqe = sqe.eventSqe;

    std::pair<uint32_t, uint32_t> taskInfo;
    taskInfo.first = 12;
    taskInfo.second = 0;

    ToConstructSqe(workTask, &sqe, TaskSqeInfo{0ULL, 0ULL});
    workTask->stream = stream_;
    stream_->SetSyncRemainTime(5);

    ((StarsEngine*)engine_)->AddTaskToStream(workTask, sendSqeNum);

    rtCqReport_t logicCq = {};
    logicCq.streamId = stream_->Id_();
    logicCq.taskId = workTask->id;
    logicCq.errorType = 0x80U;

    ((StarsEngine*)engine_)->StarsCqeReceive(logicCq, workTask);

    uint16_t recycleTaskNum = 0;
    ((StarsEngine*)engine_)->ProcessPublicTask(workTask, 0, &recycleTaskNum);

    TaskInfo* tsk = device_->GetTaskFactory()->GetTask(logicCq.streamId, logicCq.taskId);
    EXPECT_EQ(true, tsk == nullptr);
    uint64_t time = 0ULL;
    error = evt->GetTimeStamp(&time);
    delete evt;
}

TEST_F(CloudV2StarsEngineTest, SyncTaskCheckResult)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t sendSqeNum = 1;

    TaskInfo* const workTask = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_EVENT_RECORD, error);
    EventRecordTaskInit(workTask, nullptr, false, INVALID_EVENT_ID);
    device_->GetTaskFactory()->SetSerialId(stream_, workTask);
    workTask->u.eventRecordTaskInfo.waitCqflag = false;
    workTask->isCqeNeedConcern = true;
    rtStarsSqe_t sqe = {};
    RtStarsEventSqe& eventSqe = sqe.eventSqe;

    Event recorder(device_, 0x14, nullptr);
    workTask->u.eventRecordTaskInfo.event = &recorder;
    std::pair<uint32_t, uint32_t> taskInfo;
    taskInfo.first = 12;
    taskInfo.second = 0;

    ToConstructSqe(workTask, &sqe, TaskSqeInfo{0ULL, 0ULL});
    workTask->stream = stream_;
    stream_->SetSyncRemainTime(5);
    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(workTask));
    ((StarsEngine*)engine_)->AddTaskToStream(workTask, sendSqeNum);
    ((StarsEngine*)engine_)->SyncTaskCheckResult(RT_ERROR_NONE, stream_, workTask->id);
    EXPECT_EQ(true, workTask->isCqeNeedConcern == true);
    ((StarsEngine*)engine_)->SyncTaskCheckResult(RT_ERROR_STREAM_SYNC_TIMEOUT, stream_, workTask->id);
    EXPECT_EQ(true, workTask->isCqeNeedConcern == false);

    rtCqReport_t logicCq = {};
    logicCq.streamId = stream_->Id_();
    logicCq.taskId = workTask->id;
    logicCq.errorType = 0x80U;

    ((StarsEngine*)engine_)->StarsCqeReceive(logicCq, workTask);

    uint16_t recycleTaskNum = 0;
    ((StarsEngine*)engine_)->ProcessPublicTask(workTask, 0, &recycleTaskNum);
    GlobalMockObject::verify();
    TaskInfo* tsk = device_->GetTaskFactory()->GetTask(logicCq.streamId, logicCq.taskId);
    EXPECT_EQ(true, tsk == nullptr);
}

TEST_F(CloudV2StarsEngineTest, ProcReportIsVpcErrorAndRetry)
{
    bool rt;
    StarsEngine* engine = (StarsEngine*)engine_;
    rtCqReport_t cqReport = {};

    // not vpc task
    cqReport.sqeType = 0;
    rt = engine->ProcReportIsVpcErrorAndRetry(cqReport);
    EXPECT_EQ(rt, false);

    // vpc task, no error
    cqReport.sqeType = RT_STARS_SQE_TYPE_VPC;
    rt = engine->ProcReportIsVpcErrorAndRetry(cqReport);
    EXPECT_EQ(rt, false);

    // vpc task, sqe error
    cqReport.errorType = RT_STARS_CQE_ERR_TYPE_SQE_ERROR;
    rt = engine->ProcReportIsVpcErrorAndRetry(cqReport);
    EXPECT_EQ(rt, false);

    cqReport.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    rt = engine->ProcReportIsVpcErrorAndRetry(cqReport);
    EXPECT_EQ(rt, false);

    rtError_t error = RT_ERROR_NONE;
    TaskInfo* const tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_STARS_COMMON, error);
    ASSERT_EQ(error, RT_ERROR_NONE);
    ASSERT_NE(tsk, nullptr);

    device_->GetTaskFactory()->SetSerialId(stream_, tsk);
    cqReport.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    cqReport.streamId = tsk->stream->Id_();
    cqReport.taskId = tsk->id;
    auto* const taskResMang = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    EXPECT_EQ(device_->GetTaskFactory()->GetTask(cqReport.streamId, cqReport.taskId), tsk);
    rt = engine->ProcReportIsVpcErrorAndRetry(cqReport);
    EXPECT_TRUE(rt);
    EXPECT_EQ(tsk->u.starsCommTask.errorTimes, 1U);
    rt = engine->ProcReportIsVpcErrorAndRetry(cqReport);
    EXPECT_FALSE(rt);
    EXPECT_EQ(tsk->u.starsCommTask.errorTimes, 1U);
    (void)device_->GetTaskFactory()->Recycle(tsk);
    stream_->taskResMang_ = taskResMang;
}

TEST_F(CloudV2StarsEngineTest, IsSyncTaskFinishGetSqHeadFailed)
{
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead).expects(atLeast(1)).will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::GetTaskIdByPos).expects(never());

    const uint32_t taskPosHead = stream_->GetTaskPosHead();
    static_cast<StarsEngine*>(engine_)->IsSyncTaskFinish(stream_, 0U);
    GlobalMockObject::verify();
    EXPECT_EQ(stream_->GetTaskPosHead(), taskPosHead);
}

TEST(CloudV2StarsEngineRunTest, RunIgnoresUnknownThreadType)
{
    const std::string originalStyle = GTEST_FLAG_GET(death_test_style);
    const ScopeGuard restoreStyle([&]() { GTEST_FLAG_SET(death_test_style, originalStyle); });
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    // The dispatch hooks must not intercept real device worker threads.
    EXPECT_EXIT(
        {
            alarm(15U);
            const auto checkDispatch = []() {
                StarsEngine engine(nullptr);
                const ScopeGuard resetMocks([]() { GlobalMockObject::reset(); });
                MOCKER_CPP(&StarsEngine::RecycleThreadRun).expects(never());
                MOCKER_CPP(&StarsEngine::MonitoringRun).expects(never());
                MOCKER_CPP(&Engine::PrintfRun).expects(never());
                const uint32_t pendingNum = engine.GetPendingNum();
                engine.Run(RtValueToPtr<const void*>(UINT64_MAX));
                EXPECT_EQ(engine.GetPendingNum(), pendingNum);
                GlobalMockObject::verify();
            };
            checkDispatch();
            std::_Exit(HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
        },
        ExitedWithCode(EXIT_SUCCESS), "");
}

void testDvppGrpCallbackFunc(rtDvppGrpRptInfo_t* report)
{
    std::cout << "streamId=" << report->streamId << " taskId=" << report->taskId << " sqeType=" << report->sqeType
              << std::endl;
}

TEST_F(CloudV2StarsEngineTest, DvppWaitGroup)
{
    DvppGrp* grp = new DvppGrp(device_, 0);
    rtError_t error = device_->DvppWaitGroup(grp, testDvppGrpCallbackFunc, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete grp;
}

TEST_F(CloudV2StarsEngineTest, GetLastFinishTaskId)
{
    stream_->SetStreamStopSyncFlag(false);
    rtError_t error = stream_->WaitTask(false, stream_->lastTaskId_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream_->SetStreamStopSyncFlag(true);
}

TEST_F(CloudV2StarsEngineTest, WaitTask)
{
    uint32_t recycleTaskId = 0;
    MOCKER_CPP(&StarsEngine::SendingProcReport)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(recycleTaskId))
        .will(returnValue(RT_ERROR_NONE));
    stream_->Context_()->SetFailureError(2);
    stream_->failureMode_.Set(STOP_ON_FAILURE);
    TsStreamFailureMode flag = stream_->Context_()->GetCtxMode();
    stream_->Context_()->SetCtxMode(STOP_ON_FAILURE);
    rtError_t error = stream_->WaitTask(true, 2);
    EXPECT_EQ(error, 2);
    stream_->Context_()->SetCtxMode(flag);
    stream_->Context_()->SetFailureError(0);
}

TEST_F(CloudV2StarsEngineTest, WaitTask_DEV_RUNNING_DOWN)
{
    uint32_t recycleTaskId = 0;
    MOCKER_CPP(&StarsEngine::SendingProcReport)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(recycleTaskId))
        .will(returnValue(RT_ERROR_NONE));
    stream_->Context_()->SetFailureError(2);

    Device* dev = stream_->Device_();
    dev->SetDevStatus(RT_ERROR_LOST_HEARTBEAT);
    rtError_t error = stream_->WaitTask(true, 2);
    EXPECT_EQ(error, RT_ERROR_LOST_HEARTBEAT);
    dev->SetDevStatus(RT_ERROR_NONE);

    stream_->Context_()->SetFailureError(0);
}

TEST_F(CloudV2StarsEngineTest, WaitTask_StreamAbort)
{
    uint32_t recycleTaskId = 0;
    MOCKER_CPP(&StarsEngine::SendingProcReport)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(recycleTaskId))
        .will(returnValue(RT_ERROR_NONE));
    stream_->SetAbortStatus(RT_ERROR_STREAM_ABORT);
    rtError_t error = stream_->WaitTask(true, 2);
    EXPECT_EQ(error, RT_ERROR_STREAM_ABORT);
    stream_->SetAbortStatus(0);
}

TEST_F(CloudV2StarsEngineTest, WaitTaskabort)
{
    uint32_t recycleTaskId = 0;
    MOCKER_CPP(&StarsEngine::SendingProcReport)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(recycleTaskId))
        .will(returnValue(RT_ERROR_NONE));
    stream_->Device_()->SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    rtError_t error = stream_->GetSynchronizeError(0U);
    EXPECT_EQ(error, RT_ERROR_DEVICE_TASK_ABORT);
    stream_->Device_()->SetDeviceStatus(0);
}

TEST_F(CloudV2StarsEngineTest, QueryWaitTask)
{
    bool isWaitFlag = false;
    rtError_t error = stream_->QueryWaitTask(isWaitFlag, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, MultipleTaskReportLogicCq_01)
{
    uint32_t sendSqeNum = 1;
    rtError_t error;
    // DavinciMultipleTask
    TaskInfo* const tsk = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MULTIPLE_TASK, error);
    ((StarsEngine*)engine_)->AddTaskToStream(tsk, sendSqeNum);
    device_->GetTaskFactory()->SetSerialId(stream_, tsk);
    rtMultipleTaskInfo_t multipleTaskInfo;
    multipleTaskInfo.taskNum = 2;
    multipleTaskInfo.taskDesc = new rtTaskDesc_t[2];
    error = DavinciMultipleTaskInit(tsk, &multipleTaskInfo, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);

    IncMultipleTaskCqeNum(tsk);
    IncMultipleTaskCqeNum(tsk);
    tsk->u.davinciMultiTaskInfo.hasUnderstudyTask = true;
    uint16_t stream_id = stream_->Id_();
    rtCqReport_t cqe = {0};
    cqe.streamId = stream_id;
    cqe.taskId = tsk->id;
    cqe.sqeType = RT_STARS_SQE_TYPE_JPEGD;
    std::cout << "MultipleTaskReportLogicCq_01 call MultipleTaskReportLogicCq" << std::endl;
    ((StarsEngine*)engine_)->MultipleTaskReportLogicCq(tsk, cqe, testDvppGrpCallbackFunc);
    std::cout << "MultipleTaskReportLogicCq_01 call end" << std::endl;

    TaskUnInitProc(tsk);
    delete[] multipleTaskInfo.taskDesc;
}

TEST_F(CloudV2StarsEngineTest, ProcMultipleTaskLogicCqReport_02)
{
    bool isStreamSync = false;
    rtError_t error;
    rtMultipleTaskInfo_t multipleTaskInfo;
    multipleTaskInfo.taskNum = 2;
    multipleTaskInfo.taskDesc = new rtTaskDesc_t[multipleTaskInfo.taskNum];

    // DaviDavinciMultipleTask
    TaskInfo mulTipleTask = {};
    mulTipleTask.stream = stream_;
    error = DavinciMultipleTaskInit(&mulTipleTask, &multipleTaskInfo, 0x40U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    IncMultipleTaskCqeNum(&mulTipleTask);
    IncMultipleTaskCqeNum(&mulTipleTask);
    mulTipleTask.u.davinciMultiTaskInfo.hasUnderstudyTask = true;

    rtCqReport_t cqe = {0};
    cqe.streamId = 1;
    cqe.taskId = 1;
    cqe.sqeType = RT_STARS_SQE_TYPE_JPEGD;
    std::cout << "ProcMultipleTaskLogicCqReport_02 call ProcMultipleTaskLogicCqReport1" << std::endl;
    ((StarsEngine*)engine_)->ProcMultipleTaskLogicCqReport(&mulTipleTask, cqe, isStreamSync);
    std::cout << "ProcMultipleTaskLogicCqReport_02 call 1 end" << std::endl;
    TaskUnInitProc(&mulTipleTask);
    delete[] multipleTaskInfo.taskDesc;
}

TEST_F(CloudV2StarsEngineTest, ProcMultipleTaskLogicCqReport_03)
{
    bool isStreamSync = false;
    rtMultipleTaskInfo_t multipleTaskInfo;
    multipleTaskInfo.taskNum = 2;
    multipleTaskInfo.taskDesc = new rtTaskDesc_t[multipleTaskInfo.taskNum];

    // DaviDavinciMultipleTask
    TaskInfo mulTipleTask = {};
    mulTipleTask.stream = stream_;
    rtError_t error = DavinciMultipleTaskInit(&mulTipleTask, &multipleTaskInfo, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    IncMultipleTaskCqeNum(&mulTipleTask);
    IncMultipleTaskCqeNum(&mulTipleTask);
    mulTipleTask.u.davinciMultiTaskInfo.hasUnderstudyTask = true;

    StarsEngine engine(device_);

    rtCqReport_t cqe = {0};
    cqe.streamId = 1;
    cqe.taskId = 1;
    cqe.sqeType = RT_STARS_SQE_TYPE_AICPU;
    cqe.errorType = 0xFF;
    std::cout << "ProcMultipleTaskLogicCqReport_03 call ProcMultipleTaskLogicCqReport" << std::endl;
    MOCKER_CPP(&StarsEngine::ProcLogicCqReport).stubs().will(ignoreReturnValue());
    engine.ProcMultipleTaskLogicCqReport(&mulTipleTask, cqe, isStreamSync);
    std::cout << "ProcMultipleTaskLogicCqReport_03 call end" << std::endl;
    TaskUnInitProc(&mulTipleTask);
    delete[] multipleTaskInfo.taskDesc;
}

TEST_F(CloudV2StarsEngineTest, ClearcMulTaskCqeNum_01)
{
    rtMultipleTaskInfo_t multipleTaskInfo;
    multipleTaskInfo.taskNum = 2;
    multipleTaskInfo.taskDesc = new rtTaskDesc_t[multipleTaskInfo.taskNum];

    // DaviDavinciMultipleTask
    TaskInfo mulTipleTask = {};
    mulTipleTask.stream = stream_;
    rtError_t error = DavinciMultipleTaskInit(&mulTipleTask, &multipleTaskInfo, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    IncMultipleTaskCqeNum(&mulTipleTask);
    IncMultipleTaskCqeNum(&mulTipleTask);
    mulTipleTask.u.davinciMultiTaskInfo.hasUnderstudyTask = true;

    StarsEngine engine(device_);
    uint8_t mulTaskCqeNum = 0;
    engine.ClearMulTaskCqeNum(mulTaskCqeNum, &mulTipleTask);
    mulTaskCqeNum = multipleTaskInfo.taskNum;
    engine.ClearMulTaskCqeNum(mulTaskCqeNum, &mulTipleTask);
    TaskUnInitProc(&mulTipleTask);
    delete[] multipleTaskInfo.taskDesc;
}

TEST_F(CloudV2StarsEngineTest, CompleteProcMultipleTaskReport_01)
{
    rtMultipleTaskInfo_t multipleTaskInfo;
    multipleTaskInfo.taskNum = 2U;
    multipleTaskInfo.taskDesc = new rtTaskDesc_t[multipleTaskInfo.taskNum];

    // DaviDavinciMultipleTask
    TaskInfo mulTipleTask = {};
    mulTipleTask.stream = stream_;
    rtError_t error = DavinciMultipleTaskInit(&mulTipleTask, &multipleTaskInfo, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    IncMultipleTaskCqeNum(&mulTipleTask);
    IncMultipleTaskCqeNum(&mulTipleTask);
    mulTipleTask.u.davinciMultiTaskInfo.hasUnderstudyTask = true;
    StarsEngine engine(device_);

    rtCqReport_t cqe = {0};
    cqe.streamId = 1U;
    cqe.taskId = 1U;
    cqe.sqeType = RT_STARS_SQE_TYPE_AICPU;
    cqe.errorType = 0xFFU;
    engine.CompleteProcMultipleTaskReport(&mulTipleTask, cqe);

    TaskUnInitProc(&mulTipleTask);
    delete[] multipleTaskInfo.taskDesc;
}

TEST_F(CloudV2StarsEngineTest, ProcLogicCqUntilEmpty_test)
{
    const ScopedMonitorPause pauseMonitor(static_cast<StarsEngine*>(engine_));
    Stream* const stm = stream_;
    StarsEngine engine(device_);

    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::LogicCqReportV2).stubs().will(returnValue(RT_ERROR_LOST_HEARTBEAT));
    MOCKER_CPP(&Engine::ReportHeartBreakProcV2).stubs().will(returnValue(RT_ERROR_NONE));

    uint32_t taskId = 0U;
    rtError_t error = engine.ProcLogicCqUntilEmpty(stm, taskId);
    EXPECT_EQ(error, RT_ERROR_STREAM_EMPTY);
    GlobalMockObject::reset();
}

TEST_F(CloudV2StarsEngineTest, CaptureCqeUsesLogicSqPhysicalCqAndSourceTask)
{
    StarsEngine engine(device_);
    LogicSq logicSq(device_);
    logicSq.SetCqId(97U);
    MOCKER_CPP(&Stream::GetLogicalCqId).stubs().will(returnValue(UINT32_MAX));
    static uint32_t recvCount = 0U;
    recvCount = 0U;
    MOCKER(RtCqRecv)
        .expects(exactly(2))
        .will(invoke(+[](const CqWaitInfo& info, rtCqReport_t* reports, uint32_t, uint32_t& cnt, const Device*) {
            EXPECT_EQ(info.cqId, 97U);
            EXPECT_FALSE(info.isLogicCq);
            if (recvCount++ != 0U) {
                cnt = 0U;
                return RT_ERROR_NONE;
            }
            reports[0] = {};
            reports[0].streamId = 321U | 0x8000U;
            reports[0].taskId = 17U;
            cnt = 1U;
            return RT_ERROR_NONE;
        }));
    MOCKER_CPP(&Engine::ReportHeartBreakProcV2).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&StarsEngine::ProcReportIsException).stubs().will(returnValue(false));
    TaskInfo record = {};
    record.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    MOCKER_CPP(&TaskFactory::GetTask)
        .expects(once())
        .with(eq(321), eq(static_cast<uint16_t>(17U)))
        .will(returnValue(&record));
    MOCKER_CPP(&StarsEngine::ProcLogicCqReport)
        .expects(once())
        .with(mockcpp::any(), eq(false), eq(&record))
        .will(ignoreReturnValue());
    uint32_t taskId = UINT16_MAX;
    EXPECT_EQ(engine.ProcLogicCqUntilEmpty(stream_, taskId, &logicSq), RT_ERROR_NONE);
    EXPECT_EQ(taskId, 17U);
    GlobalMockObject::verify();
}

TEST_F(CloudV2StarsEngineTest, CaptureCqePreservesLogicalCqProtocol)
{
    StarsEngine engine(device_);
    LogicSq logicSq(device_);
    logicSq.SetCqId(97U);
    MOCKER_CPP(&Stream::GetLogicalCqId).stubs().will(returnValue(51U));
    MOCKER(RtCqRecv).expects(once()).will(
        invoke(+[](const CqWaitInfo& info, rtCqReport_t*, uint32_t, uint32_t& cnt, const Device*) {
            EXPECT_EQ(info.cqId, 51U);
            EXPECT_TRUE(info.isLogicCq);
            cnt = 0U;
            return RT_ERROR_NONE;
        }));
    MOCKER_CPP(&Engine::ReportHeartBreakProcV2).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t taskId = UINT16_MAX;
    EXPECT_EQ(engine.ProcLogicCqUntilEmpty(stream_, taskId, &logicSq), RT_ERROR_STREAM_EMPTY);
    GlobalMockObject::verify();
}

TEST_F(CloudV2StarsEngineTest, ProcLogicCqUntilEmpty_OneLogicReport)
{
    const ScopedMonitorPause pauseMonitor(static_cast<StarsEngine*>(engine_));
    Stream* const stm = stream_;
    StarsEngine engine(device_);
    rtCqReport_t report[RT_MILAN_MAX_QUERY_CQE_NUM] = {};
    uint8_t* reportInfo = reinterpret_cast<uint8_t*>(report);
    uint32_t cnt = 1U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(&task));

    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::LogicCqReportV2)
        .stubs()
        .with(mockcpp::any(), outBound(reportInfo), mockcpp::any(), outBound(cnt))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Engine::ReportHeartBreakProcV2)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_LOST_HEARTBEAT));
    MOCKER_CPP(&StarsEngine::ProcLogicCqReport).stubs().will(ignoreReturnValue());

    uint32_t taskId = 0U;
    rtError_t error = engine.ProcLogicCqUntilEmpty(stm, taskId);
    EXPECT_EQ(error, RT_ERROR_LOST_HEARTBEAT);
    GlobalMockObject::reset();
}

TEST_F(CloudV2StarsEngineTest, ProcLogicCqUntilEmpty_MutiTaskReport)
{
    const ScopedMonitorPause pauseMonitor(static_cast<StarsEngine*>(engine_));
    Stream* const stm = stream_;
    StarsEngine engine(device_);
    rtCqReport_t report[RT_MILAN_MAX_QUERY_CQE_NUM] = {};
    uint8_t* reportInfo = reinterpret_cast<uint8_t*>(report);
    uint32_t cnt = 1U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_MULTIPLE_TASK;
    task.sqeNum = 2U;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(&task));

    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::LogicCqReportV2)
        .stubs()
        .with(mockcpp::any(), outBound(reportInfo), mockcpp::any(), outBound(cnt))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Engine::ReportHeartBreakProcV2)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_LOST_HEARTBEAT));
    MOCKER_CPP(&StarsEngine::ProcMultipleTaskLogicCqReport).stubs().will(returnValue(false));
    MOCKER_CPP(&StarsEngine::ProcLogicCqReport).stubs().will(ignoreReturnValue());

    uint32_t taskId = 0U;
    rtError_t error = engine.ProcLogicCqUntilEmpty(stm, taskId);
    EXPECT_EQ(error, RT_ERROR_LOST_HEARTBEAT);
    GlobalMockObject::reset();
}

TEST_F(CloudV2StarsEngineTest, SendingProcReport_test)
{
    Stream* const stm = stream_;
    StarsEngine engine(device_);

    MOCKER_CPP(&StarsEngine::ProcLogicCqUntilEmpty).stubs().will(returnValue(RT_ERROR_LOST_HEARTBEAT));
    MOCKER_CPP(&StarsEngine::FinishedTaskReclaim).stubs().will(returnValue(RT_ERROR_NONE));

    bool orgIsNeedRecvCqe = stm->isNeedRecvCqe_;
    stm->SetNeedRecvCqeFlag(true);
    uint32_t taskId = 0U;
    rtError_t error = engine.SendingProcReport(stm, false, 0U, taskId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();

    MOCKER_CPP(&StarsEngine::ProcLogicCqUntilEmpty).stubs().will(returnValue(RT_ERROR_NONE));
    error = engine.SendingProcReport(stm, false, 0U, taskId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();
    stm->SetNeedRecvCqeFlag(orgIsNeedRecvCqe);
}

TEST_F(CloudV2StarsEngineTest, ProcReport_test)
{
    Stream* const stm = stream_;
    StarsEngine engine(device_);

    rtCqReport_t logicReport[RT_MILAN_MAX_QUERY_CQE_NUM] = {};
    rtCqReport_t& report = logicReport[0];
    report.taskId = 1U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_MULTIPLE_TASK;
    task.sqeNum = 2U;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(&task));
    MOCKER_CPP(&StarsEngine::ProcMultipleTaskLogicCqReport).stubs().will(returnValue(true));

    bool isFinished = false;
    engine.ProcReport(0U, false, 1U, logicReport, isFinished, 0U);
    EXPECT_EQ(isFinished, true);
    GlobalMockObject::reset();
}

void UserDefineDvppGrpCb(rtDvppGrpRptInfo_t* rptInfo)
{
    (void)rptInfo;
    std::cout << "User define callback." << std::endl;
}

TEST_F(CloudV2StarsEngineTest, CommonTaskReportLogicCq_test)
{
    Stream* const stm = stream_;
    StarsEngine engine(device_);
    rtCqReport_t report;

    MOCKER_CPP(&StarsEngine::ProcReportIsVpcErrorAndRetry).stubs().will(returnValue(true));

    rtError_t error = engine.CommonTaskReportLogicCq(report, nullptr);
    EXPECT_EQ(error, RT_ERROR_STREAM_SYNC_TIMEOUT);
    GlobalMockObject::reset();

    MOCKER_CPP(&StarsEngine::ProcLogicCqReport).stubs();
    error = engine.CommonTaskReportLogicCq(report, UserDefineDvppGrpCb);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();
}

TEST_F(CloudV2StarsEngineTest, ReportLogicCq_test)
{
    Stream* const stm = stream_;
    StarsEngine engine(device_);
    rtCqReport_t report;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_MULTIPLE_TASK;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(&task));
    MOCKER_CPP(&StarsEngine::CommonTaskReportLogicCq).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = engine.ReportLogicCq(report, UserDefineDvppGrpCb);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();
}

TEST_F(CloudV2StarsEngineTest, Run_WithWrongThreadType)
{
    std::unique_ptr<Engine> engine = std::make_unique<StarsEngine>(device_);
    uint32_t threadType = 5U;
    void* const typeParm = reinterpret_cast<void*>(static_cast<uintptr_t>(threadType));
    std::unique_ptr<Thread> testThread(OsalFactory::CreateThread("test_thread", engine.get(), typeParm));
    EXPECT_NE(testThread, nullptr);
    rtError_t error = testThread->Start();
    EXPECT_EQ(error, EN_OK);
    EXPECT_EQ(engine->CheckMonitorThreadAlive(), false);
    testThread->Join();
}

TEST_F(CloudV2StarsEngineTest, DvppWaitGroup_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    StarsEngine engine(device);

    rtCqReport_t report[RT_MILAN_MAX_QUERY_CQE_NUM] = {};
    uint8_t* reportInfo = reinterpret_cast<uint8_t*>(report);
    uint32_t cnt = 0U;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::LogicCqReportV2)
        .stubs()
        .with(mockcpp::any(), outBound(reportInfo), mockcpp::any(), outBound(cnt))
        .will(returnValue(RT_ERROR_NONE));

    DvppGrp* grp = new DvppGrp(device, 0);
    rtDvppGrpCallback callBackFunc;
    rtError_t error = engine.DvppWaitGroup(grp, callBackFunc, 0);
    EXPECT_EQ(error, RT_ERROR_STREAM_SYNC_TIMEOUT);
    delete stream;
    delete device;
    delete grp;
    GlobalMockObject::reset();
}

TEST_F(CloudV2StarsEngineTest, CreateRecycleThread_failed)
{
    RawDevice* device = new RawDevice(0);
    StarsEngine engine(device);
    MOCKER(mmCreateTaskWithThreadAttr).stubs().will(returnValue(-1));
    rtError_t error = engine.CreateRecycleThread();
    EXPECT_EQ(error, RT_ERROR_MEMORY_ALLOCATION);

    MOCKER(mmSemInit).stubs().will(returnValue(-1));
    error = engine.CreateRecycleThread();
    EXPECT_EQ(error, RT_ERROR_MEMORY_ALLOCATION);
    delete device;
    GlobalMockObject::reset();
}

TEST_F(CloudV2StarsEngineTest, MonitorTaskReclaim_taskRecycle)
{
    rtError_t error;
    StarsEngine engine(device_);
    device_->SetMonitorExitFlag(true);
    bool oldMonitorFlag = device_->GetMonitorExitFlag();
    rtStream_t streamHandle;
    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    stream->pendingNum_.Set(1U);
    device_->SetMonitorExitFlag(false);
    MOCKER_CPP(&StarsEngine::TaskReclaimByStreamId).stubs().will(returnValue(RT_ERROR_NONE));
    error = engine.MonitorTaskReclaim(stream->Id_());
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream->pendingNum_.Set(0U);
    device_->SetMonitorExitFlag(oldMonitorFlag);
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2StarsEngineTest, StarsResumeRtsq_RT_STARS_EXIST_ERROR)
{
    uint32_t taskId = 0U;
    RawDevice* device = new RawDevice(0);
    StarsEngine engine(device);
    rtCqReport_t logicCq = {0};
    logicCq.errorType = 0;
    logicCq.taskId = taskId;
    logicCq.streamId = stream_->Id_();
    logicCq.errorType = 0U;
    rtError_t ret = engine.StarsResumeRtsq(logicCq, 0U, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2StarsEngineTest, StarsResumeRtsq_01)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    StarsEngine engine(device);
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    stream->device_ = device;

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqHead).stubs().will(returnValue(RT_ERROR_NONE));

    uint16_t tail = 1;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqTail)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(tail))
        .will(returnValue(RT_ERROR_NONE));

    TaskInfo reportTask = {};
    rtCqReport_t report = {0};
    reportTask.type = TS_TASK_TYPE_FUSION_KERNEL;
    reportTask.stream = stream;
    report.sqeType = RT_DAVID_SQE_TYPE_NOTIFY_WAIT;
    report.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    report.errorCode = TS_ERROR_END_OF_SEQUENCE;
    ret = engine.StarsResumeRtsq(report, 0U, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(CloudV2StarsEngineTest, WaitTask3)
{
    uint32_t recycleTaskId = 0;
    rtError_t ret;
    TaskInfo task0 = {};
    task0.stream = stream_;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    Kernel* aicKernel3 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task0, aicKernel3, aicKernel3->GetKernelAttrType(), 1, nullptr);
    delete aicKernel3;
    task0.u.aicTaskInfo.kernel = kernel;
    ret = engine_->SubmitTask(&task0);

    MOCKER_CPP_VIRTUAL(engine_, &Engine::SubmitTask).stubs().will(returnValue(RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL));
    stream_->Context_()->SetFailureError(0);
    ret = stream_->StarsWaitForTask(10, true, -1);
    EXPECT_EQ(ret, RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL);

    delete kernel;
}

TEST_F(CloudV2StarsEngineTest, WaitTask4)
{
    uint32_t recycleTaskId = 0;
    rtError_t ret;
    TaskInfo task0 = {};
    task0.stream = stream_;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    Kernel* aicKernel4 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task0, aicKernel4, aicKernel4->GetKernelAttrType(), 1, nullptr);
    delete aicKernel4;
    task0.u.aicTaskInfo.kernel = kernel;
    ret = engine_->SubmitTask(&task0);

    MOCKER_CPP_VIRTUAL(engine_, &Engine::SubmitTask).stubs().will(returnValue(RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL));
    stream_->Context_()->SetFailureError(0);
    ret = stream_->StarsWaitForTask(10, true, -1);
    EXPECT_EQ(ret, RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL);

    delete kernel;
}

TEST_F(CloudV2StarsEngineTest, WaitTask5)
{
    uint32_t recycleTaskId = 0;
    rtError_t ret;
    TaskInfo task0 = {};
    task0.stream = stream_;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);
    Kernel* aicKernel5 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task0, aicKernel5, aicKernel5->GetKernelAttrType(), 1, nullptr);
    delete aicKernel5;
    task0.u.aicTaskInfo.kernel = kernel;
    ret = engine_->SubmitTask(&task0);

    MOCKER_CPP_VIRTUAL(engine_, &Engine::SubmitTask).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    stream_->Context_()->SetFailureError(0);
    ret = stream_->StarsWaitForTask(10, true, -1);
    EXPECT_EQ(ret, RT_ERROR_STREAM_SYNC_TIMEOUT);

    delete kernel;
}

TEST_F(CloudV2StarsEngineTest, ClearSerId)
{
    rtError_t error;
    uint32_t sendSqeNum = 1;

    TaskInfo* const workTask = device_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_EVENT_RECORD, error);
    error = EventRecordTaskInit(workTask, nullptr, false, INVALID_EVENT_ID);
    EXPECT_NE(error, RT_ERROR_NONE);
    device_->GetTaskFactory()->SetSerialId(stream_, workTask);
    device_->GetTaskFactory()->ClearSerialVecId(stream_);
}

TEST_F(CloudV2StarsEngineTest, ReportRasProc)
{
    faultEventFlag = 1;
    RawDevice device(0);
    device.SetDeviceRas(false);
    TaskInfo task = {};
    task.stream = stream_;
    GetMteErrFromCqeStatus(&task, &device, TS_SDMA_STATUS_DDRC_ERROR);
    EXPECT_EQ(task.mte_error, TS_ERROR_SDMA_LINK_ERROR);
    task.mte_error = 0U;

    GetMteErrFromCqeStatus(&task, &device, TS_SDMA_STATUS_LINK_ERROR);
    EXPECT_EQ(task.mte_error, TS_ERROR_SDMA_LINK_ERROR);
    task.mte_error = 0U;

    GetMteErrFromCqeStatus(&task, &device, TS_SDMA_STATUS_POISON_ERROR);
    EXPECT_EQ(task.mte_error, TS_ERROR_SDMA_LINK_ERROR);
    task.mte_error = 0U;
    faultEventFlag = 0;

    reportRasProcFlag = 1;
    StarsEngine engine(&device);
    rtError_t ret = ((Runtime*)Runtime::Instance())->CreateReportRasThread();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    mmSleep(400U);
    device.SetDeviceRas(true);
    MOCKER(halGetFaultEvent).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    GetMteErrFromCqeStatus(&task, &device, TS_SDMA_STATUS_POISON_ERROR);
    EXPECT_EQ(task.mte_error, TS_ERROR_SDMA_POISON_ERROR);
    task.mte_error = 0U;
    ((Runtime*)Runtime::Instance())->DestroyReportRasThread();
    reportRasProcFlag = 0;

    reportRasProcFlag = 2;
    ret = ((Runtime*)Runtime::Instance())->CreateReportRasThread();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    mmSleep(1200U);
    GetMteErrFromCqeStatus(&task, &device, TS_SDMA_STATUS_POISON_ERROR);
    EXPECT_EQ(task.mte_error, TS_ERROR_SDMA_POISON_ERROR);
    task.mte_error = 0U;
    ((Runtime*)Runtime::Instance())->DestroyReportRasThread();
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_WORKING;
    reportRasProcFlag = 0;

    reportRasProcFlag = 3;
    ret = ((Runtime*)Runtime::Instance())->CreateReportRasThread();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    mmSleep(1200U);
    ((Runtime*)Runtime::Instance())->DestroyReportRasThread();
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_WORKING;
    reportRasProcFlag = 0;

    reportRasProcFlag = 4;
    ret = ((Runtime*)Runtime::Instance())->CreateReportRasThread();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    mmSleep(1200U);
    ((Runtime*)Runtime::Instance())->DestroyReportRasThread();
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_WORKING;
    reportRasProcFlag = 0;

    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_NOT_SUPPORT;
    SetTaskMteErr(&task, &device);
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_WORKING;

    device.SetDeviceRas(true);
    SetTaskMteErr(&task, &device);
}

TEST_F(CloudV2StarsEngineTest, ReportRasProc_no_support)
{
    reportRasProcFlag = 2;
    RawDevice device(0);
    StarsEngine engine(&device);
    rtError_t ret = ((Runtime*)Runtime::Instance())->CreateReportRasThread();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    mmSleep(400U);
    ((Runtime*)Runtime::Instance())->DestroyReportRasThread();
    reportRasProcFlag = 0;
}

TEST_F(CloudV2StarsEngineTest, TestMemUceError)
{
    EXPECT_EQ(HasMemUceErr(nullptr), false);
    EXPECT_EQ(HasMemUceErr(device_), true);

    faultEventFlag = 2;
    EXPECT_EQ(HasMemUceErr(device_), false);

    checkProcessStatusFlag = 1;
    EXPECT_EQ(HasMemUceErr(device_), false);

    checkProcessStatusFlag = 2;
    EXPECT_EQ(HasMemUceErr(device_), false);

    faultEventFlag = 3;
    EXPECT_EQ(HasMemUceErr(device_), false);

    checkProcessStatusFlag = 0;
    faultEventFlag = 0;

    RawDevice device(0);
    device.SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    TaskFailCallBack(0, 0, 0, RT_ERROR_DEVICE_TASK_ABORT, &device);
}

TEST_F(CloudV2StarsEngineTest, ProcessStarsSdmaErrorInfoNotSupport)
{
    StarsEngine engine(device_);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_NOT_SUPPORT;
    device_->SetDeviceRas(false);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfo[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    rtError_t ret = DeviceErrorProc::ProcessStarsSdmaErrorInfo(&errorInfo, 0, device_, nullptr);
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_WORKING;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(CloudV2StarsEngineTest, MonitorForWatchDog_02)
{
    rtError_t error;
    uint16_t streamId;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    StarsEngine engine(device_);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device_);
    EXPECT_NE(errorProc, nullptr);
    MOCKER_CPP_VIRTUAL((RawDevice*)device_, &RawDevice::ReportRingBuffer)
        .stubs()
        .will(returnValue(RT_ERROR_TASK_MONITOR));
    error = device_->ReportRingBuffer(&streamId);
    EXPECT_EQ(error, RT_ERROR_TASK_MONITOR);
    engine.MonitorForWatchDog(device_);
    delete errorProc;
}
