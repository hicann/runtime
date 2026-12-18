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
#include "stars_david.hpp"
#include "stars.hpp"
#include "hwts.hpp"
#include "npu_driver.hpp"
#include "event.hpp"
#include "subscribe.hpp"
#include "../../rt_utest_config_define.hpp"
#include "task_res.hpp"
#include "task_recycle.hpp"
#include "capture_model.hpp"
#include "context.hpp"
#include "device/device_error_proc.hpp"
#include "rt_utest_stub.h"
#include "../../common/scoped_log_level.hpp"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "cq_adapter.hpp"
#include "task.hpp"
#include "raw_device.hpp"
#include "device.hpp"
#include "stars_engine.hpp"
#include "cond_op_stream_task.h"
#include "task_res_da.hpp"
#include "stream_sqcq_manage.hpp"
#include "rt_unwrap.h"
#include <thread>
#include <chrono>
#include "stream.hpp"
#include "stream_david.hpp"
#include "runtime.hpp"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "osal.hpp"
#include "api.hpp"
#include "notify_task.h"
#include "memory_task.h"
#include "model_execute_task.h"
#include "thread_local_container.hpp"
#include "device_error_info.hpp"
#include "task_scheduler_error.h"
using namespace testing;
using namespace cce::runtime;
namespace {
constexpr uint32_t TS_CCU_STATUS_DDRC_ERROR = 0x02;
constexpr uint32_t TS_CCU_STATUS_POISON_ERROR = 0x03;
constexpr uint32_t TS_CCU_STATUS_DDRC_ERROR_SUBSTATUS = 0x0;
} // namespace

static bool g_disableThread;
static rtChipType_t g_chipType;

extern int64_t g_device_driver_version_stub;

static drvError_t stubDavidGetDeviceInfo(uint32_t devId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    if (value) {
        if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_VERSION) {
            *value = PLATFORMCONFIG_DAVID_950PR_9599;
        } else if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_CORE_NUM) {
            *value = g_device_driver_version_stub;
        } else {
            *value = 0;
        }
    }
    return DRV_ERROR_NONE;
}

class DavidTaskRecycleTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        // backup oringal attribute of runtime
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        g_disableThread = rtInstance->GetDisableThread();
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
    }

    static void TearDownTestCase()
    {
        // restore oringal attribute
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(g_disableThread);
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
    }

    virtual void SetUp()
    {
        std::cout << "TaskResManageTest SetUp start" << std::endl;
        Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::GetRunMode)
            .stubs()
            .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        MOCKER(TaskUnInitProc).stubs().will(returnValue(0));
        rtSetDevice(0);
        std::cout << "TaskResManageTest SetUp end" << std::endl;
    }

    virtual void TearDown()
    {
        std::cout << "TaskResManageTest TearDown start" << std::endl;
        rtDeviceReset(0);
        GlobalMockObject::verify();
        std::cout << "TaskResManageTest TearDown end" << std::endl;
    }
};

TEST_F(DavidTaskRecycleTest, CaptureRecyclePollsTargetLogicSqCq)
{
    rtStream_t handle = nullptr;
    ASSERT_EQ(rtStreamCreate(&handle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(handle);
    Device* const device = stream->Device_();
    const bool softwareSq = stream->IsSoftwareSqEnable();
    const uint32_t logicalCqId = stream->GetLogicalCqId();
    LogicSq* sq = nullptr;
    ASSERT_EQ(device->GetLogicSqManage()->CreateLogicSq(sq), RT_ERROR_NONE);
    const uint32_t sqId = sq->Id_();
    CaptureModel model;
    model.context_ = stream->Context_();
    stream->SetModel(&model);
    stream->SetSoftWareSqEnable();
    stream->SetLogicalCqId(UINT32_MAX);
    stream->InsertLogicSqId(sqId);
    sq->SetCqId(222U);
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SQ_DYNAMIC_ENABLE_CQE))
        .will(returnValue(true));
    MOCKER_CPP(&LogicSqManage::IsExistCqe).stubs().will(returnValue(false));
    MOCKER(RtCqRecv).expects(once()).will(
        invoke(+[](const CqWaitInfo& waitInfo, rtCqReport_t*, uint32_t, uint32_t& count, const Device*) -> rtError_t {
            EXPECT_EQ(waitInfo.cqId, 222U);
            EXPECT_FALSE(waitInfo.isLogicCq);
            count = 0U;
            return RT_ERROR_NONE;
        }));
    stream->SetNeedRecvCqeFlag(false);
    RecycleThreadDoForStarsV2(device);
    stream->SetNeedRecvCqeFlag(true);
    RecycleThreadDoForStarsV2(device);
    EXPECT_FALSE(stream->GetNeedRecvCqeFlag());
    stream->ClearLogicSqId();
    stream->InsertLogicSqId(UINT32_MAX);
    stream->SetNeedRecvCqeFlag(true);
    RecycleThreadDoForStarsV2(device);
    EXPECT_FALSE(stream->GetNeedRecvCqeFlag());
    stream->ClearLogicSqId();
    stream->SetModel(nullptr);
    stream->isSoftwareSqEnable_ = softwareSq;
    stream->SetLogicalCqId(logicalCqId);
    device->GetLogicSqManage()->FreeLogicSq(sqId);
    EXPECT_EQ(rtStreamDestroy(handle), RT_ERROR_NONE);
}

TEST_F(DavidTaskRecycleTest, FastRingBufferUsesMappedTaskSourceStream)
{
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    Stream stream(device, 1);
    stream.streamId_ = 43;
    TaskInfo task = {};
    task.stream = &stream;
    task.id = 17U;
    TaskInfo* taskPtr = &task;
    DeviceErrorProc proc(device);
    std::vector<uint8_t> buffer(512U, 0U);
    proc.fastRingBufferAddr_ = buffer.data();
    auto* const control = reinterpret_cast<DevRingBufferCtlInfo*>(buffer.data());
    control->magic = RINGBUFFER_MAGIC;
    control->tail = 1U;
    control->ringBufferLen = 2U; // fast ringbuffer 固定两个槽位。
    auto* const report = reinterpret_cast<StarsOpExceptionInfo*>(
        buffer.data() + sizeof(DevRingBufferCtlInfo) + sizeof(RingBufferElementInfo));
    report->streamId = UINT16_MAX;
    report->sqId = 7U;
    report->sqHead = 99U;
    MOCKER(GetTaskInfoByRtsq)
        .expects(once())
        .with(eq(static_cast<const Device*>(device)), eq(7U), eq(99U), outBound(taskPtr))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(GetTaskInfo).expects(never());
    MOCKER(TaskFailCallBack).expects(once()).with(eq(43U), eq(17U));
    proc.ProcessReportFastRingBuffer();
    EXPECT_EQ(report->streamId, 43U);
    EXPECT_EQ(control->head, control->tail);

    GlobalMockObject::verify();
    GlobalMockObject::reset();
    // 未关联 LogicSq 的普通流仍按物理 SQ 反查 Stream，并使用上报的 SQ head 查找任务。
    control->head = 0U;
    report->streamId = UINT16_MAX;
    TaskInfo* missingTask = nullptr;
    MOCKER(GetTaskInfoByRtsq)
        .expects(once())
        .with(eq(static_cast<const Device*>(device)), eq(7U), eq(99U), outBound(missingTask))
        .will(returnValue(RT_ERROR_NOT_FOUND));
    const uint32_t sourceId = 43U;
    MOCKER_CPP(&StreamSqCqManage::GetStreamIdBySqId)
        .expects(once())
        .with(eq(7U), outBound(sourceId))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(GetTaskInfo)
        .expects(once())
        .with(eq(static_cast<const Device*>(device)), eq(43U), eq(99U), eq(true))
        .will(returnValue(taskPtr));
    MOCKER(TaskFailCallBack).expects(once()).with(eq(43U), eq(17U));
    proc.ProcessReportFastRingBuffer();
    EXPECT_EQ(report->streamId, 43U);
    EXPECT_EQ(control->head, control->tail);
    proc.fastRingBufferAddr_ = nullptr;
}

TEST_F(DavidTaskRecycleTest, TestTaskRes)
{
    TaskResManageDavid* davidTaskResMng = new (std::nothrow) TaskResManageDavid;
    TaskResManage* taskResMng = davidTaskResMng;
    taskResMng->taskPoolNum_ = 2049;
    taskResMng->taskResHead_ = 7U;
    taskResMng->taskResTail_ = 8U;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    bool ret = taskResMng->CreateTaskRes(rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(ret, true);
    EXPECT_TRUE(taskResMng->IsEmpty());
    EXPECT_EQ(taskResMng->GetResHead(), 0U);
    EXPECT_EQ(taskResMng->GetResTail(), 0U);
    EXPECT_EQ(taskResMng->GetPendingNum(), 0U);

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    error = davidTaskResMng->AllocTaskInfoAndPos(3U, pos, &task);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(pos, 0);

    for (uint32_t i = 0; i < 64; i++) {
        error = davidTaskResMng->AllocTaskInfoAndPos(1U, pos, &task);
        EXPECT_EQ(error, RT_ERROR_NONE);
        EXPECT_EQ(pos, 3 + i);
    }

    uint16_t head = UINT16_MAX;
    uint16_t tail = UINT16_MAX;
    taskResMng->GetHeadTail(head, tail);
    EXPECT_EQ(head, 0);
    EXPECT_EQ(tail, 67);
    EXPECT_FALSE(taskResMng->IsEmpty());
    EXPECT_EQ(taskResMng->GetResHead(), 0U);
    EXPECT_EQ(taskResMng->GetResTail(), 67U);
    EXPECT_EQ(taskResMng->GetPendingNum(), 67U);
    TaskInfo* getTask = taskResMng->GetTaskInfo(10);
    EXPECT_NE(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(66);
    EXPECT_NE(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(67);
    EXPECT_EQ(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(0);
    EXPECT_NE(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(1);
    EXPECT_NE(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(2);
    EXPECT_NE(getTask, nullptr);

    bool recycleFlag = davidTaskResMng->RecycleTaskInfo(0, 3);
    EXPECT_EQ(recycleFlag, true);
    recycleFlag = davidTaskResMng->RecycleTaskInfo(50, 1);
    EXPECT_EQ(recycleFlag, true);

    taskResMng->GetHeadTail(head, tail);
    EXPECT_EQ(head, 51);
    EXPECT_EQ(tail, 67);
    EXPECT_EQ(taskResMng->GetResHead(), 51U);
    EXPECT_EQ(taskResMng->GetResTail(), 67U);
    EXPECT_EQ(taskResMng->GetPendingNum(), 16U);

    error = davidTaskResMng->AllocTaskInfoAndPos(2049, pos, &task);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    recycleFlag = davidTaskResMng->RecycleTaskInfo(2049, 1);
    EXPECT_EQ(recycleFlag, false);
    recycleFlag = davidTaskResMng->RecycleTaskInfo(49, 1);
    EXPECT_EQ(recycleFlag, false);
    recycleFlag = davidTaskResMng->RecycleTaskInfo(67, 1);
    EXPECT_EQ(recycleFlag, false);

    getTask = taskResMng->GetTaskInfo(2049);
    EXPECT_EQ(getTask, nullptr);

    getTask = taskResMng->GetTaskInfo(50);
    EXPECT_EQ(getTask, nullptr);

    getTask = taskResMng->GetTaskInfo(67);
    EXPECT_EQ(getTask, nullptr);

    recycleFlag = davidTaskResMng->RecycleTaskInfo(50, 1);
    EXPECT_EQ(recycleFlag, true);
    recycleFlag = davidTaskResMng->RecycleTaskInfo(66, 1);
    EXPECT_EQ(recycleFlag, true);

    for (uint32_t i = 0; i < 2000; i++) {
        error = davidTaskResMng->AllocTaskInfoAndPos(1U, pos, &task);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }
    taskResMng->GetHeadTail(head, tail);
    EXPECT_EQ(head, 67);
    EXPECT_EQ(tail, 18);
    EXPECT_EQ(taskResMng->GetResHead(), 67U);
    EXPECT_EQ(taskResMng->GetResTail(), 18U);
    EXPECT_EQ(taskResMng->GetPendingNum(), 2000U);

    getTask = taskResMng->GetTaskInfo(67);
    EXPECT_NE(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(17);
    EXPECT_NE(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(66);
    EXPECT_EQ(getTask, nullptr);
    getTask = taskResMng->GetTaskInfo(18);
    EXPECT_EQ(getTask, nullptr);

    recycleFlag = davidTaskResMng->RecycleTaskInfo(65, 1);
    EXPECT_EQ(recycleFlag, false);
    recycleFlag = davidTaskResMng->RecycleTaskInfo(18, 1);
    EXPECT_EQ(recycleFlag, false);
    recycleFlag = davidTaskResMng->RecycleTaskInfo(66, 1);
    EXPECT_EQ(recycleFlag, true);
    recycleFlag = davidTaskResMng->RecycleTaskInfo(17, 1);
    EXPECT_EQ(recycleFlag, true);

    taskResMng->ResetTaskRes();
    EXPECT_TRUE(taskResMng->IsEmpty());
    EXPECT_EQ(taskResMng->GetResHead(), 0U);
    EXPECT_EQ(taskResMng->GetResTail(), 0U);
    EXPECT_EQ(taskResMng->GetPendingNum(), 0U);
    getTask = taskResMng->GetTaskInfo(0);
    EXPECT_EQ(getTask, nullptr);

    for (uint32_t i = 0; i < 2048; i++) {
        error = davidTaskResMng->AllocTaskInfoAndPos(1U, pos, &task);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }
    error = davidTaskResMng->AllocTaskInfoAndPos(1U, pos, &task);
    EXPECT_EQ(error, RT_ERROR_TASKRES_QUEUE_FULL);
    davidTaskResMng->RollbackTail(pos);

    taskResMng->ResetTaskRes();
    error = davidTaskResMng->AllocTaskInfoAndPos(3U, pos, &task);
    EXPECT_EQ(error, RT_ERROR_NONE);
    getTask = taskResMng->GetTaskInfo(pos);
    EXPECT_NE(getTask, nullptr);
    getTask->id = 3;
    getTask = taskResMng->GetTaskInfo(pos);
    EXPECT_EQ(getTask, nullptr);

    taskResMng->ReleaseTaskResource(rt_ut::UnwrapOrNull<Stream>(stream));
    rtStreamDestroy(stream);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    delete davidTaskResMng;
}

TEST_F(DavidTaskRecycleTest, SyncTaskRecycleBySqHead)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));

    for (uint32_t i = 0; i < 1; i++) {
        error = taskResMang->AllocTaskInfoAndPos(1U, pos, &task);
        task->stream = rt_ut::UnwrapOrNull<Stream>(stream);
        task->sqeNum = 1U;
        task->type = TS_TASK_TYPE_KERNEL_AICORE;
        rt_ut::UnwrapOrNull<Stream>(stream)->SetLastTaskId(task->id);
        EXPECT_EQ(error, RT_ERROR_NONE);
        EXPECT_EQ(pos, i);
    }

    uint16_t sqHead = 1;
    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqReportV2).stubs().will(returnValue(RT_ERROR_LOST_HEARTBEAT));

    error = SyncTask(rt_ut::UnwrapOrNull<Stream>(stream), 0, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStreamDestroy(stream);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, SyncTaskRecycleBySqHeadV2)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));

    for (uint32_t i = 0; i < 1; i++) {
        error = taskResMang->AllocTaskInfoAndPos(1U, pos, &task);
        task->stream = rt_ut::UnwrapOrNull<Stream>(stream);
        task->sqeNum = 1U;
        task->type = TS_TASK_TYPE_KERNEL_AICORE;
        rt_ut::UnwrapOrNull<Stream>(stream)->SetLastTaskId(task->id);
        EXPECT_EQ(error, RT_ERROR_NONE);
        EXPECT_EQ(pos, i);
    }

    uint16_t sqHead = 1;
    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqReportV2).stubs().will(returnValue(RT_ERROR_REPORT_TIMEOUT));

    error = SyncTask(rt_ut::UnwrapOrNull<Stream>(stream), 0, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStreamDestroy(stream);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}
rtLogicCqReport_t g_cqReport;
rtError_t Sub_LogicCqReportV2(
    NpuDriver* drv, const CqWaitInfo& waitInfo, uint8_t* report, uint32_t reportCnt, uint32_t& realCnt)
{
    realCnt = 1;
    rtLogicCqReport_t* reportPtr = reinterpret_cast<rtLogicCqReport_t*>(report);
    *reportPtr = g_cqReport;

    return RT_ERROR_NONE;
}

static uint32_t g_logicCqReportCallCount = 0U;
static rtError_t SubLogicCqReportV2Once(
    NpuDriver* drv, const CqWaitInfo& waitInfo, uint8_t* report, uint32_t reportCnt, uint32_t& realCnt)
{
    if (g_logicCqReportCallCount++ == 0U) {
        realCnt = 1U;
        *reinterpret_cast<rtLogicCqReport_t*>(report) = g_cqReport;
    } else {
        realCnt = 0U;
    }
    return RT_ERROR_NONE;
}
void DvppGrpCallbackFunc(rtDvppGrpRptInfo_t* report) { UNUSED(report); }

namespace {
rtDvppGrpRptInfo_t g_taskSnCallbackReport = {};
uint32_t g_taskSnCallbackCount = 0U;

void CaptureTaskSnCallback(rtDvppGrpRptInfo_t* report)
{
    ASSERT_NE(report, nullptr);
    g_taskSnCallbackReport = *report;
    ++g_taskSnCallbackCount;
}
} // namespace

class DvppTaskSnCallbackTest : public DavidTaskRecycleTest, public testing::WithParamInterface<bool> {};

TEST_P(DvppTaskSnCallbackTest, PreservesFullTaskSnInGroupCallback)
{
    rtDvppGrp_t grp = nullptr;
    ASSERT_EQ(rtDvppGroupCreate(&grp, 0), RT_ERROR_NONE);
    const ScopeGuard groupGuard([&grp]() { EXPECT_EQ(rtDvppGroupDestory(grp), RT_ERROR_NONE); });
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreateByGrp(&stream, 0, 0, grp), RT_ERROR_NONE);
    const ScopeGuard streamGuard([&stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    ASSERT_EQ(Runtime::Instance()->allocTaskSnHook_, nullptr);

    const rtLogicCqReport_t savedReport = g_cqReport;
    const ScopeGuard reportGuard([savedReport]() {
        g_cqReport = savedReport;
        g_taskSnCallbackReport = {};
        g_taskSnCallbackCount = 0U;
    });
    g_taskSnCallbackReport = {};
    g_taskSnCallbackCount = 0U;
    g_cqReport = {};
    g_cqReport.sqId = stm->GetSqId();
    g_cqReport.taskId = 0x1234U;
    g_cqReport.streamId = 0x5678U;
    g_cqReport.sqeType = RT_DAVID_SQE_TYPE_JPEGD;

    TaskInfo task = {};
    task.stream = stm;
    task.type = GetParam() ? TS_TASK_TYPE_MULTIPLE_TASK : TS_TASK_TYPE_KERNEL_AICORE;
    task.sqeNum = GetParam() ? 2U : 1U;
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    if (GetParam()) {
        MOCKER(CompleteProcMultipleTaskReport).expects(once()).will(returnValue(true));
    } else {
        MOCKER(ProcReportIsDvppErrorAndRetry).expects(once()).will(returnValue(false));
    }
    MOCKER(ProcLogicCqReport).stubs();
    MOCKER(StarsResumeRtsq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RecycleTaskBySqHead).stubs().will(returnValue(RT_ERROR_NONE));
    Driver* const driver = stm->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(static_cast<NpuDriver*>(driver), &NpuDriver::LogicCqReportV2)
        .stubs()
        .will(invoke(Sub_LogicCqReportV2));

    EXPECT_EQ(rtDvppWaitGroupReport(grp, CaptureTaskSnCallback, 0), RT_ERROR_NONE);
    EXPECT_EQ(g_taskSnCallbackCount, 1U);
    EXPECT_EQ(g_taskSnCallbackReport.taskId, 0x12345678U);
    EXPECT_EQ(g_taskSnCallbackReport.streamId, static_cast<uint32_t>(stm->Id_()));
    EXPECT_EQ(g_taskSnCallbackReport.sqeType, GetParam() ? RT_STARS_SQE_TYPE_VIR_TYPE : RT_DAVID_SQE_TYPE_JPEGD);
    EXPECT_EQ(g_taskSnCallbackReport.accErrorCode, 0U);
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(OrdinaryAndMultipleTask, DvppTaskSnCallbackTest, testing::Values(false, true));

TEST_F(DavidTaskRecycleTest, DvppWaitGroup)
{
    rtError_t ret;
    rtStream_t stream = nullptr;
    rtDvppGrp_t grp = nullptr;

    ret = rtDvppGroupCreate(&grp, 0);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtStreamCreateByGrp(&stream, 0, 0, grp);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    ((DvppGrp*)grp)->getContext()->Device_()->GetStreamSqCqManage()->sqIdToStreamIdMap_[0] =
        rt_ut::UnwrapOrNull<Stream>(stream)->Id_();
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL((NpuDriver*)(driver), &NpuDriver::LogicCqReportV2).stubs().will(invoke(Sub_LogicCqReportV2));
    ret = rtDvppWaitGroupReport(grp, DvppGrpCallbackFunc, 0);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtDvppGroupDestory(grp);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
}

TEST_F(DavidTaskRecycleTest, DvppWaitGroupCommonTaskReportLogicCq)
{
    rtError_t ret;
    rtStream_t stream = nullptr;
    rtDvppGrp_t grp = nullptr;

    ret = rtDvppGroupCreate(&grp, 0);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtStreamCreateByGrp(&stream, 0, 0, grp);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    ((DvppGrp*)grp)->getContext()->Device_()->GetStreamSqCqManage()->sqIdToStreamIdMap_[0] =
        rt_ut::UnwrapOrNull<Stream>(stream)->Id_();

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));

    for (uint32_t i = 0; i < 1; i++) {
        ret = taskResMang->AllocTaskInfoAndPos(1U, pos, &task);
        task->stream = rt_ut::UnwrapOrNull<Stream>(stream);
        task->sqeNum = 1U;
        task->type = TS_TASK_TYPE_KERNEL_AICORE;
        rt_ut::UnwrapOrNull<Stream>(stream)->SetLastTaskId(task->id);
        EXPECT_EQ(ret, RT_ERROR_NONE);
        EXPECT_EQ(pos, i);
    }

    task->pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 1U;

    g_cqReport.streamId = rt_ut::UnwrapOrNull<Stream>(stream)->Id_();
    g_cqReport.taskId = pos;

    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL((NpuDriver*)(driver), &NpuDriver::LogicCqReportV2).stubs().will(invoke(Sub_LogicCqReportV2));

    ret = rtDvppWaitGroupReport(grp, DvppGrpCallbackFunc, 0);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtDvppGroupDestory(grp);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
}

TEST_F(DavidTaskRecycleTest, DvppWaitGroupCommonTaskReportLogicCqVPC)
{
    rtError_t ret;
    rtStream_t stream = nullptr;
    rtDvppGrp_t grp = nullptr;

    ret = rtDvppGroupCreate(&grp, 0);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtStreamCreateByGrp(&stream, 0, 0, grp);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);

    ((DvppGrp*)grp)->getContext()->Device_()->GetStreamSqCqManage()->sqIdToStreamIdMap_[0] =
        rt_ut::UnwrapOrNull<Stream>(stream)->Id_();

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));

    for (uint32_t i = 0; i < 1; i++) {
        ret = taskResMang->AllocTaskInfoAndPos(1U, pos, &task);
        task->stream = rt_ut::UnwrapOrNull<Stream>(stream);
        task->sqeNum = 1U;
        task->type = TS_TASK_TYPE_KERNEL_AICORE;
        EXPECT_EQ(ret, RT_ERROR_NONE);
        EXPECT_EQ(pos, i);
    }

    task->pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 1U;

    g_cqReport.streamId = rt_ut::UnwrapOrNull<Stream>(stream)->Id_();
    g_cqReport.taskId = pos;
    g_cqReport.sqId = 0U;
    g_cqReport.sqHead = static_cast<uint16_t>(pos);
    g_cqReport.errorType = RT_STARS_CQE_ERR_TYPE_TASK_TIMEOUT;
    g_cqReport.sqeType = RT_STARS_SQE_TYPE_VPC;
    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL((NpuDriver*)(driver), &NpuDriver::LogicCqReportV2).stubs().will(invoke(Sub_LogicCqReportV2));

    bool enable = false;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
        .will(returnValue(RT_ERROR_NONE));

    ret = rtDvppWaitGroupReport(grp, DvppGrpCallbackFunc, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_STREAM_SYNC_TIMEOUT);

    TaskReclaimByStream(rt_ut::UnwrapOrNull<Stream>(stream), false);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtDvppGroupDestory(grp);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    g_cqReport.errorType = 0U;
    g_cqReport.sqeType = 0U;
}

TEST_F(DavidTaskRecycleTest, ProcLogicCqReport)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    TaskInfo taskInfo = {0};
    taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSyncRemainTime(1);
    rtCqReport_t report = {0};
    report.errorType = RT_STARS_EXIST_ERROR;
    device->SetHasTaskError(true);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetFailureMode(STOP_ON_FAILURE);
    MOCKER_CPP(&Stream::GetError).stubs().will(returnValue(RT_ERROR_MODEL_ABORT_NORMAL));
    ProcLogicCqReport(device, report, &taskInfo);
    GlobalMockObject::verify();
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, ProcLogicCqReportClearsCqeConcern)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    EXPECT_NE(stm, nullptr);
    stm->SetSqMemAttr(false);
    stm->SetSyncRemainTime(1);
    stm->SetFailureMode(STOP_ON_FAILURE);

    TaskInfo taskInfo = {0};
    taskInfo.stream = stm;
    taskInfo.isCqeNeedConcern = true;

    rtCqReport_t report = {0};
    report.errorType = RT_STARS_EXIST_ERROR;
    device->SetHasTaskError(true);
    MOCKER_CPP(&Stream::GetError).stubs().will(returnValue(RT_ERROR_MODEL_ABORT_NORMAL));
    ProcLogicCqReport(device, report, &taskInfo);
    EXPECT_FALSE(taskInfo.isCqeNeedConcern);

    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(stream), ACL_RT_SUCCESS);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, TryRecycleTaskV2)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetRecycleFlag(true);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetNeedRecvCqeFlag(true);

    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqReportV2)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_LOST_HEARTBEAT));
    uint16_t sqHead = 0;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));

    error = TryRecycleTask(rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, TryRecycleTaskAbort)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    streamObj->SetSqMemAttr(false);
    streamObj->SetRecycleFlag(true);
    streamObj->SetNeedRecvCqeFlag(true);
    streamObj->Device_()->SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    streamObj->SetAbortStatus(RT_ERROR_STREAM_ABORT);
    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::LogicCqReportV2)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_LOST_HEARTBEAT));
    uint16_t sqHead = 0;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));

    error = TryRecycleTask(rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(error, RT_ERROR_DEVICE_TASK_ABORT);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, TaskReclaimByStreamV2)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    MOCKER(FinishedTaskReclaim).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    streamObj->SetSqMemAttr(false);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetFailureMode(ABORT_ON_FAILURE);

    rt_ut::UnwrapOrNull<Stream>(stream)->flags_ = RT_STREAM_PERSISTENT;
    error = TaskReclaimByStream(rt_ut::UnwrapOrNull<Stream>(stream), false);
    EXPECT_EQ(error, RT_ERROR_STREAM_INVALID);
    rt_ut::UnwrapOrNull<Stream>(stream)->flags_ = 0;

    error = TaskReclaimByStream(rt_ut::UnwrapOrNull<Stream>(stream), false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, TryReclaimToTask)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ((RawDevice*)device)->chipType_ = CHIP_DAVID;
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    TaskInfo taskInfo = {0};
    taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    taskInfo.type = TS_TASK_TYPE_MODEL_EXECUTE;

    uint16_t delPos = 0;
    MOCKER_CPP_VIRTUAL(rt_ut::UnwrapOrNull<Stream>(stream), &Stream::StarsGetPublicTaskHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&delPos))
        .will(returnValue(RT_ERROR_NONE));
    // delWorkTask == nullptr abnormal
    TryReclaimToTask(&taskInfo);

    // check cqe
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));
    taskResMang->taskResATail_.Set(1);
    taskResMang->taskRes_[0].taskInfo.id = 0;
    taskResMang->taskRes_[0].taskInfo.isCqeNeedConcern = true;
    taskResMang->taskRes_[0].taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    TryReclaimToTask(&taskInfo);
    taskResMang->taskRes_[0].taskInfo.isCqeNeedConcern = false;

    // DavidUpdatePublicQueue fail
    MOCKER_CPP_VIRTUAL(rt_ut::UnwrapOrNull<Stream>(stream), &Stream::DavidUpdatePublicQueue)
        .stubs()
        .will(returnValue(RT_ERROR_STREAM_INVALID));
    TryReclaimToTask(&taskInfo);

    taskResMang->taskResATail_.Set(0);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, FinishedTaskReclaim)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetRecycleEndTaskId(0);

    error = FinishedTaskReclaim(rt_ut::UnwrapOrNull<Stream>(stream), true, 64, 129);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = FinishedTaskReclaim(rt_ut::UnwrapOrNull<Stream>(stream), true, 129, 64);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, AdjustRecycleTaskIdWaitsForTimestampPlaceholder)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    TaskResManageDavid* const taskRes = static_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    taskRes->ResetTaskRes();

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    ASSERT_EQ(taskRes->AllocTaskInfoAndPos(2U, pos, &task), RT_ERROR_NONE);
    ASSERT_NE(task, nullptr);
    task->stream = stream;
    task->type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    task->sqeNum = 2U;
    task->u.memWriteValueTask.event = nullptr;
    task->u.memWriteValueTask.ownedEventId = INVALID_EVENT_ID;
    task->u.memWriteValueTask.hasTimestamp = 1U;

    EXPECT_EQ(AdjustRecycleTaskID(stream, task->id, static_cast<uint16_t>(pos)), RT_ERROR_INVALID_VALUE);
    task->u.memWriteValueTask.hasTimestamp = 0U;
    EXPECT_EQ(AdjustRecycleTaskID(stream, task->id, static_cast<uint16_t>(pos)), RT_ERROR_NONE);
    task->u.memWriteValueTask.hasTimestamp = 1U;
    EXPECT_EQ(
        AdjustRecycleTaskID(stream, task->id, static_cast<uint16_t>((pos + 1U) % stream->GetSqDepth())), RT_ERROR_NONE);
    taskRes->ResetTaskRes();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

TEST_F(DavidTaskRecycleTest, ReportsNormalCaptureModelCqe)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    ASSERT_EQ(model.Setup(context), RT_ERROR_NONE);
    rtStream_t handle = nullptr;
    ASSERT_EQ(rtStreamCreate(&handle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(handle);
    ASSERT_NE(stream, nullptr);
    stream->SetModel(&model);
    TaskInfo task = {};
    task.stream = stream;
    task.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    task.typeName = "CAPTURE_RECORD_EXTERNAL";
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    rtCqReport_t report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_AICPU_H;
    bool finished = true;
    bool reportError = true;

    const ut::ScopedLogLevel infoLogs(RUNTIME, DLOG_INFO);
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        ProcReport(stream->Device_(), stream->Id_(), UINT32_MAX, 1U, &report, finished, reportError), RT_ERROR_NONE);
    EXPECT_FALSE(finished);
    EXPECT_FALSE(reportError);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains(", sq_head=0, sqe_type=AICPU_H(4), err_type=0, err_code=0."));
#else
    EXPECT_TRUE(DlogRecordContains(", sq_head=0, sqe_type=4, err_type=0, err_code=0."));
#endif

    stream->SetModel(nullptr);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(handle), RT_ERROR_NONE);
}

TEST_F(DavidTaskRecycleTest, ProcReport)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    TaskInfo* reportTask = nullptr;
    MOCKER(GetTaskInfo).stubs().will(returnValue(reportTask));
    rtCqReport_t report = {0};
    bool isFinished = false;
    bool hasCqeReportErr = false;
    uint32_t pos = ProcReport(device, 0U, 65535, 1, &report, isFinished, hasCqeReportErr);
    EXPECT_EQ(pos, 0);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, CaptureCqeMapsSqHeadToSourceTask)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    const ScopeGuard streamGuard([&]() { (void)rtStreamDestroy(streamHandle); });
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    LogicSqManage* const manager = device->GetLogicSqManage();
    ASSERT_NE(manager, nullptr);
    LogicSq* logicSq = nullptr;
    ASSERT_EQ(manager->CreateLogicSq(logicSq), RT_ERROR_NONE);
    const ScopeGuard logicSqGuard([&]() { manager->FreeLogicSq(logicSq->Id_()); });
    constexpr uint16_t rtsqId = 200U;
    ASSERT_EQ(manager->BindRtsqToLogicSq(rtsqId, logicSq->Id_()), RT_ERROR_NONE);
    const ScopeGuard bindingGuard([&]() { manager->UnbindRtsqFromLogicSq(rtsqId); });

    auto* const taskRes = static_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    uint32_t taskPos = 0U;
    TaskInfo* record = nullptr;
    ASSERT_EQ(taskRes->AllocTaskInfoAndPos(1U, taskPos, &record), RT_ERROR_NONE);
    const ScopeGuard recordGuard([&]() { (void)taskRes->RecycleTaskInfo(taskPos, 1U); });
    ASSERT_NE(record, nullptr);
    record->stream = stream;
    record->type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    constexpr uint16_t sourcePos = 23U;
    ASSERT_NE(record->id, sourcePos);
    if (stream->posToTaskIdMap_ == nullptr) {
        ASSERT_EQ(stream->AllocPosToTaskIdMap(), RT_ERROR_NONE);
    }
    ASSERT_LT(sourcePos, stream->posToTaskIdMapSize_);
    record->pos = sourcePos;
    stream->posToTaskIdMap_[sourcePos] = record->id;
    CaptureModel model;
    model.context_ = Runtime::Instance()->CurrentContext();
    stream->SetModel(&model);
    stream->SetSoftWareSqEnable();
    const ScopeGuard modelGuard([stream]() {
        stream->SetModel(nullptr);
        stream->isSoftwareSqEnable_ = false;
    });
    rtCqReport_t report = {};
    report.streamId = 321U;
    report.taskId = 17U;
    report.sqId = rtsqId;
    report.sqHead = 30000U;
    logicSq->SetHwPosMapping(report.sqHead, stream->Id_(), sourcePos);
    MOCKER_CPP(&CaptureModel::ProcessExternalRecordNormalCqe)
        .expects(once())
        .with(eq(record), mockcpp::any())
        .will(ignoreReturnValue());
    bool isFinished = false;
    bool hasCqeReportErr = false;
    EXPECT_EQ(ProcReport(device, 0U, UINT32_MAX, 1U, &report, isFinished, hasCqeReportErr, logicSq), RT_ERROR_NONE);
    EXPECT_FALSE(isFinished);
    EXPECT_FALSE(hasCqeReportErr);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskRecycleTest, CaptureCqeUsesLogicSqPhysicalCq)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    LogicSq logicSq(stream->Device_());
    logicSq.SetCqId(97U);
    MOCKER_CPP(&Stream::GetLogicalCqId).stubs().will(returnValue(UINT32_MAX));
    MOCKER_CPP(&Engine::ReportHeartBreakProcV2).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RtCqRecv).expects(once()).will(
        invoke(+[](const CqWaitInfo& info, rtCqReport_t*, uint32_t, uint32_t& cnt, const Device*) {
            EXPECT_EQ(info.cqId, 97U);
            EXPECT_FALSE(info.isLogicCq);
            cnt = 0U;
            return RT_ERROR_NONE;
        }));
    ProcLogicCqUntilEmpty(stream, &logicSq);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

TEST_F(DavidTaskRecycleTest, CaptureCqePreservesLogicalCqProtocol)
{
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    LogicSq logicSq(stream->Device_());
    logicSq.SetCqId(97U);
    MOCKER_CPP(&Stream::GetLogicalCqId).stubs().will(returnValue(51U));
    MOCKER_CPP(&Engine::ReportHeartBreakProcV2).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(RtCqRecv).expects(once()).will(
        invoke(+[](const CqWaitInfo& info, rtCqReport_t*, uint32_t, uint32_t& cnt, const Device*) {
            EXPECT_EQ(info.cqId, 51U);
            EXPECT_TRUE(info.isLogicCq);
            cnt = 0U;
            return RT_ERROR_NONE;
        }));
    ProcLogicCqUntilEmpty(stream, &logicSq);
    GlobalMockObject::verify();
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

TEST_F(DavidTaskRecycleTest, ProcReportWithTaskMultiple)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    TaskInfo reportTask = {};
    reportTask.stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    reportTask.type = TS_TASK_TYPE_MULTIPLE_TASK;
    reportTask.sqeNum = 2U;
    MOCKER(GetTaskInfo).stubs().will(returnValue(&reportTask));
    MOCKER(ProcLogicCqReport).stubs();
    MOCKER(CompleteProcMultipleTaskReport).expects(once()).will(returnValue(true));
    MOCKER(StarsResumeRtsq).stubs().will(returnValue(RT_ERROR_NONE));
    rtCqReport_t report = {0};
    bool isFinished = false;
    bool hasCqeReportErr = false;
    uint32_t pos = ProcReport(device, 0U, 65535, 1, &report, isFinished, hasCqeReportErr);
    EXPECT_EQ(pos, 0);

    reportTask.type = TS_TASK_TYPE_KERNEL_AICORE;
    pos = ProcReport(device, 0U, 65535, 1, &report, isFinished, hasCqeReportErr);
    EXPECT_EQ(pos, 0);

    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, ProcCqReportException)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    TaskInfo reportTask = {};
    rtCqReport_t report = {0};
    report.sqeType = TS_TASK_TYPE_KERNEL_AICORE;
    report.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    report.errorCode = TS_ERROR_AICORE_OVERFLOW;
    ProcCqReportException(device, report, &reportTask, 0U);
    EXPECT_EQ(reportTask.type, 0);

    report.sqeType = RT_STARS_SQE_TYPE_NOTIFY_WAIT;
    report.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    report.errorCode = 0x40000000;
    ProcCqReportException(device, report, &reportTask, 0U);
    EXPECT_EQ(reportTask.type, 0);
    report.sqeType = RT_DAVID_SQE_TYPE_AICPU_D;
    report.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    report.errorCode = 0x60004;
    ProcCqReportException(device, report, &reportTask, 0U);
    EXPECT_EQ(reportTask.type, 0);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, ProcCqReportException_Abnormal)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ((Runtime*)Runtime::Instance())->SetRuntimeExiting(true);
    TaskInfo reportTask = {};
    rtCqReport_t report = {0};
    report.sqeType = TS_TASK_TYPE_KERNEL_AICORE;
    report.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    report.errorCode = TS_ERROR_AICORE_OVERFLOW;
    ProcCqReportException(device, report, &reportTask, 0U);

    ((Runtime*)Runtime::Instance())->SetRuntimeExiting(false);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, StarsResumeRtsq_01)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    stream->device_ = device;

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));

    TaskInfo reportTask = {};
    rtCqReport_t report = {0};
    reportTask.type = TS_TASK_TYPE_FUSION_KERNEL;
    reportTask.stream = stream;
    report.sqeType = RT_DAVID_SQE_TYPE_NOTIFY_WAIT;
    report.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    report.errorCode = TS_ERROR_END_OF_SEQUENCE;
    ret = StarsResumeRtsq(&report, &reportTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, StarsResumeRtsq_02)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    stream->device_ = device;
    stream->SetAbortStatus(RT_ERROR_STREAM_ABORT);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(true))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));

    TaskInfo reportTask = {};
    rtCqReport_t report = {0};
    reportTask.type = TS_TASK_TYPE_FUSION_KERNEL;
    reportTask.stream = stream;
    report.sqeType = RT_DAVID_SQE_TYPE_NOTIFY_WAIT;
    report.errorType = RT_STARS_CQE_ERR_TYPE_EXCEPTION;
    report.errorCode = TS_ERROR_END_OF_SEQUENCE;
    ret = StarsResumeRtsq(&report, &reportTask);
    EXPECT_EQ(ret, RT_ERROR_STREAM_ABORT);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, DoCompleteSuccessForNotifyWaitTask)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    Notify* notify;
    rtStream_t streamHandle = nullptr;
    rtNotify_t notifyHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ret = rtNotifyCreate(0, &notifyHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    notify = rt_ut::UnwrapOrNull<Notify>(notifyHandle);
    notify->SetEndGraphModel(model);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.u.notifywaitTask.u.notify = notify;
    taskInfo.type = TS_TASK_TYPE_MODEL_EXECUTE;

    DoCompleteSuccessForNotifyWaitTask(&taskInfo, 0);

    ret = rtNotifyDestroy(notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

extern int32_t faultEventFlag;
TEST_F(DavidTaskRecycleTest, DoCompleteSuccessForNotifyWaitTaskForAiCpu)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);

    Model* model = nullptr;
    Stream* stream = nullptr;
    Notify* notify = nullptr;
    rtStream_t streamHandle = nullptr;
    rtNotify_t notifyHandle = nullptr;
    rtModel_t modelHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtNotifyCreate(0, &notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    notify = rt_ut::UnwrapOrNull<Notify>(notifyHandle);
    notify->SetEndGraphModel(model);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = AICPU_HCCL_OP_UB_DDRC_FAILED;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_MODEL_EXECUTE;

    taskInfo.stream->Device_()->SetDeviceRas(true);
    faultEventFlag = 2;
    DoCompleteSuccessForNotifyWaitTask(&taskInfo, 0);

    taskInfo.errorCode = AICPU_HCCL_OP_UB_POISON_FAILED;
    taskInfo.stream->Device_()->SetDeviceRas(false);
    faultEventFlag = 7;
    DoCompleteSuccessForNotifyWaitTask(&taskInfo, 0);

    taskInfo.errorCode = CCU_TASK_LINK_ERROR;
    DoCompleteSuccessForNotifyWaitTask(&taskInfo, 0);

    ret = rtNotifyDestroy(notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, PrintErrorInfo)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Model* model;
    Stream* stream;
    Notify* notify;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_STARS_COMMON;
    PrintErrorInfo(&taskInfo, 0);

    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.drvErr == static_cast<uint32_t>(RT_ERROR_SOCKET_CLOSE);
    taskInfo.type = TS_TASK_TYPE_MODEL_EXECUTE;
    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    MOCKER(PrintErrorInfoForModelExecuteTask).stubs();

    PrintErrorInfo(&taskInfo, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, CCUTask)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_CCU_LAUNCH;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = RT_STARS_EXIST_ERROR | STARS_CCU_EXIST_ERROR;
    wait_cqe.errorCode = 1U;

    SetStarsResult(&taskInfo, wait_cqe);
    Complete(&taskInfo, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

extern int32_t faultEventFlag;
TEST_F(DavidTaskRecycleTest, CCUTaskHBMError)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_CCU_LAUNCH;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = RT_STARS_EXIST_ERROR | STARS_CCU_EXIST_ERROR;
    wait_cqe.errorCode = 1U;

    SetStarsResult(&taskInfo, wait_cqe);
    taskInfo.u.ccuLaunchTask.errInfo.err = 0xFF01U;
    taskInfo.u.ccuLaunchTask.errInfo.info.status = TS_CCU_STATUS_DDRC_ERROR;
    taskInfo.u.ccuLaunchTask.errInfo.info.subStatus = TS_CCU_STATUS_DDRC_ERROR_SUBSTATUS;
    taskInfo.stream->Device_()->SetDeviceRas(true);
    faultEventFlag = 7;
    Complete(&taskInfo, 0);

    taskInfo.u.ccuLaunchTask.errInfo.info.status = TS_CCU_STATUS_POISON_ERROR;
    taskInfo.stream->Device_()->SetDeviceRas(false);
    faultEventFlag = 7;
    Complete(&taskInfo, 0);
    faultEventFlag = 0;

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, FusionTaskAbort)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = RT_STARS_EXIST_ERROR | STARS_CCU_EXIST_ERROR;
    wait_cqe.errorCode = 1U;
    taskInfo.mte_error = TS_ERROR_AICORE_MTE_ERROR;
    SetStarsResult(&taskInfo, wait_cqe);
    Complete(&taskInfo, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, DoCompleteSuccessForMemcpyAsyncTask)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    MOCKER(PrintErrorInfoForMemcpyAsyncTask).stubs();

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    Complete(&taskInfo, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, DoCompleteSuccessForMemcpyAsyncTaskForSDMALinkError)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    MOCKER(PrintErrorInfoForMemcpyAsyncTask).stubs();

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.mte_error = TS_ERROR_SDMA_LINK_ERROR;
    Complete(&taskInfo, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, PrintAsyncPtrProcFunction)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    Driver* driver = device->Driver_();
    ASSERT_NE(driver, nullptr);

    char_t errMsg[MSG_LENGTH] = {};
    char_t* errStr = errMsg;
    int32_t countNum = 0;
    rtDavidMemcpyAddrInfo deviceAddrInfo = {};

    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(PrintModuleIdProc).stubs();

    PrintAsyncPtrProc(driver, errStr, static_cast<void*>(&deviceAddrInfo), countNum);

    GlobalMockObject::verify();

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, PrintAsyncPtrProcErrorCheck)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    Driver* driver = device->Driver_();
    ASSERT_NE(driver, nullptr);

    char_t errMsg[MSG_LENGTH] = {};
    char_t* errStr = errMsg;
    int32_t countNum = 0;
    rtDavidMemcpyAddrInfo deviceAddrInfo = {};

    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    PrintAsyncPtrProc(driver, errStr, static_cast<void*>(&deviceAddrInfo), countNum);

    EXPECT_TRUE(countNum == 0 || strstr(errStr, "src_addr=") == nullptr);
    GlobalMockObject::verify();

    countNum = 0;
    (void)memset_s(errMsg, MSG_LENGTH, 0, MSG_LENGTH);

    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    PrintAsyncPtrProc(driver, errStr, nullptr, countNum);

    EXPECT_TRUE(countNum == 0 || strstr(errStr, "src_addr=") == nullptr);
    GlobalMockObject::verify();

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, PrintErrorInfoForStreamLabelSwitchByIndexTask)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_STREAM_LABEL_SWITCH_BY_INDEX;

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));

    PrintErrorInfoForStreamLabelSwitchByIndexTask(&taskInfo, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, RecycleModeLabel)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    streamObj->SetSqMemAttr(false);
    rtModel_t model;
    rtLabel_t label;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelCreateV2(&label, model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t val = 0x123;
    Model* realModel = rt_ut::UnwrapOrNull<Model>(model);
    Label* realLabel = rt_ut::UnwrapOrNull<Label>(label);
    realLabel->SetLabelDevAddr((void*)(&val));
    streamObj->SetModel(realModel);
    streamObj->InsertLabelList(realLabel);

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(streamObj->taskResMang_));
    error = taskResMang->AllocTaskInfoAndPos(1U, pos, &task);
    task->stream = streamObj;
    task->sqeNum = 1U;
    task->type = TS_TASK_TYPE_LABEL_SET;
    task->u.labelSetTask.labelId = realLabel->Id_();
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(pos, 0);

    RecycleModelBindStreamAllTask(streamObj, true);
    streamObj->SetModel(nullptr);

    error = rtLabelDestroy(label);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStreamDestroy(stream);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

class DavidTaskRecycleTest1 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        // backup oringal attribute of runtime
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        g_disableThread = rtInstance->GetDisableThread();
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
    }

    static void TearDownTestCase()
    {
        // restore oringal attribute
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(g_disableThread);
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
    }

    virtual void SetUp()
    {
        std::cout << "TaskResManageTest SetUp start" << std::endl;
        Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::GetRunMode)
            .stubs()
            .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        rtSetDevice(0);
        std::cout << "TaskResManageTest SetUp end" << std::endl;
    }

    virtual void TearDown()
    {
        std::cout << "TaskResManageTest TearDown start" << std::endl;
        rtDeviceReset(0);
        GlobalMockObject::verify();
        std::cout << "TaskResManageTest TearDown end" << std::endl;
    }
};

TEST_F(DavidTaskRecycleTest, RefreshForceRecycleFlag_GetSqEnableFailed)
{
    rtError_t error;
    Device* dev = nullptr;
    Stream* stm = nullptr;
    rtStream_t stmHandle = nullptr;

    dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(dev, nullptr);

    error = rtStreamCreate(&stmHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stmHandle);

    const uint32_t sqId = stm->GetSqId();
    const uint32_t tsId = dev->DevGetTsId();
    uint16_t sqHead = 0U;
    uint16_t sqTail = 0U;
    bool sqEnable = true;
    bool forceFlag = true;
    bool isForceRecycle = true;
    Stream* exeStream = dev->PrimaryStream_();
    error = GetDrvSqHead(stm, sqHead);
    error = dev->Driver_()->GetSqTail(0U, 0U, 1U, sqTail);

    EXPECT_EQ(error, RT_ERROR_NONE);
    error = dev->Driver_()->GetSqEnable(dev->Id_(), tsId, sqId, sqEnable);
    EXPECT_EQ(error, RT_ERROR_NONE);
    sqHead == sqTail;
    error = rtStreamDestroy(stmHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(DavidTaskRecycleTest, RefreshForceRecycleFlag_GetSqEnableFailed2)
{
    rtError_t error;
    Device* dev = nullptr;
    Stream* stm = nullptr;
    rtStream_t stmHandle = nullptr;

    dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(dev, nullptr);

    error = rtStreamCreate(&stmHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stmHandle);

    const uint32_t sqId = stm->GetSqId();
    const uint32_t tsId = dev->DevGetTsId();
    uint16_t sqHead = 0U;
    uint16_t sqTail = 0U;
    bool sqEnable = false;
    bool forceFlag = true;
    bool isForceRecycle = true;
    Stream* exeStream = dev->PrimaryStream_();
    error = GetDrvSqHead(stm, sqHead);
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqTail).stubs().will(returnValue(1));

    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(false))
        .will(returnValue(RT_ERROR_NONE));
    error = rtStreamDestroy(stmHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(DavidTaskRecycleTest, test_recycle_task_abort_on_failure)
{
    rtError_t error;
    Device* dev = nullptr;
    Stream* stm = nullptr;
    rtStream_t stmHandle = nullptr;

    dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(dev, nullptr);

    error = rtStreamCreate(&stmHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stmHandle);

    stm->SetFailureMode(ABORT_ON_FAILURE);
    stm->isForceRecycle_ = false;

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    uint16_t sqHead = 0U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    error = RecycleTaskBySqHeadForRecycleThread(stm);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stmHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(DavidTaskRecycleTest, test_stream_already_force_recycled)
{
    rtError_t error;
    Device* dev = nullptr;
    Stream* stm = nullptr;
    rtStream_t stmHandle = nullptr;

    dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(dev, nullptr);

    error = rtStreamCreate(&stmHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stmHandle);

    stm->isForceRecycle_ = true;
    error = rtStreamDestroy(stmHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(DavidTaskRecycleTest, RefreshForceRecycleFlag_SqHeadEqualsSqTail)
{
    rtError_t error;
    Device* dev = nullptr;
    Stream* stm = nullptr;
    rtStream_t stmHandle = nullptr;

    dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(dev, nullptr);

    error = rtStreamCreate(&stmHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stmHandle);

    const uint32_t sqId = stm->GetSqId();
    const uint32_t tsId = dev->DevGetTsId();
    uint16_t sqHead = 4U;
    uint16_t sqTail = 4U;
    bool sqEnable = true;

    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqTail).stubs().will(returnValue(1));

    bool enable = false;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
        .will(returnValue(RT_ERROR_NONE));
    sqHead = 0U;
    sqTail = 0U;

    error = rtStreamDestroy(stmHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(DavidTaskRecycleTest, TestNormalTaskReclaim)
{
    rtStream_t stm = nullptr;
    Device* device_ = nullptr;
    device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    rtStreamCreate(&stm, 0);
    StarsEngine engine(device_);
    bool isExistCqe = true;
    bool isNeedRecvCqe = true;

    MOCKER_CPP(&StarsEngine::ProcLogicCqUntilEmpty).stubs().will(returnValue(RT_ERROR_NONE));

    TaskReclaimForSeparatedStm(rt_ut::UnwrapOrNull<Stream>(stm));

    ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
    rtStreamDestroy(stm);
}

TEST_F(DavidTaskRecycleTest, TestNormalTaskReclaim2)
{
    rtStream_t stm = nullptr;
    Device* device_ = nullptr;
    device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    rtStreamCreate(&stm, 0);
    StarsEngine engine(device_);
    bool isExistCqe = true;
    bool isNeedRecvCqe = true;

    MOCKER(ProcLogicCqUntilEmpty).stubs().will(ignoreReturnValue());

    TaskReclaimForSeparatedStm(rt_ut::UnwrapOrNull<Stream>(stm));

    ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
    rtStreamDestroy(stm);
}

TEST_F(DavidTaskRecycleTest, DavidTaskRecycleTest2)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    rtStream_t stm = nullptr;
    rtStreamCreate(&stm, 0);
    TaskReclaimForSeparatedStm(rt_ut::UnwrapOrNull<Stream>(stm));
    RecycleThreadDoForStarsV2(dev);
    EXPECT_NO_THROW(RecycleThreadDoForStarsV2(dev));
    rtStreamDestroy(stm);
}

TEST_F(DavidTaskRecycleTest, TryReclaimToTask_DelWorkTaskIsNull)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ((RawDevice*)device)->chipType_ = CHIP_DAVID;
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    TaskInfo taskInfo = {0};
    taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    taskInfo.type = TS_TASK_TYPE_MODEL_EXECUTE;

    uint16_t delPos = 0;
    MOCKER_CPP_VIRTUAL(rt_ut::UnwrapOrNull<Stream>(stream), &Stream::StarsGetPublicTaskHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&delPos))
        .will(returnValue(RT_ERROR_NONE));

    TaskInfo* delWorkTask = nullptr;
    TryReclaimToTask(&taskInfo);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, TryReclaimToTask_EarlyBreak)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ((RawDevice*)device)->chipType_ = CHIP_DAVID;
    uint32_t support = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .stubs()
        .with(mockcpp::any(), outBound(support), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    void* addr = &support;
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(
            outBoundP(&addr, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PcieHostRegister).stubs().will(returnValue(RT_ERROR_NONE));

    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Stream>(stream)->SetSqMemAttr(false);
    TaskInfo taskInfo = {0};
    taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    taskInfo.type = TS_TASK_TYPE_MODEL_EXECUTE;

    uint16_t delPos = 0;
    MOCKER_CPP_VIRTUAL(rt_ut::UnwrapOrNull<Stream>(stream), &Stream::StarsGetPublicTaskHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&delPos))
        .will(returnValue(RT_ERROR_NONE));

    bool earlyBreakFlag = true;
    TryReclaimToTask(&taskInfo);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskRecycleTest, RefreshForceRecycleFlag_ShouldSubmitRecycleTask_WhenSqDisabled)
{
    Device* dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ASSERT_NE(dev, nullptr);
    Stream* stm = nullptr;
    rtStream_t stmHandle = nullptr;
    rtError_t error = rtStreamCreate(&stmHandle, 0);
    ASSERT_EQ(error, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stmHandle);
    const uint32_t sqId = stm->GetSqId();
    const uint32_t tsId = dev->DevGetTsId();
    uint16_t sqHead = 10U;
    uint16_t sqTail = 20U;
    bool sqEnable = false;

    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqTail).stubs().will(returnValue(1));

    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqEnable))
        .will(returnValue(RT_ERROR_NONE));
    error = rtStreamDestroy(stmHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(DavidTaskRecycleTest, ProcLogicCqWhenErr)
{
    rtError_t ret;
    rtStream_t stream = nullptr;
    rtDvppGrp_t grp = nullptr;

    ret = rtDvppGroupCreate(&grp, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamCreateByGrp(&stream, 0, 0, grp);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo task = {};
    task.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    task.type = TS_TASK_TYPE_MULTIPLE_TASK;
    task.sqeNum = 2U;
    task.stream = rt_ut::UnwrapOrNull<Stream>(stream);
    task.u.davinciMultiTaskInfo.sqeNum = 2U;
    task.u.davinciMultiTaskInfo.multipleTaskCqeNum = 2U;
    task.u.davinciMultiTaskInfo.hasUnderstudyTask = true;
    MOCKER(GetTaskInfo).stubs().with(mockcpp::any(), mockcpp::any(), mockcpp::any()).will(returnValue(&task));

    g_cqReport.streamId = rt_ut::UnwrapOrNull<Stream>(stream)->Id_();
    g_cqReport.taskId = 0U;
    g_cqReport.errorType = RT_STARS_CQE_ERR_TYPE_SQE_ERROR;
    g_cqReport.sqeType = RT_DAVID_SQE_TYPE_JPEGD;

    Driver* driver;
    driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    g_logicCqReportCallCount = 0U;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(driver), &NpuDriver::LogicCqReportV2).stubs().will(invoke(SubLogicCqReportV2Once));

    ProcLogicCqUntilEmpty(rt_ut::UnwrapOrNull<Stream>(stream));

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDvppGroupDestory(grp);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    g_cqReport.errorType = 0U;
    g_cqReport.sqeType = RT_DAVID_SQE_TYPE_INVALID;
}

static void SetupMemcpyAsyncTaskInfoForTest(TaskInfo* taskInfo, Stream* stream, Driver* drv)
{
    taskInfo->type = TS_TASK_TYPE_MEMCPY;
    taskInfo->typeName = const_cast<char_t*>("MEMCPY_ASYNC");
    taskInfo->stream = stream;
    ((RawDevice*)(stream->device_))->driver_ = drv;
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
    memcpyAsyncTaskInfo->dmaKernelConvertFlag = true;
    memcpyAsyncTaskInfo->guardMemVec = nullptr;
    memcpyAsyncTaskInfo->src = nullptr;
    memcpyAsyncTaskInfo->destPtr = nullptr;
}

TEST_F(DavidTaskRecycleTest, AsyncDmaWqe2DProc_test)
{
    rtError_t error;
    rtStream_t streamHandle = nullptr;
    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    Device* device = stream->Device_();
    Driver* drv = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);

    TaskInfo taskInfo = {};
    SetupMemcpyAsyncTaskInfoForTest(&taskInfo, stream, drv);
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo.u.memcpyAsyncTaskInfo);
    memcpyAsyncTaskInfo->copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    memcpyAsyncTaskInfo->copyType = RT_MEMCPY_DIR_H2D;
    memcpyAsyncTaskInfo->ubDma.pi = 10;

    // case 1: ub flag return early - SetConnectUbFlag(false) makes IsDavidUbDma return false
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(false);
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);

    // case 2: drv returns error
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqe2D).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);

    // case 3: drv returns success
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqe2D).stubs().will(returnValue(RT_ERROR_NONE));
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);

    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(false);
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidTaskRecycleTest, AsyncDmaWqeBatchProc_test)
{
    rtError_t error;
    rtStream_t streamHandle = nullptr;
    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    Device* device = stream->Device_();
    Driver* drv = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);

    TaskInfo taskInfo = {};
    SetupMemcpyAsyncTaskInfoForTest(&taskInfo, stream, drv);
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo.u.memcpyAsyncTaskInfo);
    memcpyAsyncTaskInfo->copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH);
    memcpyAsyncTaskInfo->copyType = RT_MEMCPY_DIR_H2D;
    memcpyAsyncTaskInfo->ubDma.pi = 20;

    // case 1: ub flag return early - SetConnectUbFlag(false) makes IsDavidUbDma return false
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(false);
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);

    // case 2: drv returns error
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqeBatch).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);

    // case 3: drv returns success
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqeBatch).stubs().will(returnValue(RT_ERROR_NONE));
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);

    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(false);
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
