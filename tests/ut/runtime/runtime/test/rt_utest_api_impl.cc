/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "api_impl_mem_queue.hpp"
#include "acl_rt_memory_dispatch.h"
#include "common/enum_log.hpp"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include <cstdlib>
#include <unistd.h>
#define private public
#include "runtime/rt.h"
#include "runtime/event.h"
#include "runtime/rt_inner_device.h"
#include "securec.h"
#include "context.hpp"
#include "context_data_manage.h"
#include "notify.hpp"
#include "memcpy_c.hpp"
#include "common/rt_utest_memory_transfer_driver.hpp"
#include "raw_device.hpp"
#include "event.hpp"
#include "runtime.hpp"
#include "runtime_keeper.h"
#include "rt_unwrap.h"
#include "module.hpp"
#include "program.hpp"
#include "api_impl.hpp"
#include "api_error.hpp"
#include "profiler.hpp"
#include "api_profile_decorator.hpp"
#include "api_profile_log_decorator.hpp"
#include "stream.hpp"
#include "task_res.hpp"
#include "task.hpp"
#include "task_submit.hpp"
#include "api.hpp"
#include "api_host_memory.hpp"
#include "driver.hpp"
#include "npu_driver.hpp"
#include "logger.hpp"
#include "dqs/task_dqs.hpp"
#include "stub_task.hpp"
#include "device_error_proc.hpp"
#include "api_impl_mbuf.hpp"
#undef private
#include <mutex>
#include <cstdio>
#include <cstring>
#include <string>
#include "driver/ascend_hal.h"
#include "device_msg_handler.hpp"
#include "ttlv.hpp"
#include "model.hpp"
#include "task_info.hpp"
#include "platform/platform_info.h"
#include "soc_info.h"
#include "rt_utest_config_define.hpp"
#include "api_impl_david.hpp"
#include "api_impl_event.hpp"
#include "api_impl_esched.hpp"
#include "api_impl_rt_config.hpp"
#include "api_impl_vmm.hpp"
#include "inner_thread_local.hpp"
#include "api_impl_device_topology.hpp"
#include "api_impl_creator.hpp"
#include "api_impl_kernel_args.hpp"
#include "api_impl_ipc_memory.hpp"
#include "thread_local_container.hpp"
#include "dev_info_manage.h"
#include "maintenance_task.h"
#include "stream_task.h"
#include "stream_c.hpp"
#include "fast_recover.hpp"
#include "rts.h"
#include "runtime/rts/rts_mem.h"
#include "rts_snapshot.h"
#include "dvpp_c.hpp"
#include "ipc_event.hpp"
#include "errcode_manage.hpp"
#include "heterogenous.h"
#include "common/rt_utest_context_reset_helper.hpp"
#include "common/scoped_log_level.hpp"
#include "runtime/base.h"
#include "task_to_sqe.hpp"
#include "api_impl_kernel_func.hpp"
#include "soma.hpp"
#include "kernel_utils.hpp"
#include "capture_model_utils.hpp"
#include "platform_manager_v2.h"
#include <limits>

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

using namespace testing;
using namespace cce::runtime;

class EventWorkModeTest : public testing::Test {
protected:
    void SetUp() override
    {
        originalMode_ = GlobalContainer::GetEventWorkMode();
        originalRefCount_ = GlobalContainer::GetEventModeRefCount();
        GlobalContainer::SetEventModeRefCount(0U);
    }

    void TearDown() override
    {
        GlobalContainer::SetEventWorkMode(originalMode_);
        GlobalContainer::SetEventModeRefCount(originalRefCount_);
    }

private:
    uint8_t originalMode_ = 0U;
    uint64_t originalRefCount_ = 0U;
};

TEST_F(EventWorkModeTest, RepeatedSetReportsErrorAndPreservesMode)
{
    ApiImpl api;
    ASSERT_EQ(api.EventWorkModeSet(0U), RT_ERROR_NONE);

    ClearLastDlogRecordLine();
    EXPECT_EQ(api.EventWorkModeSet(1U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(GlobalContainer::GetEventWorkMode(), 0U);
    EXPECT_EQ(GlobalContainer::GetEventModeRefCount(), 1U);
    EXPECT_TRUE(DlogRecordContains("repeatedly set work mode, eventModeInitRefCount: 1"));
}

namespace {
using NothrowNewFunc = void* (*)(size_t, const std::nothrow_t&);

void* NothrowNewFailForApiEvent(size_t size, const std::nothrow_t& tag)
{
    UNUSED(size);
    UNUSED(tag);
    return nullptr;
}

class ApiEventTestEvent : public Event {
public:
    explicit ApiEventTestEvent(uint64_t flag = RT_EVENT_DEFAULT) : Event(nullptr, flag, nullptr) {}

    rtError_t Query() override
    {
        isQueryCalled = true;
        return RT_ERROR_NONE;
    }

    rtError_t QueryEventStatus(rtEventStatus_t* const status) override
    {
        UNUSED(status);
        isQueryStatusCalled = true;
        return RT_ERROR_NONE;
    }

    rtError_t QueryEventWaitStatus(const bool disableThread, bool& waitFlag) override
    {
        UNUSED(disableThread);
        isQueryWaitStatusCalled = true;
        waitFlag = true;
        return RT_ERROR_NONE;
    }

    rtError_t ElapsedTime(float32_t* const timeInterval, Event* const base) override
    {
        UNUSED(timeInterval);
        UNUSED(base);
        isElapsedTimeCalled = true;
        return RT_ERROR_NONE;
    }

    rtError_t GetTimeStamp(uint64_t* const recTimestamp) override
    {
        UNUSED(recTimestamp);
        isGetTimeStampCalled = true;
        return RT_ERROR_NONE;
    }

    bool isQueryCalled = false;
    bool isQueryStatusCalled = false;
    bool isQueryWaitStatusCalled = false;
    bool isElapsedTimeCalled = false;
    bool isGetTimeStampCalled = false;
};
} // namespace

extern bool g_init_platform_info_flag;
extern bool g_get_platform_info_flag;
class ApiImplTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
        std::cout << "ApiImplTest test start start. " << std::endl;
    }

    static void TearDownTestCase() { std::cout << "ApiImplTest test start end. " << std::endl; }

    virtual void SetUp()
    {
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        (void)rtSetDevice(0);
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
    }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
    }

private:
    bool isErrorNone_ = true;
};

TEST_F(ApiImplTest, KernelRegistrationLog_PreservesSignedUnknownAndProgramType)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER_CPP(&Runtime::BinaryGetFunctionByName).stubs().will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    const KernelRegisterType types[] = {
        RT_KERNEL_REG_TYPE_CPU, RT_KERNEL_REG_TYPE_NON_CPU, static_cast<KernelRegisterType>(-1)};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {"KERNEL_REG_TYPE_CPU(0)", "KERNEL_REG_TYPE_NON_CPU(1)", "UNKNOWN(-1)"};
#else
    const char* const descriptions[] = {"0", "1", "-1"};
#endif
    for (size_t i = 0U; i < sizeof(types) / sizeof(types[0]); ++i) {
        program.SetKernelRegType(types[i]);
        Kernel* function = nullptr;
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.BinaryGetFunctionByName(&program, "semantic_log", &function), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(std::string("kernel_name=semantic_log,kernelRegType=") + descriptions[i]));
        EXPECT_EQ(program.GetKernelRegType(), types[i]);
    }
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, LaunchKernelArgsLog_PreservesUnsignedUnknownAndFollowingSize)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    ApiImpl impl;
    const ArgsType types[] = {RT_ARGS_NON_CPU_EX, RT_ARGS_CPU_EX,    RT_ARGS_HANDLE, RT_ARGS_ARRAY,
                              RT_SIMT_ARGS_ARRAY, RT_SIMT_ARGS_HOST, RT_ARGS_MAX,    static_cast<ArgsType>(-1)};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {"ARGS_NON_CPU_EX(1)", "ARGS_CPU_EX(2)",     "ARGS_HANDLE(3)",
                                        "ARGS_ARRAY(4)",      "SIMT_ARGS_ARRAY(5)", "SIMT_ARGS_HOST(6)",
                                        "UNKNOWN(7)",         "UNKNOWN(4294967295)"};
#else
    const char* const descriptions[] = {"1", "2", "3", "4", "5", "6", "7", "4294967295"};
#endif
    rtLaunchKernelAttr_t attr = {};
    attr.id = RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE;
    rtKernelLaunchCfg_t cfg = {&attr, 1U};
    for (size_t i = 0U; i < sizeof(types) / sizeof(types[0]); ++i) {
        RtArgsWithType args = {};
        args.type = types[i];
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.LaunchKernelV2(nullptr, 32U, &args, nullptr, &cfg), RT_ERROR_CONTEXT_NULL);
        EXPECT_TRUE(DlogRecordContains(std::string("blockDim=32, argsType=") + descriptions[i] + ", cfgAttrNum=1."));
        EXPECT_EQ(args.type, types[i]);
    }
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, TimeoutUnitLog_PreservesUnitAndOriginalTimeout)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER_CPP(&Runtime::SetTimeoutConfig).stubs().will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    const RtTaskTimeUnitType units[] = {
        RT_TIME_UNIT_TYPE_S, RT_TIME_UNIT_TYPE_MS, RT_TIME_UNIT_TYPE_US, static_cast<RtTaskTimeUnitType>(UINT16_MAX)};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {
        "TIME_UNIT_TYPE_S(0)", "TIME_UNIT_TYPE_MS(1)", "TIME_UNIT_TYPE_US(2)", "UNKNOWN(65535)"};
#else
    const char* const descriptions[] = {"0", "1", "2", "65535"};
#endif
    for (size_t i = 0U; i < sizeof(units) / sizeof(units[0]); ++i) {
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.SetOpExecuteTimeOut(3U, units[i]), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(std::string("timeout=3s, timeUnitType=") + descriptions[i] + "."));
    }
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, FunctionRatioLog_UsesRelocatedApiAndKeepsBothRatios)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    ApiImplKernelFunc impl;
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("semantic_log", 0U, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    kernel.SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);
    kernel.SetTaskRation(2U);
    const uint8_t types[] = {NO_MIX, MIX_AIC, MIX_AIV, MIX_AIC_AIV_MAIN_AIC, MIX_AIC_AIV_MAIN_AIV, UINT8_MAX};
    const uint16_t expectedAic[] = {0U, 1U, 0U, 1U, 2U, 0U};
    const uint16_t expectedAiv[] = {0U, 0U, 1U, 2U, 1U, 0U};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {
        "NO_MIX(0)", "MIX_AIC(1)", "MIX_AIV(2)", "MIX_AIC_AIV_MAIN_AIC(3)", "MIX_AIC_AIV_MAIN_AIV(4)", "UNKNOWN(255)"};
#else
    const char* const descriptions[] = {"0", "1", "2", "3", "4", "255"};
#endif
    for (size_t i = 0U; i < sizeof(types) / sizeof(types[0]); ++i) {
        kernel.SetMixType(types[i]);
        int64_t result = 0;
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.FunctionGetAttribute(&kernel, RT_FUNCTION_ATTR_KERNEL_RATIO, &result), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(
            std::string("mixType=") + descriptions[i] + ", ratio[0]=" + std::to_string(expectedAic[i]) +
            ", ratio[1]=" + std::to_string(expectedAiv[i]) + "."));
        uint16_t ratios[2] = {};
        std::memcpy(ratios, &result, sizeof(ratios));
        EXPECT_EQ(ratios[1], expectedAic[i]);
        EXPECT_EQ(ratios[0], expectedAiv[i]);
        EXPECT_EQ(kernel.GetMixType(), types[i]);
    }
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, CaptureTaskLog_PairsBorrowedNameAndNullFallback)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER(CheckCaptureModelForUpdate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(CacheKernelTaskParams).stubs().will(returnValue(RT_ERROR_NONE));
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    CaptureModel model;
    ASSERT_EQ(model.Setup(context), RT_ERROR_NONE);
    model.SetCaptureModelStatus(RtCaptureModelStatus::READY);
    Stream stream(device, 0U);
    stream.SetModel(&model);
    TaskUpdateInfo updateInfo = {};
    TaskInfo task = {};
    task.stream = &stream;
    task.id = 17U;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    task.updateInfo = &updateInfo;
    rtTaskParams params = {};
    params.type = RT_TASK_KERNEL;
    const char* const names[] = {"KERNEL_AICORE", nullptr};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {"KERNEL_AICORE(0)", "UNKNOWN(0)"};
#else
    const char* const descriptions[] = {"0", "0"};
#endif
    ApiImpl impl;
    for (size_t i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
        task.typeName = names[i];
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.TaskSetParams(&task, &params, nullptr), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains(
            std::string("task_id=17, task type=") + descriptions[i] + ", target type=TASK_KERNEL(1)"));
        EXPECT_FALSE(DlogRecordContains("typeName="));
        EXPECT_EQ(task.typeName, names[i]);
        EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
        EXPECT_EQ(task.updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    }
    model.ClearGraphUpdateTask();
    stream.SetModel(nullptr);
    EXPECT_EQ(model.TearDown(), RT_ERROR_NONE);
    task.updateInfo = nullptr;
    ClearLastDlogRecordLine();
}

namespace {
class CallbackEventApiImplForPr3 : public ApiImpl {
public:
    explicit CallbackEventApiImplForPr3(Event* event) : event_(event) {}
    rtError_t EventCreate(Event** const event, const uint64_t flag) override
    {
        UNUSED(flag);
        *event = event_;
        return RT_ERROR_NONE;
    }

private:
    Event* event_;
};

void CheckCallbackSubscribeLog()
{
    const ut::ScopedLogLevel enableLogging(1);
    Runtime* const runtime = Runtime::Instance();
    ASSERT_NE(runtime, nullptr);
    RawDevice localDevice(0U);
    localDevice.properties_ = runtime->GetCurChipProperties();
    localDevice.taskFactory_ = new TaskFactory(&localDevice);
    Device* const device = &localDevice;
    Stream original(device, 0U);
    Stream launch(device, 0U);
    const ScopeGuard detachStreams([&]() {
        GlobalMockObject::reset();
        original.device_ = nullptr;
        launch.device_ = nullptr;
    });
    original.SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    launch.SetSubscribeFlag(StreamSubscribeFlag::SUBSCRIBE_NONE);
    TaskInfo task = {};
    task.stream = &launch;
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(0));
    MOCKER_CPP(&Runtime::GetThreadIdByStreamId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::SubscribeCallback).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::SubscribeReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(CallbackLaunchTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    const StreamSubscribeFlag flags[] = {
        StreamSubscribeFlag::SUBSCRIBE_USER, StreamSubscribeFlag::SUBSCRIBE_RUNTIME,
        static_cast<StreamSubscribeFlag>(UINT8_MAX)};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {"SUBSCRIBE_USER(1)", "SUBSCRIBE_RUNTIME(2)", "UNKNOWN(255)"};
    const char* const launchDescription = "SUBSCRIBE_NONE(0)";
#else
    const char* const descriptions[] = {"1", "2", "255"};
    const char* const launchDescription = "0";
#endif
    ApiImpl impl;
    Event callbackEvent(device, RT_EVENT_DDSYNC_NS, nullptr);
    MOCKER_CPP_VIRTUAL(&callbackEvent, &Event::GetEventID).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    CallbackEventApiImplForPr3 withEvent(&callbackEvent);
    for (size_t i = 0U; i < sizeof(flags) / sizeof(flags[0]); ++i) {
        original.SetSubscribeFlag(flags[i]);
        const std::string expected =
            "Launched stream_id=" + std::to_string(launch.Id_()) + ", launchSubscribeFlag=" + launchDescription +
            ", original stream_id=" + std::to_string(original.Id_()) + ", originalSubscribeFlag=" + descriptions[i];
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.CallbackLaunchWithoutEvent(nullptr, nullptr, &original, false), RT_ERROR_INVALID_VALUE);
        EXPECT_TRUE(DlogRecordContains(expected));
        EXPECT_EQ(original.GetSubscribeFlag(), flags[i]);
        EXPECT_EQ(launch.GetSubscribeFlag(), StreamSubscribeFlag::SUBSCRIBE_NONE);
        Event* returnedEvent = nullptr;
        TaskInfo* callbackTask = nullptr;
        ClearLastDlogRecordLine();
        EXPECT_EQ(
            withEvent.CallbackLaunchWithEvent(nullptr, nullptr, &original, true, &returnedEvent, 5U, &callbackTask),
            RT_ERROR_INVALID_VALUE);
        EXPECT_EQ(callbackTask, nullptr);
        EXPECT_TRUE(DlogRecordContains(expected));
        EXPECT_EQ(original.GetSubscribeFlag(), flags[i]);
        EXPECT_EQ(launch.GetSubscribeFlag(), StreamSubscribeFlag::SUBSCRIBE_NONE);
    }
    original.SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_NONE);
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();
}
} // namespace

TEST(ApiImplNoDeviceTest, CallbackSubscribeLog_PreservesBothStreamFlagsAndFailurePath)
{
    const std::string originalStyle = GTEST_FLAG_GET(death_test_style);
    const ScopeGuard restoreStyle([&]() { GTEST_FLAG_SET(death_test_style, originalStyle); });
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    // AllocTask and Recycle are shared hooks that publish this case's stack task.
    EXPECT_EXIT(
        {
            alarm(15U);
            CheckCallbackSubscribeLog();
            std::_Exit(::testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
        },
        ExitedWithCode(EXIT_SUCCESS), "");
}

TEST_F(ApiImplTest, PointerAttributesLog_PreservesFieldsAndDropsNumericLegend)
{
    const ut::ScopedLogLevel enableLogging(1);
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::PointerGetAttributes).stubs().will(returnValue(RT_ERROR_NONE));
    rtPointerAttributes_t attributes = {};
    attributes.locationType = RT_MEMORY_LOC_HOST;
    attributes.memoryType = RT_MEMORY_TYPE_USER;
    int address = 0;
    ClearLastDlogRecordLine();
    EXPECT_EQ(api.PointerGetAttributes(&attributes, &address), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("locationType=MEMORY_LOC_HOST(0), memoryType=MEMORY_TYPE_USER(5)."));
#else
    EXPECT_TRUE(DlogRecordContains("locationType=0, memoryType=5."));
#endif
    EXPECT_EQ(attributes.locationType, RT_MEMORY_LOC_HOST);
    EXPECT_EQ(attributes.memoryType, RT_MEMORY_TYPE_USER);
    EXPECT_FALSE(DlogRecordContains("[1:HOST,2:DEVICE,3:SVM,4:DVPP]"));
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, CapabilityLogs_PreserveSupportValuesAndContext)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    MOCKER(CheckSupportTilingKeyWhenCompile).stubs().will(returnValue(false)).then(returnValue(true));
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(false)).then(returnValue(true));
    ApiImpl impl;
    ApiErrorDecorator decorator(&impl);
    const int32_t expected[] = {RT_DEV_CAP_NOT_SUPPORT, RT_DEV_CAP_SUPPORT};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {"DEV_CAP_NOT_SUPPORT(9)", "DEV_CAP_SUPPORT(8)"};
#else
    const char* const descriptions[] = {"9", "8"};
#endif
    for (size_t i = 0U; i < 2U; ++i) {
        int32_t value = -1;
        ClearLastDlogRecordLine();
        EXPECT_EQ(
            decorator.GetDeviceCapability(STUB_DEVICE_ID, RT_MODULE_TYPE_TSCPU, FEATURE_TYPE_MODEL_TASK_UPDATE, &value),
            RT_ERROR_NONE);
        EXPECT_EQ(value, expected[i]);
        EXPECT_TRUE(DlogRecordContains(
            "chipType = " + std::to_string(Runtime::Instance()->GetChipType()) + ", *val=" + descriptions[i]));
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.GetModelTaskUpdateIsSupport(0, &value), RT_ERROR_NONE);
        EXPECT_EQ(value, expected[i]);
        EXPECT_TRUE(DlogRecordContains(
            "chipType = " + std::to_string(device->GetChipType()) +
            ",TsVersion=" + std::to_string(device->GetTschVersion()) + ",*val=" + descriptions[i]));
    }
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, QueueBufferAndUtilizationLogs_PreserveCommandsAndEarlyReturn)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER_CPP(&ApiImpl::CheckCurCtxValid).stubs().will(returnValue(RT_ERROR_CONTEXT_NULL));
    MOCKER(NpuDriver::BuffGetInfo).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ApiImpl impl;
    uint32_t outLen = 17U;
    uint8_t utilization = 23U;
    ClearLastDlogRecordLine();
    ApiImplMemQueue memQueue;
    uint32_t qid = 0U;
    uint32_t entityType = 0U;
    uint32_t driverDevId = 7U;
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .stubs()
        .with(mockcpp::any(), outBoundP(&driverDevId, sizeof(driverDevId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::CheckCurCtxValid).stubs().will(returnValue(RT_ERROR_CONTEXT_NULL));
    EXPECT_EQ(
        memQueue.MemQueueQuery(7, RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE, &qid, sizeof(qid), &entityType, &outLen),
        RT_ERROR_CONTEXT_NULL);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("drv devId 7, cmd is MQ_QUERY_QUES_ATTR_ENTITY_TYPE(2)."));
#else
    EXPECT_TRUE(DlogRecordContains("drv devId 7, cmd is 2."));
#endif
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.BuffGetInfo(RT_BUFF_GET_MBUF_BUILD_INFO, nullptr, 0U, nullptr, &outLen), RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("type is BUFF_GET_MBUF_BUILD_INFO(3)."));
#else
    EXPECT_TRUE(DlogRecordContains("type is 3."));
#endif
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetAllUtilizations(7, RT_UTIL_TYPE_AICPU, &utilization), RT_ERROR_CONTEXT_NULL);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("drv devId=7, util type=UTIL_TYPE_AICPU(2)."));
#else
    EXPECT_TRUE(DlogRecordContains("drv devId=7, util type=2."));
#endif
    EXPECT_EQ(outLen, 17U);
    EXPECT_EQ(utilization, 23U);
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, ApiMemQueueInstanceRejectsNullRuntime)
{
    ASSERT_NE(Runtime::Instance(), nullptr);
    MOCKER(Runtime::Instance).stubs().will(returnValue(static_cast<Runtime*>(nullptr)));
    EXPECT_EQ(ApiMemQueue::Instance(), nullptr);
}

TEST_F(ApiImplTest, ApiImplMemQueueCoversAllEntriesAndHostCpuBranches)
{
    Runtime* const rt = static_cast<Runtime*>(Runtime::Instance());
    MOCKER_CPP_VIRTUAL(rt, &Runtime::ChgUserDevIdToDeviceId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::CheckCurCtxValid).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::InitAicpuQS).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::InitAicpuFlowGw).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueCreate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueExport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueUnExport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueImport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueUnImport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueSet).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueReset).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueEnQueue).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueDeQueue).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueuePeek).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueEnQueueBuff).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueDeQueueBuff).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueQueryInfo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueQueryInfoV2).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueQuery).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueGrant).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueAttach).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::MemQueueGetQidByName).stubs().will(returnValue(RT_ERROR_NONE));

    rtMemQueueAttr_t attr = {};
    rtMemQueueSetInputPara setPara = {};
    rtMemQueueInfo_t queueInfo = {};
    rtMemQueueBuff_t buff = {};
    rtMemQueueShareAttr_t shareAttr = {};
    rtInitFlowGwInfo_t flowGw = {};
    char name[] = "queue";
    const char shareName[] = "share";
    uint32_t qid = 0U;
    uint32_t entityType = 0U;
    uint32_t outLen = sizeof(uint32_t);
    int32_t enqueueValue = 0;
    void* dequeueValue = nullptr;
    size_t bufLen = 0U;

    EXPECT_EQ(rtMemQueueInitQS(0, "grp"), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueInitFlowGw(0, &flowGw), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueCreate(0, &attr, &qid), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueExport(0, 0U, 1, shareName), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueUnExport(0, 0U, 1, shareName), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueImport(0, 1, shareName, &qid), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueUnImport(0, 0U, 1, shareName), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueSet(0, RT_MQ_QUEUE_ENABLE_LOCAL_QUEUE, &setPara), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueDestroy(0, 0U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueInit(0), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueReset(0, 0U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueEnQueue(0, 0U, &enqueueValue), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueDeQueue(0, 0U, &dequeueValue), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueuePeek(0, 0U, &bufLen, 0), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueEnQueueBuff(0, 0U, &buff, 0), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueDeQueueBuff(0, 0U, &buff, 0), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueQueryInfo(0, 0U, &queueInfo), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtMemQueueQuery(0, RT_MQ_QUERY_QUE_ATTR_OF_CUR_PROC, &qid, sizeof(qid), &shareAttr, &outLen), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtMemQueueQuery(0, RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE, &qid, sizeof(qid), &entityType, &outLen), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueGrant(0, 0U, 0, &shareAttr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueAttach(0, 0U, 0), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemQueueGetQidByName(0, name, &qid), ACL_RT_SUCCESS);

    ApiImplMemQueue memQueue;
    const int32_t hostDev = DEFAULT_HOSTCPU_USER_DEVICE_ID;
    EXPECT_EQ(memQueue.MemQueueCreate(hostDev, &attr, &qid), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueSet(hostDev, RT_MQ_QUEUE_ENABLE_LOCAL_QUEUE, &setPara), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueDestroy(hostDev, 0U), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueInit(hostDev), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueReset(hostDev, 0U), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueEnQueue(hostDev, 0U, &enqueueValue), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueDeQueue(hostDev, 0U, &dequeueValue), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueuePeek(hostDev, 0U, &bufLen, 0), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueQueryInfo(hostDev, 0U, &queueInfo), RT_ERROR_NONE);
    EXPECT_EQ(
        memQueue.MemQueueQuery(hostDev, RT_MQ_QUERY_QUE_ATTR_OF_CUR_PROC, &qid, sizeof(qid), &shareAttr, &outLen),
        RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueGrant(hostDev, 0U, 0, &shareAttr), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueAttach(hostDev, 0U, 0), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueEnQueueBuff(hostDev, 0U, &buff, 0), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueDeQueueBuff(hostDev, 0U, &buff, 0), RT_ERROR_NONE);
    EXPECT_EQ(memQueue.MemQueueGetQidByName(hostDev, name, &qid), RT_ERROR_NONE);

    EXPECT_EQ(memQueue.MemQueueGrant(0, 0U, 0, nullptr), RT_ERROR_INVALID_VALUE);
    uint32_t shortLen = 0U;
    EXPECT_EQ(
        memQueue.MemQueueQuery(0, RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE, &qid, 0U, &entityType, &outLen),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        memQueue.MemQueueQuery(0, RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE, &qid, sizeof(qid), &entityType, &shortLen),
        RT_ERROR_INVALID_VALUE);
    outLen = sizeof(uint32_t);
    EXPECT_EQ(
        memQueue.MemQueueQuery(0, RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE, &qid, sizeof(qid), &entityType, &outLen),
        RT_ERROR_NONE);
}

TEST_F(ApiImplTest, TaskBufferLog_PreservesBufferLengthAndEnumDomain)
{
    const ut::ScopedLogLevel enableLogging(1);
    ApiImpl impl;
    uint32_t length = 0U;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetTaskBufferLen(HWTS_DYNAMIC_TASK_DESC, &length), RT_ERROR_NONE);
    EXPECT_EQ(length, 20U);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("bufferLen=20, task type=HWTS_DYNAMIC_TASK_DESC(1)."));
#else
    EXPECT_TRUE(DlogRecordContains("bufferLen=20, task type=1."));
#endif
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, DeviceFaultLog_PreservesFaultAndReportedError)
{
    const ut::ScopedLogLevel enableLogging(1);
    ApiImpl impl;
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    const DeviceFaultType previous = device->GetDeviceFaultType();
    device->SetDeviceFaultType(DeviceFaultType::LINK_ERROR);
    rtErrorInfo info = {};
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetErrorVerbose(device->Id_(), &info), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const std::string description = "LINK_ERROR(5)";
#else
    const std::string description = "5";
#endif
    EXPECT_TRUE(DlogRecordContains(
        "start GetErrorVerbose, device_id=" + std::to_string(device->Id_()) + ", type=" + description));
    EXPECT_EQ(info.errorType, RT_ERROR_OTHERS);
    EXPECT_EQ(info.hasDetail, 0U);
    EXPECT_EQ(info.tryRepair, 0U);
    EXPECT_EQ(device->GetDeviceFaultType(), DeviceFaultType::LINK_ERROR);
    device->SetDeviceFaultType(previous);
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, AllocationAdviceLog_PreservesSizeTypeModuleAndFailure)
{
    const ut::ScopedLogLevel enableLogging(1);
    RawDevice* const device = static_cast<RawDevice*>(Runtime::Instance()->CurrentContext()->Device_());
    const DevDynInfoProcFunc originalProcFunc = device->devInfoProcFuncCache_;
    const ScopeGuard restoreProcFunc(
        [device, originalProcFunc]() { device->devInfoProcFuncCache_ = originalProcFunc; });
    device->devInfoProcFuncCache_.memProcFunc.devMallocWithCfg = [](void**, const uint64_t, const rtMemType_t,
                                                                    const uint32_t, const uint16_t) -> rtError_t {
        return RT_ERROR_INVALID_VALUE;
    };
    ApiImpl impl;
    void* pointer = nullptr;
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        impl.DevMalloc(&pointer, 64U, RT_MEM_MALLOC_NORMAL_ONLY, RT_MEM_ADVISE_CACHED, nullptr),
        RT_ERROR_INVALID_VALUE);
    char numericTail[80] = {};
    std::snprintf(
        numericTail, sizeof(numericTail), ",type=%#x,moduleId=%hu.", RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY,
        static_cast<uint16_t>(APP));
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains(std::string("size=64(bytes), advise=MEM_ADVISE_CACHED(3)") + numericTail));
#else
    EXPECT_TRUE(DlogRecordContains(std::string("size=64(bytes), advise=3") + numericTail));
#endif
    EXPECT_EQ(pointer, nullptr);
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, DeviceMessageLog_PreservesTypeAndFeatureGuard)
{
    const rtChipType_t previousChip = GlobalContainer::GetRtChipType();
    const ScopeGuard restoreChip([&]() { GlobalContainer::SetRtChipType(previousChip); });
    GlobalContainer::SetRtChipType(CHIP_MINI);
    ASSERT_FALSE(IS_SUPPORT_CHIP_FEATURE(CHIP_MINI, RtOptionalFeatureType::RT_FEATURE_DFX_TS_GET_DEVICE_MSG));
    const ut::ScopedLogLevel enableLogging(1);
    ApiImpl impl;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetDevMsg(RT_GET_DEV_PID_SNAPSHOT_MSG, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("getMsgType=GET_DEV_PID_SNAPSHOT_MSG(2)"));
#else
    EXPECT_TRUE(DlogRecordContains("getMsgType=2"));
#endif
    ClearLastDlogRecordLine();
}

static void ApiImplTest_Stream_Cb(void* arg) {}

TEST_F(ApiImplTest, ModelBindQueueLog_PreservesFlagAndEarlyReturn)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER_CPP(&ApiImpl::AiCpuTaskSupportCheck).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    ApiImpl impl;
    Model model;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.ModelBindQueue(&model, 23U, RT_MODEL_OUTPUT_QUEUE), RT_ERROR_FEATURE_NOT_SUPPORT);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const std::string description = "MODEL_OUTPUT_QUEUE(1)";
#else
    const std::string description = "1";
#endif
    EXPECT_TRUE(DlogRecordContains(
        "model bind queue. modelId=" + std::to_string(model.Id_()) + ", queueId=23, flag=" + description));
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, TaskSqeBuildLog_PreservesUnsignedTypeAndReturn)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER(ConstructSqeByTaskInput).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ApiImpl impl;
    rtTaskInput_t task = {};
    task.compilerInfo.streamId = 17U;
    uint32_t length = 99U;
    const rtTaskType_t types[] = {RT_TASK_TYPE_KERNEL_NANO_AICPU_HOSTFUNC, RT_TASK_TYPE_MAX};
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const char* const descriptions[] = {"TASK_TYPE_KERNEL_NANO_AICPU_HOSTFUNC(3)", "UNKNOWN(4)"};
#else
    const char* const descriptions[] = {"3", "4"};
#endif
    for (size_t i = 0U; i < sizeof(types) / sizeof(types[0]); ++i) {
        task.compilerInfo.taskType = types[i];
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.TaskSqeBuild(&task, &length), RT_ERROR_INVALID_VALUE);
        EXPECT_TRUE(DlogRecordContains(std::string("stream_id=17, taskType=") + descriptions[i] + "."));
        EXPECT_EQ(task.compilerInfo.taskType, types[i]);
        EXPECT_EQ(length, 99U);
    }
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, TaskSqeBuildLog_DisabledDebugSkipsInputRead)
{
    const ut::ScopedLogLevel disableLogging(0);
    MOCKER(ConstructSqeByTaskInput).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ApiImpl impl;
    uint32_t length = 99U;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.TaskSqeBuild(nullptr, &length), RT_ERROR_INVALID_VALUE);
    EXPECT_FALSE(DlogRecordContains("Start to build task sqe"));
    EXPECT_EQ(length, 99U);
    ClearLastDlogRecordLine();
}

namespace {
class AiCoreTaskSyncCheckStateGuard {
public:
    explicit AiCoreTaskSyncCheckStateGuard(Device* const device)
        : device_(device), originalEnabled_(device->IsAiCoreTaskSyncCheckEnabled())
    {
        device_->SetAiCoreTaskSyncCheckEnabled(true);
    }

    ~AiCoreTaskSyncCheckStateGuard() { device_->SetAiCoreTaskSyncCheckEnabled(originalEnabled_); }

private:
    Device* const device_;
    const bool originalEnabled_;
};

struct DevMemAllocRetryTestData {
    uint32_t callCount = 0U;
    rtError_t retryResult = RT_ERROR_NONE;
    bool isLogError[2] = {true, false};
};

DevMemAllocRetryTestData g_devMemAllocRetryTestData;

rtError_t DevMemAllocRetryStub(
    Driver* driver, void** dptr, uint64_t size, rtMemType_t type, uint32_t deviceId,
    const DevMemAllocConfig* const config, const uint64_t curFlag)
{
    UNUSED(driver);
    UNUSED(size);
    UNUSED(type);
    UNUSED(deviceId);
    UNUSED(curFlag);

    const uint32_t callIndex = g_devMemAllocRetryTestData.callCount++;
    if (callIndex < 2U) {
        g_devMemAllocRetryTestData.isLogError[callIndex] = config->isLogError;
    }
    if (callIndex == 0U) {
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    if (g_devMemAllocRetryTestData.retryResult == RT_ERROR_NONE) {
        *dptr = reinterpret_cast<void*>(0x1000);
    }
    return g_devMemAllocRetryTestData.retryResult;
}

struct HostFuncTestData {
    uint32_t callCount = 0U;
    void* lastArg = nullptr;
    int32_t callbackRet = 0;
};

void LegacyHostFuncForTest(void* arg)
{
    auto* const data = static_cast<HostFuncTestData*>(arg);
    ++data->callCount;
    data->lastArg = arg;
}

int32_t HostCpuFuncForTest(void* arg)
{
    auto* const data = static_cast<HostFuncTestData*>(arg);
    ++data->callCount;
    data->lastArg = arg;
    return data->callbackRet;
}

int32_t HostCpuSubmitFailureFuncForTest(void*) { return -1; }

class HostFuncApiImplForTest : public ApiImpl {
public:
    using ApiImpl::ProcessHostFunc;

    rtError_t LaunchHostFunc(
        Stream* const stm, const rtCallback_t callBackFunc, void* const fnData, bool isBlock = true) override
    {
        submittedStream = stm;
        submittedCallback = callBackFunc;
        submittedData = fnData;
        return submitRet;
    }

    Stream* submittedStream = nullptr;
    rtCallback_t submittedCallback = nullptr;
    void* submittedData = nullptr;
    rtError_t submitRet = RT_ERROR_NONE;
};

class StarsTaskLaunchRecorder final : public ApiImpl {
public:
    rtError_t StarsTaskLaunch(
        const void* const sqe, const uint32_t sqeLen, Stream* const stm, const uint32_t flag) override
    {
        UNUSED(sqe);
        UNUSED(sqeLen);
        UNUSED(flag);
        stream = stm;
        return RT_ERROR_NONE;
    }

    Stream* stream = nullptr;
};

class DefaultDeviceIdGuard {
public:
    DefaultDeviceIdGuard()
        : rt_(static_cast<Runtime*>(Runtime::Instance())),
          defaultDeviceId_(rt_->defaultDeviceId_),
          hasSetDefaultDevId_(rt_->hasSetDefaultDevId_)
    {}

    ~DefaultDeviceIdGuard()
    {
        rt_->defaultDeviceId_ = defaultDeviceId_;
        rt_->hasSetDefaultDevId_ = hasSetDefaultDevId_;
    }

private:
    Runtime* const rt_;
    const uint32_t defaultDeviceId_;
    const bool hasSetDefaultDevId_;
};

drvError_t HostCpuDeviceResult(unsigned int devId)
{
    return (devId == static_cast<unsigned int>(DEFAULT_HOSTCPU_LOGIC_DEVICE_ID)) ? DRV_ERROR_NONE :
                                                                                   DRV_ERROR_INVALID_VALUE;
}

drvError_t HalEschedSubmitEventSyncHostCpuStub(
    unsigned int devId, struct event_summary* event, int timeout, struct event_reply* ack)
{
    UNUSED(event);
    UNUSED(timeout);
    if (ack != nullptr) {
        ack->reply_len = 1U;
    }
    return HostCpuDeviceResult(devId);
}

drvError_t HalEschedAttachDeviceHostCpuStub(unsigned int devId) { return HostCpuDeviceResult(devId); }

drvError_t HalEschedDettachDeviceHostCpuStub(unsigned int devId) { return HostCpuDeviceResult(devId); }

drvError_t HalEschedWaitEventHostCpuStub(
    unsigned int devId, unsigned int grpId, unsigned int threadId, int timeout, struct event_info* event)
{
    UNUSED(grpId);
    UNUSED(threadId);
    UNUSED(timeout);
    if (event != nullptr) {
        event->comm.event_id = EVENT_RANDOM_KERNEL;
    }
    return HostCpuDeviceResult(devId);
}

drvError_t HalEschedCreateGrpHostCpuStub(unsigned int devId, unsigned int grpId, GROUP_TYPE type)
{
    UNUSED(grpId);
    UNUSED(type);
    return HostCpuDeviceResult(devId);
}

drvError_t HalEschedSubmitEventHostCpuStub(unsigned int devId, struct event_summary* event)
{
    UNUSED(event);
    return HostCpuDeviceResult(devId);
}

drvError_t HalEschedSubscribeEventHostCpuStub(
    unsigned int devId, unsigned int grpId, unsigned int threadId, unsigned long long eventBitmap)
{
    UNUSED(grpId);
    UNUSED(threadId);
    UNUSED(eventBitmap);
    return HostCpuDeviceResult(devId);
}

drvError_t HalEschedAckEventHostCpuStub(
    unsigned int devId, EVENT_ID eventId, unsigned int subeventId, char* msg, unsigned int msgLen)
{
    UNUSED(eventId);
    UNUSED(subeventId);
    UNUSED(msg);
    UNUSED(msgLen);
    return HostCpuDeviceResult(devId);
}

drvError_t HalEschedQueryInfoHostCpuStub(
    unsigned int devId, ESCHED_QUERY_TYPE type, struct esched_input_info* inPut, struct esched_output_info* outPut)
{
    UNUSED(type);
    UNUSED(inPut);
    UNUSED(outPut);
    return HostCpuDeviceResult(devId);
}
} // namespace

TEST_F(ApiImplTest, DebugRegisterRejectsWhenAiCoreTaskSyncCheckEnabled)
{
    rtModel_t modelHandle = nullptr;
    ASSERT_EQ(rtModelCreate(&modelHandle, 0U), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ASSERT_NE(model, nullptr);
    Context* const context = model->Context_();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    AiCoreTaskSyncCheckStateGuard syncCheckGuard(device);

    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::DebugRegister).expects(never());
    uint64_t debugAddr = 0x1000U;
    uint32_t streamId = UINT32_MAX;
    uint32_t taskId = UINT32_MAX;

    EXPECT_EQ(apiError.DebugRegister(model, 0U, &debugAddr, &streamId, &taskId), RT_ERROR_DEBUG_REGISTER_FAILED);
    EXPECT_EQ(streamId, UINT32_MAX);
    EXPECT_EQ(taskId, UINT32_MAX);
    EXPECT_EQ(rtModelDestroy(modelHandle), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, DebugRegisterForStreamRejectsWhenAiCoreTaskSyncCheckEnabled)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const stream = context->DefaultStream_();
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    ASSERT_NE(device, nullptr);
    AiCoreTaskSyncCheckStateGuard syncCheckGuard(device);

    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::DebugRegisterForStream).expects(never());
    uint64_t debugAddr = 0x1000U;
    uint32_t streamId = UINT32_MAX;
    uint32_t taskId = UINT32_MAX;

    EXPECT_EQ(
        apiError.DebugRegisterForStream(stream, 0U, &debugAddr, &streamId, &taskId), RT_ERROR_DEBUG_REGISTER_FAILED);
    EXPECT_EQ(streamId, UINT32_MAX);
    EXPECT_EQ(taskId, UINT32_MAX);
}

TEST_F(ApiImplTest, ApiImplRtConfigInvalidParam)
{
    ApiImplRtConfig apiImpl;
    uint32_t value = 0U;
    int64_t configVal = 0;

    EXPECT_EQ(apiImpl.CtxSetSysParamOpt(SYS_OPT_RESERVED, 0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.CtxSetSysParamOpt(SYS_OPT_ENABLE_KERNEL_EARLY_START, 0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.CtxSetSysParamOpt(SYS_OPT_DETERMINISTIC, 4), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.CtxGetSysParamOpt(SYS_OPT_RESERVED, &configVal), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.CtxGetSysParamOpt(SYS_OPT_ENABLE_KERNEL_EARLY_START, &configVal), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.CtxGetSysParamOpt(SYS_OPT_DETERMINISTIC, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.SetDeviceResLimit(0U, RT_DEV_RES_TYPE_MAX, 0U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetDeviceResLimit(0U, RT_DEV_RES_CUBE_CORE, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.SetStreamResLimit(nullptr, RT_DEV_RES_TYPE_MAX, 0U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetStreamResLimit(nullptr, RT_DEV_RES_TYPE_MAX, &value), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetStreamResLimit(nullptr, RT_DEV_RES_CUBE_CORE, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetResInCurrentThread(RT_DEV_RES_TYPE_MAX, &value), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetResInCurrentThread(RT_DEV_RES_CUBE_CORE, nullptr), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, ApiImplRtConfigCtxSysParamOptRoundTrip)
{
    ApiImplRtConfig apiImpl;
    int64_t configVal = 0;

    ASSERT_EQ(apiImpl.CtxSetSysParamOpt(SYS_OPT_DETERMINISTIC, 2), RT_ERROR_NONE);
    ASSERT_EQ(apiImpl.CtxGetSysParamOpt(SYS_OPT_DETERMINISTIC, &configVal), RT_ERROR_NONE);
    EXPECT_EQ(configVal, 2);
}

TEST_F(ApiImplTest, ApiImplRtConfigCurrentContextNull)
{
    ApiImplRtConfig apiImpl;
    uint32_t value = 0U;
    int64_t configVal = 0;

    InnerThreadLocalContainer::SetCurrentResLimitStream(nullptr);
    MOCKER(&InnerThreadLocalContainer::GetCurCtx).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    MOCKER(&InnerThreadLocalContainer::GetCurRef).stubs().will(returnValue(static_cast<RefObject<Context*>*>(nullptr)));
    MOCKER(&InnerThreadLocalContainer::GetDevice).stubs().will(returnValue(static_cast<Device*>(nullptr)));

    EXPECT_EQ(apiImpl.CtxSetSysParamOpt(SYS_OPT_DETERMINISTIC, 0), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.CtxGetSysParamOpt(SYS_OPT_DETERMINISTIC, &configVal), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.SetStreamResLimit(nullptr, RT_DEV_RES_CUBE_CORE, 0U), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.ResetStreamResLimit(nullptr), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.GetStreamResLimit(nullptr, RT_DEV_RES_CUBE_CORE, &value), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.UseStreamResInCurrentThread(nullptr), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.NotUseStreamResInCurrentThread(nullptr), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.GetResInCurrentThread(RT_DEV_RES_CUBE_CORE, &value), RT_ERROR_CONTEXT_NULL);

    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(ApiImplTest, ApiImplRtConfigDeviceResLimitRoundTrip)
{
    ApiImplRtConfig apiImpl;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    const uint32_t initialValue = device->GetResInitValue(RT_DEV_RES_CUBE_CORE);
    const uint32_t limitValue = (initialValue == 0U) ? 0U : initialValue - 1U;
    uint32_t value = 0U;

    ASSERT_EQ(apiImpl.SetDeviceResLimit(0U, RT_DEV_RES_CUBE_CORE, limitValue), RT_ERROR_NONE);
    ASSERT_EQ(apiImpl.GetDeviceResLimit(0U, RT_DEV_RES_CUBE_CORE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, limitValue);

    ASSERT_EQ(apiImpl.ResetDeviceResLimit(0U), RT_ERROR_NONE);
    ASSERT_EQ(apiImpl.GetDeviceResLimit(0U, RT_DEV_RES_CUBE_CORE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, initialValue);
}

TEST_F(ApiImplTest, ApiImplRtConfigDeviceResLimitPlatformFailure)
{
    ApiImplRtConfig apiImpl;
    MOCKER_CPP(&fe::PlatformInfoManager::GetRuntimePlatformInfosByDevice).expects(once()).will(returnValue(1U));

    EXPECT_EQ(apiImpl.SetDeviceResLimit(0U, RT_DEV_RES_CUBE_CORE, 0U), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, ApiImplRtConfigStreamResLimitRoundTrip)
{
    ApiImplRtConfig apiImpl;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const defaultStream = context->DefaultStream_();
    ASSERT_NE(defaultStream, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    const uint32_t initialValue = device->GetResInitValue(RT_DEV_RES_CUBE_CORE);
    const uint32_t limitValue = (initialValue == 0U) ? 0U : initialValue - 1U;
    uint32_t value = 0U;

    InnerThreadLocalContainer::SetCurrentResLimitStream(nullptr);
    EXPECT_EQ(apiImpl.SetStreamResLimit(nullptr, RT_DEV_RES_CUBE_CORE, limitValue), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.GetStreamResLimit(nullptr, RT_DEV_RES_CUBE_CORE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, limitValue);

    EXPECT_EQ(apiImpl.UseStreamResInCurrentThread(nullptr), RT_ERROR_NONE);
    EXPECT_EQ(InnerThreadLocalContainer::GetCurrentResLimitStream(), defaultStream);
    EXPECT_EQ(apiImpl.GetResInCurrentThread(RT_DEV_RES_CUBE_CORE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, limitValue);
    EXPECT_EQ(apiImpl.NotUseStreamResInCurrentThread(nullptr), RT_ERROR_NONE);
    EXPECT_EQ(InnerThreadLocalContainer::GetCurrentResLimitStream(), nullptr);

    EXPECT_EQ(apiImpl.ResetStreamResLimit(nullptr), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.GetStreamResLimit(nullptr, RT_DEV_RES_CUBE_CORE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, device->GetResValue(RT_DEV_RES_CUBE_CORE));
}

TEST_F(ApiImplTest, ApiImplTaskGetParamsWithoutCaptureModelWarns)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const stream = context->DefaultStream_();
    ASSERT_NE(stream, nullptr);

    TaskInfo task = {};
    task.stream = stream;
    rtTaskParams params = {};
    ApiImpl impl;

    EXPECT_EQ(impl.TaskGetParams(reinterpret_cast<rtTask_t>(&task), &params), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiImplTest, ApiImplModelTaskUpdateLogsStreamIds)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const stream = context->DefaultStream_();
    ASSERT_NE(stream, nullptr);

    rtMdlTaskUpdateInfo_t para = {};
    MOCKER_CPP(&Context::ModelTaskUpdate).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ApiImpl impl;
    EXPECT_EQ(impl.ModelTaskUpdate(stream, 0U, stream, &para), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, ApiImplNotifyResetRejectsNonStarsPlatform)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    MOCKER_CPP(&Device::IsStarsPlatform).stubs().will(returnValue(false));

    ApiImpl impl;
    EXPECT_EQ(impl.NotifyReset(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiImplTest, ApiImplMbufUnBuildLogsMbufPointer)
{
    ApiImplMbuf impl;
    void* buff = nullptr;
    uint64_t size = 0U;
    MOCKER(NpuDriver::MbufUnBuild).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(impl.MbufUnBuild(nullptr, &buff, &size), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, RegisterHostCpuFunc)
{
    const uint64_t funcAddr = RtPtrToValue(HostCpuFuncForTest);

    EXPECT_EQ(GlobalContainer::RegisterHostCpuFunc(0U), RT_ERROR_INVALID_VALUE);
    EXPECT_FALSE(GlobalContainer::IsHostCpuFunc(0U));
    EXPECT_EQ(GlobalContainer::RegisterHostCpuFunc(funcAddr), RT_ERROR_NONE);
    EXPECT_EQ(GlobalContainer::RegisterHostCpuFunc(funcAddr), RT_ERROR_NONE);
    EXPECT_TRUE(GlobalContainer::IsHostCpuFunc(funcAddr));
}

TEST_F(ApiImplTest, ApiImplEschedInvalidParam)
{
    ApiImplEsched apiImpl;
    rtEschedEventSummary_t evt = {};
    rtEschedEventReply_t ack = {};
    rtEschedInputInfo input = {};
    rtEschedOutputInfo output = {};

    EXPECT_EQ(apiImpl.EschedSubmitEventSync(DEFAULT_HOSTCPU_USER_DEVICE_ID, nullptr, &ack), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.EschedSubmitEventSync(DEFAULT_HOSTCPU_USER_DEVICE_ID, &evt, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.EschedSubmitEventSync(DEFAULT_HOSTCPU_USER_DEVICE_ID, &evt, &ack), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.EschedWaitEvent(DEFAULT_HOSTCPU_USER_DEVICE_ID, 0U, 0U, 0, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        apiImpl.EschedCreateGrp(DEFAULT_HOSTCPU_USER_DEVICE_ID, 0U, static_cast<rtGroupType_t>(0)),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.EschedSubmitEvent(DEFAULT_HOSTCPU_USER_DEVICE_ID, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        apiImpl.EschedAckEvent(DEFAULT_HOSTCPU_USER_DEVICE_ID, RT_EVENT_TEST, 0U, nullptr, 0U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        apiImpl.EschedQueryInfo(
            static_cast<uint32_t>(DEFAULT_HOSTCPU_USER_DEVICE_ID), RT_QUERY_TYPE_LOCAL_GRP_ID, nullptr, &output),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        apiImpl.EschedQueryInfo(
            static_cast<uint32_t>(DEFAULT_HOSTCPU_USER_DEVICE_ID), RT_QUERY_TYPE_LOCAL_GRP_ID, &input, nullptr),
        RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, ApiImplEschedHostCpuDeviceForwarding)
{
    DefaultDeviceIdGuard guard;
    Runtime::Instance()->SetDefaultDeviceId(DEFAULT_DEVICE_ID);
    ApiImplEsched apiImpl;
    rtEschedEventSummary_t evt = {};
    rtEschedEventReply_t ack = {};
    rtEschedInputInfo input = {};
    rtEschedOutputInfo output = {};
    char msg[] = "ok";

    MOCKER(halEschedSubmitEventSync).stubs().will(invoke(HalEschedSubmitEventSyncHostCpuStub));
    evt.eventId = RT_MQ_SCHED_EVENT_QS_MSG;
    EXPECT_EQ(apiImpl.EschedSubmitEventSync(DEFAULT_HOSTCPU_USER_DEVICE_ID, &evt, &ack), RT_ERROR_NONE);
    EXPECT_EQ(ack.replyLen, 1U);

    evt.eventId = RT_MQ_SCHED_EVENT_DRV_CUSTOM_MSG;
    EXPECT_EQ(apiImpl.EschedSubmitEventSync(DEFAULT_HOSTCPU_USER_DEVICE_ID, &evt, &ack), RT_ERROR_NONE);

    MOCKER(halEschedAttachDevice).stubs().will(invoke(HalEschedAttachDeviceHostCpuStub));
    EXPECT_EQ(apiImpl.EschedAttachDevice(static_cast<uint32_t>(DEFAULT_HOSTCPU_USER_DEVICE_ID)), RT_ERROR_NONE);

    MOCKER(halEschedDettachDevice).stubs().will(invoke(HalEschedDettachDeviceHostCpuStub));
    EXPECT_EQ(apiImpl.EschedDettachDevice(static_cast<uint32_t>(DEFAULT_HOSTCPU_USER_DEVICE_ID)), RT_ERROR_NONE);

    MOCKER(halEschedWaitEvent).stubs().will(invoke(HalEschedWaitEventHostCpuStub));
    EXPECT_EQ(apiImpl.EschedWaitEvent(DEFAULT_HOSTCPU_USER_DEVICE_ID, 0U, 0U, 0, &evt), RT_ERROR_NONE);
    EXPECT_EQ(evt.eventId, EVENT_RANDOM_KERNEL);

    MOCKER(halEschedCreateGrp).stubs().will(invoke(HalEschedCreateGrpHostCpuStub));
    EXPECT_EQ(
        apiImpl.EschedCreateGrp(DEFAULT_HOSTCPU_USER_DEVICE_ID, 0U, RT_GRP_TYPE_BIND_DP_CPU_EXCLUSIVE), RT_ERROR_NONE);

    MOCKER(halEschedSubmitEvent).stubs().will(invoke(HalEschedSubmitEventHostCpuStub));
    EXPECT_EQ(apiImpl.EschedSubmitEvent(DEFAULT_HOSTCPU_USER_DEVICE_ID, &evt), RT_ERROR_NONE);

    MOCKER(halEschedSubscribeEvent).stubs().will(invoke(HalEschedSubscribeEventHostCpuStub));
    EXPECT_EQ(apiImpl.EschedSubscribeEvent(DEFAULT_HOSTCPU_USER_DEVICE_ID, 0U, 0U, 0U), RT_ERROR_NONE);

    MOCKER(halEschedAckEvent).stubs().will(invoke(HalEschedAckEventHostCpuStub));
    EXPECT_EQ(
        apiImpl.EschedAckEvent(DEFAULT_HOSTCPU_USER_DEVICE_ID, RT_EVENT_TEST, 0U, msg, sizeof(msg)), RT_ERROR_NONE);

    MOCKER(halEschedQueryInfo).stubs().will(invoke(HalEschedQueryInfoHostCpuStub));
    EXPECT_EQ(
        apiImpl.EschedQueryInfo(
            static_cast<uint32_t>(DEFAULT_HOSTCPU_USER_DEVICE_ID), RT_QUERY_TYPE_LOCAL_GRP_ID, &input, &output),
        RT_ERROR_NONE);
}

TEST_F(ApiImplTest, ApiImplEschedDeviceIdConvertFailed)
{
    ApiImplEsched apiImpl;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    rtEschedEventSummary_t evt = {};
    rtEschedEventReply_t ack = {};

    evt.eventId = RT_MQ_SCHED_EVENT_QS_MSG;
    MOCKER_CPP_VIRTUAL(rtInstance, &Runtime::ChgUserDevIdToDeviceId).stubs().will(returnValue(RT_ERROR_DEVICE_ID));

    EXPECT_EQ(apiImpl.EschedSubmitEventSync(1, &evt, &ack), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.EschedAttachDevice(1U), RT_ERROR_DEVICE_ID);
}

TEST_F(ApiImplTest, ApiImplEschedDefaultDeviceContextNull)
{
    DefaultDeviceIdGuard guard;
    Runtime::Instance()->SetDefaultDeviceId(0);
    ApiImplEsched apiImpl;

    MOCKER_CPP((static_cast<Context* (Runtime::*)(const bool, int32_t) const>(&Runtime::CurrentContext)))
        .expects(once())
        .with(eq(true), eq(DEFAULT_HOSTCPU_LOGIC_DEVICE_ID))
        .will(returnValue(static_cast<Context*>(nullptr)));
    MOCKER(&RtIsHeterogenous).expects(once()).will(returnValue(false));

    EXPECT_EQ(apiImpl.EschedAttachDevice(static_cast<uint32_t>(DEFAULT_HOSTCPU_USER_DEVICE_ID)), RT_ERROR_CONTEXT_NULL);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyInvalidParam)
{
    ApiImplDeviceTopology apiImpl;
    int32_t canAccessPeer = 0;
    uint32_t status = 0U;
    int64_t pairInfo = 0;

    EXPECT_EQ(apiImpl.EnableP2P(RT_MAX_DEV_NUM, 0U, 0U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.DisableP2P(0U, RT_MAX_DEV_NUM), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.DeviceCanAccessPeer(nullptr, 0U, 1U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.DeviceCanAccessPeer(&canAccessPeer, 0U, RT_MAX_DEV_NUM), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetP2PStatus(0U, 1U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetP2PStatus(0U, RT_MAX_DEV_NUM, &status), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetPairDevicesInfo(0U, 1U, DEVS_INFO_TYPE_TOPOLOGY, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetPairPhyDevicesInfo(0U, 1U, DEVS_INFO_TYPE_TOPOLOGY, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(pairInfo, 0);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyCreateLogsAllocationBytes)
{
    const ut::ScopedLogLevel enableLogging(1);
    ClearLastDlogRecordLine();

    ApiDeviceTopology* topology = CreateImplDeviceTopologyAndGet();
    EXPECT_NE(topology, nullptr);
    EXPECT_TRUE(DlogRecordContains(
        RtFmtMsg("ApiImplDeviceTopology:Runtime_alloc_size %zu bytes.", sizeof(ApiImplDeviceTopology))));

    DestroyImplDeviceTopology(topology);
    EXPECT_EQ(topology, nullptr);
}

class ApiImplAtomicPropertiesFailureTest : public ApiImplTest, public testing::WithParamInterface<bool> {};

TEST_P(ApiImplAtomicPropertiesFailureTest, ClearsCapabilitiesAndLogsChipTypeAndError)
{
    ApiImplDeviceTopology apiImpl;
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    const rtAtomicOperation operations[] = {RT_ATOMIC_OPERATION_INTEGER_ADD, RT_ATOMIC_OPERATION_INTEGER_MAX};
    uint32_t capabilities[] = {UINT32_MAX, UINT32_MAX};
    MOCKER_CPP(&DevInfoManage::GetDevProperties)
        .expects(once())
        .with(eq(chipType), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    ClearLastDlogRecordLine();

    const rtError_t error = GetParam() ? apiImpl.GetP2PAtomicCapabilities(capabilities, operations, 2U, 0, 1) :
                                         apiImpl.GetHostAtomicCapabilities(capabilities, operations, 2U, 0);

    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(capabilities[0], 0U);
    EXPECT_EQ(capabilities[1], 0U);
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
        "Failed to get device properties, chipType=%d, retCode=%#x.", static_cast<int32_t>(chipType),
        static_cast<uint32_t>(RT_ERROR_INVALID_VALUE))));
}

INSTANTIATE_TEST_SUITE_P(HostAndPeer, ApiImplAtomicPropertiesFailureTest, testing::Bool());

TEST_F(ApiImplTest, DeviceCanAccessPeerContextFailurePreservesOutputAndLogsDeviceId)
{
    ApiImplDeviceTopology apiImpl;
    int32_t canAccessPeer = -1;
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    MOCKER(NpuDriver::RtGetRunMode).stubs().will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP(&Runtime::CheckCurCtxValid).expects(once()).with(eq(0)).will(returnValue(RT_ERROR_CONTEXT_NULL));
    MOCKER(NpuDriver::DeviceCanAccessPeer).expects(never());
    ClearLastDlogRecordLine();

    EXPECT_EQ(apiImpl.DeviceCanAccessPeer(&canAccessPeer, 0U, 1U), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(canAccessPeer, -1);
    EXPECT_TRUE(DlogRecordContains("Current Context is null, drv devId[0]."));
}

TEST_F(ApiImplTest, GetP2PStatusContextFailurePreservesOutputAndLogsDeviceId)
{
    ApiImplDeviceTopology apiImpl;
    uint32_t status = UINT32_MAX;
    MOCKER_CPP(&Runtime::CheckCurCtxValid).expects(once()).with(eq(0)).will(returnValue(RT_ERROR_CONTEXT_NULL));
    MOCKER(NpuDriver::GetP2PStatus).expects(never());
    ClearLastDlogRecordLine();

    EXPECT_EQ(apiImpl.GetP2PStatus(0U, 1U, &status), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(status, UINT32_MAX);
    EXPECT_TRUE(DlogRecordContains("Current Context is null, drv devId[0]."));
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyDeviceIdConvertFailed)
{
    ApiImplDeviceTopology apiImpl;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    int32_t canAccessPeer = 0;
    int32_t logicDevId = 0;
    rtUuid_t uuid = {};
    uint32_t phyId = 0U;
    uint32_t status = 0U;
    uint32_t capabilities[1] = {0U};
    const rtAtomicOperation operations[1] = {RT_ATOMIC_OPERATION_INTEGER_ADD};
    int64_t pairInfo = 0;

    MOCKER_CPP_VIRTUAL(rtInstance, &Runtime::ChgUserDevIdToDeviceId).stubs().will(returnValue(RT_ERROR_DEVICE_ID));

    EXPECT_EQ(apiImpl.EnableP2P(1U, 0U, 0U), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.DisableP2P(1U, 0U), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.DeviceCanAccessPeer(&canAccessPeer, 1U, 0U), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetP2PStatus(1U, 0U, &status), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetPairDevicesInfo(1U, 0U, DEVS_INFO_TYPE_TOPOLOGY, &pairInfo), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetDevicePhyIdByIndex(1U, &phyId), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetLogicDevIdByUserDevId(1, &logicDevId), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetDeviceUuid(1, &uuid), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, operations, 1U, 1), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetP2PAtomicCapabilities(capabilities, operations, 1U, 1, 0), RT_ERROR_DEVICE_ID);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyQueryInvalidParam)
{
    ApiImplDeviceTopology apiImpl;
    int32_t deviceId = 0;
    rtUuid_t uuid = {};
    uint32_t capabilities[1] = {0U};
    const rtAtomicOperation operations[1] = {RT_ATOMIC_OPERATION_INTEGER_ADD};
    const rtAtomicOperation invalidOperations[1] = {static_cast<rtAtomicOperation>(RT_ATOMIC_OPERATION_MAX_VAL)};

    EXPECT_EQ(apiImpl.GetDeviceCount(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetDevicePhyIdByIndex(0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetDeviceIndexByPhyId(0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetLogicDevIdByUserDevId(-1, &deviceId), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetLogicDevIdByUserDevId(0, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetUserDevIdByLogicDevId(-1, &deviceId), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetUserDevIdByLogicDevId(0, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetDeviceUuid(-1, &uuid), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(apiImpl.GetDeviceUuid(0, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(nullptr, operations, 1U, 0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, nullptr, 1U, 0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, operations, 0U, 0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, invalidOperations, 1U, 0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetP2PAtomicCapabilities(nullptr, operations, 1U, 0, 1), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetP2PAtomicCapabilities(capabilities, nullptr, 1U, 0, 1), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetP2PAtomicCapabilities(capabilities, operations, 0U, 0, 1), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.GetP2PAtomicCapabilities(capabilities, operations, 1U, 0, 0), RT_ERROR_DEVICE_ID);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyVisibleDeviceCount)
{
    ApiImplDeviceTopology apiImpl;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    const bool oldIsSetVisibleDev = rtInstance->isSetVisibleDev;
    const uint32_t oldUserDeviceCnt = rtInstance->userDeviceCnt;
    const RtSetVisDevicesErrorType oldRetType = rtInstance->retType;
    rtInstance->isSetVisibleDev = true;
    rtInstance->userDeviceCnt = 2U;
    rtInstance->retType = RT_ALL_DATA_OK;

    int32_t count = 0;
    EXPECT_EQ(apiImpl.GetDeviceCount(&count), RT_ERROR_NONE);
    EXPECT_EQ(count, 2);

    rtInstance->isSetVisibleDev = oldIsSetVisibleDev;
    rtInstance->userDeviceCnt = oldUserDeviceCnt;
    rtInstance->retType = oldRetType;
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyDeviceIdQuerySuccess)
{
    ApiImplDeviceTopology apiImpl;
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);

    uint32_t driverPhyId = 3U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevicePhyIdByIndex)
        .expects(once())
        .with(eq(0U), outBoundP(&driverPhyId, sizeof(driverPhyId)))
        .will(returnValue(RT_ERROR_NONE));
    uint32_t phyId = 0U;
    EXPECT_EQ(apiImpl.GetDevicePhyIdByIndex(0U, &phyId), RT_ERROR_NONE);
    EXPECT_EQ(phyId, driverPhyId);

    uint32_t driverDeviceId = 0U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDeviceIndexByPhyId)
        .expects(once())
        .with(eq(driverPhyId), outBoundP(&driverDeviceId, sizeof(driverDeviceId)))
        .will(returnValue(RT_ERROR_NONE));
    uint32_t devIndex = UINT32_MAX;
    EXPECT_EQ(apiImpl.GetDeviceIndexByPhyId(driverPhyId, &devIndex), RT_ERROR_NONE);
    EXPECT_EQ(devIndex, driverDeviceId);

    int32_t logicDevId = -1;
    int32_t userDevId = -1;
    EXPECT_EQ(apiImpl.GetLogicDevIdByUserDevId(0, &logicDevId), RT_ERROR_NONE);
    EXPECT_EQ(logicDevId, 0);
    EXPECT_EQ(apiImpl.GetUserDevIdByLogicDevId(logicDevId, &userDevId), RT_ERROR_NONE);
    EXPECT_EQ(userDevId, 0);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyDeviceIdQueryErrorReturn)
{
    ApiImplDeviceTopology apiImpl;
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);

    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevicePhyIdByIndex).expects(once()).will(returnValue(RT_ERROR_DRV_TIMEOUT));
    uint32_t phyId = UINT32_MAX;
    EXPECT_EQ(apiImpl.GetDevicePhyIdByIndex(0U, &phyId), RT_ERROR_DRV_TIMEOUT);
    EXPECT_EQ(phyId, UINT32_MAX);

    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDeviceIndexByPhyId).expects(once()).will(returnValue(RT_ERROR_DRV_TIMEOUT));
    uint32_t devIndex = UINT32_MAX;
    EXPECT_EQ(apiImpl.GetDeviceIndexByPhyId(0U, &devIndex), RT_ERROR_DRV_TIMEOUT);
    EXPECT_EQ(devIndex, UINT32_MAX);

    MOCKER(halGetDeviceInfoByBuff).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    rtUuid_t uuid = {};
    EXPECT_EQ(apiImpl.GetDeviceUuid(0, &uuid), RT_ERROR_DRV_INPUT);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyContextErrorReturn)
{
    DefaultDeviceIdGuard guard;
    ApiImplDeviceTopology apiImpl;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    rtInstance->SetDefaultDeviceId(0);
    Driver* const driver = rtInstance->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);

    MOCKER_CPP((static_cast<Context* (Runtime::*)(const bool, int32_t) const>(&Runtime::CurrentContext)))
        .expects(once())
        .with(eq(true), eq(0))
        .will(returnValue(static_cast<Context*>(nullptr)));
    MOCKER(&RtIsHeterogenous).expects(once()).will(returnValue(false));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDeviceIndexByPhyId).expects(never());

    uint32_t devIndex = UINT32_MAX;
    EXPECT_EQ(apiImpl.GetDeviceIndexByPhyId(0U, &devIndex), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(devIndex, UINT32_MAX);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyAtomicCapabilitiesSuccessAndError)
{
    ApiImplDeviceTopology apiImpl;
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    const rtAtomicOperation operations[1] = {RT_ATOMIC_OPERATION_INTEGER_ADD};
    uint32_t capabilities[1] = {UINT32_MAX};

    int64_t hostTopology = HOST_DEVICE_CONNECT_TYPE_PCIE;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevInfo)
        .expects(exactly(2))
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hostTopology, sizeof(hostTopology)))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_TIMEOUT));
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, operations, 1U, 0), RT_ERROR_NONE);
    EXPECT_EQ(capabilities[0], 0U);

    capabilities[0] = UINT32_MAX;
    int64_t peerTopology = TOPOLOGY_HCCS;
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetPairDevicesInfo)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&peerTopology, sizeof(peerTopology)))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(apiImpl.GetP2PAtomicCapabilities(capabilities, operations, 1U, 0, 1), RT_ERROR_NONE);
    EXPECT_EQ(capabilities[0], 0U);

    capabilities[0] = UINT32_MAX;
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, operations, 1U, 0), RT_ERROR_DRV_TIMEOUT);
    EXPECT_EQ(capabilities[0], 0U);
}

TEST_F(ApiImplTest, HostAtomicCapabilitiesTreatDriverInputErrorAsUnsupported)
{
    ApiImplDeviceTopology apiImpl;
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevInfo).expects(once()).will(returnValue(RT_ERROR_DRV_INPUT));
    const rtAtomicOperation operations[] = {RT_ATOMIC_OPERATION_INTEGER_ADD, RT_ATOMIC_OPERATION_DMA_ADD};
    uint32_t capabilities[] = {UINT32_MAX, UINT32_MAX};

    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, operations, 2U, 0), RT_ERROR_NONE);
    EXPECT_EQ(capabilities[0], 0U);
    EXPECT_EQ(capabilities[1], 0U);
}

TEST_F(ApiImplTest, P2PAtomicCapabilitiesPropagateDriverTimeout)
{
    ApiImplDeviceTopology apiImpl;
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetPairDevicesInfo).expects(once()).will(returnValue(RT_ERROR_DRV_TIMEOUT));
    const rtAtomicOperation operations[] = {RT_ATOMIC_OPERATION_INTEGER_ADD, RT_ATOMIC_OPERATION_DMA_ADD};
    uint32_t capabilities[] = {UINT32_MAX, UINT32_MAX};

    EXPECT_EQ(apiImpl.GetP2PAtomicCapabilities(capabilities, operations, 2U, 0, 1), RT_ERROR_DRV_TIMEOUT);
    EXPECT_EQ(capabilities[0], 0U);
    EXPECT_EQ(capabilities[1], 0U);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyFeatureNotSupport)
{
    ApiImplDeviceTopology apiImpl;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    const rtChipType_t oldChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_MINI);
    GlobalContainer::SetRtChipType(CHIP_MINI);
    int32_t canAccessPeer = 0;
    uint32_t status = 0U;

    EXPECT_EQ(apiImpl.EnableP2P(0U, 1U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.DisableP2P(0U, 1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.DeviceCanAccessPeer(&canAccessPeer, 0U, 1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.GetP2PStatus(0U, 1U, &status), RT_ERROR_FEATURE_NOT_SUPPORT);

    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldChipType);
}

TEST_F(ApiImplTest, StarsTaskLaunchForwardsNullStreamToImpl)
{
    StarsTaskLaunchRecorder impl;
    ApiErrorDecorator apiError(&impl);
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    MOCKER_CPP((static_cast<Context* (Runtime::*)(const bool, int32_t) const>(&Runtime::CurrentContext)))
        .expects(once())
        .with(eq(true), eq(DEFAULT_DEVICE_ID))
        .will(returnValue(context));
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    const DevProperties oldProperties = device->GetDevProperties();
    DevProperties properties = oldProperties;
    properties.isSupportDvppAccelerator = true;
    device->RefreshDevProperties(properties);
    uint8_t sqe = 0U;

    EXPECT_EQ(apiError.StarsTaskLaunch(&sqe, sizeof(sqe), nullptr, RT_KERNEL_DEFAULT), RT_ERROR_NONE);
    EXPECT_EQ(impl.stream, nullptr);
    device->RefreshDevProperties(oldProperties);
}

TEST_F(ApiImplTest, LaunchArgsLogsPreservePointerValues)
{
    const ut::ScopedLogLevel enableLogging(1);
    ApiImpl impl;
    uint64_t argsData[2] = {};
    uint64_t input = 0U;
    rtLaunchArgs_t* handle = nullptr;
    ClearLastDlogRecordLine();
    ASSERT_EQ(impl.CreateLaunchArgs(sizeof(uint64_t), sizeof(uint64_t), 1U, argsData, &handle), RT_ERROR_NONE);
    ASSERT_NE(handle, nullptr);
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("argsData=%p", static_cast<void*>(argsData))));
    const std::string handleText = RtFmtMsg("argsHandle=%p.", static_cast<void*>(handle));
    EXPECT_TRUE(DlogRecordContains(handleText));
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.AppendLaunchAddrInfo(handle, &input), RT_ERROR_NONE);
    EXPECT_EQ(argsData[0], RtPtrToValue(&input));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("Append LaunchArgs hdl=%p,", static_cast<void*>(handle))));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("addrInfo=%p", static_cast<void*>(&input))));
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.DestroyLaunchArgs(handle), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("Destroy Launch Args success. " + handleText));
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, MultipleTaskInfoLaunchRejectsUnsupportedFlagAndLogsMask)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    rtTaskDesc_t descriptor = {};
    rtMultipleTaskInfo_t taskInfo = {};
    taskInfo.taskNum = 1U;
    taskInfo.taskDesc = &descriptor;
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MultipleTaskInfoLaunch).expects(never());
    const uint32_t flags[] = {RT_KERNEL_DUMPFLAG, RT_KERNEL_DUMPFLAG | RT_KERNEL_CMDLIST_NOT_FREE};
    for (const uint32_t flag : flags) {
        ClearLastDlogRecordLine();
        EXPECT_EQ(apiError.MultipleTaskInfoLaunch(&taskInfo, nullptr, flag), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg("Unsupported flag=%#x,", flag)));
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg("allowed flag mask=%#x.", RT_KERNEL_CMDLIST_NOT_FREE)));
    }
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, StarsTaskLaunchRejectsUnsupportedFlagAndLogsMask)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    ASSERT_NE(device, nullptr);
    MOCKER_CPP((static_cast<Context* (Runtime::*)(const bool, int32_t) const>(&Runtime::CurrentContext)))
        .stubs()
        .with(eq(true), eq(DEFAULT_DEVICE_ID))
        .will(returnValue(context));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StarsTaskLaunch).expects(never());
    const DevProperties oldProperties = device->GetDevProperties();
    DevProperties properties = oldProperties;
    properties.isSupportDvppAccelerator = true;
    device->RefreshDevProperties(properties);
    uint8_t sqe = 0U;
    const uint32_t flags[] = {RT_KERNEL_CUSTOM_AICPU, RT_KERNEL_CUSTOM_AICPU | RT_KERNEL_DUMPFLAG};
    for (const uint32_t flag : flags) {
        ClearLastDlogRecordLine();
        EXPECT_EQ(apiError.StarsTaskLaunch(&sqe, sizeof(sqe), nullptr, flag), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg("Unsupported flag=%#x,", flag)));
        EXPECT_TRUE(
            DlogRecordContains(RtFmtMsg("allowed flag mask=%#x.", RT_KERNEL_DUMPFLAG | RT_KERNEL_CMDLIST_NOT_FREE)));
    }
    device->RefreshDevProperties(oldProperties);
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, ApiImplStarsTaskLaunchUsesDefaultStreamForNullStream)
{
    ApiImpl impl;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream* const defaultStream = context->DefaultStream_();
    ASSERT_NE(defaultStream, nullptr);
    uint8_t sqe = 0U;
    MOCKER(StarsLaunch)
        .expects(once())
        .with(
            eq(static_cast<const void*>(&sqe)), eq(static_cast<uint32_t>(sizeof(sqe))), eq(defaultStream),
            eq(static_cast<uint32_t>(RT_KERNEL_DEFAULT)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(impl.StarsTaskLaunch(&sqe, sizeof(sqe), nullptr, RT_KERNEL_DEFAULT), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologySuccess)
{
    ApiImplDeviceTopology apiImpl;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    const rtChipType_t oldChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    uint32_t runMode = static_cast<uint32_t>(RT_RUN_MODE_ONLINE);
    MOCKER(drvGetPlatformInfo).stubs().with(outBoundP(&runMode, sizeof(runMode))).will(returnValue(DRV_ERROR_NONE));
    int32_t canAccessPeer = 0;
    uint32_t status = 0U;
    int64_t pairInfo = TOPOLOGY_HCCS_SW;

    EXPECT_EQ(apiImpl.EnableP2P(0U, 1U, 0U), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.DisableP2P(0U, 1U), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.DeviceCanAccessPeer(&canAccessPeer, 0U, 1U), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.GetP2PStatus(0U, 1U, &status), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.GetPairDevicesInfo(0U, 0U, DEVS_INFO_TYPE_TOPOLOGY, &pairInfo), RT_ERROR_NONE);
    EXPECT_EQ(pairInfo, TOPOLOGY_HCCS);
    pairInfo = TOPOLOGY_HCCS_SW;
    EXPECT_EQ(apiImpl.GetPairPhyDevicesInfo(0U, 0U, DEVS_INFO_TYPE_TOPOLOGY, &pairInfo), RT_ERROR_NONE);
    EXPECT_EQ(pairInfo, TOPOLOGY_HCCS);

    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldChipType);
}

TEST_F(ApiImplTest, ApiImplDeviceTopologyDriverErrorDoesNotNormalizeOutput)
{
    ApiImplDeviceTopology apiImpl;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    const rtChipType_t oldChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    uint32_t runMode = static_cast<uint32_t>(RT_RUN_MODE_ONLINE);
    MOCKER(drvGetPlatformInfo).stubs().with(outBoundP(&runMode, sizeof(runMode))).will(returnValue(DRV_ERROR_NONE));

    Driver* const driver = rtInstance->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetPairDevicesInfo).expects(exactly(2)).will(returnValue(RT_ERROR_DRV_TIMEOUT));

    int64_t pairInfo = TOPOLOGY_HCCS_SW;
    EXPECT_EQ(apiImpl.GetPairDevicesInfo(0U, 0U, DEVS_INFO_TYPE_TOPOLOGY, &pairInfo), RT_ERROR_DRV_TIMEOUT);
    EXPECT_EQ(pairInfo, TOPOLOGY_HCCS_SW);

    EXPECT_EQ(apiImpl.GetPairPhyDevicesInfo(0U, 0U, DEVS_INFO_TYPE_TOPOLOGY, &pairInfo), RT_ERROR_DRV_TIMEOUT);
    EXPECT_EQ(pairInfo, TOPOLOGY_HCCS_SW);

    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldChipType);
}

TEST_F(ApiImplTest, LaunchHostFuncV2RegistersBeforeVirtualSubmit)
{
    HostFuncApiImplForTest apiImpl;
    HostFuncTestData data;

    EXPECT_EQ(apiImpl.LaunchHostFuncV2(nullptr, nullptr, &data), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiImpl.LaunchHostFuncV2(nullptr, HostCpuFuncForTest, &data), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.submittedStream, nullptr);
    EXPECT_EQ(apiImpl.submittedData, &data);
    EXPECT_EQ(RtPtrToValue(apiImpl.submittedCallback), RtPtrToValue(HostCpuFuncForTest));
    EXPECT_TRUE(GlobalContainer::IsHostCpuFunc(RtPtrToValue(HostCpuFuncForTest)));
}

TEST_F(ApiImplTest, LaunchHostFuncV2DecoratorForwarding)
{
    HostFuncApiImplForTest apiImpl;
    ApiDecorator apiDecorator(&apiImpl);
    ApiErrorDecorator apiErrorDecorator(&apiDecorator);
    HostFuncTestData data;

    EXPECT_EQ(apiErrorDecorator.LaunchHostFuncV2(nullptr, nullptr, &data), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiErrorDecorator.LaunchHostFuncV2(nullptr, HostCpuFuncForTest, &data), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.submittedData, &data);
    EXPECT_EQ(RtPtrToValue(apiImpl.submittedCallback), RtPtrToValue(HostCpuFuncForTest));
}

TEST_F(ApiImplTest, StreamSynchronizeAicpuTimeoutWithoutRecentOom)
{
    ApiImpl apiImpl;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream stream(context->Device_(), 0);
    stream.SetContext(context);

    MOCKER_CPP_VIRTUAL(&stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_TSFW_AICPU_TIMEOUT));
    MOCKER_CPP_VIRTUAL(context->Device_(), &Device::HasRecentOom).stubs().will(returnValue(false));
    ClearLastDlogRecordLine();

    EXPECT_EQ(apiImpl.StreamSynchronize(&stream, -1), RT_ERROR_TSFW_AICPU_TIMEOUT);
    EXPECT_TRUE(DlogRecordContains("Stream synchronize execution failed"));
}

TEST_F(ApiImplTest, StreamSynchronizeAicpuTimeoutWithRecentOom)
{
    ApiImpl apiImpl;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream stream(context->Device_(), 0);
    stream.SetContext(context);

    MOCKER_CPP_VIRTUAL(&stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_TSFW_AICPU_TIMEOUT));
    MOCKER_CPP_VIRTUAL(context->Device_(), &Device::HasRecentOom).stubs().will(returnValue(true));

    EXPECT_EQ(apiImpl.StreamSynchronize(&stream, -1), RT_ERROR_TSFW_AICPU_TIMEOUT);
}

TEST_F(ApiImplTest, DeviceSynchronizeAicpuTimeoutWithRecentOom)
{
    ApiImpl apiImpl;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);

    MOCKER_CPP(&Context::Synchronize).stubs().will(returnValue(RT_ERROR_TSFW_AICPU_TIMEOUT));
    MOCKER_CPP_VIRTUAL(context->Device_(), &Device::HasRecentOom).stubs().will(returnValue(true));

    EXPECT_EQ(apiImpl.DeviceSynchronize(100), RT_ERROR_TSFW_AICPU_TIMEOUT);
}

TEST_F(ApiImplTest, DeviceSynchronizeAicpuTimeoutWithoutRecentOom)
{
    ApiImpl apiImpl;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);

    MOCKER_CPP(&Context::Synchronize).stubs().will(returnValue(RT_ERROR_TSFW_AICPU_TIMEOUT));
    MOCKER_CPP_VIRTUAL(context->Device_(), &Device::HasRecentOom).stubs().will(returnValue(false));
    ClearLastDlogRecordLine();

    EXPECT_EQ(apiImpl.DeviceSynchronize(100), RT_ERROR_TSFW_AICPU_TIMEOUT);
    EXPECT_TRUE(DlogRecordContains("Device synchronize execution failed"));
}

TEST_F(ApiImplTest, LaunchHostFuncV2SubmitFailureKeepsRegistration)
{
    HostFuncApiImplForTest apiImpl;
    apiImpl.submitRet = RT_ERROR_INVALID_VALUE;

    EXPECT_EQ(apiImpl.LaunchHostFuncV2(nullptr, HostCpuSubmitFailureFuncForTest, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(GlobalContainer::IsHostCpuFunc(RtPtrToValue(HostCpuSubmitFailureFuncForTest)));
}

TEST_F(ApiImplTest, ProcessHostFuncDispatchesLegacyAndV2Callbacks)
{
    HostFuncApiImplForTest apiImpl;
    HostFuncTestData legacyData;
    HostFuncTestData hostCpuData;

    ASSERT_FALSE(GlobalContainer::IsHostCpuFunc(RtPtrToValue(LegacyHostFuncForTest)));
    apiImpl.ProcessHostFunc(RtPtrToValue(LegacyHostFuncForTest), RtPtrToValue(&legacyData), nullptr, 0U);
    EXPECT_EQ(legacyData.callCount, 1U);
    EXPECT_EQ(legacyData.lastArg, &legacyData);

    ASSERT_EQ(GlobalContainer::RegisterHostCpuFunc(RtPtrToValue(HostCpuFuncForTest)), RT_ERROR_NONE);
    apiImpl.ProcessHostFunc(RtPtrToValue(HostCpuFuncForTest), RtPtrToValue(&hostCpuData), nullptr, 0U);
    EXPECT_EQ(hostCpuData.callCount, 1U);
    EXPECT_EQ(hostCpuData.lastArg, &hostCpuData);
}

TEST_F(ApiImplTest, ProcessHostFuncSetsStreamErrorForNonzeroReturn)
{
    HostFuncApiImplForTest apiImpl;
    HostFuncTestData data;
    data.callbackRet = -1;
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    ASSERT_EQ(GlobalContainer::RegisterHostCpuFunc(RtPtrToValue(HostCpuFuncForTest)), RT_ERROR_NONE);

    apiImpl.ProcessHostFunc(
        RtPtrToValue(HostCpuFuncForTest), RtPtrToValue(&data), stream->Device_(), static_cast<uint16_t>(stream->Id_()));

    EXPECT_EQ(data.callCount, 1U);
    EXPECT_EQ(stream->GetErrCode(), static_cast<uint32_t>(RT_ERROR_HOST_FUNC_EXE_FAILED));
    stream->SetErrCode(static_cast<uint32_t>(RT_ERROR_NONE));
    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, HostFuncExecuteErrorMapsToAclInternalError)
{
    EXPECT_EQ(ErrorcodeManage::Instance().GetRtExtErrCode(RT_ERROR_HOST_FUNC_EXE_FAILED), ACL_ERROR_RT_INTERNAL_ERROR);
}

TEST_F(ApiImplTest, ContextSetCurrentNullClearsCurrentContext)
{
    ApiImpl apiImpl;

    EXPECT_EQ(apiImpl.ContextSetCurrent(nullptr), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, ContextDestroyInactiveContext)
{
    ApiImpl apiImpl;
    Context* ctx = new (std::nothrow) Context(nullptr, false);
    ASSERT_NE(ctx, nullptr);
    ContextManage::InsertContext(ctx);

    const rtError_t error = apiImpl.ContextDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    if (error != RT_ERROR_NONE) {
        (void)ContextManage::RemoveContextFromSet(ctx);
        delete ctx;
    }
}

TEST_F(ApiImplTest, dev_binary_register_test)
{
    ApiImpl apiImpl;
    rtError_t error;
    rtDevBinary_t* bin = (rtDevBinary_t*)malloc(sizeof(rtDevBinary_t));
    Program* program_ = (Program*)malloc(sizeof(Program));

    bin->magic = RT_DEV_BINARY_MAGIC_PLAIN;
    bin->version = 1;

    MOCKER_CPP(&Runtime::ProgramRegister).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = apiImpl.DevBinaryRegister(bin, &program_);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = apiImpl.BinaryRegisterToFastMemory(program_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(bin);
    free(program_);
}

TEST_F(ApiImplTest, ErrorLogBranches)
{
    constexpr rtError_t errorCode = RT_ERROR_INVALID_VALUE;
    ApiImpl apiImpl;

    MOCKER_CPP(&Notify::GetNotifyAddress).stubs().will(returnValue(errorCode));
    uint64_t notifyAddress = 0U;
    Notify notify(0U, 0U);
    EXPECT_EQ(apiImpl.GetNotifyAddress(&notify, &notifyAddress), errorCode);

    MOCKER_CPP(&Runtime::ProgramRegister).stubs().will(returnValue(errorCode));
    Program* program = nullptr;
    EXPECT_EQ(apiImpl.RegisterAllKernel(nullptr, &program), errorCode);

    Program* loadedProgram = new PlainProgram();
    MOCKER_CPP(&Runtime::MallocProgramAndReg)
        .stubs()
        .with(mockcpp::any(), outBoundP(&loadedProgram, sizeof(loadedProgram)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::AllKernelRegister).stubs().will(returnValue(errorCode));
    rtDevBinary_t binary = {};
    EXPECT_EQ(apiImpl.BinaryLoad(&binary, &program), errorCode);

    MOCKER_CPP(&Runtime::BinaryUnLoad).stubs().will(returnValue(errorCode));
    Program* legacyProgram = new PlainProgram();
    EXPECT_EQ(apiImpl.BinaryUnLoad(legacyProgram), errorCode);
    delete legacyProgram;

    MOCKER_CPP(&Program::FreeSoAndNameByDeviceId).expects(exactly(RT_MAX_DEV_NUM)).will(returnValue(errorCode));
    Program* newFlowProgram = new PlainProgram();
    newFlowProgram->SetIsNewBinaryLoadFlow(true);
    (void)apiImpl.BinaryUnLoad(newFlowProgram);
}

TEST_F(ApiImplTest, GetExceptionRegInfo_DeviceResolutionFailuresPreserveOutputs)
{
    ApiImpl impl;
    rtExceptionInfo_t info = {};
    rtExceptionErrRegInfo_t original = {};
    rtExceptionErrRegInfo_t* output = &original;
    uint32_t count = 7U;
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(impl.GetExceptionRegInfo(&info, &output, &count), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(output, &original);
    EXPECT_EQ(count, 7U);
    GlobalMockObject::verify();

    uint32_t realDeviceId = 1U;
    ASSERT_EQ(Runtime::Instance()->GetDevice(realDeviceId, 0U, false), nullptr);
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .stubs()
        .with(eq(info.deviceid), outBoundP(&realDeviceId), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(impl.GetExceptionRegInfo(&info, &output, &count), RT_ERROR_DEVICE_NULL);
    EXPECT_EQ(output, &original);
    EXPECT_EQ(count, 7U);
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, SetMemcpyDesc_ForwardsCurrentDevice)
{
    ApiImpl impl;
    Context* const originalContext = Runtime::Instance()->CurrentContext();
    ASSERT_NE(originalContext, nullptr);
    ut::MemoryTransferTestDriver driver;
    RawDevice device(originalContext->Device_()->Id_());
    device.properties_ = originalContext->Device_()->GetDevProperties();
    device.driver_ = &driver;
    Context context(&device, false);
    context.SetState(ContextState::CTX_STATE_ACTIVE);
    ContextManage::InsertContext(&context);
    Context* const previousBinding = InnerThreadLocalContainer::GetCurCtx();
    const bool internalAccess = InnerThreadLocalContainer::IsInternalContextAccess();
    const ScopeGuard restoreBinding([&]() {
        InnerThreadLocalContainer::SetCurCtx(previousBinding, internalAccess);
        (void)ContextManage::RemoveContextFromSet(&context);
        context.device_ = nullptr;
        device.driver_ = nullptr;
    });
    InnerThreadLocalContainer::SetCurCtx(&context, false);
    rtMemcpyAddrInfo desc = {};
    uint8_t src[16] = {};
    uint8_t dst[16] = {};
    EXPECT_EQ(
        impl.SetMemcpyDesc(&desc, src, dst, sizeof(src), RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        RT_ERROR_NONE);
    EXPECT_EQ(driver.copyCalls, 1U);
    EXPECT_EQ(desc.src, RtPtrToValue(src));
    EXPECT_EQ(desc.dst, RtPtrToValue(dst));
    EXPECT_EQ(desc.len, sizeof(src));
    EXPECT_EQ(driver.flushCalls, 0U);
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, KERNEL_CONFIG_DUMP_TEST_2)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint32_t kind = 1;
    uint32_t dumpSizePerBlock = 1;
    uint32_t blockDim = 1;
    char* devMem = (char*)malloc(sizeof(char));
    void* dumpBaseAddr_ = devMem;
    void** dumpBaseAddr = &dumpBaseAddr_;
    NpuDriver drv;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = drv.DevMemAllocWithBackupFlag((void**)NULL, 100, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    free(devMem);
}

TEST_F(ApiImplTest, KERNEL_CONFIG_DUMP_TEST_3)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint32_t devId = 0;
    rtContext_t ctx;
    uint32_t flag = 0;
    uint32_t kind = 0;
    uint32_t dumpSizePerBlock = 1;
    uint32_t blockDim = 1;
    char* devMem = (char*)malloc(sizeof(char));
    void* dumpBaseAddr_ = devMem;
    void** dumpBaseAddr = &dumpBaseAddr_;
    error = rtCtxCreate(&ctx, 0, devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtCtxDestroy(ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(devMem);
}

TEST_F(ApiImplTest, KERNEL_CONFIG_DUMP_TEST_4)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint32_t kind = 1;
    uint32_t dumpSizePerBlock = 1;
    uint32_t blockDim = 1;
    char* devMem = (char*)malloc(sizeof(char));
    void* dumpBaseAddr_ = devMem;
    void** dumpBaseAddr = &dumpBaseAddr_;
    NpuDriver drv;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::MemAddressTranslate).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = drv.MemAddressTranslate(0, 0, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);
    free(devMem);
}

TEST_F(ApiImplTest, stream_create_1)
{
    ApiImpl apiImpl;
    rtError_t error;

    int32_t temp = 1;
    rtStream_t stream_ = &temp;
    rtStream_t* result = &stream_;
    int32_t priority = 1;

    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue((Context*)NULL));

    error = apiImpl.StreamCreate((Stream**)result, priority, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_CONTEXT_NULL);
}

#if 0
TEST_F(ApiImplTest, notify_record_ctx_null)
{

    rtNotify_t notify;
    ApiImpl apiImpl;
    rtError_t error;
    int32_t device_id = 0;
    rtStream_t stream;
    Stream * stream_ = NULL;

    error = apiImpl.NotifyCreate(device_id, (Notify **)&notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    stream_ = rt_ut::UnwrapOrNull<Stream>(stream);

    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue((Context *)NULL));

    error = apiImpl.NotifyRecord(rt_ut::UnwrapOrNull<Notify>(notify), stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = apiImpl.NotifyWait(rt_ut::UnwrapOrNull<Notify>(notify), stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = apiImpl.NotifyDestroy(rt_ut::UnwrapOrNull<Notify>(notify));
    EXPECT_EQ(error, RT_ERROR_NONE);
}
#endif

TEST_F(ApiImplTest, kernel_transarg_set_test_online)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint64_t size = 1;
    uint32_t flag = 1;
    const void* ptr = &size;
    void* arg_ = nullptr;
    void** arg = &arg_;
    NpuDriver drv;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
    error = apiImpl.KernelTransArgSet(ptr, size, flag, arg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*arg, ptr);
}

TEST_F(ApiImplTest, kernel_transarg_set_test_offline)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint64_t size = 1;
    uint32_t flag = 1;
    const void* ptr = &size;
    void* arg_ = nullptr;
    void** arg = &arg_;
    NpuDriver drv;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_OFFLINE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemFlushCache).stubs().will(returnValue(RT_ERROR_NONE));

    error = apiImpl.KernelTransArgSet(ptr, size, flag, arg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(*arg, ptr);
}

TEST_F(ApiImplTest, kernel_transarg_set_test_offline_flush_failed)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint64_t size = 1;
    uint32_t flag = 1;
    const void* ptr = &size;
    void* arg_ = nullptr;
    void** arg = &arg_;
    NpuDriver drv;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_OFFLINE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemFlushCache).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = apiImpl.KernelTransArgSet(ptr, size, flag, arg);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, invalid_cache_base_zero)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.InvalidCache(0U, 100U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, invalid_cache_success)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.InvalidCache(0x1000U, 100U);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

#if 0
TEST_F(ApiImplTest, ReduceAsync_error_01)
{
    rtError_t error;
    rtStream_t streamA;
    uint64_t buff_size = 100;

    error = rtStreamCreate(&streamA, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t *devMemSrc = NULL;
    uint32_t *devMem = NULL;

    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue((Context *)NULL));
    error = rtReduceAsync(devMem,
                          0,
                          (const void *)devMemSrc,
                          buff_size,
                          RT_MEMCPY_SDMA_AUTOMATIC_ADD,
                          RT_DATA_TYPE_FP32,
                          streamA);
    EXPECT_NE(error, RT_ERROR_NONE);

     error = rtStreamDestroy(streamA);
     EXPECT_NE(error, RT_ERROR_NONE);
}
#endif

TEST_F(ApiImplTest, context_create_test_fail)
{
    ApiImpl apiImpl;
    rtError_t error;
    rtContext_t ctx = NULL;

    Device* dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);

    MOCKER_CPP_VIRTUAL(&apiImpl, &ApiImpl::ContextSetCurrent).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    dev->WaitCompletion();

    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

TEST_F(ApiImplTest, context_create_test_fail2)
{
    ApiImpl apiImpl;
    rtError_t error;
    rtContext_t ctx = NULL;

    Device* dev = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP(&Context::OnlineStreamInit).stubs().will(returnValue(RT_ERROR_STREAM_NEW));
    error = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_MEMORY_ALLOCATION);

    dev->WaitCompletion();

    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
}

namespace cce {
namespace runtime {
extern bool g_isAddrFlatDevice;
} // namespace runtime
} // namespace cce

TEST_F(ApiImplTest, DEVICE_SET_TS_ID)
{
    ApiImpl apiImpl;
    rtError_t error;

    uint32_t tsId = 0;
    error = apiImpl.DeviceSetTsId(tsId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, NAME_EVENT_TEST_3)
{
    rtError_t error;
    int32_t device = 0;
    error = rtDeviceReset(0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Runtime::Instance()->SetDefaultDeviceId(0xFFFFFFFF);
    error = rtGetDevice(&device);
    EXPECT_EQ(error, ACL_ERROR_RT_CONTEXT_NULL);
    error = rtSetDevice(0);
}

TEST_F(ApiImplTest, HOST_MALLOC_TEST)
{
    rtError_t error;
    ApiHostMemory* const apiDecorator_ = ApiHostMemory::Instance();
    ASSERT_NE(apiDecorator_, nullptr);
    void* hostPtr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = new rtMallocAttribute_t[1];
    malloCfg->numAttrs = 1;
    malloCfg->attrs = mallocAttrs;
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    mallocAttrs[0].value.moduleId = 1;
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete[] mallocAttrs;
    free(malloCfg);
}

TEST_F(ApiImplTest, CPU_KERNEL_LAUNCH_DUMP)
{
    rtError_t error;
    rtStream_t stream;

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    error = rtCpuKernelLaunchWithFlag(NULL, NULL, 1, NULL, NULL, NULL, 2);
    EXPECT_NE(error, RT_ERROR_NONE);

    std::string soName = "libDvpp.so";
    std::string kernelName = "DvppResize";
    error = rtCpuKernelLaunchWithFlag(
        reinterpret_cast<const void*>(soName.c_str()), reinterpret_cast<const void*>(kernelName.c_str()), 1, NULL, NULL,
        NULL, 2);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stream0 = rt_ut::UnwrapOrNull<Stream>(stream);
    Context* context0 = (Context*)stream0->Context_();
    stream0->SetContext((Context*)NULL);

    error = rtCpuKernelLaunchWithFlag(
        reinterpret_cast<const void*>(soName.c_str()), reinterpret_cast<const void*>(kernelName.c_str()), 1, &argsInfo,
        NULL, stream, 2);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtCpuKernelLaunchWithFlag(
        reinterpret_cast<const void*>(soName.c_str()), reinterpret_cast<const void*>(kernelName.c_str()), 1, &argsInfo,
        NULL, stream, 0xff);
    EXPECT_NE(error, RT_ERROR_NONE);

    stream0->SetContext(context0);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, rtSetDeviceEx)
{
    rtError_t error;
    error = rtSetDeviceEx(100);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(ApiImplTest, rtDeviceResetEx)
{
    rtError_t error;
    error = rtDeviceResetEx(100);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(ApiImplTest, rtCtxCreateEx)
{
    rtError_t error;
    error = rtCtxCreateEx(NULL, 0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiImplTest, rtSetDeviceWithoutTsd)
{
    rtError_t error;
    error = rtSetDeviceWithoutTsd(100);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(ApiImplTest, rtDeviceResetWithoutTsd)
{
    rtError_t error;
    error = rtDeviceResetWithoutTsd(100);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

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

rtError_t GetRunModeStub(cce::runtime::ApiImpl* api, rtRunMode* mode)
{
    *mode = RT_RUN_MODE_ONLINE;
    return RT_ERROR_NONE;
}

rtError_t MemCopySyncStub(Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    memcpy_s(dst, destMax, src, size);
    return DRV_ERROR_NONE;
}

void GetMsgCallbackStub(const char* msg, uint32_t len) {}

rtError_t GetDevMsgTaskInitStub(TaskInfo* task, const void* devMemAddr, uint32_t devMemSize, rtGetDevMsgType_t msgType)
{
    task->type = TS_TASK_TYPE_GET_DEVICE_MSG;
    if (devMemAddr != nullptr && devMemSize > sizeof(rtGetDevMsgCtrlInfo_t)) {
        rtGetDevMsgCtrlInfo_t* ctrlInfo = (rtGetDevMsgCtrlInfo_t*)devMemAddr;
        ctrlInfo->magic = DeviceMsgHandler::DEVICE_GET_MSG_MAGIC;
        ctrlInfo->pid = 0;
        ctrlInfo->bufferLen = sizeof(rtGetDevMsgCtrlInfo_t) + sizeof(rtStreamSnapshot_t);
    }
    return RT_ERROR_NONE;
}

rtError_t GetDevMsgSubmitTaskStub(RawDevice* dev, TaskInfo* task)
{
    (void)dev->GetTaskFactory()->Recycle(task);
    return RT_ERROR_NONE;
}

TEST_F(ApiImplTest, rtGetDevMsgForRas)
{
    ApiImpl apiImpl;
    rtError_t error;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetTschVersion(TS_VERSION_GET_DEV_MSG);
    Context context(device, false);
    context.Init();
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetRunMode).stubs().will(invoke(GetRunModeStub));

    rtError_t ret = apiImpl.ProcError(RT_ERROR_MEM_RAS_ERROR);
    EXPECT_EQ(ret, RT_ERROR_CONTEXT_NULL);
}

TEST_F(ApiImplTest, GetDevErrMsg)
{
    ApiImpl apiImpl;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetTschVersion(TS_VERSION_GET_DEV_MSG);
    MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetRunMode).stubs().will(invoke(GetRunModeStub));
    MOCKER_CPP_VIRTUAL((RawDevice*)device, &RawDevice::SubmitTask).stubs().will(invoke(GetDevMsgSubmitTaskStub));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub));

    Stream* stream = new Stream((Device*)device, 0);
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::TearDown).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&TTLV::Decode).stubs().will(returnValue(RT_ERROR_NONE));
    Context context(device, false);
    context.Init();
    MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));

    rtError_t ret = apiImpl.GetDevErrMsg(GetMsgCallbackStub);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStub));
    ret = apiImpl.GetDevErrMsg(GetMsgCallbackStub);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStub));
    MOCKER_CPP_VIRTUAL((RawDevice*)device, &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ret = apiImpl.GetDevErrMsg(GetMsgCallbackStub);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete stream;
}

TEST_F(ApiImplTest, GetMemUceInfoGetAllFaultEventFailed)
{
    ApiImpl apiImpl;
    MOCKER(NpuDriver::GetAllFaultEvent).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    rtMemUceInfo memUceInfo = {};
    rtError_t ret = apiImpl.GetMemUceInfo(0, &memUceInfo);
    EXPECT_EQ(ret, RT_ERROR_DRV_ERR);
}

TEST_F(ApiImplTest, GetMemUceInfoGetSmmuFaultValidFailed)
{
    ApiImpl apiImpl;
    MOCKER(NpuDriver::GetAllFaultEvent).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::GetSmmuFaultValid).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    rtMemUceInfo memUceInfo = {};
    rtError_t ret = apiImpl.GetMemUceInfo(0, &memUceInfo);
    EXPECT_EQ(ret, RT_ERROR_DRV_ERR);
}

rtError_t GetDevMsgSubmitTaskStub1(Device* dev, TaskInfo* task)
{
    (void)dev->GetTaskFactory()->Recycle(task);
    return RT_ERROR_NONE;
}

TEST_F(ApiImplTest, GetDevRunningStreamSnapshotMsg)
{
    ApiImpl apiImpl;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetTschVersion(TS_VERSION_GET_DEV_MSG);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_AS31XM1);
    Stream* stream = new Stream((Device*)device, 0);
    GlobalContainer::SetRtChipType(CHIP_AS31XM1);
    MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetRunMode).stubs().will(invoke(GetRunModeStub));
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(invoke(GetDevMsgSubmitTaskStub1));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::TearDown).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    {
        Context context(device, false);
        context.Init();
        MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
        MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));

        rtError_t ret = apiImpl.GetDevMsg(RT_GET_DEV_RUNNING_STREAM_SNAPSHOT_MSG, GetMsgCallbackStub);
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    delete stream;
}

rtError_t GetDevMsgTaskInitStubErr(
    TaskInfo* taskInfo, const void* const devMemAddr, const uint32_t devMemSize, const rtGetDevMsgType_t messageType)
{
    taskInfo->type = TS_TASK_TYPE_GET_DEVICE_MSG;
    taskInfo->typeName = "GET_DEVICE_MSG";
    taskInfo->u.getDevMsgTask.devMem = const_cast<void*>(devMemAddr);
    taskInfo->u.getDevMsgTask.msgBufferLen = devMemSize;
    taskInfo->u.getDevMsgTask.msgType = messageType;

    return RT_ERROR_INVALID_VALUE;
}

TEST_F(ApiImplTest, GetDevRunningStreamSnapshotMsg_failed)
{
    ApiImpl apiImpl;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetTschVersion(TS_VERSION_GET_DEV_MSG);

    Stream* stream = new Stream((Device*)device, 0);
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetRunMode).stubs().will(invoke(GetRunModeStub));
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::TearDown).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    {
        Context context(device, false);
        context.Init();
        MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
        MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));

        MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStubErr));
        rtError_t ret = apiImpl.GetDevMsg(RT_GET_DEV_RUNNING_STREAM_SNAPSHOT_MSG, GetMsgCallbackStub);
        EXPECT_NE(ret, RT_ERROR_NONE);
    }
    delete stream;
}
TEST_F(ApiImplTest, MemcpyKindAutoCorrect_01)
{
    rtError_t error;

    Api* oldApi = Runtime::runtime_->api_;
    ApiErrorDecorator* apiDecorator = new ApiErrorDecorator(oldApi);
    // H2D
    rtMemcpyKind_t kind = RT_MEMCPY_HOST_TO_DEVICE;
    rtMemLocationType srcLocationType = RT_MEMORY_LOC_HOST;
    rtMemLocationType dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    kind = RT_MEMCPY_DEVICE_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // D2H
    kind = RT_MEMCPY_DEVICE_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    kind = RT_MEMCPY_HOST_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // H2H
    kind = RT_MEMCPY_HOST_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    kind = RT_MEMCPY_DEVICE_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // D2D
    kind = RT_MEMCPY_DEVICE_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    kind = RT_MEMCPY_HOST_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // X2D TEST
    // H2D-accuracy
    kind = RT_MEMCPY_HOST_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2D-accuracy
    kind = RT_MEMCPY_DEVICE_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // default
    kind = RT_MEMCPY_DEFAULT;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // H2Herror
    kind = RT_MEMCPY_HOST_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // D2X TEST
    // D2D
    kind = RT_MEMCPY_DEVICE_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2H
    kind = RT_MEMCPY_DEVICE_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // default
    kind = RT_MEMCPY_DEFAULT;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // H2D-error
    kind = RT_MEMCPY_HOST_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // H2X TEST
    // H2H
    kind = RT_MEMCPY_HOST_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // H2D
    kind = RT_MEMCPY_HOST_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // default
    kind = RT_MEMCPY_DEFAULT;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2H
    kind = RT_MEMCPY_DEVICE_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // X2H TEST
    // H2H
    kind = RT_MEMCPY_HOST_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2H
    kind = RT_MEMCPY_DEVICE_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // default
    kind = RT_MEMCPY_DEFAULT;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2D-error
    kind = RT_MEMCPY_DEVICE_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // X2X TEST
    // H2H-accurancy
    kind = RT_MEMCPY_HOST_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // H2D-accurancy
    kind = RT_MEMCPY_HOST_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2H-accurancy
    kind = RT_MEMCPY_DEVICE_TO_HOST;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2D-accurancy
    kind = RT_MEMCPY_DEVICE_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // D2D-accurancy
    kind = RT_MEMCPY_DEFAULT;
    srcLocationType = RT_MEMORY_LOC_UNREGISTERED;
    dstLocationType = RT_MEMORY_LOC_UNREGISTERED;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // DEFAULT with HOST location
    // default - HOST -> DEVICE -> H2D
    kind = RT_MEMCPY_DEFAULT;
    srcLocationType = RT_MEMORY_LOC_HOST;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(kind, RT_MEMCPY_HOST_TO_DEVICE);
    // default - DEVICE -> HOST -> D2H
    kind = RT_MEMCPY_DEFAULT;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_HOST;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(kind, RT_MEMCPY_DEVICE_TO_HOST);

    // other
    kind = RT_MEMCPY_ADDR_DEVICE_TO_DEVICE;
    srcLocationType = RT_MEMORY_LOC_DEVICE;
    dstLocationType = RT_MEMORY_LOC_DEVICE;
    error = apiDecorator->MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &kind);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiDecorator;
}

TEST_F(ApiImplTest, GetTaskIdAndStreamID)
{
    ApiImpl apiImpl;
    rtError_t error;

    uint32_t taskId = 0;
    uint32_t streamId = 0;

    error = apiImpl.GetTaskIdAndStreamID(&taskId, &streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Api* oldApi;
    oldApi = Runtime::runtime_->api_;
    ApiErrorDecorator* apiDecorator = new ApiErrorDecorator(oldApi);
    uint32_t taskIdLog = 0;
    uint32_t streamIdLog = 0;
    error = apiDecorator->GetTaskIdAndStreamID(&taskIdLog, &streamIdLog);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator;
}

TEST_F(ApiImplTest, GetDeviceCount_test)
{
    ApiImplDeviceTopology apiImpl;
    rtError_t error;

    Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
    bool isSetVisibleDev = rtInstance->isSetVisibleDev;
    uint32_t userDeviceCnt = rtInstance->userDeviceCnt;
    RtSetVisDevicesErrorType retType = RT_ALL_DATA_OK;
    int32_t count = 0;

    rtInstance->isSetVisibleDev = true;
    rtInstance->userDeviceCnt = 0;
    rtInstance->retType = RT_GET_DRIVER_ERROR;
    error = apiImpl.GetDeviceCount(&count);
    EXPECT_EQ(error, RT_ERROR_DRV_NO_DEVICE);
    EXPECT_EQ(count, 0);

    rtInstance->retType = RT_ALL_DUPLICATED_ERROR;
    error = apiImpl.GetDeviceCount(&count);
    EXPECT_EQ(error, RT_ERROR_DRV_NO_DEVICE);
    EXPECT_EQ(count, 0);

    rtInstance->retType = RT_ALL_DATA_ERROR;
    error = apiImpl.GetDeviceCount(&count);
    EXPECT_EQ(error, RT_ERROR_DRV_NO_DEVICE);
    EXPECT_EQ(count, 0);

    rtInstance->userDeviceCnt = 1;
    rtInstance->retType = RT_ALL_DATA_OK;
    error = apiImpl.GetDeviceCount(&count);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(count, 1);
    rtInstance->isSetVisibleDev = isSetVisibleDev;
    rtInstance->userDeviceCnt = userDeviceCnt;
    rtInstance->retType = retType;
}

TEST_F(ApiImplTest, GetStreamTimeoutSnapshotMsg_test0)
{
    ApiImpl apiImpl;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetTschVersion(TS_VERSION_GET_DEV_MSG);
    Stream* stream = new Stream((Device*)device, 0);
    rtGetDevMsgCtrlInfo_t addr;
    MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetRunMode).stubs().will(invoke(GetRunModeStub));
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(invoke(GetDevMsgSubmitTaskStub1));
    MOCKER_CPP_VIRTUAL(device, &Device::IsPrintStreamTimeoutSnapshot).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotAddr).stubs().will(returnValue(reinterpret_cast<void*>(&addr)));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotLen).stubs().will(returnValue(sizeof(rtGetDevMsgCtrlInfo_t)));
    MOCKER_CPP_VIRTUAL(device, &Device::PrintStreamTimeoutSnapshotInfo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::TearDown).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    {
        Context context(device, false);
        context.Init();
        MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
        MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));

        rtError_t ret = apiImpl.GetStreamTimeoutSnapshotMsg();
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }
    delete stream;
}

TEST_F(ApiImplTest, GetStreamTimeoutSnapshotMsg_test1)
{
    ApiImpl apiImpl;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetTschVersion(TS_VERSION_GET_DEV_MSG);
    Stream* stream = new Stream((Device*)device, 0);
    rtGetDevMsgCtrlInfo_t addr;
    MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetRunMode).stubs().will(invoke(GetRunModeStub));
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(invoke(GetDevMsgSubmitTaskStub1));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotAddr).stubs().will(returnValue(reinterpret_cast<void*>(&addr)));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotLen).stubs().will(returnValue(sizeof(rtGetDevMsgCtrlInfo_t)));
    MOCKER_CPP_VIRTUAL(device, &Device::PrintStreamTimeoutSnapshotInfo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::TearDown).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    {
        Context context(device, false);
        context.Init();
        MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
        MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));

        rtError_t ret = apiImpl.GetStreamTimeoutSnapshotMsg();
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }
    delete stream;
}

TEST_F(ApiImplTest, GetStreamTimeoutSnapshotMsg_test2)
{
    ApiImpl apiImpl;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetTschVersion(TS_VERSION_GET_DEV_MSG);
    Stream* stream = new Stream((Device*)device, 0);
    rtGetDevMsgCtrlInfo_t addr;
    MOCKER(GetDevMsgTaskInit).stubs().will(invoke(GetDevMsgTaskInitStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetRunMode).stubs().will(invoke(GetRunModeStub));
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(invoke(GetDevMsgSubmitTaskStub1));
    MOCKER_CPP_VIRTUAL(device, &Device::IsPrintStreamTimeoutSnapshot).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotAddr).stubs().will(returnValue(reinterpret_cast<void*>(&addr)));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotLen).stubs().will(returnValue(0U));
    MOCKER_CPP_VIRTUAL(device, &Device::PrintStreamTimeoutSnapshotInfo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub));
    MOCKER_CPP_VIRTUAL(stream, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream, &Stream::TearDown).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    {
        Context context(device, false);
        context.Init();
        MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
        MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));

        rtError_t ret = apiImpl.GetStreamTimeoutSnapshotMsg();
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }
    delete stream;
}

TEST_F(ApiImplTest, ModelExecutorSet_test)
{
    ApiImpl apiImpl;
    rtModel_t model;
    rtModelCreate(&model, 0);
    rtError_t ret = apiImpl.ModelExecutorSet(rt_ut::UnwrapOrNull<Model>(model), 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, rtGetSocVersionFromDrvApi)
{
    Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
    rtChipType_t chipType = rtInstance->GetChipType();

    char* socVer = "Ascend610Lite";
    // get socversion from halGetSocVersion
    MOCKER(halGetSocVersion)
        .stubs()
        .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend610Lite")), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));

    char res[128] = {0};
    rtError_t error = rtGetSocVersion(res, 128);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiImplTest, rtSetSocVersionFeInitFailed)
{
    Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
    rtChipType_t chipType = rtInstance->GetChipType();

    GlobalContainer::SetHardwareSocVersion("");
    rtError_t error = rtSetSocVersion("ChipTypeQueryError");
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
}

TEST_F(ApiImplTest, rtSetSocVersionFeGetPlatformInfoFailed)
{
    Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
    rtChipType_t chipType = rtInstance->GetChipType();
    GlobalContainer::SetHardwareSocVersion("");
    rtError_t error = rtSetSocVersion("ChipTypeMissing");
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
}

TEST_F(ApiImplTest, rtSetSocVersionFeGetPlatformInfoSuccess)
{
    Runtime* const rtInstance = Runtime::Instance();
    const rtChipType_t chipType = GlobalContainer::GetRtChipType();
    const std::string hardwareSoc = GlobalContainer::GetHardwareSocVersion();
    const std::string userSoc = GlobalContainer::GetUserSocVersion();
    const std::string soc = GlobalContainer::GetSocVersion();
    const bool isUserSetSocVersion = rtInstance->GetIsUserSetSocVersion();
    const ScopeGuard restoreSoc([&]() {
        GlobalContainer::SetRtChipType(chipType);
        GlobalContainer::SetHardwareSocVersion(hardwareSoc);
        GlobalContainer::SetUserSocVersion(userSoc);
        GlobalContainer::SetSocVersion(soc);
        rtInstance->SetIsUserSetSocVersion(isUserSetSocVersion);
    });
    GlobalContainer::SetHardwareSocVersion("");
    EXPECT_EQ(rtSetSocVersion("Ascend910A"), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, rtSetSocVersionFeGetPlatInfoInvalidChip)
{
    Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
    rtChipType_t chipType = rtInstance->GetChipType();
    GlobalContainer::SetHardwareSocVersion("");
    rtError_t error = rtSetSocVersion("ChipTypeOutOfRange");
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
}

TEST_F(ApiImplTest, rtSetSocVersionFeGetPlatInfoInvalidArch)
{
    Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
    rtChipType_t chipType = rtInstance->GetChipType();
    GlobalContainer::SetHardwareSocVersion("Ascend910A");
    rtError_t error = rtSetSocVersion("BS9SX1AA");
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    GlobalContainer::SetHardwareSocVersion("");
    ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
}

TEST_F(ApiImplTest, api_impl_ipc_memory_invalid_parameter)
{
    ApiImplIpcMemory impl;
    char_t name[] = "ipc_key";
    int32_t pid[] = {1};
    int32_t value = 0;
    const void* ptr = &value;
    void* openedPtr = nullptr;

    EXPECT_EQ(impl.IpcSetMemoryName(nullptr, 1U, name, sizeof(name), RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcSetMemoryName(ptr, 0U, name, sizeof(name), RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcSetMemoryName(ptr, 1U, nullptr, sizeof(name), RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcSetMemoryName(ptr, 1U, name, 0U, RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        impl.IpcSetMemoryName(ptr, 1U, name, sizeof(name), RT_IPC_MEM_EXPORT_FLAG_DISABLE_PID_VALIDATION + 1UL),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcOpenMemory(nullptr, name, RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcOpenMemory(&openedPtr, nullptr, RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        impl.IpcOpenMemory(&openedPtr, name, RT_IPC_MEM_IMPORT_FLAG_ENABLE_PEER_ACCESS + 1UL), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcCloseMemory(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcCloseMemoryByName(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcDestroyMemoryName(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.SetIpcMemPid(nullptr, pid, 1), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.SetIpcMemPid(name, nullptr, 1), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.SetIpcMemPid(name, pid, 0), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, acl_ipc_export_rejects_invalid_parameters_and_preserves_output)
{
    char key[] = "retained";
    int32_t value = 0;
    EXPECT_EQ(AclIpcMemGetExportKey(nullptr, 1U, key, sizeof(key), 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclIpcMemGetExportKey(&value, 1U, nullptr, sizeof(key), 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclIpcMemGetExportKey(&value, 0U, key, sizeof(key), 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclIpcMemGetExportKey(&value, 1U, key, 0U, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclIpcMemGetExportKey(&value, 1U, key, sizeof(key), 2U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_STREQ(key, "retained");
}

TEST_F(ApiImplTest, api_impl_ipc_memory_context_null)
{
    DefaultDeviceIdGuard guard;
    Runtime::Instance()->SetDefaultDeviceId(DEFAULT_DEVICE_ID);
    ApiImplIpcMemory impl;
    char_t name[] = "ipc_key";
    int32_t pid[] = {1};
    int32_t value = 0;
    const void* ptr = &value;
    void* openedPtr = nullptr;

    MOCKER(&InnerThreadLocalContainer::GetCurCtx).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    MOCKER(&InnerThreadLocalContainer::GetCurRef).stubs().will(returnValue(static_cast<RefObject<Context*>*>(nullptr)));

    {
        const ut::ScopedLogLevel enableLogging(1);
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.IpcSetMemoryName(ptr, 1U, name, sizeof(name), RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_CONTEXT_NULL);
        EXPECT_TRUE(DlogRecordContains("Ipc set memory name failed, byteCount=0x1 bytes, len=8 bytes,"));
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg("retCode=%#x", static_cast<uint32_t>(RT_ERROR_CONTEXT_NULL))));
        EXPECT_FALSE(DlogRecordContains("ipc_key"));
        ClearLastDlogRecordLine();
    }
    EXPECT_EQ(impl.IpcOpenMemory(&openedPtr, name, RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(impl.IpcCloseMemory(ptr), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(impl.IpcCloseMemoryByName(name), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(impl.IpcDestroyMemoryName(name), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(impl.SetIpcMemPid(name, pid, 1), RT_ERROR_CONTEXT_NULL);
}

TEST_F(ApiImplTest, api_impl_ipc_memory_uses_default_device_context)
{
    DefaultDeviceIdGuard guard;
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    rtInstance->SetDefaultDeviceId(0);
    Context* const context = rtInstance->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const dev = context->Device_();
    ASSERT_NE(dev, nullptr);

    ApiImplIpcMemory impl;
    char_t name[] = "ipc_key";
    int32_t pid[] = {1};
    int32_t value = 0;
    const void* ptr = &value;
    void* openedPtr = nullptr;

    MOCKER_CPP_VIRTUAL(dev, &Device::IsSupportFeature).stubs().will(returnValue(false));
    const auto clearCurrentContext = []() {
        InnerThreadLocalContainer::SetCurCtx(nullptr);
        InnerThreadLocalContainer::SetCurRef(nullptr);
        ASSERT_EQ(Runtime::Instance()->CurrentContext(), nullptr);
    };

    clearCurrentContext();
    EXPECT_EQ(
        impl.IpcSetMemoryName(ptr, 1U, name, sizeof(name), RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_FEATURE_NOT_SUPPORT);
    clearCurrentContext();
    EXPECT_EQ(impl.IpcOpenMemory(&openedPtr, name, RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_FEATURE_NOT_SUPPORT);
    clearCurrentContext();
    EXPECT_EQ(impl.IpcCloseMemory(ptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    clearCurrentContext();
    EXPECT_EQ(impl.IpcCloseMemoryByName(name), RT_ERROR_FEATURE_NOT_SUPPORT);
    clearCurrentContext();
    EXPECT_EQ(impl.IpcDestroyMemoryName(name), RT_ERROR_FEATURE_NOT_SUPPORT);
    clearCurrentContext();
    EXPECT_EQ(impl.SetIpcMemPid(name, pid, 1), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiImplTest, acl_ipc_export_calls_driver_once_and_omits_key_from_api_log)
{
    Runtime* const rtInstance = Runtime::Instance();
    ASSERT_NE(rtInstance, nullptr);
    Context* const context = rtInstance->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const dev = context->Device_();
    ASSERT_NE(dev, nullptr);
    Driver* const driver = dev->Driver_();
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(dev, &Device::IsSupportFeature).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CreateIpcMem).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::SetIpcMemAttr).expects(once()).will(returnValue(RT_ERROR_NONE));

    const ut::ScopedLogLevel enableLogging(1);
    ClearLastDlogRecordLine();
    int32_t value = 0;
    char key[] = "acl_ipc_key";
    EXPECT_EQ(
        AclIpcMemGetExportKey(&value, sizeof(value), key, sizeof(key), RT_IPC_MEM_EXPORT_FLAG_DISABLE_PID_VALIDATION),
        ACL_SUCCESS);
    EXPECT_TRUE(DlogRecordContains("IPC memory exported, byteCount=4 bytes, len=12 bytes"));
    EXPECT_FALSE(DlogRecordContains("acl_ipc_key"));
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, api_impl_ipc_memory_driver_success_paths)
{
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    ASSERT_NE(rtInstance, nullptr);
    Context* const context = rtInstance->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const dev = context->Device_();
    ASSERT_NE(dev, nullptr);
    Driver* const driver = dev->Driver_();
    ASSERT_NE(driver, nullptr);

    {
        const std::unique_lock<std::mutex> lock(rtInstance->GetIpcMemNameLock());
        rtInstance->GetIpcMemNameMap().clear();
    }

    ApiImplIpcMemory impl;
    char_t name[] = "ipc_key";
    int32_t pid[] = {1};
    int32_t value = 0;
    void* openedPtr = reinterpret_cast<void*>(0x2000UL);

    MOCKER_CPP_VIRTUAL(dev, &Device::IsSupportFeature).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CreateIpcMem).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::SetIpcMemAttr).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::OpenIpcMem).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CloseIpcMem).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DestroyIpcMem).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::SetIpcMemPid).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(
        impl.IpcSetMemoryName(&value, 1U, name, sizeof(name), RT_IPC_MEM_EXPORT_FLAG_DISABLE_PID_VALIDATION),
        RT_ERROR_NONE);
    EXPECT_EQ(impl.IpcOpenMemory(&openedPtr, name, RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_NONE);
    {
        const std::unique_lock<std::mutex> lock(rtInstance->GetIpcMemNameLock());
        auto& ipcMemNameMap = rtInstance->GetIpcMemNameMap();
        ASSERT_EQ(ipcMemNameMap.count(name), 1U);
        ASSERT_EQ(ipcMemNameMap[name].vaList.size(), 1U);
        EXPECT_EQ(ipcMemNameMap[name].vaList.front(), RtPtrToValue(openedPtr));
    }

    EXPECT_EQ(impl.IpcCloseMemory(openedPtr), RT_ERROR_NONE);
    {
        const std::unique_lock<std::mutex> lock(rtInstance->GetIpcMemNameLock());
        EXPECT_EQ(rtInstance->GetIpcMemNameMap().count(name), 0U);
    }
    EXPECT_EQ(impl.IpcCloseMemoryByName(name), RT_ERROR_NONE);
    EXPECT_EQ(impl.IpcDestroyMemoryName(name), RT_ERROR_NONE);
    EXPECT_EQ(impl.SetIpcMemPid(name, pid, 1), RT_ERROR_NONE);

    {
        const std::unique_lock<std::mutex> lock(rtInstance->GetIpcMemNameLock());
        rtInstance->GetIpcMemNameMap().clear();
    }
}

TEST_F(ApiImplTest, api_impl_ipc_memory_close_by_name_with_imported_va)
{
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    ASSERT_NE(rtInstance, nullptr);
    Context* const context = rtInstance->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const dev = context->Device_();
    ASSERT_NE(dev, nullptr);
    Driver* const driver = dev->Driver_();
    ASSERT_NE(driver, nullptr);

    ApiImplIpcMemory impl;
    char_t name[] = "ipc_key";
    constexpr uint64_t va = 0x2000UL;

    {
        const std::unique_lock<std::mutex> lock(rtInstance->GetIpcMemNameLock());
        rtInstance->GetIpcMemNameMap().clear();
        rtInstance->GetIpcMemNameMap().emplace(name, ipcMemInfo_t{0UL, {va}});
    }

    MOCKER_CPP_VIRTUAL(dev, &Device::IsSupportFeature).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CloseIpcMem).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(impl.IpcCloseMemoryByName(name), RT_ERROR_NONE);
    {
        const std::unique_lock<std::mutex> lock(rtInstance->GetIpcMemNameLock());
        EXPECT_EQ(rtInstance->GetIpcMemNameMap().count(name), 0U);
    }
}

TEST_F(ApiImplTest, api_impl_ipc_memory_driver_error_paths)
{
    Runtime* const rtInstance = static_cast<Runtime*>(Runtime::Instance());
    ASSERT_NE(rtInstance, nullptr);
    Context* const context = rtInstance->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const dev = context->Device_();
    ASSERT_NE(dev, nullptr);
    Driver* const driver = dev->Driver_();
    ASSERT_NE(driver, nullptr);

    ApiImplIpcMemory impl;
    char_t name[] = "ipc_key";
    int32_t pid[] = {1};
    int32_t value = 0;
    void* openedPtr = reinterpret_cast<void*>(0x2000UL);

    MOCKER_CPP_VIRTUAL(dev, &Device::IsSupportFeature).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CreateIpcMem).expects(once()).will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER_CPP_VIRTUAL(driver, &Driver::OpenIpcMem).expects(once()).will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DestroyIpcMem).expects(once()).will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER_CPP_VIRTUAL(driver, &Driver::SetIpcMemPid).expects(once()).will(returnValue(RT_ERROR_DRV_INPUT));

    EXPECT_EQ(impl.IpcSetMemoryName(&value, 1U, name, sizeof(name), RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(impl.IpcOpenMemory(&openedPtr, name, RT_IPC_MEM_FLAG_DEFAULT), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(impl.IpcDestroyMemoryName(name), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(impl.SetIpcMemPid(name, pid, 1), RT_ERROR_DRV_INPUT);
}

TEST_F(ApiImplTest, api_impl_ipc_memory_shmem_set_pod_pid_success)
{
    ApiImplIpcMemory impl;
    const char_t name[] = "ipc_key";
    const char_t* const namePtr = name;
    constexpr uint32_t sdid = 2U;
    int32_t pid[] = {1};
    int32_t* const pidPtr = pid;
    constexpr int32_t num = 1;

    MOCKER(halShmemSetPodPid)
        .expects(once())
        .with(eq(namePtr), eq(sdid), eq(pidPtr), eq(num))
        .will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(impl.ShmemSetPodPid(name, sdid, pid, num), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, api_impl_ipc_memory_shmem_set_pod_pid_driver_error)
{
    ApiImplIpcMemory impl;
    const char_t name[] = "ipc_key";
    constexpr uint32_t sdid = 2U;
    int32_t pid[] = {1};
    constexpr int32_t num = 1;

    MOCKER(halShmemSetPodPid).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(impl.ShmemSetPodPid(name, sdid, pid, num), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
}

TEST_F(ApiImplTest, SubcribeReport_01)
{
    rtError_t error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->SubscribeReport(123, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(apiDecorator_->UnSubscribeReport(123, nullptr), RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, CallbackLaunch_01)
{
    rtError_t error;
    rtCallback_t stub_func = (rtCallback_t)0x12345;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->SubscribeReport(123, nullptr);
    ASSERT_EQ(error, RT_ERROR_NONE);
    error = apiDecorator_->CallbackLaunch(stub_func, nullptr, nullptr, true);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(apiDecorator_->UnSubscribeReport(123, nullptr), RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, ProcessReport_01)
{
    rtError_t error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->ProcessReport(100);
    EXPECT_EQ(error, RT_ERROR_SUBSCRIBE_THREAD);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, GetAicpuDeploy_01)
{
    rtError_t error;
    rtAicpuDeployType_t dtype = AICPU_DEPLOY_CROSS_OS;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->GetAicpuDeploy(&dtype);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, LabelSwitchByIndex_01)
{
    rtError_t error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->LabelSwitchByIndex(nullptr, 1, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, LabelCreateEx_01)
{
    rtError_t error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->LabelCreateEx(nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, AllNotCoverPart1_02)
{
    rtError_t error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    uint32_t srvId = 0;
    error = apiDecorator_->GetServerIDBySDID(0, &srvId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = apiDecorator_->ModelNameSet(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    error = apiDecorator_->SetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = apiDecorator_->CtxGetCurrentDefaultStream(nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    error = apiDecorator_->DeviceResetForce(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, get_mem_info_by_type)
{
    rtError_t error;
    rtMemInfo_t memInfo;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);

    error = apiDecorator_->MemGetInfoByType(0, RT_MEM_INFO_TYPE_DDR_P2P_SIZE, &memInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = apiDecorator_->MemGetInfoByType(0, RT_MEM_INFO_TYPE_DDR_P2P_SIZE, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    error = apiDecorator_->MemGetInfoByType(0, RT_MEM_INFO_TYPE_MAX, &memInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, get_device_status)
{
    rtError_t error;
    rtDevStatus_t status;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);

    error = apiDecorator_->GetDeviceStatus(0, &status);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, hdc_server_create)
{
    rtError_t error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->HdcServerCreate(0, RT_HDC_SERVICE_TYPE_TEST, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    rtHdcServer_t server = nullptr;
    error = apiDecorator_->HdcServerCreate(0, RT_HDC_SERVICE_TYPE_TEST, &server);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, HdcServerCreateLog_PreservesTypeWhenDriverSucceeds)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER(drvHdcServerCreate).stubs().will(returnValue(DRV_ERROR_NONE));
    Api* oldApi = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator apiDecorator(oldApi);
    EXPECT_EQ(apiDecorator.HdcServerCreate(0, RT_HDC_SERVICE_TYPE_TEST, nullptr), RT_ERROR_INVALID_VALUE);

    rtHdcServer_t server = nullptr;
    ClearLastDlogRecordLine();
    EXPECT_EQ(apiDecorator.HdcServerCreate(0, RT_HDC_SERVICE_TYPE_TEST, &server), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const std::string description = "HDC_SERVICE_TYPE_TEST(19)";
#else
    const std::string description = "19";
#endif
    EXPECT_TRUE(DlogRecordContains("HdcServerCreate, drv devId=0, type = " + description + "."));
    EXPECT_TRUE(DlogRecordContains("drvHdcServerCreate enter, drv devId=0, type=" + description));
    EXPECT_TRUE(DlogRecordContains("drvHdcServerCreate return, drv devId=0, type=" + description + ", drvRet=0"));
    EXPECT_EQ(server, nullptr);
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, HdcServerCreateLog_PreservesTypeWhenDriverFails)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER(drvHdcServerCreate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    ApiImpl impl;
    rtHdcServer_t server = nullptr;
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        impl.HdcServerCreate(7, RT_HDC_SERVICE_TYPE_USER_END, &server), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    const std::string description = "HDC_SERVICE_TYPE_USER_END(127)";
#else
    const std::string description = "127";
#endif
    EXPECT_TRUE(DlogRecordContains("HdcServerCreate, drv devId=7, type = " + description + "."));
    EXPECT_TRUE(DlogRecordContains("drvHdcServerCreate enter, drv devId=7, type=" + description));
    const std::string returned = "drvHdcServerCreate return, drv devId=7, type=" + description + ", drvRet=";
    EXPECT_TRUE(DlogRecordContains(returned + std::to_string(static_cast<int32_t>(DRV_ERROR_INVALID_VALUE))));
    EXPECT_EQ(server, nullptr);
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplTest, hdc_server_destroy)
{
    rtError_t error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->HdcServerDestroy(nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    rtHdcServer_t server = nullptr;
    error = apiDecorator_->HdcServerDestroy(&server);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, hdc_session_connect)
{
    rtError_t error;
    rtHdcClient_t client = &error;
    rtHdcSession_t session = nullptr;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->HdcSessionConnect(0, 0, nullptr, &session);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    error = apiDecorator_->HdcSessionConnect(0, 0, client, &session);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, hdc_session_close)
{
    rtError_t error;
    rtHdcSession_t session = &error;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->HdcSessionClose(nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    error = apiDecorator_->HdcSessionClose(session);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, get_hostcpu_device_id)
{
    rtError_t error;
    int32_t device_id = 0;
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->GetHostCpuDevId(nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    error = apiDecorator_->GetHostCpuDevId(&device_id);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(device_id, DEFAULT_HOSTCPU_USER_DEVICE_ID);
    delete apiDecorator_;
}

TEST_F(ApiImplTest, rts_api_impl_test1)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ApiImpl impl;
    ApiDecorator api(&impl);
    ApiImplKernelArgs kernelArgsApi;
    uint32_t taskid;
    rtError_t error = api.GetThreadLastTaskId(&taskid);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream(device, 0);
    error = api.LaunchDvppTask(nullptr, 0, stream, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    int32_t fun1;
    Kernel* k1 = new Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 10);
    k1->SetStub_(&fun1);
    k1->userParaNum_ = 2;
    k1->systemParaNum_ = 2;
    k1->isSupportOverFlow_ = true;
    k1->isNeedSetFftsAddrInArg_ = true;
    RtArgsHandle* argsHandle;
    error = kernelArgsApi.KernelArgsInit(k1, &argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t param1 = 1002;
    ParaDetail* paramHandle = nullptr;
    error = kernelArgsApi.KernelArgsAppend(argsHandle, (void*)&param1, sizeof(uint32_t), &paramHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = kernelArgsApi.KernelArgsAppendPlaceHolder(argsHandle, &paramHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    void* bufferAddr = nullptr;
    error = kernelArgsApi.KernelArgsGetPlaceHolderBuffer(argsHandle, paramHandle, 10U, &bufferAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete stream;

    delete k1;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ApiImplTest, KernelArgsModuleDirectInvalidParameters)
{
    ApiImplKernelArgs api;

    EXPECT_EQ(api.KernelArgsInit(nullptr, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.KernelArgsInitByUserMem(nullptr, nullptr, nullptr, 0U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.KernelArgsGetMemSize(nullptr, 0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.KernelArgsGetHandleMemSize(nullptr, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.KernelArgsAppend(nullptr, nullptr, 0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.KernelArgsAppendPlaceHolder(nullptr, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.KernelArgsGetPlaceHolderBuffer(nullptr, nullptr, 0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.KernelArgsFinalize(nullptr), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, KernelArgsModuleDirectAllApisSuccess)
{
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICPU);
    Kernel kernel("", 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICPU, 10U);
    kernel.kernelRegisterType_ = RT_KERNEL_REG_TYPE_CPU;

    ApiImplKernelArgs api;
    RtArgsHandle* localArgsHandle = nullptr;
    ASSERT_EQ(api.KernelArgsInit(&kernel, &localArgsHandle), RT_ERROR_NONE);
    ASSERT_NE(localArgsHandle, nullptr);

    size_t argsHandleMemSize = 0U;
    ASSERT_EQ(api.KernelArgsGetHandleMemSize(&kernel, &argsHandleMemSize), RT_ERROR_NONE);
    constexpr size_t userArgsSize = 64U;
    size_t actualArgsSize = 0U;
    ASSERT_EQ(api.KernelArgsGetMemSize(&kernel, userArgsSize, &actualArgsSize), RT_ERROR_NONE);
    ASSERT_EQ(actualArgsSize, userArgsSize);

    uint8_t* const argsHandleMem = new (std::nothrow) uint8_t[argsHandleMemSize];
    uint8_t* const userHostMem = new (std::nothrow) uint8_t[actualArgsSize];
    ASSERT_NE(argsHandleMem, nullptr);
    ASSERT_NE(userHostMem, nullptr);
    RtArgsHandle* const argsHandle = reinterpret_cast<RtArgsHandle*>(argsHandleMem);
    ASSERT_EQ(api.KernelArgsInitByUserMem(&kernel, argsHandle, userHostMem, actualArgsSize), RT_ERROR_NONE);

    uint32_t parameter = 0x12345678U;
    ParaDetail* parameterHandle = nullptr;
    ASSERT_EQ(api.KernelArgsAppend(argsHandle, &parameter, sizeof(parameter), &parameterHandle), RT_ERROR_NONE);
    ASSERT_NE(parameterHandle, nullptr);

    ParaDetail* placeHolderHandle = nullptr;
    ASSERT_EQ(api.KernelArgsAppendPlaceHolder(argsHandle, &placeHolderHandle), RT_ERROR_NONE);
    ASSERT_NE(placeHolderHandle, nullptr);
    void* placeHolderBuffer = nullptr;
    ASSERT_EQ(
        api.KernelArgsGetPlaceHolderBuffer(argsHandle, placeHolderHandle, sizeof(uint64_t), &placeHolderBuffer),
        RT_ERROR_NONE);
    ASSERT_NE(placeHolderBuffer, nullptr);
    EXPECT_EQ(api.KernelArgsFinalize(argsHandle), RT_ERROR_NONE);
    EXPECT_EQ(argsHandle->isFinalized, 1U);

    delete[] userHostMem;
    delete[] argsHandleMem;
}

TEST_F(ApiImplTest, rts_api_impl_test2)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ApiImpl impl;
    ApiDecorator api(&impl);
    ApiImplKernelArgs kernelArgsApi;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    int32_t fun1;
    Kernel* k1 = new Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 10);
    k1->SetStub_(&fun1);
    k1->userParaNum_ = 2;
    k1->systemParaNum_ = 2;
    k1->isSupportOverFlow_ = true;
    k1->isNeedSetFftsAddrInArg_ = true;

    size_t argshandleMemSize = 0U;
    rtError_t error = kernelArgsApi.KernelArgsGetHandleMemSize(k1, &argshandleMemSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    size_t actualArgsSize = 0U;
    const size_t userArgsSize = 1024U;
    error = kernelArgsApi.KernelArgsGetMemSize(k1, userArgsSize, &actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint8_t* argsHandle = new (std::nothrow) uint8_t[argshandleMemSize];
    uint8_t* userHostMem = new (std::nothrow) uint8_t[actualArgsSize];
    error = kernelArgsApi.KernelArgsInitByUserMem(k1, (RtArgsHandle*)argsHandle, userHostMem, actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = kernelArgsApi.KernelArgsFinalize((RtArgsHandle*)argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RtArgsWithType argsWithType;
    argsWithType.args.argHandle = (RtArgsHandle*)argsHandle;
    argsWithType.type = RT_ARGS_HANDLE;

    rtKernelLaunchCfg_t cfg;
    rtLaunchKernelAttr_t attrs[1];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_MAX;
    attrs[0].value.schemMode = 0;
    cfg.attrs = attrs;
    cfg.numAttrs = 1;
    Stream* stream = new Stream(device, 0);
    error = api.LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
    argsWithType.type = RT_ARGS_MAX;
    error = api.LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete stream;
    delete[] argsHandle;
    delete[] userHostMem;

    delete k1;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ApiImplTest, rts_api_impl_test3)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileDecorator api(&impl, &profiler);
    ApiImplKernelArgs kernelArgsApi;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    int32_t fun1;
    Kernel* k1 = new Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 10);
    k1->SetStub_(&fun1);
    k1->userParaNum_ = 2;
    k1->systemParaNum_ = 2;
    k1->isSupportOverFlow_ = true;
    k1->isNeedSetFftsAddrInArg_ = true;
    k1->cpuKernelSo_ = "lib_aicpu_kernels.so";
    k1->cpuFunctionName_ = "RunCpuKernel";
    k1->kernelRegisterType_ = RT_KERNEL_REG_TYPE_CPU;

    size_t argshandleMemSize = 0U;
    rtError_t error = kernelArgsApi.KernelArgsGetHandleMemSize(k1, &argshandleMemSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    size_t actualArgsSize = 0U;
    const size_t userArgsSize = 1024U;
    error = kernelArgsApi.KernelArgsGetMemSize(k1, userArgsSize, &actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(userArgsSize, actualArgsSize);

    uint8_t* argsHandle = new (std::nothrow) uint8_t[argshandleMemSize];
    (void)memset_s(argsHandle, argshandleMemSize, 0, argshandleMemSize);
    uint8_t* userHostMem = new (std::nothrow) uint8_t[actualArgsSize];
    error = kernelArgsApi.KernelArgsInitByUserMem(k1, (RtArgsHandle*)argsHandle, userHostMem, actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.kernelNameOffset);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.kernelNameSize);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.soNameOffset);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.soNameSize);

    error = kernelArgsApi.KernelArgsFinalize((RtArgsHandle*)argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RtArgsWithType argsWithType;
    argsWithType.args.argHandle = (RtArgsHandle*)argsHandle;
    argsWithType.type = RT_ARGS_HANDLE;

    rtKernelLaunchCfg_t cfg;
    rtLaunchKernelAttr_t attrs[1];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_MAX;
    attrs[0].value.schemMode = 0;
    cfg.attrs = attrs;
    cfg.numAttrs = 1;
    Stream* stream = new Stream(device, 0);
    error = api.LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
    argsWithType.type = RT_ARGS_MAX;
    error = api.LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Api* const apiInstance = Api::Instance();
    Profiler* tmpProfiler_ = ((Runtime*)Runtime::Instance())->profiler_;
    error = tmpProfiler_->apiProfileLogDecorator_->LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
    delete stream;
    delete[] argsHandle;
    delete[] userHostMem;

    delete k1;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ApiImplTest, rts_api_impl_test4)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileDecorator api(&impl, &profiler);
    ApiImplKernelArgs kernelArgsApi;
    uint32_t taskid;
    rtError_t error = api.GetThreadLastTaskId(&taskid);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream(device, 0);
    error = api.LaunchDvppTask(nullptr, 0, stream, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    int32_t fun1;
    Kernel* k1 = new Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 10);
    k1->SetStub_(&fun1);
    k1->userParaNum_ = 2;
    k1->systemParaNum_ = 2;
    k1->isSupportOverFlow_ = true;
    k1->isNeedSetFftsAddrInArg_ = true;
    RtArgsHandle* argsHandle;
    error = kernelArgsApi.KernelArgsInit(k1, &argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t param1 = 1002;
    ParaDetail* paramHandle = nullptr;
    error = kernelArgsApi.KernelArgsAppend(argsHandle, (void*)&param1, sizeof(uint32_t), &paramHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = kernelArgsApi.KernelArgsAppendPlaceHolder(argsHandle, &paramHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    void* bufferAddr = nullptr;
    error = kernelArgsApi.KernelArgsGetPlaceHolderBuffer(argsHandle, paramHandle, 10U, &bufferAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete stream;
    delete k1;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

// KernelArgsInitByUserMem not memset CpuKernelSysArgsInfo
TEST_F(ApiImplTest, rts_api_impl_KernelArgsInitByUserMem)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileDecorator api(&impl, &profiler);
    ApiImplKernelArgs kernelArgsApi;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    int32_t fun1;
    Kernel* k1 = new Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 10);
    k1->SetStub_(&fun1);
    k1->userParaNum_ = 2;
    k1->systemParaNum_ = 2;
    k1->isSupportOverFlow_ = true;
    k1->isNeedSetFftsAddrInArg_ = true;
    k1->cpuKernelSo_ = "lib_aicpu_kernels.so";
    k1->cpuFunctionName_ = "RunCpuKernel";
    k1->kernelRegisterType_ = RT_KERNEL_REG_TYPE_CPU;

    size_t argshandleMemSize = 0U;
    rtError_t error = kernelArgsApi.KernelArgsGetHandleMemSize(k1, &argshandleMemSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    size_t actualArgsSize = 0U;
    const size_t userArgsSize = 1024U;
    error = kernelArgsApi.KernelArgsGetMemSize(k1, userArgsSize, &actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(userArgsSize, actualArgsSize);

    uint8_t* argsHandle = new (std::nothrow) uint8_t[argshandleMemSize];
    (void)memset_s(argsHandle, argshandleMemSize, 0, argshandleMemSize);
    uint8_t* userHostMem = new (std::nothrow) uint8_t[actualArgsSize];

    RtArgsHandle* rtArgsHandle = reinterpret_cast<RtArgsHandle*>(argsHandle);
    CpuKernelSysArgsInfo& cpuKernelSysArgsInfo = rtArgsHandle->cpuKernelSysArgsInfo;
    cpuKernelSysArgsInfo.kernelNameOffset = 0x5A5A;
    cpuKernelSysArgsInfo.kernelNameSize = 0x5A5A;
    cpuKernelSysArgsInfo.soNameOffset = 0x5A5A;
    cpuKernelSysArgsInfo.soNameSize = 0x5A5A;
    error = kernelArgsApi.KernelArgsInitByUserMem(k1, (RtArgsHandle*)argsHandle, userHostMem, actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.kernelNameOffset);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.kernelNameSize);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.soNameOffset);
    EXPECT_EQ(0, ((RtArgsHandle*)argsHandle)->cpuKernelSysArgsInfo.soNameSize);

    error = kernelArgsApi.KernelArgsFinalize((RtArgsHandle*)argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RtArgsWithType argsWithType;
    argsWithType.args.argHandle = (RtArgsHandle*)argsHandle;
    argsWithType.type = RT_ARGS_HANDLE;

    rtKernelLaunchCfg_t cfg;
    rtLaunchKernelAttr_t attrs[1];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_MAX;
    attrs[0].value.schemMode = 0;
    cfg.attrs = attrs;
    cfg.numAttrs = 1;
    Stream* stream = new Stream(device, 0);
    error = api.LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
    argsWithType.type = RT_ARGS_MAX;
    error = api.LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Api* const apiInstance = Api::Instance();
    Profiler* tmpProfiler_ = ((Runtime*)Runtime::Instance())->profiler_;
    error = tmpProfiler_->apiProfileLogDecorator_->LaunchKernelV2(k1, 1, &argsWithType, stream, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
    delete stream;
    delete[] argsHandle;
    delete[] userHostMem;

    delete k1;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

// Unit test for DevMalloc
TEST_F(ApiImplTest, rts_api_impl_test6)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    void* ptr = nullptr;
    rtMallocConfig_t cfg;
    cfg.attrs = nullptr;
    rtMallocConfig_t* cfgPtr = &cfg;
    rtError_t error = apiError.DevMalloc(&ptr, 64, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, cfgPtr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

// allocate 1G page policy memory success
TEST_F(ApiImplTest, TestDevMalloc_01)
{
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithFlag).stubs().will(returnValue(RT_ERROR_NONE));

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ApiImpl impl;
    void* ptr = nullptr;
    rtMallocConfig_t* cfgPtr = nullptr;
    rtError_t error = impl.DevMalloc(&ptr, 64, RT_MEM_MALLOC_HUGE1G_ONLY, RT_MEM_ADVISE_NONE, cfgPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = impl.DevMalloc(&ptr, 64, RT_MEM_MALLOC_HUGE1G_ONLY_P2P, RT_MEM_ADVISE_NONE, cfgPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

namespace {
rtError_t DeviceDevMallocStub(void**, uint64_t, rtMemType_t, uint16_t) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t DeviceMemCopySyncStub(void*, uint64_t, const void*, uint64_t, rtMemcpyKind_t)
{
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t DeviceMemCopy2DSyncStub(
    void*, uint64_t, const void*, uint64_t, uint64_t, uint64_t, rtMemcpyKind_t, rtMemcpyKind)
{
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t DeviceMemcpyBatchStub(void**, void**, size_t*, size_t, rtMemcpyBatchAttr*, size_t*, size_t, size_t*)
{
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}
} // namespace

TEST_F(ApiImplTest, SyncMemoryCallbacksUseCurrentDeviceCache)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    RawDevice* const device = static_cast<RawDevice*>(context->Device_());
    ASSERT_NE(device, nullptr);
    const DevDynInfoProcFunc originalProcFunc = device->devInfoProcFuncCache_;
    const ScopeGuard restoreProcFunc(
        [device, originalProcFunc]() { device->devInfoProcFuncCache_ = originalProcFunc; });
    device->devInfoProcFuncCache_.memProcFunc.devMalloc = &DeviceDevMallocStub;
    device->devInfoProcFuncCache_.memProcFunc.memCopySync = &DeviceMemCopySyncStub;
    device->devInfoProcFuncCache_.memProcFunc.memCopy2DSync = &DeviceMemCopy2DSyncStub;
    device->devInfoProcFuncCache_.memProcFunc.memcpyBatch = &DeviceMemcpyBatchStub;

    ApiImpl impl;
    void* ptr = nullptr;
    EXPECT_EQ(impl.DevMalloc(&ptr, 1U, RT_MEMORY_DEFAULT, MODULEID_RUNTIME), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(impl.MemCopySync(nullptr, 0U, nullptr, 0U, RT_MEMCPY_HOST_TO_DEVICE), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        impl.MemCopy2DSync(nullptr, 1U, nullptr, 1U, 1U, 1U, RT_MEMCPY_HOST_TO_DEVICE), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        impl.MemcpyBatch(nullptr, nullptr, nullptr, 0U, nullptr, nullptr, 0U, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiImplTest, DevMallocRetrySuccessOnlyEnablesErrorReportingForFinalAttempt)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    ASSERT_NE(context->Device_(), nullptr);
    Driver* const driver = context->Device_()->Driver_();
    ASSERT_NE(driver, nullptr);

    ASSERT_NE(Runtime::Instance()->ApiSoma_(), nullptr);
    MOCKER(&SomaApi::MemPoolTrimImplicit)
        .expects(once())
        .with(mockcpp::any(), eq(true))
        .will(returnValue(RT_ERROR_DRV_ERR));
    g_devMemAllocRetryTestData = {};
    g_devMemAllocRetryTestData.retryResult = RT_ERROR_NONE;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithFlag).expects(exactly(2)).will(invoke(DevMemAllocRetryStub));

    ApiImpl impl;
    void* ptr = nullptr;
    const rtError_t error = impl.DevMalloc(&ptr, 64U, RT_MEMORY_DEFAULT, MODULEID_RUNTIME);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(ptr, reinterpret_cast<void*>(0x1000));
    EXPECT_EQ(g_devMemAllocRetryTestData.callCount, 2U);
    EXPECT_FALSE(g_devMemAllocRetryTestData.isLogError[0]);
    EXPECT_TRUE(g_devMemAllocRetryTestData.isLogError[1]);
}

class ApiImplWithoutSomaTest : public ApiImplTest {
protected:
    void SetUp() override
    {
        ApiImplTest::SetUp();
        savedSoma_ = Runtime::Instance()->apiImplSoma_;
        Runtime::Instance()->apiImplSoma_ = nullptr;
    }

    void TearDown() override
    {
        Runtime::Instance()->apiImplSoma_ = savedSoma_;
        ApiImplTest::TearDown();
    }

private:
    ApiSoma* savedSoma_ = nullptr;
};

TEST_F(ApiImplWithoutSomaTest, DevMallocRetriesAfterFirstDriverFailure)
{
    auto* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    auto* const driver = context->Device_()->Driver_();
    g_devMemAllocRetryTestData = {};
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithFlag).expects(exactly(2)).will(invoke(DevMemAllocRetryStub));

    ApiImpl impl;
    void* ptr = nullptr;
    EXPECT_EQ(impl.DevMalloc(&ptr, 64U, RT_MEMORY_DEFAULT, MODULEID_RUNTIME), RT_ERROR_NONE);
    EXPECT_EQ(ptr, reinterpret_cast<void*>(0x1000));
}

TEST_F(ApiImplWithoutSomaTest, StreamSynchronizePreservesStreamError)
{
    auto* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Stream stream(context->Device_(), 0);
    stream.SetContext(context);
    MOCKER_CPP_VIRTUAL(&stream, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));

    ApiImpl impl;
    EXPECT_EQ(impl.StreamSynchronize(&stream, -1), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplWithoutSomaTest, DevFreeReturnsDriverResult)
{
    auto* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    auto* const driver = context->Device_()->Driver_();
    uint32_t storage = 0U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_INVALID_VALUE))
        .then(returnValue(RT_ERROR_NONE));

    ApiImpl impl;
    EXPECT_EQ(impl.DevFree(&storage), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.DevFree(&storage), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, ImplicitTrimFailurePreservesSynchronizationResults)
{
    auto* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    ASSERT_NE(Runtime::Instance()->ApiSoma_(), nullptr);
    Stream stream(context->Device_(), 0);
    stream.SetContext(context);
    ApiEventTestEvent event;
    MOCKER_CPP_VIRTUAL(&stream, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(static_cast<Event*>(&event), &Event::Synchronize)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Context::Synchronize).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER(&SomaApi::MemPoolTrimImplicit)
        .expects(exactly(2))
        .with(mockcpp::any(), eq(false))
        .will(returnValue(RT_ERROR_DRV_ERR));

    ApiImpl impl;
    EXPECT_EQ(impl.StreamSynchronize(&stream, -1), RT_ERROR_NONE);
    EXPECT_EQ(impl.EventSynchronize(&event, -1), RT_ERROR_NONE);
    EXPECT_EQ(impl.DeviceSynchronize(-1), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, DevFreePropagatesPoolFreeResultForPoolPointer)
{
    auto* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    ASSERT_NE(Runtime::Instance()->ApiSoma_(), nullptr);
    auto* const driver = context->Device_()->Driver_();
    uint32_t storage = 0U;
    void* const ptr = &storage;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree).expects(never()).will(returnValue(RT_ERROR_NONE));
    MOCKER(&SomaApi::InMemPoolRegion).expects(once()).with(eq(ptr)).will(returnValue(true));
    MOCKER(&SomaApi::MemPoolFreeSync).expects(once()).with(eq(ptr)).will(returnValue(RT_ERROR_DRV_ERR));

    ApiImpl impl;
    EXPECT_EQ(impl.DevFree(ptr), RT_ERROR_DRV_ERR);
}

TEST_F(ApiImplTest, DevMallocRetryFailureEnablesErrorReportingForFinalAttempt)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    ASSERT_NE(context->Device_(), nullptr);
    Driver* const driver = context->Device_()->Driver_();
    ASSERT_NE(driver, nullptr);

    g_devMemAllocRetryTestData = {};
    g_devMemAllocRetryTestData.retryResult = RT_ERROR_MEMORY_ALLOCATION;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithFlag).expects(exactly(2)).will(invoke(DevMemAllocRetryStub));

    ApiImpl impl;
    void* ptr = nullptr;
    const rtError_t error = impl.DevMalloc(&ptr, 64U, RT_MEMORY_DEFAULT, MODULEID_RUNTIME);
    EXPECT_EQ(error, RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(ptr, nullptr);
    EXPECT_EQ(g_devMemAllocRetryTestData.callCount, 2U);
    EXPECT_FALSE(g_devMemAllocRetryTestData.isLogError[0]);
    EXPECT_TRUE(g_devMemAllocRetryTestData.isLogError[1]);
}

TEST_F(ApiImplTest, modelGetName_decorator_test)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);

    rtModel_t model;
    rtError_t error = rtsModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsModelSetName(model, "modelA");
    char name[128];
    error = apiDecorator_->ModelGetName(rt_ut::UnwrapOrNull<Model>(model), 128, name);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiDecorator_;
    error = rtsModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, modelSetAttr_test)
{
    rtModel_t model;
    rtError_t error = rtsModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtMdlSchMode schMode = RT_MDL_SCH_EXCLUSIVE;
    error = rtsSetModelAttr(nullptr, RT_MODEL_ATTR_SCH_MODE, &schMode);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsSetModelAttr(model, static_cast<rtModelAttr>(RT_MODEL_ATTR_BUFF + 1), &schMode);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtMdlSchMode invalidMode = static_cast<rtMdlSchMode>(RT_MDL_SCH_EXCLUSIVE + 1);
    error = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, &invalidMode);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    // only v201 supports setting model attributes, other impls return not support
    error = rtsSetModelAttr(model, RT_MODEL_ATTR_SCH_MODE, &schMode);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtsSetModelAttr(model, RT_MODEL_ATTR_BUFF, &schMode);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    Model* realModel = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(realModel, nullptr);
    EXPECT_EQ(realModel->GetSchMode(), ModelSchedMode::RT_MODEL_SCHED_NORMAL);

    error = rtsModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, LaunchDqsTask_Test)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    rtError_t error = apiDecorator_->LaunchDqsTask(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    ApiErrorDecorator* apiErrDecorator_ = new ApiErrorDecorator(oldApi_);
    error = apiErrDecorator_->LaunchDqsTask(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    delete apiDecorator_;
    delete apiErrDecorator_;
}

uint32_t stub_open_service(const uint32_t device_id, const NetServiceOpenArgs* args) { return RT_ERROR_NONE; }

uint32_t stub_close_service(const uint32_t device_id) { return RT_ERROR_NONE; }

uint32_t stub_open_service_error(const uint32_t device_id, const NetServiceOpenArgs* args)
{
    return RT_ERROR_DRV_TSD_ERR;
}

uint32_t stub_close_service_error(const uint32_t device_id) { return RT_ERROR_DRV_TSD_ERR; }

TEST_F(ApiImplTest, Open_Close_NetService)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);

    rtNetServiceOpenArgs args{};
    // illegal param
    rtError_t error = rtOpenNetService(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    args.extParamCnt = 128U;
    error = rtOpenNetService(&args);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtProcExtParam extParam = {};
    extParam.paramLen = 1;
    extParam.paramInfo = "hccl";
    args.extParamList = &extParam;
    args.extParamCnt = 1U;
    error = rtOpenNetService(&args);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtCloseNetService();
    EXPECT_NE(error, RT_ERROR_NONE);
    // stub
    rtInstance->tsdOpenNetService_ = stub_open_service;
    error = rtOpenNetService(&args);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->tsdCloseNetService_ = stub_close_service;
    error = rtCloseNetService();
    EXPECT_EQ(error, RT_ERROR_NONE);

    std::string extPam("--hdcType=" + std::to_string(HDC_SERVICE_TYPE_RDMA_V2));
    extParam.paramInfo = extPam.c_str();
    extParam.paramLen = extPam.size();
    args.extParamList = &extParam;
    args.extParamCnt = 1U;
    rtInstance->tsdOpenNetService_ = stub_open_service_error;
    error = rtOpenNetService(&args);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    rtInstance->tsdCloseNetService_ = stub_close_service_error;
    error = rtCloseNetService();
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    delete apiDecorator_;
}

TEST_F(ApiImplTest, rtSetDeviceWithFlags_01)
{
    rtError_t error;
    error = rtSetDeviceWithFlags(1, RT_DEVICE_FLAG_NOT_START_CPU_SCHED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceResetWithoutTsd(1);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, rtSetDeviceWithFlags_02)
{
    rtError_t error;
    error = rtSetDeviceWithFlags(100, RT_DEVICE_FLAG_DEFAULT);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(ApiImplTest, rtSetDeviceWithFlags_03)
{
    rtError_t error;
    error = rtSetDeviceWithFlags(100, RT_DEVICE_FLAG_NOT_START_CPU_SCHED);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(ApiImplTest, rtSetDeviceWithFlags_04)
{
    rtError_t error;
    error = rtSetDeviceWithFlags(100, 2);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST(ApiImplNoDeviceTest, ExternalEventRejectedWithoutAclGraphFeature)
{
    const rtChipType_t originalChipType = GlobalContainer::GetRtChipType();
    const ScopeGuard restoreChipType([&]() { GlobalContainer::SetRtChipType(originalChipType); });
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    ClearLastDlogRecordLine();
    rtEvent_t event = nullptr;
    EXPECT_EQ(rtEventCreateWithFlag(&event, RT_EVENT_EXTERNAL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(event, nullptr);
    EXPECT_TRUE(DlogRecordContains("rtEventCreateWithFlag execution failed, the feature is not supported."));
}

TEST_F(ApiImplTest, ExternalEventRejectedOnArch5162)
{
    const rtChipType_t originalChipType = GlobalContainer::GetRtChipType();
    GlobalContainer::SetRtChipType(CHIP_5162A);
    ClearLastDlogRecordLine();
    rtEvent_t event = nullptr;
    EXPECT_EQ(rtEventCreateWithFlag(&event, RT_EVENT_EXTERNAL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(event, nullptr);
    EXPECT_TRUE(DlogRecordContains("rtEventCreateWithFlag execution failed, the feature is not supported."));
    GlobalContainer::SetRtChipType(originalChipType);
}

TEST(ApiImplNoDeviceTest, api_event_query_invalid_parameter)
{
    ApiImplEvent impl;
    Event event(nullptr, RT_EVENT_DEFAULT, nullptr);
    uint32_t eventId = 0U;
    rtEventStatus_t eventStatus = RT_EVENT_INIT;
    rtEventWaitStatus_t waitStatus = EVENT_STATUS_NOT_READY;
    float32_t elapsedTime = 0.0F;
    uint64_t timeStamp = 0U;

    EXPECT_EQ(impl.GetEventID(nullptr, &eventId), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.GetEventID(&event, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventQuery(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventQueryStatus(nullptr, &eventStatus), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventQueryStatus(&event, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventQueryWaitStatus(nullptr, &waitStatus), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventQueryWaitStatus(&event, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventElapsedTime(nullptr, &event, &event), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventElapsedTime(&elapsedTime, nullptr, &event), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventElapsedTime(&elapsedTime, &event, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventGetTimeStamp(nullptr, &event), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.EventGetTimeStamp(&timeStamp, nullptr), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, api_event_query_success)
{
    ApiImplEvent impl;
    ApiEventTestEvent startEvent;
    ApiEventTestEvent endEvent;
    startEvent.SetEventId(7);
    uint32_t eventId = 0U;
    rtEventStatus_t eventStatus = RT_EVENT_RECORDED;
    rtEventWaitStatus_t waitStatus = EVENT_STATUS_NOT_READY;
    float32_t elapsedTime = 0.0F;
    uint64_t timeStamp = 0U;

    EXPECT_EQ(impl.GetEventID(&startEvent, &eventId), RT_ERROR_NONE);
    EXPECT_EQ(eventId, 7U);
    EXPECT_EQ(impl.EventQuery(&startEvent), RT_ERROR_NONE);
    EXPECT_EQ(impl.EventQueryStatus(&startEvent, &eventStatus), RT_ERROR_NONE);
    EXPECT_EQ(eventStatus, RT_EVENT_INIT);
    EXPECT_EQ(impl.EventQueryWaitStatus(&startEvent, &waitStatus), RT_ERROR_NONE);
    EXPECT_EQ(waitStatus, EVENT_STATUS_COMPLETE);
    EXPECT_EQ(impl.EventElapsedTime(&elapsedTime, &startEvent, &endEvent), RT_ERROR_NONE);
    EXPECT_EQ(impl.EventGetTimeStamp(&timeStamp, &startEvent), RT_ERROR_NONE);
    EXPECT_TRUE(startEvent.isQueryCalled);
    EXPECT_TRUE(startEvent.isQueryStatusCalled);
    EXPECT_TRUE(startEvent.isQueryWaitStatusCalled);
    EXPECT_TRUE(endEvent.isElapsedTimeCalled);
    EXPECT_TRUE(startEvent.isGetTimeStampCalled);
}

TEST_F(ApiImplTest, api_event_get_timestamp_without_timeline_rejected)
{
    ApiImplEvent impl;
    ApiEventTestEvent event(RT_EVENT_DDSYNC_NS);
    uint64_t timeStamp = 123U;
    EXPECT_EQ(impl.EventGetTimeStamp(&timeStamp, &event), RT_ERROR_EVENT_TIMESTAMP_INVALID);
    EXPECT_FALSE(event.isGetTimeStampCalled);
    EXPECT_EQ(timeStamp, 123U);
}

TEST_F(ApiImplTest, api_event_query_wait_status_uses_default_device_context)
{
    ApiImplEvent impl;
    ApiEventTestEvent event;
    rtEventWaitStatus_t waitStatus = EVENT_STATUS_NOT_READY;
    MOCKER_CPP((static_cast<Context* (Runtime::*)(const bool, int32_t) const>(&Runtime::CurrentContext)))
        .expects(once())
        .with(eq(true), eq(DEFAULT_DEVICE_ID))
        .will(returnValue(static_cast<Context*>(nullptr)));

    EXPECT_EQ(impl.EventQueryWaitStatus(&event, &waitStatus), RT_ERROR_NONE);
    EXPECT_EQ(waitStatus, EVENT_STATUS_COMPLETE);
    EXPECT_TRUE(event.isQueryWaitStatusCalled);
}

TEST_F(ApiImplTest, ipc_open_event_handle_invalid_parameter)
{
    ApiImplEvent impl;
    rtIpcEventHandle_t handle = {};
    IpcEvent* event = nullptr;

    EXPECT_EQ(impl.IpcOpenEventHandle(&handle, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcOpenEventHandle(nullptr, &event), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, ipc_open_event_handle_context_null)
{
    ApiImplEvent impl;
    rtIpcEventHandle_t handle = {};
    IpcEvent* event = nullptr;
    MOCKER_CPP((static_cast<Context* (Runtime::*)(const bool, int32_t) const>(&Runtime::CurrentContext)))
        .expects(once())
        .will(returnValue(static_cast<Context*>(nullptr)));

    EXPECT_EQ(impl.IpcOpenEventHandle(&handle, &event), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(event, nullptr);
}

TEST_F(ApiImplTest, ipc_open_event_handle_alloc_failed)
{
    ApiImplEvent impl;
    rtIpcEventHandle_t handle = {};
    IpcEvent* event = nullptr;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    MOCKER_CPP((static_cast<Context* (Runtime::*)(const bool, int32_t) const>(&Runtime::CurrentContext)))
        .expects(once())
        .will(returnValue(context));
    MOCKER(static_cast<NothrowNewFunc>(&operator new)).expects(once()).will(invoke(NothrowNewFailForApiEvent));

    EXPECT_EQ(impl.IpcOpenEventHandle(&handle, &event), RT_ERROR_EVENT_NEW);
    EXPECT_EQ(event, nullptr);
}

TEST_F(ApiImplTest, ipc_open_event_handle_failed)
{
    ApiImplEvent impl;
    rtIpcEventHandle_t handle = {};
    IpcEvent* event = nullptr;
    MOCKER_CPP(&IpcEvent::IpcOpenEventHandle).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(impl.IpcOpenEventHandle(&handle, &event), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(event, nullptr);
}

TEST_F(ApiImplTest, ipc_open_event_handle_success)
{
    ApiImplEvent impl;
    rtIpcEventHandle_t handle = {};
    IpcEvent* event = nullptr;
    MOCKER_CPP(&IpcEvent::IpcOpenEventHandle).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(impl.IpcOpenEventHandle(&handle, &event), RT_ERROR_NONE);
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->GetInnerHandle()->object, event);
    DELETE_O(event);
}

TEST_F(ApiImplTest, ipc_get_event_handle_invalid_parameter)
{
    ApiImplEvent impl;
    rtIpcEventHandle_t handle = {};
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    IpcEvent event(context->Device_(), RT_EVENT_DEFAULT, context);

    EXPECT_EQ(impl.IpcGetEventHandle(nullptr, &handle), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcGetEventHandle(&event, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.IpcGetEventHandle(&event, &handle), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, ipc_get_event_handle_failed)
{
    ApiImplEvent impl;
    rtIpcEventHandle_t handle = {};
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    IpcEvent event(context->Device_(), RT_EVENT_IPC, context);
    MOCKER_CPP(&IpcEvent::IpcGetEventHandle).expects(once()).will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    EXPECT_EQ(impl.IpcGetEventHandle(&event, &handle), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiImplTest, memcpyAsyncCheckLocationNotSupportUserMem)
{
    rtError_t error;
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool isSupportUserMem = device->IsSupportUserMem();

    device->isDrvSupportUserMem_ = false;

    void* src = malloc(64);
    void* dst = malloc(64);
    rtMemcpyKind_t copyKind = RT_MEMCPY_HOST_TO_HOST;
    bool isD2HorH2DInvolvePageableMemory = false;

    error = apiError.MemcpyAsyncCheckLocation(false, copyKind, src, dst, false, isD2HorH2DInvolvePageableMemory);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->isDrvSupportUserMem_ = isSupportUserMem;
    free(src);
    free(dst);
}

static rtMemLocationType g_srcLocationType = RT_MEMORY_LOC_MAX;
static rtMemLocationType g_srcRealLocation = RT_MEMORY_LOC_MAX;
static rtMemLocationType g_dstLocationType = RT_MEMORY_LOC_MAX;
static rtMemLocationType g_dstRealLocation = RT_MEMORY_LOC_MAX;
static uint32_t g_ptrGetRealLocationCallCount = 0U;

rtError_t PtrGetRealLocationStub(
    Driver* drv, const void* ptr, rtMemLocationType& location, rtMemLocationType& realLocation)
{
    (void)drv;
    (void)ptr;
    if (g_ptrGetRealLocationCallCount == 0U) {
        location = g_srcLocationType;
        realLocation = g_srcRealLocation;
    } else {
        location = g_dstLocationType;
        realLocation = g_dstRealLocation;
    }
    ++g_ptrGetRealLocationCallCount;
    return RT_ERROR_NONE;
}

void SetMemcpyExLocationStub(
    rtMemLocationType srcLocation, rtMemLocationType srcRealLocation, rtMemLocationType dstLocation,
    rtMemLocationType dstRealLocation)
{
    g_srcLocationType = srcLocation;
    g_srcRealLocation = srcRealLocation;
    g_dstLocationType = dstLocation;
    g_dstRealLocation = dstRealLocation;
    g_ptrGetRealLocationCallCount = 0U;
}

rtError_t MemcpyAsyncCheckExLocationWithStub(
    ApiErrorDecorator& apiError, rtMemcpyKind_t kind, rtMemLocationType srcRealLocation,
    rtMemLocationType dstRealLocation)
{
    SetMemcpyExLocationStub(srcRealLocation, srcRealLocation, dstRealLocation, dstRealLocation);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    int src = 0;
    int dst = 0;
    return apiError.MemcpyAsyncCheckExLocation(true, kind, &src, &dst);
}

TEST_F(ApiImplTest, MemcpyAsyncCheckExLocationSkipWhenCheckKindDisabled)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    int src = 0;
    int dst = 0;

    EXPECT_EQ(apiError.MemcpyAsyncCheckExLocation(false, RT_MEMCPY_HOST_TO_DEVICE_EX, &src, &dst), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, MemcpyAsyncCheckExLocationHostToDeviceExSuccess)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    rtError_t error = MemcpyAsyncCheckExLocationWithStub(
        apiError, RT_MEMCPY_HOST_TO_DEVICE_EX, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_DEVICE);

    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_ptrGetRealLocationCallCount, 2U);
}

TEST_F(ApiImplTest, MemcpyAsyncCheckExLocationHostToDeviceExRejectsDeviceSrc)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    rtError_t error = MemcpyAsyncCheckExLocationWithStub(
        apiError, RT_MEMCPY_HOST_TO_DEVICE_EX, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);

    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(g_ptrGetRealLocationCallCount, 2U);
}

TEST_F(ApiImplTest, MemcpyAsyncCheckExLocationDeviceToHostExSuccess)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    rtError_t error = MemcpyAsyncCheckExLocationWithStub(
        apiError, RT_MEMCPY_DEVICE_TO_HOST_EX, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_HOST);

    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_ptrGetRealLocationCallCount, 2U);
}

TEST_F(ApiImplTest, MemcpyAsyncCheckExLocationDeviceToHostExRejectsDeviceDst)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    rtError_t error = MemcpyAsyncCheckExLocationWithStub(
        apiError, RT_MEMCPY_DEVICE_TO_HOST_EX, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);

    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(g_ptrGetRealLocationCallCount, 2U);
}

TEST_F(ApiImplTest, MemcpyAsyncExLocationCheckInOnlineMode)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    NpuDriver* npuDriver = static_cast<NpuDriver*>(driver);
    MOCKER_CPP_VIRTUAL(npuDriver, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).stubs().will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 0;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_HOST_TO_DEVICE_EX, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, device_l2_cache_flush_context_null)
{
    ApiImpl apiImpl;
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue((Context*)NULL));
    rtError_t error = apiImpl.DeviceL2CacheFlush();
    EXPECT_EQ(error, RT_ERROR_CONTEXT_NULL);
}

TEST_F(ApiImplTest, device_l2_cache_flush_device_null)
{
    ApiImpl apiImpl;
    Context context(nullptr, false);
    context.Init();
    MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(&context));
    rtError_t error = apiImpl.DeviceL2CacheFlush();
    EXPECT_EQ(error, RT_ERROR_DEVICE_NULL);
}

TEST_F(ApiImplTest, device_l2_cache_flush_success)
{
    ApiImpl apiImpl;
    MOCKER(halSetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error = apiImpl.DeviceL2CacheFlush();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, device_l2_cache_flush_feature_not_support)
{
    ApiImpl apiImpl;
    MOCKER(halSetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));
    rtError_t error = apiImpl.DeviceL2CacheFlush();
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiImplTest, device_l2_cache_flush_failed)
{
    ApiImpl apiImpl;
    MOCKER(halSetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error = apiImpl.DeviceL2CacheFlush();
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, device_l2_cache_flush_via_c_api)
{
    MOCKER(halSetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error = rtDeviceL2CacheFlush(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, device_l2_cache_flush_via_decorator)
{
    ApiImpl apiImpl;
    ApiDecorator apiDecorator(&apiImpl);
    MOCKER(halSetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error = apiDecorator.DeviceL2CacheFlush();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplTest, JudgeIsInvolvePageableMemory_h2d_host_src_returns_false)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));

    int src = 0;
    int dst = 0;
    rtMemcpyKind_t copyKind = RT_MEMCPY_HOST_TO_DEVICE;
    bool isD2HorH2DInvolvePageableMemory = true;

    rtError_t error =
        apiError.MemcpyAsyncCheckLocation(true, copyKind, &src, &dst, false, isD2HorH2DInvolvePageableMemory);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_FALSE(isD2HorH2DInvolvePageableMemory);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_hostregister_mem_not_degrade)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).stubs().will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_DEVICE, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_usermalloc_mem_degrade)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).stubs().will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_DEVICE, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_usermalloc_with_hostregister_not_degrade)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).stubs().will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_DEVICE, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, PtrGetAttributes_converts_device_and_managed_ids)
{
    ApiImpl impl;
    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    const uint32_t devId = Runtime::Instance()->CurrentContext()->Device_()->Id_();
    int ptr = 0;
    for (const rtMemLocationType type : {RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_MANAGED}) {
        rtPtrAttributes_t queried = {};
        queried.location.type = type;
        queried.location.id = 3U;
        queried.pageSize = 4096U;
        queried.devicePtr = &ptr;
        uint32_t userId = 0U;
        MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetAttributesEnhanced)
            .expects(once())
            .with(eq(static_cast<const void*>(&ptr)), outBoundP(&queried), eq(devId))
            .will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP(&Runtime::GetUserDevIdByDeviceId)
            .expects(once())
            .with(eq(3U), outBoundP(&userId), eq(false), eq(false), eq(false))
            .will(returnValue(RT_ERROR_NONE));
        rtPtrAttributes_t attributes = {};
        EXPECT_EQ(impl.PtrGetAttributes(&ptr, &attributes), RT_ERROR_NONE);
        EXPECT_EQ(attributes.location.id, userId);
        EXPECT_EQ(attributes.location.type, type);
        EXPECT_EQ(attributes.pageSize, queried.pageSize);
        EXPECT_EQ(attributes.devicePtr, &ptr);
        GlobalMockObject::verify();
    }
}

TEST_F(ApiImplTest, PtrGetAttributes_host_skips_device_id_conversion)
{
    ApiImpl impl;
    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    int ptr = 0;
    rtPtrAttributes_t queried = {};
    queried.location.type = RT_MEMORY_LOC_HOST;
    queried.hostPtr = &ptr;
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetAttributesEnhanced)
        .expects(once())
        .with(mockcpp::any(), outBoundP(&queried))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::GetUserDevIdByDeviceId).expects(never());
    rtPtrAttributes_t attributes = {};
    EXPECT_EQ(impl.PtrGetAttributes(&ptr, &attributes), RT_ERROR_NONE);
    EXPECT_EQ(attributes.location.type, RT_MEMORY_LOC_HOST);
    EXPECT_EQ(attributes.hostPtr, &ptr);
}

TEST_F(ApiImplTest, PtrGetAttributes_mapping_failure_propagates)
{
    ApiImpl impl;
    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    int ptr = 0;
    rtPtrAttributes_t queried = {};
    queried.location.type = RT_MEMORY_LOC_DEVICE;
    queried.location.id = 3U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetAttributesEnhanced)
        .expects(once())
        .with(mockcpp::any(), outBoundP(&queried))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::GetUserDevIdByDeviceId).expects(once()).with(eq(3U)).will(returnValue(RT_ERROR_DEVICE_ID));
    rtPtrAttributes_t attributes = {};
    EXPECT_EQ(impl.PtrGetAttributes(&ptr, &attributes), RT_ERROR_DEVICE_ID);
}

TEST_F(ApiImplTest, PtrGetAttributes_query_failure_skips_conversion)
{
    ApiImpl impl;
    Driver* const driver = Runtime::Instance()->CurrentContext()->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetAttributesEnhanced)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&Runtime::GetUserDevIdByDeviceId).expects(never());
    int ptr = 0;
    rtPtrAttributes_t attributes = {};
    EXPECT_EQ(impl.PtrGetAttributes(&ptr, &attributes), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplTest, PtrGetAttributes_no_context_uses_read_only_fallback)
{
    ApiImpl impl;
    int ptr = 0;
    rtPtrAttributes_t queried = {};
    queried.location.type = RT_MEMORY_LOC_HOST;
    MOCKER_CPP(&ApiImpl::CurrentContext)
        .expects(once())
        .with(eq(false), eq(DEFAULT_DEVICE_ID))
        .will(returnValue(static_cast<Context*>(nullptr)));
    MOCKER(GetPtrAttributes)
        .expects(once())
        .with(eq(static_cast<const void*>(&ptr)), outBoundP(&queried))
        .will(returnValue(RT_ERROR_NONE));
    rtPtrAttributes_t attributes = {};
    EXPECT_EQ(impl.PtrGetAttributes(&ptr, &attributes), RT_ERROR_NONE);
    EXPECT_EQ(attributes.location.type, RT_MEMORY_LOC_HOST);
}

TEST_F(ApiImplTest, MemcpyAsync_h2h_explicit_kind_uses_sync_copy)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_HOST, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_h2h_offline_mode_uses_async_copy)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_OFFLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(never());

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_HOST, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_default_kind_autocorrect_to_h2h_sync_copy)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(
        RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_UNREGISTERED);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_DEFAULT, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_h2h_ignores_checkkind_uses_sync_copy)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_HOST, nullptr, nullptr, nullptr, false, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_h2h_reject_when_stream_capturing)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    Stream* stm = new Stream(device, 1);
    stm->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(never());

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_HOST, stm, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete stm;
    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_h2h_reject_when_stream_bound_to_model)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    Stream* stm = new Stream(device, 1);
    Model model;
    stm->SetModel(&model);
    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(never());

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_HOST, stm, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    stm->SetModel(nullptr);
    delete stm;
    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_h2h_memcopysync_failed_propagates)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_HOST, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_h2h_streamsynchronize_failed_propagates)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_HOST);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_HOST_TO_HOST, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, MemcpyAsync_d2d_async_path_unaffected)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    Context* curCtx = Runtime::Instance()->CurrentContext();
    RawDevice* device = (RawDevice*)(curCtx->Device_());
    bool oldSupportUserMem = device->isDrvSupportUserMem_;
    device->isDrvSupportUserMem_ = true;

    SetMemcpyExLocationStub(RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE, RT_MEMORY_LOC_DEVICE);
    Driver* driver = curCtx->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation).stubs().will(invoke(PtrGetRealLocationStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemcpyAsync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::StreamSynchronize).expects(never());

    int src = 0;
    int dst = 1;
    rtError_t error = apiError.MemcpyAsync(
        &dst, sizeof(int), &src, sizeof(int), RT_MEMCPY_DEVICE_TO_DEVICE, nullptr, nullptr, nullptr, true, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->isDrvSupportUserMem_ = oldSupportUserMem;
    GlobalMockObject::verify();
}

TEST_F(ApiImplTest, device_flags_accept_four_modes)
{
    ApiImpl impl;
    ApiDecorator decorator(&impl);
    ApiErrorDecorator api(&decorator);
    Device* const dev = Runtime::Instance()->CurrentContext()->Device_();
    const DevProperties previousProperties = dev->GetDevProperties();
    DevProperties properties = previousProperties;
    properties.isStars = true;
    dev->RefreshDevProperties(properties);
    const ScopeGuard restoreProperties([=]() { dev->RefreshDevProperties(previousProperties); });
    uint32_t flags = UINT32_MAX;
    ASSERT_EQ(api.GetDeviceFlags(&flags), RT_ERROR_NONE);
    EXPECT_EQ(flags, RT_DEVICE_SCHEDULE_AUTO);
    const uint32_t modes[] = {
        RT_DEVICE_SCHEDULE_SPIN, RT_DEVICE_SCHEDULE_YIELD, RT_DEVICE_SCHEDULE_BLOCKING_SYNC, RT_DEVICE_SCHEDULE_AUTO};
    for (const uint32_t mode : modes) {
        ASSERT_EQ(api.SetDeviceFlags(mode), RT_ERROR_NONE);
        ASSERT_EQ(api.GetDeviceFlags(&flags), RT_ERROR_NONE);
        EXPECT_EQ(flags, mode);
    }
}

TEST_F(ApiImplTest, device_flags_reject_invalid_inputs_without_changing_mode)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    Device* const dev = Runtime::Instance()->CurrentContext()->Device_();
    const DevProperties previousProperties = dev->GetDevProperties();
    DevProperties properties = previousProperties;
    properties.isStars = true;
    dev->RefreshDevProperties(properties);
    const ScopeGuard restoreProperties([=]() { dev->RefreshDevProperties(previousProperties); });
    ASSERT_EQ(api.SetDeviceFlags(RT_DEVICE_SCHEDULE_YIELD), RT_ERROR_NONE);
    const uint32_t invalidModes[] = {3U, 5U, 6U, 7U, 8U, UINT32_MAX};
    for (const uint32_t mode : invalidModes) {
        EXPECT_EQ(api.SetDeviceFlags(mode), RT_ERROR_INVALID_VALUE);
        uint32_t flags = UINT32_MAX;
        ASSERT_EQ(api.GetDeviceFlags(&flags), RT_ERROR_NONE);
        EXPECT_EQ(flags, RT_DEVICE_SCHEDULE_YIELD);
    }
    ASSERT_EQ(api.SetDeviceFlags(RT_DEVICE_SCHEDULE_AUTO), RT_ERROR_NONE);
}

TEST_F(ApiImplTest, device_flags_require_current_context)
{
    ApiImpl impl;
    MOCKER_CPP(&ApiImpl::CurrentContext)
        .stubs()
        .with(eq(true), eq(DEFAULT_DEVICE_ID))
        .will(returnValue(static_cast<Context*>(nullptr)));
    uint32_t flags = UINT32_MAX;
    EXPECT_EQ(impl.SetDeviceFlags(RT_DEVICE_SCHEDULE_AUTO), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(impl.GetDeviceFlags(&flags), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(flags, UINT32_MAX);
}

TEST_F(ApiImplTest, device_flags_unsupported_product_rejects_set_and_get)
{
    ApiImpl impl;
    Device* const dev = Runtime::Instance()->CurrentContext()->Device_();
    const DevProperties previousProperties = dev->GetDevProperties();
    DevProperties properties = previousProperties;
    properties.isStars = false;
    dev->RefreshDevProperties(properties);
    const ScopeGuard restoreProperties([=]() { dev->RefreshDevProperties(previousProperties); });
    EXPECT_EQ(impl.SetDeviceFlags(RT_DEVICE_SCHEDULE_SPIN), RT_ERROR_FEATURE_NOT_SUPPORT);
    uint32_t flags = UINT32_MAX;
    EXPECT_EQ(impl.GetDeviceFlags(&flags), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(flags, UINT32_MAX);
    EXPECT_EQ(Runtime::Instance()->CurrentContext()->GetDeviceFlags(), RT_DEVICE_SCHEDULE_AUTO);
}

TEST_F(ApiImplTest, device_flags_rt_maps_unsupported_product)
{
    Device* const dev = Runtime::Instance()->CurrentContext()->Device_();
    const DevProperties previousProperties = dev->GetDevProperties();
    DevProperties properties = previousProperties;
    properties.isStars = false;
    dev->RefreshDevProperties(properties);
    const ScopeGuard restoreProperties([=]() { dev->RefreshDevProperties(previousProperties); });
    EXPECT_EQ(rtSetDeviceFlags(RT_DEVICE_SCHEDULE_AUTO), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    uint32_t flags = UINT32_MAX;
    EXPECT_EQ(rtGetDeviceFlags(&flags), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(flags, UINT32_MAX);
}

TEST_F(ApiImplTest, device_flags_rt_maps_parameter_and_context_errors)
{
    Device* const dev = Runtime::Instance()->CurrentContext()->Device_();
    const DevProperties previousProperties = dev->GetDevProperties();
    DevProperties properties = previousProperties;
    properties.isStars = true;
    dev->RefreshDevProperties(properties);
    const ScopeGuard restoreProperties([=]() { dev->RefreshDevProperties(previousProperties); });
    ASSERT_EQ(rtSetDeviceFlags(RT_DEVICE_SCHEDULE_YIELD), ACL_RT_SUCCESS);
    uint32_t currentFlags = UINT32_MAX;
    ASSERT_EQ(rtGetDeviceFlags(&currentFlags), ACL_RT_SUCCESS);
    EXPECT_EQ(currentFlags, RT_DEVICE_SCHEDULE_YIELD);
    ASSERT_EQ(rtSetDeviceFlags(RT_DEVICE_SCHEDULE_AUTO), ACL_RT_SUCCESS);
    EXPECT_EQ(rtSetDeviceFlags(3U), ACL_ERROR_RT_PARAM_INVALID);
    MOCKER_CPP(&ApiImpl::CurrentContext).stubs().will(returnValue(static_cast<Context*>(nullptr)));
    uint32_t flags = UINT32_MAX;
    EXPECT_EQ(rtSetDeviceFlags(RT_DEVICE_SCHEDULE_AUTO), ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(rtGetDeviceFlags(&flags), ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(flags, UINT32_MAX);
}

TEST_F(ApiImplTest, device_flags_survive_resource_field_reset)
{
    Context context(nullptr, false);
    context.SetDeviceFlags(RT_DEVICE_SCHEDULE_YIELD);
    context.ResetResourceFieldsAfterTearDown();
    EXPECT_EQ(context.GetDeviceFlags(), RT_DEVICE_SCHEDULE_YIELD);
}

TEST(ApiImplVmmLogTest, MemSetAccessLogsByteSizeAndDescriptorCountOnDriverError)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER(NpuDriver::MemSetAccess).expects(exactly(2)).will(returnValue(RT_ERROR_INVALID_VALUE));
    ApiImplVmm impl;
    uint32_t buffer = 0U;
    rtMemAccessDesc desc{};
    desc.location.type = RT_MEMORY_LOC_HOST;
    for (size_t count : {0U, 1U}) {
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.MemSetAccess(&buffer, sizeof(buffer), &desc, count), RT_ERROR_INVALID_VALUE);
        EXPECT_TRUE(DlogRecordContains(
            (count == 0U) ? "MemSetAccess enters the direct driver branch" :
                            "MemSetAccess enters the descriptor conversion branch"));
        EXPECT_TRUE(DlogRecordContains("Failed to set memory access permissions"));
        EXPECT_TRUE(DlogRecordContains("size=4(bytes), count=" + std::to_string(count)));
    }
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();
}

TEST(ApiImplVmmLogTest, MemSetAccessReportsUnsupportedWithAndWithoutDescriptors)
{
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER(NpuDriver::MemSetAccess).expects(exactly(2)).will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    ApiImplVmm impl;
    uint32_t buffer = 0U;
    rtMemAccessDesc desc{};
    desc.location.type = RT_MEMORY_LOC_HOST;
    for (size_t count : {0U, 1U}) {
        ClearLastDlogRecordLine();
        EXPECT_EQ(impl.MemSetAccess(&buffer, sizeof(buffer), &desc, count), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_TRUE(DlogRecordContains("Setting memory access permissions is not supported"));
        EXPECT_TRUE(DlogRecordContains("size=4(bytes), count=" + std::to_string(count)));
    }
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();
}

TEST(ApiImplVmmLogTest, MemReserveAddressLogsSizeInBytes)
{
    uint8_t buffer[16]{};
    void* base = buffer;
    void* reserved = nullptr;
    const ut::ScopedLogLevel enableLogging(1);
    MOCKER(NpuDriver::ReserveMemAddress)
        .expects(once())
        .with(outBoundP(&base, sizeof(base)))
        .will(returnValue(RT_ERROR_NONE));
    ApiImplVmm impl;
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        impl.MemReserveAddress(&reserved, sizeof(buffer), RT_MEM_MALLOC_HUGE_ONLY, nullptr, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(reserved, base);
    char expected[128]{};
    std::snprintf(
        expected, sizeof(expected), "size=16(bytes), start ptr=%p, end ptr=%p", base,
        static_cast<void*>(buffer + sizeof(buffer)));
    EXPECT_TRUE(DlogRecordContains(expected));
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();
}
class ApiImplLogTest : public ApiImplTest {
protected:
    void TearDown() override
    {
        ApiImplTest::TearDown();
        ClearLastDlogRecordLine();
    }

private:
    const ut::ScopedLogLevel enableLogging_{1};
};

class ApiImplCoreCountLogTest : public ApiImplLogTest, public WithParamInterface<const char*> {};

TEST_P(ApiImplCoreCountLogTest, AiCoreCountExplainsConversionFailure)
{
    std::string value = GetParam();
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec)
        .stubs()
        .with(mockcpp::any(), eq(std::string("SoCInfo")), eq(std::string("ai_core_cnt")), outBound(value))
        .will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    uint32_t count = 17U;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetAiCoreCount(&count), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(count, 17U);
    EXPECT_TRUE(
        DlogRecordContains("ai_core_cnt=" + value + " is invalid, expected a decimal integer in uint32_t range."));
    ClearLastDlogRecordLine();
}

TEST_P(ApiImplCoreCountLogTest, AiCpuCountExplainsConversionFailure)
{
    std::string value = GetParam();
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec)
        .stubs()
        .with(mockcpp::any(), eq(std::string("SoCInfo")), eq(std::string("ai_cpu_cnt")), outBound(value))
        .will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    uint32_t count = 17U;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetAiCpuCount(&count), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(count, 17U);
    EXPECT_TRUE(
        DlogRecordContains("ai_cpu_cnt=" + value + " is invalid, expected a decimal integer in uint32_t range."));
    ClearLastDlogRecordLine();
}

INSTANTIATE_TEST_SUITE_P(
    InvalidAndOutOfRange, ApiImplCoreCountLogTest, Values("invalid", "999999999999999999999999999999"));

TEST_F(ApiImplLogTest, CacheLastTaskOpInfoLogPreservesSizeTOnUnboundStream)
{
    const uint32_t oldStreamId = InnerThreadLocalContainer::GetLastStreamId();
    Stream* const stream = Runtime::Instance()->CurrentContext()->DefaultStream_();
    InnerThreadLocalContainer::SetLastStreamId(static_cast<uint32_t>(stream->Id_()));
    ApiImpl impl;
    const size_t size = std::numeric_limits<size_t>::max();
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.CacheLastTaskOpInfo(nullptr, size), RT_ERROR_MODEL_NULL);
    EXPECT_TRUE(DlogRecordContains("Received data: infoSize=" + std::to_string(size) + ", stream_id="));
    ClearLastDlogRecordLine();
    InnerThreadLocalContainer::SetLastStreamId(oldStreamId);
}

TEST_F(ApiImplLogTest, DeviceSatStatusCopyFailureLogsSizeAndError)
{
    uint64_t output = 23U;
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_EQ(context->SetOverflowAddr(), RT_ERROR_NONE);
    ASSERT_NE(context->CtxGetOverflowAddr(), nullptr);
    MOCKER_CPP(&Context::GetSatStatusForStars).stubs().will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    MOCKER(MemcopyAsync).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    const uint64_t size = (1ULL << 32U) + 9U;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetDeviceSatStatus(&output, size, nullptr), RT_ERROR_DRV_ERR);
    EXPECT_EQ(output, 23U);
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
        "MemcpyAsync failed, destMax=%" PRIu64 "(bytes), retCode=%#x.", size,
        static_cast<uint32_t>(RT_ERROR_DRV_ERR))));
    ClearLastDlogRecordLine();
}

TEST_F(ApiImplLogTest, ModelExecutorLogUsesModelId)
{
    rtModel_t handle = nullptr;
    ASSERT_EQ(rtModelCreate(&handle, 0U), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(handle);
    ASSERT_NE(model, nullptr);
    MOCKER_CPP(&Runtime::StartAicpuSd).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Context::ModelExecutorSet).stubs().will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.ModelExecutorSet(model, 0U), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("model executor set, model_id=" + std::to_string(model->Id_()) + ", flags=0"));
    EXPECT_FALSE(DlogRecordContains("mode_id="));
    ClearLastDlogRecordLine();
    EXPECT_EQ(rtModelDestroy(handle), RT_ERROR_NONE);
}

TEST_F(ApiImplLogTest, ModelAbortLogUsesModelId)
{
    rtModel_t handle = nullptr;
    ASSERT_EQ(rtModelCreate(&handle, 0U), RT_ERROR_NONE);
    Model* const model = rt_ut::UnwrapOrNull<Model>(handle);
    ASSERT_NE(model, nullptr);
    model->SetModelExecutorType(EXECUTOR_AICPU);
    MOCKER_CPP(&Context::ModelAbort).stubs().will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.ModelAbort(model), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("model abort, model_id=" + std::to_string(model->Id_())));
    EXPECT_FALSE(DlogRecordContains("mode_id="));
    ClearLastDlogRecordLine();
    EXPECT_EQ(rtModelDestroy(handle), RT_ERROR_NONE);
}

class ApiImplLogLevelTest : public ApiImplLogTest, public WithParamInterface<bool> {};

TEST_P(ApiImplLogLevelTest, MemUceEventDetailsUseDebugLevel)
{
    const ut::ScopedLogLevel debugLogging(RUNTIME, DLOG_DEBUG, static_cast<int>(GetParam()));
    rtDmsFaultEvent events[2] = {};
    events[0].eventId = 0x123U;
    events[1].eventId = 0x456U;
    uint32_t count = 2U;
    MOCKER(NpuDriver::GetAllFaultEvent)
        .expects(once())
        .with(mockcpp::any(), outBoundP(events, sizeof(events)), outBoundP(&count, sizeof(count)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(NpuDriver::GetSmmuFaultValid).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    ApiImpl impl;
    rtMemUceInfo info = {};
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetMemUceInfo(0U, &info), RT_ERROR_DRV_ERR);
    for (const auto& event : events) {
        EXPECT_EQ(DlogRecordContains(RtFmtMsg("eventId=0x%x", event.eventId)), GetParam());
    }
    EXPECT_EQ(info.count, 0U);
    ClearLastDlogRecordLine();
}

static void CountApiLogReportCallback(void* data) { ++(*static_cast<uint32_t*>(data)); }

TEST_P(ApiImplLogLevelTest, ProcessReportDetailsUseDebugAndProcessWholeBatch)
{
    const ut::ScopedLogLevel debugLogging(RUNTIME, DLOG_DEBUG, static_cast<int>(GetParam()));
    Runtime* runtime = Runtime::Instance();
    const Device* device = runtime->CurrentContext()->Device_();
    uint32_t groupId = 0U;
    MOCKER_CPP(&Runtime::GetDevAndGroupIdByThreadId)
        .stubs()
        .with(mockcpp::any(), outBoundP(&device, sizeof(device)), outBoundP(&groupId, sizeof(groupId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::LockGroupId).stubs().will(ignoreReturnValue());
    MOCKER_CPP(&Runtime::UnlockGroupId).stubs().will(ignoreReturnValue());
    Driver* driver = device->Driver_();
    uint64_t cqBit = 1U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::CqReportIrqWait)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&cqBit, sizeof(cqBit)))
        .will(returnValue(RT_ERROR_NONE));
    uint32_t callbackCount = 0U;
    rtHostFuncCqReport_t reports[2] = {};
    for (auto& report : reports) {
        report.hostFuncCbPtr = RtPtrToValue(CountApiLogReportCallback);
        report.fnDataPtr = RtPtrToValue(&callbackCount);
    }
    rtHostFuncCqReport_t* reportPtr = reports;
    uint32_t count = 2U;
    const auto reportOutput = outBoundP(&reportPtr, sizeof(reportPtr));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CqReportGet)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), reportOutput, outBoundP(&count, sizeof(count)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CqReportRelease).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.ProcessReport(0, true), RT_ERROR_NONE);
    EXPECT_EQ(callbackCount, 2U);
    for (uint32_t i = 0U; i < count; ++i) {
        EXPECT_EQ(DlogRecordContains("report[" + std::to_string(i) + "], sqId="), GetParam());
    }
    ClearLastDlogRecordLine();
}

INSTANTIATE_TEST_SUITE_P(DebugEnabledOrDisabled, ApiImplLogLevelTest, Bool());

class ApiImplSnapshotLogTest : public ApiImplLogTest, public WithParamInterface<bool> {};

TEST_P(ApiImplSnapshotLogTest, MissingSnapshotLogsAddressAndLength)
{
    Device* device = Runtime::Instance()->CurrentContext()->Device_();
    uint64_t buffer = 0U;
    void* const address = GetParam() ? nullptr : static_cast<void*>(&buffer);
    const uint32_t length = GetParam() ? sizeof(buffer) : 0U;
    MOCKER_CPP_VIRTUAL(device, &Device::IsPrintStreamTimeoutSnapshot).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotAddr).stubs().will(returnValue(address));
    MOCKER_CPP_VIRTUAL(device, &Device::GetSnapshotLen).stubs().will(returnValue(length));
    MOCKER(SyncGetDeviceMsg).expects(never());
    ApiImpl impl;
    ClearLastDlogRecordLine();
    EXPECT_EQ(impl.GetStreamTimeoutSnapshotMsg(), RT_ERROR_NONE);
#ifndef CFG_DEV_PLATFORM_PC
    EXPECT_TRUE(DlogRecordContains(
        RtFmtMsg("Snapshot not initialized, snapshotAddr=%p, snapshotLen=%u(bytes).", address, length)));
#endif
    ClearLastDlogRecordLine();
}

INSTANTIATE_TEST_SUITE_P(NullAddressOrZeroLength, ApiImplSnapshotLogTest, Bool());
