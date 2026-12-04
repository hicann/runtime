/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "runtime/rt.h"
#include "event.hpp"
#include "scheduler.hpp"
#include "gtest/gtest.h"
#include "stars.hpp"
#include "hwts.hpp"
#include "npu_driver.hpp"
#include "event.hpp"
#include "notify.hpp"
#include "subscribe.hpp"
#include "task_res.hpp"
#include "rt_unwrap.h"
#include "stars_engine.hpp"
#include "raw_device.hpp"
#include "barrier_task.h"
#include "count_notify.hpp"
#include "ffts_task.h"
#include "cond_op_stream_task.h"
#include "cond_op_label_task.h"
#include "maintenance_task.h"
#include "timeout_set_task.h"
#include "kernel.hpp"
#include <thread>
#include <chrono>
#include <vector>
#include <atomic>
#include <algorithm>
#include "ctrl_stream.hpp"
#include "ctrl_stream.hpp"
#include "runtime.hpp"
#include "runtime_keeper.h"
#include "mockcpp/mockcpp.hpp"
#include "uma_arg_loader.hpp"
#include "driver/ascend_hal.h"
#include "osal.hpp"
#include "api.hpp"
#include "stars.hpp"
#include "hwts.hpp"
#include "profiler.hpp"
#include "profiler_struct.hpp"
#include "profiling/prof_api.h"
#include "task_submit.hpp"
#include "../../task_test_helper.h"
#include "thread_local_container.hpp"
#include "device/device_error_proc.hpp"
#include "memory_task.h"
#include "davinci_kernel_task.h"
#include "davinci_multiple_task.h"
#include "stub_task.hpp"
#include "task.hpp"
#include "para_convertor.hpp"
#include "runtime_task_manager.h"
#include "sq_exec_times_addr_task.h"
#include "model_maintaince_task.h"
#include "cmo_task.h"
#include "task_info_v100.h"
#include "event_task.h"
#include "notify_task.h"
#include "api_impl.hpp"
#include "stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "snapshot_process_helper.hpp"
#include "inner_thread_local.hpp"
#include <fstream>
#include <cstdio>

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

using namespace testing;
using namespace cce::runtime;

class CloudV2TaskTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        GlobalMockObject::verify();
        (void)rtSetDevice(0);
        rtError_t error1 = rtStreamCreate(&streamHandle_, 0);
        rtError_t error2 = rtEventCreate(&eventHandle_);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        event_ = rt_ut::UnwrapOrNull<Event>(eventHandle_);
        std::cout << "CloudV2TaskTest start: " << error1 << ", " << error2 << std::endl;
    }

    static void TearDownTestCase()
    {
        rtError_t error1 = rtStreamDestroy(streamHandle_);
        rtError_t error2 = rtEventDestroy(eventHandle_);
        std::cout << "CloudV2TaskTest: " << error1 << ", " << error2 << std::endl;
        rtDeviceReset(0);
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }

    static Stream* stream_;
    static Event* event_;
    static rtStream_t streamHandle_;
    static rtEvent_t eventHandle_;
};

Stream* CloudV2TaskTest::stream_ = NULL;
Event* CloudV2TaskTest::event_ = NULL;
rtStream_t CloudV2TaskTest::streamHandle_ = NULL;
rtEvent_t CloudV2TaskTest::eventHandle_ = NULL;

drvError_t drvDeviceGetTransWay_cloud_v2_stub_1(void* src, void* dst, uint8_t* trans_type)
{
    drvError_t error = DRV_ERROR_NONE;
    *trans_type = RT_MEMCPY_CHANNEL_TYPE_PCIe;

    return error;
}

drvError_t drvDeviceGetTransWay_cloud_v2_stub_2(void* src, void* dst, uint8_t* trans_type)
{
    drvError_t error = DRV_ERROR_NONE;
    *trans_type = RT_MEMCPY_CHANNEL_TYPE_HCCs;

    return error;
}

rtError_t MemCopySync_cloud_v2_stub(
    NpuDriver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    memcpy(dst, src, destMax);
    return RT_ERROR_NONE;
}

TEST_F(CloudV2TaskTest, MemWaitModelIsNull)
{
    TaskInfo task = {};
    uint64_t devAddr = 0;
    task.stream = stream_;
    task.typeName = "EVENT_WAIT";
    task.type = TS_TASK_TYPE_CAPTURE_WAIT;
    rtError_t ret = MemWaitValueTaskInit(&task, (void*)(&devAddr), 0U, 0U);
    EXPECT_EQ(ret, RT_ERROR_MODEL_NULL);
}

TEST_F(CloudV2TaskTest, MemWaitValueTaskInitClearsEvent)
{
    TaskInfo task = {};
    uint64_t devAddr = 0;
    task.stream = stream_;
    task.typeName = "MEM_WAIT_VALUE";
    task.type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    task.u.memWaitValueTask.event = event_;

    const rtError_t ret = MemWaitValueTaskInit(&task, static_cast<void*>(&devAddr), 0U, 0U);

    ASSERT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(task.u.memWaitValueTask.event, nullptr);
    MemWaitTaskUnInit(&task);
}

TEST_F(CloudV2TaskTest, SnapShotAclGraphRestoreWithUbFlag)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    RawDevice* device = dynamic_cast<RawDevice*>(Runtime::Instance()->GetDevice(0, 0));
    ASSERT_NE(device, nullptr);
    MOCKER_CPP_VIRTUAL(device, &RawDevice::RestoreSqCqPool).stubs().will(returnValue(RT_ERROR_NONE));

    const rtError_t error = SnapShotAclGraphRestore(device);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(CloudV2TaskTest, stream_IsReclaimAsync)
{
    rtError_t error;
    rtStream_t stream;
    rtContext_t ctx;
    TaskInfo tsk = {};
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    tsk.type = TS_TASK_TYPE_FFTS_PLUS;
    stream_var->IsReclaimAsync(&tsk);
    tsk.type = TS_TASK_TYPE_NOTIFY_WAIT;
    stream_var->IsReclaimAsync(&tsk);
    tsk.type = TS_TASK_TYPE_NOTIFY_RECORD;
    stream_var->IsReclaimAsync(&tsk);
    tsk.type = TS_TASK_TYPE_MEMCPY;
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    stream_var->IsReclaimAsync(&tsk);
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2H;
    stream_var->IsReclaimAsync(&tsk);
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    stream_var->IsReclaimAsync(&tsk);
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    stream_var->IsReclaimAsync(&tsk);
    error = rtStreamDestroy(stream);
}

TEST_F(CloudV2TaskTest, PrintMemcpyAsyncErrorInfoIncludesCopyDetails)
{
    EXPECT_STREQ(AsyncCpyMethodToString(static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY)), "NA");
    EXPECT_STREQ(AsyncCpyMethodToString(static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D)), "RT_ASYNC_CPY_2D(1)");
    EXPECT_STREQ(
        AsyncCpyMethodToString(static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH)), "RT_ASYNC_CPY_BATCH(2)");
    EXPECT_STREQ(AsyncCpyMethodToString(UINT8_MAX), "NA");

    uint32_t src = 1U;
    uint32_t dst = 0U;
    TaskInfo task = {};
    task.stream = stream_;
    task.u.memcpyAsyncTaskInfo.src = &src;
    task.u.memcpyAsyncTaskInfo.destPtr = &dst;
    task.u.memcpyAsyncTaskInfo.size = sizeof(src);
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    task.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH);
    task.u.memcpyAsyncTaskInfo.isD2dCross8P = true;
    stream_->errorMsg_.clear();

    PrintErrorInfoForMemcpyAsyncTask(&task, 0U);

    ASSERT_FALSE(stream_->errorMsg_.empty());
    EXPECT_NE(stream_->errorMsg_.back().second.find("copy_method=RT_ASYNC_CPY_BATCH(2)"), std::string::npos);
    EXPECT_NE(stream_->errorMsg_.back().second.find("is_d2d_cross_8p=1"), std::string::npos);
}

TEST_F(CloudV2TaskTest, stars_timeout_sqe)
{
    TaskInfo task = {};
    TaskInfo task1 = {};
    rtError_t error;
    error = rtSetOpExecuteTimeOut(10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_VECTOR);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_VECTOR, 10);

    rtStarsSqe_t sqe1, sqe2;
    InitByStream(&task, stream_);
    TimeoutSetTaskInitV1(&task);
    TimeoutSetTaskUpdate(&task, static_cast<rtTaskTimeoutType_t>(2), 10);
    EXPECT_FALSE(task.u.timeoutSetTask.opWaitTimeoutEn);
    EXPECT_FALSE(task.u.timeoutSetTask.opExecuteTimeoutEn);

    TimeoutSetTaskInit(&task, RT_TIMEOUT_TYPE_OP_EXECUTE, 10);
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, &sqe1, TaskSqeInfo{0ULL, 0ULL});
    Complete(&task, 0);

    InitByStream(&task1, stream_);
    Kernel* vecKernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_VECTOR);
    AicTaskInit(&task1, vecKernel, vecKernel->GetKernelAttrType(), 1, nullptr);
    delete vecKernel;
    task1.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task1, &sqe2, TaskSqeInfo{0ULL, 0ULL});

    TaskCfg taskcfg = {};
    taskcfg.isBaseValid = 1U;
    taskcfg.base.dumpflag = RT_KERNEL_DUMPFLAG;
    Kernel* aicKernel1 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel1, aicKernel1->GetKernelAttrType(), 1, &taskcfg);
    delete aicKernel1;
    EXPECT_EQ(task.u.aicTaskInfo.comm.kernelFlag, RT_KERNEL_DUMPFLAG);

    delete kernel;
}

TEST_F(CloudV2TaskTest, stars_mix_sqe_1)
{
    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtSetOpExecuteTimeOut(10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsSqe_t sqe;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    Kernel* aicKernel2 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel2, aicKernel2->GetKernelAttrType(), 1, nullptr);
    delete aicKernel2;
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&task);

    rtStreamDestroy(stream);
    delete kernel;
}

TEST_F(CloudV2TaskTest, stars_mix_sqe_2)
{
    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;

    error = rtSetOpExecuteTimeOut(10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsSqe_t sqe;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    Kernel* aicKernel3 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel3, aicKernel3->GetKernelAttrType(), 1, nullptr);
    delete aicKernel3;
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&task);

    rtStreamDestroy(stream);
    delete kernel;
}

TEST_F(CloudV2TaskTest, stars_mix_sqe_3)
{
    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtSetOpExecuteTimeOut(10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsSqe_t sqe;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    Kernel* aicKernel4 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel4, aicKernel4->GetKernelAttrType(), 1, nullptr);
    delete aicKernel4;
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&task);

    rtStreamDestroy(stream);
    delete kernel;
}

TEST_F(CloudV2TaskTest, stars_mix_sqe_4)
{
    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtSetOpExecuteTimeOut(10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsSqe_t sqe;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    Kernel* aicKernel5 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel5, aicKernel5->GetKernelAttrType(), 1, nullptr);
    delete aicKernel5;
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&task);

    rtStreamDestroy(stream);
    delete kernel;
}

TEST_F(CloudV2TaskTest, stars_mix_sqe_biu)
{
    TaskInfo task = {};
    rtError_t error;
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtInstance->SetBiuperfProfFlag(true);
    error = rtSetOpExecuteTimeOut(10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    InitByStream(&task, stream_);
    Kernel* aicKernel6 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel6, aicKernel6->GetKernelAttrType(), 1, nullptr);
    delete aicKernel6;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver_, &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_OUT_MEMORY));
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&task);
    delete kernel;
}

TEST_F(CloudV2TaskTest, stars_mix_sqe_l2_cache)
{
    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtInstance->SetL2CacheProfFlag(true);
    error = rtSetOpExecuteTimeOut(10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsSqe_t sqe;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new Kernel("test", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICORE, 10);

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    Kernel* aicKernel7 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel7, aicKernel7->GetKernelAttrType(), 1, nullptr);
    delete aicKernel7;
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&task);

    rtStreamDestroy(stream);
    delete kernel;
}

TEST_F(CloudV2TaskTest, stars_eventreset_sqe)
{
    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    Event evt;
    evt.device_ = stream_->Device_();
    uint32_t event_id = 0;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    EventResetTaskInit(&task, &evt, false, event_id);
    evt.EventIdCountAdd((task.u.eventResetTaskInfo).eventid);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    Complete(&task, 0);
    rtStreamDestroy(stream);
}

// Memcpy Async D2D and H2D
TEST_F(CloudV2TaskTest, stars_memcpy_async_sqe_d2d)
{
    void* dst = nullptr;
    void* src = nullptr;
    uint64_t count = 1;
    rtMemcpyKind_t kind = RT_MEMCPY_DEVICE_TO_DEVICE;

    TaskInfo task = {};
    task.u.memcpyAsyncTaskInfo.copyDataType = RT_DATA_TYPE_BFP16;
    (void)ReduceOpcodeHigh(&task);
}

// Memcpy Async Addr D2D
TEST_F(CloudV2TaskTest, stars_memcpy_async_sqe_addr_d2d)
{
    void* dst = nullptr;
    void* src = nullptr;
    uint64_t count = 1;
    rtMemcpyKind_t kind = RT_MEMCPY_ADDR_DEVICE_TO_DEVICE;

    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    MemcpyAsyncTaskInitV1(&task, src, count);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    Complete(&task, 0);
    TaskUnInitProc(&task);

    rtStreamDestroy(stream);
}

// Memcpy Async Addr D2h dsa update
TEST_F(CloudV2TaskTest, stars_memcpy_async_dsa_sqe_d2h)
{
    void* src = nullptr;
    uint64_t cnt = 40U;
    uint32_t dsaStreamId = 2U;
    uint32_t dsaTaskId = 2U;

    TaskInfo task = {};
    rtError_t error;

    rtStarsSqe_t command;
    InitByStream(&task, stream_);
    MemcpyAsyncD2HTaskInit(&task, src, cnt, dsaStreamId, dsaTaskId);
    EXPECT_EQ(task.type, TS_TASK_TYPE_MEMCPY);
    ToConstructSqe(&task, &command, TaskSqeInfo{0ULL, 0ULL});
    RtStarsMemcpyAsyncSqe* sqe = &(command.memcpyAsyncSqe);

    Complete(&task, 0);
    EXPECT_EQ(sqe->header.type, RT_STARS_SQE_TYPE_PCIE_DMA);
    TaskUnInitProc(&task);
}

TEST_F(CloudV2TaskTest, stars_memcpy2d_async_sqe_addr_h2d)
{
    void* dst = nullptr;
    void* src = nullptr;
    uint64_t count = 1;
    rtMemcpyKind_t kind = RT_MEMCPY_HOST_TO_DEVICE;
    uint64_t size = 1000;

    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    MemcpyAsyncTaskInitV2(&task, dst, size, src, size, size, 1, kind, size);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    Complete(&task, 0);
    TaskUnInitProc(&task);
    rtStreamDestroy(stream);
}

TEST_F(CloudV2TaskTest, memcpy2d_async_sqe_d2d)
{
    void* dst = nullptr;
    void* src = nullptr;
    uint64_t count = 1;
    rtMemcpyKind_t kind = RT_MEMCPY_DEVICE_TO_DEVICE;
    uint64_t size = 1000;

    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    MemcpyAsyncTaskInitV2(&task, dst, size, src, size, size, 1, kind, size);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    Complete(&task, 0);
    TaskUnInitProc(&task);
    rtStreamDestroy(stream);
}

TEST_F(CloudV2TaskTest, stars_memcpy2d_async_sqe_addr_d2h)
{
    void* dst = nullptr;
    void* src = nullptr;
    uint64_t count = 1;
    rtMemcpyKind_t kind = RT_MEMCPY_DEVICE_TO_HOST;
    uint64_t size = 1000;

    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    MemcpyAsyncTaskInitV2(&task, dst, size, src, size, size, 1, kind, size);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    Complete(&task, 0);
    TaskUnInitProc(&task);
    rtStreamDestroy(stream);
}

// StreamLabelSwitchByIndexTask task ConstructSqe
TEST_F(CloudV2TaskTest, label_switch_by_index_sqe)
{
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TaskInfo task = {};
    uint64_t ptr = 0;
    uint32_t max = 1;
    uint32_t labelInfoPtr[16] = {};
    rtStarsSqe_t sqe[2];

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    error = StreamLabelSwitchByIndexTaskInit(&task, (void*)&ptr, max, (void*)labelInfoPtr);
    ToConstructSqe(&task, (rtStarsSqe_t*)sqe, TaskSqeInfo{0ULL, 0ULL});
    Complete(&task, 0);
    TaskUnInitProc(&task);
    rtStreamDestroy(stream);
}

TEST_F(CloudV2TaskTest, stars_ipc_notify_record_sqe)
{
    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));
    SingleBitNotifyRecordInfo single_bit_notify_info = {false, false, false, false, false, false, 0, 0, false};
    NotifyRecordTaskInit(&task, 0, 0, 0, &single_bit_notify_info, nullptr, nullptr, false);

    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    Complete(&task, 0);
    TaskUnInitProc(&task);
    rtStreamDestroy(stream);
}

TEST_F(CloudV2TaskTest, cmoAddrTaskInfo_ConstructSqe)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    EXPECT_NE(rtInstance, nullptr);
    Device* device = new RawDevice(0);
    EXPECT_NE(device, nullptr);
    rtError_t error = device->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo cmoAddrTask = {};
    InitByStream(&cmoAddrTask, stream);
    EXPECT_NE(cmoAddrTask.stream, nullptr);
    rtCmoAddrInfo* cmoAddrInfo;
    cmoAddrTask.u.cmoAddrTaskInfo.cmoAddrInfo = RtPtrToPtr<void*>(cmoAddrInfo);
    rtCmoOpCode_t cmoOpCode = RT_CMO_PREFETCH;
    error = CmoAddrTaskInit(&cmoAddrTask, RtPtrToPtr<void*>(cmoAddrInfo), cmoOpCode);
    EXPECT_EQ(error, RT_ERROR_MODEL_NULL);
    rtStarsSqe_t sqe = {};
    ToConstructSqe(&cmoAddrTask, &sqe, TaskSqeInfo{0ULL, 0ULL});

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));
    ToConstructSqe(&cmoAddrTask, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&cmoAddrTask);
    delete stream;
    delete device;
}

TEST_F(CloudV2TaskTest, CmoTask_test_ex)
{
    rtError_t error;
    TaskInfo task = {};
    Device* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitByStream(&task, stream);
    EXPECT_NE(task.stream, nullptr);
    rtCmoTaskInfo_t cmoTask = {};
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    error = CmoTaskInit(&task, &cmoTask, stream, 0);
    EXPECT_EQ(error, RT_ERROR_SEC_HANDLE);
    EXPECT_EQ(task.type, TS_TASK_TYPE_CMO);
    TaskUnInitProc(&task);
    delete stream;
    delete device;
}

TEST_F(CloudV2TaskTest, CmoTask_for_prefetch_test)
{
    rtError_t error;
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    EXPECT_NE(rtInstance, nullptr);
    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream_->SetModel(rt_ut::UnwrapOrNull<Model>(model));
    TaskInfo task = {};
    InitByStream(&task, stream_);
    EXPECT_NE(task.stream, nullptr);
    rtCmoTaskInfo_t cmoTask = {};
    error = CmoTaskInit(&task, &cmoTask, stream_, 0);
    Model* tmpModel = stream_->Model_();
    stream_->SetModel(nullptr);
    error = CmoTaskInit(&task, &cmoTask, stream_, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream_->SetModel(tmpModel);
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    error = CmoTaskInit(&task, &cmoTask, stream_, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
    rtStarsSqe_t sqe = {};
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    TaskUnInitProc(&task);
    stream_->SetModel(nullptr);
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2TaskTest, CmoAddrTask_for_prefetch_test)
{
    rtError_t error;
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    EXPECT_NE(rtInstance, nullptr);
    TaskInfo task = {};
    InitByStream(&task, stream_);
    EXPECT_NE(task.stream, nullptr);
    // 1971 model stream
    rtCmoAddrInfo cmoAddrInfo;
    rtCmoOpCode_t cmoOpCode;
    error = memset_s(&cmoAddrInfo, sizeof(rtCmoAddrInfo), 0U, sizeof(rtCmoAddrInfo));
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream_->SetModel(rt_ut::UnwrapOrNull<Model>(model));
    Model* tmpModel = stream_->Model_();
    stream_->SetModel(nullptr);
    // single stream cmoAddrTask init
    error = CmoAddrTaskInit(&task, RtPtrToPtr<void*>(&cmoAddrInfo), cmoOpCode);
    EXPECT_EQ(error, RT_ERROR_MODEL_NULL);

    // model stream cmoAddrTask init
    stream_->SetModel(tmpModel);
    error = CmoAddrTaskInit(&task, RtPtrToPtr<void*>(&cmoAddrInfo), cmoOpCode);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // ConstructCmoAddrSqe
    rtStarsSqe_t sqe = {};
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    // printErrorInfo
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    PrintErrorInfo(&task, 0);
    TaskUnInitProc(&task);
    stream_->SetModel(nullptr);
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2TaskTest, BuildMultipleTaskSqe)
{
    RawDevice* device = new RawDevice(0);
    UmaArgLoader* loader = new UmaArgLoader(device);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(loader, &UmaArgLoader::LoadCpuKernelArgs).stubs().will(returnValue(0));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    rtError_t errorRet;
    void* args[] = {&errorRet, NULL};
    rtTaskDesc_t taskDesc[2] = {};
    rtMultipleTaskInfo_t multipleTaskInfo = {};
    multipleTaskInfo.taskNum = sizeof(taskDesc) / sizeof(taskDesc[0]);
    multipleTaskInfo.taskDesc = taskDesc;

    taskDesc[0].type = RT_MULTIPLE_TASK_TYPE_AICPU;
    taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.soName = "librts_aicpulaunch.so";
    taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.kernelName = "cpu4_add_multiblock_device";
    taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.opName = "cpu4_add_multiblock_device";
    taskDesc[0].u.aicpuTaskDesc.blockDim = 2;
    taskDesc[0].u.aicpuTaskDesc.argsInfo.args = args;
    taskDesc[0].u.aicpuTaskDesc.argsInfo.argsSize = sizeof(args);

    void* devPtr;
    rtMalloc(&devPtr, 16, RT_MEMORY_HBM, DEFAULT_MODULEID);
    taskDesc[1].type = RT_MULTIPLE_TASK_TYPE_DVPP;
    taskDesc[1].u.dvppTaskDesc.sqe.sqeHeader.type = 14;
    taskDesc[1].u.dvppTaskDesc.aicpuTaskPos = 1 + 3; // for dvpp rr, add 3 write value
    taskDesc[1].u.dvppTaskDesc.sqe.commandCustom[12] = 0;
    taskDesc[1].u.dvppTaskDesc.sqe.commandCustom[13] = 0;

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* task = device->GetTaskFactory()->Alloc(stream, TS_TASK_TYPE_MULTIPLE_TASK, errCode);
    EXPECT_NE(task, nullptr);

    rtStarsSqe_t sqe[2];
    InitByStream(task, stream);
    DavinciMultipleTaskInit(task, &multipleTaskInfo, 0U);

    ToConstructSqe(task, sqe, TaskSqeInfo{0ULL, 0ULL});
    auto taskNum = GetSendSqeNum(task);
    EXPECT_EQ(taskNum, 2);

    DecMultipleTaskCqeNum(task);
    DecMultipleTaskCqeNum(task);
    DecMultipleTaskCqeNum(task);
    auto multipleTaskCqeNum = GetMultipleTaskCqeNum(task);
    for (int i = 0; i <= 0xFF; i++) {
        IncMultipleTaskCqeNum(task);
    }
    DecMultipleTaskCqeNum(task);
    multipleTaskCqeNum = GetMultipleTaskCqeNum(task);
    EXPECT_EQ(multipleTaskCqeNum, 0xfe);
    uint8_t sqeType = 1;
    uint8_t errorType = 2;
    uint32_t errorCode = 3;
    SetMultipleTaskCqeErrorInfo(task, sqeType, errorType, errorCode);
    SetMultipleTaskCqeErrorInfo(task, sqeType, errorType + 1, errorCode + 1);
    volatile uint8_t sqeType_ = 0;
    volatile uint8_t errorType_ = 0;
    volatile uint32_t errorCode_ = 0;
    GetMultipleTaskCqeErrorInfo(task, sqeType_, errorType_, errorCode_);
    EXPECT_EQ(sqeType_, 1);
    EXPECT_EQ(errorType_, 3);
    EXPECT_EQ(errorCode_, 7);

    errorType_ = task->u.davinciMultiTaskInfo.errorType;
    EXPECT_EQ(errorType_, 3);
    SetMultipleTaskCqeErrorInfo(task, 12, errorType + 1, errorCode + 1);
    task->u.davinciMultiTaskInfo.hasUnderstudyTask = false;
    auto hasUnderstudyTask = task->u.davinciMultiTaskInfo.hasUnderstudyTask;
    EXPECT_EQ(hasUnderstudyTask, false);
    task->u.davinciMultiTaskInfo.hasUnderstudyTask = true;
    hasUnderstudyTask = task->u.davinciMultiTaskInfo.hasUnderstudyTask;
    EXPECT_EQ(hasUnderstudyTask, true);

    rtFree(devPtr);
    device->GetTaskFactory()->Recycle(task);
    delete loader;
    delete stream;
    delete device;
}

TEST_F(CloudV2TaskTest, BuildMultipleTaskSqeDvpp_RuntimeNotFree)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(false));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    rtError_t errorRet;
    rtTaskDesc_t taskDesc[1] = {};
    rtMultipleTaskInfo_t multipleTaskInfo = {};
    multipleTaskInfo.taskNum = sizeof(taskDesc) / sizeof(taskDesc[0]);
    multipleTaskInfo.taskDesc = taskDesc;
    void* devPtr;
    rtMalloc(&devPtr, 16, RT_MEMORY_HBM, DEFAULT_MODULEID);
    taskDesc[0].type = RT_MULTIPLE_TASK_TYPE_DVPP;
    taskDesc[0].u.dvppTaskDesc.sqe.sqeHeader.type = 14;
    taskDesc[0].u.dvppTaskDesc.aicpuTaskPos = 1 + 3; // for dvpp rr, add 3 write value
    taskDesc[0].u.dvppTaskDesc.sqe.commandCustom[12] = 0;
    taskDesc[0].u.dvppTaskDesc.sqe.commandCustom[13] = 0;

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* task = device->GetTaskFactory()->Alloc(stream, TS_TASK_TYPE_MULTIPLE_TASK, errCode);
    EXPECT_NE(task, nullptr);
    rtStarsSqe_t sqe;

    InitByStream(task, stream);
    DavinciMultipleTaskInit(task, &multipleTaskInfo, 0x40U);

    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    auto taskNum = GetSendSqeNum(task);
    EXPECT_EQ(taskNum, 1);
    WaitAsyncCopyComplete(task);

    rtFree(devPtr);
    void* cmdList;
    rtMalloc(&cmdList, 20, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    task->u.davinciMultiTaskInfo.cmdListVec->push_back(cmdList);
    device->GetTaskFactory()->Recycle(task);
    rtFree(cmdList);
    delete stream;
    delete device;
}

TEST_F(CloudV2TaskTest, BuildMultipleTaskSqeDvpp_RuntimeFree)
{
    RawDevice* device = new RawDevice(0);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(false));

    device->Init();
    EXPECT_NE(device->engine_, nullptr);

    Stream* stream = new Stream(device, 0);
    stream->Setup();
    rtError_t errorRet;
    rtTaskDesc_t taskDesc[1] = {};
    rtMultipleTaskInfo_t multipleTaskInfo = {};
    multipleTaskInfo.taskNum = sizeof(taskDesc) / sizeof(taskDesc[0]);
    multipleTaskInfo.taskDesc = taskDesc;
    void* devPtr;
    rtMalloc(&devPtr, 16, RT_MEMORY_HBM, DEFAULT_MODULEID);
    taskDesc[0].type = RT_MULTIPLE_TASK_TYPE_DVPP;
    taskDesc[0].u.dvppTaskDesc.sqe.sqeHeader.type = 14;
    taskDesc[0].u.dvppTaskDesc.aicpuTaskPos = 1 + 3; // // for dvpp rr, add 3 write value
    taskDesc[0].u.dvppTaskDesc.sqe.commandCustom[12] = 0;
    taskDesc[0].u.dvppTaskDesc.sqe.commandCustom[13] = 0;

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* task = device->GetTaskFactory()->Alloc(stream, TS_TASK_TYPE_MULTIPLE_TASK, errCode);
    EXPECT_NE(task, nullptr);
    rtStarsSqe_t sqe;

    InitByStream(task, stream);
    DavinciMultipleTaskInit(task, &multipleTaskInfo, 0x0U);

    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    auto taskNum = GetSendSqeNum(task);
    EXPECT_EQ(taskNum, 1);
    WaitAsyncCopyComplete(task);

    rtFree(devPtr);
    void* cmdList;
    rtMalloc(&cmdList, 20, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    task->u.davinciMultiTaskInfo.cmdListVec->push_back(cmdList);
    device->GetTaskFactory()->Recycle(task);
    delete stream;
    delete device;
}

class CloudV2TaskTest1 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        (void)rtSetDevice(0);
        std::cout << "task test start: " << std::endl;
    }

    static void TearDownTestCase()
    {
        std::cout << "task test1 end" << std::endl;
        rtDeviceReset(0);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

class TaskResSenderTest : public testing::Test {
protected:
    static TaskInfo* AllocateTaskInfo(TaskResManage*, Stream* stream, uint32_t slot, uint16_t taskId, tsTaskType_t)
    {
        TaskResSenderTest* const test = active_;
        if (test->allocCount_ < 2U) {
            test->slots_[test->allocCount_] = slot;
            test->taskIds_[test->allocCount_] = taskId;
        }
        test->allocCount_++;
        return (test->allocCount_ == 1U) ? nullptr : &test->persistent_;
    }

    static void UpdateStreamAfterReclaim(TaskFactory*, Stream* stream)
    {
        stream->SetAbortStatus(active_->abortAfterFirstAlloc_);
        stream->SetLastTaskId(active_->lastTaskIdAfterFirstAlloc_);
    }

    static void ClearLimitFlag(StarsEngine*, Stream* stream) { stream->SetLimitFlag(false); }

    void SetUp() override
    {
        device_ = new RawDevice(0);
        ASSERT_EQ(device_->Init(), RT_ERROR_NONE);
        stream_ = new Stream(device_, 0);
        ASSERT_EQ(stream_->Setup(), RT_ERROR_NONE);
        InitByStream(&source_, stream_);
        InitByStream(&persistent_, stream_);
        ASSERT_EQ(MaintenanceTaskInit(&source_, MT_STREAM_RECYCLE_TASK, 0U, false), RT_ERROR_NONE);
        ASSERT_EQ(MaintenanceTaskInit(&persistent_, MT_STREAM_RECYCLE_TASK, 0U, false), RT_ERROR_NONE);
        active_ = this;
    }

    void TearDown() override
    {
        ScopeGuard cleanup([&]() {
            GlobalMockObject::reset();
            active_ = nullptr;
            COND_PROC(stream_ != nullptr, stream_->pendingNum_.Set(0U); delete stream_; stream_ = nullptr;);
            COND_PROC(device_ != nullptr, delete device_; device_ = nullptr;);
        });
        GlobalMockObject::verify();
    }

    void PrepareSender(uint32_t sendSqeNum = 1U)
    {
        stream_->pendingNum_.Set(4U);
        const uint16_t taskId = static_cast<uint16_t>(stream_->GetLastTaskId() + 1U);
        const uint32_t slot = taskId % stream_->taskResMang_->GetTaskPoolNum();
        MOCKER_CPP_VIRTUAL(device_->Engine_(), &Engine::TryRecycleTask)
            .expects(once())
            .will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId)
            .expects(once())
            .with(eq(stream_), eq(slot), eq(taskId), eq(source_.type))
            .will(returnValue(&persistent_));
        MOCKER(GetSendSqeNum).stubs().with(eq(&persistent_)).will(returnValue(sendSqeNum));
        MOCKER(WaitAsyncCopyComplete).stubs().with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));
    }

    void PrepareNormalSender()
    {
        MOCKER_CPP_VIRTUAL(device_->Engine_(), &Engine::TryRecycleTask).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER(GetSendSqeNum).stubs().with(eq(&source_)).will(returnValue(1U));
        MOCKER(WaitAsyncCopyComplete).stubs().with(eq(&source_)).will(returnValue(RT_ERROR_NONE));
    }

    void ExpectStreamUnlocked()
    {
        stream_->StreamLock();
        stream_->StreamUnLock();
    }

    RawDevice* device_ = nullptr;
    Stream* stream_ = nullptr;
    TaskInfo source_ = {};
    TaskInfo persistent_ = {};
    uint32_t allocCount_ = 0U;
    uint16_t taskIds_[2] = {};
    uint32_t slots_[2] = {};
    rtError_t abortAfterFirstAlloc_ = RT_ERROR_NONE;
    uint32_t lastTaskIdAfterFirstAlloc_ = 0U;
    static TaskResSenderTest* active_;
};

TaskResSenderTest* TaskResSenderTest::active_ = nullptr;

TEST_F(TaskResSenderTest, NormalBindProcessesTask)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    TaskResManage* const taskRes = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    stream_->SetBindFlag(true);
    const uint32_t pending = device_->Engine_()->GetPendingNum();
    MOCKER(StarsAllocTaskAndSend).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Engine::ProcessTask).expects(once()).with(eq(&task), eq(device_->Id_())).will(returnValue(true));
    MOCKER(AllocAndSendFlipTask).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsSubmitTask(&task, stream_, nullptr, -1), RT_ERROR_NONE);
    EXPECT_EQ(device_->Engine_()->GetPendingNum(), pending + 1U);
    device_->Engine_()->pendingNum_.Set(pending);
    stream_->SetBindFlag(false);
    stream_->taskResMang_ = taskRes;
}

TEST_F(TaskResSenderTest, NormalPreservesSourceOwner)
{
    Runtime* const runtime = Runtime::Instance();
    const bool profileEnabled = runtime->GetProfileEnableFlag() != 0U;
    const ScopeGuard cleanup([&]() { runtime->SetProfileEnableFlag(profileEnabled); });
    runtime->SetProfileEnableFlag(true);
    PrepareNormalSender();
    TaskResManage* const taskRes = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    stream_->pendingNum_.Set(2U);
    MOCKER_CPP(&StarsEngine::AddTaskToStream)
        .expects(once())
        .with(eq(&source_), eq(1U))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Engine::ProcessObserver).expects(never());
    MOCKER(halSqTaskSend).expects(once()).will(returnValue(DRV_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(source_.profEn, 1U);
    EXPECT_EQ(stream_->GetPendingNum(), 3U);
    ExpectStreamUnlocked();
    stream_->taskResMang_ = taskRes;
}

TEST_F(TaskResSenderTest, NormalFailureOnlyUnlocks)
{
    PrepareNormalSender();
    TaskResManage* const taskRes = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    stream_->pendingNum_.Set(3U);
    MOCKER_CPP(&StarsEngine::AddTaskToStream).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(stream_->GetPendingNum(), 3U);
    ExpectStreamUnlocked();
    stream_->taskResMang_ = taskRes;
}

TEST_F(TaskResSenderTest, NormalChecksContextWhileLimited)
{
    PrepareNormalSender();
    TaskResManage* const taskRes = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    stream_->SetLimitFlag(true);
    MOCKER_CPP(&StarsEngine::SendingWaitProc).expects(once()).will(invoke(ClearLimitFlag));
    MOCKER_CPP(&Stream::CheckContextTaskSend).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER(halSqTaskSend).expects(once()).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_NONE);
    ExpectStreamUnlocked();
    stream_->taskResMang_ = taskRes;
}

TEST_F(TaskResSenderTest, InitialAbortOnlyUnlocks)
{
    stream_->pendingNum_.Set(4U);
    stream_->SetAbortStatus(RT_ERROR_STREAM_ABORT);
    MOCKER_CPP_VIRTUAL(device_->Engine_(), &Engine::TryRecycleTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).expects(never());
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_STREAM_ABORT);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
    stream_->SetAbortStatus(RT_ERROR_NONE);
}

TEST_F(TaskResSenderTest, BindTaskResourceFullOnlyUnlocks)
{
    TaskResManage* const taskRes = stream_->taskResMang_;
    ASSERT_NE(taskRes, nullptr);
    ASSERT_GT(taskRes->GetTaskPoolNum(), 1U);
    ASSERT_TRUE(taskRes->IsEmpty());
    const ScopeGuard restoreTaskRes([&]() { taskRes->ResetTaskRes(); });
    const uint32_t capacity = static_cast<uint32_t>(taskRes->GetTaskPoolNum()) - 1U;
    uint32_t taskResId = RTS_INVALID_RES_ID;
    for (uint32_t i = 0U; i < capacity; ++i) {
        ASSERT_TRUE(taskRes->AllocTaskResId(taskResId));
    }
    ASSERT_EQ(taskRes->GetPendingNum(), capacity);
    stream_->SetBindFlag(true);
    stream_->pendingNum_.Set(4U);
    MOCKER_CPP_VIRTUAL(device_->Engine_(), &Engine::TryRecycleTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_STREAM_FULL);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    EXPECT_EQ(taskRes->GetPendingNum(), capacity);
    ExpectStreamUnlocked();
    stream_->SetBindFlag(false);
}

TEST_F(TaskResSenderTest, LoadArgsFailureUnlocksAndRecyclesPersistentOwner)
{
    stream_->pendingNum_.Set(4U);
    const uint16_t taskId = static_cast<uint16_t>(stream_->GetLastTaskId() + 1U);
    const uint32_t slot = taskId % stream_->taskResMang_->GetTaskPoolNum();
    MOCKER_CPP_VIRTUAL(device_->Engine_(), &Engine::TryRecycleTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId)
        .expects(once())
        .with(eq(stream_), eq(slot), eq(taskId), eq(source_.type))
        .will(returnValue(&persistent_));
    MOCKER(LoadArgsInfo)
        .expects(once())
        .with(eq(&source_), eq(stream_), eq(static_cast<uint16_t>(slot)))
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER(GetSendSqeNum).expects(never());
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, SoftwareCopyFailureCleansPersistentOwner)
{
    PrepareSender();
    const ScopeGuard restoreHardwareSqMode([&]() { stream_->isSoftwareSqEnable_ = false; });
    stream_->SetSoftWareSqEnable();
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(memcpy_s).expects(once()).will(returnValue(EINVAL));
    MOCKER(halSqTaskSend).expects(never());
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_TASK_BASE);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, AddFailureCleansPersistentOwner)
{
    PrepareSender();
    MOCKER_CPP(&StarsEngine::AddTaskToStream).expects(once()).will(returnValue(RT_ERROR_LOST_HEARTBEAT));
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_LOST_HEARTBEAT);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, WaitFailureCleansPersistentOwner)
{
    PrepareSender();
    MOCKER_CPP(&StarsEngine::AddTaskToStream).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER(WaitAsyncCopyComplete).reset();
    MOCKER(WaitAsyncCopyComplete).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, DeviceDownUsesCommonErrorAndPreservesOwner)
{
    PrepareSender();
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(halSqTaskSend).expects(once()).will(returnValue(DRV_ERROR_IOCRL_FAIL));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::PrintStmDfxAndCheckDevice).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_DRV_ERR);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
    GlobalMockObject::verify();
    GlobalMockObject::reset();

    TaskResManage* const taskRes = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    PrepareNormalSender();
    stream_->pendingNum_.Set(4U);
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(halSqTaskSend).expects(once()).will(returnValue(DRV_ERROR_IOCRL_FAIL));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::PrintStmDfxAndCheckDevice).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_DRV_ERR);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
    stream_->taskResMang_ = taskRes;
}

TEST_F(TaskResSenderTest, BindFullRollsBackPendingOnce)
{
    stream_->SetBindFlag(true);
    for (uint32_t pos = 1U; pos < stream_->GetSqDepth(); ++pos) {
        ASSERT_EQ(stream_->StarsAddTaskToStream(&persistent_, 1U), RT_ERROR_NONE);
    }
    PrepareSender();
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_STREAM_FULL);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, SqeOverflowHasNoPublishSideEffects)
{
    PrepareSender(SQE_NUM_PER_STARS_TASK_MAX + 1U);
    uint32_t flipTaskId = 0x12345678U;
    MOCKER_CPP(&StarsEngine::AddTaskToStream).expects(never());
    MOCKER(halSqTaskSend).expects(never());
    MOCKER_CPP(&Engine::ReportProfData).expects(never());
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, &flipTaskId), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(flipTaskId, 0x12345678U);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, HalRetrySucceedsAndKeepsPending)
{
    Runtime* const runtime = Runtime::Instance();
    const bool profileEnabled = runtime->GetProfileEnableFlag() != 0U;
    const ScopeGuard cleanup([&]() { runtime->SetProfileEnableFlag(profileEnabled); });
    runtime->SetProfileEnableFlag(true);
    PrepareSender();
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Engine::ProcessObserver).expects(never());
    MOCKER(halSqTaskSend).expects(exactly(2)).will(returnValue(DRV_ERROR_IOCRL_FAIL)).then(returnValue(DRV_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::PrintStmDfxAndCheckDevice).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(persistent_.profEn, 1U);
    EXPECT_EQ(stream_->GetPendingNum(), 5U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, ReclaimAbortStopsSecondAllocation)
{
    stream_->pendingNum_.Set(4U);
    abortAfterFirstAlloc_ = RT_ERROR_INVALID_VALUE;
    MOCKER_CPP_VIRTUAL(device_->Engine_(), &Engine::TryRecycleTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).stubs().will(invoke(AllocateTaskInfo));
    MOCKER_CPP(&TaskFactory::TryTaskReclaim).expects(once()).will(invoke(UpdateStreamAfterReclaim));
    MOCKER_CPP(&Stream::CheckContextTaskSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::Recycle).expects(never());

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(allocCount_, 1U);
    EXPECT_EQ(stream_->GetPendingNum(), 4U);
    ExpectStreamUnlocked();
}

TEST_F(TaskResSenderTest, ReclaimRecomputesTaskIdAndSlot)
{
    stream_->pendingNum_.Set(4U);
    stream_->SetLastTaskId(7U);
    lastTaskIdAfterFirstAlloc_ = 20U;
    MOCKER_CPP_VIRTUAL(device_->Engine_(), &Engine::TryRecycleTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).stubs().will(invoke(AllocateTaskInfo));
    MOCKER_CPP(&TaskFactory::TryTaskReclaim).expects(once()).will(invoke(UpdateStreamAfterReclaim));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER(GetSendSqeNum).stubs().with(eq(&persistent_)).will(returnValue(1U));
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&persistent_)).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StarsAllocTaskAndSend(&source_, stream_, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(allocCount_, 2U);
    EXPECT_EQ(taskIds_[0], 8U);
    EXPECT_EQ(taskIds_[1], 21U);
    EXPECT_EQ(slots_[1], 21U % stream_->taskResMang_->GetTaskPoolNum());
}

TEST_F(CloudV2TaskTest1, load_args_is_pcie_bar)
{
    rtError_t error;
    uint32_t taskId = 0U;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).stubs().will(returnValue((TaskInfo*)&kernTask1));
    rtArgsEx_t argsInfo = {};
    kernTask.u.aicTaskInfo.argsInfo = &argsInfo;

    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_NE(error, RT_ERROR_NONE);

    kernTask.type = TS_TASK_TYPE_KERNEL_AICPU;
    kernTask.u.aicpuTaskInfo.argsInfo = nullptr;
    rtAicpuArgsEx_t aicpuArgsInfo = {};
    kernTask.u.aicpuTaskInfo.aicpuArgsInfo = &aicpuArgsInfo;
    kernTask.u.aicpuTaskInfo.kernel = nullptr;
    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_NE(error, RT_ERROR_NONE);

    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, AllocTaskAndSendStars_test1)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    uint32_t taskId = 0U;
    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    kernTask.type = TS_TASK_TYPE_KERNEL_AICORE;
    kernTask1.type = TS_TASK_TYPE_KERNEL_AICORE;
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).stubs().will(returnValue((TaskInfo*)&kernTask1));

    rtArgsEx_t argsInfo = {};
    kernTask.u.aicTaskInfo.argsInfo = &argsInfo;

    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_NE(error, RT_ERROR_NONE);

    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, AllocTaskAndSendStars_test2)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    uint32_t taskId = 0U;
    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    (void)MaintenanceTaskInit(&kernTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).stubs().will(returnValue((TaskInfo*)&kernTask1));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_STREAM_FULL));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_, &Device::GetDevRunningState)
        .stubs()
        .will(returnValue((uint32_t)DEV_RUNNING_NORMAL))
        .then(returnValue((uint32_t)DEV_RUNNING_DOWN));

    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_NE(error, RT_ERROR_NONE);

    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, AllocTaskAndSendStars_test3)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    uint32_t taskId = 0U;
    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    (void)MaintenanceTaskInit(&kernTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).stubs().will(returnValue((TaskInfo*)&kernTask1));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_STREAM_FULL));

    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_NE(error, RT_ERROR_NONE);

    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, AllocTaskAndSendStars_test4)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    uint32_t taskId = 0U;
    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    (void)MaintenanceTaskInit(&kernTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId).stubs().will(returnValue((TaskInfo*)&kernTask1));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(WaitAsyncCopyComplete).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_NE(error, RT_ERROR_NONE);
    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, AllocTaskAndSendStars_test5)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    uint32_t taskId = 0U;
    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    (void)MaintenanceTaskInit(&kernTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId)
        .stubs()
        .will(returnValue((TaskInfo*)NULL))
        .then(returnValue((TaskInfo*)&kernTask1));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(WaitAsyncCopyComplete).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    MOCKER_CPP_VIRTUAL(dev_, &Device::GetDevRunningState).stubs().will(returnValue((uint32_t)DEV_RUNNING_NORMAL));

    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_NE(error, RT_ERROR_NONE);
    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, AllocTaskAndSendStars_test6)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    uint32_t taskId = 0U;
    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    (void)MaintenanceTaskInit(&kernTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId)
        .stubs()
        .will(returnValue((TaskInfo*)NULL))
        .then(returnValue((TaskInfo*)&kernTask1));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(WaitAsyncCopyComplete).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    stream_->isHasPcieBar_ = true;
    MOCKER_CPP_VIRTUAL(dev_, &Device::GetDevRunningState).stubs().will(returnValue((uint32_t)DEV_RUNNING_NORMAL));

    stream_->abortStatus_ = RT_ERROR_STREAM_ABORT;
    error = StarsAllocTaskAndSend(&kernTask, stream_, &taskId);
    EXPECT_EQ(error, RT_ERROR_STREAM_ABORT);
    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, SubmitTaskStars_test2)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    uint32_t taskId = 0U;
    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    (void)MaintenanceTaskInit(&kernTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER(StarsAllocTaskAndSend).stubs().will(returnValue(RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL));
    MOCKER(AllocAndSendFlipTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(10U)));
    MOCKER_CPP(&Engine::ProcessTask).stubs().will(returnValue(false));

    kernTask.isNeedStreamSync = true;
    stream_->SetBindFlag(true);

    error = StarsSubmitTask(&kernTask, stream_, &taskId, 0U);
    EXPECT_EQ(error, RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL);
    TaskUnInitProc(&kernTask);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, SubmitTaskDc_test)
{
    rtError_t error;
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    TaskInfo kernTask1 = {};
    uint32_t taskId = 0U;

    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);
    InitByStream(&kernTask1, stream_);
    (void)MaintenanceTaskInit(&kernTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    MOCKER(memcpy_s).stubs().will(returnValue(EOK));
    MOCKER(TaskCommonInfoInit).stubs();
    MOCKER(SetTaskTag).stubs();
    MOCKER(GetSendSqeNum).stubs().will(returnValue(static_cast<uint32_t>(1U)));
    stream_->SetLimitFlag(0U);
    MOCKER_CPP(&TaskResManage::AllocTaskInfoByTaskResId)
        .stubs()
        .will(returnValue(static_cast<TaskInfo*>(nullptr)))
        .then(returnValue(static_cast<TaskInfo*>(&kernTask1)));
    MOCKER_CPP(&StarsEngine::AddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(WaitAsyncCopyComplete).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    stream_->isHasPcieBar_ = true;
    MOCKER_CPP_VIRTUAL(dev_, &Device::GetDevRunningState)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(DEV_RUNNING_NORMAL)));
    MOCKER(AllocTaskAndSendDc).stubs().will(returnValue(RT_ERROR_NONE));
    kernTask.id = 255U;
    kernTask.isNeedStreamSync = false;
    error = SubmitTaskDc(&kernTask, stream_, &taskId, 100);
    EXPECT_EQ(error, RT_ERROR_NONE);
    TaskUnInitProc(&kernTask);
    TaskUnInitProc(&kernTask1);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, constructSqeBarrierTask)
{
    NpuDriver drv;
    Device* dev_ = new RawDevice(0);
    dev_->Init();
    Stream* stream_ = new Stream(dev_, 0);
    stream_->Setup();
    ((RawDevice*)dev_)->driver_ = &drv;
    TaskInfo kernTask = {};
    uint32_t taskId = 0U;

    stream_->device_ = dev_;
    InitByStream(&kernTask, stream_);

    kernTask.u.barrierTask.barrierMsg.cmoIdNum = 1;
    rtStarsSqe_t command;
    ConstructSqeForBarrierTask(&kernTask, &command, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_NE(&kernTask, nullptr);
    delete stream_;
    delete dev_;
}

TEST_F(CloudV2TaskTest1, TryToGetCallbackSqCqId)
{
    GlobalMockObject::verify();

    CbSubscribe* cbSubscribe = new (std::nothrow) CbSubscribe(static_cast<uint32_t>(RT_THREAD_GROUP_ID_MAX));
    ASSERT_NE(cbSubscribe, nullptr);

    NpuDriver drv;
    RawDevice* dev = new RawDevice(1);
    dev->Init();
    dev->driver_ = &drv;
    Stream* stm = new (std::nothrow) Stream(dev, RT_STREAM_PRIORITY_DEFAULT, RT_STREAM_FAST_SYNC, nullptr);
    ASSERT_NE(stm, nullptr);

    const uint64_t threadId = 0x1234;
    const uint32_t devId = stm->Device_()->Id_();
    const uint32_t tsId = stm->Device_()->DevGetTsId();
    const int32_t streamId = stm->Id_();
    const uint32_t key = RT_CB_SUBSCRIBE_MK_INFO_KEY(tsId, devId);

    cbSubscribeInfo info;
    info.threadId = threadId;
    info.stream = stm;
    info.sqId = 10U;
    info.cqId = 20U;
    info.groupId = 1;
    info.u.event = nullptr;

    cbSubscribe->subscribeMapByThreadId_[threadId][key][streamId] = info;

    uint32_t outSq = 0;
    uint32_t outCq = 0;
    bool ok = cbSubscribe->TryToGetCallbackSqCqId(threadId, stm, &outSq, &outCq);
    EXPECT_EQ(ok, true);
    EXPECT_EQ(outSq, 10U);
    EXPECT_EQ(outCq, 20U);

    // missing threadId
    ok = cbSubscribe->TryToGetCallbackSqCqId(threadId + 1, stm, &outSq, &outCq);
    EXPECT_EQ(ok, false);

    // missing entry for this thread
    cbSubscribe->subscribeMapByThreadId_.clear();
    ok = cbSubscribe->TryToGetCallbackSqCqId(threadId, stm, &outSq, &outCq);
    EXPECT_EQ(ok, false);

    // missing devId/tsId key
    cbSubscribe->subscribeMapByThreadId_[threadId][key][streamId] = info;
    RawDevice* dev2 = new RawDevice(2);
    dev2->Init();
    dev2->driver_ = &drv;
    Stream* stm2 = new (std::nothrow) Stream(dev2, RT_STREAM_PRIORITY_DEFAULT, RT_STREAM_FAST_SYNC, nullptr);
    ASSERT_NE(stm2, nullptr);
    ok = cbSubscribe->TryToGetCallbackSqCqId(threadId, stm2, &outSq, &outCq);
    EXPECT_EQ(ok, false);

    // valid key but empty inner map
    const uint32_t devId2 = stm2->Device_()->Id_();
    const uint32_t tsId2 = stm2->Device_()->DevGetTsId();
    const uint32_t key2 = RT_CB_SUBSCRIBE_MK_INFO_KEY(tsId2, devId2);
    // Explicitly create empty map for key2
    (void)cbSubscribe->subscribeMapByThreadId_[threadId][key2];
    ok = cbSubscribe->TryToGetCallbackSqCqId(threadId, stm2, &outSq, &outCq);
    EXPECT_EQ(ok, false);

    delete stm2;
    delete dev2;

    delete cbSubscribe;
    delete stm;
    delete dev;
}

TEST_F(CloudV2TaskTest1, AicpuKernelArgsRelease)
{
    TaskInfo task = {};
    RawDevice* dev = new RawDevice(1);
    dev->Init();
    Stream* stm = new (std::nothrow) Stream(dev, RT_STREAM_PRIORITY_DEFAULT, RT_STREAM_DEFAULT, nullptr);
    task.stream = stm;
    AicpuTaskInit(&task, 1U, 0U);

    AicpuTaskInfo* aicpuTaskInfo = &(task.u.aicpuTaskInfo);
    aicpuTaskInfo->kernel = nullptr;
    aicpuTaskInfo->comm.argHandle = RtPtrToPtr<void*>(0x1U);
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    DavinciTaskUnInit(&task);
    stm->SetArgHandle(RtPtrToPtr<void*>(0x0U));

    delete stm;
    delete dev;
}

TEST_F(CloudV2TaskTest1, AicpuKernelArgsRelease2)
{
    TaskInfo task = {};
    RawDevice* dev = new RawDevice(1);
    dev->Init();
    Stream* stm = new (std::nothrow) Stream(dev, RT_STREAM_PRIORITY_DEFAULT, RT_STREAM_DEFAULT, nullptr);
    task.stream = stm;
    AicpuTaskInit(&task, 1U, 0U);

    AicpuTaskInfo* aicpuTaskInfo = &(task.u.aicpuTaskInfo);
    aicpuTaskInfo->kernel = nullptr;
    aicpuTaskInfo->comm.argHandle = reinterpret_cast<void*>(0x1U);

    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(dev->ArgLoader_(), &ArgLoader::Release).stubs().will(returnValue(RT_ERROR_NONE));
    DavinciTaskUnInit(&task);

    delete stm;
    delete dev;
}

TEST_F(CloudV2TaskTest, RefreshTaskFuncPointer_valid_chip_type)
{
    rtChipType_t chipType = CHIP_CLOUD;
    RefreshTaskFuncPointer(chipType);
    RefreshTaskFuncPointer(chipType);
}

TEST_F(CloudV2TaskTest, RefreshTaskFuncPointer_invalid_chip_type)
{
    rtChipType_t invalidChipType = static_cast<rtChipType_t>(100);
    RefreshTaskFuncPointer(invalidChipType);
}

TEST_F(CloudV2TaskTest, RefreshTaskFuncPointer_chip_type_boundary)
{
    RefreshTaskFuncPointer(CHIP_BEGIN);
    RefreshTaskFuncPointer(static_cast<rtChipType_t>(CHIP_END - 1));
}

TEST_F(CloudV2TaskTest, RefreshTaskFuncPointer_concurrent_access)
{
    const int threadCount = 10;
    std::vector<std::thread> threads;

    for (int i = 0; i < threadCount; i++) {
        threads.emplace_back([i]() {
            rtChipType_t chipType = (i % 2 == 0) ? CHIP_CLOUD : CHIP_DC;
            RefreshTaskFuncPointer(chipType);
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }
}

TEST_F(CloudV2TaskTest, RefreshTaskFuncPointer_concurrent_mixed_access)
{
    const int threadCount = 20;
    std::vector<std::thread> threads;
    std::atomic<int> callCount(0);

    for (int i = 0; i < threadCount; i++) {
        threads.emplace_back([i, &callCount]() {
            for (int j = 0; j < 100; j++) {
                rtChipType_t chipType = static_cast<rtChipType_t>(i % 5);
                RefreshTaskFuncPointer(chipType);
                callCount++;
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(callCount.load(), threadCount * 100);
}

TEST_F(CloudV2TaskTest, RefreshTaskFuncPointer_switch_chip_type)
{
    RefreshTaskFuncPointer(CHIP_CLOUD);
    RefreshTaskFuncPointer(CHIP_DC);
    RefreshTaskFuncPointer(CHIP_ADC);
    RefreshTaskFuncPointer(CHIP_CLOUD);
}

TEST_F(CloudV2TaskTest, RefreshTaskFuncPointer_mutex_thread_safety)
{
    const int threadCount = 50;
    std::vector<std::thread> threads;
    std::atomic<int> successCount(0);

    for (int i = 0; i < threadCount; i++) {
        threads.emplace_back([i, &successCount]() {
            rtChipType_t chipType = static_cast<rtChipType_t>(CHIP_BEGIN + (i % (CHIP_END - CHIP_BEGIN)));
            RefreshTaskFuncPointer(chipType);
            successCount++;
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(successCount.load(), threadCount);
}

TEST_F(CloudV2TaskTest, rtCacheLastTaskExtendInfo_debug_json_success)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Model* const mdl = rt_ut::UnwrapOrNull<Model>(model);
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);

    stm->SetModel(mdl);

    TaskInfo task = {};
    InitByStream(&task, stm);
    task.id = 7U;
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    task.u.aicpuTaskInfo.kernel = nullptr;
    task.typeName = "AICPU";

    const char extendInfo[] = "{\"taskType\":\"communication\"}";
    SET_THREAD_TASKID_AND_STREAMID(stm->Id_(), task.id);

    error = rtCacheLastTaskExtendInfo(extendInfo, sizeof(extendInfo) - 1U);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&task));
    stm->SetBindFlag(true);
    (void)stm->StarsAddTaskToStream(&task, 1U);

    std::vector<TraceEvent> records;
    (void)stm->CollectTraceEventsForModelStm(records, 0U, 0.0, 0U);
    ASSERT_EQ(records.size(), 1U);
    const std::string content = Stream::TraceEventToJson(records[0]);

    const std::string expectedExtendInfo = "\"ExtendInfo\":\"{\\\"taskType\\\":\\\"communication\\\"}\"";
    EXPECT_NE(content.find(expectedExtendInfo), std::string::npos);

    TraceEvent record = {};
    stm->FillTaskExtendInfo(&task, record);
    EXPECT_EQ(record.args.extendInfo, std::string(extendInfo, sizeof(extendInfo) - 1U));

    mdl->ClearTaskExtendInfo(stm->Id_(), task.id);
    record.args.extendInfo.clear();
    stm->FillTaskExtendInfo(&task, record);
    EXPECT_TRUE(record.args.extendInfo.empty());

    stm->SetBindFlag(false);
    stm->SetModel(nullptr);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2TaskTest, rtCacheLastTaskExtendInfo_api_impl_abnormal)
{
    rtError_t error;
    ApiImpl impl;
    rtStream_t stream = nullptr;
    rtModel_t model = nullptr;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Context* const curCtx = Runtime::Instance()->CurrentContext();

    SET_THREAD_TASKID_AND_STREAMID(stm->Id_(), 1U);
    const char extendInfo[] = "extend";

    MOCKER_CPP(&StreamSqCqManage::GetStreamById).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(impl.CacheLastTaskExtendInfo(extendInfo, sizeof(extendInfo) - 1U), RT_ERROR_INVALID_VALUE);

    GlobalMockObject::verify();

    stm->SetContext(nullptr);
    EXPECT_EQ(impl.CacheLastTaskExtendInfo(extendInfo, sizeof(extendInfo) - 1U), RT_ERROR_STREAM_CONTEXT);
    stm->SetContext(curCtx);

    EXPECT_EQ(impl.CacheLastTaskExtendInfo(extendInfo, sizeof(extendInfo) - 1U), RT_ERROR_MODEL_NULL);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Model* const mdl = rt_ut::UnwrapOrNull<Model>(model);
    stm->SetModel(mdl);
    EXPECT_EQ(impl.CacheLastTaskExtendInfo(extendInfo, sizeof(extendInfo) - 1U), RT_ERROR_NONE);

    stm->SetModel(nullptr);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(CloudV2TaskTest, RegTaskFunc_valid_params)
{
    rtChipType_t chipType = CHIP_CLOUD;
    tsTaskType_t taskType = TS_TASK_TYPE_KERNEL_AICPU;
    TaskFuncSingle funcs = {
        .toCommandFunc = nullptr,
        .toSqeFunc = nullptr,
        .doCompleteSuccFunc = nullptr,
        .taskUnInitFunc = nullptr,
        .waitAsyncCpCompleteFunc = nullptr,
        .printErrorInfoFunc = nullptr,
        .setResultFunc = nullptr,
        .setStarsResultFunc = nullptr,
    };

    EXPECT_NO_THROW(RegTaskFunc(chipType, taskType, funcs));
}

TEST_F(CloudV2TaskTest, RegTaskFunc_invalid_chip_type)
{
    rtChipType_t invalidChipType = static_cast<rtChipType_t>(100);
    tsTaskType_t taskType = TS_TASK_TYPE_KERNEL_AICPU;
    TaskFuncSingle funcs = {};

    EXPECT_NO_THROW(RegTaskFunc(invalidChipType, taskType, funcs));
}

TEST_F(CloudV2TaskTest, RegTaskFunc_invalid_task_type)
{
    rtChipType_t chipType = CHIP_CLOUD;
    tsTaskType_t invalidTaskType = TS_TASK_TYPE_RESERVED;
    TaskFuncSingle funcs = {};

    EXPECT_NO_THROW(RegTaskFunc(chipType, invalidTaskType, funcs));
}

TEST_F(CloudV2TaskTest, RegTaskFunc_chip_type_boundary)
{
    TaskFuncSingle funcs = {};

    EXPECT_NO_THROW(RegTaskFunc(CHIP_BEGIN, TS_TASK_TYPE_KERNEL_AICPU, funcs));
    EXPECT_NO_THROW(RegTaskFunc(static_cast<rtChipType_t>(CHIP_END - 1), TS_TASK_TYPE_KERNEL_AICPU, funcs));
}

TEST_F(CloudV2TaskTest, RegTaskFunc_different_chip_types)
{
    TaskFuncSingle funcs = {};

    EXPECT_NO_THROW(RegTaskFunc(CHIP_CLOUD, TS_TASK_TYPE_KERNEL_AICPU, funcs));
    EXPECT_NO_THROW(RegTaskFunc(CHIP_DC, TS_TASK_TYPE_KERNEL_AICPU, funcs));
    EXPECT_NO_THROW(RegTaskFunc(CHIP_ADC, TS_TASK_TYPE_KERNEL_AICPU, funcs));
}

TEST_F(CloudV2TaskTest, RegTaskFunc_concurrent_registration)
{
    const int threadCount = 10;
    std::vector<std::thread> threads;
    std::atomic<int> completedCount(0);

    for (int i = 0; i < threadCount; i++) {
        threads.emplace_back([i, &completedCount]() {
            rtChipType_t chipType = static_cast<rtChipType_t>(i % 3);
            tsTaskType_t taskType = TS_TASK_TYPE_KERNEL_AICPU;
            TaskFuncSingle funcs = {};

            RegTaskFunc(chipType, taskType, funcs);
            completedCount++;
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(completedCount.load(), threadCount);
}

TEST_F(CloudV2TaskTest, GetV100Chips_valid)
{
    const auto& chips = GetV100Chips();
    EXPECT_FALSE(chips.empty());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_MINI) != chips.end());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_CLOUD) != chips.end());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_ADC) != chips.end());
}

TEST_F(CloudV2TaskTest, GetDavidChips_valid)
{
    const auto& chips = GetDavidChips();
    EXPECT_FALSE(chips.empty());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_DAVID) != chips.end());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_CLOUD_V5) != chips.end());
}

TEST_F(CloudV2TaskTest, GetV200Chips_valid)
{
    const auto& chips = GetV200Chips();
    EXPECT_FALSE(chips.empty());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_DAVID) != chips.end());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_CLOUD_V5) != chips.end());
}

TEST_F(CloudV2TaskTest, GetV201Chips_valid)
{
    const auto& chips = GetV201Chips();
    EXPECT_FALSE(chips.empty());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_MC62CM12A) != chips.end());
    EXPECT_TRUE(std::find(chips.begin(), chips.end(), CHIP_MC32DM11A) != chips.end());
}

TEST_F(CloudV2TaskTest, SqExecTimesAddrTaskConstructsAllocateAndFreeSqe)
{
    for (const bool freeFlag : {false, true}) {
        const uint64_t address = freeFlag ? 0ULL : 0x123456789ABCULL;
        TaskInfo task = {};
        InitByStream(&task, stream_);
        task.id = 19U;
        ASSERT_EQ(SqExecTimesAddrTaskInit(&task, address, freeFlag), RT_ERROR_NONE);
        EXPECT_EQ(task.type, TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR);
        EXPECT_EQ(task.u.sqExecTimesAddrTask.execTimesAddr, address);
        EXPECT_EQ(task.u.sqExecTimesAddrTask.freeFlag, freeFlag);

        rtStarsSqe_t sqe = {};
        ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(sqe.phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(sqe.phSqe.pre_p, RT_STARS_SQE_INT_DIR_TO_TSCPU);
        EXPECT_EQ(sqe.phSqe.task_type, TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR);
        EXPECT_EQ(sqe.phSqe.rt_streamID, stream_->Id_());
        EXPECT_EQ(sqe.phSqe.task_id, task.id);
        EXPECT_EQ(sqe.phSqe.u.sqExecTimesAddrInfo.addr, address);
        EXPECT_EQ(sqe.phSqe.u.sqExecTimesAddrInfo.freeFlag, freeFlag);
    }
}

TEST_F(CloudV2TaskTest, SqExecTimesAddrRejectsNullDeviceAndMissingSvm)
{
    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(nullptr), RT_ERROR_DEVICE_NULL);
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(nullptr), RT_ERROR_DEVICE_NULL);
    Device* const dev = stream_->Device_();
    MOCKER_CPP_VIRTUAL(dev, &Device::GetSqExecTimesSvmBaseAddr_).stubs().will(returnValue(static_cast<void*>(nullptr)));
    MOCKER_CPP(&Stream::AllocTask).expects(never());
    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(dev), RT_ERROR_DRV_MEMORY);
    GlobalMockObject::verify();
}

TEST_F(CloudV2TaskTest, SqExecTimesAddrRejectsMissingControlStream)
{
    Device* const dev = stream_->Device_();
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlStream).stubs().will(returnValue(static_cast<Stream*>(nullptr)));
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_STREAM_NULL);
    GlobalMockObject::verify();
}

TEST_F(CloudV2TaskTest, SqExecTimesAddrAllocateUsesStreamTaskEntry)
{
    Device* const dev = stream_->Device_();
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint16_t svm = 0U;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetSqExecTimesSvmBaseAddr_).stubs().will(returnValue(static_cast<void*>(&svm)));
    uint64_t translatedAddress = 0xABCDEULL;
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), eq(RtPtrToValue(&svm)), outBoundP(&translatedAddress))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlStream).stubs().will(returnValue(stream_));
    MOCKER_CPP(&Stream::AllocTask)
        .expects(once())
        .with(mockcpp::any(), eq(TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR))
        .will(returnValue(&task));
    MOCKER_CPP_VIRTUAL(dev, &Device::SubmitTask).expects(once()).with(eq(&task)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(dev), RT_ERROR_NONE);
    EXPECT_EQ(task.u.sqExecTimesAddrTask.execTimesAddr, 0xABCDEULL);
    EXPECT_EQ(task.u.sqExecTimesAddrTask.freeFlag, false);
    GlobalMockObject::verify();
}

TEST_F(CloudV2TaskTest, SqExecTimesAddrFreeUsesStreamTaskEntry)
{
    Device* const dev = stream_->Device_();
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlStream).stubs().will(returnValue(stream_));
    MOCKER_CPP(&Stream::AllocTask)
        .expects(once())
        .with(mockcpp::any(), eq(TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR))
        .will(returnValue(&task));
    MOCKER_CPP_VIRTUAL(dev, &Device::SubmitTask).expects(once()).with(eq(&task)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_NONE);
    EXPECT_EQ(task.u.sqExecTimesAddrTask.execTimesAddr, 0ULL);
    EXPECT_EQ(task.u.sqExecTimesAddrTask.freeFlag, true);
    GlobalMockObject::verify();
}

TEST_F(CloudV2TaskTest, SqExecTimesAddrTranslationFailureDoesNotAllocateTask)
{
    Device* const dev = stream_->Device_();
    uint16_t svm = 0U;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetSqExecTimesSvmBaseAddr_).stubs().will(returnValue(static_cast<void*>(&svm)));
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP(&Stream::AllocTask).expects(never());
    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(dev), RT_ERROR_DRV_MEMORY);
    GlobalMockObject::verify();
}

// Fail allocation, initialization, submission and synchronization independently.
class SqExecTimesAddrFailure910B : public CloudV2TaskTest, public testing::WithParamInterface<int> {};

TEST_P(SqExecTimesAddrFailure910B, PropagatesFailureAndRecyclesOnlyOwnedTask)
{
    const int stage = GetParam();
    Device* const dev = stream_->Device_();
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlStream).stubs().will(returnValue(stream_));
    if (stage == 0) {
        MOCKER_CPP(&Stream::AllocTask)
            .expects(once())
            .with(mockcpp::any(), mockcpp::any(), outBound(RT_ERROR_STREAM_FULL))
            .will(returnValue(static_cast<TaskInfo*>(nullptr)));
        MOCKER_CPP_VIRTUAL(dev, &Device::SubmitTask).expects(never());
        MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(never());
        EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_STREAM_FULL);
        GlobalMockObject::verify();
        return;
    }
    MOCKER_CPP(&Stream::AllocTask).expects(once()).will(returnValue(&task));
    MOCKER_CPP(&TaskFactory::Recycle).expects(once()).with(eq(&task)).will(returnValue(RT_ERROR_NONE));
    if (stage == 1) {
        MOCKER(SqExecTimesAddrTaskInit).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
        MOCKER_CPP_VIRTUAL(dev, &Device::SubmitTask).expects(never());
    } else {
        MOCKER_CPP_VIRTUAL(dev, &Device::SubmitTask)
            .expects(once())
            .will(returnValue(stage == 2 ? RT_ERROR_DRV_ERR : RT_ERROR_NONE));
    }
    if (stage == 3) {
        MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    } else {
        MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(never());
    }
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_DRV_ERR);
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(SqExecTimesAddr, SqExecTimesAddrFailure910B, testing::Values(0, 1, 2, 3));

TEST_F(CloudV2TaskTest, ModelMaintainceKeepsStreamCounterOffsetWithDecoupling)
{
    Device* const dev = stream_->Device_();
    uint16_t counter = 0U;
    uint64_t translatedAddress = 0x123456ULL;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(dev, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_DEVICE_TSCH_PACAGE_COMPATABLE))
        .will(returnValue(false));
    MOCKER_CPP_VIRTUAL(dev, &Device::IsSupportFeature)
        .stubs()
        .with(eq(RtOptionalFeatureType::RT_FEATURE_TASK_MODEL_MAINTAINCE_WITH_VA))
        .will(returnValue(false));
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    MOCKER_CPP(&Stream::GetExecutedTimesSvm).stubs().will(returnValue(&counter));
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), eq(RtPtrToValue(&counter)), outBoundP(&translatedAddress))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(
        ModelMaintainceTaskInit(&task, MMT_STREAM_ADD, nullptr, stream_, RT_MODEL_HEAD_STREAM, 0U), RT_ERROR_NONE);
    EXPECT_EQ(task.u.modelMaintainceTaskInfo.execTimesSvmOffset, translatedAddress);
    GlobalMockObject::verify();
}

TEST_F(CloudV2TaskTest, StreamExecutedTimesKeepsOwnSvmWithoutSoftwareSq)
{
    uint16_t counters[RT_SQ_EXEC_TIMES_SVM_4K / sizeof(uint16_t)] = {};
    Device* const dev = stream_->Device_();
    ASSERT_FALSE(stream_->IsSoftwareSqEnable());
    uint16_t* const streamCounter = stream_->GetExecutedTimesSvm();
    ASSERT_NE(streamCounter, nullptr);
    ASSERT_LT(stream_->GetSqId(), sizeof(counters) / sizeof(counters[0]));
    MOCKER_CPP_VIRTUAL(dev, &Device::GetSqExecTimesSvmBaseAddr_)
        .stubs()
        .will(returnValue(static_cast<void*>(counters)));
    EXPECT_EQ(stream_->GetExecutedTimesSvm(), streamCounter);
    EXPECT_NE(stream_->GetExecutedTimesSvm(), counters + stream_->GetSqId());
    GlobalMockObject::verify();
}

TEST_F(CloudV2TaskTest, MemcpyAsyncTaskInitV3_D2DSrcTranslateFailed)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    TaskInfo task = {};
    InitByStream(&task, stream_);
    void* src = reinterpret_cast<void*>(0x1000UL);
    void* dst = reinterpret_cast<void*>(0x2000UL);
    MOCKER(SetTaskTag).stubs();
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), eq(RtPtrToValue(src)), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_ERR));
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        MemcpyAsyncTaskInitV3(&task, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, src, dst, 64U, nullptr, nullptr),
        RT_ERROR_DRV_ERR);
    EXPECT_TRUE(DlogRecordContains("Convert D2D source memory address from virtual to physical failed"));
    TaskUnInitProc(&task);
    ClearLastDlogRecordLine();
}

TEST_F(CloudV2TaskTest, MemcpyAsyncTaskInitV3_D2DDstTranslateFailed)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    TaskInfo task = {};
    InitByStream(&task, stream_);
    void* src = reinterpret_cast<void*>(0x1000UL);
    void* dst = reinterpret_cast<void*>(0x2000UL);
    uint64_t srcPhy = 0x3000UL;
    MOCKER(SetTaskTag).stubs();
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), eq(RtPtrToValue(src)), outBoundP(&srcPhy, sizeof(srcPhy)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), eq(RtPtrToValue(dst)), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_ERR));
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        MemcpyAsyncTaskInitV3(&task, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, src, dst, 64U, nullptr, nullptr),
        RT_ERROR_DRV_ERR);
    EXPECT_TRUE(DlogRecordContains("Convert D2D dest memory address from virtual to DMA physical failed"));
    TaskUnInitProc(&task);
    ClearLastDlogRecordLine();
}

TEST_F(CloudV2TaskTest, ConvertAsyncDma2D_UbConnectionModeDisabled)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    const bool oldUbFlag = Runtime::Instance()->GetConnectUbFlag();
    Runtime::Instance()->SetConnectUbFlag(false);
    TaskInfo task = {};
    task.stream = stream_;
    ClearLastDlogRecordLine();
    EXPECT_EQ(ConvertAsyncDma2D(&task, nullptr, 0U, nullptr, 0U, 0U, 0U, 0U), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(DlogRecordContains("Failed to convert 2D UB DMA parameters because UB connection mode is disabled."));
    Runtime::Instance()->SetConnectUbFlag(oldUbFlag);
    ClearLastDlogRecordLine();
}
