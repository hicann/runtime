/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <algorithm>
#include <cstring>
#include <future>
#include <iostream>
#include <map>
#include <utility>
#include <vector>
#include <thread>
#include <unistd.h>

#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "rts.h"
#include "rts_dqs.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "engine.hpp"
#include "stars_engine.hpp"
#include "cond_c.hpp"
#include "task_res.hpp"
#include "stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "scheduler.hpp"
#include "runtime.hpp"
#include "event.hpp"
#include "event_david.hpp"
#include "raw_device.hpp"
#include "task_info.hpp"
#include "context.hpp"
#include "stream_david.hpp"
#include "stars_david.hpp"
#include "task_david.hpp"
#include "event_c.hpp"
#include "notify_c.hpp"
#include "stream_c.hpp"
#include "cond_c.hpp"
#include "memcpy_c.hpp"
#include "model_c.hpp"
#include "task_recycle.hpp"
#include "cq_adapter.hpp"
#include "securec.h"
#include "npu_driver.hpp"
#include "task_submit.hpp"
#include "thread_local_container.hpp"
#include "../../rt_utest_config_define.hpp"
#include "task_res_da.hpp"
#include "stars_model_execute_cond_isa_define.hpp"
#include "stars_cond_isa_helper.hpp"
#include "stars_dqs_cond_isa_helper.hpp"
#include "stream_creator_c.hpp"
#include "stream_with_dqs.hpp"
#include "dqs_c.hpp"
#include "task_info.hpp"
#include "dqs_task_info.hpp"
#include "ioctl_utils.hpp"
#include "notify.hpp"
#include "count_notify.hpp"
#include "../../rt_utest_api.hpp"
#include "driver/ascend_hal.h"
#include "api_impl_david.hpp"
#include "api_impl_xpu.hpp"
#include "aicpu_c.hpp"
#include "aix_c.hpp"
#include "fusion_c.hpp"
#include "para_convertor.hpp"
#include "api_decorator.hpp"
#include "api_impl_v201.hpp"
#include "model.hpp"
#include "capture_model.hpp"
#include "inner_thread_local.hpp"
#include "capture_adapt.hpp"
#include "task_fail_callback_manager.hpp"
#include "notify_task.h"
#include "davinci_kernel_task.h"
#include "rt_unwrap.h"
#include "profiler.hpp"
#include "../../task_test_helper.h"
#include "aic_aiv_sqe_common.hpp"
#include "model_serial_sched_task.hpp"
#include "device_error_proc_c.hpp"
#include "device_debug_c.hpp"
#include "task_scheduler_error.h"

using namespace testing;
using namespace cce::runtime;
extern int64_t g_device_driver_version_stub;
static rtChipType_t g_chipType;
static QUEUE_ENTITY_TYPE g_queueEntityType;

static drvError_t halResAddrMapStub(
    unsigned int devId, struct res_addr_info* resInfo, unsigned long* va, unsigned int* len)
{
    UNUSED(devId);
    UNUSED(resInfo);
    *va = 0x1000UL;
    *len = 0U;
    return DRV_ERROR_NONE;
}

static rtError_t MemCopySyncStubForDfx(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    UNUSED(drv);
    UNUSED(kind);
    (void)memcpy_s(dst, destMax, src, size);
    return RT_ERROR_NONE;
}

static drvError_t halGetDeviceInfoStub(uint32_t devId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    if (value) {
        if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_VERSION) {
            *value = PLATFORMCONFIG_MC62CM12A;
        } else if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_CORE_NUM) { // tsnum
            *value = 2;
        } else if (moduleType == MODULE_TYPE_AICORE && infoType == INFO_TYPE_DIE_NUM) {  // P dienum
            *value = 1;
        } else {
        }
    }
    return DRV_ERROR_NONE;
}

rtError_t TmpCloseFd()
{
    throw std::runtime_error("close exception");
    return RT_ERROR_NONE;
}

// Developers can stub the IoctlByCmd calls for different commands here.
rtError_t IoctlByCmdMockRes(IoctlUtil* that, const stars_ioctl_cmd_t cmd, const stars_ioctl_cmd_args_t* args)
{
    static stars_dqs_ctrl_space_t ctrlSpace = {};
    stars_dqs_ctrl_space_result_t* csResult = nullptr;
    stars_dqs_queue_mbuf_pool_result_t* mbufPoolRes = nullptr;
    stars_get_queue_mbuf_pool_info_param_t* mbufPoolInfoParam = nullptr;
    switch (cmd) {
        case STARS_IOCTL_CMD_DQS_CONTROL_SPACE:
            csResult = static_cast<stars_dqs_ctrl_space_result_t*>(args->output_ptr);
            if (csResult == nullptr) {
                return RT_ERROR_INVALID_VALUE;
            }
            csResult->cs_va = &ctrlSpace;
            break;
        case STARS_IOCTL_CMD_GET_QUEUE_MBUF_POOL:
            mbufPoolRes = static_cast<stars_dqs_queue_mbuf_pool_result_t*>(args->output_ptr);
            mbufPoolInfoParam = static_cast<stars_get_queue_mbuf_pool_info_param_t*>(args->input_ptr);
            if ((mbufPoolRes == nullptr) || (mbufPoolInfoParam == nullptr) ||
                (mbufPoolInfoParam->count > STARS_DQS_MAX_OUTPUT_QUEUE_NUM)) {
                return RT_ERROR_INVALID_VALUE;
            }
            mbufPoolRes->count = mbufPoolInfoParam->count;
            for (uint32_t i = 0; i < mbufPoolRes->count; i++) {
                mbufPoolRes->queue_mbuf_pool_list[i].qid = mbufPoolInfoParam->queue_list[i];
            }
            break;
        default:
            break;
    }

    return RT_ERROR_NONE;
}

rtError_t StubGetDqsQueInfo(NpuDriver* drv, const uint32_t devId, const uint32_t qid, DqsQueueInfo* queInfo)
{
    queInfo->queType = QMNGR_ENTITY_TYPE;
    if (qid >= 512) {
        queInfo->queType = GQM_ENTITY_TYPE;
    }

    return RT_ERROR_NONE;
}

rtError_t StubGetDqsQueInfoByType(NpuDriver* drv, const uint32_t devId, const uint32_t qid, DqsQueueInfo* queInfo)
{
    queInfo->queType = g_queueEntityType;
    return RT_ERROR_NONE;
}

class TaskTestV201 : public testing::Test {
protected:
    static inline uint32_t savedTsCount_ = 0U;

    static void SetUpTestCase()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
        MOCKER_CPP(&IoctlUtil::CloseFd).stubs().will(invoke(TmpCloseFd));
        char* socVer = "MC62CM12AA";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("MC62CM12AA")))
            .will(returnValue(DRV_ERROR_NONE));
        MOCKER(halSqTaskSend).stubs().will(returnValue(RT_ERROR_NONE));
        std::cout << "TaskTestV201 SetUP" << std::endl;
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(true);
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_MC62CM12A);
        GlobalContainer::SetRtChipType(CHIP_MC62CM12A);
        // Runtime may have been initialized by another suite with only one TS.
        savedTsCount_ = rtInstance->GetTsNum();
        rtInstance->tsNum_ = 2U;
        rtInstance->SetConnectUbFlag(false);
        std::cout << "TaskTestDavid start" << std::endl;
    }

    static void TearDownTestCase()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
        MOCKER_CPP(&IoctlUtil::CloseFd).stubs().will(invoke(TmpCloseFd));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        rtInstance->tsNum_ = savedTsCount_;
        rtInstance->SetDisableThread(false);
        rtInstance->SetConnectUbFlag(false);
        std::cout << "TaskTestV201 end" << std::endl;
        GlobalMockObject::verify();
    }

    virtual void SetUp()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
        MOCKER_CPP(&IoctlUtil::CloseFd).stubs().will(invoke(TmpCloseFd));
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        char* socVer = "MC62CM12AA";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("MC62CM12AA")))
            .will(returnValue(DRV_ERROR_NONE));
        MOCKER(halSqTaskSend).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::StreamUnBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));

        bool enable = false;
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqEnable)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
            .will(returnValue(RT_ERROR_NONE));

        MOCKER_CPP_VIRTUAL(driver, &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));

        ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);
        ASSERT_EQ(rtSetTSDevice(RT_TSV_ID), RT_ERROR_NONE);

        (void)rtSetSocVersion("MC62CM12AA");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);

        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        device_->SetChipType(CHIP_MC62CM12A);
        engine_ = ((RawDevice*)device_)->engine_;

        MOCKER_CPP(&IoctlUtil::IoctlByCmd).defaults().will(invoke(IoctlByCmdMockRes));
        rtError_t res = rtStreamCreateWithFlags(&streamHandle_, 0, RT_STREAM_DQS_CTRL);
        ASSERT_EQ(res, RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        ASSERT_NE(stream_, nullptr);

        stream_->SetSqMemAttr(false);
        TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(static_cast<Stream*>(stream_)->taskResMang_));
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(taskResMang->GetResTail()))
            .will(returnValue(RT_ERROR_NONE));
    }

    virtual void TearDown()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
        MOCKER_CPP(&IoctlUtil::CloseFd).stubs().will(invoke(TmpCloseFd));
        if (stream_ != nullptr) {
            while (stream_->GetPendingNum() > 0) {
                stream_->pendingNum_.Sub(1U);
            }
        }
        if (engine_ != nullptr) {
            while (engine_->GetPendingNum() > 0) {
                engine_->pendingNum_.Set(0U);
            }
        }
        if (streamHandle_ != 0) {
            rtStreamDestroy(streamHandle_);
        }
        stream_ = nullptr;
        engine_ = nullptr;
        streamHandle_ = 0;
        ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        rtDeviceReset(0);
        GlobalMockObject::verify();
    }

public:
    Device* device_ = nullptr;
    Stream* stream_ = nullptr;
    Engine* engine_ = nullptr;
    rtStream_t streamHandle_ = 0;
};

TEST_F(TaskTestV201, TaskResStateDispatchesThroughBasePointer)
{
    TaskResManage* taskResMng = stream_->taskResMang_;
    ASSERT_NE(taskResMng, nullptr);
    TaskResManageDavid* davidTaskResMng = dynamic_cast<TaskResManageDavid*>(taskResMng);
    ASSERT_NE(davidTaskResMng, nullptr);
    taskResMng->taskResHead_ = 7U;
    taskResMng->taskResTail_ = 8U;

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    EXPECT_EQ(davidTaskResMng->AllocTaskInfoAndPos(2U, pos, &task), RT_ERROR_NONE);
    EXPECT_EQ(pos, 0U);
    EXPECT_EQ(taskResMng->GetResHead(), 0U);
    EXPECT_EQ(taskResMng->GetResTail(), 2U);
    EXPECT_EQ(taskResMng->GetPendingNum(), 2U);
    EXPECT_FALSE(taskResMng->IsEmpty());
    EXPECT_EQ(taskResMng->GetTaskInfo(1U), task);

    taskResMng->ResetTaskRes();
    EXPECT_TRUE(taskResMng->IsEmpty());
}

TEST_F(TaskTestV201, Test_GetTsId)
{
    uint32_t tsId = 0U;
    const rtError_t error = rtGetTSDevice(&tsId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(tsId, RT_TSV_ID);
}

TEST_F(TaskTestV201, AicAivBiuPerfStreamSupportAllowsBindStream)
{
    stream_->SetBindFlag(false);
    EXPECT_TRUE(IsAicAivBiuPerfStreamSupported(stream_));

    stream_->SetBindFlag(true);
    EXPECT_TRUE(IsAicAivBiuPerfStreamSupported(stream_));

    stream_->SetBindFlag(false);
}

TEST_F(TaskTestV201, Test_DqsTask_Config_multi_channel)
{
    rtDqsTaskCfg_t cfg = {};
    rtDqsSchedCfg_t schedCfg = {};
    schedCfg.inputQueueNum = 2;
    schedCfg.outputQueueNum = 2;
    schedCfg.type = 1;
    schedCfg.inputQueueIds[0] = 513U;
    schedCfg.inputQueueIds[1] = 514U;
    schedCfg.outputQueueIds[0] = 0U;
    schedCfg.outputQueueIds[1] = 1U;
    cfg.cfg = &schedCfg;
    cfg.type = RT_DQS_TASK_SCHED_CONFIG;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsQueInfo)
        .stubs()
        .will(invoke(StubGetDqsQueInfo));
    rtError_t error = DqsLaunchTask(stream_, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_DqsTask_01)
{
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);

    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsDequeueTask = {};
    task1.u.dqsDequeueTask = dqsDequeueTask;
    TaskInfo* tmpTask = &task1;

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
    cfg.type = RT_DQS_TASK_PREPARE_OUT;
    cfg.cfg = nullptr;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_Batch_Deque_Task_Send_Excepiton) // DavidSendTask失败场景校验
{
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);

    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsBatchDequeueTask = {};
    task1.u.dqsBatchDequeueTask = dqsBatchDequeueTask;
    TaskInfo* tmpTask = &task1;

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    ctrlSpace.input_queue_num = 3; /* 3为多通路场景 */
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    cfg.cfg = nullptr;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE); // 期待返回值报错

    delete stm;
}

TEST_F(TaskTestV201, Test_Batch_Deque_Task_Copy_Excepiton) // device_->Driver_()返回RT_ERROR_DRV_ERR场景校验
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsBatchDequeueTask = {};
    task1.u.dqsBatchDequeueTask = dqsBatchDequeueTask;
    TaskInfo* tmpTask = &task1;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR)); // device_->Driver_()返回RT_ERROR_DRV_ERR
    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.input_queue_num = 3;            /* 3为多通路场景 */
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    cfg.cfg = nullptr;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_Batch_Deque_Task_ChipID_Excepiton) // halCentreNotifyGet返回异常场景校验
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsBatchDequeueTask = {};
    task1.u.dqsBatchDequeueTask = dqsBatchDequeueTask;
    TaskInfo* tmpTask = &task1;
    MOCKER(halCentreNotifyGet).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)); // 打桩halCentreNotifyGet异常场景
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.input_queue_num = 2U;
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    TaskInfo task2 = {};
    task2.stream = stm;
    NotifyWaitTaskInfo notifyWaitTask = {};
    task2.u.notifywaitTask = notifyWaitTask;
    TaskInfo* waitTask = &task2;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(waitTask));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&IoctlUtil::IoctlByCmd).stubs().will(returnValue(RT_ERROR_NONE));

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_NOTIFY_WAIT;
    cfg.cfg = nullptr;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    cfg.cfg = nullptr;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE); // 期待返回值报错

    delete stm;
}

TEST_F(TaskTestV201, Test_Batch_Deque_Task) // halCentreNotifyGet正常返回场景
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsBatchDequeueTask = {};
    task1.u.dqsBatchDequeueTask = dqsBatchDequeueTask;
    TaskInfo* tmpTask = &task1;
    MOCKER(halCentreNotifyGet).stubs().will(returnValue(DRV_ERROR_NONE)); // 打桩halCentreNotifyGet异常场景
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.input_queue_num = 2U;
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);
    auto* const cntNotify = new CountNotify(device_->Id_(), device_->DevGetTsId());
    ASSERT_NE(cntNotify, nullptr);
    streamWithDqs->SetDqsCountNotify(cntNotify);
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapStub));

    TaskInfo task2 = {};
    task2.stream = stm;
    NotifyWaitTaskInfo notifyWaitTask = {};
    task2.u.notifywaitTask = notifyWaitTask;
    TaskInfo* waitTask = &task2;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(waitTask));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&IoctlUtil::IoctlByCmd).stubs().will(returnValue(RT_ERROR_NONE));

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_NOTIFY_WAIT;
    cfg.cfg = nullptr;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    cfg.cfg = nullptr;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE); // 期待返回值报错

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_Enqueue_Deque_exception)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsDequeueTask = {};
    task1.u.dqsDequeueTask = dqsDequeueTask;
    TaskInfo* tmpTask = &task1;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_ENQUEUE;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    DqsCommonTaskInfo enqueueTask = {};
    task1.u.dqsEnqueueTask = enqueueTask;
    tmpTask = &task1;

    cfg.type = RT_DQS_TASK_ENQUEUE;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_SchedConfig_hal_error)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    MOCKER(halQueueGetDqsQueInfo).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));
    rtDqsSchedCfg_t schedCfg = {};
    schedCfg.type = 1U;
    schedCfg.inputQueueNum = 2;
    schedCfg.outputQueueNum = 2;
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_SCHED_CONFIG;
    cfg.cfg = &schedCfg;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halQueueGetDqsQueInfo).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halBuffGetDQSPoolInfoById).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_SchedConfig_muti_channel)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    MOCKER(halQueueGetDqsQueInfo).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));
    rtDqsSchedCfg_t schedCfg = {};
    uint64_t a = 1U;
    schedCfg.type = 1U;
    schedCfg.inputQueueNum = 2;
    schedCfg.outputQueueNum = 2;
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_SCHED_CONFIG;
    cfg.cfg = &schedCfg;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halQueueGetDqsQueInfo).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halBuffGetDQSPoolInfoById).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_02)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsDequeueTask = {};
    task1.u.dqsDequeueTask = dqsDequeueTask;
    TaskInfo* tmpTask = &task1;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));

    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.input_queue_num = 1U;

    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    DqsCommonTaskInfo dqsEnqueueTask = {};
    task1.u.dqsEnqueueTask = dqsEnqueueTask;

    TaskInfo task2 = {};
    task2.stream = stm;
    NotifyWaitTaskInfo notifyWaitTask = {};
    task2.u.notifywaitTask = notifyWaitTask;
    TaskInfo* waitTask = &task2;

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(waitTask));
    MOCKER_CPP(&IoctlUtil::IoctlByCmd).stubs().will(returnValue(RT_ERROR_NONE));

    cfg.type = RT_DQS_TASK_NOTIFY_WAIT;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    DqsQueueInfo queueInfo = {};
    queueInfo.queType = GQM_ENTITY_TYPE;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsQueInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&queueInfo))
        .will(returnValue(RT_ERROR_NONE));
    rtDqsSchedCfg_t schedCfg = {};
    schedCfg.inputQueueNum = 1;
    schedCfg.outputQueueNum = 1;
    schedCfg.type = 1;
    cfg.cfg = &schedCfg;
    cfg.type = RT_DQS_TASK_SCHED_CONFIG;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    cfg.type = RT_DQS_TASK_ENQUEUE;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    DqsCommonTaskInfo dqsMbufFreeTask = {};
    task1.u.dqsMbufFreeTask = dqsMbufFreeTask;
    MOCKER(halSqTaskSend).stubs().will(returnValue(RT_ERROR_NONE));

    cfg.type = RT_DQS_TASK_FREE;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    cfg.type = RT_DQS_TASK_PREPARE_OUT;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    cfg.type = RT_DQS_TASK_FREE;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    cfg.type = RT_DQS_TASK_SCHED_END;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ctrlSpace.type = 3;
    cfg.type = RT_DQS_TASK_FRAME_ALIGN;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ctrlSpace.type = 1;
    cfg.type = RT_DQS_TASK_FRAME_ALIGN;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    cfg.type = RT_DQS_TASK_MAX;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    TaskInfo task = {};
    task.stream = stm;
    DqsCommonTaskInfo qsEnqueueTask = {};
    task.u.dqsEnqueueTask = qsEnqueueTask;
    error = DqsEnqueueTaskInit(&task, stm, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    DqsCommonTaskInfo qsDequeueTask = {};
    task.u.dqsDequeueTask = qsDequeueTask;
    error = DqsDequeueTaskInit(&task, stm, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtDavidSqe_t davidSqe = {};
    MemcpyAsyncTaskInfo memcpyAsyncTaskInfo = {};
    memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_SDMA_AUTOMATIC_ADD;
    memcpyAsyncTaskInfo.copyDataType = RT_DATA_TYPE_UINT32;
    task.u.memcpyAsyncTaskInfo = memcpyAsyncTaskInfo;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ConstructDavidSqeForMemcpyAsyncTask(&task, static_cast<void*>(&davidSqe), sqeInfo);

    ConstructDavidSqeForCmoTask(&task, static_cast<void*>(&davidSqe), sqeInfo);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_03)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    EXPECT_NE(streamWithDqs, nullptr);

    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.output_queue_num = 1U;
    ctrlSpace.output_queue_ids[0] = 1U;
    ctrlSpace.output_mbuf_pool_ids[0] = 1U;

    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    rtDqsSchedCfg_t schedCfg = {};
    schedCfg.type = 1U;
    schedCfg.inputQueueNum = 1U;
    schedCfg.outputQueueNum = 1U;
    schedCfg.inputQueueIds[0] = 512U;
    schedCfg.outputQueueIds[0] = 1U;

    DqsQueueInfo inputQueueInfo = {};
    inputQueueInfo.queType = GQM_ENTITY_TYPE;
    DqsQueueInfo outputQueueInfo = {};
    outputQueueInfo.prodqOwAddr = 1U;
    outputQueueInfo.enqueOpAddr = 1U;
    outputQueueInfo.queType = QMNGR_ENTITY_TYPE;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsQueInfo)
        .stubs()
        .will(invoke(StubGetDqsQueInfo));

    DqsPoolInfo dqsPoolInfo = {};
    dqsPoolInfo.freeOpAddr = 2U;

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsMbufPoolInfo)
        .stubs()
        .with(mockcpp::any(), outBoundP(&dqsPoolInfo))
        .will(returnValue(RT_ERROR_NONE));

    rtDqsTaskCfg_t cfg = {};
    cfg.cfg = &schedCfg;
    cfg.type = RT_DQS_TASK_SCHED_CONFIG;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, DqsQueueEntityTypeErrorLogs)
{
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    ASSERT_NE(stm, nullptr);
    StreamWithDqs* streamWithDqs = static_cast<StreamWithDqs*>(stm);

    stars_dqs_ctrl_space_t ctrlSpace = {};
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);
    rtDqsSchedCfg_t schedCfg = {};
    schedCfg.inputQueueNum = 1U;
    schedCfg.inputQueueIds[0] = 1U;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsQueInfo)
        .stubs()
        .will(invoke(StubGetDqsQueInfoByType));

    const QUEUE_ENTITY_TYPE invalidInputTypes[] = {
        SOFT_ENTITY_TYPE,
        QMNGR_ENTITY_TYPE,
        QUEUE_ENTITY_TYPE_MAX,
        static_cast<QUEUE_ENTITY_TYPE>(QUEUE_ENTITY_TYPE_MAX + 1),
    };
    for (const auto type : invalidInputTypes) {
        g_queueEntityType = type;
        EXPECT_EQ(streamWithDqs->SetCtrlSpaceInputQueInfo(&schedCfg), RT_ERROR_INVALID_VALUE);
    }

    schedCfg.type = 1U;
    schedCfg.outputQueueNum = 1U;
    schedCfg.outputQueueIds[0] = 1U;
    g_queueEntityType = GQM_ENTITY_TYPE;
    EXPECT_EQ(streamWithDqs->SetCtrlSpaceOutputQueInfo(&schedCfg), RT_ERROR_INVALID_VALUE);

    delete stm;
}

TEST_F(TaskTestV201, Test_dqs_cond_construct_fc_01)
{
    RtStarsDqsMbufFreeFc fc = {};
    RtDqsMbufFreeFcPara funcCallPara = {};
    ConstructMbufFreeInstrFc(fc, funcCallPara);

    RtStarsDqsEnqueueFc fc1 = {};
    RtStarsDqsFcPara fcp1 = {};
    ConstructDqsEnqueueFc(fc1, fcp1);
    EXPECT_EQ(fc1.andi1.opCode, RT_STARS_COND_ISA_OP_CODE_OP_IMM);

    RtStarsDqsDequeueFc fc2 = {};
    fcp1.enquePostDotAddr = 0x1000;
    ConstructDqsDequeueFc(fc2, fcp1);
    EXPECT_EQ(fc2.llwi1.opCode, RT_STARS_COND_ISA_OP_CODE_LWI);

    RtStarsDqsPrepareFcPara funcCallPara1 = {};
    funcCallPara1.allocPostDotAddr = 0x2000;
    RtStarsDqsPrepareOutFc fc3 = {};
    ConstructDqsPrepareFc(fc3, funcCallPara1);
    EXPECT_EQ(fc3.addi1.opCode, RT_STARS_COND_ISA_OP_CODE_OP_IMM);

    RtStarsDqsZeroCopyPara funcCallPara2 = {};
    RtStarsDqsZeroCopyFc fc4 = {};
    ConstructDqsZeroCopyFc(fc4, funcCallPara2);
    EXPECT_EQ(fc4.addi1.opCode, RT_STARS_COND_ISA_OP_CODE_OP_IMM);

    RtStarsDqsInterChipPreProcPara funcCallPara3 = {};
    RtStarsDqsInterChipPreProcFc fc5 = {};
    ConstructDqsInterChipPreProcFc(fc5, funcCallPara3);
    EXPECT_EQ(fc5.llwi1.opCode, RT_STARS_COND_ISA_OP_CODE_LWI);

    RtStarsDqsInterChipPostProcPara funcCallPara4 = {};
    RtStarsDqsInterChipPostProcFc fc6 = {};
    ConstructDqsInterChipPostProcFc(fc6, funcCallPara4);
    EXPECT_EQ(fc6.llwi1.opCode, RT_STARS_COND_ISA_OP_CODE_LWI);

    RtStarsDqsBatchDeqFcPara fcp2;
    RtStarsDqsBatchDequeueFc fc7 = {};
    ConstructDqsBatchDequeueFc(fc7, fcp2);
    EXPECT_EQ(fc7.llwiAddrMask.opCode, RT_STARS_COND_ISA_OP_CODE_LWI);
}

TEST_F(TaskTestV201, Test_DqsTask_04)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);

    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsMbufFreeTask = {};
    task1.u.dqsMbufFreeTask = dqsMbufFreeTask;

    TaskInfo* tmpTask = &task1;
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_MEMORY));
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_FREE;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_05)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsZeroCopyTaskInfo dqsZeroCopyTask = {};
    task1.u.dqsZeroCopyTask = dqsZeroCopyTask;
    TaskInfo* tmpTask = &task1;

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    uint64_t dest[] = {0xFF};
    uint64_t offset[] = {0xFF};
    rtDqsZeroCopyCfg_t zeroCopyCfg = {};
    zeroCopyCfg.queueId = 0;
    zeroCopyCfg.copyType = RT_DQS_ZERO_COPY_INPUT;
    zeroCopyCfg.count = 1;
    zeroCopyCfg.offset = offset;
    zeroCopyCfg.dest = dest;
    ctrlSpace.input_queue_num = 1U;
    ctrlSpace.input_queue_ids[0] = 0;
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_ZERO_COPY;
    cfg.cfg = &zeroCopyCfg;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    zeroCopyCfg.copyType = RT_DQS_ZERO_COPY_OUTPUT;
    ctrlSpace.output_queue_num = 1U;
    ctrlSpace.output_queue_ids[0] = 0;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    cfg.cfg = nullptr;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
    zeroCopyCfg.copyType = RT_DQS_ZERO_COPY_INPUT;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_06)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    DqsZeroCopyTaskInfo dqsZeroCopyTask = {};
    task1.u.dqsZeroCopyTask = dqsZeroCopyTask;
    task1.stream = stm;
    TaskInfo* tmpTask = &task1;

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    rtDqsZeroCopyCfg_t zeroCopyCfg = {};
    zeroCopyCfg.queueId = 0;
    zeroCopyCfg.copyType = RT_DQS_ZERO_COPY_INPUT;
    ctrlSpace.input_queue_num = 1U;
    ctrlSpace.input_queue_ids[0] = 0;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::MemCopySync).stubs().will(returnValue(1));

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_ZERO_COPY;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    cfg.cfg = nullptr;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    DqsTaskConfig taskCfg = {};
    taskCfg.zeroCopyCfg = &zeroCopyCfg;
    error = DqsZeroCopyTaskInit(&task1, stm, &taskCfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    uint32_t devId = 0;
    PrintErrorInfoForDqsMbufFreeTask(tmpTask, devId);
    EXPECT_EQ(0, devId);

    DqsCommonTaskInfo prepareTask = {};
    task1.u.dqsPrepareTask = prepareTask;
    PrintErrorInfoForDqsPrepareTask(tmpTask, devId);
    DqsPrepareTaskUnInit(tmpTask);

    DqsZeroCopyTaskInfo zeroCopyTask = {};
    task1.u.dqsZeroCopyTask = zeroCopyTask;
    PrintErrorInfoForDqsZeroCopyTask(tmpTask, devId);
    DqsZeroCopyTaskUnInit(tmpTask);

    DqsInterChipProcTaskInfo dqsInterChipPreProcTask = {};
    task1.u.dqsInterChipPreProcTask = dqsInterChipPreProcTask;
    PrintErrorInfoForDqsInterChipPreProcTask(tmpTask, devId);
    DqsInterChipPreProcTaskUnInit(tmpTask);

    DqsInterChipProcTaskInfo dqsInterChipPostProcTask = {};
    task1.u.dqsInterChipPostProcTask = dqsInterChipPostProcTask;
    PrintErrorInfoForDqsInterChipPostProcTask(tmpTask, devId);
    DqsInterChipPostProcTaskUnInit(tmpTask);

    rtDavidSqe_t davidSqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ConstructSqeForDqsPrepareTask(tmpTask, static_cast<void*>(&davidSqe), sqeInfo);
    PrintErrorInfoForDqsAdspcTask(tmpTask, devId);

    PrintErrorInfoForDqsBatchDequeueTask(tmpTask, devId);
    DqsBatchDequeTaskUnInit(tmpTask);

    DqsFrameAlignTaskUnInit(tmpTask);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_ZeroCopyAllocOffsetFail)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_ERR));

    uint64_t dest[] = {0xFF};
    uint64_t offset[] = {0xFF};
    rtDqsZeroCopyCfg_t zeroCopyCfg = {};
    zeroCopyCfg.queueId = 0;
    zeroCopyCfg.copyType = RT_DQS_ZERO_COPY_INPUT;
    zeroCopyCfg.count = 1;
    zeroCopyCfg.offset = offset;
    zeroCopyCfg.dest = dest;
    ctrlSpace.input_queue_num = 1U;
    ctrlSpace.input_queue_ids[0] = 0;

    DqsTaskConfig taskCfg = {};
    taskCfg.zeroCopyCfg = &zeroCopyCfg;
    rtError_t error = DqsZeroCopyTaskInit(&task1, stm, &taskCfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTask_07)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    DqsCommonTaskInfo dqsCondCopyTask = {};
    task1.u.dqsCondCopyTask = dqsCondCopyTask;
    task1.stream = stm;
    TaskInfo* tmpTask = &task1;

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    rtDqsTaskCfg_t cfg = {};
    rtDqsConditionCopyCfg_t condCopyCfg = {};
    uint64_t condition = 1;
    uint8_t dst[32] = {0};
    uint8_t src[32] = {0};
    cfg.cfg = &condCopyCfg;
    cfg.type = RT_DQS_TASK_CONDITION_COPY;
    condCopyCfg.condition = &condition;
    condCopyCfg.dst = (void*)&dst;
    condCopyCfg.src = (void*)&src;
    condCopyCfg.cnt = 32;
    condCopyCfg.destMax = 32;
    DqsTaskConfig dqsTaskConfig;
    dqsTaskConfig.condCopyCfg = &condCopyCfg;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::MemCopySync).stubs().will(returnValue(1));
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    error = DqsConditionCopyTaskInit(&task1, stm, &dqsTaskConfig);
    EXPECT_NE(error, RT_ERROR_NONE);

    uint32_t devId = 0;
    rtDavidSqe_t davidSqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ConstructSqeForDqsConditionCopyTask(tmpTask, static_cast<void*>(&davidSqe), sqeInfo);
    PrintErrorInfoForDqsConditionCopyTask(tmpTask, devId);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsInterChipTask_01)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsInterChipProcTaskInfo dqsInterChipProcTask = {};
    task1.u.dqsInterChipPreProcTask = dqsInterChipProcTask;
    TaskInfo* tmpTask = &task1;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL(stm, &Stream::AddTaskToList).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskInitV1).stubs().will(returnValue(RT_ERROR_NONE));

    stars_dqs_inter_chip_space_t interChipSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsInterChipSpace(&interChipSpace);

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_INTER_CHIP_INIT;
    cfg.cfg = nullptr;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue(1))
        .then(returnValue(0))
        .then(returnValue(1));
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = DqsLaunchTask(stm, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = DqsInterChipMemcpyTaskInit(tmpTask, 0, DqsInterChipTaskType::DQS_INTER_CHIP_TASK_PREPROC);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, TestDqsAdspcTaskWithParamError)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, 0, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task = {};
    task.stream = stm;
    TaskInfo* tmpTask = &task;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL(stm, &Stream::AddTaskToList).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskInitV1).stubs().will(returnValue(RT_ERROR_NONE));

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_ADSPC;
    rtDqsAdspcTaskCfg_t param = {};
    cfg.cfg = &param;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    delete stm;
}

TEST_F(TaskTestV201, TestDqsAdspcTaskWithSuccess)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, 0, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task = {};
    task.stream = stm;
    TaskInfo* tmpTask = &task;
    DqsQueueInfo queueInfo = {};
    queueInfo.prodqOwAddr = 1U;
    queueInfo.enqueOpAddr = 1U;
    queueInfo.queType = QMNGR_ENTITY_TYPE;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL(stm, &Stream::AddTaskToList).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskInitV1).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsQueInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&queueInfo))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsMbufPoolInfo)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    rtDqsAdspcTaskCfg_t param = {};
    param.cqeSize = 32U;
    param.cqDepth = 8U;
    param.cqeBaseAddr = 0x5A;
    param.cqeCopyAddr = 0x5B;
    param.cqHeadRegAddr = 0x5C;
    param.cqTailRegAddr = 0x5D;
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_ADSPC;
    cfg.cfg = &param;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete stm;
}

TEST_F(TaskTestV201, TestDqsAdspcTaskWithCqeDepthError)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, 0, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task = {};
    task.stream = stm;
    TaskInfo* tmpTask = &task;
    DqsQueueInfo queueInfo = {};
    queueInfo.prodqOwAddr = 1U;
    queueInfo.enqueOpAddr = 1U;
    queueInfo.queType = QMNGR_ENTITY_TYPE;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER_CPP_VIRTUAL(stm, &Stream::AddTaskToList).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskInitV1).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsQueInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&queueInfo))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::GetDqsMbufPoolInfo)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_ADSPC;
    rtDqsAdspcTaskCfg_t param = {};
    param.cqDepth = 7U;
    cfg.cfg = &param;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    delete stm;
}

TEST_F(TaskTestV201, Test_UpdateDevProperties)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    EXPECT_NE(rtInstance, nullptr);

    rtInstance->UpdateDevProperties(CHIP_MC62CM12A, "MC62CM12AA");

    DevProperties props = {};
    EXPECT_EQ(GET_DEV_PROPERTIES(CHIP_MC62CM12A, props), RT_ERROR_NONE);
    EXPECT_EQ(props.rtsqDepth, 4089U);
    EXPECT_EQ(props.maxTaskNumPerStream, 4054U);
    EXPECT_EQ(Runtime::starsPendingMax_, props.rtsqDepth * 3U / 4U);
}

TEST_F(TaskTestV201, Test_GetSocVersionByHardwareVer)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtChipType_t oriChipType = rtInstance->GetChipType();
    std::string oriSocVersion = rtInstance->GetSocVersion();
    rtInstance->SetChipType(CHIP_MC62CM12A);
    GlobalContainer::SetRtChipType(CHIP_MC62CM12A);
    rtError_t ret = rtInstance->GetSocVersionByHardwareVer(PLAT_COMBINE(ARCH_M510, CHIP_MC62CM12A, VER_NA), 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(rtInstance->GetRawSocVersion(), "");
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
    rtInstance->SetSocVersion(oriSocVersion);
}

TEST_F(TaskTestV201, Test_DqsCountNotifyWait)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsDequeueTask = {};
    task1.u.dqsDequeueTask = dqsDequeueTask;
    TaskInfo* tmpTask = &task1;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));

    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.input_queue_num = 2U;

    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);
    auto* const cntNotify = new CountNotify(device_->Id_(), device_->DevGetTsId());
    ASSERT_NE(cntNotify, nullptr);
    streamWithDqs->SetDqsCountNotify(cntNotify);
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapStub));

    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TaskInfo task2 = {};
    task2.stream = stm;
    NotifyWaitTaskInfo notifyWaitTask = {};
    task2.u.notifywaitTask = notifyWaitTask;
    TaskInfo* waitTask = &task2;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(waitTask));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&IoctlUtil::IoctlByCmd).stubs().will(returnValue(RT_ERROR_NONE));
    cfg.type = RT_DQS_TASK_NOTIFY_WAIT;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsNotifyWaitWithInvalidQueNum)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    DqsCommonTaskInfo dqsDequeueTask = {};
    task1.u.dqsDequeueTask = dqsDequeueTask;
    TaskInfo* tmpTask = &task1;

    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));

    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.input_queue_num = 11U;

    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);
    auto* const cntNotify = new CountNotify(device_->Id_(), device_->DevGetTsId());
    ASSERT_NE(cntNotify, nullptr);
    streamWithDqs->SetDqsCountNotify(cntNotify);
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapStub));
    rtDqsTaskCfg_t cfg = {};
    cfg.type = RT_DQS_TASK_DEQUEUE;
    rtError_t error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    cfg.type = RT_DQS_TASK_NOTIFY_WAIT;
    error = DqsLaunchTask(stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsEnqueueDequeueTaskUnInit)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));

    TaskInfo task = {};
    InitByStream(&task, stm);
    void* const svmMem = RtValueToPtr<void*>(0x1000ULL);

    task.type = TS_TASK_TYPE_DQS_ENQUEUE;
    task.u.dqsEnqueueTask.baseFuncCallSvmMem = svmMem;
    task.u.dqsEnqueueTask.funcCallSvmMem = svmMem;
    task.u.dqsEnqueueTask.dfxPtr = svmMem;
    task.u.dqsEnqueueTask.funCallMemSize = 64UL;
    TaskUnInitProc(&task);
    EXPECT_EQ(task.u.dqsEnqueueTask.baseFuncCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsEnqueueTask.funcCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsEnqueueTask.dfxPtr, nullptr);
    EXPECT_EQ(task.u.dqsEnqueueTask.funCallMemSize, 0UL);

    task.type = TS_TASK_TYPE_DQS_DEQUEUE;
    task.u.dqsDequeueTask.baseFuncCallSvmMem = svmMem;
    task.u.dqsDequeueTask.funcCallSvmMem = svmMem;
    task.u.dqsDequeueTask.dfxPtr = svmMem;
    task.u.dqsDequeueTask.funCallMemSize = 64UL;
    TaskUnInitProc(&task);
    EXPECT_EQ(task.u.dqsDequeueTask.baseFuncCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsDequeueTask.funcCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsDequeueTask.dfxPtr, nullptr);
    EXPECT_EQ(task.u.dqsDequeueTask.funCallMemSize, 0UL);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsConditionCopyAndPrepareTaskUnInit)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));

    TaskInfo task = {};
    InitByStream(&task, stm);
    void* const svmMem = RtValueToPtr<void*>(0x1000ULL);

    task.type = TS_TASK_TYPE_DQS_CONDITION_COPY;
    task.u.dqsCondCopyTask.baseFuncCallSvmMem = svmMem;
    task.u.dqsCondCopyTask.funcCallSvmMem = svmMem;
    task.u.dqsCondCopyTask.dfxPtr = svmMem;
    task.u.dqsCondCopyTask.funCallMemSize = 64UL;
    TaskUnInitProc(&task);
    EXPECT_EQ(task.u.dqsCondCopyTask.baseFuncCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsCondCopyTask.funcCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsCondCopyTask.dfxPtr, nullptr);
    EXPECT_EQ(task.u.dqsCondCopyTask.funCallMemSize, 0UL);

    task.type = TS_TASK_TYPE_DQS_PREPARE;
    task.u.dqsPrepareTask.baseFuncCallSvmMem = svmMem;
    task.u.dqsPrepareTask.funcCallSvmMem = svmMem;
    task.u.dqsPrepareTask.dfxPtr = svmMem;
    task.u.dqsPrepareTask.funCallMemSize = 64UL;
    TaskUnInitProc(&task);
    EXPECT_EQ(task.u.dqsPrepareTask.baseFuncCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsPrepareTask.funcCallSvmMem, nullptr);
    EXPECT_EQ(task.u.dqsPrepareTask.dfxPtr, nullptr);
    EXPECT_EQ(task.u.dqsPrepareTask.funCallMemSize, 0UL);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsTaskAllocFuncCallNullPtr)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    stars_dqs_ctrl_space_t ctrlSpace = {};
    ctrlSpace.input_queue_num = 1U;
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    // DevMemAllocWithBackupFlag returns success but leaves the output pointer null
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    TaskInfo task = {};
    InitByStream(&task, stm);
    DqsTaskConfig cfg = {};
    rtError_t error = DqsEnqueueTaskInit(&task, stm, &cfg);
    EXPECT_EQ(error, RT_ERROR_DRV_PTRNULL);

    delete stm;
}

TEST_F(TaskTestV201, Test_PrintErrorInfoForDqsPrepareTask)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = (StreamWithDqs*)stm;
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    uint32_t dfxData[2U] = {STARS_DQS_MAX_OUTPUT_QUEUE_NUM, 0xABCDU};
    TaskInfo task = {};
    InitByStream(&task, stm);
    task.u.dqsPrepareTask.dfxPtr = dfxData;

    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStubForDfx));

    // out of range pool idx from device dfx must not access the pool id array
    EXPECT_NO_FATAL_FAILURE(PrintErrorInfoForDqsPrepareTask(&task, 0U));

    dfxData[0U] = STARS_DQS_MAX_OUTPUT_QUEUE_NUM + 100U;
    EXPECT_NO_FATAL_FAILURE(PrintErrorInfoForDqsPrepareTask(&task, 0U));

    // valid pool idx
    dfxData[0U] = 0U;
    EXPECT_NO_FATAL_FAILURE(PrintErrorInfoForDqsPrepareTask(&task, 0U));

    delete stm;
}

TEST_F(TaskTestV201, Test_CondIsaHelper)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtChipType_t oriChipType = rtInstance->GetChipType();
std:
    string oriSocVersion = rtInstance->GetSocVersion();
    rtInstance->SetChipType(CHIP_MC62CM12A);
    GlobalContainer::SetRtChipType(CHIP_MC62CM12A);

    rtStarsModelExeFuncCallPara_t funcCallPara = {};
    RtStarsModelExeCheckSqFsm checkSqFsm = {};
    ConstrucModelExeCheckSqFsm(funcCallPara, checkSqFsm);

    rtStarsStreamSwitchFc_t fc1 = {};
    rtStarsStreamSwitchFcPara_t fcPara1 = {};
    ConstructStreamSwitchFc(fc1, fcPara1);

    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
    rtInstance->SetSocVersion(oriSocVersion);
}

TEST_F(TaskTestV201, Test_ioctl_utils_success)
{
    GlobalMockObject::reset();
    MOCKER(mmOpen2).stubs().will(returnValue(0));
    stars_ioctl_cmd_args_t args = {};
    rtError_t error = IoctlUtil::GetInstance().IoctlByCmd(STARS_IOCTL_CMD_BIND_QUEUE, &args);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_GetIpcSqeWriteAddrForNotifyRecordTask)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtChipType_t oriChipType = rtInstance->GetChipType();
    std::string oriSocVersion = rtInstance->GetSocVersion();
    rtInstance->SetChipType(CHIP_MC62CM12A);
    GlobalContainer::SetRtChipType(CHIP_MC62CM12A);
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);
    TaskInfo task1 = {};
    task1.stream = stm;
    Notify* notify = new Notify(0, 0);
    NotifyRecordTaskInfo* notifyRecord = &(task1.u.notifyrecordTask);
    notifyRecord->uPtr.notify = notify;
    TaskInfo* tmpTask = &task1;
    uint64_t addr = 0ULL;
    rtError_t error = GetIpcSqeWriteAddrForNotifyRecordTask(tmpTask, addr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    notify->adcDieId_ = 2;
    error = GetIpcSqeWriteAddrForNotifyRecordTask(tmpTask, addr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    void* dptr = nullptr;
    error = ((NpuDriver*)(device_->Driver_()))
                ->DevMemAllocHugePolicyPageOffline(&dptr, HUGE_PAGE_MEM_CRITICAL_VALUE + 1, RT_MEMORY_P2P_DDR, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = ((NpuDriver*)(device_->Driver_()))
                ->DevMemAllocHugePolicyPageOffline(&dptr, HUGE_PAGE_MEM_CRITICAL_VALUE, RT_MEMORY_P2P_DDR, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
    rtInstance->SetSocVersion(oriSocVersion);
    delete notify;
    delete stm;
}

rtError_t IoctlByCmdMock(IoctlUtil* that, const stars_ioctl_cmd_t cmd, const stars_ioctl_cmd_args_t* args)
{
    static stars_dqs_inter_chip_space_t space = {};
    stars_dqs_ctrl_space_result_t* result = (stars_dqs_ctrl_space_result_t*)args->output_ptr;
    result->cs_va = &space;
    return RT_ERROR_NONE;
}

TEST_F(TaskTestV201, TestDqsInterChipStreamCreateSuccess)
{
    MOCKER_CPP(&IoctlUtil::IoctlByCmd).stubs().will(invoke(IoctlByCmdMock));

    rtStream_t stream;
    rtStreamCreateConfig_t config = {};
    rtStreamCreateAttr_t attr = {};
    config.attrs = &attr;
    config.numAttrs = 1;
    attr.id = RT_STREAM_CREATE_ATTR_FLAGS;
    attr.value.flags = RT_STREAM_DQS_INTER_CHIP;
    auto error = rtsStreamCreate(&stream, &config);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsStreamDestroy(stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, TestDqsInterChipStreamCreateFailed)
{
    MOCKER_CPP(&IoctlUtil::IoctlByCmd).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream;
    rtStreamCreateConfig_t config = {};
    rtStreamCreateAttr_t attr = {};
    config.attrs = &attr;
    config.numAttrs = 1;
    attr.id = RT_STREAM_CREATE_ATTR_FLAGS;
    attr.value.flags = RT_STREAM_DQS_INTER_CHIP;
    auto error = rtsStreamCreate(&stream, &config);
    EXPECT_EQ(error, ACL_ERROR_RT_DRV_INTERNAL_ERROR);
}

TEST_F(TaskTestV201, construct_sqe_for_stars_memcpy_async_sqe_d2d)
{
    void* dst = nullptr;
    void* src = nullptr;
    uint64_t count = 1;
    rtMemcpyKind_t kind = RT_MEMCPY_DEVICE_TO_DEVICE;

    TaskInfo task = {};
    task.u.memcpyAsyncTaskInfo.copyDataType = RT_DATA_TYPE_BFP16;
    (void)ReduceOpcodeHigh(&task);

    rtDavidSqe_t sqe;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    MemcpyAsyncTaskInitV3(&task, kind, src, dst, count, 0, NULL);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_SDMA);
    task.id = 0;
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    TaskUnInitProc(&task);
}

TEST_F(TaskTestV201, Test_Construct_Sqe)
{
    TaskInfo task = {};
    task.stream = stream_;

    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    AicpuTaskInit(&task, 1, (uint32_t)0);
    task.u.aicpuTaskInfo.aicpuKernelType = KERNEL_TYPE_AICPU_KFC;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);

    task.u.aicpuTaskInfo.comm.kernelFlag = 0x40;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);

    task.u.aicpuTaskInfo.comm.kernelFlag = 0x10;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);

    task.type = TS_TASK_TYPE_MODEL_END_GRAPH;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);

    task.type = TS_TASK_TYPE_MODEL_TO_AICPU;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);

    free(sqe);
    sqe = nullptr;
}

TEST_F(TaskTestV201, Test_Construct_Fusion_Sqe)
{
    const void* stubFunc = (void*)0x02;
    const char* stubName = "abc";
    Kernel* kernel = NULL;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel->SetStub_(stubFunc);

    rtError_t error;
    rtDavidSqe_t sqe[5];
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);

    uint64_t arg = 0x123456789;
    rtFusionArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    argsInfo.aicpuNum = 1;
    argsInfo.aicpuArgs[0].kfcArgsFmtOffset = 0xFFFF;
    argsInfo.aicpuArgs[0].kernelNameAddrOffset = 0;
    argsInfo.aicpuArgs[0].soNameAddrOffset = 0;

    rtFunsionTaskInfo_t fusionInfo = {};
    fusionInfo.subTaskNum = 2U;
    fusionInfo.subTask[0].type = RT_FUSION_AICPU;
    fusionInfo.subTask[0].task.aicpuInfo.kernelType = 0;
    fusionInfo.subTask[0].task.aicpuInfo.flags = 0;
    fusionInfo.subTask[0].task.aicpuInfo.blockDim = 2U;

    rtLaunchAttribute_t attrs[1];
    attrs[0].id = RT_LAUNCH_ATTRIBUTE_BLOCKDIM;
    attrs[0].value.blockDim = 1;

    rtLaunchConfig_t launchConfig = {};
    launchConfig.numAttrs = 1;
    launchConfig.attrs = attrs;
    fusionInfo.subTask[1].type = RT_FUSION_AICORE;
    fusionInfo.subTask[1].task.aicoreInfo.hdl = nullptr;
    fusionInfo.subTask[1].task.aicoreInfo.config = &launchConfig;

    rtAicAivFusionInfo_t aicAivInfo = {};
    LaunchTaskCfgInfo_t taskCfgInfo;
    aicAivInfo.launchTaskCfg = &taskCfgInfo;
    FusionKernelTaskInit(&kernTask);
    AixKernelTaskInitForFusion(&kernTask, &aicAivInfo, &taskCfgInfo);
    kernTask.u.fusionKernelTask.fusionKernelInfo = static_cast<void*>(&fusionInfo);
    kernTask.u.fusionKernelTask.argsInfo = &argsInfo;
    kernTask.u.fusionKernelTask.argsSize = argsInfo.argsSize;
    kernTask.u.fusionKernelTask.args = argsInfo.args;
    kernTask.u.fusionKernelTask.sqeLen = 6U;
    rtArgsSizeInfo_t argsSizeInfo;
    argsSizeInfo.infoAddr = (void*)0x12345678;
    argsSizeInfo.atomicIndex = 0x87654321;
    error = rtSetExceptionExtInfo(&argsSizeInfo);
    AixKernelTaskInitForFusion(&kernTask, &aicAivInfo, &taskCfgInfo);
    kernTask.u.fusionKernelTask.aicAivType = 0; // aic no mix
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&kernTask, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe[0].aicpuSqe.header.type, RT_DAVID_SQE_TYPE_FUSION);

    TaskUnInitProc(&kernTask);
    delete kernel;
}

TEST_F(TaskTestV201, TestCpuKernelLaunch)
{
    rtError_t error;
    ApiImplDavid apiImpl;
    void* args[] = {&error, NULL};
    rtAicpuArgsEx_t argsInfo = {};
    argsInfo.args = args;
    argsInfo.argsSize = sizeof(args);
    char_t* opName = "testOp";
    MOCKER(StreamLaunchCpuKernelExWithArgs).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiImpl.CpuKernelLaunchExWithArgs(opName, 1, &argsInfo, NULL, 2, 2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, TestSetXpuDevice)
{
    ApiImplXpu apiImpl;
    rtError_t error = apiImpl.SetXpuDevice(RT_DEV_TYPE_DPU, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestV201, TestGetXpuDevCount)
{
    ApiImplXpu apiImpl;
    rtError_t error = apiImpl.GetXpuDevCount(RT_DEV_TYPE_DPU, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestV201, DISABLED_TestResetXpuDevice)
{
    ApiImplXpu apiImpl;
    rtError_t error = apiImpl.ResetXpuDevice(RT_DEV_TYPE_DPU, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestV201, TestXpuSetTaskFailCallback)
{
    ApiImplXpu apiImpl;
    rtError_t error = apiImpl.XpuSetTaskFailCallback(RT_DEV_TYPE_DPU, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestV201, LaunchKernelV2_AICPU)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP(&ApiImplDavid::CpuKernelLaunchExAll).stubs().will(returnValue(RT_ERROR_NONE));
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    const char* stub = "";
    void* stubFunc = nullptr;
    Kernel* kernel = new (std::nothrow) Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 0);
    kernel->SetStub_(stubFunc);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_CPU);
    kernel->SetAicpuKernelType_(KERNEL_TYPE_AICPU);
    rtStream_t stream;
    rtError_t error = rtsStreamCreate(&stream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RtArgsWithType argsWithType{};
    argsWithType.type = RT_ARGS_CPU_EX;
    rtCpuKernelArgs_t cpuArgsInfo = rtCpuKernelArgs_t{};
    argsWithType.args.cpuArgsInfo = &cpuArgsInfo;
    rtAicpuArgsEx_t baseArgs = rtAicpuArgsEx_t{};
    cpuArgsInfo.baseArgs = baseArgs;

    rtKernelLaunchCfg_t taskCfg;
    taskCfg.numAttrs = 1;
    rtLaunchKernelAttr_t attrs[1];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_DATA_DUMP;
    taskCfg.attrs = attrs;

    ApiImplDavid impl;
    Stream* launchStream = rt_ut::UnwrapOrNull<Stream>(stream);
    error = impl.LaunchKernelV2(kernel, 1, &argsWithType, launchStream, &taskCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(TaskTestV201, LaunchKernelV2_NonCPU)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER(StreamLaunchKernelV2).stubs().will(returnValue(RT_ERROR_NONE));

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    const char* stub = "";
    void* stubFunc = nullptr;
    Kernel* kernel = new (std::nothrow) Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 0);
    kernel->SetStub_(stubFunc);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);
    rtStream_t stream;
    rtError_t error = rtsStreamCreate(&stream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RtArgsWithType argsWithType{};
    argsWithType.type = RT_ARGS_NON_CPU_EX;
    rtCpuKernelArgs_t cpuArgsInfo = rtCpuKernelArgs_t{};
    argsWithType.args.cpuArgsInfo = &cpuArgsInfo;
    rtAicpuArgsEx_t baseArgs = rtAicpuArgsEx_t{};
    cpuArgsInfo.baseArgs = baseArgs;

    rtKernelLaunchCfg_t taskCfg;
    taskCfg.numAttrs = 1;
    rtLaunchKernelAttr_t attrs[1];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_BLOCK_TASK_PREFETCH;
    attrs[0].value.isBlockTaskPrefetch = BLOCK_PREFETCH_ENABLE;
    taskCfg.attrs = attrs;

    ApiImplDavid impl;
    MOCKER(StreamNopTask)
        .expects(exactly(PREFETCH_CNT_CLOUD_V2))
        .with(mockcpp::any(), eq(TaskOwner::RT_TASK_INNER))
        .will(returnValue(RT_ERROR_NONE));
    Stream* launchStream = rt_ut::UnwrapOrNull<Stream>(stream);
    error = impl.LaunchKernelV2(kernel, 1, &argsWithType, launchStream, &taskCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete kernel;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(TaskTestV201, LaunchKernelV2_Handle)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP(&ApiImplDavid::LaunchKernelByHandle).stubs().will(returnValue(RT_ERROR_NONE));
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    const char* stub = "";
    void* stubFunc = nullptr;
    Kernel* kernel = new (std::nothrow) Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 0);
    kernel->SetStub_(stubFunc);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_CPU);
    kernel->SetAicpuKernelType_(KERNEL_TYPE_AICPU);
    rtStream_t stream;
    rtError_t error = rtsStreamCreate(&stream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RtArgsWithType argsWithType{};
    argsWithType.type = RT_ARGS_HANDLE;
    rtCpuKernelArgs_t cpuArgsInfo = rtCpuKernelArgs_t{};
    argsWithType.args.cpuArgsInfo = &cpuArgsInfo;
    rtAicpuArgsEx_t baseArgs = rtAicpuArgsEx_t{};
    cpuArgsInfo.baseArgs = baseArgs;

    rtKernelLaunchCfg_t taskCfg;
    taskCfg.numAttrs = 1;
    rtLaunchKernelAttr_t attrs[1];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_DATA_DUMP;
    taskCfg.attrs = attrs;

    ApiImplDavid impl;
    Stream* launchStream = rt_ut::UnwrapOrNull<Stream>(stream);
    error = impl.LaunchKernelV2(kernel, 1, &argsWithType, launchStream, &taskCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(TaskTestV201, LaunchKernelV2_RT_ARGS_MAX)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP(&ApiImplDavid::LaunchKernelByHandle).stubs().will(returnValue(RT_ERROR_NONE));
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    const char* stub = "";
    void* stubFunc = nullptr;
    Kernel* kernel = new (std::nothrow) Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 0);
    kernel->SetStub_(stubFunc);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_CPU);
    kernel->SetAicpuKernelType_(KERNEL_TYPE_AICPU);
    rtStream_t stream;
    rtError_t error = rtsStreamCreate(&stream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RtArgsWithType argsWithType{};
    argsWithType.type = RT_ARGS_MAX;
    rtCpuKernelArgs_t cpuArgsInfo = rtCpuKernelArgs_t{};
    argsWithType.args.cpuArgsInfo = &cpuArgsInfo;
    rtAicpuArgsEx_t baseArgs = rtAicpuArgsEx_t{};
    cpuArgsInfo.baseArgs = baseArgs;

    rtKernelLaunchCfg_t taskCfg;
    taskCfg.numAttrs = 1;
    rtLaunchKernelAttr_t attrs[1];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_DATA_DUMP;
    taskCfg.attrs = attrs;

    ApiImplDavid impl;
    Stream* launchStream = rt_ut::UnwrapOrNull<Stream>(stream);
    error = impl.LaunchKernelV2(kernel, 1, &argsWithType, launchStream, &taskCfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(TaskTestV201, Test_Construct_Simt_Sqe)
{
    TaskInfo task = {};

    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    InitByStream(&task, stream_);

    const void* stubFunc = (void*)0x02;
    const char* stubName = "abc";
    Kernel* kernel = NULL;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    program->kernelNames_ = {'a', 'b', 'c', 'd', '\0'};
    kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel->SetStub_(stubFunc);
    ((Runtime*)Runtime::Instance())->kernelTable_.Add(kernel);
    kernel->SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    kernel->SetShareMemSize_(8192);

    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));

    Kernel* aicKernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel, aicKernel->GetKernelAttrType(), 1, nullptr);
    delete aicKernel;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    task.id = 0;
    task.u.aicTaskInfo.kernel = kernel;
    task.u.aicTaskInfo.dynamicShareMemSize = 8192;
    TaskSqeInfo sqeInfo = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfo);
    EXPECT_EQ(sqe->aicpuControlSqe.header.type, RT_DAVID_SQE_TYPE_AIC);

    free(sqe);
    sqe = nullptr;
}

TEST_F(TaskTestV201, Test_IpcRecordTask)
{
    rtStream_t stream;
    rtNotify_t notify;
    TaskInfo task1 = {};
    task1.stream = stream_;
    NotifyRecordTaskInfo notifyRecord = {};
    task1.u.notifyrecordTask = notifyRecord;
    TaskInfo* tmpTask = &task1;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    task1.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    ret = rtNotifyCreate(0, &notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER(halSqTaskSend).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    (rt_ut::UnwrapOrNull<Stream>(stream))->SetSqBaseAddr(reinterpret_cast<uint64_t>(sqe));
    (rt_ut::UnwrapOrNull<Notify>(notify))->isIpcNotify_ = true;
    ret = NtyRecord(rt_ut::UnwrapOrNull<Notify>(notify), rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_NE(ret, RT_ERROR_DRV_INPUT);

    ret = rtNotifyDestroy(notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    free(sqe);
}

TEST_F(TaskTestV201, RT_SetOpExecuteWithMs)
{
    rtError_t error;
    rtStream_t stream;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtSetOpExecuteTimeOutWithMs(33);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint16_t kernelCredit = GetAicpuKernelCredit(nullptr, 0);
    EXPECT_EQ(kernelCredit, 5); // failed
    kernelCredit = GetAicoreKernelCredit(0);
    EXPECT_EQ(kernelCredit, 1);
}

TEST_F(TaskTestV201, ReportStreamSqInfoForProfiling_Success_Create)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Profiler* profiler = new Profiler(nullptr);
    rtInstance->profiler_ = profiler;
    profiler->SetTrackProfEnable(true);

    MOCKER(MsprofReportCompactInfo).stubs().will(returnValue(0));

    ReportStreamSqInfoForProfiling(stream_, STREAM_STATUS_CREATE);

    delete rtInstance->profiler_;
    rtInstance->profiler_ = nullptr;
}

TEST_F(TaskTestV201, ReportStreamSqInfoForProfiling_Success_Destroy)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Profiler* profiler = new Profiler(nullptr);
    rtInstance->profiler_ = profiler;
    profiler->SetTrackProfEnable(true);

    MOCKER(MsprofReportCompactInfo).stubs().will(returnValue(0));

    ReportStreamSqInfoForProfiling(stream_, STREAM_STATUS_DESTROY);

    delete rtInstance->profiler_;
    rtInstance->profiler_ = nullptr;
}

TEST_F(TaskTestV201, ReportStreamSqInfoForProfiling_ReportFailed)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Profiler* profiler = new Profiler(nullptr);
    rtInstance->profiler_ = profiler;
    profiler->SetTrackProfEnable(true);

    MOCKER(MsprofReportCompactInfo).stubs().will(returnValue(1));

    ReportStreamSqInfoForProfiling(stream_, STREAM_STATUS_CREATE);

    delete rtInstance->profiler_;
    rtInstance->profiler_ = nullptr;
}

TEST_F(TaskTestV201, ReportStreamSqInfoForProfiling_Disable)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Profiler* profiler = new Profiler(nullptr);
    rtInstance->profiler_ = profiler;
    profiler->SetTrackProfEnable(false);

    MOCKER(MsprofReportCompactInfo).stubs().will(returnValue(0));

    ReportStreamSqInfoForProfiling(stream_, STREAM_STATUS_CREATE);

    delete rtInstance->profiler_;
    rtInstance->profiler_ = nullptr;
}

TEST_F(TaskTestV201, TestGetCntNotifyAddr_TableSliceRejected)
{
    rtCntNotify_t inNotify;
    rtError_t error = rtCntNotifyCreate(0, &inNotify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t notifyAddr = 0;
    error = rtGetCntNotifyAddress(inNotify, &notifyAddr, NOTIFY_TABLE_SLICE);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCntNotifyDestroy(inNotify);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, TestGetCntNotifyAddr_SuccessWithAllRegTypes)
{
    rtCntNotify_t inNotify;
    rtError_t error = rtCntNotifyCreate(0, &inNotify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halResAddrMap).defaults().will(returnValue(DRV_ERROR_NONE));
    uint64_t notifyAddr = 0;

    error = rtGetCntNotifyAddress(inNotify, &notifyAddr, NOTIFY_CNT_ST_SLICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetCntNotifyAddress(inNotify, &notifyAddr, NOTIFY_CNT_ADD_SLICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetCntNotifyAddress(inNotify, &notifyAddr, NOTIFY_CNT_BIT_WR_SLICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetCntNotifyAddress(inNotify, &notifyAddr, NOTIFY_CNT_BIT_CLR_SLICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetCntNotifyAddress(inNotify, &notifyAddr, NOTIFY_TYPE_MAX);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCntNotifyDestroy(inNotify);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, SetTimeoutConfigWithUsUnit)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    EXPECT_NE(rtInstance, nullptr);

    std::string oldSocVersion = rtInstance->GetSocVersion();
    rtInstance->SetSocVersion("MC62CM12AA");

    rtError_t error = rtInstance->SetTimeoutConfig(RT_TIMEOUT_TYPE_OP_EXECUTE, 1000, RT_TIME_UNIT_TYPE_US);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    bool oldIsCfgOpExcTaskTimeout = rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout;
    uint64_t oldOpExcTaskTimeout = rtInstance->timeoutConfig_.opExcTaskTimeout;

    error = rtInstance->SetTimeoutConfig(RT_TIMEOUT_TYPE_OP_EXECUTE, 1000, RT_TIME_UNIT_TYPE_MS);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetSocVersion(oldSocVersion);
    rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = oldIsCfgOpExcTaskTimeout;
    rtInstance->timeoutConfig_.opExcTaskTimeout = oldOpExcTaskTimeout;
}

TEST_F(TaskTestV201, ProcReportIsDvppErrorAndRetryTest)
{
    TaskInfo task = {};
    rtCqReport_t report;
    report.sqeType = static_cast<uint16_t>(RT_DAVID_SQE_TYPE_VPC);
    report.errorType = static_cast<uint16_t>(RT_STARS_CQE_ERR_TYPE_TASK_TIMEOUT);

    rtError_t error = ProcReportIsDvppErrorAndRetry(report, &task);
    EXPECT_EQ(error, false);
}

TEST_F(TaskTestV201, Test_ConstructSqeForModelSerialSchedTask)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    ModelSerialSchedTaskInfo modelTask = {};
    modelTask.modelId = 1U;
    modelTask.modelPriority = 2U;
    modelTask.notifyId = 3U;
    modelTask.sqId = 4U;
    modelTask.pid = 5U;
    modelTask.groupId = 6U;
    modelTask.modelSchedMode = 7U;
    task.u.modelSerialSchedTask = modelTask;

    rtDavidSqe_t davidSqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};

    ConstructSqeForModelSerialSchedPreProcTask(&task, static_cast<void*>(&davidSqe), sqeInfo);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.header.type, RT_DAVID_SQE_TYPE_AICPU_H);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.modelId, 1U);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.modelPriority, 2U);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.notifyId, 3U);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.sqId, 4U);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.pid, 5U);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.userGroupId, 6U);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.schedMode, 7U);

    ConstructSqeForModelSerialSchedPostProcTask(&task, static_cast<void*>(&davidSqe), sqeInfo);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.header.type, RT_DAVID_SQE_TYPE_AICPU_H);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.modelId, 1U);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.schedMode, 7U);

    ConstructSqeForModelSerialSchedNotifyWaitTask(&task, static_cast<void*>(&davidSqe), sqeInfo);
    EXPECT_EQ(davidSqe.notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_WAIT);
    EXPECT_EQ(davidSqe.notifySqe.notifyId, 3U);
    EXPECT_EQ(davidSqe.notifySqe.clrFlag, true);
    EXPECT_EQ(davidSqe.notifySqe.cntFlag, false);
}

TEST_F(TaskTestV201, Test_PrintErrorInfoForModelSerialSchedTask)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    ModelSerialSchedTaskInfo modelTask = {};
    modelTask.modelId = 10U;
    modelTask.modelPriority = 20U;
    modelTask.notifyId = 30U;
    modelTask.sqId = 40U;
    modelTask.pid = 50U;
    modelTask.groupId = 60U;
    task.u.modelSerialSchedTask = modelTask;

    PrintErrorInfoForModelSerialSchedPreProcTask(&task, 0U);
    PrintErrorInfoForModelSerialSchedNotifyWaitTask(&task, 0U);
    PrintErrorInfoForModelSerialSchedPostProcTask(&task, 0U);
}

TEST_F(TaskTestV201, Test_StarsSetResultForModelSerialSchedTask)
{
    TaskInfo task = {};
    task.stream = stream_;
    rtCqReport_t logicCq = {};

    task.type = TS_TASK_TYPE_DQS_ENQUEUE;
    logicCq.errorCode = TS_ERROR_TASK_TIMEOUT;
    StarsSetResultForModelSerialSchedTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, 0U);

    task.type = TS_TASK_TYPE_MODEL_SERIAL_SCHED_PREPROC;
    logicCq.errorCode = TS_ERROR_TASK_TIMEOUT;
    StarsSetResultForModelSerialSchedTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, static_cast<uint32_t>(TS_ERROR_TASK_TIMEOUT));

    task.errorCode = 0U;
    task.type = TS_TASK_TYPE_MODEL_SERIAL_SCHED_POSTPROC;
    logicCq.errorCode = TS_ERROR_TASK_TIMEOUT;
    StarsSetResultForModelSerialSchedTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, static_cast<uint32_t>(TS_ERROR_TASK_TIMEOUT));

    task.errorCode = 0U;
    task.type = TS_TASK_TYPE_MODEL_SERIAL_SCHED_PREPROC;
    logicCq.errorCode = static_cast<uint32_t>(1U << RT_AICPU_ERROR_CODE_BIT_MOVE);
    StarsSetResultForModelSerialSchedTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, static_cast<uint32_t>(TS_ERROR_TASK_EXCEPTION));
}

TEST_F(TaskTestV201, Test_ModelSerialSchedPreProc_EmptyHeadStream)
{
    DevProperties origProps = stream_->Device_()->GetDevProperties();
    DevProperties props = origProps;
    props.modelScheduleSoftware = true;
    stream_->Device_()->RefreshDevProperties(props);

    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    Notify* notify = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notify, nullptr);

    TaskInfo task = {};
    task.stream = stream_;
    TaskInfo* tmpTask = &task;
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));

    ret = ModelSerialSchedPreProc(stream_, notify, mdl);
    EXPECT_NE(ret, RT_ERROR_NONE);

    stream_->Device_()->RefreshDevProperties(origProps);
    delete notify;
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_ModelSerialSchedPostProc_EmptyHeadStream)
{
    DevProperties origProps = stream_->Device_()->GetDevProperties();
    DevProperties props = origProps;
    props.modelScheduleSoftware = true;
    stream_->Device_()->RefreshDevProperties(props);

    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    Notify* notify = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notify, nullptr);

    TaskInfo task = {};
    task.stream = stream_;
    TaskInfo* tmpTask = &task;
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));

    ret = ModelSerialSchedPostProc(stream_, notify, mdl);
    EXPECT_NE(ret, RT_ERROR_NONE);

    stream_->Device_()->RefreshDevProperties(origProps);
    delete notify;
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_ModelSerialSchedPreProc_DisabledEarlyReturn)
{
    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    Notify* notify = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notify, nullptr);

    DevProperties origProps = stream_->Device_()->GetDevProperties();
    DevProperties props = origProps;
    props.modelScheduleSoftware = false;
    stream_->Device_()->RefreshDevProperties(props);

    ret = ModelSerialSchedPreProc(stream_, notify, mdl);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream_->Device_()->RefreshDevProperties(origProps);
    delete notify;
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_ModelSerialSchedPostProc_DisabledEarlyReturn)
{
    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    Notify* notify = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notify, nullptr);

    DevProperties origProps = stream_->Device_()->GetDevProperties();
    DevProperties props = origProps;
    props.modelScheduleSoftware = false;
    stream_->Device_()->RefreshDevProperties(props);

    ret = ModelSerialSchedPostProc(stream_, notify, mdl);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream_->Device_()->RefreshDevProperties(origProps);
    delete notify;
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_ModelSerialSchedPreProc_Mc32NotSkipped)
{
    DevProperties origProps = stream_->Device_()->GetDevProperties();
    DevProperties props = origProps;
    props.modelScheduleSoftware = true;
    props.aivNumPerDie = 4U;
    stream_->Device_()->RefreshDevProperties(props);

    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    Notify* notify = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notify, nullptr);

    TaskInfo task = {};
    task.stream = stream_;
    TaskInfo* tmpTask = &task;
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));

    ret = ModelSerialSchedPreProc(stream_, notify, mdl);
    EXPECT_NE(ret, RT_ERROR_NONE);

    stream_->Device_()->RefreshDevProperties(origProps);
    delete notify;
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_ModelExecuteGroupLockUnlock)
{
    ModelExecuteGroupLock(stream_);
    ModelExecuteGroupUnLock(stream_);
}

TEST_F(TaskTestV201, ModelGroupSyncRecordOffsetMatchesBothLayouts)
{
    auto* const tasks = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    Device* const dev = stream_->Device_();
    const DevProperties origProps = dev->GetDevProperties();
    const ScopeGuard restore([&]() {
        tasks->ResetTaskRes();
        dev->RefreshDevProperties(origProps);
    });
    const std::vector<tsTaskType_t> serialGroup = {TS_TASK_TYPE_MODEL_SERIAL_SCHED_PREPROC,
                                                   TS_TASK_TYPE_MODEL_SERIAL_SCHED_NOTIFY_WAIT,
                                                   TS_TASK_TYPE_MODEL_EXECUTE,
                                                   TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT,
                                                   TS_TASK_TYPE_MODEL_SERIAL_SCHED_POSTPROC,
                                                   TS_TASK_TYPE_DAVID_EVENT_RECORD};
    const std::vector<tsTaskType_t> normalGroup = {
        TS_TASK_TYPE_MODEL_EXECUTE, TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT, TS_TASK_TYPE_DAVID_EVENT_RECORD};
    for (const bool serial : {false, true}) {
        DevProperties props = origProps;
        props.modelScheduleSoftware = serial;
        dev->RefreshDevProperties(props);
        const auto& types = serial ? serialGroup : normalGroup;
        std::vector<TaskInfo*> group;
        for (const auto type : types) {
            uint32_t pos = 0U;
            TaskInfo* task = nullptr;
            ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
            task->stream = stream_;
            task->type = type;
            group.push_back(task);
        }
        TaskInfo* const record = group.back();
        record->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
        record->taskSn = 42U;
        record->flipNum = 1U;
        const SyncRecordInfo recordId = {record->id, record->taskSn, record->flipNum};
        for (size_t i = 0U; i + 1U < group.size(); ++i) {
            const TaskInfo* const fault = group[i];
            const uint32_t expected = static_cast<uint32_t>(group.size() - i);
            EXPECT_EQ(GetModelGroupSyncRecordOffset(stream_, fault, fault->id, &recordId), expected);
            EXPECT_EQ(stream_->GetRtsqResumeOffset(fault, fault->id), expected);
        }
        const SyncRecordInfo staleRecordId = {record->id, record->taskSn, 0U};
        EXPECT_EQ(GetModelGroupSyncRecordOffset(stream_, group.front(), group.front()->id, &staleRecordId), 0U);

        // An ordinary event record does not belong to the model group.
        record->u.davidEventRecordTaskInfo.isSyncRecordTask = 0U;
        if (serial) {
            EXPECT_EQ(stream_->GetRtsqResumeOffset(group[0], group[0]->id), 5U);
            EXPECT_EQ(stream_->GetRtsqResumeOffset(group[1], group[1]->id), 4U);
        }
        const TaskInfo* const execute = group[serial ? 2U : 0U];
        EXPECT_EQ(stream_->GetRtsqResumeOffset(execute, execute->id), 2U);
        tasks->ResetTaskRes();
    }
}

TEST_F(TaskTestV201, ModelGroupSyncRecordOffsetStopsBeforeNextModel)
{
    auto* const tasks = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    Device* const dev = stream_->Device_();
    const DevProperties origProps = dev->GetDevProperties();
    const ScopeGuard restore([&]() {
        tasks->ResetTaskRes();
        dev->RefreshDevProperties(origProps);
    });
    DevProperties props = origProps;
    props.modelScheduleSoftware = false;
    dev->RefreshDevProperties(props);
    const tsTaskType_t types[] = {
        TS_TASK_TYPE_MODEL_EXECUTE, TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT, TS_TASK_TYPE_MODEL_EXECUTE,
        TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT, TS_TASK_TYPE_DAVID_EVENT_RECORD};
    const TaskInfo* fault = nullptr;
    for (const auto type : types) {
        uint32_t pos = 0U;
        TaskInfo* task = nullptr;
        ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
        task->stream = stream_;
        task->type = type;
        if (fault == nullptr) {
            fault = task;
        }
        if (type == TS_TASK_TYPE_DAVID_EVENT_RECORD) {
            task->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
        }
    }
    EXPECT_EQ(stream_->GetRtsqResumeOffset(fault, fault->id), 2U);
}

TEST_F(TaskTestV201, ModelGroupSyncRecordOffsetEarlyReturns)
{
    auto* const tasks = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    const ScopeGuard reset([tasks]() { tasks->ResetTaskRes(); });
    EXPECT_EQ(GetModelGroupSyncRecordOffset(stream_, nullptr, 0U), 0U);

    uint32_t pos = 0U;
    TaskInfo* recordTask = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &recordTask), RT_ERROR_NONE);
    recordTask->stream = stream_;
    recordTask->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    recordTask->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    EXPECT_EQ(GetModelGroupSyncRecordOffset(stream_, recordTask, pos), 0U);

    tasks->ResetTaskRes();
    TaskInfo* fault = nullptr;
    TaskInfo* next = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &fault), RT_ERROR_NONE);
    uint32_t nextPos = 0U;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, nextPos, &next), RT_ERROR_NONE);
    fault->stream = stream_;
    fault->type = TS_TASK_TYPE_MODEL_EXECUTE;
    next->stream = stream_;
    next->type = TS_TASK_TYPE_MODEL_EXECUTE;
    EXPECT_EQ(GetModelGroupSyncRecordOffset(stream_, fault, pos), 0U);

    next->type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;
    uint32_t recordPos = 0U;
    TaskInfo* record = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, recordPos, &record), RT_ERROR_NONE);
    record->stream = stream_;
    record->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    record->u.davidEventRecordTaskInfo.isSyncRecordTask = 0U;
    EXPECT_EQ(GetModelGroupSyncRecordOffset(stream_, fault, pos), 0U);
    record->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    EXPECT_NE(GetModelGroupSyncRecordOffset(stream_, fault, pos), 0U);
    EXPECT_EQ(GetModelGroupSyncRecordOffset(stream_, fault, recordPos), 0U);
}

TEST_F(TaskTestV201, ModelExecStreamHelpersV201)
{
    const ScopeGuard reset([this]() { stream_->taskResMang_->ResetTaskRes(); });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    SyncRecordInfo recordId = {};
    EXPECT_EQ(ModelExecStreamAddEventRecord(stream_, 100, recordId), RT_ERROR_NONE);
    MOCKER(WaitSyncRecordCqe)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(true))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(ModelExecStreamSync(stream_, recordId, 100, 0U), RT_ERROR_NONE);
}

TEST_F(TaskTestV201, OldSyncRecordCannotClearReusedSlot)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const tasks = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    const ScopeGuard reset([tasks]() { tasks->ResetTaskRes(); });
    uint32_t pos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    task->stream = s;
    task->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    task->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    task->taskSn = 42U;
    task->flipNum = 1U;
    task->isCqeNeedConcern = true;
    const SyncRecordInfo staleRecordId = {pos, task->taskSn, 0U};
    s->ClearSyncRecordConcern(staleRecordId);
    EXPECT_TRUE(task->isCqeNeedConcern);
    const SyncRecordInfo recordId = {pos, task->taskSn, task->flipNum};
    s->ClearSyncRecordConcern(recordId);
    EXPECT_FALSE(task->isCqeNeedConcern);
}

TEST_F(TaskTestV201, ModelSynchronizeExecuteTimeoutAbortsModel)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Device* const dev = s->Device_();
    auto* const rawDev = static_cast<RawDevice*>(dev);
    const auto feature = static_cast<size_t>(RtOptionalFeatureType::RT_FEATURE_STREAM_DOT_SYNC_TIMEOUT_ABORT);
    const bool oldFeature = rawDev->featureSet_[feature];
    rawDev->featureSet_[feature] = true;

    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ASSERT_NE(model, nullptr);
    Notify* const notify = new (std::nothrow) Notify(dev->Id_(), dev->DevGetTsId());
    ASSERT_NE(notify, nullptr);
    model->SetEndGraphNotify(notify);
    model->SetModelExecutorType(EXECUTOR_TS);
    const ScopeGuard restore([rawDev, feature, oldFeature, modelHandle, dev]() {
        rawDev->featureSet_[feature] = oldFeature;
        EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    });
    MOCKER_CPP(&Model::SubmitExecuteTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER(EndGraphNtyWait).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER(ModelSerialSchedPostProc).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER(ModelExecStreamAddEventRecord).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER(ModelExecStreamSync).expects(once()).will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    MOCKER_CPP(&Context::ModelAbortById).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(model->SynchronizeExecute(s, 100), RT_ERROR_STREAM_SYNC_TIMEOUT);

    Stream baseStream(dev, 0);
    baseStream.context_ = s->Context_();
    model->AbortModelOnSyncTimeout(&baseStream, SyncRecordInfo{});
}

TEST_F(TaskTestV201, ModelGetStreamToSyncExecuteSkipsOuterAbortForV201Ts)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Device* const dev = s->Device_();
    auto* const rawDev = static_cast<RawDevice*>(dev);
    const auto feature = static_cast<size_t>(RtOptionalFeatureType::RT_FEATURE_STREAM_DOT_SYNC_TIMEOUT_ABORT);
    const bool oldFeature = rawDev->featureSet_[feature];
    rawDev->featureSet_[feature] = true;
    Context* const ctx = s->Context_();
    Stream* const oldDefault = ctx->DefaultStream_();

    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ASSERT_NE(model, nullptr);
    model->SetModelExecutorType(EXECUTOR_TS);
    const ScopeGuard restore([rawDev, feature, oldFeature, modelHandle, ctx, oldDefault]() {
        ctx->SetDefaultStream(oldDefault);
        rawDev->featureSet_[feature] = oldFeature;
        EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    });
    ctx->SetDefaultStream(s);
    MOCKER_CPP(&Model::SynchronizeExecute).expects(once()).will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    MOCKER_CPP(&Model::ModelAbort).expects(never());
    EXPECT_EQ(model->GetStreamToSyncExecute(100), RT_ERROR_STREAM_SYNC_TIMEOUT);
}

TEST_F(TaskTestV201, ModelGetStreamToSyncExecuteAbortsForAicpu)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Device* const dev = s->Device_();
    auto* const rawDev = static_cast<RawDevice*>(dev);
    const auto feature = static_cast<size_t>(RtOptionalFeatureType::RT_FEATURE_STREAM_DOT_SYNC_TIMEOUT_ABORT);
    const bool oldFeature = rawDev->featureSet_[feature];
    rawDev->featureSet_[feature] = true;
    Context* const ctx = s->Context_();
    Stream* const oldDefault = ctx->DefaultStream_();

    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ASSERT_NE(model, nullptr);
    model->SetModelExecutorType(EXECUTOR_AICPU);
    const ScopeGuard restore([rawDev, feature, oldFeature, modelHandle, ctx, oldDefault]() {
        ctx->SetDefaultStream(oldDefault);
        rawDev->featureSet_[feature] = oldFeature;
        EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
    });
    ctx->SetDefaultStream(s);
    MOCKER_CPP(&Model::SynchronizeExecute).expects(once()).will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    MOCKER_CPP(&Model::ModelAbort).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(model->GetStreamToSyncExecute(100), RT_ERROR_STREAM_SYNC_TIMEOUT);
}

namespace {
struct SyncRecvTestState {
    rtCqReport_t report = {};
    uint32_t count = 0U;
    rtError_t ret = RT_ERROR_REPORT_TIMEOUT;
    uint32_t calls = 0U;
    uint32_t sleepMs = 0U;
    bool emptyFirst = false;
};

SyncRecvTestState g_syncRecvState;

rtError_t RecvSyncCqeStub(const CqWaitInfo&, rtCqReport_t* report, uint32_t, uint32_t& count, const Device*)
{
    if (g_syncRecvState.sleepMs > 0U) {
        std::this_thread::sleep_for(std::chrono::milliseconds(g_syncRecvState.sleepMs));
    }
    if (g_syncRecvState.emptyFirst && (g_syncRecvState.calls == 0U)) {
        count = 0U;
        ++g_syncRecvState.calls;
        return RT_ERROR_REPORT_TIMEOUT;
    }
    if (report != nullptr) {
        *report = g_syncRecvState.report;
    }
    count = g_syncRecvState.count;
    ++g_syncRecvState.calls;
    return g_syncRecvState.ret;
}

void ResetSyncRecvState()
{
    g_syncRecvState = {};
    g_syncRecvState.ret = RT_ERROR_REPORT_TIMEOUT;
}
} // namespace

TEST_F(TaskTestV201, StreamLockReentrantAndCqeGateBasics)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    s->StreamLock();
    s->StreamLock();
    EXPECT_EQ(s->streamLockDepth_, 2U);
    s->StreamUnLock();
    EXPECT_EQ(s->streamLockDepth_, 1U);
    s->StreamUnLock();
    EXPECT_EQ(s->streamLockDepth_, 0U);

    EXPECT_FALSE(s->IsCqeRecvReserved());
    EXPECT_TRUE(s->TryEnterModelExec());
    EXPECT_TRUE(s->IsCqeRecvReserved());
    EXPECT_FALSE(s->TryEnterStreamSync());
    s->ExitModelExec();
    EXPECT_FALSE(s->IsCqeRecvReserved());
    EXPECT_TRUE(s->TryEnterStreamSync());
    EXPECT_FALSE(s->TryEnterModelExec());
    s->ExitStreamSync();

    s->EnterModelExec();
    s->EnterModelExec();
    s->ExitModelExec();
    s->ExitModelExec();
    s->EnterStreamSync();
    s->EnterStreamSync();
    s->ExitStreamSync();
    s->ExitStreamSync();
    s->ExitModelExec();
    s->ExitStreamSync();
    s->NotifyCqeGateWaiters();

    s->cqeGateState_.store(StreamWithDqs::CqeGateState{UINT32_MAX, 0U});
    EXPECT_FALSE(s->TryEnterModelExec());
    s->cqeGateState_.store(StreamWithDqs::CqeGateState{0U, UINT32_MAX});
    EXPECT_FALSE(s->TryEnterStreamSync());
    s->cqeGateState_.store(StreamWithDqs::CqeGateState{0U, 0U});
}

TEST_F(TaskTestV201, CqeGateWaitersWakeOnExit)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    s->EnterStreamSync();
    std::promise<void> started;
    auto modelFuture = std::async(std::launch::async, [&]() {
        started.set_value();
        s->EnterModelExec();
        s->ExitModelExec();
    });
    started.get_future().wait();
    EXPECT_EQ(modelFuture.wait_for(std::chrono::milliseconds(50)), std::future_status::timeout);
    s->ExitStreamSync();
    EXPECT_EQ(modelFuture.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    modelFuture.get();

    s->EnterModelExec();
    std::promise<void> syncStarted;
    auto syncFuture = std::async(std::launch::async, [&]() {
        syncStarted.set_value();
        s->EnterStreamSync();
        s->ExitStreamSync();
    });
    syncStarted.get_future().wait();
    EXPECT_EQ(syncFuture.wait_for(std::chrono::milliseconds(50)), std::future_status::timeout);
    s->ExitModelExec();
    EXPECT_EQ(syncFuture.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    syncFuture.get();
}

TEST_F(TaskTestV201, SyncRecordTaskHelpersAndSubmitFailure)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const tasks = static_cast<TaskResManageDavid*>(s->taskResMang_);
    const ScopeGuard reset([tasks]() { tasks->ResetTaskRes(); });
    uint32_t pos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    task->stream = s;
    task->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    task->u.davidEventRecordTaskInfo.isSyncRecordTask = 0U;
    EXPECT_FALSE(s->IsSyncRecordTask(*task));
    EXPECT_EQ(s->GetSyncRecordTaskAt(pos), nullptr);
    task->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    EXPECT_TRUE(s->IsSyncRecordTask(*task));
    EXPECT_EQ(s->GetSyncRecordTaskAt(pos), task);
    EXPECT_EQ(s->GetSyncRecordTaskAt(static_cast<uint32_t>(task->id + 1U)), nullptr);

    SyncRecordInfo recordId = {};
    MOCKER(ProcStreamRecordTask).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(s->SubmitSyncRecordTask(100, recordId), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(s->syncRecords_.empty());
}

TEST_F(TaskTestV201, WaitForSyncTurnMissingAndFinishSyncRecord)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() { s->taskResMang_->ResetTaskRes(); });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    const SyncRecordInfo missing = {7U, 0x00078001U, 0U};
    EXPECT_EQ(s->WaitForSyncTurn(missing), RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL);
    s->FinishSyncRecord(missing);
    EXPECT_TRUE(s->syncRecords_.empty());

    SyncRecordInfo first = {};
    SyncRecordInfo second = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, first), RT_ERROR_NONE);
    ASSERT_EQ(s->SubmitSyncRecordTask(100, second), RT_ERROR_NONE);
    s->FinishSyncRecord(missing);
    EXPECT_EQ(s->syncRecords_.size(), 2U);
    s->FinishSyncRecord(first);
    EXPECT_EQ(s->syncRecords_.size(), 1U);
    s->FinishSyncRecord(second);
    EXPECT_TRUE(s->syncRecords_.empty());
}

TEST_F(TaskTestV201, ClearSyncRecordConcernBranches)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const tasks = static_cast<TaskResManageDavid*>(s->taskResMang_);
    const ScopeGuard reset([tasks]() { tasks->ResetTaskRes(); });
    uint32_t pos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    task->stream = s;
    task->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    task->u.davidEventRecordTaskInfo.isSyncRecordTask = 0U;
    task->taskSn = 42U;
    task->flipNum = 1U;
    task->isCqeNeedConcern = true;
    const SyncRecordInfo recordId = {pos, task->taskSn, task->flipNum};
    s->ClearSyncRecordConcern(recordId);
    EXPECT_TRUE(task->isCqeNeedConcern);
    task->type = TS_TASK_TYPE_KERNEL_AICORE;
    s->ClearSyncRecordConcern(recordId);
    EXPECT_TRUE(task->isCqeNeedConcern);
    task->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    task->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    const SyncRecordInfo wrongSn = {pos, task->taskSn + 1U, task->flipNum};
    s->ClearSyncRecordConcern(wrongSn);
    EXPECT_TRUE(task->isCqeNeedConcern);
    const SyncRecordInfo missing = {pos + 1U, task->taskSn, task->flipNum};
    s->ClearSyncRecordConcern(missing);
    EXPECT_TRUE(task->isCqeNeedConcern);
}

TEST_F(TaskTestV201, CompleteSyncRecordBranches)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() { s->taskResMang_->ResetTaskRes(); });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    SyncRecordInfo first = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, first), RT_ERROR_NONE);
    EXPECT_EQ(s->CompleteSyncRecord(first, RT_ERROR_STREAM_SYNC_TIMEOUT, false), RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_TRUE(s->syncRecords_.empty());

    SyncRecordInfo second = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, second), RT_ERROR_NONE);
    TaskInfo* const recordTask = s->GetSyncRecordTaskAt(second.taskPos);
    ASSERT_NE(recordTask, nullptr);
    recordTask->isCqeNeedConcern = true;
    EXPECT_EQ(s->CompleteSyncRecord(second, RT_ERROR_NONE, true), RT_ERROR_NONE);
    EXPECT_TRUE(recordTask->isCqeNeedConcern);

    SyncRecordInfo third = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, third), RT_ERROR_NONE);
    s->SetErrCode(static_cast<uint32_t>(TS_ERROR_END_OF_SEQUENCE));
    EXPECT_EQ(s->CompleteSyncRecord(third, RT_ERROR_NONE, true), RT_ERROR_END_OF_SEQUENCE);
    s->SetErrCode(0U);
}

TEST_F(TaskTestV201, MarkSyncRecordTimedOutBranches)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() {
        s->taskResMang_->ResetTaskRes();
        s->SetNeedSyncFlag(false);
    });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    const SyncRecordInfo missing = {7U, 0x00078001U, 0U};
    s->MarkSyncRecordTimedOut(missing);
    EXPECT_TRUE(s->GetNeedSyncFlag());
    s->SetNeedSyncFlag(false);

    SyncRecordInfo first = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, first), RT_ERROR_NONE);
    s->MarkSyncRecordTimedOut(missing);
    EXPECT_EQ(s->syncRecords_.front()->state, StreamWithDqs::SyncRecordState::WAITING);
    s->MarkSyncRecordTimedOut(first);
    EXPECT_EQ(s->syncRecords_.front()->state, StreamWithDqs::SyncRecordState::TIMED_OUT);
    EXPECT_TRUE(s->GetNeedSyncFlag());
    s->FinishSyncRecord(first);
}

TEST_F(TaskTestV201, HandleTimedOutSyncRecordEarlyReturnsAndDrainError)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() {
        s->taskResMang_->ResetTaskRes();
        s->SetNeedSyncFlag(false);
    });
    const SyncRecordInfo missing = {7U, 0x00078001U, 0U};
    s->HandleTimedOutSyncRecord(missing);

    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    SyncRecordInfo recordId = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, recordId), RT_ERROR_NONE);
    s->HandleTimedOutSyncRecord(missing);
    EXPECT_EQ(s->syncRecords_.size(), 1U);
    s->HandleTimedOutSyncRecord(recordId);
    EXPECT_EQ(s->syncRecords_.size(), 1U);
    s->MarkSyncRecordTimedOut(recordId);
    MOCKER(DrainSyncRecordCqe).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    s->HandleTimedOutSyncRecord(recordId);
    EXPECT_TRUE(s->syncRecords_.empty());
}

TEST_F(TaskTestV201, WaitSyncRecordFinishedMissingRecord)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const SyncRecordInfo missing = {7U, 0x00078001U, 0U};
    EXPECT_EQ(s->WaitTaskFinished(missing, 100), RT_ERROR_STREAM_ABORT_SYNC_TASK_FAIL);
}

TEST_F(TaskTestV201, WaitSyncRecordFinishedTimeoutDeferFalse)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() {
        s->taskResMang_->ResetTaskRes();
        s->SetNeedSyncFlag(false);
    });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    SyncRecordInfo timeoutRecord = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, timeoutRecord), RT_ERROR_NONE);
    MOCKER(WaitSyncRecordCqe).expects(once()).will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    EXPECT_EQ(s->WaitSyncRecordFinished(timeoutRecord, 100, false), RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_TRUE(s->syncRecords_.empty());
}

TEST_F(TaskTestV201, WaitSyncRecordFinishedSuccessClearsConcern)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() { s->taskResMang_->ResetTaskRes(); });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    SyncRecordInfo successRecord = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, successRecord), RT_ERROR_NONE);
    TaskInfo* const recordTask = s->GetSyncRecordTaskAt(successRecord.taskPos);
    ASSERT_NE(recordTask, nullptr);
    recordTask->isCqeNeedConcern = true;
    MOCKER(WaitSyncRecordCqe).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(s->WaitTaskFinished(successRecord, 100), RT_ERROR_NONE);
    EXPECT_FALSE(recordTask->isCqeNeedConcern);
    EXPECT_TRUE(s->syncRecords_.empty());
}

TEST_F(TaskTestV201, WaitSyncRecordFinishedSuccessReceived)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() { s->taskResMang_->ResetTaskRes(); });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    SyncRecordInfo receivedRecord = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, receivedRecord), RT_ERROR_NONE);
    TaskInfo* const recordTask = s->GetSyncRecordTaskAt(receivedRecord.taskPos);
    ASSERT_NE(recordTask, nullptr);
    recordTask->isCqeNeedConcern = true;
    MOCKER(WaitSyncRecordCqe)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(true))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(s->WaitTaskFinished(receivedRecord, 100), RT_ERROR_NONE);
    EXPECT_TRUE(recordTask->isCqeNeedConcern);
    EXPECT_TRUE(s->syncRecords_.empty());
}

TEST_F(TaskTestV201, SubmitRecordTaskDefaultStreamSuccess)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Context* const ctx = s->Context_();
    Stream* const oldDefault = ctx->DefaultStream_();
    const ScopeGuard restore([ctx, oldDefault, s]() {
        ctx->SetDefaultStream(oldDefault);
        s->taskResMang_->ResetTaskRes();
        s->SetNeedSyncFlag(false);
    });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    ctx->SetDefaultStream(s);
    MOCKER(WaitSyncRecordCqe)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(true))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(s->SubmitRecordTask(100), RT_ERROR_NONE);
}

TEST_F(TaskTestV201, SubmitRecordTaskDefaultStreamClearsConcern)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Context* const ctx = s->Context_();
    Stream* const oldDefault = ctx->DefaultStream_();
    const ScopeGuard restore([ctx, oldDefault, s]() {
        ctx->SetDefaultStream(oldDefault);
        s->taskResMang_->ResetTaskRes();
        s->SetNeedSyncFlag(false);
    });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    ctx->SetDefaultStream(s);
    MOCKER(WaitSyncRecordCqe).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(s->SubmitRecordTask(100), RT_ERROR_NONE);
}

TEST_F(TaskTestV201, SubmitRecordTaskDefaultStreamTimeout)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Context* const ctx = s->Context_();
    Stream* const oldDefault = ctx->DefaultStream_();
    const ScopeGuard restore([ctx, oldDefault, s]() {
        ctx->SetDefaultStream(oldDefault);
        s->taskResMang_->ResetTaskRes();
        s->SetNeedSyncFlag(false);
    });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    ctx->SetDefaultStream(s);
    MOCKER(WaitSyncRecordCqe).expects(once()).will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    EXPECT_EQ(s->SubmitRecordTask(100), RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_TRUE(s->GetNeedSyncFlag());
}

TEST_F(TaskTestV201, SubmitRecordTaskDefaultStreamProcFailure)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Context* const ctx = s->Context_();
    Stream* const oldDefault = ctx->DefaultStream_();
    const ScopeGuard restore([ctx, oldDefault, s]() {
        ctx->SetDefaultStream(oldDefault);
        s->taskResMang_->ResetTaskRes();
        s->SetNeedSyncFlag(false);
    });
    ctx->SetDefaultStream(s);
    MOCKER(ProcStreamRecordTask).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(s->SubmitRecordTask(100), RT_ERROR_INVALID_VALUE);
}

TEST_F(TaskTestV201, SubmitRecordTaskDelegatesForNonDefaultStream)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Context* const ctx = s->Context_();
    Stream* const oldDefault = ctx->DefaultStream_();
    const ScopeGuard restore([ctx, oldDefault]() { ctx->SetDefaultStream(oldDefault); });
    ctx->SetDefaultStream(nullptr);
    MOCKER(ProcStreamRecordTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(s->SubmitRecordTask(100), RT_ERROR_NONE);
}

TEST_F(TaskTestV201, CqeRecvReservedSkipsCqeReclaim)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const starsEngine = static_cast<StarsEngine*>(engine_);
    uint32_t taskId = 0U;
    s->EnterModelExec();
    EXPECT_EQ(starsEngine->ProcLogicCqUntilEmpty(s, taskId), RT_ERROR_STREAM_EMPTY);
    EXPECT_EQ(starsEngine->TaskReclaimForSeparatedStm(s), RT_ERROR_NONE);
    s->ExitModelExec();
}

TEST_F(TaskTestV201, GetRtsqResumeOffsetFallbackTypesAndBaseStubs)
{
    auto* const tasks = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    const ScopeGuard reset([tasks]() { tasks->ResetTaskRes(); });
    const tsTaskType_t multiStepTypes[] = {
        TS_TASK_TYPE_DIRECT_SEND, TS_TASK_TYPE_MEMCPY, TS_TASK_TYPE_CCU_LAUNCH, TS_TASK_TYPE_FUSION_KERNEL,
        TS_TASK_TYPE_IPC_WAIT};
    for (const auto type : multiStepTypes) {
        uint32_t pos = 0U;
        TaskInfo* task = nullptr;
        ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
        task->stream = stream_;
        task->type = type;
        task->sqeNum = 3U;
        EXPECT_EQ(stream_->GetRtsqResumeOffset(task, pos), 3U);
        tasks->ResetTaskRes();
    }
    uint32_t pos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    task->stream = stream_;
    task->type = TS_TASK_TYPE_KERNEL_AICORE;
    EXPECT_EQ(stream_->GetRtsqResumeOffset(task, pos), 1U);
    SyncRecordInfo recordId = {};
    EXPECT_EQ(stream_->Stream::SubmitSyncRecordTask(100, recordId), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestV201, BaseStreamWaitTaskFinishedDelegatesToSynchronize)
{
    const SyncRecordInfo recordId = {};
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(stream_->Stream::WaitTaskFinished(recordId, 100), RT_ERROR_NONE);
}

TEST_F(TaskTestV201, DavidEventRecordSqeSyncRecordFlag)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    DavidEvent* const evt = new (std::nothrow) DavidEvent(stream_->Device_(), 0x1U, stream_->Context_(), false);
    ASSERT_NE(evt, nullptr);
    ASSERT_EQ(DavidEventRecordTaskInit(&task, evt, evt->EventId_()), RT_ERROR_NONE);
    task.u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    rtDavidSqe_t sqe = {};
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, &sqe, sqeInfo);
    EXPECT_NE(sqe.commonSqe.sqeHeader.taskId & RT_SYNC_TASK_FLAG, 0U);
    task.u.davidEventRecordTaskInfo.isSyncRecordTask = 0U;
    ToConstructSqe(&task, &sqe, sqeInfo);
    EXPECT_EQ(sqe.commonSqe.sqeHeader.taskId & RT_SYNC_TASK_FLAG, 0U);
    delete evt;
}

TEST_F(TaskTestV201, ProcLogicCqUntilEmptyReserved)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    s->EnterModelExec();
    ProcLogicCqUntilEmpty(s);
    s->ExitModelExec();
}

TEST_F(TaskTestV201, ProcReportMasksSyncRecordTargetFlag)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const tasks = static_cast<TaskResManageDavid*>(s->taskResMang_);
    const ScopeGuard reset([tasks]() { tasks->ResetTaskRes(); });
    uint32_t pos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    task->stream = s;
    task->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    task->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    task->taskSn = 0x00078001U;
    task->flipNum = 0U;
    rtCqReport_t report = {};
    report.sqHead = static_cast<uint16_t>(pos);
    report.streamId = static_cast<uint16_t>(task->taskSn);
    report.taskId = static_cast<uint16_t>(task->taskSn >> UINT16_BIT_NUM);
    bool isFinished = false;
    bool hasCqeReportErr = false;
    MOCKER(ProcLogicCqReport).stubs();
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        ProcReport(s->Device_(), static_cast<uint32_t>(s->Id_()), pos, 1U, &report, isFinished, hasCqeReportErr),
        RT_ERROR_NONE);
}

TEST_F(TaskTestV201, SyncTaskTargetedSyncRecordBranch)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const tasks = static_cast<TaskResManageDavid*>(s->taskResMang_);
    DvppGrp* const oldDvppGrp = s->dvppGrp_;
    const ScopeGuard restore([tasks, s, oldDvppGrp]() {
        tasks->ResetTaskRes();
        s->dvppGrp_ = oldDvppGrp;
        ResetSyncRecvState();
    });
    uint32_t pos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    task->stream = s;
    task->type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    task->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
    task->taskSn = 0x00078001U;
    s->dvppGrp_ = reinterpret_cast<DvppGrp*>(1U);
    ResetSyncRecvState();
    g_syncRecvState.ret = RT_ERROR_REPORT_TIMEOUT;
    g_syncRecvState.count = 0U;
    g_syncRecvState.sleepMs = 2U;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    EXPECT_EQ(SyncTask(s, pos, 1), RT_ERROR_STREAM_SYNC_TIMEOUT);
}

TEST_F(TaskTestV201, SyncTaskNonRecordTargetBranch)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const tasks = static_cast<TaskResManageDavid*>(s->taskResMang_);
    DvppGrp* const oldDvppGrp = s->dvppGrp_;
    const ScopeGuard restore([tasks, s, oldDvppGrp]() {
        tasks->ResetTaskRes();
        s->dvppGrp_ = oldDvppGrp;
        ResetSyncRecvState();
    });
    uint32_t pos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    task->stream = s;
    task->type = TS_TASK_TYPE_KERNEL_AICORE;
    s->dvppGrp_ = reinterpret_cast<DvppGrp*>(1U);
    ResetSyncRecvState();
    g_syncRecvState.ret = RT_ERROR_REPORT_TIMEOUT;
    g_syncRecvState.count = 0U;
    g_syncRecvState.sleepMs = 2U;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    EXPECT_EQ(SyncTask(s, pos, 1), RT_ERROR_STREAM_SYNC_TIMEOUT);
}

TEST_F(TaskTestV201, RecycleThreadProcCqeForOneStreamBranch)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    Device* const dev = s->Device_();
    Model* const oldModel = s->model_;
    CaptureModel captureModel(RT_MODEL_CAPTURE_MODEL);
    captureModel.context_ = s->Context_();
    s->model_ = &captureModel;
    const ScopeGuard restore([s, oldModel]() { s->model_ = oldModel; });
    const uint32_t oldSqId = s->sqId_;
    s->sqId_ = UINT32_MAX;
    const ScopeGuard sqRestore([s, oldSqId]() { s->sqId_ = oldSqId; });
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    s->SetNeedRecvCqeFlag(false);
    s->cqePendingCnt_.Set(0U);
    RecycleThreadDoForStarsV2(dev);
}

TEST_F(TaskTestV201, WaitSyncRecordCqeTimeoutAfterReport)
{
    ResetSyncRecvState();
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    g_syncRecvState.ret = RT_ERROR_NONE;
    g_syncRecvState.count = 1U;
    g_syncRecvState.report = {};
    g_syncRecvState.report.sqHead = 9U;
    g_syncRecvState.sleepMs = 2U;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    MOCKER(ProcReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    bool isCqeReceived = false;
    EXPECT_EQ(WaitSyncRecordCqe(stream_, recordId, 1, isCqeReceived), RT_ERROR_STREAM_SYNC_TIMEOUT);
    ResetSyncRecvState();
}

TEST_F(TaskTestV201, WaitSyncRecordCqeTimeout)
{
    ResetSyncRecvState();
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    g_syncRecvState.ret = RT_ERROR_REPORT_TIMEOUT;
    g_syncRecvState.count = 0U;
    g_syncRecvState.sleepMs = 2U;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    bool isCqeReceived = false;
    EXPECT_EQ(WaitSyncRecordCqe(stream_, recordId, 1, isCqeReceived), RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_FALSE(isCqeReceived);
}

TEST_F(TaskTestV201, WaitSyncRecordCqeRecvError)
{
    ResetSyncRecvState();
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    g_syncRecvState.ret = RT_ERROR_DRV_ERR;
    g_syncRecvState.count = 0U;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    bool isCqeReceived = false;
    EXPECT_EQ(WaitSyncRecordCqe(stream_, recordId, -1, isCqeReceived), RT_ERROR_DRV_ERR);
}

TEST_F(TaskTestV201, WaitSyncRecordCqeEmptyThenSuccess)
{
    ResetSyncRecvState();
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    g_syncRecvState.emptyFirst = true;
    g_syncRecvState.count = 1U;
    g_syncRecvState.report = {};
    g_syncRecvState.report.sqHead = 7U;
    g_syncRecvState.ret = RT_ERROR_NONE;
    MOCKER(RtCqRecv).expects(exactly(2)).will(invoke(RecvSyncCqeStub));
    MOCKER(ProcReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    bool isCqeReceived = false;
    EXPECT_EQ(WaitSyncRecordCqe(stream_, recordId, -1, isCqeReceived), RT_ERROR_NONE);
    EXPECT_TRUE(isCqeReceived);
}

TEST_F(TaskTestV201, WaitSyncRecordCqeModelGroupError)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    auto* const tasks = static_cast<TaskResManageDavid*>(s->taskResMang_);
    Device* const dev = s->Device_();
    const DevProperties origProps = dev->GetDevProperties();
    const ScopeGuard restore([&]() {
        tasks->ResetTaskRes();
        dev->RefreshDevProperties(origProps);
        ResetSyncRecvState();
    });
    DevProperties props = origProps;
    props.modelScheduleSoftware = false;
    dev->RefreshDevProperties(props);
    const tsTaskType_t types[] = {
        TS_TASK_TYPE_MODEL_EXECUTE, TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT, TS_TASK_TYPE_DAVID_EVENT_RECORD};
    TaskInfo* fault = nullptr;
    TaskInfo* record = nullptr;
    for (const auto type : types) {
        uint32_t pos = 0U;
        TaskInfo* task = nullptr;
        ASSERT_EQ(tasks->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
        task->stream = s;
        task->type = type;
        if (fault == nullptr) {
            fault = task;
        }
        if (type == TS_TASK_TYPE_DAVID_EVENT_RECORD) {
            task->u.davidEventRecordTaskInfo.isSyncRecordTask = 1U;
            record = task;
        }
    }
    ASSERT_NE(fault, nullptr);
    ASSERT_NE(record, nullptr);
    record->taskSn = 42U;
    record->flipNum = 1U;
    const SyncRecordInfo groupRecordId = {record->id, record->taskSn, record->flipNum};
    ResetSyncRecvState();
    g_syncRecvState.count = 1U;
    g_syncRecvState.report = {};
    g_syncRecvState.report.sqHead = fault->id;
    g_syncRecvState.report.errorType = RT_STARS_EXIST_ERROR;
    g_syncRecvState.ret = RT_ERROR_NONE;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    MOCKER(ProcReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    bool isCqeReceived = true;
    EXPECT_EQ(WaitSyncRecordCqe(s, groupRecordId, -1, isCqeReceived), RT_ERROR_NONE);
    EXPECT_FALSE(isCqeReceived);
}

TEST_F(TaskTestV201, DrainSyncRecordCqeTimeout)
{
    ResetSyncRecvState();
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    g_syncRecvState.ret = RT_ERROR_REPORT_TIMEOUT;
    g_syncRecvState.count = 0U;
    g_syncRecvState.sleepMs = 2U;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    bool isFinished = true;
    bool isCqeReceived = true;
    EXPECT_EQ(DrainSyncRecordCqe(stream_, recordId, 1, isFinished, isCqeReceived), RT_ERROR_NONE);
    EXPECT_FALSE(isFinished);
    EXPECT_FALSE(isCqeReceived);
}

TEST_F(TaskTestV201, DrainSyncRecordCqeCleanupReport)
{
    ResetSyncRecvState();
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    g_syncRecvState.count = 1U;
    g_syncRecvState.report = {};
    g_syncRecvState.report.sqHead = 7U;
    g_syncRecvState.report.errorType = RT_STARS_EXIST_ERROR;
    g_syncRecvState.ret = RT_ERROR_NONE;
    stream_->SetErrCode(static_cast<uint32_t>(TS_ERROR_END_OF_SEQUENCE));
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    MOCKER(ProcReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    bool isFinished = false;
    bool isCqeReceived = false;
    EXPECT_EQ(DrainSyncRecordCqe(stream_, recordId, 0, isFinished, isCqeReceived), RT_ERROR_NONE);
    EXPECT_TRUE(isFinished);
    EXPECT_TRUE(isCqeReceived);
    stream_->SetErrCode(0U);
    ResetSyncRecvState();
}

TEST_F(TaskTestV201, WaitSyncRecordCqeIdleTimeoutForceRecycle)
{
    ResetSyncRecvState();
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    g_syncRecvState.ret = RT_ERROR_REPORT_TIMEOUT;
    g_syncRecvState.count = 0U;
    stream_->isForceRecycle_ = true;
    MOCKER(RtCqRecv).expects(once()).will(invoke(RecvSyncCqeStub));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    bool isCqeReceived = true;
    EXPECT_EQ(WaitSyncRecordCqe(stream_, recordId, 10000, isCqeReceived), RT_ERROR_NONE);
    EXPECT_FALSE(isCqeReceived);
    stream_->isForceRecycle_ = false;
    ResetSyncRecvState();
}

TEST_F(TaskTestV201, TimedOutSyncRecordHandledByOwner)
{
    auto* const s = static_cast<StreamWithDqs*>(stream_);
    const ScopeGuard reset([s]() { s->taskResMang_->ResetTaskRes(); });
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    SyncRecordInfo first = {};
    SyncRecordInfo second = {};
    ASSERT_EQ(s->SubmitSyncRecordTask(100, first), RT_ERROR_NONE);
    ASSERT_EQ(s->SubmitSyncRecordTask(100, second), RT_ERROR_NONE);
    MOCKER(WaitSyncRecordCqe).expects(once()).will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    EXPECT_EQ(s->WaitTaskFinished(first, 100), RT_ERROR_STREAM_SYNC_TIMEOUT);

    std::promise<void> started;
    auto waiter = std::async(std::launch::async, [&]() {
        started.set_value();
        return s->WaitForSyncTurn(second);
    });
    started.get_future().wait();
    EXPECT_EQ(waiter.wait_for(std::chrono::milliseconds(50)), std::future_status::timeout);

    MOCKER(DrainSyncRecordCqe)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(-1), outBound(true), outBound(true))
        .will(returnValue(RT_ERROR_NONE));
    s->HandleTimedOutSyncRecord(first);
    EXPECT_EQ(waiter.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    if (waiter.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        s->FinishSyncRecord(first);
    }
    EXPECT_EQ(waiter.get(), RT_ERROR_NONE);
    EXPECT_EQ(s->syncRecords_.size(), 1U);
    s->FinishSyncRecord(second);
    EXPECT_TRUE(s->syncRecords_.empty());
}

namespace {
rtError_t ReceiveTestSyncRecord(
    const CqWaitInfo& waitInfo, rtCqReport_t* report, uint32_t, uint32_t& count, const Device*)
{
    EXPECT_EQ(waitInfo.streamId, 0x8001U);
    EXPECT_EQ(waitInfo.taskId, 7U);
    EXPECT_EQ(waitInfo.timeout, -1);
    *report = {};
    report->sqHead = 7U;
    count = 1U;
    return RT_ERROR_NONE;
}

rtError_t ReceiveEmptySyncRecord(const CqWaitInfo& waitInfo, rtCqReport_t*, uint32_t, uint32_t& count, const Device*)
{
    EXPECT_EQ(waitInfo.streamId, 0x8001U);
    EXPECT_EQ(waitInfo.taskId, 7U);
    EXPECT_EQ(waitInfo.timeout, RT_REPORT_WITHOUT_TIMEOUT);
    count = 0U;
    return RT_ERROR_REPORT_TIMEOUT;
}
} // namespace

TEST_F(TaskTestV201, WaitSyncRecordCqeUsesTargetedReceiveAndNeverTimeout)
{
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    MOCKER(RtCqRecv).expects(once()).will(invoke(ReceiveTestSyncRecord));
    MOCKER(ProcReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    bool isCqeReceived = false;
    EXPECT_EQ(WaitSyncRecordCqe(stream_, recordId, -1, isCqeReceived), RT_ERROR_NONE);
    EXPECT_TRUE(isCqeReceived);
}

TEST_F(TaskTestV201, DrainSyncRecordCqeWithoutTimeoutReceivesOnce)
{
    const SyncRecordInfo recordId = {7U, 0x00078001U, 0U};
    MOCKER(RtCqRecv).expects(once()).will(invoke(ReceiveEmptySyncRecord));
    bool isFinished = true;
    bool isCqeReceived = true;
    EXPECT_EQ(DrainSyncRecordCqe(stream_, recordId, 0, isFinished, isCqeReceived), RT_ERROR_NONE);
    EXPECT_FALSE(isFinished);
    EXPECT_FALSE(isCqeReceived);
}

TEST_F(TaskTestV201, rtLaunchDqsTask_NullApiInstance)
{
    MOCKER(Api::Instance).stubs().will(returnValue((Api*)NULL));
    rtDqsTaskCfg_t taskCfg = {};
    rtError_t ret = rtLaunchDqsTask(streamHandle_, &taskCfg);
    EXPECT_EQ(ret, ACL_ERROR_RT_INTERNAL_ERROR);
}

TEST_F(TaskTestV201, rtLaunchDqsTask_NullStream)
{
    rtDqsTaskCfg_t taskCfg = {};
    rtError_t ret = rtLaunchDqsTask(nullptr, &taskCfg);
    EXPECT_NE(ret, ACL_RT_SUCCESS);
}

TEST_F(TaskTestV201, rtLaunchDqsTask_Success)
{
    static ApiImpl impl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&impl)));
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::LaunchDqsTask).stubs().will(returnValue(RT_ERROR_NONE));

    rtDqsTaskCfg_t taskCfg = {};
    taskCfg.type = RT_DQS_TASK_SCHED_CONFIG;
    rtError_t ret = rtLaunchDqsTask(streamHandle_, &taskCfg);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
}

TEST_F(TaskTestV201, rtLaunchDqsTask_LaunchFail)
{
    static ApiImpl impl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&impl)));
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::LaunchDqsTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtDqsTaskCfg_t taskCfg = {};
    taskCfg.type = RT_DQS_TASK_SCHED_CONFIG;
    rtError_t ret = rtLaunchDqsTask(streamHandle_, &taskCfg);
    EXPECT_NE(ret, ACL_RT_SUCCESS);
}

TEST_F(TaskTestV201, ApiImplV201_LaunchDqsTask)
{
    ApiImplV201 implV201;
    MOCKER(DqsLaunchTask).stubs().will(returnValue(RT_ERROR_NONE));
    rtDqsTaskCfg_t taskCfg = {};
    taskCfg.type = RT_DQS_TASK_SCHED_CONFIG;
    rtError_t ret = implV201.LaunchDqsTask(stream_, &taskCfg);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, ApiImplV201_EventRecord_ExternalNotSupport)
{
    ApiImplV201 implV201;
    Event evt;
    rtError_t ret = implV201.EventRecord(&evt, stream_, RT_EVENT_RECORD_EXTERNAL);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestV201, ApiImplV201_EventRecord_DefaultFlag)
{
    ApiImplV201 implV201;
    rtEvent_t eventHandle = nullptr;
    rtError_t createRet = rtEventCreate(&eventHandle);
    ASSERT_EQ(createRet, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(eventHandle);
    ASSERT_NE(evt, nullptr);
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    rtError_t ret = implV201.EventRecord(evt, stream_, RT_EVENT_RECORD_DEFAULT);
    EXPECT_EQ(ret, RT_ERROR_CONTEXT_NULL);
    rtEventDestroy(eventHandle);
}

TEST_F(TaskTestV201, ApiImplV201_StreamWaitEvent_ExternalNotSupport)
{
    ApiImplV201 implV201;
    Event evt;
    rtError_t ret = implV201.StreamWaitEvent(stream_, &evt, 0U, RT_EVENT_WAIT_EXTERNAL);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestV201, ApiImplV201_StreamWaitEvent_DefaultFlag)
{
    ApiImplV201 implV201;
    rtEvent_t eventHandle = nullptr;
    rtError_t createRet = rtEventCreate(&eventHandle);
    ASSERT_EQ(createRet, RT_ERROR_NONE);
    Event* evt = rt_ut::UnwrapOrNull<Event>(eventHandle);
    ASSERT_NE(evt, nullptr);
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    rtError_t ret = implV201.StreamWaitEvent(stream_, evt, 0U, RT_EVENT_WAIT_DEFAULT);
    EXPECT_EQ(ret, RT_ERROR_CONTEXT_NULL);
    rtEventDestroy(eventHandle);
}

TEST_F(TaskTestV201, DISABLED_CheckKernelMemoryCorruption_V201_AllNull)
{
    EXPECT_NO_THROW(CheckKernelMemoryCorruption(nullptr, nullptr, 0, nullptr));
}

TEST_F(TaskTestV201, ConstructDavidAsyncUbDbSqe_AllNull)
{
    EXPECT_NO_THROW(ConstructDavidAsyncUbDbSqe(nullptr, nullptr));
}

TEST_F(TaskTestV201, GetStreamTaskInfo_NullDev)
{
    TaskInfo* result = GetStreamTaskInfo(nullptr, 0, 0);
    EXPECT_EQ(result, nullptr);
}

TEST_F(TaskTestV201, GetStreamTaskInfo_NullStream)
{
    TaskInfo* result = GetStreamTaskInfo(device_, 999, 0);
    EXPECT_EQ(result, nullptr);
}

TEST_F(TaskTestV201, ReleaseResourceForEndGraphNotifyWaitTaskOnlModel_Noop)
{
    EXPECT_NO_THROW(ReleaseResourceForEndGraphNotifyWaitTaskOnlModel(nullptr));
}

TEST_F(TaskTestV201, EndGraphNotifyWaitReadOnlyTask)
{
    Notify notify(0U, 0U);
    TaskInfo task = {};
    InitByStream(&task, stream_);
    ASSERT_EQ(EndGraphNotifyWaitTaskInit(&task, 3U, 5U, &notify), RT_ERROR_NONE);

    const TaskInfo& readOnlyTask = task;
    rtDavidSqe_t sqe = {};
    const TaskSqeInfo sqeInfo = {};
    ToConstructSqe(&task, &sqe, sqeInfo);
    EXPECT_EQ(sqe.notifySqe.notifyId, 3U);
    EXPECT_EQ(sqe.notifySqe.timeout, 5U);
    EXPECT_EQ(sqe.notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_WAIT);
    EXPECT_FALSE(sqe.notifySqe.cntFlag);
    EXPECT_NO_THROW(ReleaseResourceForEndGraphNotifyWaitTaskOnlModel(&readOnlyTask));
}

TEST_F(TaskTestV201, Test_PrintErrorInfoForDqsInterChipPreProcTask)
{
    stars_dqs_inter_chip_space_t interChipSpace[2] = {};
    interChipSpace[1].dst_alloc_error_code = 4U;
    interChipSpace[1].src_mbuf_handle = 0x123U;
    interChipSpace[1].dst_mbuf_handle = 0x456U;
    interChipSpace[1].mbuf_op_snapshot = {1U, 0U, 0U, 0U, 0U, 0U};
    StreamWithDqs* streamWithDqs = static_cast<StreamWithDqs*>(stream_);
    streamWithDqs->SetDqsInterChipSpace(interChipSpace);

    TaskInfo task = {};
    task.stream = stream_;
    task.u.dqsInterChipPreProcTask.groupIdx = 1U;
    PrintErrorInfoForDqsInterChipPreProcTask(&task, 0U);

    streamWithDqs->SetDqsInterChipSpace(nullptr);
}

TEST_F(TaskTestV201, Test_PrintErrorInfoForDqsInterChipPostProcTask)
{
    stars_dqs_inter_chip_space_t interChipSpace[2] = {};
    interChipSpace[1].src_mbuf_handle = 0x789U;
    interChipSpace[1].dst_mbuf_handle = 0xabcU;
    interChipSpace[1].mbuf_op_snapshot = {1U, 1U, 1U, 1U, 1U, 0U};
    StreamWithDqs* streamWithDqs = static_cast<StreamWithDqs*>(stream_);
    streamWithDqs->SetDqsInterChipSpace(interChipSpace);

    TaskInfo task = {};
    task.stream = stream_;
    task.u.dqsInterChipPostProcTask.groupIdx = 1U;
    PrintErrorInfoForDqsInterChipPostProcTask(&task, 0U);

    streamWithDqs->SetDqsInterChipSpace(nullptr);
}

TEST_F(TaskTestV201, Test_ModelAttrSet)
{
    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    rtMdlSchMode schMode = RT_MDL_SCH_EXCLUSIVE;
    ret = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, &schMode);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(mdl->GetSchMode(), ModelSchedMode::RT_MODEL_SCHED_EXCLUSIVE);

    schMode = RT_MDL_SCH_DEFAULT;
    ret = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, &schMode);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(mdl->GetSchMode(), ModelSchedMode::RT_MODEL_SCHED_NORMAL);

    ret = rtsSetModelAttr(nullptr, RT_MODEL_ATTR_SCH_MODE, &schMode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    ret = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    ret = rtsSetModelAttr(model, static_cast<rtModelAttr>(RT_MODEL_ATTR_BUFF + 1), &schMode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    ret = rtsSetModelAttr(model, RT_MODEL_ATTR_BUFF, &schMode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    rtMdlSchMode invalidMode = static_cast<rtMdlSchMode>(RT_MDL_SCH_EXCLUSIVE + 1);
    ret = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, &invalidMode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_ModelSerialSchedAttrToSqe)
{
    DevProperties origProps = stream_->Device_()->GetDevProperties();
    DevProperties props = origProps;
    props.modelScheduleSoftware = true;
    stream_->Device_()->RefreshDevProperties(props);

    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    rtMdlSchMode schMode = RT_MDL_SCH_EXCLUSIVE;
    ret = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, &schMode);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(mdl->GetSchMode(), ModelSchedMode::RT_MODEL_SCHED_EXCLUSIVE);

    mdl->headStreams_.push_back(stream_);

    Notify* notify = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notify, nullptr);

    TaskInfo task = {};
    task.stream = stream_;
    TaskInfo* tmpTask = &task;
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::DeviceGetBareTgid).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(tmpTask));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));

    ret = ModelSerialSchedPreProc(stream_, notify, mdl);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(
        task.u.modelSerialSchedTask.modelSchedMode, static_cast<uint32_t>(ModelSchedMode::RT_MODEL_SCHED_EXCLUSIVE));

    rtDavidSqe_t davidSqe = {};
    const TaskSqeInfo sqeInfo = {};
    ConstructSqeForModelSerialSchedPreProcTask(&task, static_cast<void*>(&davidSqe), sqeInfo);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.schedMode, static_cast<uint32_t>(ModelSchedMode::RT_MODEL_SCHED_EXCLUSIVE));

    ConstructSqeForModelSerialSchedPostProcTask(&task, static_cast<void*>(&davidSqe), sqeInfo);
    EXPECT_EQ(davidSqe.aicpuDqsSqe.schedMode, static_cast<uint32_t>(ModelSchedMode::RT_MODEL_SCHED_EXCLUSIVE));

    stream_->Device_()->RefreshDevProperties(origProps);
    delete notify;
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

namespace {
// Preserve the platform hook when exercising constructor registration and fallback paths.
class ScopedV201TaskSnHook {
public:
    // runtime_utest_task_v201 enables -fno-access-control for test-only state access.
    ScopedV201TaskSnHook() : runtime_(Runtime::Instance()), oldHook_(runtime_->allocTaskSnHook_) {}
    ~ScopedV201TaskSnHook() { runtime_->SetAllocTaskSnHook(oldHook_); }

private:
    Runtime* runtime_;
    Runtime::AllocTaskSnHook oldHook_;
};
} // namespace

TEST_F(TaskTestV201, AllocTaskSn_EncodesStreamAndTaskId)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    TaskInfo task = {};
    task.stream = stream_;
    for (const uint16_t taskId : {0U, 1U, 4088U}) {
        task.id = taskId;
        uint32_t taskSn = 0U;
        Runtime::Instance()->AllocTaskSn(&task, taskSn);
        EXPECT_EQ(taskSn & 0xFFFFU, static_cast<uint32_t>(stream_->Id_()) & 0xFFFFU);
        EXPECT_EQ(taskSn >> 16U, taskId);
        EXPECT_EQ(GetThreadLocalTaskId(static_cast<uint32_t>(stream_->Id_()), taskSn), taskId);
    }
}

TEST_F(TaskTestV201, AllocTaskSn_InvalidTaskFallsBackToSequence)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    TaskInfo task = {};
    uint32_t first = 0U;
    uint32_t second = 0U;
    Runtime::Instance()->AllocTaskSn(nullptr, first);
    Runtime::Instance()->AllocTaskSn(&task, second);
    EXPECT_EQ(second, (first + 1U) & 0x7FFFFFFFU);
}

TEST_F(TaskTestV201, ThreadLocalTaskId_MismatchedStreamKeepsOriginalValue)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    EXPECT_EQ(GetThreadLocalTaskId(2U, 0x12340001U), 0x12340001U);
}

TEST_F(TaskTestV201, SetThreadTaskId_DecodesTaskSnAndPreservesStream)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    const uint32_t oldTaskId = InnerThreadLocalContainer::GetLastTaskId();
    const uint32_t oldStreamId = InnerThreadLocalContainer::GetLastStreamId();
    SET_THREAD_TASKID_AND_STREAMID(7U, 0x00110007U);
    EXPECT_EQ(InnerThreadLocalContainer::GetLastTaskId(), 17U);
    EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), 7U);
    InnerThreadLocalContainer::SetLastTaskId(oldTaskId);
    InnerThreadLocalContainer::SetLastStreamId(oldStreamId);
}

TEST_F(TaskTestV201, AutoSplitSq_IsNotSupportedByV201)
{
    EXPECT_FALSE(device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_PERSISTENT_STREAM_UNLIMITED_DEPTH));
}

TEST_F(TaskTestV201, GetModelTaskId_PreservesPlatformSemantics)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    TaskInfo task = {};
    task.stream = stream_;
    task.id = 17U;
    Runtime::Instance()->AllocTaskSn(&task, task.taskSn);
    const uint32_t encodedTaskSn = task.taskSn;
    EXPECT_GT(encodedTaskSn, 65535U);
    EXPECT_EQ(Runtime::Instance()->GetModelTaskId(task), 17U);
    EXPECT_EQ(task.taskSn, encodedTaskSn);
    Model model;
    model.SetKernelTaskId(Runtime::Instance()->GetModelTaskId(task), stream_->GetExposedStreamId());
    uint32_t taskId = 0U;
    uint32_t streamId = 0U;
    EXPECT_EQ(impl.ModelGetTaskId(&model, &taskId, &streamId), RT_ERROR_NONE);
    EXPECT_EQ(taskId, 17U);
    EXPECT_EQ(streamId, static_cast<uint32_t>(stream_->GetExposedStreamId()));
}

TEST_F(TaskTestV201, GetExceptionTaskId_UsesTaskIdWithoutChangingTaskSn)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    TaskInfo task = {};
    task.stream = stream_;
    for (const uint16_t taskId : {0U, 1U, 4088U, 32759U}) {
        task.id = taskId;
        Runtime::Instance()->AllocTaskSn(&task, task.taskSn);
        const uint32_t originalTaskSn = task.taskSn;
        EXPECT_EQ(Runtime::Instance()->GetExceptionTaskId(task), taskId);
        EXPECT_EQ(task.taskSn, originalTaskSn);
    }
}

TEST_F(TaskTestV201, GetDvppReportTaskId_MatchesLaunchTaskId)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    for (const uint16_t taskId : {0U, 1U, 4088U, 32759U}) {
        for (const uint16_t streamId : {0U, 5U, 65535U}) {
            const uint32_t reportTaskSn = (static_cast<uint32_t>(taskId) << 16U) | streamId;
            EXPECT_EQ(Runtime::Instance()->GetDvppReportTaskId(reportTaskSn), taskId);
            EXPECT_EQ(GetThreadLocalTaskId(streamId, reportTaskSn), taskId);
        }
    }
}

namespace {
void CheckV201ExceptionCallbackTaskId(rtExceptionInfo_t* exceptionInfo)
{
    EXPECT_EQ(exceptionInfo->taskid, 17U);
    EXPECT_EQ(exceptionInfo->tid, 23U);
}

void CheckV201MissingExceptionTaskId(rtExceptionInfo_t* exceptionInfo)
{
    EXPECT_EQ(exceptionInfo->taskid, 0xFFFFFFFFU);
}

bool DeclineV201ExceptionTaskId(
    Runtime::TaskSnHookOp op, const TaskInfo* task, uint32_t streamId, uint32_t taskId, uint32_t& taskSn)
{
    UNUSED(task);
    UNUSED(streamId);
    UNUSED(taskId);
    EXPECT_EQ(op, Runtime::TaskSnHookOp::EXCEPTION_TASK_ID);
    // A hook that declines handling must not change the fallback result, even if it wrote the output.
    taskSn = 0U;
    return false;
}
} // namespace

TEST_F(TaskTestV201, TaskFailCallback_ReportsTaskIdInsteadOfEncodedTaskSn)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    TaskInfo task = {};
    task.stream = stream_;
    task.id = 17U;
    task.type = TS_TASK_TYPE_STARS_COMMON;
    Runtime::Instance()->AllocTaskSn(&task, task.taskSn);
    EXPECT_TRUE(device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL));
    MOCKER(GetTaskInfo).expects(once()).will(returnValue(&task));
    MOCKER(TaskFailCallBackNotify).expects(once()).will(invoke(CheckV201ExceptionCallbackTaskId));
    TaskFailCallBack(stream_->Id_(), task.id, 23U, TS_ERROR_AICORE_OVERFLOW, device_, false);
}

TEST_F(TaskTestV201, TaskFailCallback_MissingTaskPreservesInvalidTaskId)
{
    EXPECT_TRUE(device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL));
    MOCKER(GetTaskInfo).expects(once()).will(returnValue(static_cast<TaskInfo*>(nullptr)));
    MOCKER(TaskFailCallBackNotify).expects(once()).will(invoke(CheckV201MissingExceptionTaskId));
    TaskFailCallBack(stream_->Id_(), 17U, 23U, TS_ERROR_AICORE_OVERFLOW, device_, false);
}

TEST_F(TaskTestV201, GetExceptionTaskId_DeclinedHookPreservesFullTaskSn)
{
    ScopedV201TaskSnHook restoreHook;
    Runtime::Instance()->SetAllocTaskSnHook(&DeclineV201ExceptionTaskId);
    TaskInfo task = {};
    task.id = 17U;
    task.taskSn = 0x00110005U;
    EXPECT_EQ(Runtime::Instance()->GetExceptionTaskId(task), 0x00110005U);
}

TEST_F(TaskTestV201, ExceptionRegisters_UseCallbackTaskIdAndAreRemovedAfterNotify)
{
    ScopedV201TaskSnHook restoreHook;
    ApiImplV201 impl;
    // Exception register lookup and notification resolve the device on TS0, whereas this fixture uses TS1.
    const uint32_t previousTsId = InnerThreadLocalContainer::GetTsId();
    rtContext_t previousContext = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&previousContext), RT_ERROR_NONE);
    const ScopeGuard restoreContext([previousTsId, previousContext]() {
        EXPECT_EQ(rtSetTSDevice(previousTsId), RT_ERROR_NONE);
        EXPECT_EQ(rtCtxSetCurrent(previousContext), RT_ERROR_NONE);
    });
    ASSERT_EQ(rtSetTSDevice(RT_TSC_ID), RT_ERROR_NONE);
    ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);
    rtStream_t registerStreamHandle = nullptr;
    ASSERT_EQ(rtStreamCreateWithFlags(&registerStreamHandle, 0, RT_STREAM_DQS_CTRL), RT_ERROR_NONE);
    const ScopeGuard destroyRegisterStream(
        [&registerStreamHandle]() { EXPECT_EQ(rtStreamDestroy(registerStreamHandle), RT_ERROR_NONE); });
    Stream* const registerStream = rt_ut::UnwrapOrNull<Stream>(registerStreamHandle);
    ASSERT_NE(registerStream, nullptr);
    Device* const registerDevice = registerStream->Device_();
    ASSERT_EQ(registerDevice, Runtime::Instance()->GetDevice(registerDevice->Id_(), 0U, false));
    TaskInfo task = {};
    task.stream = registerStream;
    task.id = 17U;
    Runtime::Instance()->AllocTaskSn(&task, task.taskSn);
    StarsDeviceErrorInfo report = {};
    report.u.davidCoreErrorInfo.comm.streamId = static_cast<uint32_t>(registerStream->GetExposedStreamId());
    report.u.davidCoreErrorInfo.info[0].coreId = 3U;
    report.u.davidCoreErrorInfo.info[0].pcStart = 0x1234U;
    AddExceptionRegInfo(&report, 0U, AICORE_ERROR, &task);

    rtExceptionInfo_t exceptionInfo = {};
    exceptionInfo.deviceid = registerDevice->Id_();
    EXPECT_EQ(
        Runtime::Instance()->GetUserDevIdByDeviceId(registerDevice->Id_(), &exceptionInfo.deviceid), RT_ERROR_NONE);
    exceptionInfo.streamid = report.u.davidCoreErrorInfo.comm.streamId;
    exceptionInfo.taskid = 17U;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_INVALID;
    rtExceptionErrRegInfo_t* registers = nullptr;
    uint32_t count = 0U;
    EXPECT_EQ(GetExceptionRegInfo(&exceptionInfo, &registers, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 1U);
    if (registers != nullptr) {
        EXPECT_EQ(registers[0].coreId, 3U);
        EXPECT_EQ(registers[0].startPC, 0x1234U);
    }
    EXPECT_NE(registers, nullptr);

    // Notify accepts a physical device ID and converts it before calling registered callbacks.
    exceptionInfo.deviceid = registerDevice->Id_();
    TaskFailCallBackNotify(&exceptionInfo);
    registers = nullptr;
    count = 1U;
    EXPECT_EQ(GetExceptionRegInfo(&exceptionInfo, &registers, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 0U);
    EXPECT_EQ(registers, nullptr);
}

TEST_F(TaskTestV201, Test_IoctlUtil_CloseFd_Failed)
{
    GlobalMockObject::reset();
    IoctlUtil::GetInstance().starsFd_ = 5;
    MOCKER(mmClose).stubs().will(returnValue(-1));
    rtError_t ret = IoctlUtil::GetInstance().CloseFd();
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_SetModelNameWithCtrlMsg_Failed)
{
    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(mdl, nullptr);

    MOCKER(halTsdrvCtl).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    ret = SetModelNameWithCtrlMsg(mdl);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestV201, Test_DqsInterChipPostProcTaskInit_Failed)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);

    TaskInfo task = {};
    task.stream = stm;
    rtError_t error = DqsInterChipPostProcTaskInit(&task, 0U, DqsInterChipTaskType::DQS_INTER_CHIP_TASK_POSTPROC);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsPrepareTaskInit_MemCopySyncFailed)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = static_cast<StreamWithDqs*>(stm);
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    TaskInfo task = {};
    task.stream = stm;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_MEMORY));
    rtError_t error = DqsPrepareTaskInit(&task, stm, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

TEST_F(TaskTestV201, Test_DqsFrameAlignTaskInit_MemCopySyncFailed)
{
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    Stream* stm = CreateStreamAndGet(device_, 0, RT_STREAM_DQS_CTRL, nullptr);
    EXPECT_NE(stm, nullptr);

    stars_dqs_ctrl_space_t ctrlSpace = {};
    StreamWithDqs* streamWithDqs = static_cast<StreamWithDqs*>(stm);
    streamWithDqs->SetDqsCtrlSpace(&ctrlSpace);

    TaskInfo task = {};
    task.stream = stm;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_MEMORY));
    rtError_t error = DqsFrameAlignTaskInit(&task, stm, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stm;
}

namespace {
// Execute generated FCs against byte-addressable memory. MMIO stores are recorded as lifecycle events.
class DqsHandleIsaMachine {
public:
    uint64_t regs[11] = {};
    uint64_t csrs[4] = {0x900000009ULL};
    std::map<uint64_t, uint8_t> memory;
    std::vector<uint64_t> reads;
    std::vector<std::pair<uint64_t, uint64_t>> writes;

    uint64_t Read(uint64_t addr, size_t size = 8U)
    {
        uint64_t value = 0U;
        for (size_t i = 0; i < size; ++i) {
            value |= static_cast<uint64_t>(memory[addr + i]) << (i * 8U);
        }
        return value;
    }

    void Write(uint64_t addr, uint64_t value, size_t size = 8U)
    {
        for (size_t i = 0; i < size; ++i) {
            memory[addr + i] = static_cast<uint8_t>(value >> (i * 8U));
        }
    }

    template <typename T>
    static T Decode(const uint8_t* code)
    {
        T instr;
        (void)memcpy(&instr, code, sizeof(instr));
        return instr;
    }

    template <typename T>
    bool Run(const T& fc)
    {
        const auto code = reinterpret_cast<const uint8_t*>(&fc);
        size_t pc = 0U;
        for (size_t step = 0U; step < 10000U && pc < sizeof(fc); ++step) {
            const auto inst = Decode<RtStarsCondOpImm>(code + pc);
            const auto lhs = inst.rs1 < 11U ? regs[inst.rs1] : 0U;
            size_t next = pc + 4U;
            switch (inst.opCode) {
                case RT_STARS_COND_ISA_OP_CODE_LWI:
                    if (inst.func3 == RT_STARS_COND_ISA_LWI_FUNC3_LLWI) {
                        const auto op = Decode<RtStarsCondOpLLWI>(code + pc);
                        regs[op.rd] = (regs[op.rd] & 0xFFFE000000000000ULL) |
                                      (static_cast<uint64_t>(op.immdHigh) << 32U) | op.immdLow;
                        next += 4U;
                    } else {
                        const auto op = Decode<RtStarsCondOpLHWI>(code + pc);
                        regs[op.rd] = (regs[op.rd] & 0x1FFFFFFFFFFFFULL) | (static_cast<uint64_t>(op.immd) << 49U);
                    }
                    break;
                case RT_STARS_COND_ISA_OP_CODE_LOAD: {
                    const auto addr = lhs + static_cast<int64_t>(static_cast<int32_t>(inst.immd << 20U) >> 20U);
                    reads.push_back(addr);
                    regs[inst.rd] = Read(addr);
                    break;
                }
                case RT_STARS_COND_ISA_OP_CODE_STORE: {
                    const auto op = Decode<RtStarsCondOpStore>(code + pc);
                    const auto addr = regs[op.rs1] + ((op.immdHigh << 5U) | op.immdLow);
                    const auto size = 1U << op.func3;
                    const auto value = regs[op.rs2] & (size == 8U ? UINT64_MAX : (1ULL << (size * 8U)) - 1U);
                    if (value == 0x20000U &&
                        (csrs[RT_STARS_COND_CSR_AXI_USER_REG] & 0x900000009ULL) != 0x900000009ULL) {
                        return false; // Handle state is stored only after restoring virtual addressing.
                    }
                    writes.emplace_back(addr, value);
                    Write(addr, value, size);
                    break;
                }
                case RT_STARS_COND_ISA_OP_CODE_OP_IMM:
                    if (inst.func3 == RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI) {
                        regs[inst.rd] = lhs + static_cast<int64_t>(static_cast<int32_t>(inst.immd << 20U) >> 20U);
                    } else if (inst.func3 == RT_STARS_COND_ISA_OP_IMM_FUNC3_ANDI) {
                        regs[inst.rd] = lhs & inst.immd;
                    } else if (inst.func3 == RT_STARS_COND_ISA_OP_IMM_FUNC3_SLLI) {
                        regs[inst.rd] = lhs << (inst.immd & 63U);
                    } else if (inst.func3 == RT_STARS_COND_ISA_OP_IMM_FUNC3_SRLI) {
                        regs[inst.rd] = lhs >> (inst.immd & 63U);
                    } else {
                        return false;
                    }
                    break;
                case RT_STARS_COND_ISA_OP_CODE_OP: {
                    const auto op = Decode<RtStarsCondOpOp>(code + pc);
                    if (op.func7 == RT_STARS_COND_ISA_OP_FUNC7_MUL) {
                        regs[op.rd] = regs[op.rs1] * regs[op.rs2];
                    } else if (op.func3 == RT_STARS_COND_ISA_OP_FUNC3_AND) {
                        regs[op.rd] = regs[op.rs1] & regs[op.rs2];
                    } else if (op.func3 == RT_STARS_COND_ISA_OP_FUNC3_ADD) {
                        regs[op.rd] = regs[op.rs1] + regs[op.rs2];
                    } else {
                        return false;
                    }
                    break;
                }
                case RT_STARS_COND_ISA_OP_CODE_BRANCH: {
                    const auto op = Decode<RtStarsCondOpBranch>(code + pc);
                    const auto a = regs[op.rs1];
                    const auto b = regs[op.rs2];
                    bool take = false;
                    switch (op.func3) {
                        case RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ:
                            take = a == b;
                            break;
                        case RT_STARS_COND_ISA_BRANCH_FUNC3_BNE:
                            take = a != b;
                            break;
                        case RT_STARS_COND_ISA_BRANCH_FUNC3_BLT:
                            take = static_cast<int64_t>(a) < static_cast<int64_t>(b);
                            break;
                        case RT_STARS_COND_ISA_BRANCH_FUNC3_BLTU:
                            take = a < b;
                            break;
                        case RT_STARS_COND_ISA_BRANCH_FUNC3_BGEU:
                            take = a >= b;
                            break;
                        default:
                            return false;
                    }
                    if (take) {
                        next = ((csrs[RT_STARS_COND_CSR_JUMP_PC_REG] << 4U) | op.jumpInstrOffset) * 4U;
                    }
                    break;
                }
                case RT_STARS_COND_ISA_OP_CODE_SYSTEM: {
                    const auto op = Decode<RtStarsCondOpSystemCsr>(code + pc);
                    if (op.func3 == RT_STARS_COND_ISA_SYSTEM_FUNC3_BIA) {
                        break; // Memory is immediately visible in this sequential interpreter.
                    }
                    const auto old = csrs[op.csrReg];
                    if (op.func3 == RT_STARS_COND_ISA_SYSTEM_FUNC3_CSRRW) {
                        csrs[op.csrReg] = regs[op.rs1];
                    } else if (op.func3 == RT_STARS_COND_ISA_SYSTEM_FUNC3_CSRRS) {
                        csrs[op.csrReg] |= regs[op.rs1];
                    } else {
                        csrs[op.csrReg] &= ~regs[op.rs1];
                    }
                    regs[op.rd] = old;
                    break;
                }
                default:
                    return false; // Includes the intentional error instruction.
            }
            regs[0] = 0U;
            pc = next;
        }
        return pc == sizeof(fc);
    }

    size_t Event(uint64_t addr, uint64_t value) const
    {
        for (size_t i = 0U; i < writes.size(); ++i) {
            if (writes[i].first == addr && writes[i].second == value) {
                return i;
            }
        }
        return writes.size();
    }
};
constexpr uint32_t DQS_TEST_INVALID_HANDLE = 0x20000U;
} // namespace

TEST_F(TaskTestV201, DqsFreeInvalidatesEachInputAfterFree)
{
    for (uint8_t schedType : {1U, 2U}) {
        RtDqsMbufFreeFcPara para = {};
        para.mbufFreeAddr = 0x1000U;
        para.mbufHandleAddr = 0x2000U;
        para.freePreDotAddr = 0x3000U;
        para.freePostDotAddr = 0x3010U;
        para.mbufPoolIndexMax = 2U;
        para.schedType = schedType;
        RtStarsDqsMbufFreeFc fc = {};
        ConstructMbufFreeInstrFc(fc, para);
        DqsHandleIsaMachine vm;
        vm.Write(0x1000U, 0x4000U);
        vm.Write(0x1008U, 0x4010U);
        vm.Write(0x2000U, 0x123U, 4U);
        vm.Write(0x2004U, 0x456U, 4U);
        vm.Write(0x2008U, 0xABCDEFU, 4U);
        ASSERT_TRUE(vm.Run(fc));
        EXPECT_EQ(vm.Read(0x4000U, 4U), 0x123U);
        EXPECT_EQ(vm.Read(0x4010U, 4U), 0x456U);
        EXPECT_EQ(vm.Read(0x2000U, 4U), DQS_TEST_INVALID_HANDLE);
        EXPECT_EQ(vm.Read(0x2004U, 4U), DQS_TEST_INVALID_HANDLE);
        EXPECT_EQ(vm.Read(0x2008U, 4U), 0xABCDEFU);
        EXPECT_LT(vm.Event(0x4000U, 0x123U), vm.Event(0x2000U, DQS_TEST_INVALID_HANDLE));
        EXPECT_LT(vm.Event(0x4010U, 0x456U), vm.Event(0x2004U, DQS_TEST_INVALID_HANDLE));
        EXPECT_EQ(vm.Read(para.freePreDotAddr, 1U), 2U);
        EXPECT_EQ(vm.Read(para.freePostDotAddr, 1U), 2U);
        EXPECT_LT(vm.Event(para.freePreDotAddr, 1U), vm.Event(0x4000U, 0x123U));
        EXPECT_LT(vm.Event(0x4000U, 0x123U), vm.Event(para.freePostDotAddr, 1U));
        EXPECT_LT(vm.Event(para.freePreDotAddr, 2U), vm.Event(0x4010U, 0x456U));
        EXPECT_LT(vm.Event(0x4010U, 0x456U), vm.Event(para.freePostDotAddr, 2U));
    }
}

TEST_F(TaskTestV201, DqsFreeSkipsInvalidInputsOnEveryIterationAndRetry)
{
    for (uint8_t schedType : {1U, 2U}) {
        RtDqsMbufFreeFcPara para = {};
        para.mbufFreeAddr = 0x1000U;
        para.mbufHandleAddr = 0x2000U;
        para.freePreDotAddr = 0x3000U;
        para.freePostDotAddr = 0x3010U;
        para.mbufPoolIndexMax = 4U;
        para.schedType = schedType;
        RtStarsDqsMbufFreeFc fc = {};
        ConstructMbufFreeInstrFc(fc, para);
        DqsHandleIsaMachine vm;
        const uint32_t handles[] = {DQS_TEST_INVALID_HANDLE, 0U, UINT32_MAX, DQS_TEST_INVALID_HANDLE - 1U};
        for (uint32_t i = 0U; i < 4U; ++i) {
            vm.Write(0x1000U + i * 8U, 0x4000U + i * 16U);
            vm.Write(0x2000U + i * 4U, handles[i], 4U);
        }
        // A second invocation has no new input; a third refreshes only one route.
        for (uint32_t round = 0U; round < 3U; ++round) {
            if (round == 2U) {
                vm.Write(0x2000U, 0x123U, 4U);
            }
            vm.reads.clear();
            vm.writes.clear();
            ASSERT_TRUE(vm.Run(fc));
            for (uint32_t i = 0U; i < 4U; ++i) {
                const bool freed = (round == 0U && (i == 1U || i == 3U)) || (round == 2U && i == 0U);
                const auto handle = round == 2U && i == 0U ? 0x123U : handles[i];
                EXPECT_EQ(vm.Event(0x4000U + i * 16U, handle) < vm.writes.size(), freed);
                EXPECT_EQ(std::count(vm.reads.begin(), vm.reads.end(), 0x1000U + i * 8U), freed ? 1U : 0U);
                EXPECT_EQ(vm.Read(0x2000U + i * 4U, 4U), i == 2U ? UINT32_MAX : DQS_TEST_INVALID_HANDLE);
            }
            // Snapshot counters track completed input routes, including skipped invalid slots.
            EXPECT_EQ(vm.Read(para.freePreDotAddr, 1U), 4U);
            EXPECT_EQ(vm.Read(para.freePostDotAddr, 1U), 4U);
            for (uint32_t i = 0U; i < 4U; ++i) {
                const bool freed = (round == 0U && (i == 1U || i == 3U)) || (round == 2U && i == 0U);
                const auto handle = round == 2U && i == 0U ? 0x123U : handles[i];
                EXPECT_EQ(
                    std::count(
                        vm.writes.begin(), vm.writes.end(),
                        std::make_pair(para.freePreDotAddr, static_cast<uint64_t>(i + 1U))),
                    1U);
                EXPECT_EQ(
                    std::count(
                        vm.writes.begin(), vm.writes.end(),
                        std::make_pair(para.freePostDotAddr, static_cast<uint64_t>(i + 1U))),
                    1U);
                if (freed) {
                    EXPECT_LT(vm.Event(para.freePreDotAddr, i + 1U), vm.Event(0x4000U + i * 16U, handle));
                    EXPECT_LT(vm.Event(0x4000U + i * 16U, handle), vm.Event(para.freePostDotAddr, i + 1U));
                }
            }
            EXPECT_EQ(vm.regs[1], 0x1020U);
            EXPECT_EQ(vm.regs[2], 0x2010U);
            EXPECT_EQ(vm.regs[6], 4U);
        }
    }
}

TEST_F(TaskTestV201, DqsFreeKeepsDssRetainedFrame)
{
    for (uint32_t oldHandle : {DQS_TEST_INVALID_HANDLE, UINT32_MAX, 0x321U}) {
        for (uint32_t input : {DQS_TEST_INVALID_HANDLE, UINT32_MAX, 0x123U}) {
            RtDqsMbufFreeFcPara para = {};
            para.mbufFreeAddr = 0x1000U;
            para.mbufHandleAddr = 0x2000U;
            para.lastMbufHandleAddr = 0x5000U;
            para.freePreDotAddr = 0x3000U;
            para.freePostDotAddr = 0x3010U;
            para.mbufPoolIndexMax = 1U;
            para.schedType = 3U;
            RtStarsDqsMbufFreeFc fc = {};
            ConstructMbufFreeInstrFc(fc, para);
            DqsHandleIsaMachine vm;
            vm.Write(0x1000U, 0x4000U);
            vm.Write(0x2000U, input, 4U);
            vm.Write(0x5000U, oldHandle, 4U);
            ASSERT_TRUE(vm.Run(fc));
            EXPECT_EQ(vm.Read(0x2000U, 4U), input < DQS_TEST_INVALID_HANDLE ? DQS_TEST_INVALID_HANDLE : input);
            EXPECT_EQ(vm.Read(0x5000U, 4U), input >= DQS_TEST_INVALID_HANDLE ? oldHandle : input);
            const bool freed = input < DQS_TEST_INVALID_HANDLE && oldHandle < DQS_TEST_INVALID_HANDLE;
            EXPECT_EQ(vm.Event(0x4000U, oldHandle) < vm.writes.size(), freed);
            EXPECT_EQ(vm.Read(para.freePreDotAddr, 1U), 1U);
            EXPECT_EQ(vm.Read(para.freePostDotAddr, 1U), 1U);
        }
    }
}

TEST_F(TaskTestV201, DqsEnqueueInvalidatesOnlyTransferredOutputs)
{
    for (uint32_t error : {0U, 1U, 2U, 3U}) {
        RtStarsDqsFcPara para = {};
        para.prodqOwAddr = 0x1000U;
        para.ouputMbufHandleAddr = 0x2000U;
        para.enqueOpAddr = 0x3000U;
        para.mbufFreePara.mbufFreeAddr = 0x4000U;
        para.enquePreDotAddr = 0x5000U;
        para.enquePostDotAddr = 0x5010U;
        para.mbufPoolIndexMax = 2U;
        RtStarsDqsEnqueueFc fc = {};
        ConstructDqsEnqueueFc(fc, para);
        DqsHandleIsaMachine vm;
        for (uint32_t i = 0U; i < 2U; ++i) {
            vm.Write(0x1000U + i * 8U, 0x6000U + i * 16U);
            vm.Write(0x6000U + i * 16U, (static_cast<uint64_t>(i == 0U ? 1U : error) << 29U) | 0x789U);
            vm.Write(0x2000U + i * 4U, 0x123U + i, 4U);
            vm.Write(0x3000U + i * 8U, 0x7000U + i * 16U);
            vm.Write(0x4000U + i * 8U, 0x8000U + i * 16U);
        }
        const bool success = error < 2U;
        EXPECT_EQ(vm.Run(fc), success);
        EXPECT_EQ(vm.csrs[RT_STARS_COND_CSR_CSQ_STATUS_REG], success ? 0U : (error == 2U ? 0x6A6AU : 0x6B6BU));
        EXPECT_EQ(vm.Read(0x2000U, 4U), DQS_TEST_INVALID_HANDLE);
        EXPECT_EQ(vm.Read(0x2004U, 4U), success ? DQS_TEST_INVALID_HANDLE : 0x124U);
        EXPECT_EQ(vm.Read(0x7000U, 4U), 0x123U);
        EXPECT_EQ(vm.Read(0x7010U, 4U), success ? 0x124U : 0U);
        EXPECT_EQ(vm.Event(0x8010U, 0x789U) < vm.writes.size(), error == 0U);
        EXPECT_EQ(vm.Read(para.enquePostDotAddr, 1U), success ? 2U : 1U);
        if (success) {
            EXPECT_LT(vm.Event(0x7010U, 0x124U), vm.Event(0x2004U, DQS_TEST_INVALID_HANDLE));
        }
    }
}

TEST_F(TaskTestV201, DqsEnqueueRejectsInvalidOutputsBeforeOverwriteOnEveryIterationAndRetry)
{
    for (uint32_t position : {0U, 1U, 2U}) {
        for (uint32_t invalid : {DQS_TEST_INVALID_HANDLE, UINT32_MAX}) {
            for (uint32_t owError : {0U, 1U, 2U, 3U}) {
                RtStarsDqsFcPara para = {};
                para.prodqOwAddr = 0x1000U;
                para.ouputMbufHandleAddr = 0x2000U;
                para.enqueOpAddr = 0x3000U;
                para.mbufFreePara.mbufFreeAddr = 0x4000U;
                para.enquePreDotAddr = 0x5000U;
                para.enquePostDotAddr = 0x5010U;
                para.mbufPoolIndexMax = 3U;
                RtStarsDqsEnqueueFc fc = {};
                ConstructDqsEnqueueFc(fc, para);
                DqsHandleIsaMachine vm;
                const uint32_t handles[] = {0U, DQS_TEST_INVALID_HANDLE - 1U, 0x123U};
                for (uint32_t i = 0U; i < 3U; ++i) {
                    vm.Write(0x1000U + i * 8U, 0x6000U + i * 16U);
                    vm.Write(0x6000U + i * 16U, (static_cast<uint64_t>(i == position ? owError : 1U) << 29U) | 0x789U);
                    vm.Write(0x2000U + i * 4U, i == position ? invalid : handles[i], 4U);
                    vm.Write(0x3000U + i * 8U, 0x7000U + i * 16U);
                    vm.Write(0x4000U + i * 8U, 0x8000U + i * 16U);
                }
                vm.Write(0x200CU, 0xABCDEFU, 4U);
                for (uint32_t round = 0U; round < 3U; ++round) {
                    if (round == 2U) {
                        // Refresh every previously transferred output as PREPARE_OUT would.
                        for (uint32_t i = 0U; i <= position; ++i) {
                            vm.Write(0x2000U + i * 4U, 0x456U + i, 4U);
                        }
                        vm.Write(0x6000U + position * 16U, 1ULL << 29U);
                    }
                    vm.reads.clear();
                    vm.writes.clear();
                    vm.csrs[RT_STARS_COND_CSR_CSQ_STATUS_REG] = 0U;
                    const bool success = round == 2U;
                    EXPECT_EQ(vm.Run(fc), success);
                    EXPECT_EQ(vm.csrs[RT_STARS_COND_CSR_CSQ_STATUS_REG], success ? 0U : 0x5B5BU);
                    const uint32_t completed = round == 0U ? position : (success ? 3U : 0U);
                    EXPECT_EQ(vm.Read(para.enquePreDotAddr, 1U), completed);
                    EXPECT_EQ(vm.Read(para.enquePostDotAddr, 1U), completed);
                    for (uint32_t i = 0U; i < 3U; ++i) {
                        const bool enqueued = success || (round == 0U && i < position);
                        const uint32_t handle = success && i <= position ? 0x456U + i : handles[i];
                        EXPECT_EQ(vm.Event(0x7000U + i * 16U, handle) < vm.writes.size(), enqueued);
                        EXPECT_EQ(std::count(vm.reads.begin(), vm.reads.end(), 0x1000U + i * 8U), enqueued ? 1U : 0U);
                        EXPECT_EQ(std::count(vm.reads.begin(), vm.reads.end(), 0x6000U + i * 16U), enqueued ? 1U : 0U);
                        EXPECT_EQ(vm.Event(0x8000U + i * 16U, 0x789U), vm.writes.size());
                        const uint32_t expected =
                            success || i < position ? DQS_TEST_INVALID_HANDLE : (i == position ? invalid : handles[i]);
                        EXPECT_EQ(vm.Read(0x2000U + i * 4U, 4U), expected);
                        if (enqueued) {
                            EXPECT_LT(
                                vm.Event(0x7000U + i * 16U, handle),
                                vm.Event(0x2000U + i * 4U, DQS_TEST_INVALID_HANDLE));
                        }
                    }
                    EXPECT_EQ(vm.Read(0x200CU, 4U), 0xABCDEFU);
                    EXPECT_EQ(vm.regs[10], completed);
                }
            }
        }
    }
}

TEST_F(TaskTestV201, DqsFreeDssCountsSkippedAndFreedRoutesOnce)
{
    RtDqsMbufFreeFcPara para = {};
    para.mbufFreeAddr = 0x1000U;
    para.mbufHandleAddr = 0x2000U;
    para.lastMbufHandleAddr = 0x5000U;
    para.sizeofHandleCache = sizeof(input_mbuf_cache_t);
    para.freePreDotAddr = 0x3000U;
    para.freePostDotAddr = 0x3010U;
    para.mbufPoolIndexMax = 3U;
    para.schedType = 3U;
    RtStarsDqsMbufFreeFc fc = {};
    ConstructMbufFreeInstrFc(fc, para);
    DqsHandleIsaMachine vm;
    const uint32_t inputs[] = {DQS_TEST_INVALID_HANDLE, 0x123U, 0x456U};
    const uint32_t last[] = {0x789U, DQS_TEST_INVALID_HANDLE, 0U};
    for (uint32_t i = 0U; i < 3U; ++i) {
        vm.Write(0x1000U + 8U * i, 0x4000U + 16U * i);
        vm.Write(0x2000U + 4U * i, inputs[i], 4U);
        vm.Write(0x5000U + para.sizeofHandleCache * i, last[i], 4U);
    }
    ASSERT_TRUE(vm.Run(fc));
    EXPECT_EQ(vm.Event(0x4000U, 0x789U), vm.writes.size());
    EXPECT_EQ(vm.Event(0x4010U, DQS_TEST_INVALID_HANDLE), vm.writes.size());
    EXPECT_LT(vm.Event(para.freePreDotAddr, 3U), vm.Event(0x4020U, 0U));
    EXPECT_LT(vm.Event(0x4020U, 0U), vm.Event(para.freePostDotAddr, 3U));
    for (uint32_t i = 0U; i < 3U; ++i) {
        EXPECT_EQ(vm.Read(0x2000U + 4U * i, 4U), DQS_TEST_INVALID_HANDLE);
        EXPECT_EQ(vm.Read(0x5000U + para.sizeofHandleCache * i, 4U), i == 0U ? last[i] : inputs[i]);
        EXPECT_EQ(
            std::count(
                vm.writes.begin(), vm.writes.end(), std::make_pair(para.freePreDotAddr, static_cast<uint64_t>(i + 1U))),
            1U);
        EXPECT_EQ(
            std::count(
                vm.writes.begin(), vm.writes.end(),
                std::make_pair(para.freePostDotAddr, static_cast<uint64_t>(i + 1U))),
            1U);
    }
    EXPECT_EQ(vm.Read(para.freePreDotAddr, 1U), 3U);
    EXPECT_EQ(vm.Read(para.freePostDotAddr, 1U), 3U);
}

namespace {
RtStarsDqsPrepareFcPara DqsPrepareTestParams()
{
    RtStarsDqsPrepareFcPara para = {};
    para.outputQueueNum = 3U;
    para.csPtrInputMbufHandleAddr = 0x1000U;
    para.csPtrInputHeadPoolBaseAddr = 0x1100U;
    para.csPtrInputHeadPoolBlockSize = 0x1200U;
    para.csPtrOutputMbufAllocAddr = 0x2000U;
    para.csPtrOutputMbufHandleAddr = 0x4000U;
    para.csPtrOutputHeadPoolBaseAddr = 0x5000U;
    para.csPtrOutputHeadPoolBlockSize = 0x6000U;
    para.allocPostDotAddr = 0x7000U;
    para.prepareErrorCodeAddr = 0x7010U;
    para.dfxMbufAllocPoolIdx = 0x7020U;
    para.dfxMbufAllocResult = 0x7030U;
    return para;
}

void InitDqsPrepareTestMemory(DqsHandleIsaMachine& vm, const uint32_t failedRoute, const uint32_t error)
{
    vm.Write(0x1000U, 0U, 4U);
    vm.Write(0x1100U, 0x10000U);
    vm.Write(0x1200U, 256U, 4U);
    for (uint32_t j = 0U; j < 32U; ++j) {
        vm.Write(0x10000U + j * 8U, 0x8899AABB00000000ULL + j);
    }
    const uint32_t handles[] = {0U, 0x400U, DQS_TEST_INVALID_HANDLE - 1U};
    for (uint32_t i = 0U; i < 3U; ++i) {
        vm.Write(0x2000U + 8U * i, 0x3000U + 16U * i);
        vm.Write(0x3000U + 16U * i, (static_cast<uint64_t>(i == failedRoute ? error : 0U) << 29U) | handles[i]);
        vm.Write(0x4000U + 4U * i, DQS_TEST_INVALID_HANDLE, 4U);
        vm.Write(0x5000U + 8U * i, 0x100000U * (i + 1U));
        vm.Write(0x6000U + 4U * i, 256U, 4U);
    }
    vm.Write(0x400CU, 0xABCDEFU, 4U);
}
} // namespace

TEST_F(TaskTestV201, DqsPreparePopulatesEveryOutputBeforeSuccessfulReturn)
{
    auto para = DqsPrepareTestParams();
    RtStarsDqsPrepareOutFc fc = {};
    ConstructDqsPrepareFc(fc, para);
    DqsHandleIsaMachine vm;
    InitDqsPrepareTestMemory(vm, 3U, 0U);
    ASSERT_TRUE(vm.Run(fc));
    const uint32_t handles[] = {0U, 0x400U, DQS_TEST_INVALID_HANDLE - 1U};
    for (uint32_t i = 0U; i < 3U; ++i) {
        EXPECT_EQ(vm.Read(0x4000U + i * 4U, 4U), handles[i]);
        EXPECT_EQ(std::count(vm.reads.begin(), vm.reads.end(), 0x3000U + 16U * i), 1U);
        const uint64_t dst = 0x100000U * (i + 1U) + (handles[i] >> 10U) * 256U;
        for (uint32_t j = 0U; j < 32U; ++j) {
            EXPECT_EQ(vm.Read(dst + 8U * j), vm.Read(0x10000U + 8U * j));
        }
    }
    EXPECT_EQ(vm.Read(para.allocPostDotAddr, 1U), 3U);
    EXPECT_EQ(vm.Read(para.prepareErrorCodeAddr, 1U), 0U);
    EXPECT_EQ(vm.Read(0x400CU, 4U), 0xABCDEFU);
}

TEST_F(TaskTestV201, DqsPrepareStopsAtFailedAllocationAndPreservesRemainingSlots)
{
    for (uint32_t failedRoute : {0U, 1U, 2U}) {
        for (uint32_t error : {1U, 2U, 3U, 4U, 5U, 6U, 7U}) {
            auto para = DqsPrepareTestParams();
            RtStarsDqsPrepareOutFc fc = {};
            ConstructDqsPrepareFc(fc, para);
            DqsHandleIsaMachine vm;
            InitDqsPrepareTestMemory(vm, failedRoute, error);
            EXPECT_FALSE(vm.Run(fc));
            EXPECT_EQ(vm.Read(para.allocPostDotAddr, 1U), failedRoute);
            EXPECT_EQ(vm.Read(para.prepareErrorCodeAddr, 1U), error);
            EXPECT_EQ(vm.Read(para.dfxMbufAllocPoolIdx, 4U), failedRoute);
            EXPECT_EQ(vm.Read(para.dfxMbufAllocResult, 4U), error << 29U);
            const uint32_t handles[] = {0U, 0x400U, DQS_TEST_INVALID_HANDLE - 1U};
            for (uint32_t i = 0U; i < 3U; ++i) {
                EXPECT_EQ(vm.Read(0x4000U + i * 4U, 4U), i < failedRoute ? handles[i] : DQS_TEST_INVALID_HANDLE);
                EXPECT_EQ(std::count(vm.reads.begin(), vm.reads.end(), 0x3000U + 16U * i), i <= failedRoute ? 1U : 0U);
            }
            EXPECT_EQ(vm.Read(0x400CU, 4U), 0xABCDEFU);
        }
    }
}
