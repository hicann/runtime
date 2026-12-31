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
#include <cstdlib>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#define private public
#define protected public
#include "runtime.hpp"
#include "engine.hpp"
#include "raw_device.hpp"
#include "ctrl_sq.hpp"
#include "module.hpp"
#include "event.hpp"
#include "task_info.hpp"
#include "task.hpp"
#include "stream.hpp"
#include "davinci_kernel_task.h"
#include "device/device_error_proc.hpp"
#include "program.hpp"
#include "uma_arg_loader.hpp"
#include "npu_driver.hpp"
#include "ctrl_res_pool.hpp"
#include "stream_sqcq_manage.hpp"
#include "context.hpp"
#include "api_impl.hpp"
#include "aicpu_err_msg.hpp"
#include "model_execute_task.h"
#include "thread_local_container.hpp"
#include "runtime_exit_test_helper.h"
#include "device_snapshot.hpp"
#include "runtime_dump_task.h"
#undef private
#undef protected
#include "rdma_task.h"
#include "device_sq_cq_pool.hpp"
#include "sq_addr_memory_pool.hpp"
#include "platform/platform_info.h"
#include "rt_unwrap.h"
#include "task_test_helper.h"
#include "common/rt_utest_context_reset_helper.hpp"

using namespace testing;
using namespace cce::runtime;

static uint64_t g_expectCoreId0 = 0U;
static uint64_t g_expectCoreId1 = 0U;
static uint64_t g_expectAicCond = 0U;
static uint64_t g_expectRsvExt0 = 0U;
static uint32_t g_expectAicCondIndex = 1U;
static RawDevice* g_deferredSyncArgsDevice = nullptr;
static SyncFuncArgs* g_deferredSyncArgs = nullptr;

static rtError_t MemCopySyncCallbackStub(void*, const uint64_t, const void*, const uint64_t, const rtMemcpyKind_t)
{
    return RT_ERROR_NONE;
}

static void ObserveDeferredSyncArgsDestroy(SyncFuncArgs* const args)
{
    EXPECT_EQ(args, g_deferredSyncArgs);
    EXPECT_NE(g_deferredSyncArgsDevice, nullptr);
    if (g_deferredSyncArgsDevice != nullptr) {
        EXPECT_EQ(g_deferredSyncArgsDevice->taskFactory_, nullptr);
    }
}

namespace {
constexpr char_t AICORE_SYNC_MATCH_CHECK_ENV_NAME[] = "ASCEND_AICORE_SYNC_MATCH_CHECK";

int32_t GetEnabledAiCoreTaskSyncCheckEnvStub(const char_t* const name, char_t* const value, const uint32_t len)
{
    EXPECT_STREQ(name, AICORE_SYNC_MATCH_CHECK_ENV_NAME);
    EXPECT_EQ(len, 2U);
    value[0U] = '1';
    value[1U] = '\0';
    return EN_OK;
}

int32_t GetDisabledAiCoreTaskSyncCheckEnvStub(const char_t* const name, char_t* const value, const uint32_t len)
{
    EXPECT_STREQ(name, AICORE_SYNC_MATCH_CHECK_ENV_NAME);
    EXPECT_EQ(len, 2U);
    value[0U] = '0';
    value[1U] = '\0';
    return EN_OK;
}

drvError_t EnableAiCoreTaskSyncCheckStub(
    const uint32_t devId, const int32_t cmd, void* const param, const size_t paramSize, void* const out,
    size_t* const outSize)
{
    EXPECT_EQ(devId, 0U);
    EXPECT_EQ(cmd, TSDRV_CTL_CMD_CTRL_MSG);
    EXPECT_EQ(paramSize, sizeof(tsdrv_ctrl_msg));
    EXPECT_NE(param, nullptr);
    EXPECT_NE(out, nullptr);
    EXPECT_NE(outSize, nullptr);
    if ((param == nullptr) || (out == nullptr) || (outSize == nullptr)) {
        return DRV_ERROR_INVALID_VALUE;
    }
    EXPECT_EQ(*outSize, sizeof(ts_ctrl_msg_body_t));

    const auto* const controlMessage = static_cast<const tsdrv_ctrl_msg*>(param);
    EXPECT_EQ(controlMessage->msg_len, sizeof(ts_ctrl_msg_body_t));
    EXPECT_NE(controlMessage->msg, nullptr);
    if (controlMessage->msg == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    const auto* const request = static_cast<const ts_ctrl_msg_body_t*>(controlMessage->msg);
    EXPECT_EQ(request->type, OP_ENABLE_AICORE_SYNC_CHECK);
    return DRV_ERROR_NONE;
}
} // namespace

class CtrlSQSetupFailStream : public Stream {
public:
    explicit CtrlSQSetupFailStream(Device* const dev) : Stream(dev, 0U, RT_STREAM_PRIMARY_DEFAULT) {}

    rtError_t Setup() override { return RT_ERROR_DRV_ERR; }
};

rtError_t CheckStarsCoreErrorInfoStub(
    const StarsDeviceErrorInfo* const info, const uint64_t errorNumber, const Device* const dev,
    const DeviceErrorProc* const insPtr)
{
    EXPECT_EQ(info->u.coreErrorInfo.info[0].coreId, g_expectCoreId0);
    EXPECT_EQ(info->u.coreErrorInfo.info[1].coreId, g_expectCoreId1);
    EXPECT_EQ(info->u.coreErrorInfo.info[g_expectAicCondIndex].aicCond, g_expectAicCond);
    EXPECT_EQ(info->u.coreErrorInfo.info[g_expectAicCondIndex].rsvExt[0], g_expectRsvExt0);
    return RT_ERROR_NONE;
}

class DeviceTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);
        ASSERT_EQ(ut::WaitForCurrentDeviceInitialization(), RT_ERROR_NONE);
    }

    virtual void TearDown() { ut::ResetPrimaryDeviceIfActiveWithDeviceDown(); }
};

class AiCoreTaskSyncCheckDeviceTest : public testing::Test {
protected:
    void TearDown() override { GlobalMockObject::verify(); }
};

TEST_F(DeviceTest, InitDevInfoProcFuncCachesRegisteredTable)
{
    DevDynInfoProcFunc original{};
    ASSERT_EQ(GET_DEV_INFO_PROC_FUNC(CHIP_910_B_93, original), RT_ERROR_NONE);
    const ScopeGuard restore(
        [&original]() { (void)DevInfoManage::Instance().RegDevInfoProcFunc(CHIP_910_B_93, original); });

    DevDynInfoProcFunc expected = original;
    expected.memProcFunc.memCopySync = &MemCopySyncCallbackStub;
    ASSERT_TRUE(DevInfoManage::Instance().RegDevInfoProcFunc(CHIP_910_B_93, expected));

    RawDevice device(0U);
    device.chipType_ = CHIP_910_B_93;
    device.InitDevInfoProcFuncCache();
    ASSERT_TRUE(DevInfoManage::Instance().RegDevInfoProcFunc(CHIP_910_B_93, original));
    EXPECT_EQ(device.GetCachedDevInfoProcFunc().memProcFunc.memCopySync, &MemCopySyncCallbackStub);
}

TEST_F(AiCoreTaskSyncCheckDeviceTest, PlatformFeatureUnsupportedSkipsTsFeatureEnvironmentAndDriver)
{
    RawDevice device(0U);
    ASSERT_EQ(GET_CHIP_FEATURE_SET(CHIP_DAVID, device.featureSet_), RT_ERROR_NONE);
    ASSERT_FALSE(device.IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_EARLY_START));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport).expects(never());
    MOCKER(mmGetEnv).expects(never());
    MOCKER(halTsdrvCtl).expects(never());

    EXPECT_EQ(device.InitAiCoreTaskSyncCheck(), RT_ERROR_NONE);
    EXPECT_FALSE(device.IsAiCoreTaskSyncCheckEnabled());
}

TEST_F(AiCoreTaskSyncCheckDeviceTest, FeatureUnsupportedSkipsEnvironmentAndDriver)
{
    RawDevice device(0U);
    ASSERT_EQ(GET_CHIP_FEATURE_SET(CHIP_CLOUD_V6, device.featureSet_), RT_ERROR_NONE);
    ASSERT_TRUE(device.IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_EARLY_START));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport)
        .expects(once())
        .with(TS_FEATURE_AICORE_SYNC_MATCH_CHECK)
        .will(returnValue(false));
    MOCKER(mmGetEnv).expects(never());
    MOCKER(halTsdrvCtl).expects(never());

    EXPECT_EQ(device.InitAiCoreTaskSyncCheck(), RT_ERROR_NONE);
    EXPECT_FALSE(device.IsAiCoreTaskSyncCheckEnabled());
}

TEST_F(AiCoreTaskSyncCheckDeviceTest, DisabledEnvironmentSkipsDriver)
{
    RawDevice device(0U);
    ASSERT_EQ(GET_CHIP_FEATURE_SET(CHIP_CLOUD_V6, device.featureSet_), RT_ERROR_NONE);
    ASSERT_TRUE(device.IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_EARLY_START));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport)
        .expects(once())
        .with(TS_FEATURE_AICORE_SYNC_MATCH_CHECK)
        .will(returnValue(true));
    MOCKER(mmGetEnv).expects(once()).will(invoke(GetDisabledAiCoreTaskSyncCheckEnvStub));
    MOCKER(halTsdrvCtl).expects(never());

    EXPECT_EQ(device.InitAiCoreTaskSyncCheck(), RT_ERROR_NONE);
    EXPECT_FALSE(device.IsAiCoreTaskSyncCheckEnabled());
}

TEST_F(AiCoreTaskSyncCheckDeviceTest, EnabledEnvironmentEnablesDeviceCheck)
{
    const bool originalOstFlag = Runtime::Instance()->GetEnableOstFlag();
    const ScopeGuard restoreOstFlag([originalOstFlag]() { Runtime::Instance()->SetEnableOstFlag(originalOstFlag); });
    Runtime::Instance()->SetEnableOstFlag(true);

    RawDevice device(0U);
    ASSERT_EQ(GET_CHIP_FEATURE_SET(CHIP_CLOUD_V6, device.featureSet_), RT_ERROR_NONE);
    ASSERT_TRUE(device.IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_EARLY_START));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport)
        .expects(once())
        .with(TS_FEATURE_AICORE_SYNC_MATCH_CHECK)
        .will(returnValue(true));
    MOCKER(mmGetEnv).expects(once()).will(invoke(GetEnabledAiCoreTaskSyncCheckEnvStub));
    MOCKER(halTsdrvCtl).expects(once()).will(invoke(EnableAiCoreTaskSyncCheckStub));

    EXPECT_EQ(device.InitAiCoreTaskSyncCheck(), RT_ERROR_NONE);
    EXPECT_TRUE(device.IsAiCoreTaskSyncCheckEnabled());
    EXPECT_TRUE(Runtime::Instance()->GetEnableOstFlag());
}

TEST_F(AiCoreTaskSyncCheckDeviceTest, DriverFailureKeepsDeviceCheckDisabled)
{
    RawDevice device(0U);
    ASSERT_EQ(GET_CHIP_FEATURE_SET(CHIP_CLOUD_V6, device.featureSet_), RT_ERROR_NONE);
    ASSERT_TRUE(device.IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_EARLY_START));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport)
        .expects(once())
        .with(TS_FEATURE_AICORE_SYNC_MATCH_CHECK)
        .will(returnValue(true));
    MOCKER(mmGetEnv).expects(once()).will(invoke(GetEnabledAiCoreTaskSyncCheckEnvStub));
    MOCKER(halTsdrvCtl).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(device.InitAiCoreTaskSyncCheck(), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    EXPECT_FALSE(device.IsAiCoreTaskSyncCheckEnabled());
}

TEST(UserBufDeviceTest, AllocAndFreeUserBufAddr)
{
    constexpr char_t COMPAT_MODE_ENV[] = "ASCEND_OP_COMPATIBILITY_MODE";
    const char_t* const previousEnv = getenv(COMPAT_MODE_ENV);
    const bool hadPreviousEnv = previousEnv != nullptr;
    const std::string previousValue = hadPreviousEnv ? previousEnv : "";
    setenv(COMPAT_MODE_ENV, "0", 1);
    EXPECT_EQ(rtSetDevice(0), RT_ERROR_NONE);

    {
        void* allocatedAddr = reinterpret_cast<void*>(0x1234000UL);
        NpuDriver driver;
        RawDevice device(0U);
        device.driver_ = &driver;
        DevProperties properties{};
        properties.userBufferSize = USER_BUFFER_SIZE_64M;
        device.RefreshDevProperties(properties);
        MOCKER(halMemAlloc)
            .expects(once())
            .with(
                outBoundP(&allocatedAddr, sizeof(allocatedAddr)), eq(static_cast<UINT64>(USER_BUFFER_SIZE_64M)),
                mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        MOCKER(halMemFree).expects(once()).with(eq(allocatedAddr)).will(returnValue(DRV_ERROR_NONE));

        setenv(COMPAT_MODE_ENV, "1", 1);
        EXPECT_EQ(device.AllocUserBufAddr(), RT_ERROR_NONE);
        EXPECT_EQ(device.GetUserBufAddr(), RtPtrToValue(allocatedAddr));
        device.FreeUserBufAddr();
        EXPECT_EQ(device.GetUserBufAddr(), 0UL);
        device.FreeUserBufAddr();
        device.driver_ = nullptr;
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }

    setenv(COMPAT_MODE_ENV, "0", 1);
    ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
    if (hadPreviousEnv) {
        setenv(COMPAT_MODE_ENV, previousValue.c_str(), 1);
    } else {
        unsetenv(COMPAT_MODE_ENV);
    }
}

TEST(UserBufDeviceTest, RetainUserBufAddrForCleanupWhenMemSetFails)
{
    constexpr char_t COMPAT_MODE_ENV[] = "ASCEND_OP_COMPATIBILITY_MODE";
    const char_t* const previousEnv = getenv(COMPAT_MODE_ENV);
    const std::string previousValue = previousEnv == nullptr ? "" : previousEnv;
    const ScopeGuard restoreEnv([&]() {
        if (previousEnv == nullptr) {
            unsetenv(COMPAT_MODE_ENV);
        } else {
            setenv(COMPAT_MODE_ENV, previousValue.c_str(), 1);
        }
    });
    setenv(COMPAT_MODE_ENV, "1", 1);

    void* allocatedAddr = reinterpret_cast<void*>(0x1234000UL);
    NpuDriver driver;
    RawDevice device(0U);
    device.driver_ = &driver;
    DevProperties properties{};
    properties.userBufferSize = 64U;
    device.RefreshDevProperties(properties);
    MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::DevMemAllocWithBackupFlag)
        .expects(once())
        .with(outBoundP(&allocatedAddr), eq(64U))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::MemSetSync)
        .expects(once())
        .with(eq(static_cast<const void*>(allocatedAddr)), eq(64U), eq(0U), eq(64U))
        .will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::DevMemFree)
        .expects(once())
        .with(eq(allocatedAddr), eq(0U))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(device.AllocUserBufAddr(), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(device.GetUserBufAddr(), RtPtrToValue(allocatedAddr));
    device.FreeUserBufAddr();
    EXPECT_EQ(device.GetUserBufAddr(), 0UL);
    device.driver_ = nullptr;
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(DeviceTest, module_alloc_03)
{
    rtError_t error;
    Program* program;
    rtDevBinary_t bin;
    Module* module1;
    Runtime* rt = ((Runtime*)Runtime::Instance());
    MOCKER(drvMemAllocL2buffAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    bin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    bin.version = 1;
    bin.data = &bin;
    bin.length = sizeof(bin);
    error = rt->ProgramRegister(&bin, &program);
    EXPECT_EQ(error, RT_ERROR_NONE);
    program->SetProgMemType(Program::PROGRAM_MEM_FAST);

    RawDevice* dev = new RawDevice(1);
    dev->Init();
    dev->chipType_ = CHIP_END;
    dev->l2buffer_ = &bin;

    NpuDriver drv;
    dev->driver_ = &drv;
    MOCKER_CPP_VIRTUAL(&drv, &NpuDriver::LoadProgram).stubs().will(returnValue(RT_ERROR_NONE));

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    const char* kernelName = "test";
    (void)program->AppendKernelName(kernelName);

    program->SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_VECTOR);
    module1 = dev->ModuleAlloc(program);
    EXPECT_NE(module1, (Module*)NULL);
    program->SetProgMemType(Program::PROGRAM_MEM_FAST);

    dev->ModuleRelease(module1);

    delete dev;

    rt->PutProgram(program);
}

TEST_F(DeviceTest, IsSmmuFaultGetValidFailed)
{
    MOCKER(NpuDriver::GetSmmuFaultValid).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_FALSE(IsSmmuFault(0));
}

TEST_F(DeviceTest, module_alloc_04)
{
    rtError_t error;
    Program* program;
    rtDevBinary_t bin;
    Module* module1;
    Module* module2;

    Runtime* rt = ((Runtime*)Runtime::Instance());

    MOCKER(drvMemAllocL2buffAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    bin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    bin.version = 1;
    bin.data = &bin;
    bin.length = sizeof(bin);
    error = rt->ProgramRegister(&bin, &program);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* dev = new RawDevice(1);
    dev->Init();

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    const char* kernelName = "test";
    (void)program->AppendKernelName(kernelName);

    program->SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_AICPU);
    module1 = dev->ModuleAlloc(program);
    EXPECT_NE(module1, (Module*)NULL);
    uint32_t cnt1 = 0U;
    uint32_t cnt2 = 0U;
    Kernel* kernel = (Kernel*)malloc(sizeof(Kernel));
    kernel->SetMixType(MIX_AIC);
    module1->GetPrefetchCnt(kernel, cnt1, cnt2);
    kernel->SetMixType(MIX_AIV);
    module1->GetPrefetchCnt(kernel, cnt1, cnt2);
    kernel->SetMixType(MIX_AIC_AIV_MAIN_AIC);
    module1->GetPrefetchCnt(kernel, cnt1, cnt2);
    kernel->SetMixType(NO_MIX);

    module2 = dev->ModuleAlloc(program);
    EXPECT_EQ(module2, module1);

    dev->ModuleRelease(module1);
    dev->ModuleRelease(module2);

    free(kernel);
    delete dev;

    rt->PutProgram(program);
}

TEST_F(DeviceTest, module_alloc_05)
{
    rtError_t error;
    Program* program;
    rtDevBinary_t bin;
    Module* module1;
    Module* module2;

    Runtime* rt = ((Runtime*)Runtime::Instance());

    MOCKER(drvMemAllocL2buffAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    bin.magic = RT_DEV_BINARY_MAGIC_PLAIN_AIVEC;
    bin.version = 1;
    bin.data = &bin;
    bin.length = sizeof(bin);
    error = rt->ProgramRegister(&bin, &program);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* dev = new RawDevice(1);
    dev->Init();

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    const char* kernelName = "test";
    (void)program->AppendKernelName(kernelName);

    program->SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_VECTOR);
    module1 = dev->ModuleAlloc(program);
    EXPECT_NE(module1, (Module*)NULL);
    uint32_t cnt1 = 0U;
    uint32_t cnt2 = 0U;
    Kernel* kernel = (Kernel*)malloc(sizeof(Kernel));
    module1->GetPrefetchCnt(kernel, cnt1, cnt2);

    module2 = dev->ModuleAlloc(program);
    EXPECT_EQ(module2, module1);

    dev->ModuleRelease(module1);
    dev->ModuleRelease(module2);

    free(kernel);
    delete dev;

    rt->PutProgram(program);
}

TEST_F(DeviceTest, module_alloc_load_fail_in_rawdev)
{
    rtError_t error;
    Program* program;
    rtDevBinary_t bin;
    Module* module1;

    Runtime* rt = ((Runtime*)Runtime::Instance());

    MOCKER(drvMemAllocL2buffAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    MOCKER_CPP(&Module::Load).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    bin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    bin.version = 1;
    bin.data = &bin;
    bin.length = sizeof(bin);
    error = rt->ProgramRegister(&bin, &program);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* dev = new RawDevice(1);
    dev->Init();

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    module1 = dev->ModuleAlloc(program);
    EXPECT_EQ(module1, (Module*)NULL);

    delete dev;

    rt->PutProgram(program);
}

TEST_F(DeviceTest, module_alloc_load_fail_in_stubdev)
{
    rtError_t error;
    Program* program;
    rtDevBinary_t bin;
    Module* module1;

    Runtime* rt = ((Runtime*)Runtime::Instance());

    MOCKER(drvMemAllocL2buffAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    MOCKER_CPP(&Module::Load).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    bin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    bin.version = 1;
    bin.data = &bin;
    bin.length = sizeof(bin);
    error = rt->ProgramRegister(&bin, &program);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rt->PutProgram(program);
}

TEST_F(DeviceTest, START_TEST_1)
{
    rtError_t error;
    int32_t devId = 1;
    RawDevice* device = new RawDevice(1);
    error = device->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stream = new Stream(device, 0);

    device->primaryStream_ = stream;
    device->GetPendingNum();
    delete (device);
}

TEST_F(DeviceTest, START_TEST_2)
{
    rtError_t error;
    int32_t devId = 1;
    RawDevice* device = new RawDevice(1);
    device->Init();

    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::Start).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = device->Start();
    device->ProcDeviceErrorInfo();
    device->Stop();
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    delete device;
}

TEST_F(DeviceTest, raw_device_init)
{
    rtError_t error;

    RawDevice* device = new RawDevice(1);

    UmaArgLoader* argLoader = new UmaArgLoader(device);

    MOCKER_CPP_VIRTUAL(argLoader, &UmaArgLoader::Init).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = device->Init();

    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete (argLoader);
    delete (device);
}

TEST_F(DeviceTest, raw_device_task_factory)
{
    rtError_t error;

    RawDevice* device = new RawDevice(1);

    MOCKER_CPP(&TaskFactory::Init).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = device->Init();
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete (device);
}

TEST_F(DeviceTest, device_error_proc3)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device, 524288);
    EXPECT_NE(device, nullptr);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DeviceTest, device_error_proc6)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device, 524288);
    EXPECT_NE(device, nullptr);
    TaskInfo task = {};
    task.isNoRingbuffer = 1U;
    errorProc->ProcErrorInfo(&task);
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

uint16_t g_sId = 0;
uint16_t g_tId = 0;
rtError_t MemCopySyncForRingBuffer2(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    uint32_t DEVICE_RINGBUFFER_SIZE = 2U * 1024U * 1024U;
    uint32_t RINGBUFFER_EXT_ONE_ELEMENT_LENGTH = 12288U; // 4K + 8K
    if (size == DEVICE_RINGBUFFER_SIZE) {
        // ringbuffer 头
        DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
        tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
        tmpCtrlInfo->tail = 1;
        tmpCtrlInfo->head = 0;

        size_t headSize = sizeof(DevRingBufferCtlInfo);
        size_t elementSize = RINGBUFFER_EXT_ONE_ELEMENT_LENGTH;
        uint8_t* infoAddr = reinterpret_cast<uint8_t*>(tmpCtrlInfo) + headSize + (tmpCtrlInfo->head * elementSize);
        RingBufferElementInfo* info = reinterpret_cast<RingBufferElementInfo*>(infoAddr);
        info->errorType = AICORE_ERROR;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        errorInfo->u.coreErrorInfo.comm.streamId = g_sId;
        errorInfo->u.coreErrorInfo.comm.taskId = g_tId;
        errorInfo->u.coreErrorInfo.comm.coreNum = 0U;
    }
    return RT_ERROR_NONE;
}

TEST_F(DeviceTest, device_error_report_ringbuffer_02)
{
    uint16_t streamId;
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_RINGBUFFER_SIZE);
    memset(ctlInfo, 0, DEVICE_ERROR_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = (DEVICE_ERROR_RINGBUFFER_SIZE - sizeof(DevRingBufferCtlInfo));
        uint64_t oneElementLen = sizeof(DeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        DeviceErrorInfo* errorInfo = reinterpret_cast<DeviceErrorInfo*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.coreNum = 1;
        errorInfo->u.coreErrorInfo.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.info[0].aicError = 1;
        rtError_t error = errorProc->ProcessOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);

        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    errorProc->ReportRingBuffer(&streamId);
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, device_error_report_ringbuffer_03)
{
    uint16_t streamId;
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_RINGBUFFER_SIZE);
    memset(ctlInfo, 0, DEVICE_ERROR_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = (DEVICE_ERROR_RINGBUFFER_SIZE - sizeof(DevRingBufferCtlInfo));
        uint64_t oneElementLen = sizeof(DeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        DeviceErrorInfo* errorInfo = reinterpret_cast<DeviceErrorInfo*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.coreNum = 1;
        errorInfo->u.coreErrorInfo.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.info[0].aicError = 1;
        errorProc->ProcessOneElementInRingBuffer(ctlInfo, 0, 1);
        std::unique_ptr<char[]> hostAddr(new (std::nothrow) char[sizeof(DevRingBufferCtlInfo)]);
        errorProc->ProcRingBufferTask(hostAddr.get(), false, 1);
        errorProc->deviceRingBufferAddr_ = hostAddr.get();
        MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::MemCopySync)
            .stubs()
            .will(returnValue(RT_ERROR_NONE));
        errorProc->ReportRingBuffer(&streamId);
        free(ctlInfo);
    }

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtError_t ret = rtDeviceReset(1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

rtError_t MemCopySyncStub1(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
    tmpCtrlInfo->magic = 0;
    tmpCtrlInfo->ringBufferLen = 0;
    return DRV_ERROR_NONE;
}

TEST_F(DeviceTest, AICORE_Normal)
{
    //    MOCKER(halMemAlloc).stubs().will(invoke(halMemAllocStub));
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = (DEVICE_ERROR_RINGBUFFER_SIZE - sizeof(DevRingBufferCtlInfo));
        uint64_t oneElementLen = sizeof(DeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        DeviceErrorInfo* errorInfo = reinterpret_cast<DeviceErrorInfo*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.coreNum = 1;
        errorInfo->u.coreErrorInfo.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.info[0].aicError = 1;
        errorProc->ProcessOneElementInRingBuffer(ctlInfo, 0, 1);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtError_t ret = rtDeviceReset(1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DeviceTest, SDMA_Normal)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = (DEVICE_ERROR_RINGBUFFER_SIZE - sizeof(DevRingBufferCtlInfo));
        uint64_t oneElementLen = sizeof(DeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        DeviceErrorInfo* errorInfo = reinterpret_cast<DeviceErrorInfo*>(info + 1);
        info->errorType = SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.channelStatus = 1;
        errorInfo->u.sdmaErrorInfo.cqeStatus = 1;
        errorProc->ProcessOneElementInRingBuffer(ctlInfo, 0, 1);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtError_t ret = rtDeviceReset(1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DeviceTest, AICPU_Normal_0)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = (DEVICE_ERROR_RINGBUFFER_SIZE - sizeof(DevRingBufferCtlInfo));
        uint64_t oneElementLen = sizeof(DeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        DeviceErrorInfo* errorInfo = reinterpret_cast<DeviceErrorInfo*>(info + 1);
        info->errorType = AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.errcode = 21001;
        errorProc->ProcessOneElementInRingBuffer(ctlInfo, 0, 1);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtError_t ret = rtDeviceReset(1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DeviceTest, AICPU_Normal_1)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = (DEVICE_ERROR_RINGBUFFER_SIZE - sizeof(DevRingBufferCtlInfo));
        uint64_t oneElementLen = sizeof(DeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        DeviceErrorInfo* errorInfo = reinterpret_cast<DeviceErrorInfo*>(info + 1);
        info->errorType = AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.errcode = 99999;
        errorProc->ProcessOneElementInRingBuffer(ctlInfo, 0, 1);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtError_t ret = rtDeviceReset(1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DeviceTest, raw_device_aicpu_model_load)
{
    RawDevice device(0);
    rtError_t error = device.AicpuModelLoad(NULL);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(DeviceTest, raw_device_aicpu_model_execute)
{
    RawDevice device(0);
    uint32_t modelId = 0;
    rtError_t error = device.AicpuModelExecute(modelId);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(DeviceTest, raw_device_aicpu_model_destroy)
{
    RawDevice device(0);
    uint32_t modelId = 0;
    rtError_t error = device.AicpuModelDestroy(modelId);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(DeviceTest, raw_device_aicpu_model_abort)
{
    uint32_t modelId = 0;
    RawDevice device(0);
    rtError_t error = device.AicpuModelAbort(modelId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DeviceTest, DevSetLimit_in_rawdev)
{
    rtSetDevice(1);
    rtLimitType_t type = (rtLimitType_t)0U;
    Device* dev = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    rtError_t error = rtDeviceSetLimit(1, type, 0U);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, DevSetLimit_in_rawdev_01)
{
    rtSetDevice(1);
    rtLimitType_t type = (rtLimitType_t)1U;
    Device* dev = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    rtError_t error = rtDeviceSetLimit(1, type, 0U);
    EXPECT_NE(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->DeviceRelease(dev);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_AICPU_Normal_0)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.type = AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.coreNum = 1;
        errorInfo->u.aicpuErrorInfo.aicpu.rspErrorInfo.errcode = 21001;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);

        errorInfo->u.aicpuErrorInfo.comm.type = FFTS_PLUS_AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.coreNum = 2;
        errorInfo->u.aicpuErrorInfo.comm.exceptionSlotId = 3;
        errorInfo->u.aicpuErrorInfo.comm.dieId = 4;
        errorInfo->u.aicpuErrorInfo.aicpu.info[0].aicpuId = 5;
        errorInfo->u.aicpuErrorInfo.aicpu.info[0].aicpuState = 0x6;
        errorInfo->u.aicpuErrorInfo.aicpu.info[1].aicpuId = 15;
        errorInfo->u.aicpuErrorInfo.aicpu.info[1].aicpuCxtid = 0x8;

        error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_AICPU_Normal_02)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.type = AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.coreNum = 1;
        errorInfo->u.aicpuErrorInfo.aicpu.rspErrorInfo.errcode = 21001;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1, true);
        EXPECT_EQ(error, RT_ERROR_NONE);

        errorInfo->u.aicpuErrorInfo.comm.type = FFTS_PLUS_AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.coreNum = 2;
        errorInfo->u.aicpuErrorInfo.comm.exceptionSlotId = 3;
        errorInfo->u.aicpuErrorInfo.comm.dieId = 4;
        errorInfo->u.aicpuErrorInfo.aicpu.info[0].aicpuId = 5;
        errorInfo->u.aicpuErrorInfo.aicpu.info[0].aicpuState = 0x6;
        errorInfo->u.aicpuErrorInfo.aicpu.info[1].aicpuId = 15;
        errorInfo->u.aicpuErrorInfo.aicpu.info[1].aicpuCxtid = 0x8;

        error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1, true);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_SDMA_Normal_0)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.comm.type = SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.comm.coreNum = 1;
        errorInfo->u.sdmaErrorInfo.sdma.starsInfo[0].sdmaChannelId = 1;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);

        errorInfo->u.coreErrorInfo.comm.coreNum = 1;
        errorInfo->u.coreErrorInfo.info[0].coreId = 1;
        errorInfo->u.coreErrorInfo.info[0].aicError[0] = 0x0;
        errorInfo->u.coreErrorInfo.info[0].aicError[1] = 0x0;
        errorInfo->u.coreErrorInfo.info[0].aicError[2] = 0x0;
        error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);

        errorInfo->u.sdmaErrorInfo.comm.type = FFTS_PLUS_SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.comm.coreNum = 2;
        errorInfo->u.sdmaErrorInfo.comm.exceptionSlotId = 3;
        errorInfo->u.sdmaErrorInfo.comm.dieId = 4;
        errorInfo->u.sdmaErrorInfo.sdma.fftsPlusInfo[0].sdmaChannelId = 5;
        errorInfo->u.sdmaErrorInfo.sdma.fftsPlusInfo[0].sdmaState = 0x6;
        errorInfo->u.sdmaErrorInfo.sdma.fftsPlusInfo[1].sdmaChannelId = 25;
        errorInfo->u.sdmaErrorInfo.sdma.fftsPlusInfo[1].sdmaState = 0x26;

        error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_CORE_Normal_0)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 1;
        errorInfo->u.coreErrorInfo.info[0].coreId = 1;
        errorInfo->u.coreErrorInfo.info[0].aicError[1] = 0x6;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);

        errorInfo->u.coreErrorInfo.comm.type = AIVECTOR_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 2;
        errorInfo->u.coreErrorInfo.comm.exceptionSlotId = 3;
        errorInfo->u.coreErrorInfo.comm.dieId = 4;
        errorInfo->u.coreErrorInfo.info[0].coreId = 5;
        errorInfo->u.coreErrorInfo.info[0].aicError[0] = 0x6;
        errorInfo->u.coreErrorInfo.info[1].coreId = 25;
        errorInfo->u.coreErrorInfo.info[1].aicError[5] = 0x27;

        error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_CORE_Merge_Base_NoExt)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uintptr_t infoAddr = reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo);
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfoRingBuffer* errorInfo = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 2;
        errorInfo->u.coreErrorInfo.info[0].coreId = 5;
        errorInfo->u.coreErrorInfo.info[1].coreId = 25;
        g_expectCoreId0 = 5;
        g_expectCoreId1 = 25;
        g_expectAicCond = 0U;
        g_expectRsvExt0 = 0U;
        g_expectAicCondIndex = 1U;
        MOCKER_CPP(&DeviceErrorProc::ProcessStarsCoreErrorInfo).stubs().will(invoke(CheckStarsCoreErrorInfoStub));
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_CORE_Merge_Base_WithExt)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
        ctlInfo->tail = 2;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uintptr_t infoAddr = reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo);
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfoRingBuffer* errorInfo = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 2;
        errorInfo->u.coreErrorInfo.info[0].coreId = 5;
        errorInfo->u.coreErrorInfo.info[1].coreId = 25;

        uintptr_t extAddr = infoAddr + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH;
        RingBufferElementInfo* extInfo = (RingBufferElementInfo*)extAddr;
        StarsCoreErrorInfoExt* extData = reinterpret_cast<StarsCoreErrorInfoExt*>(extInfo + 1);
        extInfo->errorType = AICORE_EXT_ERROR;
        extData->comm.coreNum = 2;
        extData->info[1].coreId = 25;
        extData->info[1].validSize = sizeof(extData->info[1].aicCond) + sizeof(extData->info[1].rsv[0]);
        extData->info[1].aicCond = 0x1234U;
        extData->info[1].rsv[0] = 0x13579BDFU;

        g_expectCoreId0 = 5;
        g_expectCoreId1 = 25;
        g_expectAicCond = 0x1234U;
        g_expectRsvExt0 = 0x13579BDFU;
        g_expectAicCondIndex = 1U;
        MOCKER_CPP(&DeviceErrorProc::ProcessStarsCoreErrorInfo).stubs().will(invoke(CheckStarsCoreErrorInfoStub));
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 2);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_CORE_Merge_Base_WithMismatchedExt)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
        ctlInfo->tail = 2;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uintptr_t infoAddr = reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo);
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfoRingBuffer* errorInfo = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 2;
        errorInfo->u.coreErrorInfo.info[0].coreId = 5;
        errorInfo->u.coreErrorInfo.info[1].coreId = 25;

        uintptr_t extAddr = infoAddr + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH;
        RingBufferElementInfo* extInfo = (RingBufferElementInfo*)extAddr;
        StarsCoreErrorInfoExt* extData = reinterpret_cast<StarsCoreErrorInfoExt*>(extInfo + 1);
        extInfo->errorType = AIVECTOR_EXT_ERROR;
        extData->comm.coreNum = 1;
        extData->info[0].coreId = 25;
        extData->info[0].validSize = sizeof(extData->info[0].aicCond) + sizeof(extData->info[0].rsv[0]);
        extData->info[0].aicCond = 0x1234U;
        extData->info[0].rsv[0] = 0x13579BDFU;

        g_expectCoreId0 = 5;
        g_expectCoreId1 = 25;
        g_expectAicCond = 0U;
        g_expectRsvExt0 = 0U;
        g_expectAicCondIndex = 1U;
        MOCKER_CPP(&DeviceErrorProc::ProcessStarsCoreErrorInfo).stubs().will(invoke(CheckStarsCoreErrorInfoStub));
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 2);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_CORE_Merge_Base_WithDuplicateExtCoreIdKeepsFirstMatch)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
        ctlInfo->tail = 2;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uintptr_t infoAddr = reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo);
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfoRingBuffer* errorInfo = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.type = AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 2;
        errorInfo->u.coreErrorInfo.info[0].coreId = 0;
        errorInfo->u.coreErrorInfo.info[1].coreId = 25;

        uintptr_t extAddr = infoAddr + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH;
        RingBufferElementInfo* extInfo = (RingBufferElementInfo*)extAddr;
        StarsCoreErrorInfoExt* extData = reinterpret_cast<StarsCoreErrorInfoExt*>(extInfo + 1);
        extInfo->errorType = AICORE_EXT_ERROR;
        extData->comm.coreNum = 2;
        extData->info[0].coreId = 0;
        extData->info[0].validSize = sizeof(extData->info[0].aicCond) + sizeof(extData->info[0].rsv[0]);
        extData->info[0].aicCond = 0x1234U;
        extData->info[0].rsv[0] = 0x13579BDFU;
        extData->info[1].coreId = 0;

        g_expectCoreId0 = 0;
        g_expectCoreId1 = 25;
        g_expectAicCond = 0x1234U;
        g_expectRsvExt0 = 0x13579BDFU;
        g_expectAicCondIndex = 0U;
        MOCKER_CPP(&DeviceErrorProc::ProcessStarsCoreErrorInfo).stubs().will(invoke(CheckStarsCoreErrorInfoStub));
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 2);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_DVPP_ErrorInfo)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    rtError_t ret = errorProc->ProcessStarsDvppErrorInfo(nullptr, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = errorProc->ProcessStarsDvppErrorInfo(&errorInfo, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_SQE_ErrorInfo)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    rtError_t ret = errorProc->ProcessStarsSqeErrorInfo(nullptr, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = errorProc->ProcessStarsSqeErrorInfo(&errorInfo, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_HcclTimeout_ErrorInfo)
{
    rtSetDevice(1);
    TaskInfo task = {};
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    MOCKER(PushBackErrInfo).stubs().will(returnValue(0));

    rtError_t ret = errorProc->ProcessStarsHcclFftsPlusTimeoutErrorInfo(nullptr, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    errorInfo.u.hcclFftsplusTimeoutInfo.errConetxtNum = 2;
    errorInfo.u.hcclFftsplusTimeoutInfo.common.timeout = 1770;
    ret = errorProc->ProcessStarsHcclFftsPlusTimeoutErrorInfo(&errorInfo, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::reset();

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_HcclTimeout_ErrorInfo1)
{
    rtSetDevice(1);
    TaskInfo task = {};
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    MOCKER(PushBackErrInfo).stubs().will(returnValue(0));

    rtError_t ret = errorProc->ProcessStarsHcclFftsPlusTimeoutErrorInfo(nullptr, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    errorInfo.u.hcclFftsplusTimeoutInfo.errConetxtNum = 2;
    errorInfo.u.hcclFftsplusTimeoutInfo.common.timeout = 1800;
    ret = errorProc->ProcessStarsHcclFftsPlusTimeoutErrorInfo(&errorInfo, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::reset();

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, STARS_dsa_ErrorInfo)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 0;
    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* const dsaTask = device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICORE, errCode);
    EXPECT_NE(dsaTask, nullptr);
    errorInfo.u.dsaErrorInfo.coreNum = 1;
    rtError_t ret = errorProc->ProcessStarsDsaErrorInfo(nullptr, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo fftsPlusTask = {};
    fftsPlusTask.type = TS_TASK_TYPE_FFTS_PLUS;
    errorProc->SetRealFaultTaskPtr(&fftsPlusTask);
    MOCKER(PushBackErrInfo).stubs().will(returnValue(0));
    ret = errorProc->ProcessStarsDsaErrorInfo(&errorInfo, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    errorInfo.u.dsaErrorInfo.type = DSA_ERROR;
    if (dsaTask != nullptr) {
        errorInfo.u.dsaErrorInfo.sqe.sqeHeader.rt_stream_id = static_cast<uint16_t>(stm->Id_());
        errorInfo.u.dsaErrorInfo.sqe.sqeHeader.task_id = dsaTask->id;
    }
    ret = errorProc->ProcessStarsDsaErrorInfo(&errorInfo, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    if (dsaTask != nullptr) {
        EXPECT_TRUE(dsaTask->isRingbufferGet);
        (void)device->GetTaskFactory()->Recycle(dsaTask);
    }
    stm->device_ = nullptr;
    delete stm;

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}
TEST(DeviceErrorProcTest, STARS_AicoreTimeoutDfx)
{
    RawDevice device(1U);
    device.properties_ = {};
    device.properties_.maxSupportTaskNum = 1U;
    device.streamSqCqManage_ = new StreamSqCqManage(&device);
    device.taskFactory_ = new TaskFactory(&device);
    ASSERT_EQ(device.taskFactory_->Init(), RT_ERROR_NONE);

    Stream stream(&device, 1U);
    const ScopeGuard detachStream([&]() { stream.device_ = nullptr; });
    stream.streamId_ = 1;
    Kernel kernel("efgexample", 0ULL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    rtError_t error = RT_ERROR_NONE;
    TaskInfo* const task = device.taskFactory_->Alloc(&stream, TS_TASK_TYPE_KERNEL_AICORE, error);
    ASSERT_NE(task, nullptr);
    const ScopeGuard recycleTask([&]() { (void)device.taskFactory_->Recycle(task); });
    AicTaskInit(task, &kernel, kernel.GetKernelAttrType(), 1U, nullptr);
    task->u.aicTaskInfo.kernel = &kernel;
    device.taskFactory_->SetSerialId(&stream, task);

    EXPECT_EQ(DeviceErrorProc::ProcessStarsCoreTimeoutDfxInfo(nullptr, 0U, &device, nullptr), RT_ERROR_NONE);
    StarsDeviceErrorInfo errorInfo = {};
    auto& timeoutInfo = errorInfo.u.coreTimeoutDfxInfo;
    timeoutInfo.comm.streamId = static_cast<uint16_t>(stream.Id_());
    timeoutInfo.comm.taskId = task->id;
    timeoutInfo.comm.slotNum = 1U;
    timeoutInfo.comm.coreNum = 1U;
    timeoutInfo.slotInfo[0].streamId = timeoutInfo.comm.streamId;
    timeoutInfo.slotInfo[0].taskId = task->id;
    timeoutInfo.coreInfo[0].subError = 1U;

    EXPECT_EQ(DeviceErrorProc::ProcessStarsCoreTimeoutDfxInfo(&errorInfo, 0U, &device, nullptr), RT_ERROR_NONE);
    EXPECT_TRUE(task->isRingbufferGet);
}

TEST_F(DeviceTest, STARS_AicoreTimeoutDfx1)
{
    // mix
    RawDevice* device = new RawDevice(1);
    device->Init();

    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    TaskInfo taskInfo = {};
    taskInfo.stream = stm;

    const void* stubFunc = (void*)0x03;
    const char* stubName = "abcd";
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    program->kernelNames_ = {'a', 'b', 'c', '\0'};
    Kernel* kernel = new (std::nothrow) Kernel("", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 0);
    kernel->SetStub_(stubFunc);
    taskInfo.u.aicTaskInfo.kernel = kernel;
    taskInfo.u.aicTaskInfo.kernel->mixType_ = 1;
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    rtError_t ret = errorProc->ProcessStarsCoreTimeoutDfxInfo(nullptr, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    StarsErrorCommonInfo common = {};
    common.slotNum = 1U;
    common.coreNum = 1U;
    errorInfo.u.coreTimeoutDfxInfo.comm = common;
    StarsOneTimeoutSlotDfxInfo slotInfo0 = {};
    slotInfo0.streamId = 1;
    slotInfo0.fftsType = RT_FFTS_PLUS_TYPE;
    errorInfo.u.coreTimeoutDfxInfo.slotInfo[0] = slotInfo0;

    StarsOneTimeoutCoreDfxInfo coreInfo0 = {};
    coreInfo0.subError = 1U;
    errorInfo.u.coreTimeoutDfxInfo.coreInfo[0] = coreInfo0;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(&taskInfo));
    ret = errorProc->ProcessStarsCoreTimeoutDfxInfo(&errorInfo, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stm->device_ = nullptr;
    delete stm;
    delete errorProc;
    DELETE_O(kernel);
    delete device;
}

TEST_F(DeviceTest, STARS_AicoreTimeoutDfx2)
{
    // ffts+
    RawDevice* device = new RawDevice(1);
    device->Init();
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    rtError_t ret = errorProc->ProcessStarsCoreTimeoutDfxInfo(nullptr, 0, device, errorProc);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    StarsErrorCommonInfo common = {};
    common.slotNum = 1U;
    common.coreNum = 1U;
    errorInfo.u.coreTimeoutDfxInfo.comm = common;
    StarsOneTimeoutSlotDfxInfo slotInfo0 = {};
    slotInfo0.streamId = 1;
    slotInfo0.fftsType = RT_FFTS_PLUS_TYPE;
    errorInfo.u.coreTimeoutDfxInfo.slotInfo[0] = slotInfo0;

    StarsOneTimeoutCoreDfxInfo coreInfo0 = {};
    coreInfo0.subError = 1U;
    errorInfo.u.coreTimeoutDfxInfo.coreInfo[0] = coreInfo0;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().with(mockcpp::any(), mockcpp::any()).will(returnValue(&taskInfo));
    ret = errorProc->ProcessStarsCoreTimeoutDfxInfo(&errorInfo, 0, device, errorProc);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    stm->device_ = nullptr;
    delete stm;
    delete errorProc;
    delete device;
}

TEST_F(DeviceTest, STARS_AicoreTimeoutDfx3)
{
    // ffts+
    RawDevice* device = new RawDevice(1);
    device->Init();
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;

    TaskInfo taskInfo = {};
    taskInfo.stream = stm;
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    StarsErrorCommonInfo common = {};
    common.slotNum = 1U;
    common.coreNum = 1U;
    errorInfo.u.coreTimeoutDfxInfo.comm = common;
    StarsOneTimeoutSlotDfxInfo slotInfo0 = {};
    slotInfo0.streamId = 1;
    slotInfo0.fftsType = RT_FFTS_PLUS_TYPE;
    errorInfo.u.coreTimeoutDfxInfo.slotInfo[0] = slotInfo0;

    StarsOneTimeoutCoreDfxInfo coreInfo0 = {};
    coreInfo0.subError = 1U;
    errorInfo.u.coreTimeoutDfxInfo.coreInfo[0] = coreInfo0;
    rtError_t ret = errorProc->ProcessStarsCoreTimeoutDfxInfo(&errorInfo, 0, device, errorProc);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    stm->device_ = nullptr;
    delete stm;
    delete errorProc;
    delete device;
}

TEST_F(DeviceTest, GetNoCoreTimeoutAccTypeName_ReturnsExpectedName)
{
    struct AccTypeNameCase {
        uint16_t accType;
        const char_t* expectedName;
    };
    const AccTypeNameCase cases[] = {
        {ACC_TYPE_AIC, "AIC"},   {ACC_TYPE_AIV, "AIV"}, {ACC_TYPE_AICPU, "AICPU"},
        {ACC_TYPE_SDMA, "SDMA"}, {ACC_TYPE_CCU, "CCU"}, {static_cast<uint16_t>(ACC_TYPE_CCU + 1U), "UNKNOWN"},
    };

    for (const auto& testCase : cases) {
        EXPECT_STREQ(GetNoCoreTimeoutAccTypeName(testCase.accType), testCase.expectedName);
    }
}

TEST_F(DeviceTest, STARS_NoCoreTimeoutDfx_NullInputReturnsSuccess)
{
    StarsDeviceErrorInfo errorInfo = {};

    EXPECT_EQ(DeviceErrorProc::ProcessStarsNoCoreTimeoutDfxInfo(nullptr, 0U, nullptr, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(DeviceErrorProc::ProcessStarsNoCoreTimeoutDfxInfo(&errorInfo, 0U, nullptr, nullptr), RT_ERROR_NONE);
}

TEST_F(DeviceTest, STARS_NoCoreTimeoutDfx_MatchedTaskIsMarkedFromRingbuffer)
{
    RawDevice device(1U);
    device.properties_.maxSupportTaskNum = 1U;
    device.streamSqCqManage_ = new StreamSqCqManage(&device);
    device.taskFactory_ = new TaskFactory(&device);
    ASSERT_EQ(device.taskFactory_->Init(), RT_ERROR_NONE);

    Stream stream(&device, 0U);
    const ScopeGuard detachStream([&]() { stream.device_ = nullptr; });
    stream.streamId_ = 7;
    rtError_t error = RT_ERROR_NONE;
    TaskInfo* const taskInfo = device.taskFactory_->Alloc(&stream, TS_TASK_TYPE_PROFILER_TRACE, error);
    ASSERT_NE(taskInfo, nullptr);
    const ScopeGuard recycleTask([&]() { device.taskFactory_->Recycle(taskInfo); });
    device.taskFactory_->SetSerialId(&stream, taskInfo);

    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.starsNoCoreTimeoutDfxInfo.comm.streamId = static_cast<uint16_t>(stream.Id_());
    errorInfo.u.starsNoCoreTimeoutDfxInfo.comm.taskId = taskInfo->id;
    errorInfo.u.starsNoCoreTimeoutDfxInfo.acsqId = 3U;
    errorInfo.u.starsNoCoreTimeoutDfxInfo.accType = ACC_TYPE_AICPU;

    const rtError_t ret = DeviceErrorProc::ProcessStarsNoCoreTimeoutDfxInfo(&errorInfo, 19U, &device, nullptr);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_TRUE(taskInfo->isRingbufferGet);
}

TEST_F(DeviceTest, STARS_NoCoreTimeoutDfx_MissingTaskReturnsSuccess)
{
    RawDevice device(1U);
    device.properties_.maxSupportTaskNum = 1U;
    device.streamSqCqManage_ = new StreamSqCqManage(&device);
    device.taskFactory_ = new TaskFactory(&device);
    ASSERT_EQ(device.taskFactory_->Init(), RT_ERROR_NONE);

    constexpr uint16_t streamId = 9U;
    constexpr uint16_t taskId = 13U;
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.starsNoCoreTimeoutDfxInfo.comm.streamId = streamId;
    errorInfo.u.starsNoCoreTimeoutDfxInfo.comm.taskId = taskId;
    errorInfo.u.starsNoCoreTimeoutDfxInfo.acsqId = 5U;
    errorInfo.u.starsNoCoreTimeoutDfxInfo.accType = ACC_TYPE_SDMA;

    const rtError_t ret = DeviceErrorProc::ProcessStarsNoCoreTimeoutDfxInfo(&errorInfo, 23U, &device, nullptr);

    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DeviceTest, STARS_AicoreTimeoutDfxSlotInfo1)
{
    // no ffts+
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);

    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    errorProc->ProcessStarsTimeoutDfxSlotInfo(nullptr, device, 0);
    StarsErrorCommonInfo common = {};
    common.slotNum = 1U;
    common.coreNum = 1U;
    errorInfo.u.coreTimeoutDfxInfo.comm = common;
    StarsOneTimeoutSlotDfxInfo slotInfo0 = {};
    slotInfo0.streamId = 1;
    errorInfo.u.coreTimeoutDfxInfo.slotInfo[0] = slotInfo0;

    StarsOneTimeoutCoreDfxInfo coreInfo0 = {};
    coreInfo0.subError = 1U;
    errorInfo.u.coreTimeoutDfxInfo.coreInfo[0] = coreInfo0;
    errorProc->ProcessStarsTimeoutDfxSlotInfo(&errorInfo, device, 0);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    auto error = rtDeviceReset(1);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DeviceTest, STARS_AicoreTimeoutDfxSlotInfo4FftsPlus)
{
    // ffts+ aicore contexit
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* const taskInfo = device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_FFTS_PLUS, errCode);
    ASSERT_NE(taskInfo, nullptr);
    FftsPlusTaskInfo* fftsPlusTaskInfo = &(taskInfo->u.fftsPlusTask);
    void* descAlignBuf = malloc(256);
    ASSERT_NE(descAlignBuf, nullptr);
    fftsPlusTaskInfo->descAlignBuf = descAlignBuf;
    fftsPlusTaskInfo->descBufLen = 256;
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    errorProc->ProcessStarsTimeoutDfxSlotInfo4FftsPlus(nullptr, device, 0);
    StarsErrorCommonInfo common = {};
    common.slotNum = 1U;
    common.coreNum = 1U;
    errorInfo.u.coreTimeoutDfxInfo.comm = common;
    StarsOneTimeoutSlotDfxInfo slotInfo0 = {};
    slotInfo0.fftsType = 4U;
    slotInfo0.streamId = static_cast<uint16_t>(stm->Id_());
    slotInfo0.taskId = taskInfo->id;
    errorInfo.u.coreTimeoutDfxInfo.slotInfo[0] = slotInfo0;

    StarsOneTimeoutCoreDfxInfo coreInfo0 = {};
    errorInfo.u.coreTimeoutDfxInfo.coreInfo[0] = coreInfo0;

    errorProc->ProcessStarsTimeoutDfxSlotInfo4FftsPlus(&errorInfo, device, 0);

    rtFftsPlusAicAivCtx_t temp = {};
    temp.contextType = RT_CTX_TYPE_AICORE;
    void* addr = reinterpret_cast<void*>(&temp);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync)
        .stubs()
        .with(outBoundP(addr, sizeof(temp)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    errorProc->ProcessStarsTimeoutDfxSlotInfo4FftsPlus(&errorInfo, device, 0);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    (void)device->GetTaskFactory()->Recycle(taskInfo);
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    auto error = rtDeviceReset(1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm->device_ = nullptr;
    delete stm;
    free(descAlignBuf);
}

TEST_F(DeviceTest, STARS_AicoreTimeoutDfxSlotInfo4FftsPlus1)
{
    // ffts+ mix contexit
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* const taskInfo = device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_FFTS_PLUS, errCode);
    ASSERT_NE(taskInfo, nullptr);
    FftsPlusTaskInfo* fftsPlusTaskInfo = &(taskInfo->u.fftsPlusTask);
    void* descAlignBuf = malloc(256);
    ASSERT_NE(descAlignBuf, nullptr);
    fftsPlusTaskInfo->descAlignBuf = descAlignBuf;
    fftsPlusTaskInfo->descBufLen = 256;
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    errorProc->ProcessStarsTimeoutDfxSlotInfo4FftsPlus(nullptr, device, 0);
    StarsErrorCommonInfo common = {};
    common.slotNum = 1U;
    common.coreNum = 1U;
    errorInfo.u.coreTimeoutDfxInfo.comm = common;
    StarsOneTimeoutSlotDfxInfo slotInfo0 = {};
    slotInfo0.fftsType = 4U;
    slotInfo0.streamId = static_cast<uint16_t>(stm->Id_());
    slotInfo0.taskId = taskInfo->id;
    errorInfo.u.coreTimeoutDfxInfo.slotInfo[0] = slotInfo0;

    StarsOneTimeoutCoreDfxInfo coreInfo0 = {};
    errorInfo.u.coreTimeoutDfxInfo.coreInfo[0] = coreInfo0;

    rtFftsPlusAicAivCtx_t temp = {};
    temp.contextType = RT_CTX_TYPE_MIX_AIC;
    void* addr = reinterpret_cast<void*>(&temp);

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync)
        .stubs()
        .with(outBoundP(addr, sizeof(temp)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    errorProc->ProcessStarsTimeoutDfxSlotInfo4FftsPlus(&errorInfo, device, 0);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    (void)device->GetTaskFactory()->Recycle(taskInfo);
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    auto error = rtDeviceReset(1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm->device_ = nullptr;
    delete stm;
    free(descAlignBuf);
}

TEST_F(DeviceTest, STARS_AicoreTimeoutDfxSlotInfo4FftsPlus_InvalidDesc)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* const taskInfo = device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_FFTS_PLUS, errCode);
    ASSERT_NE(taskInfo, nullptr);
    FftsPlusTaskInfo* fftsPlusTaskInfo = &(taskInfo->u.fftsPlusTask);
    fftsPlusTaskInfo->descAlignBuf = nullptr;
    fftsPlusTaskInfo->descBufLen = 256;
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};
    StarsErrorCommonInfo common = {};
    common.slotNum = 1U;
    common.coreNum = 1U;
    errorInfo.u.coreTimeoutDfxInfo.comm = common;
    StarsOneTimeoutSlotDfxInfo slotInfo0 = {};
    slotInfo0.fftsType = 4U;
    slotInfo0.streamId = static_cast<uint16_t>(stm->Id_());
    slotInfo0.taskId = taskInfo->id;
    errorInfo.u.coreTimeoutDfxInfo.slotInfo[0] = slotInfo0;

    // descAlignBuf 为空时打印失败并提前返回，不应再访问设备内存
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).expects(never());
    errorProc->ProcessStarsTimeoutDfxSlotInfo4FftsPlus(&errorInfo, device, 0);
    GlobalMockObject::verify();
    GlobalMockObject::reset();
    (void)device->GetTaskFactory()->Recycle(taskInfo);
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    auto error = rtDeviceReset(1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stm->device_ = nullptr;
    delete stm;
}

TEST_F(DeviceTest, STARS_CORE_ErrorInfo_WithDhaInfo)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);

    DeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.type = static_cast<uint16_t>(AICORE_ERROR);
    errorInfo.u.coreErrorInfo.coreNum = 1;
    errorInfo.u.coreErrorInfo.deviceId = 1;
    errorInfo.u.coreErrorInfo.info[0].coreId = 1;
    errorInfo.u.coreErrorInfo.info[0].aicError = 0x6;
    errorInfo.u.coreErrorInfo.dhaNum = 1;
    errorInfo.u.coreErrorInfo.dhaInfo[0].regId = 0x123U;
    errorInfo.u.coreErrorInfo.dhaInfo[0].status1 = 0x456U;
    EXPECT_EQ(DeviceErrorProc::ProcessCoreErrorInfo(&errorInfo, 0, device), RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTest, message_queue_add_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    device->messageQueue_ = new (std::nothrow) uint64_t[STREAM_MESSAGE_QUEUE_SIZE]();
    EXPECT_NE(device->messageQueue_, nullptr);

    Stream* stream1 = new Stream(device, 0);
    Stream* stream2 = new Stream(device, 0);

    device->AddStreamToMessageQueue(stream1);
    device->AddStreamToMessageQueue(stream2);
    device->DelStreamFromMessageQueue(stream1);
    device->DelStreamFromMessageQueue(stream2);

    Stream* recycleStream = device->GetNextRecycleStream();
    EXPECT_EQ(recycleStream, nullptr);

    delete stream1;
    delete stream2;
    delete device;
}

TEST_F(DeviceTest, message_queue_add_full_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    device->messageQueueSize_ = 2U;
    device->messageQueue_ = new (std::nothrow) uint64_t[STREAM_MESSAGE_QUEUE_SIZE]();
    EXPECT_NE(device->messageQueue_, nullptr);

    Stream* stream1 = new Stream(device, 0);
    Stream* stream2 = new Stream(device, 0);
    Stream* stream3 = new Stream(device, 0);

    for (int i = 0; i < 3073; i++) {
        device->AddStreamToMessageQueue(stream1);
        device->AddStreamToMessageQueue(stream2);
    }

    bool ret = device->AddStreamToMessageQueue(stream3);
    EXPECT_EQ(ret, false);

    device->DelStreamFromMessageQueue(stream1);
    device->DelStreamFromMessageQueue(stream2);

    Stream* recycleStream = device->GetNextRecycleStream();
    EXPECT_EQ(recycleStream, nullptr);

    delete stream1;
    delete stream2;
    delete stream3;
    delete device;
}

TEST_F(DeviceTest, message_queue_get_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    device->messageQueue_ = new (std::nothrow) uint64_t[STREAM_MESSAGE_QUEUE_SIZE]();
    EXPECT_NE(device->messageQueue_, nullptr);

    Stream* stream = new Stream(device, 0);

    device->AddStreamToMessageQueue(stream);
    Stream* recycleStream = device->GetNextRecycleStream();
    EXPECT_EQ(recycleStream, stream);
    recycleStream = device->GetNextRecycleStream();
    EXPECT_EQ(recycleStream, nullptr);

    delete stream;
    delete device;
}

TEST_F(DeviceTest, message_queue_add_repeat_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    device->messageQueue_ = new (std::nothrow) uint64_t[STREAM_MESSAGE_QUEUE_SIZE]();
    EXPECT_NE(device->messageQueue_, nullptr);
    Stream* stream = new Stream(device, 0);

    device->AddStreamToMessageQueue(stream);
    device->AddStreamToMessageQueue(stream);
    Stream* recycleStream = device->GetNextRecycleStream();
    EXPECT_EQ(recycleStream, stream);

    device->DelStreamFromMessageQueue(stream);

    recycleStream = device->GetNextRecycleStream();
    EXPECT_EQ(recycleStream, nullptr);

    delete stream;
    delete device;
}

TEST_F(DeviceTest, message_queue_null_test)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    MOCKER(mmSemPost).stubs().will(returnValue(0));
    device->AddStreamToMessageQueue(stream);
    Stream* recycleStream = device->GetNextRecycleStream();
    EXPECT_EQ(recycleStream, nullptr);

    device->DelStreamFromMessageQueue(stream);

    delete stream;
    delete device;
}

TEST_F(DeviceTest, CtrlResEntrySetupFailTest)
{
    MOCKER_CPP(&CtrlResEntry::Init).stubs().will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    RawDevice* device = new RawDevice(1);
    device->CtrlResEntrySetup();
    EXPECT_EQ(device->ctrlRes_, nullptr);
    DELETE_O(device);
}

TEST_F(DeviceTest, CtrlResEntryInitFailTest)
{
    uint8_t stub;
    RawDevice* device = new RawDevice(1);
    device->Init();
    device->ctrlRes_ = new (std::nothrow) CtrlResEntry();
    device->ctrlRes_->taskBaseAddr_ = new uint8_t[1];
    const rtError_t error = device->ctrlRes_->Init(device);
    EXPECT_EQ(error, RT_ERROR_NONE);
    DELETE_O(device->ctrlRes_);
    DELETE_O(device);
}

TEST_F(DeviceTest, CtrlStreamSetupTest)
{
    RawDevice* device = new RawDevice(1);
    device->Init();
    device->ctrlRes_ = new (std::nothrow) CtrlResEntry();
    device->ctrlRes_->Init(device);
    device->CtrlStreamSetup();
    EXPECT_NE(device->ctrlStream_, nullptr);
    DELETE_O(device->ctrlRes_);
    DELETE_O(device);
}
TEST_F(DeviceTest, CtrlStreamFailSetupTest)
{
    RawDevice* device = new RawDevice(1);
    device->CtrlStreamSetup();
    EXPECT_EQ(device->ctrlStream_, nullptr);
    DELETE_O(device);
}

TEST(DeviceLocalTest, CtrlMsgTypeErrorLogs)
{
    // The task allocation mock publishes a stack task by function address.
    const std::string originalStyle = GTEST_FLAG_GET(death_test_style);
    const ScopeGuard restoreStyle([&]() { GTEST_FLAG_SET(death_test_style, originalStyle); });
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const auto exercise = []() {
        RawDevice device(0U);
        device.properties_ = {};
        device.chipType_ = CHIP_CLOUD;
        device.properties_.isStarsV2 = false;
        device.taskFactory_ = new TaskFactory(&device);
        Stream stream(&device, 0U);
        CtrlSQ ctrlSq(&device);
        ctrlSq.stream_ = &stream;
        const ScopeGuard detach([&]() {
            ctrlSq.stream_ = nullptr;
            stream.device_ = nullptr;
            GlobalMockObject::reset();
        });
        ctrlSq.RegCtrlMsgInitFunc();

        TaskInfo taskInfo = {};
        taskInfo.stream = &stream;
        MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&taskInfo));
        MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(0));
        MOCKER(DebugRegisterTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
        MOCKER_CPP_VIRTUAL(&device, &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

        RtCtrlMsgParam param = {};
        param.taskType = TS_TASK_TYPE_COMMON_CMD;
        const uint32_t maxType = static_cast<uint32_t>(RtCtrlMsgType::RT_CTRL_MSG_MAX);
        for (uint32_t type = 0U; type <= maxType + 1U; ++type) {
            EXPECT_EQ(ctrlSq.CreateCtrlMsg(static_cast<RtCtrlMsgType>(type), param), RT_ERROR_INVALID_VALUE);
        }
        GlobalMockObject::verify();
    };
    EXPECT_EXIT(
        {
            exercise();
            std::_Exit(HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
        },
        ExitedWithCode(EXIT_SUCCESS), "");
}

TEST_F(DeviceTest, STARS_CORE_FFTSPLUS_0)
{
    rtSetDevice(0);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    TaskInfo fftsPlusTask = {};
    InitByStream(&fftsPlusTask, rt_ut::UnwrapOrNull<Stream>(stream));
    fftsPlusTask.id = 0;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    errorProc->SetRealFaultTaskPtr(&fftsPlusTask);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = FFTS_PLUS_AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.type = FFTS_PLUS_AICORE_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 1;
        errorInfo->u.coreErrorInfo.comm.streamId = (rt_ut::UnwrapOrNull<Stream>(stream))->Id_();
        errorInfo->u.coreErrorInfo.comm.taskId = fftsPlusTask.id;
        errorInfo->u.coreErrorInfo.info[0].coreId = 1;
        errorInfo->u.coreErrorInfo.info[0].fsmCxtId = 0x6;
        errorInfo->u.coreErrorInfo.info[0].fsmThreadId = 0x6;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        info->errorType = FFTS_PLUS_AIVECTOR_ERROR;
        errorInfo->u.coreErrorInfo.comm.type = FFTS_PLUS_AIVECTOR_ERROR;
        errorInfo->u.coreErrorInfo.comm.coreNum = 1;
        errorInfo->u.coreErrorInfo.comm.streamId = (rt_ut::UnwrapOrNull<Stream>(stream))->Id_();
        errorInfo->u.coreErrorInfo.comm.taskId = fftsPlusTask.id;
        errorInfo->u.coreErrorInfo.info[0].coreId = 1;
        errorInfo->u.coreErrorInfo.info[0].fsmCxtId = 0x6;
        errorInfo->u.coreErrorInfo.info[0].fsmThreadId = 0x6;
        error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
        ctlInfo = nullptr;
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    rtStreamDestroy(stream);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(0);
}

TEST_F(DeviceTest, STARS_CORE_FFTSPLUS_1)
{
    rtSetDevice(0);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    TaskInfo fftsPlusTask = {};
    InitByStream(&fftsPlusTask, rt_ut::UnwrapOrNull<Stream>(stream));
    fftsPlusTask.id = 0;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    errorProc->SetRealFaultTaskPtr(&fftsPlusTask);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = FFTS_PLUS_SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.comm.type = FFTS_PLUS_SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.comm.coreNum = 1;
        errorInfo->u.sdmaErrorInfo.comm.streamId = (rt_ut::UnwrapOrNull<Stream>(stream))->Id_();
        errorInfo->u.sdmaErrorInfo.comm.taskId = fftsPlusTask.id;
        errorInfo->u.sdmaErrorInfo.sdma.fftsPlusInfo[0].sdmaChannelId = 1;
        errorInfo->u.sdmaErrorInfo.sdma.fftsPlusInfo[0].sdmaCxtid = 0x6;
        errorInfo->u.sdmaErrorInfo.sdma.fftsPlusInfo[0].sdmaThreadid = 0x6;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        info->errorType = FFTS_PLUS_AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.type = FFTS_PLUS_AICPU_ERROR;
        errorInfo->u.aicpuErrorInfo.comm.coreNum = 1;
        errorInfo->u.aicpuErrorInfo.comm.streamId = (rt_ut::UnwrapOrNull<Stream>(stream))->Id_();
        errorInfo->u.aicpuErrorInfo.comm.taskId = fftsPlusTask.id;
        errorInfo->u.aicpuErrorInfo.aicpu.info[0].aicpuCxtid = 0x6;
        errorInfo->u.aicpuErrorInfo.aicpu.info[0].aicpuThreadid = 0x6;
        error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
        ctlInfo = nullptr;
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    rtStreamDestroy(stream);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(0);
}

TEST_F(DeviceTest, STARS_CORE_FFTSPLUS_2)
{
    rtSetDevice(0);
    rtStream_t stream = nullptr;
    rtError_t error = rtStreamCreate(&stream, 0);
    TaskInfo fftsPlusTask = {};
    InitByStream(&fftsPlusTask, rt_ut::UnwrapOrNull<Stream>(stream));
    fftsPlusTask.id = 0;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    errorProc->SetRealFaultTaskPtr(&fftsPlusTask);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = FFTS_PLUS_DSA_ERROR;
        errorInfo->u.dsaErrorInfo.type = FFTS_PLUS_DSA_ERROR;
        errorInfo->u.dsaErrorInfo.coreNum = 1;
        errorInfo->u.dsaErrorInfo.info[0].ctxId = 0x6;
        errorInfo->u.dsaErrorInfo.info[0].threadId = 0x6;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
        ctlInfo = nullptr;
    }

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    rtStreamDestroy(stream);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(0);
}

TEST_F(DeviceTest, AddAddrBinHandleTableTest)
{
    RawDevice dev(0);
    dev.Init();
    dev.AddAddrBinHandleMapTable(0, (void*)0x10);
    auto ret = dev.LookupBinHandleByAddr(0);
    EXPECT_EQ(ret, nullptr);
    dev.AddAddrBinHandleMapTable(1, (void*)0x20);
    ret = dev.LookupBinHandleByAddr(1);
    EXPECT_EQ(ret, (void*)0x20);
}

uint32_t g_printType = 0;
rtError_t MemCopySyncStub0(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    RtsTimeoutStreamSnapshot* Snapshot = reinterpret_cast<RtsTimeoutStreamSnapshot*>(dst);
    if (g_printType == 0) {
        Snapshot->stream_num = 0;
    } else if (g_printType == 1) {
        Snapshot->stream_num = 1;
    } else if (g_printType == 2) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 0;
    } else if (g_printType == 3) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 1;
    } else if (g_printType == 4) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 2;
    } else if (g_printType == 5) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 3;
    } else if (g_printType == 6) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 4;
    } else if (g_printType == 7) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 5;
    } else if (g_printType == 8) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 6;
    } else if (g_printType == 9) {
        Snapshot->stream_num = 1;
        Snapshot->detailInfo[0].stream_id = 1;
        Snapshot->detailInfo[0].task_id = 7;
    }

    return DRV_ERROR_NONE;
}

TEST_F(DeviceTest, AllocSimtStackPhyBase)
{
    rtError_t error;
    int32_t devId = 1;
    RawDevice* device = new RawDevice(1);
    device->Init();

    MOCKER_CPP_VIRTUAL(device->engine_, &Engine::Start).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    device->Start();

    error = device->AllocSimtStackPhyBase(CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = device->AllocSimtStackPhyBase(CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->Stop();

    delete device;
}

rtError_t StubStart(RawDevice* device) { device->deviceErrorProc_ = new (std::nothrow) DeviceErrorProc(device); }

uint32_t g_case_num = 0;
uint32_t g_streamId = 0;
rtError_t MemCopySyncForRingBuffer(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    if (g_case_num == 0) {
        return RT_ERROR_DRV_INPUT;
    }
    if (g_case_num == 100) {
        DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
        tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
        tmpCtrlInfo->tail = 0;
        tmpCtrlInfo->head = 0;
        return RT_ERROR_NONE;
    }
    if (size == sizeof(DevRingBufferCtlInfo)) {
        DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
        tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
        tmpCtrlInfo->tail = 1;
        tmpCtrlInfo->head = 0;
        return RT_ERROR_NONE;
    }
    if (size == (sizeof(RingBufferElementInfo) + sizeof(StarsDeviceErrorInfo))) {
        RingBufferElementInfo* info = reinterpret_cast<RingBufferElementInfo*>(dst);
        info->errorType = g_case_num;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        switch (g_case_num) {
            case FFTS_PLUS_AIVECTOR_ERROR:
                errorInfo->u.coreErrorInfo.comm.streamId = g_streamId;
                break;
            case FFTS_PLUS_SDMA_ERROR:
                errorInfo->u.sdmaErrorInfo.comm.streamId = g_streamId;
                break;
            case FFTS_PLUS_AICPU_ERROR:
                errorInfo->u.aicpuErrorInfo.comm.streamId = g_streamId;
                break;
            case DVPP_ERROR:
                errorInfo->u.dvppErrorInfo.streamId = g_streamId;
                break;
            case FFTS_PLUS_DSA_ERROR:
                errorInfo->u.dsaErrorInfo.sqe.sqeHeader.rt_stream_id = g_streamId;
                break;
            case SQE_ERROR:
                errorInfo->u.sqeErrorInfo.streamId = g_streamId;
                break;
            case WAIT_TIMEOUT_ERROR:
                errorInfo->u.timeoutErrorInfo.streamId = g_streamId;
                break;
            case HCCL_FFTSPLUS_TIMEOUT_ERROR:
                errorInfo->u.hcclFftsplusTimeoutInfo.common.streamId = g_streamId;
                break;
            case FUSION_KERNEL_ERROR:
                errorInfo->u.fusionKernelErrorInfo.comm.streamId = g_streamId;
                break;
            case CCU_ERROR:
                errorInfo->u.ccuErrorInfo.comm.streamId = g_streamId;
                break;
            default:
                break;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t MemCopySyncStub(Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    memcpy_s(dst, destMax, src, size);
    return DRV_ERROR_NONE;
}
#if 0
TEST_F(DeviceTest, device_check_tsch_capability)
{
    RawDevice *dev = new RawDevice(1);
    dev->Init();
    uint8_t *capa = new uint8_t[1];
    capa[0] = 0x3;  // 0000 0011
    dev->tschCapability_ = capa;  // dev析构释放
    dev->tschCapaLen_ = 1;
    dev->tschCapaDepth_ = 100;
    bool support = dev->CheckFeatureSupport(0);
    EXPECT_EQ(support, true);
    support = dev->CheckFeatureSupport(1);
    EXPECT_EQ(support, true);
    support = dev->CheckFeatureSupport(2);
    EXPECT_EQ(support, false);
    support = dev->CheckFeatureSupport(3);
    EXPECT_EQ(support, false);
    support = dev->CheckFeatureSupport(10);
    EXPECT_EQ(support, false); // pos == tschCapaLen_
    support = dev->CheckFeatureSupport(15);
    EXPECT_EQ(support, false); // pos > tschCapaLen_
    support = dev->CheckFeatureSupport(dev->tschCapaDepth_ * ONE_BYTE_BITS + 0);
    EXPECT_EQ(support, true);
    support = dev->CheckFeatureSupport(dev->tschCapaDepth_ * ONE_BYTE_BITS + 1);
    EXPECT_EQ(support, true);
    support = dev->CheckFeatureSupport(dev->tschCapaDepth_ * ONE_BYTE_BITS + 2);
    EXPECT_EQ(support, false);
    support = dev->CheckFeatureSupport(dev->tschCapaDepth_ * ONE_BYTE_BITS + 3);
    EXPECT_EQ(support, false);

    uint32_t ringbufferLen = 2 * 1024 * 1024; // 2M
    DeviceErrorProc *errorProc = new DeviceErrorProc(dev, ringbufferLen);
    std::unique_ptr<char[]> devMem(new (std::nothrow)  char[ringbufferLen]);
    uint32_t tschOffset = errorProc->ringBufferSize_ - RTS_TIMEOUT_STREAM_SNAPSHOT_LEN - TSCH_CAPABILITY_LEN;
    TschCapability *devTschCapa = reinterpret_cast<TschCapability *>
        (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(devMem.get())) + tschOffset);
    devTschCapa->header.magic = RINGBUFFER_CAPABILITY_MAGIC;
    devTschCapa->header.depth = sizeof(devTschCapa->capability);
    devTschCapa->header.head = 0;
    devTschCapa->header.tail = 2;
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub));
    errorProc->GetTschCapability(devMem.get());
    EXPECT_EQ(dev->tschCapaLen_, devTschCapa->header.tail);

    devTschCapa->header.head = 3;
    devTschCapa->header.tail = 2;
    errorProc->GetTschCapability(devMem.get());
    EXPECT_EQ(dev->tschCapaLen_, sizeof(devTschCapa->capability));

    GlobalMockObject::verify();
    delete errorProc;
    delete dev;
}
#endif
TEST_F(DeviceTest, DevInvalidParamTest)
{
    RawDevice dev(0);
    dev.ModuleAlloc(nullptr);
    dev.ModuleRelease(nullptr);
    // dev 析构会释放deviceErrorProc_
    dev.deviceErrorProc_ = new (std::nothrow) DeviceErrorProc(nullptr);
    dev.IsPrintStreamTimeoutSnapshot();
    dev.PrintStreamTimeoutSnapshotInfo();
    dev.GetSnapshotAddr();
    dev.GetSnapshotLen();
    EXPECT_EQ(dev.ModuleRetain(nullptr), false);
}

TEST_F(DeviceTest, SetCurGroupInfoTest)
{
    {
        RawDevice dev(0);
        dev.Init();
        MOCKER_CPP_VIRTUAL(dev, &RawDevice::GetDevRunningState).stubs().will(returnValue(0U));

        dev.deviceErrorProc_ = new (std::nothrow) DeviceErrorProc(nullptr);
        MOCKER_CPP(&DeviceErrorProc::SendTaskToStopUseRingBuffer).stubs().will(returnValue(RT_ERROR_DEVICE_NULL));
        rtError_t error = dev.SetCurGroupInfo();
        EXPECT_EQ(error, RT_ERROR_DEVICE_NULL);
    }
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(DeviceTest, SendTaskToStopUseRingBufferSkipWhenAlreadySent)
{
    DeviceErrorProc errorProc(nullptr);
    errorProc.deviceRingBufferAddr_ = reinterpret_cast<void*>(0x1U);
    errorProc.stopTaskSent_ = true;

    EXPECT_EQ(errorProc.SendTaskToStopUseRingBuffer(), RT_ERROR_NONE);
    errorProc.deviceRingBufferAddr_ = nullptr;
}

TEST_F(DeviceTest, RawDeviceStopOnExitSkipsDeepDeviceRelease)
{
    RawDevice dev(0U);
    DevProperties props = {};
    props.rtsqDepth = 16U;
    dev.RefreshDevProperties(props);
    ExitMockEngine* const engine = new ExitMockEngine(&dev);
    dev.engine_ = engine;
    dev.deviceErrorProc_ = new (std::nothrow) DeviceErrorProc(&dev);
    ASSERT_NE(dev.deviceErrorProc_, nullptr);
    dev.primaryStream_ = reinterpret_cast<Stream*>(0x1234U);
    dev.ctrlStream_ = reinterpret_cast<Stream*>(0x5678U);

    RuntimeExitStateGuard guard(static_cast<Runtime*>(Runtime::Instance()), true);
    MOCKER_CPP(&DeviceErrorProc::SendTaskToStopUseRingBuffer).expects(never());
    MOCKER_CPP(&DeviceErrorProc::DestroyDeviceRingBuffer).expects(never());

    const rtError_t ret = dev.Stop();

    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(engine->stopCalled_, 1U);
    EXPECT_EQ(engine->checkSendCalled_, 0U);
    EXPECT_EQ(engine->checkReceiveCalled_, 0U);
    EXPECT_EQ(engine->checkMonitorCalled_, 0U);
    EXPECT_EQ(dev.primaryStream_, nullptr);
    EXPECT_EQ(dev.ctrlStream_, nullptr);
    DELETE_O(dev.deviceErrorProc_);
    DELETE_O(dev.engine_);
}

TEST_F(DeviceTest, RawDeviceStopOnExitAllowsNullEngine)
{
    RawDevice dev(0U);
    dev.engine_ = nullptr;
    dev.primaryStream_ = reinterpret_cast<Stream*>(0x1234U);
    dev.ctrlStream_ = reinterpret_cast<Stream*>(0x5678U);

    RuntimeExitStateGuard guard(static_cast<Runtime*>(Runtime::Instance()), true);

    const rtError_t ret = dev.Stop();

    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(dev.primaryStream_, nullptr);
    EXPECT_EQ(dev.ctrlStream_, nullptr);
}

TEST_F(DeviceTest, RawDeviceDestructorDestroysDeferredSyncArgsAfterOwnedObjects)
{
    RawDevice* device = new RawDevice(0U);
    SyncFuncArgs* args = nullptr;
    bool argsOwnedByDevice = false;
    const ScopeGuard cleanup([&]() {
        GlobalMockObject::reset();
        g_deferredSyncArgsDevice = nullptr;
        g_deferredSyncArgs = nullptr;
        if (device != nullptr) {
            delete device;
            device = nullptr;
            if (argsOwnedByDevice) {
                args = nullptr;
            }
        }
        DestroySyncFuncArgs(args);
    });
    device->taskFactory_ = new TaskFactory(device);
    rtError_t error = RT_ERROR_NONE;
    error = CreateSyncFuncArgs(args);
    ASSERT_EQ(error, RT_ERROR_NONE);
    ASSERT_NE(args, nullptr);
    std::list<SyncFuncArgs*> failedArgs{args};
    device->AppendSyncArgs(failedArgs);
    argsOwnedByDevice = true;
    g_deferredSyncArgsDevice = device;
    g_deferredSyncArgs = args;
    MOCKER(DestroySyncFuncArgs).expects(once()).will(invoke(ObserveDeferredSyncArgsDestroy));

    delete device;
    device = nullptr;
    argsOwnedByDevice = false;

    GlobalMockObject::verify();
}

TEST_F(DeviceTest, WriteDevString)
{
    RawDevice dev(0);
    dev.Init();

    const size_t size = 128U;
    char dest[size] = {0};
    const rtError_t error = dev.WriteDevString(dest, size, "ABC");
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DeviceTest, WriteDevString_MemSetSync_error)
{
    RawDevice dev(0);
    dev.Init();

    MOCKER(drvMemsetD8).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    const size_t size = 128U;
    char dest[size] = {0};
    const rtError_t error = dev.WriteDevString(dest, size, "ABC");
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
}

TEST_F(DeviceTest, WriteDevValue)
{
    RawDevice dev(0);
    dev.Init();

    uint32_t data = 8U;
    uint32_t result = 0;
    const rtError_t error = dev.WriteDevValue(&result, sizeof(uint32_t), &data);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DeviceTest, WriteDevValue_MemSetSync_error)
{
    RawDevice dev(0);
    dev.Init();

    MOCKER(drvMemsetD8).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    uint32_t data = 8U;
    uint32_t result = 0;
    const rtError_t error = dev.WriteDevValue(&result, sizeof(uint32_t), &data);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
}

TEST_F(DeviceTest, InitDeviceSqCqpool)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    rtError_t ret = deviceSqCqPool->AllocSqCq(0U, &sqCqList);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = deviceSqCqPool->AllocSqCq(allcocNum, &sqCqList);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    allcocNum = 2U;
    rtDeviceSqCqInfo_t sqCqList2[2] = {};
    ret = deviceSqCqPool->AllocSqCq(allcocNum, &sqCqList2[0]);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = deviceSqCqPool->FreeSqCq(&sqCqList2[0], 2U, FreePolicy::LAZY);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    sqCqList2[0].sqId = 1U;
    sqCqList2[0].cqId = 2U;
    sqCqList2[1].sqId = 3U;
    sqCqList2[1].cqId = 4U;
    ret = deviceSqCqPool->FreeSqCq(&sqCqList2[0], 0U, FreePolicy::LAZY);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = deviceSqCqPool->AllocSqCq(allcocNum, &sqCqList2[0]);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = deviceSqCqPool->FreeSqCq(&sqCqList2[0], 2U, FreePolicy::IMMEDIATE);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete device;
}

TEST_F(DeviceTest, AllocSqCqMemcpyFail)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    rtError_t ret = deviceSqCqPool->AllocSqCq(1U, &sqCqList);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = deviceSqCqPool->FreeSqCq(&sqCqList, 1U, FreePolicy::IMMEDIATE);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::NormalSqCqAllocate).stubs().will(returnValue(1));
    ret = deviceSqCqPool->AllocSqCq(1U, &sqCqList);
    EXPECT_NE(ret, RT_ERROR_NONE);

    delete device;
}

TEST_F(DeviceTest, AllocSqCqDrvFail)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::NormalSqCqAllocate).stubs().will(returnValue(1));
    rtError_t ret = deviceSqCqPool->AllocSqCqFromDrv(&sqCqList, TSDRV_FLAG_NO_SQ_MEM, 0U);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = deviceSqCqPool->AllocSqCq(0U, &sqCqList);
    EXPECT_NE(ret, RT_ERROR_NONE);

    delete device;
}

TEST_F(DeviceTest, GetSqRegVirtualAddrBySqidFail)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::GetSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(1));
    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    rtError_t ret = deviceSqCqPool->AllocSqCq(allcocNum, &sqCqList);
    EXPECT_NE(ret, RT_ERROR_NONE);

    delete device;
}

TEST_F(DeviceTest, SetSqRegVirtualAddrToDeviceTest)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    uint64_t sqRegVirtualAddr = 2U;
    rtError_t ret = deviceSqCqPool->SetSqRegVirtualAddrToDevice(1U, sqRegVirtualAddr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = deviceSqCqPool->GetSqCqPoolTotalResNum();
    EXPECT_EQ(ret, 1U);

    delete device;
}

TEST_F(DeviceTest, GetSqCqPoolFreeResNum)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    rtError_t ret = deviceSqCqPool->GetSqCqPoolFreeResNum();
    EXPECT_EQ(ret, 1U);

    delete device;
}

TEST_F(DeviceTest, TryFreeSqCqToDrv)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    rtError_t ret = deviceSqCqPool->GetSqCqPoolFreeResNum();
    EXPECT_EQ(ret, 1U);

    deviceSqCqPool->TryFreeSqCqToDrv();

    ret = deviceSqCqPool->GetSqCqPoolFreeResNum();
    EXPECT_EQ(ret, 0U);

    delete device;
}

TEST_F(DeviceTest, StreamSetupTryAlloc)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    MOCKER_CPP(&StreamSqCqManage::AllocStreamSqCq).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    rtError_t ret = stream->Setup();
    ASSERT_EQ(ret, RT_ERROR_DRV_NO_RESOURCES);

    ret = deviceSqCqPool->GetSqCqPoolFreeResNum();
    EXPECT_EQ(ret, 0U);

    GlobalMockObject::verify();
    delete stream;
    delete device;
}

TEST_F(DeviceTest, StreamSetupTryAllocWithContextRecycleResource)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    Context* ctx = new Context(device, 0);
    ctx->Init();
    stream->SetContext(ctx);

    MOCKER_CPP(&StreamSqCqManage::AllocStreamSqCq).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    MOCKER_CPP(&Context::TryRecycleModelResource).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t ret = stream->Setup();
    ASSERT_EQ(ret, RT_ERROR_DRV_NO_RESOURCES);

    GlobalMockObject::verify();
    stream->SetContext(nullptr);
    delete ctx;
    delete stream;
    delete device;
}

TEST_F(DeviceTest, FreeSqCqFail)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();

    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    rtError_t ret = deviceSqCqPool->AllocSqCq(allcocNum, &sqCqList);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::NormalSqCqFree).stubs().will(returnValue(1U));
    ret = deviceSqCqPool->FreeSqCq(&sqCqList, allcocNum, FreePolicy::LAZY);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = deviceSqCqPool->AllocSqCq(allcocNum, &sqCqList);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete device;
}

TEST_F(DeviceTest, SqAddrPoolAllocFail)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    SqAddrMemoryOrder* sqAddrMemoryManage = device->GetSqAddrMemoryManage();
    uint64_t* sqAddr = nullptr;

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(1U));
    rtError_t ret = sqAddrMemoryManage->AllocSqAddr(static_cast<SQ_ADDR_MEM_ORDER_TYPE>(11), &sqAddr);
    EXPECT_NE(ret, RT_ERROR_NONE);

    delete device;
}

TEST_F(DeviceTest, SqAddrPoolAllocFree)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    SqAddrMemoryOrder* sqAddrMemoryManage = device->GetSqAddrMemoryManage();
    uint64_t* sqAddr = nullptr;
    rtError_t ret = sqAddrMemoryManage->AllocSqAddr(11U, &sqAddr);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = sqAddrMemoryManage->AllocSqAddr(SQ_ADDR_MEM_ORDER_TYPE_32K, &sqAddr);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = sqAddrMemoryManage->FreeSqAddr(sqAddr, SQ_ADDR_MEM_ORDER_TYPE_32K);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = sqAddrMemoryManage->FreeSqAddr(sqAddr, 11U);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = sqAddrMemoryManage->FreeSqAddr(reinterpret_cast<uint64_t*>(static_cast<uintptr_t>(0x1234)), 11U);
    EXPECT_NE(ret, RT_ERROR_NONE);

    uint64_t addr = 0x1234ULL;
    sqAddr = &addr;
    BufferAllocator sqAddrAlloc(sizeof(uint32_t), 0, 100);
    MOCKER_CPP(&SqAddrMemoryOrder::FindSqMemPoolByMemOrderType).stubs().will(returnValue(&sqAddrAlloc));
    ret = sqAddrMemoryManage->FreeSqAddr(sqAddr, SQ_ADDR_MEM_ORDER_TYPE_32K);
    EXPECT_NE(ret, RT_ERROR_NONE);

    delete device;
}

TEST_F(DeviceTest, SqAddrPoolAllocFreeException)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    SqAddrMemoryOrder* sqAddrMemoryManage = device->GetSqAddrMemoryManage();
    uint64_t* sqAddr = nullptr;
    uint32_t ret = sqAddrMemoryManage->GetMemOrderSizeByMemOrderType(11U);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = sqAddrMemoryManage->GetMemOrderSizeByMemOrderType(SQ_ADDR_MEM_ORDER_TYPE_32K);
    EXPECT_EQ(ret, 32U * 1024U);

    ret = sqAddrMemoryManage->GetMemOrderTypeByMemSize(32U * 1024U);
    EXPECT_EQ(ret, SQ_ADDR_MEM_ORDER_TYPE_32K);

    ret = sqAddrMemoryManage->GetMemOrderTypeByMemSize(2U * 1024U * 1024U + 1U);
    EXPECT_EQ(ret, cce::runtime::SQ_ADDR_MEM_ORDER_TYPE_MAX);

    delete device;
}

TEST_F(DeviceTest, ResourceTest)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    device->InsertResInit(RT_DEV_RES_CUBE_CORE, 2);
    uint32_t ret = device->GetResInitValue(RT_DEV_RES_CUBE_CORE);
    EXPECT_EQ(ret, 2);

    device->InsertResLimit(RT_DEV_RES_CUBE_CORE, 48);
    ret = device->GetResValue(RT_DEV_RES_CUBE_CORE);
    EXPECT_EQ(ret, 48);

    device->ResetResLimit();
    ret = device->GetResValue(RT_DEV_RES_CUBE_CORE);
    EXPECT_EQ(ret, 2);

    delete device;
}

TEST_F(DeviceTest, InitResource_01)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    int64_t value;
    uint32_t ret;
    MOCKER_CPP(&fe::PlatformInfoManager::InitRuntimePlatformInfos).stubs().will(returnValue(1));
    device->InitResource();

    delete device;
}

TEST_F(DeviceTest, InitResource_02)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    int64_t value;
    uint32_t ret;
    uint32_t retValue = 0;
    MOCKER_CPP(&fe::PlatformInfoManager::InitRuntimePlatformInfos).stubs().will(returnValue(retValue));
    MOCKER_CPP(&fe::PlatformInfoManager::GetRuntimePlatformInfosByDevice).stubs().will(returnValue(1));
    device->InitResource();

    delete device;
}

TEST_F(DeviceTest, InitResource_03)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    int64_t value;
    uint32_t ret;
    uint32_t retValue = 0;
    std::map<std::string, std::string> res = {{"ai_core_cnt", "@@@@"}};
    MOCKER_CPP(&fe::PlatformInfoManager::InitRuntimePlatformInfos).stubs().will(returnValue(retValue));
    MOCKER_CPP(&fe::PlatformInfoManager::GetRuntimePlatformInfosByDevice).stubs().will(returnValue((uint32_t)0));
    MOCKER_CPP(
        &fe::PlatFormInfos::GetPlatformResWithLock,
        bool(fe::PlatFormInfos::*)(const std::string& label, std::map<std::string, std::string>& res))
        .stubs()
        .will(returnValue(false));
    device->InitResource();

    delete device;
}

TEST_F(DeviceTest, InitResource_04)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    int64_t value;
    uint32_t ret;
    uint32_t retValue = 0;
    std::map<std::string, std::string> res = {{"ai_core_cnt", "@@@@"}};
    MOCKER_CPP(&fe::PlatformInfoManager::InitRuntimePlatformInfos).stubs().will(returnValue(retValue));
    MOCKER_CPP(&fe::PlatformInfoManager::GetRuntimePlatformInfosByDevice).stubs().will(returnValue((uint32_t)0));
    MOCKER_CPP(
        &fe::PlatFormInfos::GetPlatformResWithLock,
        bool(fe::PlatFormInfos::*)(const std::string& label, std::map<std::string, std::string>& res))
        .stubs()
        .will(returnValue(true));
    device->InitResource();

    delete device;
}

TEST_F(DeviceTest, IllegalResType)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    device->InsertResInit(RT_DEV_RES_TYPE_MAX, 0);
    device->InsertResLimit(RT_DEV_RES_TYPE_MAX, 0);
    uint32_t ret = device->GetResValue(RT_DEV_RES_TYPE_MAX);
    EXPECT_EQ(ret, 0);
    ret = device->GetResInitValue(RT_DEV_RES_TYPE_MAX);
    EXPECT_EQ(ret, 0);

    delete device;
}

TEST_F(DeviceTest, SetSupportHcomCpuFlagTest_01)
{
    RawDevice dev(0);
    dev.Init();
    GET_CHIP_FEATURE_SET(CHIP_DAVID, dev.featureSet_);
    int64_t hcomCpuNum = 1;
    MOCKER_CPP_VIRTUAL(*(dev.Driver_()), &Driver::GetDevInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hcomCpuNum, sizeof(hcomCpuNum)))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = dev.SetSupportHcomcpuFlag();
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t isSupportHcomcpu = dev.IsSupportHcomcpu();
    EXPECT_EQ(isSupportHcomcpu, 1);
}

TEST_F(DeviceTest, PushAndFlushFftsPlusArgHandle)
{
    RawDevice dev(0);
    UmaArgLoader* argLoader = new UmaArgLoader(&dev);
    dev.argLoader_ = argLoader;
    MOCKER_CPP_VIRTUAL(*argLoader, &UmaArgLoader::Release).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));

    void* handle1 = reinterpret_cast<void*>(0x1U);
    void* handle2 = reinterpret_cast<void*>(0x2U);

    dev.PushFftsPlusArgHandle(handle1);
    dev.PushFftsPlusArgHandle(handle2);
    EXPECT_EQ(dev.fftsPlusArgHandleCache_.size(), 2U);

    dev.FreeFftsPlusArgHandleCache();
    EXPECT_EQ(dev.fftsPlusArgHandleCache_.size(), 0U);
}

TEST_F(DeviceTest, prof_switch_enable_success)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    device->profSwitchAddr_ = 0x1000UL;

    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(true));

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));

    device->ProfSwitchEnable();

    delete device;
}

TEST_F(DeviceTest, prof_switch_disable_success)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    device->profSwitchAddr_ = 0x1000UL;

    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(true));

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));

    device->ProfSwitchDisable();

    delete device;
}

TEST_F(DeviceTest, get_qos_info_by_ipc_feature_not_support)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    MOCKER(halGetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    rtError_t error = device->GetQosInfoByIpc();
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(DeviceTest, CreateAndDestroyDeviceSnapshot)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    EXPECT_NE(GetDeviceSnapshotSize(), 0U);
    IDeviceSnapshotOps* snapshot = CreateDeviceSnapshot(device);
    EXPECT_NE(snapshot, nullptr);
    DestroyDeviceSnapshot(snapshot);
    DestroyDeviceSnapshot(nullptr);
    delete device;
}

TEST_F(DeviceTest, GetAllGroupInfoWithinSpecifiedCount)
{
    RawDevice device(0);
    rtGroupInfo_t groupInfo0 = {};
    groupInfo0.groupId = 0;
    rtGroupInfo_t groupInfo1 = {};
    groupInfo1.groupId = 1;
    device.groupInfoCache_.emplace(groupInfo0.groupId, groupInfo0);
    device.groupInfoCache_.emplace(groupInfo1.groupId, groupInfo1);

    rtGroupInfo_t output[2] = {};
    output[0].groupId = -1;
    output[1].groupId = -1;
    EXPECT_EQ(device.GetGroupInfo(-1, output, 1U), RT_ERROR_NONE);
    EXPECT_EQ(output[0].groupId, 0);
    EXPECT_EQ(output[1].groupId, -1);
}

// 异常上报：ProcErrorInfoForModelTask 异常标志触发流失败中止。
TEST_F(DeviceTest, ProcErrorInfoForModelTaskEntersFailureAbortOnException)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    Context* const context = ((Runtime*)Runtime::Instance())->CurrentContext();
    ASSERT_NE(context, nullptr);
    stm->context_ = context;

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* const taskInfo = device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_FFTS_PLUS, errCode);
    ASSERT_NE(taskInfo, nullptr);
    FftsPlusTaskInfo* fftsPlusTaskInfo = &(taskInfo->u.fftsPlusTask);
    fftsPlusTaskInfo->descAlignBuf = malloc(256);
    ASSERT_NE(fftsPlusTaskInfo->descAlignBuf, nullptr);
    fftsPlusTaskInfo->descBufLen = 256;

    MOCKER(SetStarsResult).stubs();
    MOCKER(ReportErrorInfoForModelTask).stubs();

    context->SetCtxMode(STOP_ON_FAILURE);
    const rtCqReport_t logicCq = {};
    ProcErrorInfoForModelTask(logicCq, true, taskInfo);
    EXPECT_EQ(stm->GetFailureMode(), static_cast<uint64_t>(ABORT_ON_FAILURE));
    EXPECT_FALSE(stm->GetNeedRecvCqeFlag());
    context->SetCtxMode(CONTINUE_ON_FAILURE);

    GlobalMockObject::verify();
    GlobalMockObject::reset();
    (void)device->GetTaskFactory()->Recycle(taskInfo);
    stm->device_ = nullptr;
    delete stm;
    free(fftsPlusTaskInfo->descAlignBuf);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

namespace {
struct TaskFailNotifyCapture {
    bool hit;
    rtExceptionInfo_t info;
};
TaskFailNotifyCapture g_taskFailNotifyCapture = {false, {}};

void CaptureModelTaskFailNotify(rtExceptionInfo_t* exceptionInfo)
{
    if (exceptionInfo != nullptr) {
        g_taskFailNotifyCapture.hit = true;
        g_taskFailNotifyCapture.info = *exceptionInfo;
    }
}
} // namespace

// 非白名单错误码上报 Real fault 日志（含 pos）并通知回调，TaskFailCallBack 不再做模型任务 ID 换算。
TEST_F(DeviceTest, ReportErrorInfoForModelTaskNotifiesRawTaskIdAndPos)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    Context* const context = ((Runtime*)Runtime::Instance())->CurrentContext();
    ASSERT_NE(context, nullptr);
    stm->context_ = context;

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* const taskInfo = device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_MEMCPY, errCode);
    ASSERT_NE(taskInfo, nullptr);
    constexpr uint32_t invalidErrCode = 0x999U; // 非 EOS/ABORT_NORMAL/MODEL_ABORTED，归一为 TS_MODEL_STREAM_EXE_FAILED
    taskInfo->errorCode = invalidErrCode;
    taskInfo->pos = 3U;
    taskInfo->tid = 42U;
    taskInfo->typeName = "MEMCPY";

    ASSERT_EQ(rtRegTaskFailCallbackByModule("llt_model_task_fail_notify", CaptureModelTaskFailNotify), RT_ERROR_NONE);
    g_taskFailNotifyCapture = {false, {}};

    ReportErrorInfoForModelTask(taskInfo);

    EXPECT_EQ(stm->GetErrCode(), static_cast<uint32_t>(TS_MODEL_STREAM_EXE_FAILED));
    EXPECT_TRUE(g_taskFailNotifyCapture.hit);
    EXPECT_EQ(g_taskFailNotifyCapture.info.taskid, static_cast<uint32_t>(taskInfo->id));
    EXPECT_EQ(g_taskFailNotifyCapture.info.streamid, static_cast<uint32_t>(stm->GetExposedStreamId()));
    EXPECT_EQ(g_taskFailNotifyCapture.info.deviceid, device->Id_());
    EXPECT_EQ(g_taskFailNotifyCapture.info.tid, 42U);

    EXPECT_EQ(rtRegTaskFailCallbackByModule("llt_model_task_fail_notify", NULL), RT_ERROR_NONE);
    (void)device->GetTaskFactory()->Recycle(taskInfo);
    stm->device_ = nullptr;
    delete stm;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

// 回归保护：模型中止类错误码仅置流错误码，不上报回调。
TEST_F(DeviceTest, ReportErrorInfoForModelTaskSkipsNotifyOnModelAbort)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    Context* const context = ((Runtime*)Runtime::Instance())->CurrentContext();
    ASSERT_NE(context, nullptr);
    stm->context_ = context;

    rtError_t errCode = RT_ERROR_NONE;
    TaskInfo* const taskInfo = device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_MEMCPY, errCode);
    ASSERT_NE(taskInfo, nullptr);
    taskInfo->errorCode = TS_ERROR_MODEL_ABORTED;
    taskInfo->pos = 7U;
    taskInfo->tid = 43U;
    taskInfo->typeName = "MEMCPY";

    ASSERT_EQ(rtRegTaskFailCallbackByModule("llt_model_task_fail_notify", CaptureModelTaskFailNotify), RT_ERROR_NONE);
    g_taskFailNotifyCapture = {false, {}};

    ReportErrorInfoForModelTask(taskInfo);

    EXPECT_EQ(stm->GetErrCode(), static_cast<uint32_t>(TS_ERROR_MODEL_ABORTED));
    EXPECT_FALSE(g_taskFailNotifyCapture.hit);

    EXPECT_EQ(rtRegTaskFailCallbackByModule("llt_model_task_fail_notify", NULL), RT_ERROR_NONE);
    (void)device->GetTaskFactory()->Recycle(taskInfo);
    stm->device_ = nullptr;
    delete stm;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}
