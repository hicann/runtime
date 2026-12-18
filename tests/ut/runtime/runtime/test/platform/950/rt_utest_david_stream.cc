/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <cstdio>
#include <stdlib.h>

#include <chrono>
#include <future>
#include <iostream>
#include <unistd.h>

#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include <chrono>
#include <future>
#include <thread>
#include <atomic>
#include <vector>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#define private public
#define protected public
#include "engine.hpp"
#include "aicpu_timeout_control.h"
#include "event.hpp"
#include "task_res.hpp"
#include "task.hpp"
#include "stars_david.hpp"
#include "task_recycle.hpp"
#include "stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "scheduler.hpp"
#include "runtime.hpp"
#include "raw_device.hpp"
#include "profiler.hpp"
#include "task_info.hpp"
#include "davinci_kernel_task.h"
#include "context.hpp"
#include "stream_david.hpp"
#include "cnt_notify_res.hpp"
#include "kernel_utils.hpp"
#include "task_david.hpp"
#include "task_res_da.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "stream_sqcq_manage.hpp"
#include "device/device_error_proc.hpp"
#include "logic_sq_manage.hpp"
#include "logic_sq.hpp"
#undef private
#undef protected
#include "uma_arg_loader.hpp"
#include "program.hpp"
#include "profiler.hpp"
#include "securec.h"
#include "api.hpp"
#include "npu_driver.hpp"
#include "task_submit.hpp"
#include "stream_c.hpp"
#include "aix_c.hpp"
#include "aicpu_c.hpp"
#include "thread_local_container.hpp"
#include "../../rt_utest_config_define.hpp"
#include "event_c.hpp"
#include "api_impl_david.hpp"
#include "api_error.hpp"
#include "rt_unwrap.h"
#include "stars_external_event_cond_isa_helper.hpp"
#include "fast_recover.hpp"

using namespace testing;
using namespace cce::runtime;

TEST(StreamSqCqManageTest, BindSqToStream_RejectsDuplicateStreamAndPreservesMappings)
{
    RawDevice device(0U);
    StreamSqCqManage manager(&device);
    ASSERT_EQ(manager.BindSqToStream(1U, 10U), RT_ERROR_NONE);

    EXPECT_EQ(manager.BindSqToStream(1U, 11U), RT_ERROR_STREAM_DUPLICATE);
    uint32_t sqId = UINT32_MAX;
    uint32_t streamId = UINT32_MAX;
    EXPECT_EQ(manager.GetSqId(1U, sqId), RT_ERROR_NONE);
    EXPECT_EQ(sqId, 10U);
    EXPECT_EQ(manager.GetStreamIdBySqId(10U, streamId), RT_ERROR_NONE);
    EXPECT_EQ(streamId, 1U);
    EXPECT_EQ(manager.BindSqToStream(2U, 11U), RT_ERROR_NONE);
}

TEST(StreamSqCqManageTest, BindSqToStream_RejectsDuplicateSqAndPreservesMappings)
{
    RawDevice device(0U);
    StreamSqCqManage manager(&device);
    ASSERT_EQ(manager.BindSqToStream(1U, 10U), RT_ERROR_NONE);

    EXPECT_EQ(manager.BindSqToStream(2U, 10U), RT_ERROR_STREAM_DUPLICATE);
    uint32_t sqId = UINT32_MAX;
    uint32_t streamId = UINT32_MAX;
    EXPECT_EQ(manager.GetSqId(1U, sqId), RT_ERROR_NONE);
    EXPECT_EQ(sqId, 10U);
    EXPECT_EQ(manager.GetStreamIdBySqId(10U, streamId), RT_ERROR_NONE);
    EXPECT_EQ(streamId, 1U);
    EXPECT_EQ(manager.BindSqToStream(2U, 11U), RT_ERROR_NONE);
}

extern int64_t g_device_driver_version_stub;
static rtChipType_t g_chipType;
timespec g_abort_clock_time = {0, 0};

static rtError_t MemCopySyncCopyStub(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    UNUSED(drv);
    UNUSED(kind);
    const errno_t ret = memcpy_s(dst, destMax, src, size);
    return (ret == EOK) ? RT_ERROR_NONE : RT_ERROR_SEC_HANDLE;
}

static Stream* g_tearDownTransitionStream = nullptr;
static uint32_t g_tearDownRunningStateCallCount = 0U;

static uint32_t TransitionToForceRecycleAfterInitialSubmit()
{
    if (g_tearDownRunningStateCallCount++ == 0U) {
        g_tearDownTransitionStream->SetStreamStatus(StreamStatus::ABNORMAL);
        return static_cast<uint32_t>(DEV_RUNNING_NORMAL);
    }
    return static_cast<uint32_t>(DEV_RUNNING_DOWN);
}

rtError_t TaskAbortByTypeTimeoutStub(Stream* stm, uint32_t& result, const uint32_t opType, const uint32_t targetId)
{
    (void)stm;
    (void)opType;
    (void)targetId;
    result = TS_SUCCESS;
    return RT_ERROR_NONE;
}

rtError_t QueryAbortStatusByTypeTimeoutStub(
    Stream* stm, uint32_t& status, const uint32_t opType, const uint32_t targetId)
{
    (void)stm;
    (void)opType;
    (void)targetId;
    status = DAVID_ABORT_INIT;
    return RT_ERROR_NONE;
}

int ClockGettimeAbortTimeoutStub(clockid_t clockId, struct timespec* tp)
{
    (void)clockId;
    if (tp == nullptr) {
        return -1;
    }
    tp->tv_sec = g_abort_clock_time.tv_sec;
    tp->tv_nsec = g_abort_clock_time.tv_nsec;
    if (g_abort_clock_time.tv_sec == 0) {
        g_abort_clock_time.tv_sec = 61;
    }
    return 0;
}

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

class DavidStreamTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        std::cout << "DavidStreamTest SetUP" << std::endl;
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(true);
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtInstance->SetConnectUbFlag(false);
        std::cout << "DavidStreamTest start" << std::endl;
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        rtInstance->SetDisableThread(false);
        rtInstance->SetConnectUbFlag(false);
        std::cout << "DavidStreamTest end" << std::endl;
    }

    virtual void SetUp()
    {
        GlobalMockObject::reset();
        int64_t hardwareVersion = ((ARCH_V100 << 16) | (CHIP_DAVID << 8) | (VER_NA));
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevInfo)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hardwareVersion, sizeof(hardwareVersion)))
            .will(returnValue(RT_ERROR_NONE));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));

        MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));

        MOCKER_CPP_VIRTUAL(driver, &Driver::StreamUnBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));

        bool enable = false;
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqEnable)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
            .will(returnValue(RT_ERROR_NONE));

        MOCKER_CPP_VIRTUAL(driver, &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER(AicpuTimeoutControl::CheckKernelSupported).stubs().will(returnValue(RT_ERROR_NONE));
        rtSetDevice(0);

        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);

        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        device_->SetChipType(CHIP_DAVID);
        engine_ = ((RawDevice*)device_)->engine_;

        rtError_t res = rtStreamCreate(&streamHandle_, 0);
        EXPECT_EQ(res, RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);

        stream_->SetSqMemAttr(false);

        for (uint32_t i = 0; i < sizeof(binary_) / sizeof(uint32_t); i++) {
            binary_[i] = i;
        }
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

    void VerifyPersistentTaskSqeSnapshot(
        const tsTaskType_t taskType, const uint8_t initialSqeNum, const uint8_t expectedSqeNum)
    {
        DavidStream* const stream = static_cast<DavidStream*>(stream_);
        uint16_t posToTaskIdMap[8] = {};
        uint8_t sqeBuffer[SQE_SIZE_PER_TASK_MAX] = {};
        uint16_t* const oldPosToTaskIdMap = stream->posToTaskIdMap_;
        const uint32_t oldPosToTaskIdMapSize = stream->posToTaskIdMapSize_;
        uint8_t* const oldSqeBuffer = stream->sqeBuffer_;
        const uint32_t oldSqeBufferSize = stream->sqeBufferSize_;
        const uint64_t oldSqBaseAddr = stream->GetSqBaseAddr();
        const ScopeGuard restoreStreamBuffers([&]() {
            stream->posToTaskIdMap_ = oldPosToTaskIdMap;
            stream->posToTaskIdMapSize_ = oldPosToTaskIdMapSize;
            stream->sqeBuffer_ = oldSqeBuffer;
            stream->sqeBufferSize_ = oldSqeBufferSize;
            stream->SetSqBaseAddr(oldSqBaseAddr);
        });
        stream->posToTaskIdMap_ = posToTaskIdMap;
        stream->posToTaskIdMapSize_ = sizeof(posToTaskIdMap) / sizeof(posToTaskIdMap[0]);
        stream->sqeBuffer_ = sqeBuffer;
        stream->sqeBufferSize_ = sizeof(sqeBuffer);
        stream->SetSqBaseAddr(0ULL);

        TaskInfo& task = persistentTask_;
        InitByStream(&task, stream);
        task.id = 1U;
        task.type = taskType;
        task.typeName = "PERSISTENT_TASK";
        task.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP);
        task.sqeNum = initialSqeNum;
        if (taskType == TS_TASK_TYPE_MULTIPLE_TASK) {
            task.u.davinciMultiTaskInfo.sqeNum = initialSqeNum;
        }
        stream->delayRecycleTaskid_.push_back(task.id);

        MOCKER_CPP(&TaskFactory::GetTask).expects(once()).will(returnValue(&task));
        MOCKER_CPP_VIRTUAL(static_cast<Stream*>(stream), &Stream::HandleTaskDefault)
            .expects(once())
            .will(returnValue(RT_ERROR_NONE));

        ASSERT_EQ(stream->UpdateAllPersistentTask(), RT_ERROR_NONE);
        EXPECT_EQ(task.sqeNum, expectedSqeNum);
    }

public:
    Device* device_ = nullptr;
    Stream* stream_ = nullptr;
    Engine* engine_ = nullptr;
    TaskInfo persistentTask_ = {};
    rtStream_t streamHandle_ = 0;
    static char function_;
    static uint32_t binary_[32];
};

char DavidStreamTest::function_ = 'a';
uint32_t DavidStreamTest::binary_[32] = {};

TEST(DavidStreamErrorMessageTest, reset_david_stream_construct_clears_error_messages_while_holding_lock)
{
    DavidStream stream(nullptr, 0U, 0U, nullptr);
    stream.ReportErrorMessage(1U, "error");

    std::unique_lock<std::mutex> lock(stream.errorMsgLock_);
    std::promise<void> started;
    std::future<void> startedFuture = started.get_future();
    std::future<void> resetFuture = std::async(std::launch::async, [&stream, &started]() {
        started.set_value();
        stream.ResetDavidStreamConstruct();
    });
    startedFuture.wait();

    EXPECT_EQ(resetFuture.wait_for(std::chrono::milliseconds(100)), std::future_status::timeout);
    lock.unlock();
    EXPECT_EQ(resetFuture.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    resetFuture.get();
    EXPECT_TRUE(stream.errorMsg_.empty());
}

TEST(DavidStreamFailureModeTest, ResetDavidStreamConstructRestoresFailureModeAfterAbort)
{
    DavidStream stream(nullptr, 0U, 0U, nullptr);
    for (const uint64_t mode : {CONTINUE_ON_FAILURE, STOP_ON_FAILURE}) {
        stream.SetMode(mode);
        stream.SetFailureMode(ABORT_ON_FAILURE);
        EXPECT_EQ(stream.GetFailureMode(), ABORT_ON_FAILURE);
        stream.SetStopped(true);
        stream.ResetDavidStreamConstruct();
        EXPECT_EQ(stream.GetFailureMode(), mode);
        EXPECT_FALSE(stream.IsStopped());
    }
}

TEST_F(DavidStreamTest, UpdateErrorUsesPairedSourceStreamAndPosition)
{
    LogicSqManage* const manager = device_->GetLogicSqManage();
    ASSERT_NE(manager, nullptr);
    LogicSq* logicSq = nullptr;
    ASSERT_EQ(manager->CreateLogicSq(logicSq), RT_ERROR_NONE);
    const ScopeGuard logicSqGuard([&]() { manager->FreeLogicSq(logicSq->Id_()); });
    constexpr uint16_t rtsqId = 200U;
    constexpr uint16_t hwPos = 17U;
    constexpr uint16_t sourcePos = 11U;
    ASSERT_EQ(manager->BindRtsqToLogicSq(rtsqId, logicSq->Id_()), RT_ERROR_NONE);
    const ScopeGuard bindingGuard([&]() { manager->UnbindRtsqFromLogicSq(rtsqId); });
    logicSq->SetHwPosMapping(hwPos, static_cast<uint32_t>(stream_->Id_()), sourcePos);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .expects(exactly(6))
        .with(mockcpp::any(), mockcpp::any(), eq(static_cast<uint32_t>(rtsqId)), outBound(hwPos), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    uint32_t streamId = UINT32_MAX;
    EXPECT_EQ(device_->GetStreamSqCqManage()->GetStreamIdBySqId(rtsqId, streamId), RT_ERROR_NONE);
    EXPECT_EQ(streamId, stream_->Id_());

    DeviceErrorProc errorProc(device_);
    RingBufferElementInfo element = {};
    element.sqId = rtsqId;
    StarsDeviceErrorInfo info = {};
    auto& comm = info.u.davidCoreErrorInfo.comm;
    for (const auto errorType : {AICORE_ERROR, AIVECTOR_ERROR}) {
        element.errorType = errorType;
        for (const uint16_t oldStreamId :
             {static_cast<uint16_t>(UINT16_MAX), static_cast<uint16_t>(stream_->Id_() + 1)}) {
            comm.streamId = oldStreamId;
            comm.taskId = hwPos;
            errorProc.UpdateDeviceErrorInfo(&element, &info);
            EXPECT_EQ(comm.streamId, oldStreamId == UINT16_MAX ? stream_->Id_() : oldStreamId);
            EXPECT_EQ(comm.taskId, sourcePos);
        }
    }

    logicSq->hwPosToTask_.erase(hwPos);
    comm.streamId = UINT16_MAX;
    comm.taskId = hwPos;
    errorProc.UpdateDeviceErrorInfo(&element, &info);
    EXPECT_EQ(comm.streamId, UINT16_MAX);
    EXPECT_EQ(comm.taskId, hwPos);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(DavidStreamTest, UpdateCoreErrorPreservesPositionWithoutLogicSq)
{
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead).expects(never());
    uint32_t streamId = UINT32_MAX;
    uint32_t pos = 17U;
    EXPECT_EQ(
        device_->GetStreamSqCqManage()->GetStreamIdAndPosByFaultSqId(stream_->GetSqId(), streamId, pos), RT_ERROR_NONE);
    EXPECT_EQ(streamId, stream_->Id_());
    EXPECT_EQ(pos, UINT32_MAX);
    DeviceErrorProc errorProc(device_);
    RingBufferElementInfo element = {};
    element.errorType = AICORE_ERROR;
    element.sqId = static_cast<uint16_t>(stream_->GetSqId());
    StarsDeviceErrorInfo info = {};
    auto& comm = info.u.davidCoreErrorInfo.comm;
    comm.streamId = UINT16_MAX;
    comm.taskId = 17U;
    errorProc.UpdateDeviceErrorInfo(&element, &info);
    EXPECT_EQ(comm.streamId, stream_->Id_());
    EXPECT_EQ(comm.taskId, 17U);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST(ErrorInfoUpdateHookTest, SourcePositionIsWrittenToExistingPayloadLayouts)
{
    std::map<uint64_t, DeviceErrorProc::ErrorInfoUpdateProc> hooks;
    UpdateDeviceErrorInfoHookFunc(hooks);
    constexpr uint32_t streamId = 23U;
    constexpr uint32_t sourcePos = 11U;
    StarsDeviceErrorInfo info = {};
    info.u.coreErrorInfo.comm.streamId = UINT16_MAX;
    hooks.at(AICORE_ERROR)(&info, streamId, sourcePos);
    EXPECT_EQ(info.u.coreErrorInfo.comm.streamId, streamId);
    EXPECT_EQ(info.u.coreErrorInfo.comm.taskId, sourcePos);

    info = {};
    info.u.dvppErrorInfo.streamId = UINT16_MAX;
    hooks.at(DVPP_ERROR)(&info, streamId, sourcePos);
    EXPECT_EQ(info.u.dvppErrorInfo.streamId, streamId);
    EXPECT_EQ(info.u.dvppErrorInfo.taskId, sourcePos);

    info = {};
    info.u.sqeErrorInfo.streamId = UINT16_MAX;
    info.u.sqeErrorInfo.sqHead = 17U;
    hooks.at(SQE_ERROR)(&info, streamId, sourcePos);
    EXPECT_EQ(info.u.sqeErrorInfo.streamId, streamId);
    EXPECT_EQ(info.u.sqeErrorInfo.taskId, sourcePos);
    EXPECT_EQ(info.u.sqeErrorInfo.sqHead, 17U);

    info = {};
    info.u.timeoutErrorInfo.streamId = UINT16_MAX;
    hooks.at(WAIT_TIMEOUT_ERROR)(&info, streamId, sourcePos);
    EXPECT_EQ(info.u.timeoutErrorInfo.streamId, streamId);
    EXPECT_EQ(info.u.timeoutErrorInfo.taskId, sourcePos);

    info = {};
    info.u.aicpuErrorInfo.comm.streamId = UINT16_MAX;
    info.u.aicpuErrorInfo.aicpu.rspErrorInfo.streamId = UINT16_MAX;
    info.u.aicpuErrorInfo.comm.type = AICPU_ERROR;
    hooks.at(AICPU_ERROR)(&info, streamId, sourcePos);
    EXPECT_EQ(info.u.aicpuErrorInfo.comm.streamId, streamId);
    EXPECT_EQ(info.u.aicpuErrorInfo.comm.taskId, sourcePos);
    EXPECT_EQ(info.u.aicpuErrorInfo.aicpu.rspErrorInfo.streamId, streamId);
    EXPECT_EQ(info.u.aicpuErrorInfo.aicpu.rspErrorInfo.taskId, sourcePos);

    info = {};
    info.u.fusionKernelErrorInfo.comm.streamId = UINT16_MAX;
    info.u.fusionKernelErrorInfo.aicInfo.comm.streamId = UINT16_MAX;
    info.u.fusionKernelErrorInfo.aicError = 1U;
    hooks.at(FUSION_KERNEL_ERROR)(&info, streamId, sourcePos);
    EXPECT_EQ(info.u.fusionKernelErrorInfo.comm.streamId, streamId);
    EXPECT_EQ(info.u.fusionKernelErrorInfo.comm.taskId, sourcePos);
    EXPECT_EQ(info.u.fusionKernelErrorInfo.aicInfo.comm.streamId, streamId);
    EXPECT_EQ(info.u.fusionKernelErrorInfo.aicInfo.comm.taskId, sourcePos);
}

TEST_F(DavidStreamTest, Apply_CntValue)
{
    DavidStream* stream = (DavidStream*)stream_;
    uint32_t cntValue = 0U;
    // 未申请计数通知资源：ApplyCntValue 返回非法值
    rtError_t res = stream->ApplyCntValue(cntValue);
    EXPECT_EQ(res, RT_ERROR_INVALID_VALUE);
    // 申请后返回驱动分配的 notify id，并绑定流级计数通知资源
    int32_t cntNotifyId = INVALID_EVENT_ID;
    res = stream->ApplyCntNotifyId(cntNotifyId);
    EXPECT_EQ(res, RT_ERROR_NONE);
    EXPECT_NE(cntNotifyId, INVALID_EVENT_ID); // 驱动分配成功，出参为有效 notify id
    ASSERT_NE(stream->cntNotifyRes_, nullptr);
    EXPECT_EQ(cntNotifyId, static_cast<int32_t>(stream->cntNotifyRes_->GetNotifyId()));
    // 版本号未达阈值：ApplyCntValue 正常累加版本号
    EXPECT_EQ(stream->IsCntNotifyReachThreshold(), false);
    res = stream->ApplyCntValue(cntValue);
    EXPECT_EQ(res, RT_ERROR_NONE);
    // 版本号达到阈值：计数继续累加并达到阈值
    stream->recordVersion_.Set(COUNT_NOTIFY_STATIC_THRESHOLD);
    res = stream->ApplyCntValue(cntValue);
    EXPECT_EQ(res, RT_ERROR_NONE);
    EXPECT_EQ(cntValue, COUNT_NOTIFY_STATIC_THRESHOLD + 1U);
    EXPECT_EQ(stream->IsCntNotifyReachThreshold(), true);
}

TEST_F(DavidStreamTest, ApplyCntNotifyId_abnormal)
{
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::NotifyIdAlloc).stubs().will(returnValue(1));
    DavidStream* stream = (DavidStream*)stream_;
    stream->cntNotifyRes_ = nullptr;
    int32_t cntNotifyId;
    rtError_t res = stream->ApplyCntNotifyId(cntNotifyId);
    EXPECT_NE(res, RT_ERROR_NONE);
    EXPECT_EQ(stream->cntNotifyRes_, nullptr);
}

TEST_F(DavidStreamTest, ApplyCntNotifyId_no_notify_resource)
{
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::NotifyIdAlloc)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_NO_NOTIFY_RESOURCES));
    DavidStream* stream = (DavidStream*)stream_;
    stream->cntNotifyRes_ = nullptr;
    int32_t cntNotifyId;
    const rtError_t res = stream->ApplyCntNotifyId(cntNotifyId);
    EXPECT_EQ(res, RT_ERROR_DRV_NO_NOTIFY_RESOURCES);
    EXPECT_EQ(stream->cntNotifyRes_, nullptr);
}

TEST_F(DavidStreamTest, StarsShowDfx)
{
    DavidStream* stream = (DavidStream*)stream_;
    stream->publicQueueHead_ = 0U;
    stream->publicQueueTail_ = 0U;
    stream->StarsShowPublicQueueDfxInfo();
    stream->publicQueueHead_ = 20U;
    stream->publicQueueTail_ = 40U;
    stream->StarsShowPublicQueueDfxInfo();
    stream->StarsShowStmDfxInfo();

    TaskInfo taskInfo = {};
    TaskInfo* task = &taskInfo;

    InitByStream(task, stream_);
    AicpuTaskInit(task, 1, 0);

    task->u.aicpuTaskInfo.aicpuKernelType = static_cast<uint32_t>(TS_AICPU_KERNEL_AICPU);
    stream->StarsAddTaskToStream(task, 1);

    uint64_t beginCnt = 0ULL;
    uint64_t endCnt = 0ULL;
    uint16_t checkCount = 0U;
    stream->StarsStmDfxCheck(beginCnt, endCnt, checkCount);
    EXPECT_NE(beginCnt, 0ULL);

    stream->StarsStmDfxCheck(beginCnt, endCnt, checkCount);
    EXPECT_NE(endCnt, 0ULL);
}

TEST_F(DavidStreamTest, PrintStmDfxAndCheckDevice_normal)
{
    uint64_t beginCnt = 0ULL;
    uint64_t endCnt = 0ULL;
    uint16_t checkCount = 0U;
    DavidStream* stream = (DavidStream*)stream_;
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState).stubs().will(returnValue((uint32_t)DEV_RUNNING_NORMAL));
    rtError_t res = stream->PrintStmDfxAndCheckDevice(beginCnt, endCnt, checkCount, 1000U);
    EXPECT_EQ(res, RT_ERROR_NONE);
    res = stream->PrintStmDfxAndCheckDevice(beginCnt, endCnt, checkCount, 1);
    EXPECT_EQ(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, CreateStreamTaskRes)
{
    DavidStream* stream = new DavidStream(device_, 0, 0, nullptr);
    TaskResManageDavid* task = new (std::nothrow) TaskResManageDavid();
    MOCKER_CPP_VIRTUAL(task, &TaskResManageDavid::CreateTaskRes).stubs().will(returnValue(false));
    rtError_t res = stream->CreateStreamTaskRes();
    EXPECT_NE(res, RT_ERROR_NONE);
    delete stream;
    delete task;
}

TEST_F(DavidStreamTest, AbortStreamTearDown)
{
    DavidStream* stream = new DavidStream(device_, 0, 0, nullptr);
    TaskResManageDavid* task = new (std::nothrow) TaskResManageDavid();
    MOCKER_CPP_VIRTUAL(task, &TaskResManageDavid::CreateTaskRes).stubs().will(returnValue(false));
    device_->SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    rtError_t res = stream->CreateStreamTaskRes();
    EXPECT_NE(res, RT_ERROR_NONE);
    delete stream;
    delete task;
    device_->SetDeviceStatus(RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, PrintStmDfxAndCheckDevice_abnormal)
{
    uint64_t beginCnt = 0ULL;
    uint64_t endCnt = 0ULL;
    uint16_t checkCount = 0U;
    DavidStream* stream = (DavidStream*)stream_;
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState).stubs().will(returnValue((uint32_t)DEV_RUNNING_DOWN));
    rtError_t res = stream->PrintStmDfxAndCheckDevice(beginCnt, endCnt, checkCount, 1000U);
    EXPECT_EQ(res, RT_ERROR_DRV_ERR);
}

TEST_F(DavidStreamTest, setup_checkgroup)
{
    DavidStream* stream = new DavidStream(device_, 0, 0, nullptr);
    MOCKER_CPP(&Stream::CheckGroup).stubs().will(returnValue(1));
    rtError_t res = stream->Setup();
    EXPECT_NE(res, RT_ERROR_NONE);
    delete stream;
}

TEST_F(DavidStreamTest, setup_forbidden)
{
    DavidStream* stream = new DavidStream(device_, 0, RT_STREAM_FORBIDDEN_DEFAULT, nullptr);
    MOCKER_CPP(&StreamSqCqManage::AllocDavidStreamSqCq).stubs().will(returnValue(1));
    rtError_t res = stream->Setup();
    EXPECT_EQ(res, RT_ERROR_NONE);
    delete stream;
}

TEST_F(DavidStreamTest, setup_persisit_alloc_sq_fail)
{
    rtStream_t stream = 0;
    MOCKER_CPP(&StreamSqCqManage::AllocDavidStreamSqCq).stubs().will(returnValue(1));
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_NE(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, setup_persisit_logic_alloc)
{
    rtStream_t stream = 0;
    MOCKER_CPP(&StreamSqCqManage::AllocLogicCq).stubs().will(returnValue(1));
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_NE(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, setup_persisit_modelexe)
{
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::GetSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(1));
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_NE(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, setup_persisit_modelexe_suc)
{
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::GetSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::MemCopySync).stubs().will(returnValue(0));
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(res, RT_ERROR_NONE);
    rtStreamDestroy(stream);
}

TEST_F(DavidStreamTest, auto_split_stream_destroy)
{
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::GetSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::MemCopySync).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(0));
    MOCKER_CPP(&SqAddrMemoryOrder::FreeSqAddr).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(res, RT_ERROR_NONE);
    Stream* realStream = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(realStream, nullptr);
    const uint32_t sqId = realStream->GetSqId();
    const uint32_t cqId = realStream->GetCqId();
    realStream->SetAutoSplitSq(true);
    AutoSplitSqContext* autoSplitCtx_ = new (std::nothrow) AutoSplitSqContext();
    autoSplitCtx_->curStreamSqeCount = 0U;
    realStream->SetIsSlaveStream(false);
    realStream->SetAutoSplitCtx(autoSplitCtx_);
    realStream->SetSqBaseAddr(100);
    realStream->streamSwitchInfo_ = new (std::nothrow) struct sq_switch_stream_info[1U]();
    Stream* stream2 = nullptr;
    realStream->Context_()->CreateAutoSplitSlaveStream(realStream, &stream2);
    autoSplitCtx_->slaveStreams.push_back((Stream*)stream2);
    uint32_t freedSqId = UINT32_MAX;
    uint32_t freedCqId = UINT32_MAX;
    MOCKER_CPP(&DeviceSqCqPool::FreeSqCqToDrv)
        .expects(exactly(2))
        .with(spy(freedSqId), spy(freedCqId))
        .will(returnValue(RT_ERROR_NONE));
    rtStreamDestroy(stream);
    EXPECT_EQ(freedSqId, sqId);
    EXPECT_EQ(freedCqId, cqId);
}

TEST_F(DavidStreamTest, auto_split_task_clean)
{
    void* mockSvmAddr = reinterpret_cast<void*>(0x1000);
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&mockSvmAddr), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(0));
    bool enable = false;
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::MemCopySync).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::MemSetSync).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(0));
    MOCKER_CPP(&Model::ModelUnBindTaskSubmit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemFree).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::StreamIdReservedFree).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::ReAllocResourceId).stubs().will(returnValue(0));
    SqAddrMemoryOrder* sqAddrMemoryManage = nullptr;
    MOCKER_CPP_VIRTUAL(device_, &Device::GetSqAddrMemoryManage).stubs().will(returnValue(sqAddrMemoryManage));
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(res, RT_ERROR_NONE);
    Stream* realStream = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(realStream, nullptr);
    realStream->SetAutoSplitSq(true);
    AutoSplitSqContext* autoSplitCtx_ = new (std::nothrow) AutoSplitSqContext();
    realStream->SetIsSlaveStream(false);
    realStream->SetAutoSplitCtx(autoSplitCtx_);
    realStream->SetSqBaseAddr(100);
    autoSplitCtx_->curStreamSqeCount = 0U;
    realStream->streamSwitchInfo_ = new (std::nothrow) struct sq_switch_stream_info[1U]();
    rtModel_t rtModel;
    rtError_t error = rtModelCreate(&rtModel, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // Task cleanup does not need the device-side bind command or its CQ report.
    MOCKER_CPP(&CtrlSQ::SendModelBindMsg)
        .expects(once())
        .with(eq(rt_ut::UnwrapOrNull<Model>(rtModel)), eq(realStream), eq(0U))
        .will(invoke(+[](CtrlSQ*, Model*, Stream* boundStream, const uint32_t) {
            boundStream->SetIsTsBind(true);
            return RT_ERROR_NONE;
        }));
    error = rtModelBindStream(rtModel, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream2 = nullptr;
    realStream->Context_()->CreateAutoSplitSlaveStream(realStream, &stream2);
    autoSplitCtx_->slaveStreams.push_back((Stream*)stream2);
    MOCKER_CPP_VIRTUAL(realStream->Context_(), &Context::TearDownStream).stubs().will(returnValue(0));
    error = static_cast<DavidStream*>(realStream)->StreamTaskClean();
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(rtModelUnbindStream(rtModel, stream), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(rtModel), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, ModelTaskCleanAllowsNullModel)
{
    DavidStream* const davidStream = static_cast<DavidStream*>(stream_);
    davidStream->SetModel(nullptr);
    davidStream->isModelComplete = true;

    davidStream->ModelTaskClean();

    EXPECT_FALSE(davidStream->isModelComplete);
    EXPECT_EQ(davidStream->Model_(), nullptr);
}

TEST_F(DavidStreamTest, setup_aicpu)
{
    DavidStream* stream = new DavidStream(device_, 0, RT_STREAM_AICPU, nullptr);
    rtError_t res = stream->Setup();
    EXPECT_EQ(res, RT_ERROR_NONE);
    delete stream;
}

TEST_F(DavidStreamTest, setup_flow)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_OVERFLOW);
    EXPECT_EQ(res, RT_ERROR_NONE);
    rtStreamDestroy(stream);
}

TEST_F(DavidStreamTest, setup_normal_delete)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(0));
    (rt_ut::UnwrapOrNull<Stream>(stream))->GetDvppRRTaskAddr();
    (rt_ut::UnwrapOrNull<Stream>(stream))->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_USER);
    rtStreamDestroy(stream);
}

TEST_F(DavidStreamTest, setup_normal_modelexe)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    (rt_ut::UnwrapOrNull<Stream>(stream))->GetDvppRRTaskAddr();
    (rt_ut::UnwrapOrNull<Stream>(stream))->SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_USER);
    rtStreamDestroy(stream);
}

TEST_F(DavidStreamTest, get_dvpp_rr_task_addr_alloc_fail)
{
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(stream_->GetDvppRRTaskAddr(), nullptr);
}

TEST_F(DavidStreamTest, setup_cnt_free_fail)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    DavidStream* davidStream = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(stream));
    davidStream->cntNotifyRes_ = nullptr;
    int32_t cntNotifyId;
    res = davidStream->ApplyCntNotifyId(cntNotifyId);
    EXPECT_EQ(res, RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::NotifyIdFree).stubs().will(returnValue(1));
    rtStreamDestroy(stream);
}

TEST_F(DavidStreamTest, public_queue)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    DavidStream* davidStream = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(stream));
    (rt_ut::UnwrapOrNull<Stream>(stream))->taskPublicBuffSize_ = 0U;
    res = davidStream->DavidUpdatePublicQueue();
    EXPECT_NE(res, RT_ERROR_NONE);
    (rt_ut::UnwrapOrNull<Stream>(stream))->taskPublicBuffSize_ = 4096U;
    res = davidStream->DavidUpdatePublicQueue();
    EXPECT_NE(res, RT_ERROR_NONE);
    davidStream->publicQueueHead_ = 0;
    davidStream->publicQueueTail_ = 1;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));
    taskResMang->taskResATail_.Set(10);
    (rt_ut::UnwrapOrNull<Stream>(stream))->taskPublicBuff_[0] = 6;
    uint16_t endRecyclePos = 5;
    uint16_t delTaskPos;
    res = davidStream->StarsGetPublicTaskHead(nullptr, false, endRecyclePos, &delTaskPos);
    EXPECT_NE(res, RT_ERROR_NONE);
    endRecyclePos = 15;
    (rt_ut::UnwrapOrNull<Stream>(stream))->taskPublicBuff_[0] = 11;
    res = davidStream->StarsGetPublicTaskHead(nullptr, false, endRecyclePos, &delTaskPos);
    EXPECT_EQ(res, RT_ERROR_NONE);
    (rt_ut::UnwrapOrNull<Stream>(stream))->taskPublicBuff_[0] = 5;
    res = davidStream->StarsGetPublicTaskHead(nullptr, false, endRecyclePos, &delTaskPos);
    EXPECT_NE(res, RT_ERROR_NONE);
    endRecyclePos = 10;
    res = davidStream->StarsGetPublicTaskHead(nullptr, false, endRecyclePos, &delTaskPos);
    EXPECT_NE(res, RT_ERROR_NONE);
    taskResMang->taskResATail_.Set(0);
    rtStreamDestroy(stream);
}
TEST_F(DavidStreamTest, npu_driver_sw_success)
{
    NpuDriver* driver = (NpuDriver*)device_->Driver_();
    uint32_t version;
    size_t ackCount = sizeof(ts_ctrl_msg_body_t);
    MOCKER(halTsdrvCtl)
        .stubs()
        .with(
            mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            outBoundP(&ackCount, sizeof(ackCount)))
        .will(returnValue(DRV_ERROR_NONE));
    rtError_t res = driver->GetTsfwVersion(0, 0, version);
    EXPECT_EQ(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, npu_driver_sw_fail)
{
    NpuDriver* driver = (NpuDriver*)device_->Driver_();
    uint32_t version;
    MOCKER(halTsdrvCtl).stubs().will(returnValue(1));
    rtError_t res = driver->GetTsfwVersion(0, 0, version);
    EXPECT_NE(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, npu_driver_invalid_ack_size)
{
    NpuDriver* driver = (NpuDriver*)device_->Driver_();
    uint64_t addr = 0ULL;
    uint32_t version = 0U;
    size_t wrongAckCount = 0U;
    MOCKER(halTsdrvCtl)
        .stubs()
        .with(
            mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            outBoundP(&wrongAckCount, sizeof(wrongAckCount)))
        .will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(driver->GetStarsInfo(0U, 0U, addr), RT_ERROR_DRV_ERR);
    EXPECT_EQ(driver->GetTsfwVersion(0U, 0U, version), RT_ERROR_DRV_ERR);
}

TEST_F(DavidStreamTest, npu_driver_create_async_dma_wqe_pcie_not_supported)
{
    NpuDriver* driver = (NpuDriver*)device_->Driver_();
    AsyncDmaWqeInputInfo input = {};
    AsyncDmaWqeOutputInfo output = {};

    EXPECT_EQ(driver->CreateAsyncDmaWqe(0U, input, &output, false, false), RT_ERROR_INVALID_VALUE);
}

class NpuDriverResCoverageTest : public testing::Test {
protected:
    void TearDown() override { GlobalMockObject::reset(); }
};

TEST_F(NpuDriverResCoverageTest, npu_driver_info_by_buff_error_branches)
{
    RtHbmRasInfo rasInfo = {};
    rtMemUceInfo uceInfo = {};
    uint64_t value = 0ULL;
    int32_t size = static_cast<int32_t>(sizeof(value));

    MOCKER(halGetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(NpuDriver::GetRasSyscnt(0U, &rasInfo), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(NpuDriver::GetMemUceInfo(0U, &uceInfo), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(
        NpuDriver::GetDeviceInfoByBuff(0U, MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION, &value, &size), RT_ERROR_DRV_INPUT);
}

TEST_F(DavidStreamTest, ResClear_01)
{
    DavidStream* stream = new DavidStream(device_, 0, RT_STREAM_AICPU, nullptr);
    rtError_t ret = stream->Setup();
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::NotifyIdFree).stubs().will(returnValue(0));

    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .stubs()
        .will(returnValue((uint32_t)DEV_RUNNING_NORMAL))
        .then(returnValue((uint32_t)DEV_RUNNING_DOWN));

    stream->pendingNum_.Set(1);
    stream->cntNotifyRes_ = new (std::nothrow) CntNotifyRes(device_, 0U, 1U);
    ASSERT_NE(stream->cntNotifyRes_, nullptr);
    stream->cntNotifyRes_->Acquire(); // owner 引用，模拟已申请计数通知资源

    rtError_t error = stream->ResClear();
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete stream;
}

TEST_F(DavidStreamTest, ResClearSeparateSendAndRecycle)
{
    DavidStream* stream = new DavidStream(device_, 0, RT_STREAM_AICPU, nullptr);
    rtError_t ret = stream->Setup();
    EXPECT_EQ(ret, RT_ERROR_NONE);

    auto* taskResMang = dynamic_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskResMang, nullptr);
    taskResMang->taskResATail_.Set(1U);

    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .stubs()
        .will(returnValue((uint32_t)DEV_RUNNING_NORMAL))
        .then(returnValue((uint32_t)DEV_RUNNING_DOWN));
    MOCKER(RecycleTaskBySqHeadForRecycleThread).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = stream->ResClear();
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    delete stream;
}

TEST_F(DavidStreamTest, DavidrtStreamTaskAbort_01)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    DavidStream* davidStream = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(stream));

    MOCKER_CPP(&Context::IsStreamAbortSupported).stubs().will(returnValue(true));

    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE));
    g_abort_clock_time = {0, 0};
    MOCKER(clock_gettime).stubs().will(invoke(ClockGettimeAbortTimeoutStub));
    MOCKER_CPP_VIRTUAL(static_cast<Stream*>(davidStream), &Stream::TaskAbortByType)
        .stubs()
        .will(invoke(TaskAbortByTypeTimeoutStub));
    MOCKER_CPP_VIRTUAL(static_cast<Stream*>(davidStream), &Stream::QueryAbortStatusByType)
        .stubs()
        .will(invoke(QueryAbortStatusByTypeTimeoutStub));
    rtError_t error = davidStream->StreamAbort();
    EXPECT_EQ(error, RT_ERROR_WAIT_TIMEOUT);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

uint32_t gabort_times = 0U;
uint32_t gquery_times = 0U;
rtError_t TaskAbortByTypeByTimes(
    NpuDriver* drv, const uint32_t deviceId, const uint32_t tsId, const uint32_t opType, const uint32_t targetId,
    uint32_t& result)
{
    if (gabort_times == 0U) {
        result = 0x115;
    } else if (gabort_times == 1U) {
        result = 0U;
    }
    gabort_times++;
    return RT_ERROR_NONE;
}

rtError_t QueryAbortStatusByTypeByTimes(
    NpuDriver* drv, const uint32_t deviceId, const uint32_t tsId, const uint32_t queryType, const uint32_t targetId,
    uint32_t& status)
{
    if (gquery_times == 0U) {
        status = 1;
    } else if (gquery_times == 1U) {
        status = 5U;
    } else if (gquery_times == 2U) {
        status = 6U;
    }
    gquery_times++;
    return RT_ERROR_NONE;
}

TEST_F(DavidStreamTest, DavidrtStreamStop_01)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    DavidStream* davidStream = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(stream));

    davidStream->SetBindFlag(true);
    rtError_t error = rtsStreamStop(stream);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, DavidrtStreamStop_02)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    gabort_times = 0U;
    gquery_times = 0U;
    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE));

    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::TaskAbortByType).stubs().will(invoke(TaskAbortByTypeByTimes));

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::QueryAbortStatusByType).stubs().will(invoke(QueryAbortStatusByTypeByTimes));
    rtError_t error = rtsStreamStop(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, DavidrtStreamStop_03)
{
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    DavidStream* davidStream = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(stream));
    ApiImpl impl;
    ApiDecorator apiDecorator(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::StreamStop).expects(once()).will(returnValue(RT_ERROR_NONE));
    rtError_t error = apiDecorator.StreamStop(davidStream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, DavidrtStreamRecover_01)
{
    RawDevice* device = new RawDevice(0);

    device->Init();
    DavidStream* stream = new DavidStream(device, 0, 0, nullptr);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::RecoverAbortByType).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::QueryRecoverStatusByType).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = stream->StreamRecoverAbort();
    EXPECT_EQ(error, RT_ERROR_WAIT_TIMEOUT);
    MOCKER(ProcStreamRecordTask).stubs().will(returnValue(0));
    delete stream;
    delete device;
}

TEST_F(DavidStreamTest, DavidrtModelAbortByid)
{
    int32_t devId;
    rtError_t error;
    Context* ctx;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RefObject<Context*>* refObject = NULL;
    refObject = (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);
    ctx = refObject->GetVal();

    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::TaskAbortByType).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::QueryAbortStatusByType).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(ProcStreamRecordTask).stubs().will(returnValue(0));
    error = ctx->ModelAbortById(1);
    EXPECT_EQ(error, RT_ERROR_WAIT_TIMEOUT);

    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

TEST_F(DavidStreamTest, record_task_fail_0)
{
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(RT_ERROR_INVALID_VALUE), mockcpp::any(), mockcpp::any())
        .will(returnValue(static_cast<TaskInfo*>(nullptr)));
    rtError_t res = ((DavidStream*)stream_)->SubmitRecordTask(200);
    EXPECT_NE(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, maintence_task)
{
    rtDavidSqe_t sqe{};
    const uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    const ScopeGuard restoreSqAddr([&]() { stream_->SetSqBaseAddr(oldSqAddr); });
    stream_->SetSqBaseAddr(reinterpret_cast<uint64_t>(&sqe));
    auto* const taskResources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(taskResources, nullptr);
    ASSERT_EQ(taskResources->GetResHead(), 0U);
    ASSERT_EQ(taskResources->GetResTail(), 0U);

    // This case checks construction/submission. Complete and reclaim the real task locally.
    uint32_t submittedPos = UINT32_MAX;
    const ScopeGuard resetPostProcMock(
        []() { GlobalMockObject::reset(reinterpret_cast<const void*>(&SubmitTaskPostProc)); });
    const ScopeGuard reclaimTask([&]() {
        if (submittedPos != UINT32_MAX) {
            TaskInfo* const pendingTask = taskResources->GetTaskInfo(submittedPos);
            if (pendingTask != nullptr) {
                rtCqReport_t report{};
                report.streamId = static_cast<uint16_t>(pendingTask->taskSn);
                report.taskId = static_cast<uint16_t>(pendingTask->taskSn >> 16U);
                report.sqHead = static_cast<uint16_t>(submittedPos);
                bool finished = false;
                bool hasError = false;
                EXPECT_EQ(
                    ProcReport(
                        device_, static_cast<uint32_t>(stream_->Id_()), submittedPos, 1U, &report, finished, hasError),
                    RT_ERROR_NONE);
                EXPECT_TRUE(finished);
                EXPECT_FALSE(hasError);
            }
        }
        EXPECT_EQ(
            FinishedTaskReclaim(stream_, false, taskResources->GetResHead(), taskResources->GetResTail()),
            RT_ERROR_NONE);
        EXPECT_EQ(taskResources->GetPendingNum(), 0U);
    });
    MOCKER(SubmitTaskPostProc)
        .expects(once())
        .with(eq(stream_), spy(submittedPos), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(
        static_cast<DavidStream*>(stream_)->SubmitMaintenanceTask(MT_STREAM_RECYCLE_TASK, false, 0, 0U, false),
        RT_ERROR_NONE);
    TaskInfo* const task = taskResources->GetTaskInfo(submittedPos);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(task->stream, stream_);
    EXPECT_EQ(task->type, TS_TASK_TYPE_MAINTENANCE);
    EXPECT_EQ(task->u.maintenanceTaskInfo.mtType, MT_STREAM_RECYCLE_TASK);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.header.wrCqe, 1U);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, record_task_fail_1)
{
    MOCKER(ProcStreamRecordTask).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    rtError_t res = ((DavidStream*)stream_)->SubmitRecordTask(200);
    EXPECT_NE(res, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, SYNCHRONIZE_TEST_DAVID)
{
    int32_t devId;
    rtError_t error;
    Context* ctx;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RefObject<Context*>* refObject = NULL;
    refObject = (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);
    ctx = refObject->GetVal();

    bool ret = ctx->IsStreamNotSync(RT_STREAM_CP_PROCESS_USE);
    EXPECT_EQ(ret, true);
    ret = ctx->IsStreamNotSync(RT_STREAM_PERSISTENT);
    EXPECT_EQ(ret, true);
    ret = ctx->IsStreamNotSync(RT_STREAM_AICPU);
    EXPECT_EQ(ret, true);
    ret = ctx->IsStreamNotSync(RT_STREAM_DEFAULT);
    EXPECT_EQ(ret, false);

    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

TEST_F(DavidStreamTest, davidstream_IsReclaimAsync)
{
    rtError_t error;
    rtStream_t stream;
    rtContext_t ctx;
    TaskInfo tsk = {};
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    DavidStream* stream_var = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(stream));

    tsk.type = TS_TASK_TYPE_NOTIFY_WAIT;
    bool ret = stream_var->IsReclaimAsync(&tsk);
    EXPECT_EQ(ret, true);
    tsk.type = TS_TASK_TYPE_NOTIFY_RECORD;
    ret = stream_var->IsReclaimAsync(&tsk);
    EXPECT_EQ(ret, true);
    tsk.type = TS_TASK_TYPE_MODEL_EXECUTE;
    ret = stream_var->IsReclaimAsync(&tsk);
    EXPECT_EQ(ret, false);

    tsk.type = TS_TASK_TYPE_MEMCPY;
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    ret = stream_var->IsReclaimAsync(&tsk);
    EXPECT_EQ(ret, false);
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2H;
    ret = stream_var->IsReclaimAsync(&tsk);
    EXPECT_EQ(ret, false);
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    ret = stream_var->IsReclaimAsync(&tsk);
    EXPECT_EQ(ret, false);
    tsk.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    ret = stream_var->IsReclaimAsync(&tsk);
    EXPECT_EQ(ret, true);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, LogicCqFreeReusesReleasedId)
{
    halSqCqInputInfo input = {};
    input.type = DRV_LOGIC_TYPE;
    halSqCqOutputInfo output = {};
    ASSERT_EQ(halSqCqAllocate(0U, &input, &output), DRV_ERROR_NONE);
    const uint32_t cqId = output.cqId;
    ASSERT_NE(cqId, UINT32_MAX);

    halSqCqFreeInfo freeInfo = {};
    freeInfo.type = DRV_LOGIC_TYPE;
    freeInfo.cqId = cqId;
    ASSERT_EQ(halSqCqFree(0U, &freeInfo), DRV_ERROR_NONE);
    for (uint32_t i = 0U; i < 2048U; ++i) {
        ASSERT_EQ(halSqCqAllocate(0U, &input, &output), DRV_ERROR_NONE);
        ASSERT_EQ(output.cqId, cqId);
        ASSERT_EQ(halSqCqFree(0U, &freeInfo), DRV_ERROR_NONE);
    }
}

TEST_F(DavidStreamTest, TestCreateStreamAndGet)
{
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::GetSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::MemCopySync).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_CP_PROCESS_USE);
    EXPECT_EQ(res, RT_ERROR_NONE);
    res = rtStreamDestroy(stream);
    EXPECT_EQ(res, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, TestCreateAutoSplitStreamAndGet)
{
    MOCKER_CPP(&Stream::AllocExecutedTimesSvm).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::GetSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)device_->Driver_(), &NpuDriver::MemCopySync).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    rtStream_t stream = 0;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(res, RT_ERROR_NONE);
    res = rtStreamDestroy(stream);
    EXPECT_EQ(res, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, IsTaskExcuted_Test)
{
    DavidStream* stream = (DavidStream*)stream_;
    uint32_t executeEndTaskid = 10;
    uint32_t taskId = 5;
    bool result = stream->IsTaskExcuted(executeEndTaskid, taskId);
    EXPECT_EQ(result, true);
}

TEST_F(DavidStreamTest, SeparateSendAndRecycleError)
{
    DavidStream* stream = (DavidStream*)stream_;
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));

    rtError_t error = stream->ResClear();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, TestSeparateSendAndRecycle3)
{
    DavidStream* stream = (DavidStream*)stream_;
    rtError_t ret;
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    stream->SetBindFlag(false);
    stream->SetExecuteEndTaskId(0);
    ret = SubmitTaskPostProc(stream, 0, true, 100);

    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, GetTaskPosHead_taskResMangIsNull)
{
    DavidStream* stream = new DavidStream(device_, 0, 0, nullptr);
    uint32_t posHead = stream->GetTaskPosHead();
    EXPECT_EQ(posHead, 0U);
    delete stream;
}

TEST_F(DavidStreamTest, GetTaskPosTail_taskResMangIsNull)
{
    DavidStream* stream = new DavidStream(device_, 0, 0, nullptr);
    uint32_t posTail = stream->GetTaskPosTail();
    EXPECT_EQ(posTail, 0U);
    delete stream;
}

TEST_F(DavidStreamTest, QueryUsesDavidTaskResourceTail)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    ASSERT_TRUE(device_->IsStarsPlatform());
    ASSERT_TRUE(Runtime::Instance()->GetDisableThread());

    // Make the David resource tail differ from the base Stream tail.
    uint16_t hardwareHead = 1U;
    const uint16_t originalResourceTail = resources->GetResTail();
    const uint32_t originalStreamTail = stream_->taskPosTail_.Value();
    const ScopeGuard restoreTails([&]() {
        resources->taskResATail_.Set(originalResourceTail);
        stream_->taskPosTail_.Set(originalStreamTail);
    });
    resources->taskResATail_.Set(hardwareHead);
    stream_->taskPosTail_.Set(0U);

    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(stream_->GetSqId()), outBound(hardwareHead), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqTail).expects(never());
    EXPECT_EQ(stream_->Query(), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, QueryUsesHardwareTailForPersistentStream)
{
    ASSERT_TRUE(Runtime::Instance()->GetDisableThread());
    ASSERT_TRUE(device_->IsStarsPlatform());

    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqRegVirtualAddrBySqid).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t handle = nullptr;
    ASSERT_EQ(rtStreamCreateWithFlags(&handle, 0, RT_STREAM_PERSISTENT), RT_ERROR_NONE);
    ScopeGuard destroyStream([handle]() { EXPECT_EQ(rtStreamDestroy(handle), RT_ERROR_NONE); });
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(handle);
    ASSERT_NE(stream, nullptr);

    MOCKER_CPP_VIRTUAL(stream, &Stream::GetTaskPosTail).expects(never());
    uint16_t hardwareHead = 0U;
    uint16_t hardwareTail = 1U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(stream->GetSqId()), outBound(hardwareHead), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqTail)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), eq(stream->GetSqId()), outBound(hardwareTail))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(stream->Query(), RT_ERROR_STREAM_NOT_COMPLETE);

    // Destroy the stream before verify() clears the driver stubs used by teardown.
    destroyStream.ReleaseGuard();
    EXPECT_EQ(rtStreamDestroy(handle), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, WaitFinishDoesNotCompletePendingTargetWhileTailWraps)
{
    auto* stream = static_cast<DavidStream*>(stream_);
    TaskResManage* const originalResources = stream->taskResMang_;
    TaskResManageDavid resources;
    std::vector<TaskRes> storage(8U);
    resources.taskPoolNum_ = 8U;
    resources.taskRes_ = storage.data();
    resources.taskResAHead_.Set(3U);
    resources.taskResATail_.Set(7U);
    stream->taskResMang_ = &resources;
    ScopeGuard restoreResources([&]() { stream->taskResMang_ = originalResources; });

    EXPECT_FALSE(stream->IsWaitFinish(MAX_UINT16_NUM, 6U));
    std::atomic<bool> start{false};
    std::atomic<bool> done{false};
    bool recycled = false;
    rtError_t allocationError = RT_ERROR_NONE;
    uint32_t allocatedPos = MAX_UINT32_NUM;
    std::thread sender([&]() {
        while (!start.load()) {
            std::this_thread::yield();
        }
        // Complete only the prefix; target 6 must remain pending throughout.
        recycled = resources.RecycleTaskInfo(5U, 1U);
        TaskInfo* task = nullptr;
        allocationError = resources.AllocTaskInfoAndPos(4U, allocatedPos, &task);
        done.store(true);
    });
    start.store(true);
    bool prematurelyFinished = false;
    do {
        prematurelyFinished = stream->IsWaitFinish(MAX_UINT16_NUM, 6U) || prematurelyFinished;
    } while (!done.load());
    sender.join();

    EXPECT_FALSE(prematurelyFinished);
    EXPECT_TRUE(recycled);
    ASSERT_EQ(allocationError, RT_ERROR_NONE);
    EXPECT_EQ(allocatedPos, 7U);
    uint16_t head = 0U;
    uint16_t tail = 0U;
    resources.GetHeadTail(head, tail);
    EXPECT_EQ(head, 6U);
    EXPECT_EQ(tail, 3U);
    EXPECT_FALSE(stream->IsWaitFinish(MAX_UINT16_NUM, 6U));
    EXPECT_TRUE(stream->IsWaitFinish(MAX_UINT16_NUM, 4U));
    ASSERT_TRUE(resources.RecycleTaskInfo(6U, 1U));
    EXPECT_TRUE(stream->IsWaitFinish(MAX_UINT16_NUM, 6U));
    EXPECT_FALSE(stream->IsWaitFinish(MAX_UINT16_NUM, 0U));
    ASSERT_TRUE(resources.RecycleTaskInfo(7U, 4U));
    EXPECT_TRUE(resources.IsEmpty());
    EXPECT_TRUE(stream->IsWaitFinish(MAX_UINT16_NUM, 0U));
}

TEST_F(DavidStreamTest, SeparateSendAndRecycleError2)
{
    DavidStream* stream = (DavidStream*)stream_;
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));

    rtError_t error = stream->ResClear();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, TestSeparateSendAndRecycle4)
{
    DavidStream* stream = (DavidStream*)stream_;
    rtError_t ret;
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    stream->SetBindFlag(false);
    stream->SetExecuteEndTaskId(0);
    ret = SubmitTaskPostProc(stream, 0, true, 100);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, TestSyncDelayTime)
{
    DavidStream* stream = (DavidStream*)stream_;

    uint16_t finishedId = 10U;
    uint16_t taskId = 30U;
    bool isFinish = stream->SynchronizeDelayTime(finishedId, taskId);
    EXPECT_EQ(isFinish, false);

    finishedId = 25U;
    isFinish = stream->SynchronizeDelayTime(finishedId, taskId);
    EXPECT_EQ(isFinish, true);

    MOCKER_CPP_VIRTUAL((DavidStream*)stream, &DavidStream::IsTaskExcuted).stubs().will(returnValue(false));
    isFinish = stream->SynchronizeDelayTime(finishedId, taskId);
    EXPECT_EQ(isFinish, false);
}

TEST_F(DavidStreamTest, SynchronizeDelayTime_DistanceGte10)
{
    DavidStream* stream = (DavidStream*)stream_;
    TaskResManageDavid* taskResMng = dynamic_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskResMng, nullptr);

    taskResMng->taskPoolNum_ = 2049;

    uint16_t finishedId = 0;
    uint16_t taskId = 15;
    uint16_t sqHead = 0;

    bool result = stream->SynchronizeDelayTime(finishedId, taskId);
    EXPECT_EQ(result, false);
}

TEST_F(DavidStreamTest, SynchronizeDelayTime_IsTaskExcutedTrue)
{
    DavidStream* stream = (DavidStream*)stream_;
    TaskResManageDavid* taskResMng = dynamic_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskResMng, nullptr);

    taskResMng->taskPoolNum_ = 2049;

    uint16_t origHead, origTail;
    taskResMng->GetHeadTail(origHead, origTail);

    taskResMng->taskResAHead_.Set(10);
    taskResMng->taskResATail_.Set(2048);

    uint16_t finishedId = 0;
    uint16_t taskId = 5;
    uint16_t sqHead = 100;

    bool result = stream->SynchronizeDelayTime(finishedId, taskId);
    EXPECT_EQ(result, true);

    taskResMng->taskResAHead_.Set(origHead);
    taskResMng->taskResATail_.Set(origTail);
}

TEST_F(DavidStreamTest, SynchronizeDelayTime_WrapAround_IsTaskExcutedTrue)
{
    DavidStream* stream = (DavidStream*)stream_;
    TaskResManageDavid* taskResMng = dynamic_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskResMng, nullptr);

    taskResMng->taskPoolNum_ = 2049;

    uint16_t origHead, origTail;
    taskResMng->GetHeadTail(origHead, origTail);

    taskResMng->taskResAHead_.Set(2048);
    taskResMng->taskResATail_.Set(0);

    uint16_t finishedId = 2048;
    uint16_t taskId = 0;
    uint16_t sqHead = 100;

    bool result = stream->SynchronizeDelayTime(finishedId, taskId);
    EXPECT_EQ(result, true);

    taskResMng->taskResAHead_.Set(origHead);
    taskResMng->taskResATail_.Set(origTail);
}

TEST_F(DavidStreamTest, SynchronizeDelayTime_WrapAround_IsTaskExcutedFalse)
{
    DavidStream* stream = (DavidStream*)stream_;
    TaskResManageDavid* taskResMng = dynamic_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskResMng, nullptr);

    taskResMng->taskPoolNum_ = 2049;

    uint16_t origHead, origTail;
    taskResMng->GetHeadTail(origHead, origTail);

    taskResMng->taskResAHead_.Set(2048);
    taskResMng->taskResATail_.Set(5);

    uint16_t finishedId = 2048;
    uint16_t taskId = 0;
    uint16_t sqHead = 100;

    bool result = stream->SynchronizeDelayTime(finishedId, taskId);
    EXPECT_EQ(result, false);

    taskResMng->taskResAHead_.Set(origHead);
    taskResMng->taskResATail_.Set(origTail);
}

namespace {
uint16_t davidSyncHead = 0U;
uint32_t davidSyncQueries = 0U;
TaskResManageDavid* davidSyncTaskRes = nullptr;

rtError_t CompleteDavidSyncQuery(Stream*, uint16_t& sqHead, uint32_t& finishedId)
{
    if ((davidSyncQueries++ % 2U) == 0U) {
        sqHead = davidSyncHead;
        finishedId = MAX_UINT16_NUM;
    } else {
        davidSyncTaskRes->taskResAHead_.Set(1U);
        sqHead = 1U;
        finishedId = 0U;
    }
    return RT_ERROR_NONE;
}

} // namespace

TEST_F(DavidStreamTest, SynchronizeExecutedTaskPollingModesContinueAcrossResourceWrap)
{
    DavidStream* const stream = static_cast<DavidStream*>(stream_);
    Stream* const baseStream = stream;
    TaskResManageDavid* const taskRes = static_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    const uint16_t previousPoolNum = taskRes->taskPoolNum_;
    uint16_t previousHead = 0U;
    uint16_t previousTail = 0U;
    taskRes->GetHeadTail(previousHead, previousTail);
    const uint16_t previousExecuteEnd = stream->GetExecuteEndTaskId();
    ScopeGuard restoreState([=]() {
        davidSyncTaskRes = nullptr;
        taskRes->taskPoolNum_ = previousPoolNum;
        taskRes->taskResAHead_.Set(previousHead);
        taskRes->taskResATail_.Set(previousTail);
        stream->SetExecuteEndTaskId(previousExecuteEnd);
    });
    taskRes->taskPoolNum_ = 2049U;
    taskRes->taskResATail_.Set(5U);
    davidSyncHead = 2048U;
    davidSyncQueries = 0U;
    davidSyncTaskRes = taskRes;
    stream->SetExecuteEndTaskId(MAX_UINT16_NUM);
    MOCKER_CPP_VIRTUAL(baseStream, &Stream::GetFinishedTaskIdBySqHead)
        .expects(exactly(6))
        .will(invoke(CompleteDavidSyncQuery));

    for (uint32_t mode : {RT_DEVICE_SCHEDULE_AUTO, RT_DEVICE_SCHEDULE_SPIN, RT_DEVICE_SCHEDULE_YIELD}) {
        taskRes->taskResAHead_.Set(davidSyncHead);
        EXPECT_EQ(stream->SynchronizeExecutedTask(0U, mmGetTickCount(), 100, mode), RT_ERROR_NONE);
        EXPECT_EQ(davidSyncQueries % 2U, 0U);
    }
    GlobalMockObject::verify();
    davidSyncTaskRes = nullptr;
    taskRes->taskPoolNum_ = previousPoolNum;
    taskRes->taskResAHead_.Set(previousHead);
    taskRes->taskResATail_.Set(previousTail);
    stream->SetExecuteEndTaskId(previousExecuteEnd);
    restoreState.ReleaseGuard();
}

namespace {
bool davidRecycleConfirmedForTest = false;
}

TEST_F(DavidStreamTest, SynchronizeRealPollingSkipsRecycleForConfirmedTaskChecks)
{
    Stream* const stream = stream_;
    auto* const taskRes = static_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    uint16_t oldHead = 0U;
    uint16_t oldTail = 0U;
    taskRes->GetHeadTail(oldHead, oldTail);
    const uint16_t oldExecuteEnd = stream->GetExecuteEndTaskId();
    ScopeGuard restoreState([=]() {
        taskRes->taskResAHead_.Set(oldHead);
        taskRes->taskResATail_.Set(oldTail);
        stream->SetExecuteEndTaskId(oldExecuteEnd);
    });

    // 0: final IsTaskExcuted; 1: SQ head reaches tail; 2: early execution check.
    for (uint32_t path : {0U, 1U, 2U}) {
        SCOPED_TRACE(testing::Message() << "path=" << path);
        taskRes->taskResAHead_.Set(path == 2U ? 4U : 3U);
        taskRes->taskResATail_.Set(5U);
        stream->SetExecuteEndTaskId(path == 2U ? 3U : MAX_UINT16_NUM);
        if (path == 2U) {
            MOCKER_CPP_VIRTUAL(stream, &Stream::GetFinishedTaskIdBySqHead).expects(never());
        } else if (path == 1U) {
            MOCKER_CPP_VIRTUAL(stream, &Stream::GetFinishedTaskIdBySqHead)
                .expects(once())
                .will(invoke(+[](Stream*, uint16_t& sqHead, uint32_t& finishedId) -> rtError_t {
                    sqHead = 5U;
                    finishedId = 3U;
                    return RT_ERROR_NONE;
                }));
        } else {
            MOCKER_CPP_VIRTUAL(stream, &Stream::GetFinishedTaskIdBySqHead)
                .expects(once())
                .will(invoke(+[](Stream* stm, uint16_t& sqHead, uint32_t& finishedId) -> rtError_t {
                    static_cast<TaskResManageDavid*>(stm->taskResMang_)->taskResAHead_.Set(4U);
                    sqHead = 4U;
                    finishedId = 3U;
                    return RT_ERROR_NONE;
                }));
        }
        if (path != 1U) {
            MOCKER_CPP(&Stream::WaitConcernedTaskRecycled).expects(never());
        } else {
            MOCKER_CPP(&Stream::WaitConcernedTaskRecycled)
                .expects(once())
                .with(eq(static_cast<uint16_t>(3U)), mockcpp::any(), eq(100))
                .will(returnValue(RT_ERROR_NONE));
        }
        EXPECT_EQ(stream->SynchronizeImpl(3U, 3U, 100, RT_DEVICE_SCHEDULE_AUTO), RT_ERROR_NONE);
        GlobalMockObject::verify();
    }
}

TEST_F(DavidStreamTest, DelayWaitReportsRecycleOnlyAfterDavidCompletion)
{
    auto* const taskRes = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    uint16_t head = 0U;
    uint16_t tail = 0U;
    taskRes->GetHeadTail(head, tail);
    ScopeGuard restoreState([=]() {
        taskRes->taskResAHead_.Set(head);
        taskRes->taskResATail_.Set(tail);
    });
    taskRes->taskResAHead_.Set(3U);
    taskRes->taskResATail_.Set(5U);
    bool confirmed = false;
    EXPECT_FALSE(stream_->SynchronizeDelayTime(2U, 3U, &confirmed));
    EXPECT_FALSE(confirmed);
    taskRes->taskResAHead_.Set(4U);
    EXPECT_TRUE(stream_->SynchronizeDelayTime(2U, 3U, &confirmed));
    EXPECT_TRUE(confirmed);
}

TEST_F(DavidStreamTest, IsTaskExecutedReportsDavidRecycleCompletion)
{
    auto* const taskRes = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    uint16_t head = 0U;
    uint16_t tail = 0U;
    taskRes->GetHeadTail(head, tail);
    ScopeGuard restoreState([=]() {
        taskRes->taskResAHead_.Set(head);
        taskRes->taskResATail_.Set(tail);
    });
    taskRes->taskResAHead_.Set(3U);
    taskRes->taskResATail_.Set(5U);
    bool recycleConfirmed = true;
    EXPECT_FALSE(stream_->IsTaskExcuted(MAX_UINT16_NUM, 3U, &recycleConfirmed));
    EXPECT_FALSE(recycleConfirmed);
    taskRes->taskResAHead_.Set(4U);
    EXPECT_TRUE(stream_->IsTaskExcuted(MAX_UINT16_NUM, 3U, &recycleConfirmed));
    EXPECT_TRUE(recycleConfirmed);
}

TEST_F(DavidStreamTest, SynchronizeSkipsRecycleOnlyForConfirmedMatchingTask)
{
    for (bool confirmed : {false, true}) {
        for (uint16_t concerned : {uint16_t(3U), uint16_t(2U)}) {
            SCOPED_TRACE(testing::Message() << "confirmed=" << confirmed << ", concerned=" << concerned);
            MOCKER_CPP_VIRTUAL(stream_, &Stream::SynchronizeExecutedTask)
                .expects(once())
                .will(invoke(
                    +[](Stream*, const uint32_t, const mmTimespec&, int32_t, uint32_t,
                        bool* recycleConfirmed) -> rtError_t {
                        *recycleConfirmed = davidRecycleConfirmedForTest;
                        return RT_ERROR_NONE;
                    }));
            davidRecycleConfirmedForTest = confirmed;
            if (confirmed && concerned == 3U) {
                MOCKER_CPP(&Stream::WaitConcernedTaskRecycled).expects(never());
            } else {
                MOCKER_CPP(&Stream::WaitConcernedTaskRecycled)
                    .expects(once())
                    .with(eq(concerned), mockcpp::any(), eq(100))
                    .will(returnValue(RT_ERROR_NONE));
            }
            EXPECT_EQ(stream_->SynchronizeImpl(3U, concerned, 100), RT_ERROR_NONE);
            GlobalMockObject::verify();
        }
    }
}

TEST_F(DavidStreamTest, ExpandStreamRecycleModelBindStreamAllTask)
{
    DavidStream* stream = (DavidStream*)stream_;

    Stream* stream_var = stream_;
    stream_var->pendingNum_.Set(0);
    stream_var->delayRecycleTaskid_.push_back(0);
    std::cout << "stream create success." << std::endl;

    const bool cleanFlag = false;
    stream->ExpandStreamRecycleModelBindStreamAllTask(cleanFlag);
}

TEST_F(DavidStreamTest, ExpandStreamRecycleModelBindStreamAllTask_WithLabelSet)
{
    DavidStream* stream = (DavidStream*)stream_;
    TaskResManageDavid* taskResMang = dynamic_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskResMang, nullptr);
    stream->SetBindFlag(true);

    // 分配一个任务
    TaskInfo* task = nullptr;
    uint32_t pos = 0U;
    rtError_t error = taskResMang->AllocTaskInfoAndPos(1U, pos, &task);
    ASSERT_EQ(error, RT_ERROR_NONE);
    ASSERT_NE(task, nullptr);

    task->stream = stream;
    task->type = TS_TASK_TYPE_LABEL_SET;
    stream->StarsAddTaskToStream(task, 1);

    // 创建 Label 并添加到 stream 的 labels_ 列表
    Label* label = new Label(nullptr);
    label->context_ = stream->Context_();
    label->labelId_ = 0;
    label->setFlag_ = true;
    label->devDstAddr_ = reinterpret_cast<void*>(0x1234);
    stream->labels_.push_back(label);
    task->u.labelSetTask.labelId = label->Id_();
    stream->ExpandStreamRecycleModelBindStreamAllTask(true);

    // 验证 Label 被正确回收
    EXPECT_EQ(label->setFlag_, false);
    EXPECT_EQ(label->devDstAddr_, nullptr);
    EXPECT_TRUE(stream->labels_.empty());

    stream->SetBindFlag(false);
    taskResMang->ResetTaskRes();
    delete label;
}

TEST_F(DavidStreamTest, RecordPosToTaskIdMap)
{
    DavidStream* stream = (DavidStream*)stream_;
    stream->publicQueueHead_ = 0U;
    stream->publicQueueTail_ = 0U;
    stream->StarsShowPublicQueueDfxInfo();
    stream->publicQueueHead_ = 20U;
    stream->publicQueueTail_ = 40U;
    stream->StarsShowPublicQueueDfxInfo();
    stream->StarsShowStmDfxInfo();
    TaskInfo taskInfo = {};
    TaskInfo* task = &taskInfo;

    InitByStream(task, stream_);
    AicpuTaskInit(task, 1, 0);

    task->u.aicpuTaskInfo.aicpuKernelType = static_cast<uint32_t>(TS_AICPU_KERNEL_AICPU);
    stream->RecordPosToTaskIdMap(task, 0);
    EXPECT_NE(stream, nullptr);
}

TEST_F(DavidStreamTest, HandleTaskUpdate)
{
    DavidStream* stream = (DavidStream*)stream_;

    MOCKER_CPP(&Stream::StarsAddTaskToStreamForModelUpdate).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel captureModel(RT_MODEL_CAPTURE_MODEL);
    uint8_t sqeBuffer[100];
    TaskInfo taskInfo = {};
    TaskInfo* task = &taskInfo;
    captureModel.context_ = stream->Context_();

    InitByStream(task, stream_);
    AicpuTaskInit(task, 1, 0);

    rtError_t ret = stream->HandleTaskUpdate(task, &captureModel, sqeBuffer, 1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, HandleTaskDisable)
{
    DavidStream* stream = (DavidStream*)stream_;
    CaptureModel captureModel(RT_MODEL_CAPTURE_MODEL);
    TaskInfo taskInfo = {};
    TaskInfo* task = &taskInfo;
    captureModel.context_ = stream->Context_();

    InitByStream(task, stream_);
    AicpuTaskInit(task, 1, 0);

    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t ret = stream->HandleTaskDisable(task, &captureModel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, HandleTaskDefault)
{
    DavidStream* stream = (DavidStream*)stream_;

    MOCKER_CPP(&Stream::StarsAddTaskToStreamForModelUpdate).stubs().will(returnValue(RT_ERROR_NONE));

    CaptureModel captureModel(RT_MODEL_CAPTURE_MODEL);
    uint8_t sqeBuffer1[200];
    TaskInfo taskInfo = {};
    TaskInfo* task = &taskInfo;
    captureModel.context_ = stream->Context_();

    InitByStream(task, stream_);
    task->type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    task->u.memWaitValueTask.devAddr = 8;

    rtError_t ret = stream->HandleTaskDefault(task, &captureModel, sqeBuffer1, 1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidStreamTest, UpdateAllPersistentTaskCachesWaitSqeSnapshotBeforeDispatch)
{
    VerifyPersistentTaskSqeSnapshot(TS_TASK_TYPE_MEM_WAIT_VALUE, 1U, MEM_WAIT_V2_SQE_NUM);
}

TEST_F(DavidStreamTest, UpdateAllPersistentTaskCachesCcuSqeSnapshotBeforeDispatch)
{
    VerifyPersistentTaskSqeSnapshot(TS_TASK_TYPE_CCU_LAUNCH, 1U, 2U);
}

TEST_F(DavidStreamTest, UpdateAllPersistentTaskCachesMultipleSqeSnapshotBeforeDispatch)
{
    constexpr uint8_t multipleSqeNum = 4U;
    VerifyPersistentTaskSqeSnapshot(TS_TASK_TYPE_MULTIPLE_TASK, multipleSqeNum, multipleSqeNum);
}

TEST_F(DavidStreamTest, UpdateAllPersistentTaskRebuildsExternalWaitThroughRealHandler)
{
    DavidStream* const stream = static_cast<DavidStream*>(stream_);
    uint16_t posToTaskIdMap[8] = {};
    constexpr uint8_t sentinel = 0xA5U;
    TaskSqeBuffer sqeBuffer;
    (void)memset_s(sqeBuffer.data, sizeof(sqeBuffer.data), sentinel, sizeof(sqeBuffer.data));
    uint16_t* const oldPosToTaskIdMap = stream->posToTaskIdMap_;
    const uint32_t oldPosToTaskIdMapSize = stream->posToTaskIdMapSize_;
    uint8_t* const oldSqeBuffer = stream->sqeBuffer_;
    const uint32_t oldSqeBufferSize = stream->sqeBufferSize_;
    const uint64_t oldSqBaseAddr = stream->GetSqBaseAddr();
    const ScopeGuard restoreStream([&]() {
        stream->posToTaskIdMap_ = oldPosToTaskIdMap;
        stream->posToTaskIdMapSize_ = oldPosToTaskIdMapSize;
        stream->sqeBuffer_ = oldSqeBuffer;
        stream->sqeBufferSize_ = oldSqeBufferSize;
        stream->SetSqBaseAddr(oldSqBaseAddr);
    });
    stream->posToTaskIdMap_ = posToTaskIdMap;
    stream->posToTaskIdMapSize_ = sizeof(posToTaskIdMap) / sizeof(posToTaskIdMap[0]);
    stream->sqeBuffer_ = sqeBuffer.data;
    stream->sqeBufferSize_ = sizeof(sqeBuffer.data);
    stream->SetSqBaseAddr(0ULL);

    CaptureModel captureModel(RT_MODEL_CAPTURE_MODEL);
    captureModel.context_ = stream->Context_();
    Model* const oldModel = stream->Model_();
    const ScopeGuard restoreModel([&]() {
        stream->delayRecycleTaskid_.clear();
        stream->SetModel(oldModel);
    });
    stream->SetModel(&captureModel);
    TaskInfo task = {};
    InitByStream(&task, stream);
    task.id = 1U;
    task.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    task.typeName = "CAPTURE_WAIT_EXTERNAL";
    task.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP);
    task.sqeNum = 1U;
    task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 1U;
    stream->delayRecycleTaskid_.push_back(task.id);
    MOCKER_CPP(&TaskFactory::GetTask).expects(once()).will(returnValue(&task));

    ASSERT_EQ(stream->UpdateAllPersistentTask(), RT_ERROR_NONE);
    EXPECT_EQ(task.sqeNum, MEM_WAIT_V2_SQE_NUM);
    EXPECT_EQ(task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 1U);
    const rtDavidSqe_t* const rebuiltSqes = reinterpret_cast<const rtDavidSqe_t*>(sqeBuffer.data);
    for (uint32_t i = 0U; i < MEM_WAIT_V2_SQE_NUM; ++i) {
        EXPECT_EQ(rebuiltSqes[i].phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    }
    EXPECT_EQ(sqeBuffer.data[GetTaskSqeBytes(MEM_WAIT_V2_SQE_NUM)], sentinel);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(DavidStreamTest, ExternalRecordRefreshEntryUsesDavidWriteValueSqe)
{
    rtDavidSqe_t sqe = {};
    const uint64_t eventAddr = 0x123456789ABCU;

    EXPECT_EQ(GetExternalRecordRefreshEntrySize(), sizeof(rtDavidSqe_t));
    EXPECT_EQ(FillExternalRecordRefreshEntry(nullptr, eventAddr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(FillExternalRecordRefreshEntry(&sqe, eventAddr), RT_ERROR_NONE);

    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_DAVID_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqe.writeValueSqe.header.ptrMode, 0U);
    EXPECT_EQ(sqe.writeValueSqe.awsize, RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT);
    EXPECT_EQ(sqe.writeValueSqe.writeAddrLow, static_cast<uint32_t>(eventAddr & 0xFFFFFFFFU));
    EXPECT_EQ(sqe.writeValueSqe.writeAddrHigh, static_cast<uint32_t>((eventAddr >> 32U) & 0x1FFFFU));
    EXPECT_EQ(sqe.writeValueSqe.writeValuePart[0], 1U);
}

TEST_F(DavidStreamTest, TaskResourceRejectsZeroSqeNumWithoutChangingState)
{
    auto* const taskResManage = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(taskResManage, nullptr);
    const uint16_t oldHead = taskResManage->GetResHead();
    const uint16_t oldTail = taskResManage->GetResTail();
    const uint64_t oldAllocNum = taskResManage->GetAllocNum();
    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;

    EXPECT_EQ(taskResManage->AllocTaskInfoAndPos(0U, pos, &task), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(pos, UINT32_MAX);
    EXPECT_EQ(task, nullptr);
    EXPECT_EQ(taskResManage->GetResHead(), oldHead);
    EXPECT_EQ(taskResManage->GetResTail(), oldTail);
    EXPECT_EQ(taskResManage->GetAllocNum(), oldAllocNum);
}

TEST_F(DavidStreamTest, ExternalTaskSqeBuildRejectsInvalidTaskAndSkipsNullSqeBuffer)
{
    auto* captureModel = new CaptureModel(RT_MODEL_CAPTURE_MODEL);
    TaskInfo taskInfo = {};
    Stream* oldStream = nullptr;
    uint8_t* oldSqeBuffer = nullptr;
    uint32_t oldSqeBufferSize = 0U;
    ASSERT_NE(captureModel, nullptr);

    EXPECT_EQ(UpdateHostSqeBufferByTask(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_INVALID_VALUE);
    oldStream = taskInfo.stream;
    oldSqeBuffer = stream_->sqeBuffer_;
    taskInfo.stream = stream_;
    stream_->sqeBuffer_ = nullptr;
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_INVALID_VALUE);
    stream_->sqeBuffer_ = oldSqeBuffer;
    taskInfo.stream = oldStream;

    uint8_t sqeBuffer[sizeof(rtDavidSqe_t) * MEM_WAIT_SQE_NUM] = {};
    uint8_t funcCallMem[sizeof(RtStarsExternalWaitFuncCall)] = {};
    InitByStream(&taskInfo, stream_);
    taskInfo.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    taskInfo.sqeNum = MEM_WAIT_SQE_NUM;
    taskInfo.u.memWaitValueTask.devAddr = 0x1234U;
    taskInfo.u.memWaitValueTask.funcCallSvmMem2 = funcCallMem;
    taskInfo.u.memWaitValueTask.funCallMemSize2 = sizeof(funcCallMem);
    oldSqeBuffer = stream_->sqeBuffer_;
    oldSqeBufferSize = stream_->sqeBufferSize_;
    stream_->SetSqeBuffer(sqeBuffer);
    stream_->SetSqeBufferSize(0U);
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_INVALID_VALUE);
    stream_->SetSqeBufferSize(sizeof(sqeBuffer));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncCopyStub));
    EXPECT_EQ(UpdateHostSqeBufferByTask(&taskInfo), RT_ERROR_NONE);
    const auto* funcCall = reinterpret_cast<const RtStarsExternalWaitFuncCall*>(funcCallMem);
    EXPECT_EQ(funcCall->loadActual.func3, RT_STARS_COND_ISA_LOAD_FUNC3_LDR);
    EXPECT_EQ(funcCall->loadActual.rs1, RT_STARS_COND_ISA_REGISTER_R2);
    EXPECT_EQ(funcCall->loadActual.rd, RT_STARS_COND_ISA_REGISTER_R1);
    EXPECT_EQ(funcCall->waitSatisfied.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BGEU);
    stream_->SetSqeBuffer(oldSqeBuffer);
    stream_->SetSqeBufferSize(oldSqeBufferSize);
}

TEST_F(DavidStreamTest, Destructor_ArgHandleNonNull)
{
    rtStream_t streamHandle = 0;
    rtError_t res = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    DavidStream* davidStream = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(streamHandle));
    ASSERT_NE(davidStream, nullptr);
    ASSERT_NE(davidStream->ArgManagePtr(), nullptr);

    davidStream->SetArgHandle(reinterpret_cast<void*>(0x1U));

    MOCKER_CPP_VIRTUAL(device_->ArgLoader_(), &ArgLoader::Release).expects(once()).will(returnValue(RT_ERROR_NONE));

    res = rtStreamDestroy(streamHandle);
    EXPECT_EQ(res, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, Destructor_ArgHandleNull)
{
    rtStream_t streamHandle = 0;
    rtError_t res = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(res, RT_ERROR_NONE);
    DavidStream* davidStream = (DavidStream*)(rt_ut::UnwrapOrNull<Stream>(streamHandle));
    ASSERT_NE(davidStream, nullptr);
    ASSERT_NE(davidStream->ArgManagePtr(), nullptr);

    davidStream->SetArgHandle(nullptr);

    MOCKER_CPP_VIRTUAL(device_->ArgLoader_(), &ArgLoader::Release).expects(never());

    res = rtStreamDestroy(streamHandle);
    EXPECT_EQ(res, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, DestructorOnExitSkipsArgHandleRecycle)
{
    DavidStream* davidStream = new DavidStream(device_, 0, 0, nullptr);
    ASSERT_NE(davidStream, nullptr);
    EXPECT_EQ(davidStream->CreateStreamArgRes(), RT_ERROR_NONE);
    ASSERT_NE(davidStream->ArgManagePtr(), nullptr);

    davidStream->SetArgHandle(reinterpret_cast<void*>(0x1U));
    Runtime* const rt = static_cast<Runtime*>(Runtime::Instance());
    const bool oldExiting = rt->isExiting_;
    rt->isExiting_ = true;
    MOCKER_CPP_VIRTUAL(davidStream->ArgManagePtr(), &StarsArgManager::RecycleDevLoader).expects(never());

    delete davidStream;
    rt->isExiting_ = oldExiting;
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, SetAicoreArgsSuperKernel_HandleNull)
{
    DavidStream* stream = new DavidStream(device_, 0, 0, nullptr);
    TaskInfo taskInfo = {0};
    taskInfo.stream = stream;

    rtArgsEx_t argsInfo = {0};
    argsInfo.argsSize = 512;

    StarsArgLoaderResult result = {0};
    result.kerArgs = reinterpret_cast<void*>(0x11111111);
    result.handle = nullptr;

    SetAicoreArgsSuperKernel(&taskInfo, &argsInfo, result);

    EXPECT_EQ(taskInfo.u.aicTaskInfo.comm.argsSize, 512U);
    EXPECT_EQ(taskInfo.u.aicTaskInfo.comm.args, reinterpret_cast<void*>(0x11111111));
    EXPECT_EQ(taskInfo.u.aicTaskInfo.comm.argHandle, nullptr);
    EXPECT_FALSE(taskInfo.needPostProc);
    EXPECT_EQ(result.handle, nullptr);

    delete stream;
}

#include "../../data/elf.h"

#define ARGS_RECLAIM_EMULATE_DEVICE_MEMORY
#define ARGS_RECLAIM_TEST_CLASS ModelTaskArgsDirectReclaimDavidTest
#define ARGS_RECLAIM_TEST_BASE DavidStreamTest
#include "../../rt_utest_model_task_args_direct_reclaim.hpp"
#undef ARGS_RECLAIM_TEST_BASE
#undef ARGS_RECLAIM_TEST_CLASS
#undef ARGS_RECLAIM_EMULATE_DEVICE_MEMORY

TEST_F(DavidStreamTest, StreamStopPollingRejectsPendingTasks)
{
    MOCKER_CPP(&Stream::TaskAbortAndQueryStatus).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(rtsStreamStop(streamHandle_), ACL_RT_SUCCESS);
    ASSERT_TRUE(stream_->IsStopped());
    auto* resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    resources->taskResATail_.Set(1U);
    uint16_t sqHead = 0U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        stream_->SyncWaitPolling(stream_->GetLastTaskId(), mmGetTickCount(), 100, RT_DEVICE_SCHEDULE_AUTO),
        RT_ERROR_STREAM_STOPPED);
    EXPECT_EQ(stream_->GetPendingNum(), 1U);
    resources->ResetTaskRes();
}

TEST_F(DavidStreamTest, StreamAbortClearsStopWhenConstructStateIsReset)
{
    MOCKER_CPP(&Stream::TaskAbortAndQueryStatus).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::CleanSq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&StreamSqCqManage::UpdateStreamSqCq)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqRegVirtualAddrBySqid).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::SetSqRegVirtualAddrToDevice).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(rtsStreamStop(streamHandle_), ACL_RT_SUCCESS);
    EXPECT_NE(rtStreamAbort(streamHandle_), ACL_RT_SUCCESS);
    EXPECT_FALSE(stream_->IsStopped());
    EXPECT_EQ(stream_->GetAbortStatus(), RT_ERROR_STREAM_ABORT);
    EXPECT_EQ(stream_->GetPendingNum(), 0U);
    EXPECT_EQ(rtStreamAbort(streamHandle_), ACL_RT_SUCCESS);
    EXPECT_FALSE(stream_->IsStopped());
}

TEST_F(DavidStreamTest, FailedStopDoesNotPublishStoppedState)
{
    MOCKER_CPP(&Stream::TaskAbortAndQueryStatus).stubs().will(returnValue(RT_ERROR_WAIT_TIMEOUT));
    EXPECT_NE(rtsStreamStop(streamHandle_), ACL_RT_SUCCESS);
    EXPECT_FALSE(stream_->IsStopped());
}

TEST_F(DavidStreamTest, StoppedExecutedTasksCanSynchronizeWhileHostResourcesRemainPending)
{
    MOCKER_CPP(&Stream::TaskAbortAndQueryStatus).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(rtsStreamStop(streamHandle_), ACL_RT_SUCCESS);
    auto* resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    resources->taskResATail_.Set(1U);
    uint16_t sqHead = 1U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        stream_->SyncWaitPolling(stream_->GetLastTaskId(), mmGetTickCount(), 100, RT_DEVICE_SCHEDULE_AUTO),
        RT_ERROR_NONE);
    EXPECT_EQ(stream_->GetPendingNum(), 1U);
    resources->ResetTaskRes();
}

TEST_F(DavidStreamTest, StreamRecoverPreservesStoppedState)
{
    uint32_t result = TS_SUCCESS;
    uint32_t status = RECOVER_SUCC;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::RecoverAbortByType)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBound(result))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::QueryRecoverStatusByType)
        .stubs()
        .with(outBound(status), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::ResetSqCq)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::ResetLogicCq)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    stream_->SetStopped(true);
    EXPECT_EQ(stream_->StreamRecoverAbort(), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(stream_->IsStopped());
    EXPECT_EQ(stream_->StreamRecoverAbort(), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(stream_->IsStopped());
    EXPECT_EQ(stream_->StreamRecoverAbort(), RT_ERROR_NONE);
    // A successful recovery response does not establish recovery from StreamStop.
    EXPECT_TRUE(stream_->IsStopped());
}

TEST_F(DavidStreamTest, DeviceRecoveryClearsCpStopOnlyAfterBothQueueResetsSucceed)
{
    MOCKER_CPP(&StreamSqCqManage::UpdateStreamSqCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqRegVirtualAddrBySqid).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::SetSqRegVirtualAddrToDevice).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::ResetSqCq)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::ResetLogicCq)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    const uint32_t flags = stream_->flags_;
    stream_->flags_ |= RT_STREAM_CP_PROCESS_USE;
    stream_->SetStopped(true);
    EXPECT_EQ(CtxStreamTaskClean(stream_->Context_()), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(stream_->IsStopped());
    EXPECT_EQ(CtxStreamTaskClean(stream_->Context_()), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(stream_->IsStopped());
    EXPECT_EQ(CtxStreamTaskClean(stream_->Context_()), RT_ERROR_NONE);
    EXPECT_FALSE(stream_->IsStopped());
    stream_->flags_ |= RT_STREAM_PERSISTENT;
    stream_->SetStopped(true);
    EXPECT_EQ(CtxStreamTaskClean(stream_->Context_()), RT_ERROR_NONE);
    EXPECT_TRUE(stream_->IsStopped());
    stream_->flags_ = flags;
    stream_->SetStopped(false);
}

TEST_F(DavidStreamTest, CompletedStoppedTasksStillRequireCleanupBeforeDestroy)
{
    MOCKER_CPP(&Stream::TaskAbortAndQueryStatus).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(rtsStreamStop(streamHandle_), ACL_RT_SUCCESS);
    auto* resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    const uint16_t sqHead = 1U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::SyncWaitPolling).expects(never());
    EXPECT_EQ(stream_->TearDown(false, false), RT_ERROR_STREAM_STOPPED);
    EXPECT_EQ(stream_->GetPendingNum(), 1U);
}

TEST_F(DavidStreamTest, TearDownLoopRejectsStoppedUnfinishedTasks)
{
    MOCKER_CPP(&Stream::TaskAbortAndQueryStatus).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(rtsStreamStop(streamHandle_), ACL_RT_SUCCESS);
    auto* resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    const uint16_t sqHead = 0U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetSqHead)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(sqHead))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(stream_->TearDown(false, false), RT_ERROR_STREAM_STOPPED);
    EXPECT_EQ(stream_->GetPendingNum(), 1U);
    // The Stop error path must release StreamSyncLock so cleanup can acquire it again.
    stream_->StreamSyncLock();
    stream_->StreamSyncUnLock();
}

TEST_F(DavidStreamTest, TearDownSubmitsNormalRecycleOnlyOnceBeforePolling)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    const int32_t streamId = stream_->Id_();
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(false), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .expects(once())
        .will(returnValue(static_cast<uint32_t>(DEV_RUNNING_DOWN)));
    MOCKER(TaskReclaimByStream).expects(never());

    EXPECT_EQ(stream_->TearDown(false, false), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, TearDownInitialForceRecycleUsesCtrlStreamOnlyOnce)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    Stream* const ctrlStream = device_->PrimaryStream_();
    ASSERT_NE(ctrlStream, nullptr);
    ASSERT_NE(ctrlStream, stream_);
    const int32_t streamId = stream_->Id_();
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).expects(exactly(2)).will(returnValue(ctrlStream));
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(true), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(DEV_RUNNING_NORMAL)))
        .then(returnValue(static_cast<uint32_t>(DEV_RUNNING_DOWN)));
    MOCKER(TaskReclaimByStream).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(stream_->TearDown(false, true), RT_ERROR_NONE);
    EXPECT_TRUE(stream_->isForceRecycle_);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, TearDownForceTransitionSubmitsAtMostTwice)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    Stream* const ctrlStream = device_->PrimaryStream_();
    ASSERT_NE(ctrlStream, nullptr);
    ASSERT_NE(ctrlStream, stream_);
    g_tearDownTransitionStream = stream_;
    g_tearDownRunningStateCallCount = 0U;
    const ScopeGuard restoreTransitionState([this]() {
        stream_->SetStreamStatus(StreamStatus::NORMAL);
        g_tearDownTransitionStream = nullptr;
        g_tearDownRunningStateCallCount = 0U;
    });
    const int32_t streamId = stream_->Id_();
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(false), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(true), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).expects(once()).will(returnValue(ctrlStream));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .stubs()
        .will(invoke(TransitionToForceRecycleAfterInitialSubmit));
    MOCKER(TaskReclaimByStream).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(stream_->TearDown(false, false), RT_ERROR_NONE);
    EXPECT_TRUE(stream_->isForceRecycle_);
    EXPECT_EQ(g_tearDownRunningStateCallCount, 2U);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, TearDownContinuesAfterInitialMaintenanceSubmitError)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(DEV_RUNNING_NORMAL)))
        .then(returnValue(static_cast<uint32_t>(DEV_RUNNING_DOWN)));
    MOCKER(TaskReclaimByStream).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(stream_->TearDown(false, false), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, TearDownContinuesAfterInitialForceMaintenanceSubmitError)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    Stream* const ctrlStream = device_->PrimaryStream_();
    ASSERT_NE(ctrlStream, nullptr);
    ASSERT_NE(ctrlStream, stream_);
    const int32_t streamId = stream_->Id_();
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).expects(exactly(2)).will(returnValue(ctrlStream));
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(true), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(DEV_RUNNING_NORMAL)))
        .then(returnValue(static_cast<uint32_t>(DEV_RUNNING_DOWN)));
    MOCKER(TaskReclaimByStream).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(stream_->TearDown(false, true), RT_ERROR_NONE);
    EXPECT_TRUE(stream_->isForceRecycle_);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, TearDownContinuesAfterForceTransitionSubmitError)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    Stream* const ctrlStream = device_->PrimaryStream_();
    ASSERT_NE(ctrlStream, nullptr);
    ASSERT_NE(ctrlStream, stream_);
    g_tearDownTransitionStream = stream_;
    g_tearDownRunningStateCallCount = 0U;
    const ScopeGuard restoreTransitionState([this]() {
        stream_->SetStreamStatus(StreamStatus::NORMAL);
        g_tearDownTransitionStream = nullptr;
        g_tearDownRunningStateCallCount = 0U;
    });
    const int32_t streamId = stream_->Id_();
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(false), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(true), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).expects(once()).will(returnValue(ctrlStream));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .stubs()
        .will(invoke(TransitionToForceRecycleAfterInitialSubmit));
    MOCKER(TaskReclaimByStream).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(stream_->TearDown(false, false), RT_ERROR_NONE);
    EXPECT_TRUE(stream_->isForceRecycle_);
    EXPECT_EQ(g_tearDownRunningStateCallCount, 2U);
    GlobalMockObject::verify();
}

TEST_F(DavidStreamTest, TearDownForceTransitionRejectsMissingCtrlStream)
{
    auto* const resources = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(resources, nullptr);
    const ScopeGuard restoreResources([resources]() { resources->ResetTaskRes(); });
    resources->taskResATail_.Set(1U);
    g_tearDownTransitionStream = stream_;
    g_tearDownRunningStateCallCount = 0U;
    const ScopeGuard restoreTransitionState([this]() {
        stream_->SetStreamStatus(StreamStatus::NORMAL);
        g_tearDownTransitionStream = nullptr;
        g_tearDownRunningStateCallCount = 0U;
    });
    const int32_t streamId = stream_->Id_();
    MOCKER_CPP(&DavidStream::SubmitMaintenanceTask)
        .expects(once())
        .with(eq(MT_STREAM_RECYCLE_TASK), eq(false), eq(streamId), eq(0U), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream)
        .expects(once())
        .will(returnValue(static_cast<Stream*>(nullptr)));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetDevRunningState)
        .expects(once())
        .will(invoke(TransitionToForceRecycleAfterInitialSubmit));
    MOCKER(TaskReclaimByStream).expects(never());

    EXPECT_EQ(stream_->TearDown(false, false), RT_ERROR_STREAM_NULL);
    GlobalMockObject::verify();
}
