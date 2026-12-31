/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <atomic>
#include <iostream>
#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#define private public
#define protected public
#include "api.hpp"
#include "api_impl_david.hpp"
#include "engine.hpp"
#include "stream.hpp"
#include "runtime.hpp"
#include "raw_device.hpp"
#include "task_info.hpp"
#include "context.hpp"
#include "stream_david.hpp"
#include "thread_local_container.hpp"
#undef private
#undef protected
#include "model_c.hpp"
#include "program.hpp"
#include "task.hpp"
#include "securec.h"
#include "npu_driver.hpp"
#include "../../rt_utest_config_define.hpp"
#include "stars_david.hpp"
#include "rt_unwrap.h"
#include "runtime_dump_task.h"
#include "model_maintaince_task.h"
#include "model_to_aicpu_task.h"
#include "stub/hal_stub.h"
#include "rt_utest_david_fixture_helper.h"
#include "jetty_manager.h"
#include "stream_jetty_handler.h"
#include "stream_c.hpp"
#include "notify_task.h"
#include "notify.hpp"
#include "task_david.hpp"
#include "task_recycle.hpp"
#include "stars_david_task.hpp"
#include "memcpy_c.hpp"
#include "memory_task.h"
#include "stream_task_c.hpp"

using namespace testing;
using namespace cce::runtime;
static rtChipType_t g_chipType;

static TaskInfo g_mockTaskInfo = {};
static rtError_t AllocTaskInfoSuccessMock(TaskInfo** tsk, Stream* stm, uint32_t& pos)
{
    *tsk = &g_mockTaskInfo;
    pos = 0U;
    return RT_ERROR_NONE;
}

class TaskTestDavidModelC : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(true);
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtInstance->SetConnectUbFlag(false);
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        rtInstance->SetDisableThread(false);
        rtInstance->SetConnectUbFlag(false);
    }

    virtual void SetUp()
    {
        Driver* driver = MockDavidDriverSetup();

        bool enable = false;
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqEnable)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
            .will(returnValue(RT_ERROR_NONE));

        MOCKER_CPP_VIRTUAL(driver, &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));
        SetupDavidDeviceAndEngine(device_, engine_);

        rtError_t res = rtStreamCreate(&streamHandle_, 0);
        EXPECT_EQ(res, RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);

        stream_->SetSqMemAttr(false);
        ((RawDevice*)(stream_->Device_()))->PrimaryStream_()->SetSqBaseAddr(0U);
    }

    virtual void TearDown()
    {
        while (stream_->GetPendingNum() > 0) {
            stream_->pendingNum_.Sub(1U);
        }
        while (engine_->GetPendingNum() > 0) {
            engine_->pendingNum_.Set(0U);
        }
        rtStreamDestroy(streamHandle_);
        stream_ = nullptr;
        engine_ = nullptr;
        ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        rtDeviceReset(0);
        GlobalMockObject::reset();
    }

    rtModel_t CreateModel()
    {
        rtModel_t model = nullptr;
        EXPECT_EQ(rtModelCreate(&model, 0), RT_ERROR_NONE);
        return model;
    }

    void DestroyModel(rtModel_t model) { EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE); }

    rtStream_t CreateExtraStream()
    {
        rtStream_t stream;
        EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
        return stream;
    }

    void DestroyExtraStream(rtStream_t stream) { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); }

    void MockIsSupportFeatureFalse()
    {
        MOCKER_CPP_VIRTUAL(device_, &Device::IsSupportFeature).stubs().will(returnValue(false));
    }

public:
    Device* device_ = nullptr;
    Stream* stream_ = nullptr;
    Engine* engine_ = nullptr;
    rtStream_t streamHandle_ = 0;
};

TEST_F(TaskTestDavidModelC, TestModelExecStreamHelpers)
{
    SyncRecordInfo recordId = {};
    EXPECT_EQ(ModelExecStreamAddEventRecord(stream_, 100, recordId), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(ModelExecStreamSync(stream_, recordId, 100, 0U), RT_ERROR_NONE);
}

TEST_F(TaskTestDavidModelC, TestModelDebugRegister_CheckTaskCanSendFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MockIsSupportFeatureFalse();
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    uint32_t streamId = 0U;
    uint32_t taskId = 0U;
    rtError_t ret = ModelDebugRegister(mdl, 0, nullptr, &streamId, &taskId, stream_);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelDebugRegister_AllocTaskInfoFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MockIsSupportFeatureFalse();
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(RT_ERROR_INVALID_VALUE), mockcpp::any(), mockcpp::any())
        .will(returnValue(static_cast<TaskInfo*>(nullptr)));

    uint32_t streamId = 0U;
    uint32_t taskId = 0U;
    rtError_t ret = ModelDebugRegister(mdl, 0, nullptr, &streamId, &taskId, stream_);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelDebugRegister_SyncTimeout)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MockIsSupportFeatureFalse();
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&g_mockTaskInfo));
    MOCKER(DebugRegisterTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));

    uint32_t streamId = 0U;
    uint32_t taskId = 0U;
    rtError_t ret = ModelDebugRegister(mdl, 0, nullptr, &streamId, &taskId, stream_);
    EXPECT_EQ(ret, RT_ERROR_STREAM_SYNC_TIMEOUT);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, ModelCreateEnablesDwqeWhenUbConnected)
{
    MOCKER_CPP_VIRTUAL(device_, &Device::IsSupportFeature).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    auto* const runtime = Runtime::Instance();
    const bool originalUb = runtime->GetConnectUbFlag();
    runtime->SetConnectUbFlag(true);
    ScopeGuard restoreUb([runtime, originalUb]() { runtime->SetConnectUbFlag(originalUb); });

    rtModel_t model = CreateModel();
    Model* const mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);
    EXPECT_TRUE(mdl->IsAutoSplitSq());
    EXPECT_TRUE(mdl->IsUseDwqe());
    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelDebugUnRegister_CheckTaskCanSendFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);
    mdl->SetDebugRegister(true);

    MockIsSupportFeatureFalse();
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t ret = ModelDebugUnRegister(mdl, stream_);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelDebugUnRegister_AllocTaskInfoFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);
    mdl->SetDebugRegister(true);

    MockIsSupportFeatureFalse();
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(RT_ERROR_INVALID_VALUE), mockcpp::any(), mockcpp::any())
        .will(returnValue(static_cast<TaskInfo*>(nullptr)));

    rtError_t ret = ModelDebugUnRegister(mdl, stream_);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelDebugUnRegister_SyncTimeout)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);
    mdl->SetDebugRegister(true);

    MockIsSupportFeatureFalse();
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&g_mockTaskInfo));
    MOCKER(DebugUnRegisterTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));

    rtError_t ret = ModelDebugUnRegister(mdl, stream_);
    EXPECT_EQ(ret, RT_ERROR_STREAM_SYNC_TIMEOUT);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestAicpuMdlDestroy_CheckTaskCanSendFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t ret = AicpuMdlDestroy(mdl);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestAicpuMdlDestroy_AllocTaskInfoFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(RT_ERROR_INVALID_VALUE), mockcpp::any(), mockcpp::any())
        .will(returnValue(static_cast<TaskInfo*>(nullptr)));

    rtError_t ret = AicpuMdlDestroy(mdl);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestAicpuMdlDestroy_SyncTimeout)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&g_mockTaskInfo));
    MOCKER(ModelToAicpuTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));

    rtError_t ret = AicpuMdlDestroy(mdl);
    EXPECT_EQ(ret, RT_ERROR_STREAM_SYNC_TIMEOUT);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestAicpuMdlDestroy_SyncError)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&g_mockTaskInfo));
    MOCKER(ModelToAicpuTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t ret = AicpuMdlDestroy(mdl);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestMdlBindTaskSubmit_CheckTaskCanSendFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    rtStream_t stream = CreateExtraStream();
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t ret = MdlBindTaskSubmit(mdl, stm, 0U);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyExtraStream(stream);
    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestMdlBindTaskSubmit_MaintainceTaskInitFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    rtStream_t stream = CreateExtraStream();
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&g_mockTaskInfo));
    MOCKER(DavidModelMaintainceTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER(TaskUnInitProc).stubs();
    MOCKER(TaskRollBack).stubs();

    rtError_t ret = MdlBindTaskSubmit(mdl, stm, 0U);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyExtraStream(stream);
    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestMdlBindTaskSubmit_SendTaskFail)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    rtStream_t stream = CreateExtraStream();
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&g_mockTaskInfo));
    MOCKER(DavidModelMaintainceTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER(TaskUnInitProc).stubs();
    MOCKER(TaskRollBack).stubs();

    rtError_t ret = MdlBindTaskSubmit(mdl, stm, 0U);
    EXPECT_NE(ret, RT_ERROR_NONE);

    DestroyExtraStream(stream);
    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelAddEndGraph_EndGraphNumExceed)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    mdl->IncEndGraphNum();

    rtError_t ret = ModelAddEndGraph(mdl, stream_, 0U);
    EXPECT_EQ(ret, RT_ERROR_MODEL_ENDGRAPH);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelAddEndGraph_StreamNotBoundToModel)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    rtError_t ret = ModelAddEndGraph(mdl, stream_, 0U);
    EXPECT_EQ(ret, RT_ERROR_STREAM_INVALID);

    DestroyModel(model);
}

TEST_F(TaskTestDavidModelC, TestModelLoadCompleteByStream_SubmitLoadCompleteDirectly)
{
    rtModel_t model = CreateModel();
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    mdl->streams_.push_front(stream_);
    stream_->SetModel(mdl);

    mdl->isModelComplete_ = true;
    mdl->SetModelExecutorType(EXECUTOR_AICPU);

    MockIsSupportFeatureFalse();
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&g_mockTaskInfo));
    MOCKER(DavidModelMaintainceTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t ret = ModelLoadCompleteByStream(mdl);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    mdl->streams_.remove(stream_);
    stream_->SetModel(nullptr);
    DestroyModel(model);
}

class ModelTaskUpdateMissingTaskTest : public TaskTestDavidModelC, public testing::WithParamInterface<bool> {
protected:
    void SetUp() override
    {
        TaskTestDavidModelC::SetUp();
        oldSplitCtx_ = stream_->GetAutoSplitCtx();
        oldAutoSplit_ = stream_->IsAutoSplitSq();
        oldIsSlave_ = stream_->IsSlaveStream();
        slaveHandle_ = CreateExtraStream();
        slave_ = rt_ut::UnwrapOrNull<Stream>(slaveHandle_);
        ASSERT_NE(slave_, nullptr);
        // Normal David streams do not allocate the map used by model-update task recording.
        ASSERT_GT(slave_->GetSqDepth(), 2U);
        ASSERT_EQ(slave_->AllocPosToTaskIdMap(), RT_ERROR_NONE);
    }

    void TearDown() override
    {
        stream_->SetAutoSplitCtx(oldSplitCtx_);
        stream_->SetAutoSplitSq(oldAutoSplit_);
        stream_->SetIsSlaveStream(oldIsSlave_);
        // Restore real task allocation and lookup before destroying either stream.
        GlobalMockObject::verify();
        if (slave_ != nullptr) {
            // The recorded IDs belong to injected lookup results, not allocated tasks.
            slave_->ResetHostResourceForPersistentStream();
            DestroyExtraStream(slaveHandle_);
        }
        TaskTestDavidModelC::TearDown();
    }

    rtStream_t slaveHandle_ = nullptr;
    Stream* slave_ = nullptr;
    AutoSplitSqContext* oldSplitCtx_ = nullptr;
    bool oldAutoSplit_ = false;
    bool oldIsSlave_ = false;
    AutoSplitSqContext splitCtx_ = {};
    TaskInfo updateTask_ = {};
    TaskInfo missingTask_ = {};
    TaskInfo matchingTask_ = {};
};

TEST_P(ModelTaskUpdateMissingTaskTest, SkipsMissingTasksAndSelectsDestinationStream)
{
    constexpr uint32_t targetTaskSn = 123U;
    InitByStream(&missingTask_, slave_);
    missingTask_.id = 10U;
    InitByStream(&matchingTask_, slave_);
    matchingTask_.id = 11U;
    matchingTask_.taskSn = targetTaskSn;
    ASSERT_EQ(slave_->StarsAddTaskToStreamForModelUpdate(&missingTask_, 1U), RT_ERROR_NONE);
    ASSERT_EQ(slave_->StarsAddTaskToStreamForModelUpdate(&matchingTask_, 1U), RT_ERROR_NONE);
    ASSERT_NE(stream_->Id_(), slave_->Id_());

    splitCtx_.slaveStreams.push_back(slave_);
    stream_->SetAutoSplitCtx(&splitCtx_);
    stream_->SetAutoSplitSq(true);
    stream_->SetIsSlaveStream(false);
    MOCKER_CPP(&TaskFactory::GetTask)
        .expects(once())
        .with(eq(slave_->Id_()), eq(missingTask_.id))
        .will(returnValue(static_cast<TaskInfo*>(nullptr)));
    TaskInfo* followingTask = GetParam() ? &matchingTask_ : nullptr;
    MOCKER_CPP(&TaskFactory::GetTask)
        .expects(once())
        .with(eq(slave_->Id_()), eq(matchingTask_.id))
        .will(returnValue(followingTask));

    PlainProgram program;
    Program* programBase = &program;
    rtMdlTaskUpdateInfo_t para = {};
    para.hdl = rt_ut::InitAndExportHandle<rtBinHandle>(programBase);
    MOCKER_CPP(&Program::CopyTilingTabToDev).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    InitByStream(&updateTask_, stream_);
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&updateTask_));
    MOCKER(DavidSendTask).expects(once()).with(eq(&updateTask_), eq(stream_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(MdlTaskUpdate(stream_, targetTaskSn, stream_, &para), RT_ERROR_NONE);
    EXPECT_EQ(updateTask_.type, TS_TASK_TYPE_MODEL_TASK_UPDATE);
    const uint16_t expectedStreamId = static_cast<uint16_t>(GetParam() ? slave_->Id_() : stream_->Id_());
    EXPECT_EQ(updateTask_.u.mdlUpdateTask.desStreamId, expectedStreamId);
    EXPECT_EQ(updateTask_.u.mdlUpdateTask.destaskId, targetTaskSn);
    EXPECT_EQ(updateTask_.u.mdlUpdateTask.exeStreamId, static_cast<uint16_t>(stream_->Id_()));
}

INSTANTIATE_TEST_SUITE_P(NullTaskLookup, ModelTaskUpdateMissingTaskTest, testing::Values(true, false));

class NormalModelExclusiveJettyTest : public TaskTestDavidModelC {
protected:
    static rtError_t CreateJetty(Driver*, uint32_t, uint32_t, uint32_t, uint32_t, uint64_t* handle)
    {
        *handle = ++nextJettyHandle_;
        return RT_ERROR_NONE;
    }

    static rtError_t CheckTailDoorbell(const rtUbDbInfo_t* const info, Stream* const, const uint16_t)
    {
        EXPECT_EQ(info->info[0].piValue, 28U);
        return RT_ERROR_NONE;
    }

    static void PrepareBoundStream(Model* model, Stream* stream)
    {
        // 自动切分且未下发 TS 绑定的流可直接走 Runtime 解绑流程。
        model->Context_()->RemoveStream(stream);
        stream->SetModel(model);
        stream->SetAutoSplitSq(true);
        stream->SetIsTsBind(false);
    }

    void FailEndGraph()
    {
        TaskInfo failed = {};
        failed.stream = stream_;
        failed.errorCode = TS_ERROR_TASK_TIMEOUT;
        failed.u.endGraphNotifyWaitTask.endGraphModel = model_;
        ReleaseResourceForEndGraphNotifyWaitTaskOnlModel(&failed);
    }

    void ExpectTwoSubmissions(TaskInfo& task)
    {
        model_->SetModelExecutorType(EXECUTOR_AICPU);
        InitByStream(&task, stream_);
        MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                       &Stream::AllocTask))
            .stubs()
            .will(returnValue(&task));
        MOCKER(ModelToAicpuTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER(DavidSendTask).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
        MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    }

    void SetUp() override
    {
        TaskTestDavidModelC::SetUp();
        nextJettyHandle_ = 0ULL;
        previousUbFlag_ = Runtime::Instance()->GetConnectUbFlag();
        Runtime::Instance()->SetConnectUbFlag(true);
        Driver* driver = device_->Driver_();
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaJettyCreate).stubs().will(invoke(CreateJetty));
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaJettyQuery).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaJettyDestroy).defaults().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaWqeFill).defaults().will(returnValue(RT_ERROR_NONE));

        RawDevice* rawDevice = static_cast<RawDevice*>(device_);
        previousManager_ = std::move(rawDevice->jettyManager_);
        rawDevice->jettyManager_ = std::make_unique<JettyManager>(device_->Id_());
        modelHandle_ = CreateModel();
        model_ = rt_ut::UnwrapOrNull<Model>(modelHandle_);
        ASSERT_NE(model_, nullptr);
        model_->ModelPushFrontStream(stream_);
        stream_->SetModel(model_);
        model_->SetModelLoadCompleteFlag(true);
        JettyManager* manager = device_->GetJettyManager();
        jettyContext_ = manager->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
        ASSERT_NE(jettyContext_, nullptr);
        ASSERT_EQ(jettyContext_->modelType, ModelType::RT_MODEL_NORMAL);
        jettyContext_->filledWqeCount = 100U;
        jettyContext_->capacity = 2048U;
        jettyContext_->wqeBuffers.emplace_back(new uint8_t[2048U * 64U]());
        jettyContext_->jettyHandleList.emplace_back(128U, 0ULL);
        ASSERT_EQ(manager->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {128U}), RT_ERROR_NONE);
        ASSERT_EQ(manager->BindJettyForStream(stream_->Id_(), model_, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    }

    void TearDown() override
    {
        if (model_ != nullptr) {
            model_->ModelRemoveStream(stream_);
            stream_->SetModel(nullptr);
        }
        if (modelHandle_ != nullptr) {
            DestroyModel(modelHandle_);
        }
        static_cast<RawDevice*>(device_)->jettyManager_ = std::move(previousManager_);
        nextJettyHandle_ = 0ULL;
        Runtime::Instance()->SetConnectUbFlag(previousUbFlag_);
        GlobalMockObject::verify();
        TaskTestDavidModelC::TearDown();
    }

    Model* model_ = nullptr;
    rtModel_t modelHandle_ = nullptr;
    StreamJettyContext* jettyContext_ = nullptr;
    std::unique_ptr<JettyManager> previousManager_;
    bool previousUbFlag_ = false;
    static uint64_t nextJettyHandle_;
};

uint64_t NormalModelExclusiveJettyTest::nextJettyHandle_ = 0ULL;

TEST_F(NormalModelExclusiveJettyTest, ModelOwnsJettyBeforeAndAfterExecution)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    JettyManager* const manager = device_->GetJettyManager();
    const uint64_t handle = jettyContext_->jettyHandleList.front().second;
    MOCKER(StreamUbDbSend).expects(never());
    for (bool executed : {false, true}) {
        model_->SetNeedUpdateUBPi(executed);
        uint32_t released = 1U;
        EXPECT_EQ(model_->TryRecycleResource(type, released), RT_ERROR_NONE);
        EXPECT_EQ(released, 0U);
        EXPECT_EQ(model_->Context_()->TryRecycleModelJettyResource(nullptr, type), RT_ERROR_NONE);
        EXPECT_EQ(StreamJettyHandler::RecycleJetty(stream_, type, released), RT_ERROR_NONE);
        EXPECT_EQ(released, 0U);
        EXPECT_EQ(model_->GetNeedUpdateUBPi(), executed);
        EXPECT_EQ(jettyContext_->jettyHandleList.front().second, handle);
    }
    // 已创建的队列被当前模型独占，池中没有其他空闲队列。
    EXPECT_EQ(manager->jettyPool_->GetJettyCount(type, 128U), 1U);
    JettyInfo info = {};
    EXPECT_EQ(manager->jettyPool_->AllocJetty(type, 128U, info), RT_ERROR_JETTY_POOL_NO_RESOURCES);
    ASSERT_EQ(manager->GetJettyInfoByHandle(handle, info), RT_ERROR_NONE);
    EXPECT_EQ(info.state, JettyState::BOUND);
}

TEST_F(NormalModelExclusiveJettyTest, UnbindDestroysJettyBeforeModelDeletion)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    JettyManager* const manager = device_->GetJettyManager();
    const uint64_t handle = jettyContext_->jettyHandleList.front().second;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .expects(once())
        .with(eq(device_->Id_()), eq(handle))
        .will(returnValue(RT_ERROR_NONE));
    jettyContext_->wqeBuffers.clear();
    PrepareBoundStream(model_, stream_);
    ScopeGuard restoreStream([&]() { stream_->SetAutoSplitSq(false); });
    ASSERT_EQ(rtModelUnbindStream(modelHandle_, streamHandle_), RT_ERROR_NONE);
    EXPECT_TRUE(model_->StreamList_().empty());
    EXPECT_EQ(manager->GetStreamJettyContext(stream_->Id_(), type), nullptr);
    JettyInfo info = {};
    EXPECT_EQ(manager->GetJettyInfoByHandle(handle, info), RT_ERROR_INVALID_VALUE);
    DestroyModel(modelHandle_);
    modelHandle_ = nullptr;
    model_ = nullptr;
}

TEST_F(NormalModelExclusiveJettyTest, FailedDriverDestroyDoesNotIncreaseCaptureCapacity)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    JettyManager* const manager = device_->GetJettyManager();
    const uint64_t handle = jettyContext_->jettyHandleList.front().second;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .expects(once())
        .will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    EXPECT_EQ(StreamJettyHandler::ReleaseJetty(stream_, type), RT_ERROR_DRV_NO_RESOURCES);
    ASSERT_EQ(manager->GetStreamJettyContext(stream_->Id_(), type), jettyContext_);
    EXPECT_EQ(jettyContext_->jettyHandleList.front().second, handle);

    CaptureModel capture(RT_MODEL_CAPTURE_MODEL);
    capture.context_ = stream_->Context_();
    Stream other(device_, 0U);
    const int32_t originalId = other.Id_();
    other.streamId_ = stream_->Id_() + 1;
    capture.ModelPushFrontStream(&other);
    ScopeGuard removeStream([&]() {
        capture.ModelRemoveStream(&other);
        other.streamId_ = originalId;
    });
    auto* const ctx = manager->GetOrCreateStreamJettyContext(&other, type);
    ASSERT_NE(ctx, nullptr);
    ctx->filledWqeCount = 100U;
    ctx->jettyHandleList.emplace_back(128U, 0ULL);
    EXPECT_EQ(manager->jettyPool_->GetJettyCount(type, 128U), 1U);
    EXPECT_EQ(manager->CheckJettyResourcesForCaptureModel(&capture), RT_ERROR_JETTY_POOL_NO_RESOURCES);

    ASSERT_EQ(manager->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    ctx->filledWqeCount = 64U;
    ctx->jettyHandleList.front().first = 64U;
    EXPECT_EQ(manager->CheckJettyResourcesForCaptureModel(&capture), RT_ERROR_NONE);
}

TEST_F(NormalModelExclusiveJettyTest, DestroyOnlyReleasesHandlesOwnedByThatModel)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    JettyManager* const manager = device_->GetJettyManager();
    const uint64_t firstHandle = jettyContext_->jettyHandleList.front().second;
    rtModel_t otherHandle = CreateModel();
    Model* const other = rt_ut::UnwrapOrNull<Model>(otherHandle);
    ASSERT_NE(other, nullptr);
    rtStream_t otherStreamHandle = CreateExtraStream();
    Stream* const otherStream = rt_ut::UnwrapOrNull<Stream>(otherStreamHandle);
    ASSERT_NE(otherStream, nullptr);
    other->ModelPushFrontStream(otherStream);
    PrepareBoundStream(other, otherStream);
    StreamJettyContext* const second = manager->GetOrCreateStreamJettyContext(otherStream, type);
    ASSERT_NE(second, nullptr);
    second->filledWqeCount = 64U;
    second->jettyHandleList.emplace_back(64U, 0ULL);
    ASSERT_EQ(manager->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    ASSERT_EQ(manager->BindJettyForStream(otherStream->Id_(), other, type), RT_ERROR_NONE);
    const uint64_t secondHandle = second->jettyHandleList.front().second;
    ASSERT_NE(firstHandle, secondHandle);
    DestroyModel(otherHandle);
    EXPECT_EQ(manager->GetStreamJettyContext(otherStream->Id_(), type), nullptr);
    JettyInfo info = {};
    EXPECT_EQ(manager->GetJettyInfoByHandle(secondHandle, info), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(manager->GetJettyInfoByHandle(firstHandle, info), RT_ERROR_NONE);
    EXPECT_EQ(info.state, JettyState::BOUND);
    otherStream->SetAutoSplitSq(false);
    DestroyExtraStream(otherStreamHandle);
}

TEST_F(NormalModelExclusiveJettyTest, FailedLoadKeepsBothDirectionsAndRetriesWithSameHandles)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_D2D_IN_BOARD;
    JettyManager* const manager = device_->GetJettyManager();
    const uint64_t firstHandle = jettyContext_->jettyHandleList.front().second;
    auto* second = manager->GetOrCreateStreamJettyContext(stream_, type);
    ASSERT_NE(second, nullptr);
    second->filledWqeCount = 64U;
    second->jettyHandleList.emplace_back(64U, 0ULL);
    second->wqeBuffers.emplace_back(new uint8_t[2048U * 64U]());
    model_->SetModelExecutorType(EXECUTOR_AICPU);
    MockIsSupportFeatureFalse();
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeFill)
        .expects(exactly(4))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE))
        .then(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(ModelLoadCompleteByStream(model_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(jettyContext_->jettyHandleList.front().second, firstHandle);
    const uint64_t secondHandle = second->jettyHandleList.front().second;
    ASSERT_NE(secondHandle, 0ULL);
    ASSERT_EQ(ModelLoadCompleteByStream(model_), RT_ERROR_NONE);
    EXPECT_EQ(jettyContext_->jettyHandleList.front().second, firstHandle);
    EXPECT_EQ(second->jettyHandleList.front().second, secondHandle);
    EXPECT_EQ(manager->jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_H2D, 128U), 1U);
    EXPECT_EQ(manager->jettyPool_->GetJettyCount(type, 64U), 1U);
}

TEST_F(NormalModelExclusiveJettyTest, FailedRebindStopsSubmissionAndKeepsRetryFlag)
{
    FailEndGraph();
    MOCKER_CPP(&JettyManager::PreAllocJetty).expects(once()).will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    MOCKER(CheckTaskCanSend).expects(never());
    EXPECT_EQ(ModelSubmitExecuteTask(model_, nullptr, stream_), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_TRUE(model_->GetNeedRebindJetty());
    EXPECT_FALSE(model_->GetNeedUpdateUBPi());
    EXPECT_EQ(jettyContext_->jettyHandleList.front().second, 0ULL);
}

TEST_F(NormalModelExclusiveJettyTest, FailedSubmitKeepsPiUpdateFlag)
{
    ASSERT_EQ(StreamJettyHandler::RefreshModelJettyInfoList(model_), RT_ERROR_NONE);
    model_->SetNeedUpdateUBPi(true);
    MOCKER(StreamUbDbSend).expects(once()).will(invoke(CheckTailDoorbell));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(ModelSubmitExecuteTask(model_, nullptr, stream_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(model_->GetNeedUpdateUBPi());
    EXPECT_FALSE(model_->GetNeedRebindJetty());
}

TEST_F(NormalModelExclusiveJettyTest, CaptureBindRecyclesJettyWhenPoolExhausted)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    JettyManager* const manager = device_->GetJettyManager();
    CaptureModel capture(RT_MODEL_CAPTURE_MODEL);
    capture.context_ = model_->Context_();
    Stream other(device_, 0U);
    const int32_t originalId = other.Id_();
    other.streamId_ = stream_->Id_() + 1;
    capture.ModelPushFrontStream(&other);
    ScopeGuard removeStream([&]() {
        capture.ModelRemoveStream(&other);
        other.streamId_ = originalId;
    });
    StreamJettyContext* const ctx = manager->GetOrCreateStreamJettyContext(&other, type);
    ASSERT_NE(ctx, nullptr);
    ctx->filledWqeCount = 100U;
    ctx->jettyHandleList.emplace_back(128U, 0ULL);
    // GE 图与 aclgraph 图不并存；池耗尽时 capture 绑定允许等待，并通过回收其他图的队列后重试成功。
    JettyInfo recycledJetty = {};
    recycledJetty.handle = 128ULL;
    recycledJetty.depth = 128U;
    recycledJetty.type = type;
    recycledJetty.state = JettyState::BOUND;
    MOCKER_CPP(&JettyPool::AllocJetty)
        .expects(exactly(3))
        .with(eq(type), eq(128U), outBound(recycledJetty))
        .will(returnValue(RT_ERROR_JETTY_POOL_NO_RESOURCES))
        .then(returnValue(RT_ERROR_JETTY_POOL_NO_RESOURCES))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&JettyManager::PreAllocJetty).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Context::TryRecycleModelJettyResource)
        .expects(once())
        .with(eq(static_cast<const Model*>(&capture)), eq(type))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(manager->BindJettyForStream(other.Id_(), &capture, type), RT_ERROR_NONE);
    EXPECT_TRUE(ctx->HasBoundJetty());
    EXPECT_EQ(ctx->jettyHandleList.front().second, recycledJetty.handle);
}

TEST_F(NormalModelExclusiveJettyTest, CaptureAllocationRecyclesAfterPreallocationFailure)
{
    CaptureModel capture(RT_MODEL_CAPTURE_MODEL);
    capture.context_ = model_->Context_();
    JettyInfo recycledJetty = {};
    recycledJetty.handle = 64ULL;
    recycledJetty.depth = 64U;
    recycledJetty.type = JettyType::JETTY_TYPE_H2D;
    recycledJetty.state = JettyState::BOUND;
    MOCKER_CPP(&JettyPool::AllocJetty)
        .expects(exactly(3))
        .with(eq(JettyType::JETTY_TYPE_H2D), eq(64U), outBound(recycledJetty))
        .will(returnValue(RT_ERROR_JETTY_POOL_NO_RESOURCES))
        .then(returnValue(RT_ERROR_JETTY_POOL_NO_RESOURCES))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&JettyManager::PreAllocJetty).expects(exactly(2)).will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    MOCKER_CPP(&Context::TryRecycleModelJettyResource)
        .expects(once())
        .with(eq(static_cast<const Model*>(&capture)), eq(JettyType::JETTY_TYPE_H2D))
        .will(returnValue(RT_ERROR_NONE));
    JettyInfo info = {};
    EXPECT_EQ(
        device_->GetJettyManager()->AllocJettyWithRetry(JettyType::JETTY_TYPE_H2D, 64U, stream_->Id_(), &capture, info),
        RT_ERROR_NONE);
    EXPECT_EQ(info.handle, recycledJetty.handle);
    EXPECT_EQ(info.depth, recycledJetty.depth);
    EXPECT_EQ(info.type, recycledJetty.type);
    EXPECT_EQ(info.state, JettyState::BOUND);
}

class NormalModelMemcpyReservationTest : public NormalModelExclusiveJettyTest,
                                         public testing::WithParamInterface<bool> {
protected:
    void SetUp() override
    {
        NormalModelExclusiveJettyTest::SetUp();
        previousBindFlag_ = stream_->GetBindFlag();
        stream_->SetBindFlag(true);
        previousAutoSplitFlag_ = stream_->IsAutoSplitSq();
        previousSplitCtx_ = stream_->GetAutoSplitCtx();
        stream_->SetAutoSplitSq(true);
        stream_->SetAutoSplitCtx(&splitCtx_);
        jettyContext_->filledWqeCount = 127U;
        MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
        void* buffer = temporary_;
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostMemAlloc)
            .stubs()
            .with(outBoundP(&buffer, sizeof(buffer)))
            .will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    }

    void TearDown() override
    {
        if (!jettyContext_->taskWqeRecords.empty()) {
            TaskRollBack(stream_, jettyContext_->taskWqeRecords.back().first->id);
        }
        stream_->SetAutoSplitCtx(previousSplitCtx_);
        stream_->SetAutoSplitSq(previousAutoSplitFlag_);
        stream_->SetBindFlag(previousBindFlag_);
        NormalModelExclusiveJettyTest::TearDown();
    }

    rtError_t SubmitCopy()
    {
        uint64_t realSize = 0U;
        if (GetParam()) {
            return Memcpy2DAsync(nullptr, 8U, nullptr, 8U, 8U, 8U, RT_MEMCPY_HOST_TO_DEVICE, &realSize, stream_, 0U);
        }
        AsyncDmaBatchInfo batchInfo = {};
        batchInfo.count = 2U;
        uint64_t realCount = 0U;
        return MemcopyBatchAsync(batchInfo, &realCount, &realSize, stream_);
    }

    void CheckReservation(uint32_t firstPos, uint32_t expected)
    {
        jettyContext_->filledWqeCount = firstPos;
        AsyncWqeOutputPara converted = {};
        converted.wqeCnt = 2U;
        converted.fixedCnt = 2U;
        converted.fixedSize = 64U;
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert)
            .expects(once())
            .with(mockcpp::any(), mockcpp::any(), outBoundP(&converted, sizeof(converted)))
            .will(returnValue(RT_ERROR_NONE));
        const uint64_t previousBase = stream_->GetSqBaseAddr();
        stream_->SetSqBaseAddr(0ULL);
        ScopeGuard restoreBase([&]() { stream_->SetSqBaseAddr(previousBase); });
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetRunMode)
            .stubs()
            .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
        MOCKER_CPP_VIRTUAL(stream_, &Stream::StarsAddTaskToStream)
            .expects(once())
            .with(mockcpp::any(), eq(expected))
            .will(returnValue(RT_ERROR_NONE));
        rtDavidSqe_t mappedSq[3] = {};
        uint8_t* const previousSqeBuffer = stream_->GetSqeBuffer();
        const uint32_t previousSqeBufferSize = stream_->GetSqeBufferSize();
        stream_->SetSqeBuffer(reinterpret_cast<uint8_t*>(mappedSq));
        stream_->SetSqeBufferSize(sizeof(mappedSq));
        ScopeGuard restoreBuffer([&]() {
            stream_->SetSqeBuffer(previousSqeBuffer);
            stream_->SetSqeBufferSize(previousSqeBufferSize);
        });
        ASSERT_EQ(SubmitCopy(), RT_ERROR_NONE);
        ASSERT_EQ(jettyContext_->taskWqeRecords.size(), 1U);
        const auto& record = jettyContext_->taskWqeRecords.back();
        EXPECT_EQ(record.first->sqeNum, expected);
        EXPECT_EQ(GetSendDavidSqeNum(record.first), expected);
        EXPECT_EQ(record.second.hostWqeBufferFirstPos, firstPos);
        EXPECT_EQ(record.second.wqeCount, 2U);
        EXPECT_EQ(jettyContext_->filledWqeCount, firstPos + 2U);
        const uint32_t hostPos = splitCtx_.curStreamSqeCount - expected;
        ASSERT_LT(hostPos + expected, 3U);
        EXPECT_EQ(mappedSq[hostPos].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_UBDMA);
        for (uint32_t i = 1U; i < expected; ++i) {
            EXPECT_EQ(mappedSq[hostPos + i].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
        }
    }

    uint8_t temporary_[StreamJettyContext::WQE_BUFFER_DEPTH * StreamJettyContext::WQE_SIZE] = {};
    bool previousBindFlag_ = false;
    bool previousAutoSplitFlag_ = false;
    AutoSplitSqContext* previousSplitCtx_ = nullptr;
    AutoSplitSqContext splitCtx_ = {};
};

TEST_P(NormalModelMemcpyReservationTest, GeTaskCrossingJettiesReservesDoorbellSqe)
{
    ASSERT_NO_FATAL_FAILURE(CheckReservation(127U, 2U));
    JettyManager* const manager = device_->GetJettyManager();
    const JettyType type = JettyType::JETTY_TYPE_H2D;
    ASSERT_EQ(manager->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    jettyContext_->jettyHandleList.emplace_back(64U, 0ULL);
    rtDavidSqe_t mappedSq[3] = {};
    uint8_t* const previousSqeBuffer = stream_->GetSqeBuffer();
    const uint32_t previousSqeBufferSize = stream_->GetSqeBufferSize();
    // UpdateUbdmaTaskHostSqe 通过 GetHostSqeAddrByPos 写 host SQE 环，需映射 sqeBuffer_ 而非 SqBaseAddr。
    stream_->SetSqeBuffer(reinterpret_cast<uint8_t*>(mappedSq));
    stream_->SetSqeBufferSize(sizeof(mappedSq));
    ScopeGuard restoreBase([&]() {
        stream_->SetSqeBuffer(previousSqeBuffer);
        stream_->SetSqeBufferSize(previousSqeBufferSize);
    });
    auto& record = jettyContext_->taskWqeRecords.front();
    record.first->pos = 1U;
    ASSERT_EQ(StreamJettyHandler::BindJetty(stream_, type, model_), RT_ERROR_NONE);
    ASSERT_EQ(record.second.jettySlices.size(), 2U);
    EXPECT_NE(record.second.jettySlices[0].jettyHandle, record.second.jettySlices[1].jettyHandle);
    for (uint32_t i = 1U; i <= 2U; ++i) {
        EXPECT_EQ(mappedSq[i].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_UBDMA);
        EXPECT_EQ(mappedSq[i].davidUbdmaDbSqe.piValue1, 1U);
    }
}

TEST_P(NormalModelMemcpyReservationTest, GeTaskInsideOneJettyDoesNotReserveExtraSqe) { CheckReservation(126U, 1U); }

TEST_P(NormalModelMemcpyReservationTest, GePersistentStreamReportsAllReservedSqes)
{
    Stream stream(device_, 0U, RT_STREAM_PERSISTENT);
    stream.SetBindFlag(true);
    TaskInfo task = {};
    task.stream = &stream;
    task.type = TS_TASK_TYPE_MEMCPY;
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    task.u.memcpyAsyncTaskInfo.copyMethod =
        static_cast<uint8_t>(GetParam() ? rtAsyncCpyMethod::RT_ASYNC_CPY_2D : rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH);

    for (bool autoSplit : {false, true}) {
        SCOPED_TRACE(testing::Message() << "autoSplit=" << autoSplit);
        stream.SetAutoSplitSq(autoSplit);
        for (uint32_t count = 1U; count <= SQE_NUM_PER_DAVID_TASK_MAX; ++count) {
            task.sqeNum = static_cast<uint8_t>(count);
            EXPECT_EQ(GetSendDavidSqeNum(&task), count);
        }
    }
}

TEST_P(NormalModelMemcpyReservationTest, ConversionFailureDoesNotCommit)
{
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert)
        .expects(once())
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    MOCKER(DavidSendTask).expects(never());
    EXPECT_EQ(SubmitCopy(), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_TRUE(jettyContext_->taskWqeRecords.empty());
    EXPECT_EQ(jettyContext_->filledWqeCount, 127U);
}

TEST_P(NormalModelMemcpyReservationTest, EagerCopyDoesNotReserveModelSqe)
{
    stream_->SetBindFlag(false);
    // 非 autoSplit 流不进入 WQE 预处理（NeedPrepareUbdmaWqeForModel 仅以 IsAutoSplitSq 为准）。
    stream_->SetAutoSplitSq(false);
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.u.memcpyAsyncTaskInfo.size = 64U;
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&task));
    MOCKER(MemcpyAsyncTaskInitV2).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncBatchTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert).expects(never());
    MOCKER(DavidSendTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(SubmitCopy(), RT_ERROR_NONE);
    EXPECT_TRUE(jettyContext_->taskWqeRecords.empty());
}

INSTANTIATE_TEST_SUITE_P(CopyMethods, NormalModelMemcpyReservationTest, testing::Bool());
