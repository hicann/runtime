/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "common/enum_log.hpp"
#include "runtime/base.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include <cerrno>
#include <regex.h>
#include <cinttypes>
#include <cstring>
#define protected public
#define private public
#include "task.hpp"
#include "uma_arg_loader.hpp"
#include "task_res.hpp"
#include "task_submit.hpp"
#include "rdma_task.h"
#include "runtime_dump_task.h"
#include "model_maintaince_task.h"
#include "model_execute_task.h"
#include "model_to_aicpu_task.h"
#include "model_graph_task.h"
#include "model_update_task.h"
#include "profiling_task.h"
#include "cond_op_stream_task.h"
#include "cond_op_label_task.h"
#include "maintenance_task.h"
#include "ringbuffer_maintain_task.h"
#include "common_task.h"
#include "capture_adapt.hpp"
#include "timeout_set_task.h"
#include "base.hpp"
#include "stars_david.hpp"
#include "david_sqe_adapter.hpp"
#include "ccu_task.hpp"
#include "task_res_da.hpp"
#include "notify.hpp"
#include "count_notify.hpp"
#include "event_david.hpp"
#include "context.hpp"
#include "davinci_kernel_task.h"
#include "davinci_multiple_task.h"
#include "profiler.hpp"
#include "runtime.hpp"
#include "uma_arg_loader.hpp"
#include "stars_cond_isa_define.hpp"
#include "thread_local_container.hpp"
#include "api_impl.hpp"
#include "raw_device.hpp"
#include "device/device_error_proc.hpp"
#include "../../task_test_helper.h"
#include "stars_engine.hpp"
#include "../../rt_utest_config_define.hpp"
#include "api_impl_david.hpp"
#include "task_recycle.hpp"
#include "stream_david.hpp"
#include "subscribe.hpp"
#include "rt_unwrap.h"
#include "task_david.hpp"
#include "model_c.hpp"
#include "device_error_proc_c.hpp"
#include "stars_arg_manager.hpp"
#include "task_execute_time.h"
#include "stream_c.hpp"
#include "fusion_c.hpp"
#include "fusion_task.h"
#include "driver.hpp"
#include "kernel.hpp"
#include "cmo_task.h"
#include "stream_task.h"
#include "notify_task.h"
#include "rt_unwrap.h"
#include "task/task_info.hpp"
#include "device/device_error_inner_data.hpp"
#include "task_scheduler_error.h"
#include "stream_jetty_handler.h"
#include "stream_jetty_context.h"
#include "jetty_pool.h"
#include "jetty_manager.h"
#include "task_info_base.hpp"
#include "capture_model_utils.hpp"
#include "aicpu_c.hpp"
#include "task_fail_callback_manager.hpp"
#undef protected
#undef private

using namespace testing;
using namespace cce::runtime;

namespace {
constexpr uint32_t TS_SDMA_STATUS_DDRC_ERROR = 0x8U;
constexpr uint32_t TS_SDMA_STATUS_LINK_ERROR = 0x9U;
constexpr uint32_t TS_SDMA_STATUS_POISON_ERROR = 0xAU;
TaskInfo* g_aicpuTask = nullptr;
void* g_aicpuArgsAddr = nullptr;
void* g_expectedAicpuSoNameAddr = nullptr;
void* g_expectedAicpuFuncNameAddr = nullptr;

class AiCoreTaskSyncCheckStateGuard {
public:
    AiCoreTaskSyncCheckStateGuard(Device* const device, const bool enabled)
        : device_(device), originalEnabled_(device->IsAiCoreTaskSyncCheckEnabled())
    {
        device_->SetAiCoreTaskSyncCheckEnabled(enabled);
    }

    ~AiCoreTaskSyncCheckStateGuard() { device_->SetAiCoreTaskSyncCheckEnabled(originalEnabled_); }

private:
    Device* const device_;
    const bool originalEnabled_;
};

rtError_t AllocAicpuTaskStub(
    TaskInfo** taskInfo, Stream* const stm, uint32_t& pos, Stream*& dstStm, uint32_t sqeNum, bool isKernelLaunch)
{
    UNUSED(sqeNum);
    UNUSED(isKernelLaunch);
    *taskInfo = g_aicpuTask;
    pos = 0U;
    dstStm = stm;
    return RT_ERROR_NONE;
}

rtError_t SendAicpuTaskStub(TaskInfo* taskInfo, Stream* const stm)
{
    UNUSED(stm);
    EXPECT_EQ(taskInfo, g_aicpuTask);
    EXPECT_EQ(taskInfo->u.aicpuTaskInfo.soName, g_expectedAicpuSoNameAddr);
    EXPECT_EQ(taskInfo->u.aicpuTaskInfo.funcName, g_expectedAicpuFuncNameAddr);
    return RT_ERROR_NONE;
}
} // namespace

static bool g_disableThread;
static rtChipType_t g_chipType;
extern int64_t g_device_driver_version_stub;
extern int64_t g_deviceCurrentTimeStub;
extern int32_t faultEventFlag;
extern std::string g_lastDlogRecordLine;
extern std::string g_allDlogRecordLines;
void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);
#define PLATFORMCONFIG_NO_DEVICE                                                     \
    PLAT_COMBINE(                                                                    \
        (static_cast<uint32_t>(ARCH_C220)), (static_cast<uint32_t>(CHIP_NO_DEVICE)), \
        (static_cast<uint32_t>(RT_VER_NA)))

static uint32_t g_queryPageFaultInfoCount = 0U;
static rtError_t g_queryPageFaultInfoRet = RT_ERROR_NONE;
static uint32_t g_validRangeSide = static_cast<uint32_t>(MEM_DEV_SIDE);
static uint32_t g_validRangeDeviceId = 7U;
static int32_t g_validRangeIsShared = 1;
static rtError_t StubQueryPageFaultInfo(const uint32_t deviceId, struct svmPagefaultInfo& info)
{
    EXPECT_EQ(deviceId, 0U);
    ++g_queryPageFaultInfoCount;
    if (g_queryPageFaultInfoRet != RT_ERROR_NONE) {
        return g_queryPageFaultInfoRet;
    }
    info.fault_va = 0x12345000ULL;
    info.valid_range_start = 0x12340000ULL;
    info.valid_range_size = 0x2000ULL;
    info.valid_range_side = g_validRangeSide;
    info.valid_range_devid = g_validRangeDeviceId;
    info.valid_range_is_shared = g_validRangeIsShared;
    return RT_ERROR_NONE;
}

static uint32_t g_clearPageFaultInfoCount = 0U;
static bool g_checkPageFaultLogAbsentWhenClear = false;
static rtError_t StubClearPageFaultInfo(const uint32_t deviceId, const bool isLogError)
{
    EXPECT_EQ(deviceId, 0U);
    EXPECT_TRUE(isLogError);
    if (g_checkPageFaultLogAbsentWhenClear) {
        EXPECT_FALSE(DlogRecordContains("Page fault info"));
    }
    ++g_clearPageFaultInfoCount;
    return RT_ERROR_DRV_ERR;
}

static uint32_t g_pageFaultMemCtlCount = 0U;
static uint32_t g_pageFaultMemCtlQueryCount = 0U;
static uint32_t g_pageFaultMemCtlClearCount = 0U;
static uint32_t g_pageFaultMemCtlExpectedDeviceId = 3U;
static bool g_checkPageFaultLogAbsentWhenMemCtlClear = false;
static drvError_t g_pageFaultMemCtlRet = DRV_ERROR_NONE;
static drvError_t StubPageFaultMemCtl(
    int type, void* paramValue, size_t paramValueSize, void* outValue, size_t* outSizeRet)
{
    EXPECT_NE(paramValue, nullptr);
    EXPECT_EQ(paramValueSize, sizeof(uint32_t));
    EXPECT_EQ(*static_cast<uint32_t*>(paramValue), g_pageFaultMemCtlExpectedDeviceId);
    ++g_pageFaultMemCtlCount;
    if (type == CTRL_TYPE_PAGEFAULT_INFO_QUERY) {
        ++g_pageFaultMemCtlQueryCount;
        EXPECT_NE(outValue, nullptr);
        EXPECT_NE(outSizeRet, nullptr);
        EXPECT_EQ(*outSizeRet, sizeof(struct svmPagefaultInfo));
        struct svmPagefaultInfo* const info = static_cast<struct svmPagefaultInfo*>(outValue);
        info->fault_va = 0x12345000ULL;
        info->valid_range_start = 0x12340000ULL;
        info->valid_range_size = 0x2000ULL;
        info->valid_range_side = g_validRangeSide;
        info->valid_range_devid = g_validRangeDeviceId;
        info->valid_range_is_shared = g_validRangeIsShared;
        *outSizeRet = sizeof(struct svmPagefaultInfo);
    } else {
        EXPECT_EQ(type, CTRL_TYPE_PAGEFAULT_INFO_CLEAR);
        EXPECT_EQ(outValue, nullptr);
        EXPECT_EQ(outSizeRet, nullptr);
        if (g_checkPageFaultLogAbsentWhenMemCtlClear) {
            EXPECT_FALSE(DlogRecordContains("Page fault info"));
        }
        ++g_pageFaultMemCtlClearCount;
    }
    return g_pageFaultMemCtlRet;
}

static size_t CountDlogOccurrences(const std::string& keyword)
{
    size_t count = 0U;
    size_t pos = 0U;
    while ((pos = g_allDlogRecordLines.find(keyword, pos)) != std::string::npos) {
        ++count;
        pos += keyword.size();
    }
    return count;
}

static rtError_t ProcessStarv2TaskErrorBatch(
    Device* const device, const uint32_t errorType, const StarsDeviceErrorInfoRingBuffer& errorInfo)
{
    constexpr size_t uint64Size = sizeof(uint64_t);
    const size_t ringBufferSize = sizeof(DevRingBufferCtlInfo) + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;
    std::vector<uint64_t> ringBuffer((ringBufferSize + uint64Size - 1U) / uint64Size, 0U);
    DevRingBufferCtlInfo* const ctlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(ringBuffer.data());
    ctlInfo->tail = 1U;
    ctlInfo->magic = RINGBUFFER_MAGIC;
    ctlInfo->ringBufferLen = RINGBUFFER_LEN;
    ctlInfo->elementSize = RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;

    RingBufferElementInfo* const elementInfo = reinterpret_cast<RingBufferElementInfo*>(
        reinterpret_cast<uint8_t*>(ringBuffer.data()) + sizeof(DevRingBufferCtlInfo));
    elementInfo->errorType = errorType;
    StarsDeviceErrorInfoRingBuffer* const ringBufferErrorInfo =
        reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(elementInfo + 1);
    *ringBufferErrorInfo = errorInfo;

    DeviceErrorProc errorProc(device);
    return errorProc.ProcessStarv2OneElementInRingBuffer(ctlInfo, 0U, 1U);
}

rtLogicCqReport_t g_cqReport1;
static rtError_t Sub_LogicCqReportV2(
    NpuDriver* drv, const CqWaitInfo& waitInfo, uint8_t* report, uint32_t reportCnt, uint32_t& realCnt)
{
    realCnt = 1;
    rtLogicCqReport_t* reportPtr = reinterpret_cast<rtLogicCqReport_t*>(report);
    g_cqReport1.taskId = 1U;
    *reportPtr = g_cqReport1;

    return RT_ERROR_NONE;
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

static bool g_failConnectUbFlag = false;

static drvError_t stubDavidGetDeviceInfoWithConnectUbFlagFail(
    uint32_t devId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    if (g_failConnectUbFlag && (value != nullptr) && (moduleType == MODULE_TYPE_SYSTEM) &&
        (infoType == INFO_TYPE_HD_CONNECT_TYPE)) {
        *value = 2;
        return DRV_ERROR_INVALID_VALUE;
    }
    return stubDavidGetDeviceInfo(devId, moduleType, infoType, value);
}

static rtError_t stubGetHardVerBySocVerFail(const uint32_t deviceId, int64_t& hardwareVersion)
{
    return RT_ERROR_DRV_INPUT;
}

rtError_t stubGetHardVerBySocVerNoDevice(const uint32_t deviceId, int64_t& hardwareVersion)
{
    hardwareVersion = PLATFORMCONFIG_NO_DEVICE;
    return DRV_ERROR_NONE;
}

class DavidTaskTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "DavidTaskTest start" << std::endl; }

    static void TearDownTestCase() { std::cout << "DavidTaskTest end" << std::endl; }

    virtual void SetUp()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        g_disableThread = rtInstance->GetDisableThread();
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtSetDevice(0);
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        dev_ = rtInstance->DeviceRetain(0, 0);
        dev_->SetChipType(CHIP_DAVID);
        dev_->SetDeviceRas(false);
        dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
        Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::GetRunMode)
            .stubs()
            .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::LogicCqReportV2)
            .stubs()
            .will(invoke(Sub_LogicCqReportV2));
        ASSERT_EQ(rtStreamCreate(&streamHandle_, 0), RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        ASSERT_NE(stream_, nullptr);
        stream_->SetSqMemAttr(false);
        stream_->Context_()->DefaultStream_()->SetSqMemAttr(false);
        MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    }

    void VerifyDavidAtomicCapabilities(const uint32_t* capabilities, uint32_t count)
    {
        EXPECT_EQ(count, 21U);
        EXPECT_EQ(capabilities[0], 99U);
        EXPECT_EQ(capabilities[1], 99U);
        EXPECT_EQ(capabilities[2], 99U);
        EXPECT_EQ(capabilities[3], 98U);
        EXPECT_EQ(capabilities[4], 98U);
        EXPECT_EQ(capabilities[5], 99U);
        EXPECT_EQ(capabilities[6], 99U);
        EXPECT_EQ(capabilities[7], 99U);
        EXPECT_EQ(capabilities[8], 99U);
        EXPECT_EQ(capabilities[9], 99U);
        EXPECT_EQ(capabilities[10], 48U);
        EXPECT_EQ(capabilities[11], 48U);
        EXPECT_EQ(capabilities[12], 48U);
        EXPECT_EQ(capabilities[13], 57U);
        EXPECT_EQ(capabilities[14], 57U);
        EXPECT_EQ(capabilities[15], 57U);
        EXPECT_EQ(capabilities[16], 99U);
        EXPECT_EQ(capabilities[17], 99U);
        EXPECT_EQ(capabilities[18], 99U);
        EXPECT_EQ(capabilities[19], 98U);
        EXPECT_EQ(capabilities[20], 98U);
    }

    virtual void TearDown()
    {
        dev_->SetDeviceRas(false);
        dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
        rtStreamDestroy(streamHandle_);
        stream_ = nullptr;

        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->DeviceRelease(dev_);
        rtInstance->SetIsUserSetSocVersion(false);
        rtInstance->SetDisableThread(g_disableThread);
        rtInstance->SetChipType(g_chipType);
        rtDeviceReset(0);
        GlobalContainer::SetRtChipType(g_chipType);
        GlobalMockObject::verify();
    }

protected:
    Stream* stream_ = nullptr;
    Device* dev_ = nullptr;
    rtStream_t streamHandle_ = nullptr;
};

class DavidTaskTest1 : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "DavidTaskTest start" << std::endl; }

    static void TearDownTestCase() { std::cout << "DavidTaskTest end" << std::endl; }

    virtual void SetUp()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtSetDevice(0);
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        dev_ = rtInstance->DeviceRetain(0, 0);
        dev_->SetChipType(CHIP_DAVID);
        rtStreamCreate(&streamHandle_, 0);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    }

    virtual void TearDown()
    {
        rtStreamDestroy(streamHandle_);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->DeviceRelease(dev_);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        rtDeviceReset(0);
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        GlobalMockObject::verify();
    }

protected:
    Stream* stream_ = nullptr;
    Device* dev_ = nullptr;
    rtStream_t streamHandle_ = nullptr;
};

class DavidTaskTest2 : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "DavidTaskTest start" << std::endl; }

    static void TearDownTestCase() { std::cout << "DavidTaskTest end" << std::endl; }

    virtual void SetUp()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        g_disableThread = rtInstance->GetDisableThread();
        rtInstance->SetDisableThread(true);
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtSetDevice(0);
        dev_ = rtInstance->DeviceRetain(0, 0);
        dev_->SetChipType(CHIP_DAVID);
        rtStreamCreate(&streamHandle_, 0);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    }

    virtual void TearDown()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtStreamDestroy(streamHandle_);
        rtInstance->DeviceRelease(dev_);
        rtDeviceReset(0);
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        rtInstance->SetDisableThread(g_disableThread);
        GlobalMockObject::verify();
    }

protected:
    Stream* stream_ = nullptr;
    Device* dev_ = nullptr;
    rtStream_t streamHandle_ = nullptr;
};

class DavidTaskErrTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "DavidTaskTest start" << std::endl; }

    static void TearDownTestCase() { std::cout << "DavidTaskTest end" << std::endl; }

    virtual void SetUp()
    {
        g_failConnectUbFlag = false;
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfoWithConnectUbFlagFail));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        g_disableThread = rtInstance->GetDisableThread();
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtSetDevice(0);
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        dev_ = rtInstance->DeviceRetain(0, 0);
        dev_->SetChipType(CHIP_DAVID);
        Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::GetRunMode)
            .stubs()
            .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::LogicCqReportV2)
            .stubs()
            .will(invoke(Sub_LogicCqReportV2));
        rtStreamCreate(&streamHandle_, 0);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        stream_->SetSqMemAttr(false);
        stream_->Context_()->DefaultStream_()->SetSqMemAttr(false);
        MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
        g_failConnectUbFlag = true;
    }

    virtual void TearDown()
    {
        rtStreamDestroy(streamHandle_);
        stream_ = nullptr;
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->DeviceRelease(dev_);
        rtDeviceReset(0);
        rtInstance->SetDisableThread(g_disableThread);
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        g_failConnectUbFlag = false;
        GlobalMockObject::verify();
    }

protected:
    Stream* stream_ = nullptr;
    Device* dev_ = nullptr;
    rtStream_t streamHandle_ = nullptr;
};

class DavidTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "DavidTest start" << std::endl; }

    static void TearDownTestCase() { std::cout << "DavidTest end" << std::endl; }

    virtual void SetUp()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        g_disableThread = rtInstance->GetDisableThread();
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtSetDevice(0);
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        dev_ = rtInstance->DeviceRetain(0, 0);
        dev_->SetChipType(CHIP_DAVID);
        Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::GetRunMode)
            .stubs()
            .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::LogicCqReportV2)
            .stubs()
            .will(invoke(Sub_LogicCqReportV2));
    }

    virtual void TearDown()
    {
        rtDeviceReset(0);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->DeviceRelease(dev_);
        rtInstance->SetDisableThread(g_disableThread);
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        rtInstance->SetIsUserSetSocVersion(false);
        GlobalMockObject::verify();
    }

protected:
    Device* dev_ = nullptr;
};

TEST_F(DavidTaskTest, FusionDefaultTilingKeyIsRejectedBeforeKernelPreparation)
{
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    InitEmbeddedInnerHandle<Program>(&program);
    rtLaunchAttribute_t attribute{};
    attribute.id = RT_LAUNCH_ATTRIBUTE_BLOCKDIM;
    attribute.value.blockDim = 1U;
    rtLaunchConfig_t config{};
    config.numAttrs = 1U;
    config.attrs = &attribute;
    rtFunsionTaskInfo_t fusion{};
    fusion.subTaskNum = 1U;
    fusion.subTask[0].type = RT_FUSION_AICORE;
    auto& core = fusion.subTask[0].task.aicoreInfo;
    core.hdl = program.GetInnerHandle();
    core.tilingKey = DEFAULT_TILING_KEY;
    core.config = &config;
    MOCKER(StreamLaunchKernelPrepare).expects(never());
    EXPECT_EQ(LaunchFusionKernel(stream_, &fusion, nullptr), RT_ERROR_INVALID_VALUE);
}

TEST_F(DavidTaskTest, FusionConcreteTilingKeyPreservesPreparationError)
{
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    InitEmbeddedInnerHandle<Program>(&program);
    rtLaunchAttribute_t attribute{};
    attribute.id = RT_LAUNCH_ATTRIBUTE_BLOCKDIM;
    attribute.value.blockDim = 1U;
    rtLaunchConfig_t config{};
    config.numAttrs = 1U;
    config.attrs = &attribute;
    rtFunsionTaskInfo_t fusion{};
    fusion.subTaskNum = 1U;
    fusion.subTask[0].type = RT_FUSION_AICORE;
    auto& core = fusion.subTask[0].task.aicoreInfo;
    core.hdl = program.GetInnerHandle();
    core.tilingKey = 1U;
    core.config = &config;
    MOCKER(StreamLaunchKernelPrepare).expects(once()).will(returnValue(RT_ERROR_KERNEL_NULL));
    EXPECT_EQ(LaunchFusionKernel(stream_, &fusion, nullptr), RT_ERROR_KERNEL_NULL);
}

TEST_F(DavidTest, GetPrefetchCnt_program_kernel)
{
    rtError_t ret = RT_ERROR_NONE;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    uint64_t tilingKey = 0;
    Kernel kernel("GetPrefetchCnt_program_kernel", tilingKey, program, RT_KERNEL_ATTR_TYPE_AICPU, 2048, 1024, 0, 0, 0);
    kernel.SetKernelLength1(10240); // 10k < 16k
    kernel.SetKernelLength2(18432); // 16k < 18k < 32k
    // RT_KERNEL_ATTR_TYPE_AICPU
    kernel.SetPrefetchCnt1_(0);
    kernel.SetPrefetchCnt2_(0);
    ret = GetPrefetchCnt(&kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(kernel.PrefetchCnt1_(), 0);
    EXPECT_EQ(kernel.PrefetchCnt2_(), 0);

    // MACH_AI_MIX_KERNEL + MIX_AIC_AIV_MAIN_AIC
    kernel.SetPrefetchCnt1_(0);
    kernel.SetPrefetchCnt2_(0);
    kernel.SetMixType(static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIC));
    kernel.SetKernelAttrType(RT_KERNEL_ATTR_TYPE_MIX);
    ret = GetPrefetchCnt(&kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(kernel.PrefetchCnt1_(), 5);
    EXPECT_EQ(kernel.PrefetchCnt2_(), 8);

    // MACH_AI_CVMIX + MIX_AIC
    kernel.SetPrefetchCnt1_(0);
    kernel.SetPrefetchCnt2_(0);
    kernel.SetMixType(static_cast<uint8_t>(MIX_AIC));
    kernel.SetKernelAttrType(RT_KERNEL_ATTR_TYPE_CUBE);
    ret = GetPrefetchCnt(&kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(kernel.PrefetchCnt1_(), 5);
    EXPECT_EQ(kernel.PrefetchCnt2_(), 0);

    // MACH_AI_CVMIX + MIX_AIV
    kernel.SetPrefetchCnt1_(0);
    kernel.SetPrefetchCnt2_(0);
    kernel.SetMixType(static_cast<uint8_t>(MIX_AIV));
    kernel.SetKernelAttrType(RT_KERNEL_ATTR_TYPE_VECTOR);
    ret = GetPrefetchCnt(&kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(kernel.PrefetchCnt1_(), 5);
    EXPECT_EQ(kernel.PrefetchCnt2_(), 0);

    // MACH_AI_CVMIX + MIX_AIC_AIV_MAIN_AIV
    kernel.SetPrefetchCnt1_(0);
    kernel.SetPrefetchCnt2_(0);
    kernel.SetMixType(static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIV));
    kernel.SetKernelAttrType(RT_KERNEL_ATTR_TYPE_MIX);
    ret = GetPrefetchCnt(&kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(kernel.PrefetchCnt1_(), 5);
    EXPECT_EQ(kernel.PrefetchCnt2_(), 0);

    // RT_KERNEL_ATTR_TYPE_VECTOR + MIX_AIC_AIV_MAIN_AIV
    kernel.SetPrefetchCnt1_(0);
    kernel.SetPrefetchCnt2_(0);
    kernel.SetMixType(static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIV));
    kernel.SetKernelAttrType(RT_KERNEL_ATTR_TYPE_MIX);
    ret = GetPrefetchCnt(&kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(kernel.PrefetchCnt1_(), 5);
    EXPECT_EQ(kernel.PrefetchCnt2_(), 0);

    // MACH_INVALID_CPU + MIX_AIC_AIV_MAIN_AIV
    kernel.SetPrefetchCnt1_(0);
    kernel.SetPrefetchCnt2_(0);
    kernel.SetMixType(static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIV));
    kernel.SetKernelAttrType(static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID));
    ret = GetPrefetchCnt(&kernel);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(kernel.PrefetchCnt1_(), 0);
    EXPECT_EQ(kernel.PrefetchCnt2_(), 0);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_model_maintaince)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    ret = rtModelCreate(&modelHandle, 0);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    TaskInfo maintainceTask = {};
    TaskInfo* task = &maintainceTask;
    rtDavidSqe_t sqe = {};
    task->id = 0;
    InitByStream(&maintainceTask, stream);
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_STREAM_ADD, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.preP, 1U);

    model->SetModelExecutorType(EXECUTOR_AICPU);
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_MODEL_PRE_PROC, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_STREAM_LOAD_COMPLETE, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_MODEL_LOAD_COMPLETE, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);

    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_MODEL_ABORT, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    model->modelType_ = RT_MODEL_CAPTURE_MODEL;
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_MODEL_PRE_PROC, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    model->modelType_ = RT_MODEL_NORMAL;
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_STREAM_DEL, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.preP, 1U);
    uint64_t addr;
    stream->SetModel(model);
    (void)CmoAddrTaskInit(&maintainceTask, (void*)&addr, RT_CMO_INVALID);
    stream->SetModel(nullptr);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_profiling_enable_Task)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_PROFILING_ENABLE;
    task.id = 0;
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    RtDavidPlaceHolderSqe& placeHolderSqe = sqe.phSqe;
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    // head taskType
    EXPECT_EQ(placeHolderSqe.taskType, 27);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_profiling_disable_task)
{
    rtError_t error = RT_ERROR_NONE;
    uint32_t taskId = 0;

    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_PROFILING_DISABLE;
    task.id = 0;
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    RtDavidPlaceHolderSqe& placeHolderSqe = sqe.phSqe;

    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    // head taskType
    EXPECT_EQ(placeHolderSqe.taskType, 28);
}

TEST_F(DavidTaskTest, construct_sqe_for_david_uses_common_registry_and_preserves_head_update)
{
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_PROFILING_ENABLE;
    task.id = 0U;
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};

    Runtime* const runtime = Runtime::Instance();
    const bool originalConnectUbFlag = runtime->GetConnectUbFlag();
    runtime->SetConnectUbFlag(true);
    RefreshTaskFuncPointer(CHIP_DAVID);

    EXPECT_NE(g_taskFuncArrays[CHIP_DAVID].toSqeFunc[task.type], nullptr);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);

    EXPECT_EQ(task.bindFlag, stream_->GetBindFlag());
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_PROFILER_DYNAMIC_ENABLE);
    EXPECT_EQ(sqe.commonSqe.sqeHeader.headUpdate, 1U);

    TaskResManage* const originalTaskResManager = stream_->taskResMang_;
    stream_->taskResMang_ = nullptr;
    task.id = 1U;
    sqe = {};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.commonSqe.sqeHeader.headUpdate, 0U);
    stream_->taskResMang_ = originalTaskResManager;
    runtime->SetConnectUbFlag(originalConnectUbFlag);
}

TEST_F(DavidTaskTest, construct_sqe_for_david_finalize_only_tasks_preserve_head_update)
{
    const tsTaskType_t taskTypes[] = {
        TS_TASK_TYPE_COMMON_CMD,
        TS_TASK_TYPE_PROFILER_DYNAMIC_ENABLE,
        TS_TASK_TYPE_PROFILER_DYNAMIC_DISABLE,
        TS_TASK_TYPE_TASK_SQE_UPDATE,
    };
    Runtime* const runtime = Runtime::Instance();
    const bool originalConnectUbFlag = runtime->GetConnectUbFlag();
    TaskResManage* const originalTaskResManager = stream_->taskResMang_;
    runtime->SetConnectUbFlag(true);
    stream_->taskResMang_ = nullptr;
    RefreshTaskFuncPointer(CHIP_DAVID);

    for (const tsTaskType_t taskType : taskTypes) {
        SCOPED_TRACE(static_cast<uint32_t>(taskType));
        TaskInfo task = {};
        task.stream = stream_;
        task.type = taskType;
        task.id = 0U;
        rtDavidSqe_t sqe = {};
        TaskSqeInfo sqeInfo = {0ULL, 0ULL};

        EXPECT_NE(g_taskFuncArrays[CHIP_DAVID].toSqeFunc[taskType], nullptr);
        ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
        EXPECT_EQ(sqe.commonSqe.sqeHeader.headUpdate, 1U);
    }

    stream_->taskResMang_ = originalTaskResManager;
    runtime->SetConnectUbFlag(originalConnectUbFlag);
}

TEST_F(DavidTaskTest, DirectMemWriteCallbackUpdatesHeadOnInvalidAddress)
{
    Runtime* const runtime = Runtime::Instance();
    const bool originalConnectUbFlag = runtime->GetConnectUbFlag();
    TaskResManage* const originalTaskResManager = stream_->taskResMang_;
    const ScopeGuard restore([&]() {
        stream_->taskResMang_ = originalTaskResManager;
        runtime->SetConnectUbFlag(originalConnectUbFlag);
    });
    runtime->SetConnectUbFlag(true);
    stream_->taskResMang_ = nullptr;
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    task.id = 64U;
    rtDavidSqe_t sqe = {};

    ConstructDavidSqeForMemWriteValueTask(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_DAVID_SQE_TYPE_INVALID);
    EXPECT_EQ(sqe.commonSqe.sqeHeader.headUpdate, 1U);
}

TEST_F(DavidTaskTest, SoftwareEventRecordHeadUpdateUsesFinalSqeForTimeline)
{
    Runtime* const runtime = Runtime::Instance();
    const bool originalConnectUbFlag = runtime->GetConnectUbFlag();
    TaskResManage* const originalManager = stream_->taskResMang_;
    const ScopeGuard restore([&]() {
        runtime->SetConnectUbFlag(originalConnectUbFlag);
        stream_->taskResMang_ = originalManager;
    });
    stream_->taskResMang_ = nullptr;
    DavidEvent event(dev_, RT_EVENT_TIME_LINE, nullptr, false);
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    task.u.memWriteValueTask.event = &event;
    task.u.memWriteValueTask.devAddr = 0x1000ULL;
    RefreshTaskFuncPointer(CHIP_DAVID);
    for (const bool connectUb : {false, true}) {
        SCOPED_TRACE(connectUb);
        runtime->SetConnectUbFlag(connectUb);
        for (const uint16_t id : {1U, 64U}) {
            SCOPED_TRACE(id);
            task.id = id;
            for (const bool timestamp : {false, true}) {
                SCOPED_TRACE(timestamp);
                task.sqeNum = timestamp ? 2U : 1U;
                task.u.memWriteValueTask.hasTimestamp = timestamp ? 1U : 0U;
                task.u.memWriteValueTask.ownedEventId = 7;
                rtDavidSqe_t sqes[2] = {};
                sqes[1].commonSqe.sqeHeader.type = RT_DAVID_SQE_TYPE_INVALID;
                EXPECT_EQ(GetSendDavidSqeNum(&task), task.sqeNum);
                ToConstructSqe(&task, sqes, TaskSqeInfo{0ULL, 0ULL});
                EXPECT_EQ(sqes[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_WRITE_VALUE);
                if (timestamp) {
                    EXPECT_EQ(sqes[0].commonSqe.sqeHeader.wrCqe, 0U);
                    EXPECT_EQ(sqes[1].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
                    EXPECT_EQ(sqes[1].commonSqe.sqeHeader.wrCqe, 1U);
                } else {
                    EXPECT_EQ(sqes[1].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_INVALID);
                }
                // Timeline records update the head on the placeholder; other records use the periodic policy.
                const uint8_t expectedWriteHeadUpdate = (connectUb && !timestamp && id == 64U) ? 1U : 0U;
                const uint8_t expectedPlaceholderHeadUpdate = (connectUb && timestamp) ? 1U : 0U;
                EXPECT_EQ(sqes[0].commonSqe.sqeHeader.headUpdate, expectedWriteHeadUpdate);
                EXPECT_EQ(sqes[1].commonSqe.sqeHeader.headUpdate, expectedPlaceholderHeadUpdate);

                // Ordinary MemWrite/reset retains the periodic update policy.
                task.u.memWriteValueTask.ownedEventId = INVALID_EVENT_ID;
                task.u.memWriteValueTask.hasTimestamp = 0U;
                task.sqeNum = 1U;
                ToConstructSqe(&task, sqes, TaskSqeInfo{0ULL, 0ULL});
                EXPECT_EQ(sqes[0].commonSqe.sqeHeader.headUpdate, (connectUb && id == 64U) ? 1U : 0U);
            }
        }
    }
}

TEST_F(DavidTaskTest, TimelineSoftwareEventRecordTaskResourceWrapsWithTwoSqes)
{
    const uint32_t rtsqDepth = Runtime::Instance()->GetCurChipProperties().rtsqDepth;
    ASSERT_GT(rtsqDepth, 1U);
    TaskResManageDavid* const taskRes = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    ASSERT_EQ(taskRes->GetTaskPoolNum(), rtsqDepth);
    const ScopeGuard resetTaskRes([&]() { taskRes->ResetTaskRes(); });
    taskRes->ResetTaskRes();
    taskRes->taskResAHead_.Set(2U);
    taskRes->taskResATail_.Set(static_cast<uint16_t>(rtsqDepth - 1U));

    uint32_t pos = UINT32_MAX;
    TaskInfo* task = nullptr;
    ASSERT_EQ(taskRes->AllocTaskInfoAndPos(2U, pos, &task), RT_ERROR_NONE);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(pos, rtsqDepth - 1U);
    EXPECT_EQ(task->id, rtsqDepth - 1U);
    EXPECT_EQ(taskRes->GetTaskInfo(0U), task);
    EXPECT_EQ(taskRes->GetResTail(), 1U);

    DavidEvent event(dev_, RT_EVENT_TIME_LINE, nullptr, false);
    InitByStream(task, stream_);
    task->type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    task->sqeNum = 2U;
    task->u.memWriteValueTask.event = &event;
    task->u.memWriteValueTask.ownedEventId = 7;
    task->u.memWriteValueTask.devAddr = 0x1000ULL;
    task->u.memWriteValueTask.hasTimestamp = 1U;
    std::vector<rtDavidSqe_t> sqes(rtsqDepth + 1U);
    rtDavidSqe_t& guard = sqes[rtsqDepth];
    (void)memset_s(&guard, sizeof(guard), 0x5A, sizeof(guard));
    const uint64_t sqBaseAddr = reinterpret_cast<uint64_t>(sqes.data());

    RefreshTaskFuncPointer(CHIP_DAVID);
    ToConstructSqe(task, &sqes[rtsqDepth - 1U], TaskSqeInfo{sqBaseAddr, 0ULL});

    EXPECT_EQ(sqes[rtsqDepth - 1U].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqes[rtsqDepth - 1U].commonSqe.sqeHeader.wrCqe, 0U);
    EXPECT_EQ(sqes[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqes[0].commonSqe.sqeHeader.wrCqe, 1U);
    EXPECT_EQ(sqes[0].commonSqe.sqeHeader.headUpdate, 0U);
    const auto* const bytes = reinterpret_cast<const uint8_t*>(&guard);
    for (size_t i = 0U; i < sizeof(guard); ++i) {
        EXPECT_EQ(bytes[i], 0x5AU);
    }
    EXPECT_TRUE(taskRes->RecycleTaskInfo(pos, 2U));
    EXPECT_EQ(taskRes->GetResHead(), 1U);
    EXPECT_TRUE(taskRes->IsEmpty());
    EXPECT_EQ(taskRes->GetTaskInfo(static_cast<uint32_t>(rtsqDepth - 1U)), nullptr);
}

TEST_F(DavidTaskTest, ExternalWaitPlaceholderUpdatesOnlyFirstSqeHead)
{
    Runtime* const runtime = Runtime::Instance();
    const bool originalConnectUbFlag = runtime->GetConnectUbFlag();
    TaskResManage* const originalTaskResManager = stream_->taskResMang_;
    const ScopeGuard restore([&]() {
        stream_->taskResMang_ = originalTaskResManager;
        runtime->SetConnectUbFlag(originalConnectUbFlag);
    });
    runtime->SetConnectUbFlag(true);
    stream_->taskResMang_ = nullptr;
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    task.id = 64U;
    task.sqeNum = 3U;
    rtDavidSqe_t sqes[4] = {};
    (void)memset_s(&sqes[3], sizeof(sqes[3]), 0x5A, sizeof(sqes[3]));

    ToConstructSqe(&task, sqes, TaskSqeInfo{0ULL, 0ULL});

    for (uint32_t i = 0U; i < task.sqeNum; ++i) {
        EXPECT_EQ(sqes[i].phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(sqes[i].commonSqe.sqeHeader.headUpdate, (i == 0U) ? 1U : 0U);
    }
    const auto* const untouched = reinterpret_cast<const uint8_t*>(&sqes[3]);
    for (size_t i = 0U; i < sizeof(sqes[3]); ++i) {
        EXPECT_EQ(untouched[i], 0x5AU);
    }
}

TEST_F(DavidTaskTest, NotifyRefreshKeepsRawConstructionHeadUpdate)
{
    Runtime* const runtime = Runtime::Instance();
    const bool originalConnectUbFlag = runtime->GetConnectUbFlag();
    TaskResManage* const originalTaskResManager = stream_->taskResMang_;
    const ScopeGuard restore([&]() {
        stream_->taskResMang_ = originalTaskResManager;
        runtime->SetConnectUbFlag(originalConnectUbFlag);
    });
    runtime->SetConnectUbFlag(true);
    stream_->taskResMang_ = nullptr;
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_NOTIFY_RECORD;
    task.id = 64U;
    rtDavidSqe_t sqe = {};

    ConstructStarsSqeForNotifyRecordTask(&task, reinterpret_cast<uint8_t*>(&sqe));

    EXPECT_EQ(sqe.notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_RECORD);
    EXPECT_EQ(sqe.commonSqe.sqeHeader.headUpdate, 0U);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_stream_switch_ex)
{
    MOCKER_CPP_VIRTUAL(dev_, &Device::GetStarsRegBaseAddr).stubs().will(returnValue(0x100000UL));
    Stream* trueStreams = new Stream(dev_, 0);
    std::unique_ptr<Stream> streamGuard(trueStreams);
    uint32_t trueStreamSqId = trueStreams->GetSqId();
    uint32_t currentStreamId = (uint32_t)stream_->Id_();
    uint32_t currentStreamSqId = stream_->GetSqId();

    std::vector<rtCondition_t> conds = {RT_EQUAL, RT_NOT_EQUAL,    RT_GREATER, RT_GREATER_OR_EQUAL,
                                        RT_LESS,  RT_LESS_OR_EQUAL};

    // stars cond op is not same as runtime.
    // when condition is true, it jump to end adn do nothing, but runtime is need jump to true stream.
    std::vector<rtStarsCondIsaBranchFunc3_t> expectStarsConds = {
        RT_STARS_COND_ISA_BRANCH_FUNC3_BNE, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, RT_STARS_COND_ISA_BRANCH_FUNC3_BGE,
        RT_STARS_COND_ISA_BRANCH_FUNC3_BLT, RT_STARS_COND_ISA_BRANCH_FUNC3_BGE, RT_STARS_COND_ISA_BRANCH_FUNC3_BLT};

    ASSERT_EQ(conds.size(), expectStarsConds.size());

    int64_t varData = 0;
    int64_t value = 0;

    std::vector<rtSwitchDataType_t> dataTypes = {RT_SWITCH_INT32, RT_SWITCH_INT64};

    for (auto dataType : dataTypes) {
        rtStarsCondIsaLoadImmFunc3_t expectLdFunc3 =
            (dataType == RT_SWITCH_INT64) ? RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD : RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LW;
        for (int i = 0; i < conds.size(); ++i) {
            TaskInfo task = {};
            task.id = 0;
            InitByStream(&task, stream_);
            rtError_t ret = StreamSwitchTaskInitV2(&task, &varData, conds[i], trueStreams, &value, dataType);
            EXPECT_EQ(ret, RT_ERROR_NONE);
            rtDavidSqe_t sqe = {};
            TaskSqeInfo sqeInfo = {0ULL, 0ULL};
            auto& streamSwitchExSqe = sqe.fuctionCallSqe;
            ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
            EXPECT_EQ(streamSwitchExSqe.header.type, RT_DAVID_SQE_TYPE_COND);
            TaskUnInitProc(&task);
        }
    }
}

TEST_F(DavidTaskTest, construct_davidsqe_for_model_execute)
{
    rtError_t ret;
    rtModel_t model;
    TaskInfo mdlExecTask = {};
    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(PrepareSqeInfoForModelExecuteTask).stubs().will(returnValue(0));

    InitByStream(&mdlExecTask, stream_);
    Model* realModel = rt_ut::UnwrapOrNull<Model>(model);
    ret = ModelExecuteTaskInit(&mdlExecTask, realModel, realModel->Id_(), 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t sqeNum = GetSendDavidSqeNum(&mdlExecTask);
    EXPECT_EQ(sqeNum, 1U);

    TaskInfo* task = &mdlExecTask;
    rtDavidSqe_t command = {};
    RtDavidStarsFunctionCallSqe& sqe = command.fuctionCallSqe;
    TaskSqeInfo sqeInfo = {1ULL, 0ULL};
    ToConstructSqe(task, static_cast<void*>(&command), sqeInfo);
    EXPECT_EQ(sqe.header.type, RT_DAVID_SQE_TYPE_COND);
    TaskUnInitProc(task);
    stream_->SetModel(nullptr);
    rtModelDestroy(model);
}

TEST_F(DavidTaskTest, PrepareSqeInfoForModelExecuteTask_NotFirstExecute_Success)
{
    rtModel_t model;
    ASSERT_EQ(rtModelCreate(&model, 0), RT_ERROR_NONE);
    Model* realModel = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(realModel, nullptr);

    const uint64_t funCallMemSize = 256ULL;
    void* hostMem = malloc(funCallMemSize);
    ASSERT_NE(hostMem, nullptr);
    realModel->SetFirstExecute(false);
    realModel->SetFuncCallHostMem(hostMem);
    realModel->SetFuncCallSvmMem(0x1000ULL);
    realModel->SetFunCallMemSize(funCallMemSize);

    RawDevice* rawDev = static_cast<RawDevice*>(stream_->Device_());
    const uint32_t copyOnceIdx = static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_TASK_MODEL_EXECUTE_COPY_ONCE);
    const bool origVal = rawDev->featureSet_[copyOnceIdx];
    rawDev->featureSet_[copyOnceIdx] = false;
    MOCKER_CPP_VIRTUAL(rawDev->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));

    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtError_t ret = ModelExecuteTaskInit(&task, realModel, realModel->Id_(), 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rawDev->featureSet_[copyOnceIdx] = origVal;
    TaskUnInitProc(&task);
    stream_->SetModel(nullptr);
    rtModelDestroy(model);
}

TEST_F(DavidTaskTest, PrepareSqeInfoForModelExecuteTask_NotFirstExecute_MemCopyFail)
{
    rtModel_t model;
    ASSERT_EQ(rtModelCreate(&model, 0), RT_ERROR_NONE);
    Model* realModel = rt_ut::UnwrapOrNull<Model>(model);
    ASSERT_NE(realModel, nullptr);

    const uint64_t funCallMemSize = 256ULL;
    void* hostMem = malloc(funCallMemSize);
    ASSERT_NE(hostMem, nullptr);
    realModel->SetFirstExecute(false);
    realModel->SetFuncCallHostMem(hostMem);
    realModel->SetFuncCallSvmMem(0x1000ULL);
    realModel->SetBaseFuncCallSvmMem(reinterpret_cast<void*>(0x1000ULL));
    realModel->SetFunCallMemSize(funCallMemSize);

    RawDevice* rawDev = static_cast<RawDevice*>(stream_->Device_());
    const uint32_t copyOnceIdx = static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_TASK_MODEL_EXECUTE_COPY_ONCE);
    const bool origVal = rawDev->featureSet_[copyOnceIdx];
    rawDev->featureSet_[copyOnceIdx] = false;
    MOCKER_CPP_VIRTUAL(rawDev->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(rawDev->Driver_(), &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));

    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtError_t ret = ModelExecuteTaskInit(&task, realModel, realModel->Id_(), 0);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(realModel->GetFuncCallHostMem(), nullptr);
    EXPECT_EQ(realModel->GetFuncCallSvmMem(), 0ULL);
    EXPECT_EQ(realModel->GetBaseFuncCallSvmMem(), nullptr);
    EXPECT_EQ(realModel->GetFunCallMemSize(), 0ULL);
    EXPECT_TRUE(realModel->GetFirstExecute());

    rawDev->featureSet_[copyOnceIdx] = origVal;
    TaskUnInitProc(&task);
    stream_->SetModel(nullptr);
    rtModelDestroy(model);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_maintaince_task_force_recycle)
{
    TaskInfo maintainceTask = {};
    TaskInfo* task = &maintainceTask;
    rtDavidSqe_t sqe = {};
    task->id = 0;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&maintainceTask, stream_);
    (void)MaintenanceTaskInit(&maintainceTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.preP, 1U);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_ringbuffer_maintain)
{
    TaskInfo maintainceTask = {};
    TaskInfo* task = &maintainceTask;
    RingBufferMaintainTaskInfo* const ringBufMtTsk = &(task->u.ringBufMtTask);
    rtDavidSqe_t sqe = {};
    task->id = 0;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&maintainceTask, stream_);
    rtError_t ret = RingBufferMaintainTaskInit(task, (void*)0x100, 0, 10);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.preP, 1U);

    ringBufMtTsk->deleteFlag = true;
    ToConstructSqe(task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.u.ringBufferControlInfo.ringbufferDelFlag, RINGBUFFER_NEED_DEL);
    EXPECT_EQ(sqe.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_overflow_switch_set_task)
{
    rtError_t ret;
    rtModel_t model;

    TaskInfo tsk = {};
    InitByStream(&tsk, stream_);
    ret = OverflowSwitchSetTaskInit(&tsk, stream_, 1U);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    tsk.id = 0;
    rtDavidSqe_t command = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&tsk, static_cast<void*>(&command), sqeInfo);
    EXPECT_EQ(command.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_write_value_task)
{
    rtError_t ret;
    TaskInfo tsk = {};
    TaskInfo* writeValueTask = &tsk;
    InitByStream(&tsk, stream_);
    uint8_t value[WRITE_VALUE_SIZE_MAX_LEN] = {};
    rtDavidSqe_t cmd;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    uint64_t addr = 100U;
    ret = WriteValueTaskInit(writeValueTask, addr, WRITE_VALUE_SIZE_32_BYTE, value, TASK_WR_CQE_NEVER);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ToConstructSqe(writeValueTask, static_cast<void*>(&cmd), sqeInfo);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    ToConstructSqe(writeValueTask, static_cast<void*>(&cmd), sqeInfo);

    ret = WriteValueTaskInit(writeValueTask, addr, WRITE_VALUE_SIZE_32_BYTE, value, TASK_WR_CQE_ALWAYS);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ToConstructSqe(writeValueTask, static_cast<void*>(&cmd), sqeInfo);
    EXPECT_EQ(cmd.writeValueSqe.header.type, RT_DAVID_SQE_TYPE_WRITE_VALUE);
    ;
}

TEST_F(DavidTaskTest, construct_davidsqe_for_stars_label_switch_by_index)
{
    TaskInfo task = {};
    uint64_t ptr = 0U;
    uint32_t max = 1U;
    uint64_t labelInfoPtr = 100U;
    rtDavidSqe_t sqe;
    InitByStream(&task, stream_);
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    (void)StreamLabelSwitchByIndexTaskInit(&task, (void*)&ptr, max, (void*)labelInfoPtr);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    TaskUnInitProc(&task);
    EXPECT_EQ(sqe.fuctionCallSqe.header.type, RT_DAVID_SQE_TYPE_COND);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_add_end_graph_task)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.taskSn = 0x12345678U;
    AddEndGraphTaskInit(&task, 0, 0, 0, 0, 0);
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicpuSqe.header.type, RT_DAVID_SQE_TYPE_AICPU_D);
    EXPECT_EQ(sqe.aicpuSqe.usrData.extraFieldLow, task.taskSn);
    EXPECT_EQ(sqe.aicpuSqe.usrData.res5, 0xFFFFU);
    EXPECT_EQ(sqe.aicpuSqe.usrDataLen, 40U);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_stars_timeout_sqe)
{
    TaskInfo task = {};
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    TimeoutSetTaskInit(&task, RT_TIMEOUT_TYPE_OP_EXECUTE, 10);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicpuControlSqe.header.type, RT_DAVID_SQE_TYPE_AICPU_D);
    EXPECT_EQ(sqe.aicpuControlSqe.usrData.cmdType, static_cast<uint8_t>(TS_AICPU_TIMEOUT_CONFIG));
    EXPECT_EQ(sqe.aicpuControlSqe.usrData.u.timeoutCfg.opExecuteTimeout, 10U);
    EXPECT_EQ(sqe.aicpuControlSqe.usrDataLen, 20U);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_stars_memcpy_async_sqe_d2d)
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

TEST_F(DavidTaskTest, construct_davidsqe_for_memcpy_rejects_size_greater_than_uint32_max)
{
    TaskInfo task = {};
    rtDavidSqe_t sqe = {};

    InitByStream(&task, stream_);
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_ADDR_D2D_SDMA;
    task.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
    task.u.memcpyAsyncTaskInfo.size = static_cast<uint64_t>(UINT32_MAX) + 1U;

    ConstructDavidMemcpySqe(&task, &sqe, 0U);

    EXPECT_EQ(sqe.memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_SDMA);
}

TEST_F(DavidTaskTest, memcpy_async_task_init_d2h_ex)
{
    TaskInfo memcpyTask = {};
    Runtime* rt = ((Runtime*)Runtime::Instance());
    Device* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    stream->streamId_ = 1;
    NpuDriver drv;
    rtError_t error;

    void* src = malloc(100);
    void* dst = malloc(100);
    uint64_t size = sizeof(void*);

    uint32_t backupcopyType_ = memcpyTask.u.memcpyAsyncTaskInfo.copyType;
    memcpyTask.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DEVICE_TO_HOST_EX;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetRunMode).stubs().will(returnValue((uint32_t)1));
    InitByStream(&memcpyTask, stream);
    rtError_t ret = MemcpyAsyncTaskInitV3(&memcpyTask, RT_MEMCPY_DEVICE_TO_HOST_EX, src, dst, size, 0, NULL);
    EXPECT_EQ(ret, RT_ERROR_DRV_ERR);
    memcpyTask.u.memcpyAsyncTaskInfo.copyType = backupcopyType_;
    TaskUnInitProc(&memcpyTask);
    free(src);
    free(dst);
    delete stream;
    delete device;
}

TEST_F(DavidTaskTest, construct_davidsqe_for_stars_memcpy_async_sqe_pciedma)
{
    void* dst = nullptr;
    void* src = nullptr;
    uint64_t count = 1;
    rtMemcpyKind_t kind = RT_MEMCPY_DEVICE_TO_DEVICE;

    TaskInfo task = {};
    task.u.memcpyAsyncTaskInfo.copyDataType = RT_DATA_TYPE_BFP16;
    (void)ReduceOpcodeHigh(&task);
    MOCKER(IsDavidUbDma).stubs().will(returnValue(false));
    MOCKER(IsPcieDma).stubs().will(returnValue(true));

    rtDavidSqe_t sqe;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    rtError_t ret = MemcpyAsyncTaskInitV3(&task, kind, src, dst, count, 0, NULL);
    EXPECT_EQ(ret, RT_ERROR_DRV_ERR);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    task.id = 0;
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    TaskUnInitProc(&task);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_data_dump_load_info)
{
    TaskInfo task = {};

    rtDavidSqe_t sqe;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    DataDumpLoadInfoTaskInit(&task, 0, 0, RT_KERNEL_DEFAULT);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    TaskUnInitProc(&task);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_david_sqe_base)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    RdmaDbSendTaskInit(&task, 0, 1, 0);

    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_debug_register_for_stream)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtError_t error;
    uint64_t addr = 0x1000;
    error = DebugRegisterForStreamTaskInit(&task, 0, &addr, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_DEBUG_REGISTER_FOR_STREAM);
    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    cqe.errorCode = 0x808U;
    SetStarsResult(&task, cqe);
    cqe.errorType = 1U;
    cqe.errorCode = 0U;
    SetStarsResult(&task, cqe);
    TaskUnInitProc(&task);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_debug_register)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtError_t error;
    uint64_t addr = 0x1000;
    error = DebugRegisterTaskInit(&task, 0, &addr, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_DEBUG_REGISTER);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_debug_unregister)
{
    rtError_t error;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    error = DebugUnRegisterTaskInit(&task, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    sqe.phSqe = {};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_DEBUG_UNREGISTER);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_debug_unregister_for_stream)
{
    rtError_t error;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    error = DebugUnRegisterForStreamTaskInit(&task, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDavidSqe_t sqe = {};
    sqe.phSqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_DEBUG_UNREGISTER_FOR_STREAM);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_get_device_msg)
{
    TaskInfo task = {};
    uint32_t devMemSize = 4U;
    const void* devMemAddr = &devMemSize;
    InitByStream(&task, stream_);
    GetDevMsgTaskInit(&task, devMemAddr, devMemSize, RT_GET_DEV_ERROR_MSG);
    rtDavidSqe_t sqe = {};
    sqe.phSqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_GET_DEVICE_MSG);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_profiler_trace_ex)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    ProfilerTraceExTaskInit(&task, 1, 1, 1);

    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_PROFILER_TRACE_EX);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_label_set)
{
    TaskInfo task = {};
    uint32_t devDestSize = 4U;
    void* const devDestAddr = &devDestSize;

    InitByStream(&task, stream_);
    LabelSetTaskInit(&task, 1, devDestAddr);
    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Model* realModel = rt_ut::UnwrapOrNull<Model>(model);
    stream_->SetModel(realModel);
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_LABEL_SET);
    stream_->SetModel(nullptr);
    rtModelDestroy(model);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_cmotask)
{
    TaskInfo task = {};
    rtDavidSqe_t sqe1 = {};
    rtDavidSqe_t sqe2 = {};
    rtDavidSqe_t sqe3 = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);

    rtCmoTaskInfo_t cmoTask = {};
    CmoTaskInit(&task, &cmoTask, stream_, 0);

    Model* tmpModel = stream_->Model_();

    stream_->SetModel(nullptr);
    cmoTask.opCode = RT_CMO_PREFETCH;
    CmoTaskInit(&task, &cmoTask, stream_, 0);
    ToConstructSqe(&task, static_cast<void*>(&sqe1), sqeInfo);
    EXPECT_EQ(sqe1.cmoSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    cmoTask.opCode = RT_CMO_WRITEBACK;
    CmoTaskInit(&task, &cmoTask, stream_, 0);
    ToConstructSqe(&task, static_cast<void*>(&sqe1), sqeInfo);
    EXPECT_EQ(sqe1.cmoSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    cmoTask.opCode = RT_CMO_INVALID;
    CmoTaskInit(&task, &cmoTask, stream_, 0);
    ToConstructSqe(&task, static_cast<void*>(&sqe2), sqeInfo);
    EXPECT_EQ(sqe2.cmoSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    cmoTask.opCode = RT_CMO_FLUSH;
    CmoTaskInit(&task, &cmoTask, stream_, 0);
    ToConstructSqe(&task, static_cast<void*>(&sqe2), sqeInfo);
    EXPECT_EQ(sqe2.cmoSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    stream_->SetModel(tmpModel);

    rtModel_t model;
    rtError_t ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Model* realModel = rt_ut::UnwrapOrNull<Model>(model);
    stream_->SetModel(realModel);
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    CmoTaskInit(&task, &cmoTask, stream_, 0);
    ToConstructSqe(&task, static_cast<void*>(&sqe3), sqeInfo);
    EXPECT_EQ(sqe3.memcpyAsyncPtrSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    stream_->SetModel(nullptr);
    rtModelDestroy(model);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_stream_tag_set)
{
    TaskInfo tagTask = {};
    InitByStream(&tagTask, stream_);
    StreamTagSetTaskInit(&tagTask, stream_, 0);
    rtDavidSqe_t sqe;
    sqe.phSqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&tagTask, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_npuclrfloatsta)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t checkmode = 0U;
    NpuClrFloatStaTaskInit(&task, checkmode);

    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_npugetfloatsta)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t checkmode = 0;
    NpuGetFloatStaTaskInit(&task, nullptr, 32, checkmode);

    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.getFloatStatusSqe.header.type, RT_DAVID_SQE_TYPE_COND);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_common_task)
{
    TaskInfo dvppTask = {};
    InitByStream(&dvppTask, stream_);

    rtDavidSqe_t sqe = {};
    auto vpcSqe = sqe.commonSqe;
    vpcSqe.sqeHeader.type = RT_DAVID_SQE_TYPE_VPC;
    StarsCommonTaskInit(&dvppTask, vpcSqe, 0);

    rtDavidSqe_t sqe1 = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&dvppTask, static_cast<void*>(&sqe1), sqeInfo);
    EXPECT_EQ(sqe1.commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_VPC);
}

TEST_F(DavidTaskTest, StarsCommonTaskInit_UnsupportedSqeType)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtDavidStarsCommonSqe_t sqe = {};
    sqe.sqeHeader.type = RT_DAVID_SQE_TYPE_PLACE_HOLDER;

    ClearLastDlogRecordLine();
    EXPECT_EQ(StarsCommonTaskInit(&task, sqe, RT_KERNEL_CMDLIST_NOT_FREE), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(task.u.starsCommTask.flag, RT_KERNEL_DEFAULT);
    EXPECT_EQ(task.u.starsCommTask.cmdList, nullptr);
    EXPECT_FALSE(task.needPostProc);
    EXPECT_TRUE(DlogRecordContains("StarsCommonTask does not support type["));
}

TEST_F(DavidTaskTest, StarsCommonTaskInit_NullCmdList)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtDavidStarsCommonSqe_t sqe = {};
    sqe.sqeHeader.type = RT_DAVID_SQE_TYPE_VPC;

    ClearLastDlogRecordLine();
    EXPECT_EQ(StarsCommonTaskInit(&task, sqe, RT_KERNEL_CMDLIST_NOT_FREE), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(task.u.starsCommTask.flag, RT_KERNEL_CMDLIST_NOT_FREE);
    EXPECT_EQ(task.u.starsCommTask.cmdList, nullptr);
    EXPECT_FALSE(task.needPostProc);
    EXPECT_TRUE(DlogRecordContains("cmdList addr is null."));
}

TEST_F(DavidTaskTest, StarsCommonTaskInit_CopyFailure)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtDavidStarsCommonSqe_t sqe = {};
    sqe.sqeHeader.type = RT_DAVID_SQE_TYPE_VPC;
    MOCKER(memcpy_s)
        .stubs()
        .with(
            eq(static_cast<void*>(&task.u.starsCommTask.commonStarsSqe.commonSqe)), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(EINVAL));

    ClearLastDlogRecordLine();
    const rtError_t error = StarsCommonTaskInit(&task, sqe, RT_KERNEL_CMDLIST_NOT_FREE);
    EXPECT_EQ(error, RT_ERROR_SEC_HANDLE);
    EXPECT_EQ(task.u.starsCommTask.cmdList, nullptr);
    EXPECT_FALSE(task.needPostProc);
    EXPECT_TRUE(DlogRecordContains("Failed to copy the SQE into the task object"));
}

class DavidDvppConfigTest : public DavidTaskTest, public testing::WithParamInterface<rtDvppAttrId> {};

TEST_P(DavidDvppConfigTest, RejectsInvalidAttributeWithoutChangingFlag)
{
    rtDvppAttr_t attr = {};
    attr.id = GetParam();
    attr.value.isCmdListNotFree = false;
    rtDvppCfg_t cfg = {&attr, 1U};
    bool isCmdListNotFree = true;

    ClearLastDlogRecordLine();
    EXPECT_EQ(GetIsCmdListNotFreeValByDvppCfg(&cfg, isCmdListNotFree), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(isCmdListNotFree);
    const std::string attrName = (GetParam() == RT_DVPP_MAX) ? "RT_DVPP_MAX" : "UNKNOWN";
    EXPECT_TRUE(DlogRecordContains(
        "dvpp cfg attr id=" + attrName + "(" + std::to_string(static_cast<int32_t>(GetParam())) + ") is invalid"));
}

INSTANTIATE_TEST_SUITE_P(
    InvalidAttributeIds, DavidDvppConfigTest, testing::Values(RT_DVPP_MAX, static_cast<rtDvppAttrId>(0U)));

static rtError_t StubGetDeviceFaultEventsWithRasEvent(
    const uint32_t deviceId, rtDmsFaultEvent* const faultEventInfo, uint32_t& eventCount, bool needLog)
{
    UNUSED(deviceId);
    UNUSED(needLog);
    if (faultEventInfo == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    eventCount = 1U;
    faultEventInfo[0].eventId = UB_POISON_ERROR_EVENT_ID;
    faultEventInfo[0].rasCode[0] = 0x12;
    faultEventInfo[0].rasCode[1] = 0x34;
    faultEventInfo[0].rasCode[2] = 0x56;
    faultEventInfo[0].rasCode[3] = 0x78;
    return RT_ERROR_NONE;
}

static rtError_t StubGetDeviceFaultEventsWithoutRasEvent(
    const uint32_t deviceId, rtDmsFaultEvent* const faultEventInfo, uint32_t& eventCount, bool needLog)
{
    UNUSED(deviceId);
    UNUSED(needLog);
    if (faultEventInfo == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    eventCount = 1U;
    faultEventInfo[0].eventId = 0x12345678U;
    faultEventInfo[0].rasCode[0] = 0x12;
    faultEventInfo[0].rasCode[1] = 0x34;
    faultEventInfo[0].rasCode[2] = 0x56;
    faultEventInfo[0].rasCode[3] = 0x78;
    return RT_ERROR_NONE;
}

static rtError_t StubGetDeviceFaultEventsError(
    const uint32_t deviceId, rtDmsFaultEvent* const faultEventInfo, uint32_t& eventCount, bool needLog)
{
    UNUSED(deviceId);
    UNUSED(faultEventInfo);
    UNUSED(eventCount);
    UNUSED(needLog);
    return RT_ERROR_DRV_ERR;
}

static rtError_t StubGetDeviceFaultEventsFeatureNotSupported(
    const uint32_t deviceId, rtDmsFaultEvent* const faultEventInfo, uint32_t& eventCount, bool needLog)
{
    UNUSED(deviceId);
    UNUSED(faultEventInfo);
    UNUSED(eventCount);
    UNUSED(needLog);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

// ==================== EZ2001 RAS 测试 ====================
// A. FormatRasFaultDesc 纯函数测试
TEST_F(DavidTaskTest, FormatRasFaultDesc_with_event_state_prefix)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "node type=UB, event state=bus error");
    EXPECT_NE(desc.find("0x80e01801"), std::string::npos);
    EXPECT_NE(desc.find("bus error"), std::string::npos);
    EXPECT_EQ(desc.find("event state="), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_without_prefix)
{
    const std::string desc = FormatRasFaultDesc(0x81afaa03U, "UBMEM auth fail");
    EXPECT_NE(desc.find("0x81afaa03"), std::string::npos);
    EXPECT_NE(desc.find("UBMEM auth fail"), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_hex_format)
{
    const std::string desc = FormatRasFaultDesc(0x80e18400U, "event state=ecc");
    EXPECT_NE(desc.find("0x80e18400"), std::string::npos);
}

// TrimTrailingPunct / ExtractEventStateDesc 边界覆盖
TEST_F(DavidTaskTest, FormatRasFaultDesc_trailing_comma_after_state)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "node type=UB, event state=bus error, extra info");
    EXPECT_NE(desc.find("bus error"), std::string::npos);
    EXPECT_EQ(desc.find("extra info"), std::string::npos);
    EXPECT_EQ(desc.find("bus error,"), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_trailing_period_after_state)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "event state=ecc.");
    EXPECT_NE(desc.find("ecc"), std::string::npos);
    // stateBuf 末尾句号应被去掉，不会与格式串的句号产生双句号 ".."
    EXPECT_EQ(desc.find("ecc.."), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_trailing_comma_space)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "event state=bus error, ");
    EXPECT_NE(desc.find("bus error"), std::string::npos);
    EXPECT_EQ(desc.find("bus error,"), std::string::npos);
    // 不会产生 "bus error ."（逗号去掉后不应残留空格再接格式串句号）
    EXPECT_EQ(desc.find("bus error ."), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_trailing_period_space)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "event state=ecc. ");
    EXPECT_NE(desc.find("ecc"), std::string::npos);
    EXPECT_EQ(desc.find("ecc.."), std::string::npos);
    EXPECT_EQ(desc.find("ecc ."), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_trailing_mixed_punct)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "event state=bus error, . ");
    EXPECT_NE(desc.find("bus error"), std::string::npos);
    // 不会产生双句号或逗号残留
    EXPECT_EQ(desc.find("bus error.."), std::string::npos);
    EXPECT_EQ(desc.find("bus error,"), std::string::npos);
    EXPECT_EQ(desc.find("bus error ,"), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_no_prefix_trailing_punct)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "UBMEM auth fail, . ");
    EXPECT_NE(desc.find("UBMEM auth fail"), std::string::npos);
    EXPECT_EQ(desc.find("UBMEM auth fail.."), std::string::npos);
    EXPECT_EQ(desc.find("UBMEM auth fail,"), std::string::npos);
    EXPECT_EQ(desc.find("UBMEM auth fail ,"), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_no_prefix_no_trailing_punct)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "UBMEM auth fail");
    EXPECT_NE(desc.find("UBMEM auth fail"), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_state_empty_after_prefix)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "event state=, other info");
    EXPECT_EQ(desc.find("event state="), std::string::npos);
    EXPECT_NE(desc.find("0x80e01801"), std::string::npos);
}

TEST_F(DavidTaskTest, FormatRasFaultDesc_all_punct_state)
{
    const std::string desc = FormatRasFaultDesc(0x80e01801U, "event state=., ,");
    EXPECT_NE(desc.find("0x80e01801"), std::string::npos);
    EXPECT_EQ(desc.find("event state="), std::string::npos);
}

// B. QueryRasFaultEvents 单元测试
static void SetDeviceTimeMock(Device* dev, int64_t currentTimeMs, int64_t baseTimeMs);
static rtError_t g_rasQueryRetError = RT_ERROR_NONE;
static uint32_t g_rasQueryEventCount = 0U;
static rtDmsFaultEvent g_rasQueryEvents[4] = {};
static uint32_t g_rasQueryCallCount = 0U;
static uint32_t g_rasQuerySecondEventCount = 0U;
static rtDmsFaultEvent g_rasQuerySecondEvents[4] = {};

static rtError_t StubRasQueryGetDeviceFaultEvents(
    const uint32_t deviceId, rtDmsFaultEvent* const faultEventInfo, uint32_t& eventCount, bool needLog)
{
    UNUSED(deviceId);
    UNUSED(needLog);
    if (faultEventInfo == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    g_rasQueryCallCount++;
    if ((g_rasQueryCallCount == 2U) && (g_rasQuerySecondEventCount > 0U)) {
        eventCount = g_rasQuerySecondEventCount;
        for (uint32_t i = 0U; i < g_rasQuerySecondEventCount && i < 4U; ++i) {
            faultEventInfo[i] = g_rasQuerySecondEvents[i];
        }
        return RT_ERROR_NONE;
    }
    eventCount = g_rasQueryEventCount;
    for (uint32_t i = 0U; i < g_rasQueryEventCount && i < 4U; ++i) {
        faultEventInfo[i] = g_rasQueryEvents[i];
    }
    return g_rasQueryRetError;
}

static void ResetRasQueryStub()
{
    g_rasQueryRetError = RT_ERROR_NONE;
    g_rasQueryEventCount = 0U;
    g_rasQueryCallCount = 0U;
    g_rasQuerySecondEventCount = 0U;
    for (uint32_t i = 0U; i < 4U; ++i) {
        g_rasQueryEvents[i] = {};
        g_rasQuerySecondEvents[i] = {};
    }
}

static void SetRasQueryEvent(
    uint32_t idx, uint32_t eventId, uint64_t alarmTime, const std::string& eventName = "",
    const std::string& additionalInfo = "")
{
    if (idx >= 4U) {
        return;
    }
    g_rasQueryEvents[idx].eventId = eventId;
    g_rasQueryEvents[idx].alarmRaisedTime = alarmTime;
    if (!eventName.empty()) {
        (void)snprintf(
            g_rasQueryEvents[idx].eventName, sizeof(g_rasQueryEvents[idx].eventName), "%s", eventName.c_str());
    }
    if (!additionalInfo.empty()) {
        (void)snprintf(
            g_rasQueryEvents[idx].additionalInfo, sizeof(g_rasQueryEvents[idx].additionalInfo), "%s",
            additionalInfo.c_str());
    }
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_nullptr_dev)
{
    RasEventMatch match = QueryRasFaultEvents(nullptr, 1000U, 0U);
    EXPECT_FALSE(match.found);
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_invalid_base_time)
{
    MOCKER_CPP_VIRTUAL(dev_, &Device::GetBaseTime).stubs().will(returnValue(0));
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_FALSE(match.found);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_base_time_after_upper_bound)
{
    SetDeviceTimeMock(dev_, 1000U, 1100U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_FALSE(match.found);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_v200_hit_in_window)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 800U, "event state=ecc", "hbm ecc detail");
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_TRUE(match.found);
    EXPECT_EQ(match.eventId, HBM_ECC_EVENT_ID);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_hit_after_cqe_recycle_delay)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    // The RAS event predates CQE recycling by 600 ms but is still after baseTime.
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 400U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 100U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_TRUE(match.found);
    EXPECT_EQ(match.eventId, HBM_ECC_EVENT_ID);
    EXPECT_EQ(match.alarmTime, 400U);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_hit_but_before_window)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 400U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_FALSE(match.found);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_hit_but_after_upper_bound)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 1600U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_FALSE(match.found);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_hit_hbm_ecc_notify)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_NOTIFY_EVENT_ID, 800U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_TRUE(match.found);
    EXPECT_EQ(match.eventId, HBM_ECC_NOTIFY_EVENT_ID);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_hit_hbm_ecc)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 800U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_TRUE(match.found);
    EXPECT_EQ(match.eventId, HBM_ECC_EVENT_ID);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_no_wait_single_miss)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, 0x12345678U, 800U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_FALSE(match.found);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_need_wait_second_hit)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 0U;
    g_rasQuerySecondEventCount = 1U;
    g_rasQuerySecondEvents[0].eventId = HBM_ECC_EVENT_ID;
    g_rasQuerySecondEvents[0].alarmRaisedTime = 800U;
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 500U);
    EXPECT_TRUE(match.found);
    EXPECT_EQ(match.eventId, HBM_ECC_EVENT_ID);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_multi_events_earliest)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 2U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 900U);
    SetRasQueryEvent(1U, UB_REMOTE_MEM_TIMEOUT_EVENT_ID, 700U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_TRUE(match.found);
    EXPECT_EQ(match.eventId, UB_REMOTE_MEM_TIMEOUT_EVENT_ID);
    EXPECT_EQ(match.alarmTime, 700U);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_get_error_returned)
{
    ResetRasQueryStub();
    g_rasQueryRetError = RT_ERROR_DRV_ERR;
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 800U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_FALSE(match.found);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_hit_on_base_time)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 500U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_TRUE(match.found);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, QueryRasFaultEvents_hit_on_upper_bound)
{
    ResetRasQueryStub();
    g_rasQueryEventCount = 1U;
    SetRasQueryEvent(0U, HBM_ECC_EVENT_ID, 1000U);
    MOCKER(GetDeviceFaultEvents).stubs().will(invoke(StubRasQueryGetDeviceFaultEvents));
    SetDeviceTimeMock(dev_, 1000U, 500U);
    RasEventMatch match = QueryRasFaultEvents(dev_, 1000U, 0U);
    EXPECT_TRUE(match.found);
    GlobalMockObject::verify();
}

// C. ProcessDavidStarsCoreErrorInfo V200 RAS 流程测试
static void ResetRasFlowEnv(Device* dev)
{
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    dev->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    dev->SetDeviceRas(false);
}

static void SetDeviceTimeMock(Device* dev, int64_t currentTimeMs, int64_t baseTimeMs)
{
    g_deviceCurrentTimeStub = currentTimeMs;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetDeviceCurrentTime).stubs().will(returnValue(currentTimeMs));
    MOCKER_CPP_VIRTUAL(dev, &Device::GetBaseTime).stubs().will(returnValue(baseTimeMs));
}

TEST_F(DavidTaskTest, page_fault_mem_ctrl_passes_device_id)
{
    MOCKER(halMemCtl).stubs().will(invoke(StubPageFaultMemCtl));
    struct svmPagefaultInfo info = {};
    g_pageFaultMemCtlCount = 0U;
    g_pageFaultMemCtlQueryCount = 0U;
    g_pageFaultMemCtlClearCount = 0U;
    g_pageFaultMemCtlExpectedDeviceId = 3U;
    g_pageFaultMemCtlRet = DRV_ERROR_NONE;

    EXPECT_EQ(NpuDriver::QueryPageFaultInfo(3U, info), RT_ERROR_NONE);
    EXPECT_EQ(info.fault_va, 0x12345000ULL);
    EXPECT_EQ(NpuDriver::ClearPageFaultInfo(3U), RT_ERROR_NONE);
    EXPECT_EQ(g_pageFaultMemCtlCount, 2U);
    EXPECT_EQ(g_pageFaultMemCtlQueryCount, 1U);
    EXPECT_EQ(g_pageFaultMemCtlClearCount, 1U);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, page_fault_mem_ctrl_query_failure_degrades)
{
    MOCKER(halMemCtl).stubs().will(invoke(StubPageFaultMemCtl));
    struct svmPagefaultInfo info = {};
    g_pageFaultMemCtlCount = 0U;
    g_pageFaultMemCtlQueryCount = 0U;
    g_pageFaultMemCtlClearCount = 0U;
    g_pageFaultMemCtlExpectedDeviceId = 3U;

    g_pageFaultMemCtlRet = DRV_ERROR_NOT_SUPPORT;
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::QueryPageFaultInfo(3U, info), RT_GET_DRV_ERRCODE(DRV_ERROR_NOT_SUPPORT));
    EXPECT_EQ(g_pageFaultMemCtlCount, 1U);
    EXPECT_EQ(g_pageFaultMemCtlQueryCount, 1U);
    EXPECT_EQ(g_pageFaultMemCtlClearCount, 0U);
    EXPECT_FALSE(DlogRecordContains("halMemCtl"));
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, page_fault_mem_ctrl_clear_propagates_failure)
{
    MOCKER(halMemCtl).stubs().will(invoke(StubPageFaultMemCtl));
    g_pageFaultMemCtlCount = 0U;
    g_pageFaultMemCtlQueryCount = 0U;
    g_pageFaultMemCtlClearCount = 0U;
    g_pageFaultMemCtlExpectedDeviceId = 3U;

    g_pageFaultMemCtlRet = DRV_ERROR_NOT_SUPPORT;
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::ClearPageFaultInfo(3U), RT_GET_DRV_ERRCODE(DRV_ERROR_NOT_SUPPORT));
    EXPECT_EQ(g_pageFaultMemCtlCount, 1U);
    EXPECT_EQ(g_pageFaultMemCtlQueryCount, 0U);
    EXPECT_EQ(g_pageFaultMemCtlClearCount, 1U);
    EXPECT_FALSE(DlogRecordContains("halMemCtl"));
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, task_error_page_fault_info_query_once)
{
    StarsDeviceErrorInfoRingBuffer errorInfo = {};
    errorInfo.u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
    errorInfo.u.davidCoreErrorInfo.comm.coreNum = 2U;
    MOCKER(GetTaskInfo).stubs().will(returnValue(static_cast<TaskInfo*>(nullptr)));
    MOCKER(halMemCtl).stubs().will(invoke(StubPageFaultMemCtl));

    g_pageFaultMemCtlCount = 0U;
    g_pageFaultMemCtlQueryCount = 0U;
    g_pageFaultMemCtlClearCount = 0U;
    g_pageFaultMemCtlExpectedDeviceId = 0U;
    g_checkPageFaultLogAbsentWhenMemCtlClear = true;
    g_pageFaultMemCtlRet = DRV_ERROR_NONE;
    g_validRangeSide = static_cast<uint32_t>(MEM_DEV_SIDE);
    g_validRangeDeviceId = 7U;
    g_validRangeIsShared = 1;
    ClearLastDlogRecordLine();
    const rtError_t ret = ProcessStarv2TaskErrorBatch(dev_, AICORE_ERROR, errorInfo);
    g_checkPageFaultLogAbsentWhenMemCtlClear = false;

    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(g_pageFaultMemCtlCount, 2U);
    EXPECT_EQ(g_pageFaultMemCtlQueryCount, 1U);
    EXPECT_EQ(g_pageFaultMemCtlClearCount, 1U);
    EXPECT_EQ(CountDlogOccurrences("An error occurs on the device"), 2U);
    EXPECT_EQ(CountDlogOccurrences("Page fault info"), 1U);
    const size_t errorPos = g_allDlogRecordLines.find("An error occurs on the device");
    const size_t pageFaultPos = g_allDlogRecordLines.find("Page fault info", errorPos);
    ASSERT_NE(errorPos, std::string::npos);
    ASSERT_NE(pageFaultPos, std::string::npos);
    EXPECT_LT(errorPos, pageFaultPos);
    EXPECT_NE(g_allDlogRecordLines.find("fault_va=0x12345000", pageFaultPos), std::string::npos);
    EXPECT_NE(g_allDlogRecordLines.find("valid_range_size=8192(bytes)", pageFaultPos), std::string::npos);
    EXPECT_NE(g_allDlogRecordLines.find("valid_range_side=device", pageFaultPos), std::string::npos);
    EXPECT_NE(g_allDlogRecordLines.find("valid_range_devid=7", pageFaultPos), std::string::npos);
    EXPECT_NE(g_allDlogRecordLines.find("valid_range_is_shared=1", pageFaultPos), std::string::npos);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, task_error_page_fault_not_found_does_not_report_or_clear)
{
    StarsDeviceErrorInfoRingBuffer errorInfo = {};
    errorInfo.u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
    errorInfo.u.davidCoreErrorInfo.comm.coreNum = 1U;
    MOCKER(GetTaskInfo).stubs().will(returnValue(static_cast<TaskInfo*>(nullptr)));
    MOCKER(halMemCtl).stubs().will(invoke(StubPageFaultMemCtl));

    g_pageFaultMemCtlCount = 0U;
    g_pageFaultMemCtlQueryCount = 0U;
    g_pageFaultMemCtlClearCount = 0U;
    g_pageFaultMemCtlExpectedDeviceId = 0U;
    g_pageFaultMemCtlRet = DRV_ERROR_NOT_EXIST;
    ClearLastDlogRecordLine();
    const rtError_t ret = ProcessStarv2TaskErrorBatch(dev_, AICORE_ERROR, errorInfo);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(g_pageFaultMemCtlCount, 1U);
    EXPECT_EQ(g_pageFaultMemCtlQueryCount, 1U);
    EXPECT_EQ(g_pageFaultMemCtlClearCount, 0U);
    EXPECT_TRUE(DlogRecordContains("An error occurs on the device"));
    EXPECT_FALSE(DlogRecordContains("Page fault info:"));
    g_pageFaultMemCtlRet = DRV_ERROR_NONE;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, non_aicore_task_error_reports_page_fault_info)
{
    StarsDeviceErrorInfoRingBuffer errorInfo = {};
    errorInfo.u.aicpuErrorInfo.comm.type = AICPU_ERROR;
    errorInfo.u.aicpuErrorInfo.comm.coreNum = 1U;
    MOCKER(GetTaskInfo).stubs().will(returnValue(static_cast<TaskInfo*>(nullptr)));
    MOCKER(NpuDriver::QueryPageFaultInfo).stubs().will(invoke(StubQueryPageFaultInfo));
    MOCKER(NpuDriver::ClearPageFaultInfo).stubs().will(invoke(StubClearPageFaultInfo));

    g_queryPageFaultInfoCount = 0U;
    g_clearPageFaultInfoCount = 0U;
    g_queryPageFaultInfoRet = RT_ERROR_NONE;
    ClearLastDlogRecordLine();
    const rtError_t ret = ProcessStarv2TaskErrorBatch(dev_, AICPU_ERROR, errorInfo);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(g_queryPageFaultInfoCount, 1U);
    EXPECT_EQ(g_clearPageFaultInfoCount, 1U);
    const size_t taskErrorPos = g_allDlogRecordLines.find("AICPU execution");
    const size_t pageFaultPos = g_allDlogRecordLines.find("Page fault info", taskErrorPos);
    ASSERT_NE(taskErrorPos, std::string::npos);
    ASSERT_NE(pageFaultPos, std::string::npos);
    EXPECT_LT(taskErrorPos, pageFaultPos);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, non_processable_error_does_not_query_page_fault_info)
{
    StarsDeviceErrorInfoRingBuffer errorInfo = {};
    MOCKER(NpuDriver::QueryPageFaultInfo).stubs().will(invoke(StubQueryPageFaultInfo));
    MOCKER(NpuDriver::ClearPageFaultInfo).stubs().will(invoke(StubClearPageFaultInfo));

    g_queryPageFaultInfoCount = 0U;
    g_clearPageFaultInfoCount = 0U;
    g_queryPageFaultInfoRet = RT_ERROR_NONE;
    EXPECT_EQ(ProcessStarv2TaskErrorBatch(dev_, AICORE_EXT_ERROR, errorInfo), RT_ERROR_NONE);
    EXPECT_EQ(ProcessStarv2TaskErrorBatch(dev_, ERROR_TYPE_BUTT, errorInfo), RT_ERROR_NONE);
    EXPECT_EQ(g_queryPageFaultInfoCount, 0U);
    EXPECT_EQ(g_clearPageFaultInfoCount, 0U);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, task_error_page_fault_info_formats_non_device_side)
{
    StarsDeviceErrorInfoRingBuffer errorInfo = {};
    errorInfo.u.davidCoreErrorInfo.comm.type = AIVECTOR_ERROR;
    errorInfo.u.davidCoreErrorInfo.comm.coreNum = 1U;
    MOCKER(GetTaskInfo).stubs().will(returnValue(static_cast<TaskInfo*>(nullptr)));
    MOCKER(NpuDriver::QueryPageFaultInfo).stubs().will(invoke(StubQueryPageFaultInfo));
    MOCKER(NpuDriver::ClearPageFaultInfo).stubs().will(invoke(StubClearPageFaultInfo));

    g_queryPageFaultInfoCount = 0U;
    g_clearPageFaultInfoCount = 0U;
    g_queryPageFaultInfoRet = RT_ERROR_NONE;
    g_validRangeSide = static_cast<uint32_t>(MEM_HOST_SIDE);
    g_validRangeIsShared = 0;
    ClearLastDlogRecordLine();
    EXPECT_EQ(ProcessStarv2TaskErrorBatch(dev_, AIVECTOR_ERROR, errorInfo), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("valid_range_side=host"));
    EXPECT_FALSE(DlogRecordContains("valid_range_devid="));
    EXPECT_TRUE(DlogRecordContains("valid_range_is_shared=0"));

    g_validRangeSide = static_cast<uint32_t>(MEM_MAX_SIDE);
    ClearLastDlogRecordLine();
    EXPECT_EQ(ProcessStarv2TaskErrorBatch(dev_, AIVECTOR_ERROR, errorInfo), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("valid_range_side=invalid"));
    EXPECT_FALSE(DlogRecordContains("valid_range_devid="));
    EXPECT_EQ(g_queryPageFaultInfoCount, 2U);
    EXPECT_EQ(g_clearPageFaultInfoCount, 2U);
    g_validRangeSide = static_cast<uint32_t>(MEM_DEV_SIDE);
    g_validRangeIsShared = 1;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aicore_ras_mte_poison_with_device_time)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    SetDeviceTimeMock(dev_, 1000000, 1);
    faultEventFlag = 8;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aicore_ras_mte_poison_zero_device_time_skip)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 8;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aicore_ras_hw_l_with_device_time)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_HW_L_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    SetDeviceTimeMock(dev_, 1000000, 1);
    faultEventFlag = 4;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aicore_ras_link_error_with_device_time_hit)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_LINK_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    SetDeviceTimeMock(dev_, 1000000, 1);
    faultEventFlag = 10;
    ClearLastDlogRecordLine();
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::LINK_ERROR);
    // RAS 命中后 QueryRasFaultEvents 打印 RT_LOG_ERROR "RAS event detail"，验证 EZ2001 路径被触发
    EXPECT_TRUE(DlogRecordContains("RAS event detail")) << "RAS hit not detected in DlogRecord history";
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aicore_ras_s_error_not_trigger)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_S_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    SetDeviceTimeMock(dev_, 1000000, 1);
    faultEventFlag = 8;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

// D. AixLinkErrProc 改造验证
// AixLinkErrProc 等足500ms后单次查询,与原逻辑一致,不做时间窗口过滤
// faultEventFlag=8: 2个事件(HBM_ECC + UB_REMOTE_MEM_TIMEOUT),后者命中且不在黑名单
TEST_F(DavidTaskTest, aix_link_proc_hit_timeout_not_in_blacklist)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_LINK_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    faultEventFlag = 8; // UB_REMOTE_MEM_TIMEOUT not in blacklist
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::LINK_ERROR);
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aix_link_proc_not_hit_timeout)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_LINK_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    faultEventFlag = 4; // only HBM_ECC, no UB_REMOTE_MEM_TIMEOUT
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::AICORE_UNKNOWN_ERROR);
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aix_link_proc_hit_blacklist)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_LINK_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    faultEventFlag = 6; // UbBusError in g_ccuTimeoutEventIdBlkList
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::AICORE_UNKNOWN_ERROR);
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

// D2. RAS 降级与多 core 行为补充覆盖
// needReport=true 但 RAS 未命中（alarmRaisedTime 不在窗口内）→ 走 EZ9999 降级路径
TEST_F(DavidTaskTest, aicore_ras_mte_poison_ras_miss_ez9999_fallback)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    SetDeviceTimeMock(dev_, 1000000, 1);
    faultEventFlag = 8; // 事件 alarmRaisedTime=0，早于 baseTime
    ClearLastDlogRecordLine();
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    // RAS 未命中，不走 EZ2001，降级走 EZ9999（RT_LOG_CALL_MSG "AI Core Error"）
    EXPECT_FALSE(DlogRecordContains("RAS event detail")) << "RAS should not hit";
    EXPECT_TRUE(DlogRecordContains("AI Core Error")) << "EZ9999 fallback not triggered";
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

// 多 core 场景：所有 core 共享同一 rasFaultDesc，均走 EZ2001
TEST_F(DavidTaskTest, aicore_ras_multi_core_ez2001_all_cores)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_LINK_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 2U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    SetDeviceTimeMock(dev_, 1000000, 1);
    faultEventFlag = 10; // UB_REMOTE_MEM_TIMEOUT, alarmRaisedTime = deviceTime - 100，在窗口内
    ClearLastDlogRecordLine();
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    // RAS 命中后所有 core 均走 EZ2001（打印 "RAS event detail"）
    EXPECT_TRUE(DlogRecordContains("RAS event detail")) << "RAS should hit on all cores";
    // rasFaultDesc 不再被 clear，第二 core 同样走 EZ2001，不回退 EZ9999
    EXPECT_FALSE(DlogRecordContains("AI Core Error")) << "EZ9999 fallback should not be triggered";
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

// HW_L_ERROR 路径使用 windowAfterMs > 0（轮询等待未来事件），验证 RAS 命中 EZ2001
TEST_F(DavidTaskTest, aicore_ras_hw_l_with_device_time_hit)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_HW_L_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ResetRasFlowEnv(dev_);
    SetDeviceTimeMock(dev_, 1000000, 1);
    faultEventFlag = 11; // HBM_ECC_EVENT_ID, alarmRaisedTime = deviceTime，在 [t-window, t+window] 内
    ClearLastDlogRecordLine();
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    // HW_L 路径 windowAfterMs > 0 轮询，RAS 应命中 EZ2001
    EXPECT_TRUE(DlogRecordContains("RAS event detail")) << "RAS should hit on HW_L path";
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();
}

// E. AICore 错误日志正则解析看护（EZ9999 路径）
// 通过 log_stub.cc 的 DlogRecord stub 捕获渲染后的完整日志行，对日志行跑正则验证
// 真实走完 RT_LOG_CALL_MSG → RecordErrorLog → DlogRecord 整个调用链
// 仅看护 EZ9999 路径（RT_LOG_CALL_MSG），EZ2001 路径在 CFG_DEV_PLATFORM_PC 下为空宏无法拦截
// 当前 950 平台仅能触发 V200 路径（ProcessDavidStarsCoreErrorInfo），V100 路径（PrintCoreInfo）
// 需 V100 平台 fixture，当前 UT 不覆盖
//
// 正则对应原始 Python 正则的业务文本部分（DlogRecord stub 渲染后的日志含 [file:line]tid func: 前缀）：
//   device\((?P<dev_id>...)\),...core id is (?P<core_id>\d+),...error code = (?P<error_code>\S+),
//   .*?pc start:\s(?P<start_pc>\S+),\scurrent:\s(?P<current_pc>\S+),\s(?P<extra_info>.*?\.)
static const char* AICORE_LOG_REGEX_POSIX =
    "device\\(([a-zA-Z0-9 ,:]+)\\), [a-zA-Z0-9 ,]+, core id is ([0-9]+), +error code = ([^ ]+),"
    ".*pc start: ([^ ]+), current: ([^ ]+), (.+\\.)";

static void VerifyAicoreLogRegex(const std::string& logLine)
{
    regex_t re;
    ASSERT_EQ(regcomp(&re, AICORE_LOG_REGEX_POSIX, REG_EXTENDED), 0) << "regcomp failed";
    regmatch_t m[7];
    int ret = regexec(&re, logLine.c_str(), 7, m, 0);
    EXPECT_EQ(ret, 0) << "Log line does not match regex: " << logLine;
    regfree(&re);
    if (ret != 0) {
        return;
    }
    // 验证 6 个命名分组（dev_id/core_id/error_code/start_pc/current_pc/extra_info）非空
    for (int gid = 1; gid <= 6; ++gid) {
        EXPECT_NE(m[gid].rm_so, -1) << "Regex group " << gid << " not matched";
        if (m[gid].rm_so != -1) {
            EXPECT_LT(m[gid].rm_so, m[gid].rm_eo) << "Regex group " << gid << " is empty";
        }
    }
}

// V200 EZ9999: device_error_proc_c.cc ProcessDavidStarsCoreErrorInfo rasFaultDesc 空分支
// 触发方式：flag=AIX_S_ERROR 不触发 RAS 检测，走 EZ9999 路径
TEST_F(DavidTaskTest, AicoreLogFmtRegex_V200_EZ9999)
{
    DeviceErrorProc errorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_S_ERROR);
    errorInfo.u.coreErrorInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ClearLastDlogRecordLine();
    ResetRasFlowEnv(dev_);
    g_deviceCurrentTimeStub = 1000000;
    faultEventFlag = 8;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    g_deviceCurrentTimeStub = 0;
    faultEventFlag = 0;
    GlobalMockObject::verify();

    // 验证捕获到的日志行包含 V200 格式特征并匹配正则
    ASSERT_FALSE(g_lastDlogRecordLine.empty()) << "DlogRecord not called";
    EXPECT_NE(g_lastDlogRecordLine.find("device_error_proc_c.cc"), std::string::npos);
    EXPECT_NE(g_lastDlogRecordLine.find("core id is"), std::string::npos);
    EXPECT_NE(g_lastDlogRecordLine.find("sc error info"), std::string::npos);
    EXPECT_NE(g_lastDlogRecordLine.find("pc start:"), std::string::npos);
    VerifyAicoreLogRegex(g_lastDlogRecordLine);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_model_to_aicpu)
{
    TaskInfo task = {};
    rtDavidSqe_t sqe = {};
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    ModelToAicpuTaskInit(&task, 0, 1, RT_KERNEL_DEFAULT, 1);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicpuControlSqe.header.type, RT_DAVID_SQE_TYPE_AICPU_D);
    EXPECT_EQ(sqe.aicpuControlSqe.usrData.cmdType, static_cast<uint8_t>(TS_AICPU_MODEL_OPERATE));
    EXPECT_EQ(sqe.aicpuControlSqe.usrData.u.modelOperate.modelId, 0U);
    EXPECT_EQ(sqe.aicpuControlSqe.usrDataLen, 24U);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_aicpu_msg_version)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    AicpuMsgVersionTaskInit(&task);
    rtDavidSqe_t sqe = {};
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);

    EXPECT_EQ(sqe.aicpuControlSqe.header.type, RT_DAVID_SQE_TYPE_AICPU_D);
    EXPECT_EQ(sqe.aicpuControlSqe.usrData.cmdType, static_cast<uint8_t>(TS_AICPU_MSG_VERSION));
    EXPECT_EQ(sqe.aicpuControlSqe.usrData.u.msgVersion.magicNum, MAGIC_NUMBER_FOR_AICPU_MSG_VERSION);
    EXPECT_EQ(sqe.aicpuControlSqe.usrData.u.msgVersion.version, AICPU_MSG_VERSION_FOR_DAVID);
    EXPECT_EQ(sqe.aicpuControlSqe.usrDataLen, 12U);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_davinci)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);

    const void* stubFunc = (void*)0x02;
    const char* stubName = "abc";
    Kernel* kernel = NULL;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    program->kernelNames_ = {'a', 'b', 'c', 'd', '\0'};
    kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel->SetStub_(stubFunc);
    const rtError_t addRet = ((Runtime*)Runtime::Instance())->kernelTable_.Add(kernel);
    if (addRet != RT_ERROR_NONE) {
        delete kernel;
    }
    ASSERT_EQ(addRet, RT_ERROR_NONE);
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};

    Kernel* aicKernel1 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel1, aicKernel1->GetKernelAttrType(), 1, nullptr);
    delete aicKernel1;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    task.id = 0;
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->aicpuControlSqe.header.type, RT_DAVID_SQE_TYPE_AIC);
    Kernel* vecKernel1 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_VECTOR);
    AicTaskInit(&task, vecKernel1, vecKernel1->GetKernelAttrType(), 1, nullptr);
    delete vecKernel1;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AIVEC);
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->aicpuControlSqe.header.type, RT_DAVID_SQE_TYPE_AIV);
    Kernel* aicKernel2 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel2, aicKernel2->GetKernelAttrType(), 1, nullptr);
    delete aicKernel2;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    TaskUnInitProc(&task);
    EXPECT_EQ(((Runtime*)Runtime::Instance())->kernelTable_.RemoveAll(program), RT_ERROR_NONE);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, check_prefetch_cnt_on_construct_davidsqe_for_aic_mix_task)
{
    TaskInfo task = {};
    rtDavidSqe_t sqe;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);

    const void* stubFunc = (void*)0x02;
    const char* stubName = "abc";
    Kernel* kernel = NULL;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    program->kernelNames_ = {'a', 'b', 'c', 'd', '\0'};
    kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel->SetStub_(stubFunc);
    const rtError_t addRet = ((Runtime*)Runtime::Instance())->kernelTable_.Add(kernel);
    if (addRet != RT_ERROR_NONE) {
        delete kernel;
    }
    ASSERT_EQ(addRet, RT_ERROR_NONE);

    kernel->SetPrefetchCnt1_(0x2);
    kernel->SetPrefetchCnt2_(0x4);

    Kernel* aicKernel3 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel3, aicKernel3->GetKernelAttrType(), 1, nullptr);
    delete aicKernel3;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    task.id = 0;
    task.u.aicTaskInfo.kernel = kernel;
    kernel->SetMixType(MIX_AIC);
    stubProg.SetIsDcacheLockOp(true);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.header.type, RT_DAVID_SQE_TYPE_AIC);
    EXPECT_EQ(sqe.aicAivSqe.aicIcachePrefetchCnt, 0x2);

    Kernel* vecKernel2 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_VECTOR);
    AicTaskInit(&task, vecKernel2, vecKernel2->GetKernelAttrType(), 1, nullptr);
    delete vecKernel2;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AIVEC);
    kernel->SetMixType(MIX_AIV);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.header.type, RT_DAVID_SQE_TYPE_AIV);
    EXPECT_EQ(sqe.aicAivSqe.aivIcachePrefetchCnt, 0x2);

    Kernel* aicKernel4 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel4, aicKernel4->GetKernelAttrType(), 1, nullptr);
    delete aicKernel4;
    kernel->SetMixType(MIX_AIC_AIV_MAIN_AIC);
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.aicIcachePrefetchCnt, 0x2);
    EXPECT_EQ(sqe.aicAivSqe.aivIcachePrefetchCnt, 0x4);
    TaskUnInitProc(&task);
    EXPECT_EQ(((Runtime*)Runtime::Instance())->kernelTable_.RemoveAll(program), RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, check_prefetch_cnt_on_construct_davidsqe_for_aicaiv_nomix_task)
{
    TaskInfo task = {};
    rtDavidSqe_t sqe;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);

    const void* stubFunc = (void*)0x02;
    const char* stubName = "abc";
    Kernel* kernel = NULL;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    program->kernelNames_ = {'a', 'b', 'c', 'd', '\0'};
    kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel->SetStub_(stubFunc);
    const rtError_t addRet = ((Runtime*)Runtime::Instance())->kernelTable_.Add(kernel);
    if (addRet != RT_ERROR_NONE) {
        delete kernel;
    }
    ASSERT_EQ(addRet, RT_ERROR_NONE);

    kernel->SetPrefetchCnt1_(0x2);
    kernel->SetPrefetchCnt2_(0x4);

    Kernel* aicKernel5 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel5, aicKernel5->GetKernelAttrType(), 1, nullptr);
    delete aicKernel5;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    task.id = 0;
    task.u.aicTaskInfo.kernel = kernel;
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.header.type, RT_DAVID_SQE_TYPE_AIC);
    EXPECT_EQ(sqe.aicAivSqe.aicIcachePrefetchCnt, 0x2);

    Kernel* vecKernel3 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_VECTOR);
    AicTaskInit(&task, vecKernel3, vecKernel3->GetKernelAttrType(), 1, nullptr);
    delete vecKernel3;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AIVEC);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.header.type, RT_DAVID_SQE_TYPE_AIV);
    EXPECT_EQ(sqe.aicAivSqe.aivIcachePrefetchCnt, 0x2);
    Runtime* runtime = (Runtime*)Runtime::Instance();
    const bool biuperfProfFlag = runtime->GetBiuperfProfFlag();
    const bool l2CacheProfFlag = runtime->GetL2CacheProfFlag();
    runtime->SetBiuperfProfFlag(true);
    runtime->SetL2CacheProfFlag(true);
    Kernel* vecKernel4 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_VECTOR);
    AicTaskInit(&task, vecKernel4, vecKernel4->GetKernelAttrType(), 1, nullptr);
    delete vecKernel4;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AIVEC);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    TaskUnInitProc(&task);
    runtime->SetBiuperfProfFlag(biuperfProfFlag);
    runtime->SetL2CacheProfFlag(l2CacheProfFlag);
    EXPECT_EQ(((Runtime*)Runtime::Instance())->kernelTable_.RemoveAll(program), RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, config_schem_mode_on_construct_davidsqe_for_aic_mix_task)
{
    TaskInfo task = {};
    TaskCfg taskcfg = {};
    rtDavidSqe_t sqe;
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);

    const void* stubFunc = (void*)0x02;
    const char* stubName = "abc";
    Kernel* kernel = NULL;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    program->kernelNames_ = {'a', 'b', 'c', 'd', '\0'};
    kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel->SetStub_(stubFunc);
    const rtError_t addRet = ((Runtime*)Runtime::Instance())->kernelTable_.Add(kernel);
    if (addRet != RT_ERROR_NONE) {
        delete kernel;
    }
    ASSERT_EQ(addRet, RT_ERROR_NONE);

    Kernel* aicKernel6 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, aicKernel6, aicKernel6->GetKernelAttrType(), 1, nullptr);
    delete aicKernel6;
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    task.id = 0;
    task.u.aicTaskInfo.kernel = kernel;
    kernel->SetMixType(MIX_AIC);
    stubProg.SetIsDcacheLockOp(true);

    // 优先级配置校验1:cfg schemMode>算子.o
    kernel->SetSchedMode(RT_SCHEM_MODE_BATCH);
    taskcfg.isBaseValid = 1;
    taskcfg.base.schemMode = RT_SCHEM_MODE_NORMAL;
    AicTaskInit(&task, kernel, kernel->GetKernelAttrType(), 10, &taskcfg, false);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.schem, RT_SCHEM_MODE_NORMAL);
    // 优先级配置校验2
    kernel->SetSchedMode(RT_SCHEM_MODE_BATCH);
    AicTaskInit(&task, kernel, kernel->GetKernelAttrType(), 10, nullptr, false);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.schem, RT_SCHEM_MODE_BATCH);
    // AIV场景优先级配置
    kernel->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_VECTOR);
    AicTaskInit(&task, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AIVEC);
    kernel->SetMixType(MIX_AIV);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.schem, RT_SCHEM_MODE_BATCH);
    // MIX_MAIN_AIC场景优先级配置
    kernel->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&task, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    kernel->SetMixType(MIX_AIC_AIV_MAIN_AIC);
    EXPECT_EQ(task.type, TS_TASK_TYPE_KERNEL_AICORE);
    ToConstructSqe(&task, static_cast<void*>(&sqe), sqeInfo);
    EXPECT_EQ(sqe.aicAivSqe.schem, RT_SCHEM_MODE_BATCH);
    TaskUnInitProc(&task);
    EXPECT_EQ(((Runtime*)Runtime::Instance())->kernelTable_.RemoveAll(program), RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_memcpy_async)
{
    void* src = nullptr;
    uint64_t count = 40U;
    TaskInfo task = {};
    task.id = 0;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    InitByStream(&task, stream_);
    MemcpyAsyncD2HTaskInit(&task, src, count, 2U, 3U);
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_ASYNCDMA);

    MemcpyAsyncTaskInfo* const memcpyAsyncTaskInfo = &(task.u.memcpyAsyncTaskInfo);
    memcpyAsyncTaskInfo->copyType = RT_MEMCPY_ADDR_D2D_SDMA;
    memcpyAsyncTaskInfo->d2dOffsetFlag = true;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    TaskUnInitProc(&task);
    EXPECT_EQ(sqe->memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_SDMA);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, construct_davidsqe_for_build_multiple_task)
{
    UmaArgLoader* loader = new UmaArgLoader(dev_);
    MOCKER_CPP(&Stream::CheckASyncRecycle).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(loader, &UmaArgLoader::LoadCpuKernelArgs).stubs().will(returnValue(0));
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

    TaskInfo taskInfo = {};
    TaskInfo* task = &taskInfo;
    EXPECT_NE(task, nullptr);
    taskInfo.id = 0;

    Runtime* rt = (Runtime*)Runtime::Instance();

    rtDavidSqe_t sqe[2];
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(task, stream_);
    DavinciMultipleTaskInit(task, &multipleTaskInfo, 0U);

    const uint32_t taskNum = GetSendSqeNum(task);
    task->sqeNum = static_cast<uint8_t>(taskNum);
    ToConstructSqe(task, static_cast<void*>(sqe), sqeInfo);
    SetExpectedTaskReportNum(task, taskNum);
    EXPECT_EQ(taskNum, 2);
    EXPECT_EQ(task->pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 2U);
    TaskUnInitProc(task);

    rtFree(devPtr);
    dev_->GetTaskFactory()->Recycle(task);
    delete loader;
}

TEST_F(DavidTaskTest, construct_davidsqe_for_memcpy_async_pciedma)
{
    void* src = nullptr;
    uint64_t count = 40U;
    TaskInfo task = {};
    Driver* drv;
    drv = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL((NpuDriver*)(drv), &NpuDriver::GetRunMode)
        .stubs()
        .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    MemcpyAsyncD2HTaskInit(&task, src, count, 2U, 3U);
    MemcpyAsyncTaskInfo* const memcpyAsyncTaskInfo = &(task.u.memcpyAsyncTaskInfo);
    memcpyAsyncTaskInfo->copyType = RT_MEMCPY_DIR_H2D;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);

    memcpyAsyncTaskInfo->dmaKernelConvertFlag = true;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->pcieDmaSqe.header.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    TaskUnInitProc(&task);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, CCU_SET_RESULT)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtCcuTaskInfo_t info = {0};
    info.argSize = RT_CCU_SQE_ARGS_LEN;
    (void)CcuLaunchTaskInit(&task, &info);

    rtCqReport_t cqe = {0};
    cqe.errorType = 1U;
    SetStarsResult(&task, cqe);
    cqe.errorCode = 0x101U;
    SetStarsResult(&task, cqe);
    EXPECT_EQ(task.errorCode, TS_ERROR_TASK_EXCEPTION);
}

TEST_F(DavidTaskTest, docomplete_ccu_launch)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtCcuTaskInfo_t info = {0};
    info.argSize = RT_CCU_SQE_ARGS_LEN;
    (void)CcuLaunchTaskInit(&task, &info);

    task.errorCode = 0x1;
    task.u.ccuLaunchTask.errInfo.err = 0x101;
    Complete(&task, 0);
    EXPECT_EQ(task.u.ccuLaunchTask.errInfo.err, 0);
}

TEST_F(DavidTaskTest, construct_ccu_launch_0)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtCcuTaskInfo_t info = {0};
    info.argSize = RT_CCU_SQE_ARGS_LEN;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(2 * sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    (void)CcuLaunchTaskInit(&task, &info);
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->ccuSqe.header.type, RT_DAVID_SQE_TYPE_CCU);
    uint32_t errorcode = 10;
    SetResult(&task, (const uint32_t*)&errorcode, 1);
    free(sqe);
}

TEST_F(DavidTaskTest, construct_davidsqe_notify_subtype)
{
    const char_t* res1 = GetNotifySubType(11);
    EXPECT_EQ(strcmp(res1, "unknown"), 0);

    const char_t* res2 = GetNotifySubType(0);
    EXPECT_EQ(strcmp(res2, "single notify record"), 0);

    const char_t* res3 = GetNotifySubType(10);
    EXPECT_EQ(strcmp(res3, "model serial sched notify wait"), 0);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_notify)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t value = 0U;
    void* addr = &value;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    CountNotifyWaitInfo cntNtfyInfo = {};
    NotifyWaitTaskInit(&task, 0, 1, &cntNtfyInfo, nullptr, false);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_WAIT);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, construct_ccu_launch)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtCcuTaskInfo_t info = {0};
    info.argSize = RT_CCU_SQE_ARGS_LEN;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(2 * sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    (void)CcuLaunchTaskInit(&task, &info);
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->ccuSqe.header.type, RT_DAVID_SQE_TYPE_CCU);
    uint32_t errorcode = 10;
    SetResult(&task, (const uint32_t*)&errorcode, 1);
    free(sqe);
}

TEST_F(DavidTaskTest, construct_davidsqe_for_memcpy_async_ptr)
{
    void* src = nullptr;
    uint64_t count = 40U;
    TaskInfo task = {};

    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    MemcpyAsyncD2HTaskInit(&task, src, count, 2U, 3U);
    MemcpyAsyncTaskInfo* const memcpyAsyncTaskInfo = &(task.u.memcpyAsyncTaskInfo);
    memcpyAsyncTaskInfo->copyType = RT_MEMCPY_ADDR_D2D_SDMA;
    memcpyAsyncTaskInfo->copyKind = RT_MEMCPY_RESERVED;

    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->memcpyAsyncPtrSqe.header.type, RT_DAVID_SQE_TYPE_SDMA);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    TaskUnInitProc(&task);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, construct_davidsqe_for_write_value_ptr)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t value = 0U;
    void* addr = &value;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    (void)WriteValuePtrTaskInit(&task, nullptr, addr, TASK_WR_CQE_DEFAULT);
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    (void)WriteValuePtrTaskInit(&task, nullptr, addr, TASK_WR_CQE_NEVER);
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    (void)WriteValuePtrTaskInit(&task, nullptr, addr, TASK_WR_CQE_ALWAYS);
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);

    EXPECT_EQ(sqe->writeValueSqe.header.type, RT_DAVID_SQE_TYPE_WRITE_VALUE);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    TaskUnInitProc(&task);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, construct_davidsqe_for_notify_1)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t value = 0U;
    void* addr = &value;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    CountNotifyWaitInfo cntNtfyInfo = {};
    NotifyWaitTaskInit(&task, 0, 1, &cntNtfyInfo, nullptr, false);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_WAIT);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, construct_davidsqe_for_event)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t value = 0U;
    void* addr = &value;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    DavidEvent* evt = new (std::nothrow) DavidEvent(dev_, 0x1, nullptr, false);
    DavidEventRecordTaskInit(&task, evt, evt->EventId_());
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);

    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_RECORD);
    DavidEventRecordTaskInit(&task, evt, evt->EventId_());
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_RECORD);
    DavidEventRecordTaskInit(&task, evt, evt->EventId_());
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_RECORD);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
    delete evt;
}

class DavidApiTest : public testing::Test {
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
        g_disableThread = rtInstance->GetDisableThread();
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        (void)rtSetDevice(0);
        (void)rtSetTSDevice(1);
        MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtDeviceReset(0);
        rtInstance->SetDisableThread(g_disableThread);
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
    }
    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(DavidApiTest, test_some_invalid_input_for_device_api_in_david)
{
    rtError_t error;
    rtStream_t stream;
    int32_t num = 0;
    EXPECT_EQ(rtStreamCreateWithFlags(&stream, 0, RT_STREAM_ACSQ_LOCK), ACL_RT_SUCCESS);

    error = rtGetDevice(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetVisibleDeviceIdByLogicDeviceId(0U, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetPriCtxByDeviceId(0, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCtxGetDevice(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetIsHeterogenous(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetSocVersion(NULL, 32);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    char_t version[50U] = {};
    error = rtGetSocVersion(version, 0U);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtSetSocVersion(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetDeviceSatStatus(NULL, 64, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtGetDeviceSatStatus(NULL, 8, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtDeviceStatusQuery(0U, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetDevMsg(RT_GET_DEV_ERROR_MSG, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetDeviceCapability(0, 0, 0, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    void* devArgsAddr = nullptr;
    void* argsHandle = nullptr;
    error = rtGetDevArgsAddr(nullptr, &argsInfo, &devArgsAddr, &argsHandle);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    EXPECT_EQ(rtStreamDestroy(stream), ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, test_some_invalid_input_for_context_api_in_david)
{
    rtError_t error;
    rtStream_t stream;
    int32_t num = 0;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);

    error = rtCtxCreate(NULL, 0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCtxDestroy(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCtxSetCurrent(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCtxGetCurrent(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCtxSetSysParamOpt(SYS_OPT_RESERVED, 1);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int64_t val;
    error = rtCtxGetSysParamOpt(SYS_OPT_RESERVED, &val);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtCtxGetOverflowAddr(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, base_task_ubdma_doorbell)
{
    TaskInfo task = {};

    rtStream_t stream = NULL;
    rtError_t error;
    rtUbDbInfo_t dbInfo;
    dbInfo.dbNum = 2;
    dbInfo.info[0].dieId = 0;
    dbInfo.info[0].functionId = 1;
    dbInfo.info[0].jettyId = 10;
    dbInfo.info[0].piValue = 20;
    dbInfo.info[1].dieId = 1;
    dbInfo.info[1].functionId = 2;
    dbInfo.info[1].jettyId = 12;
    dbInfo.info[1].piValue = 30;
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    InitByStream(&task, streamObj);
    task.id = 0;
    UbDbSendTaskInit(&task, &dbInfo, 0);
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = streamObj->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    streamObj->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(newSqAddr + (pos << SHIFT_SIX_SIZE));
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    TaskSqeInfo sqeInfoAddr = {newSqAddr, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    Complete(&task, 0);
    streamObj->SetSqBaseAddr(oldSqAddr);
    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(sqe);
    sqe = nullptr;
}

void TaskFailCallBackForDoorBell(rtExceptionInfo_t* exceptionInfo)
{
    // TS_ERROR_TASK_EXCEPTION -> RT_ERROR_TSFW_TASK_EXCEPTION -> ACL_ERROR_RT_TS_ERROR
    EXPECT_EQ(exceptionInfo->retcode, ACL_ERROR_RT_TS_ERROR);
    EXPECT_EQ(exceptionInfo->expandInfo.type, RT_EXCEPTION_UB);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.ubType, RT_UB_TYPE_DOORBELL);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.ubNum, 2);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[0].dieId, 0);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[0].functionId, 1);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[0].jettyId, 10);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[0].piValue, 20);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[1].dieId, 1);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[1].functionId, 2);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[1].jettyId, 12);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[1].piValue, 30);
}

TEST_F(DavidTaskTest, base_task_ubdma_doorbell_DoCompleteSuccess)
{
    rtError_t error;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    error = rtRegTaskFailCallbackByModule("taskFailCallBackForDoorBell", TaskFailCallBackForDoorBell);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo task = {};
    rtUbDbInfo_t dbInfo;
    dbInfo.dbNum = 2;
    dbInfo.info[0].dieId = 0;
    dbInfo.info[0].functionId = 1;
    dbInfo.info[0].jettyId = 10;
    dbInfo.info[0].piValue = 20;
    dbInfo.info[1].dieId = 1;
    dbInfo.info[1].functionId = 2;
    dbInfo.info[1].jettyId = 12;
    dbInfo.info[1].piValue = 30;
    InitByStream(&task, stream);
    UbDbSendTaskInit(&task, &dbInfo, 0);

    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&task, cqe);
    Complete(&task, 0);

    rtStreamDestroy(streamHandle);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtRegTaskFailCallbackByModule("taskFailCallBackForDoorBell", nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

void TaskFailCallBackForFusionKernelTask32B(rtExceptionInfo_t* exceptionInfo)
{
    EXPECT_EQ(exceptionInfo->expandInfo.u.fusionInfo.u.aicoreCcuInfo.ccuDetailMsg.ccuMissionNum, 8U);
    EXPECT_EQ(exceptionInfo->expandInfo.type, RT_EXCEPTION_FUSION);
    EXPECT_EQ(exceptionInfo->expandInfo.u.fusionInfo.type, RT_FUSION_AICORE_CCU);
    for (uint32_t idx = 0U; idx < exceptionInfo->expandInfo.u.fusionInfo.u.aicoreCcuInfo.ccuDetailMsg.ccuMissionNum;
         idx++) {
        rtFusionAICoreCCUExDetailInfo_t info = exceptionInfo->expandInfo.u.fusionInfo.u.aicoreCcuInfo;
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].dieId, (idx % 2U));
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].instrId, idx + 2U);
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].missionId, idx);
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].args[0], 0xFFFFFFFFFFFFFFFF);
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].args[1], 0U);
    }
}

TEST_F(DavidTaskTest, aic_aiv_aicpu_subtask_dev_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicpuError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aivError = 1U;
    errorInfo.u.fusionKernelErrorInfo.u.aicpuInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.info[0].suError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.info[0].vecError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.info[0].mteError[0] = 1U;
    errorInfo.u.fusionKernelErrorInfo.aivInfo.comm.coreNum = 1U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    task.errorCode = 0x1U;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(nullptr, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, ccu_task_dev_error_proc_for_fusion_32B)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.ccuError = 1U;
    errorInfo.u.fusionKernelErrorInfo.u.ccuInfo.comm.coreNum = 4U;
    rtError_t ret =
        rtRegTaskFailCallbackByModule("TaskFailCallBackForFusionKernelTask32B", TaskFailCallBackForFusionKernelTask32B);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    task.errorCode = 0x1U;
    task.u.fusionKernelTask.ccuSqeNum = 8U;
    task.u.fusionKernelTask.ccuArgSize = 1U;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    rtDavidSqe_t* sqe = const_cast<rtDavidSqe_t*>(errorInfo.u.fusionKernelErrorInfo.u.ccuInfo.davidSqe);
    RtDavidStarsCcuSqe32B* ccuSqe = reinterpret_cast<RtDavidStarsCcuSqe32B*>(sqe);
    for (uint8_t idx = 0U; idx < task.u.fusionKernelTask.ccuSqeNum; idx++) {
        ccuSqe[idx].resv.ccuResvDesc1.dieId = (idx % 2U);
        ccuSqe[idx].instStartId = idx + 2U;
        ccuSqe[idx].resv.ccuResvDesc1.missionId = idx;
        ccuSqe[idx].usrData[0U] = 0xFFFFFFFF;
        ccuSqe[idx].usrData[1U] = 0xFFFFFFFF;
    }

    ret = ProcessDavidStarsFusionKernelErrorInfo(nullptr, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtRegTaskFailCallbackByModule("TaskFailCallBackForFusionKernelTask32B", nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

void TaskFailCallBackForFusionKernelTask128B(rtExceptionInfo_t* exceptionInfo)
{
    EXPECT_EQ(exceptionInfo->expandInfo.u.fusionInfo.u.aicoreCcuInfo.ccuDetailMsg.ccuMissionNum, 2U);
    EXPECT_EQ(exceptionInfo->expandInfo.type, RT_EXCEPTION_FUSION);
    EXPECT_EQ(exceptionInfo->expandInfo.u.fusionInfo.type, RT_FUSION_AICORE_CCU);
    for (uint32_t idx = 0U; idx < exceptionInfo->expandInfo.u.fusionInfo.u.aicoreCcuInfo.ccuDetailMsg.ccuMissionNum;
         idx++) {
        rtFusionAICoreCCUExDetailInfo_t info = exceptionInfo->expandInfo.u.fusionInfo.u.aicoreCcuInfo;
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].dieId, (idx % 2U));
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].instrId, idx + 2U);
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].missionId, idx + 4U);
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].args[0], 0xFFFFFFFFFFFFFFFF);
        EXPECT_EQ(info.ccuDetailMsg.missionInfo[idx].args[1], 0U);
    }
}

TEST_F(DavidTaskTest, ccu_task_dev_error_proc_for_fusion_128B)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.ccuError = 1U;
    errorInfo.u.fusionKernelErrorInfo.u.ccuInfo.comm.coreNum = 2U;
    rtError_t ret = rtRegTaskFailCallbackByModule(
        "TaskFailCallBackForFusionKernelTask128B", TaskFailCallBackForFusionKernelTask128B);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    task.errorCode = 0x1U;
    task.u.fusionKernelTask.ccuSqeNum = 2U;
    task.u.fusionKernelTask.ccuArgSize = 13U;
    task.u.fusionKernelTask.aicPart.inputArgsSize.infoAddr = &val;
    task.u.fusionKernelTask.args = &val;
    task.u.fusionKernelTask.argsSize = 0x100U;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    rtDavidSqe_t* sqe = const_cast<rtDavidSqe_t*>(errorInfo.u.fusionKernelErrorInfo.u.ccuInfo.davidSqe);
    RtDavidStarsCcuSqe* ccuSqe = reinterpret_cast<RtDavidStarsCcuSqe*>(sqe);
    for (uint8_t idx = 0U, num = 0U; num < task.u.fusionKernelTask.ccuSqeNum; num++, idx += 2U) {
        ccuSqe[idx].resv.ccuResvDesc1.dieId = (num % 2U);
        ccuSqe[idx].instStartId = num + 2U;
        ccuSqe[idx].resv.ccuResvDesc1.missionId = num + 4U;
        ccuSqe[idx].usrData[0U] = 0xFFFFFFFF;
        ccuSqe[idx].usrData[1U] = 0xFFFFFFFF;
    }

    ret = ProcessDavidStarsFusionKernelErrorInfo(nullptr, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtRegTaskFailCallbackByModule("TaskFailCallBackForFusionKernelTask128B", nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, TaskFailCallBackForFusionKernelTask_KernelNameAllocAndFree)
{
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    const std::string testKernelName = "test_kernel";
    uint32_t nameOffset = program.AppendKernelName(testKernelName.c_str());
    EXPECT_EQ(nameOffset, 0U);

    Kernel kernel(testKernelName.c_str(), 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    kernel.SetNameOffset(nameOffset);

    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.stream = stream_;
    taskInfo.u.fusionKernelTask.aicPart.kernel = &kernel;

    MOCKER(TaskFailCallBackNotify).stubs();

    EXPECT_NO_THROW(TaskFailCallBackForFusionKernelTask(&taskInfo, dev_->Id_(), nullptr, RT_FUSION_AICORE_CCU));

    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, TaskFailCallBackForFusionKernelTask_NullKernelNameNoFree)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.stream = stream_;
    taskInfo.u.fusionKernelTask.aicPart.kernel = nullptr;

    MOCKER(TaskFailCallBackNotify).stubs();

    EXPECT_NO_THROW(TaskFailCallBackForFusionKernelTask(&taskInfo, dev_->Id_(), nullptr, RT_FUSION_AICORE_CCU));

    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, aic_task_dev_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_ERROR_NA);
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x400U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aic_task_hw_r_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x400U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

extern int32_t faultEventFlag;
TEST_F(DavidTaskTest, aic_task_hw_l_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_HW_L_ERROR);
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x400U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    // hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType1 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType1, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // not hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 1;
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType2 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType2, DeviceFaultType::AICORE_HW_L_ERROR);

    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aic_task_sw_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_S_ERROR);
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x400U;

    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    // hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType1 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType1, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // not hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 1;
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    faultEventFlag = 0;
    const DeviceFaultType faultType2 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType2, DeviceFaultType::AICORE_SW_ERROR);

    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aic_task_link_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_LINK_ERROR);
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x400U;

    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    // get faultEvent fail
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 2;
    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType1 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType1, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 6;
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType2 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType2, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // not hit blklist but not hit rasCode
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 1;
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType3 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType3, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // not hit blklist and hit whitelist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 8;
    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType4 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType4, DeviceFaultType::LINK_ERROR);

    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aic_task_sw_error_proc1_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_S_ERROR);
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x800U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aic_task_sw_rror_proc1_for_fusion_search_kernel)
{
    const void* stubFunc = (void*)0x02;
    const char* stubName = "abc";
    Kernel* kernel = NULL;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    program->kernelNames_ = {'a', 'b', 'c', 'd', '\0'};
    kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel->SetStub_(stubFunc);

    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aicError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aicInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_S_ERROR);
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x800U;

    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    task.u.aicTaskInfo.kernel = nullptr;
    task.u.aicTaskInfo.progHandle = program;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&task));
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);

    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
    delete kernel;
}

TEST_F(DavidTaskTest, aiv_task_dev_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aivError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aivInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aivInfo.comm.flag = 1U;
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x400U;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, wait_timeout_for_notify)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.timeoutErrorInfo.waitType = 7U;
    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_NOTIFY_WAIT;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    rtError_t ret = ProcessDavidStarsWaitTimeoutErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, wait_timeout_for_null)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.timeoutErrorInfo.waitType = 7U;

    rtError_t ret = ProcessDavidStarsWaitTimeoutErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, null_task_dev_error_proc_for_fusion)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.fusionKernelErrorInfo.aivError = 1U;
    errorInfo.u.fusionKernelErrorInfo.aivInfo.comm.coreNum = 1U;
    errorInfo.u.fusionKernelErrorInfo.aivInfo.comm.flag = 1U;
    errorInfo.u.fusionKernelErrorInfo.cqeStatus = 0x400U;

    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, AiCoreSyncMismatchInfoIsEmptyWhenCheckDisabled)
{
    AiCoreTaskSyncCheckStateGuard syncCheckGuard(dev_, false);
    DavidOneCoreErrorInfo coreErrorInfo = {};
    coreErrorInfo.aicoreSyncSetWait = 1ULL;
    coreErrorInfo.aicoreSyncCrossCore = 1U;

    EXPECT_TRUE(GetAiCoreSyncMismatchInfo(coreErrorInfo, dev_).empty());
}

TEST_F(DavidTaskTest, AiCoreSyncMismatchInfoIsEmptyWithoutMismatch)
{
    AiCoreTaskSyncCheckStateGuard syncCheckGuard(dev_, true);
    DavidOneCoreErrorInfo coreErrorInfo = {};

    EXPECT_TRUE(GetAiCoreSyncMismatchInfo(coreErrorInfo, dev_).empty());
}

TEST_F(DavidTaskTest, AiCoreSyncMismatchInfoIncludesInvalidRegister)
{
    AiCoreTaskSyncCheckStateGuard syncCheckGuard(dev_, true);
    DavidOneCoreErrorInfo coreErrorInfo = {};
    coreErrorInfo.aicoreSyncSetWait = 0x12ULL;
    coreErrorInfo.aicoreSyncSetWaitReg = 7U;

    EXPECT_EQ(
        GetAiCoreSyncMismatchInfo(coreErrorInfo, dev_),
        "AI Core synchronization mismatch: invalid set/wait source register index, register_index=7, "
        "set_wait_value=0x12");
}

TEST_F(DavidTaskTest, AiCoreSyncMismatchDetailsAreIncludedInDavidLog)
{
    AiCoreTaskSyncCheckStateGuard syncCheckGuard(dev_, true);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
    errorInfo.u.davidCoreErrorInfo.comm.coreNum = 2U;
    errorInfo.u.davidCoreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_ERROR_NA);
    errorInfo.u.davidCoreErrorInfo.info[0U].subErrType = 4U;
    errorInfo.u.davidCoreErrorInfo.info[0U].aicoreSyncSetWait = 1ULL << 16U;
    errorInfo.u.davidCoreErrorInfo.info[0U].aicoreSyncSetWaitReg = 0U;
    errorInfo.u.davidCoreErrorInfo.info[1U].subErrType = 5U;
    errorInfo.u.davidCoreErrorInfo.info[1U].aicoreSyncCrossCore = 0x5U;

    ClearLastDlogRecordLine();
    EXPECT_EQ(ProcessDavidStarsCoreErrorInfo(&errorInfo, 0U, dev_, nullptr), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("AI Core synchronization mismatch: set/wait residue from scalar pipe to mte4 pipe"));
    EXPECT_TRUE(DlogRecordContains("AI Core cross-core synchronization mismatch: residue_bitmap=0x5"));
    EXPECT_FALSE(DlogRecordContains("subErrStr:"));
}

TEST_F(DavidTaskTest, aicore_task_dev_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_ERROR_NA);
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_sw_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_S_ERROR);
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    // not hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType1 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType1, DeviceFaultType::AICORE_UNKNOWN_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);

    // not hit blklist
    faultEventFlag = 1;
    ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType2 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType2, DeviceFaultType::AICORE_SW_ERROR);

    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_hw_l_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_HW_L_ERROR);
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    // hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    const DeviceFaultType faultType1 = dev_->GetDeviceFaultType();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(faultType1, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // not hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 1;
    ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    const DeviceFaultType faultType2 = dev_->GetDeviceFaultType();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(faultType2, DeviceFaultType::AICORE_HW_L_ERROR);

    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aic_task_link_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_LINK_ERROR);
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    // get faultEvent fail
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 2;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);

    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType1 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType1, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // hit blklist
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 6;
    ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType2 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType2, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // not hit blklist but not hit rasCode
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 1;
    ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType3 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType3, DeviceFaultType::AICORE_UNKNOWN_ERROR);

    // not hit blklist and hit rasCode
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    faultEventFlag = 8;
    ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType4 = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType4, DeviceFaultType::LINK_ERROR);

    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_hw_r_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_hw_r_error_in_black_list_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    dev_->SetDeviceRas(true);
    faultEventFlag = 5;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::AICORE_UNKNOWN_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_hw_r_error_hbm_uce_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    dev_->SetDeviceRas(true);
    faultEventFlag = 4;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::HBM_UCE_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_hw_r_error_not_support_get_fault_event)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    dev_->SetDeviceRas(true);
    faultEventFlag = 2;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::AICORE_UNKNOWN_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_hw_r_error_l2_buffer_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    TaskInfo task = {};
    uint32_t val = 0x100U;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    dev_->SetDeviceRas(true);
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::L2_BUFFER_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_task_hw_r_error_mte_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.coreErrorInfo.comm.flag = static_cast<uint8_t>(AixErrClass::AIX_MTE_POISON_ERROR);
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    dev_->SetDeviceRas(true);
    faultEventFlag = 1;
    rtError_t ret = ProcessDavidStarsCoreErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::HBM_UCE_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, ProcessStarsSdmaErrorInfoNotSupportRas)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_NOT_SUPPORT;
    RawDevice device(0);
    dev_->SetDeviceRas(true);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    faultEventFlag = 1;
    rtError_t ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    Runtime::Instance()->hbmRasProcFlag_ = HBM_RAS_WORKING;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::HBM_UCE_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, ProcessStarsSdmaErrorInfoSupportRasAndHbmUceError)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    RawDevice device(0);
    dev_->SetDeviceRas(true);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    faultEventFlag = 4;
    rtError_t ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::HBM_UCE_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, ProcessStarsSdmaErrorInfoSupportRasAndHbmUceBlacklistError)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    RawDevice device(0);
    dev_->SetDeviceRas(true);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    faultEventFlag = 5;
    rtError_t ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::NO_ERROR); // if hit the blacklist， do nothing.
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, ProcessStarsSdmaErrorInfoSupportRasAndNotSupportGetFaultEvent)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    RawDevice device(0);
    dev_->SetDeviceRas(true);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    faultEventFlag = 2;
    rtError_t ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, ProcessStarsSdmaErrorInfoSupportRasAndL2BufferError)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    RawDevice device(0);
    dev_->SetDeviceRas(true);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    rtError_t ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::L2_BUFFER_ERROR);
    dev_->SetDeviceFaultType(DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, ProcessStarsSdmaErrorInfoSupportRasAndNoRas)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    RawDevice device(0);
    dev_->SetDeviceRas(false);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    faultEventFlag = 5;
    rtError_t ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const DeviceFaultType faultType = dev_->GetDeviceFaultType();
    EXPECT_EQ(faultType, DeviceFaultType::NO_ERROR);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, IsFaultEventOccurAndIsHitBlacklistIsNull)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    rtDmsFaultEvent* faultEventInfo = nullptr;
    const std::map<uint32_t, std::string> eventIdBlkList;
    uint32_t hbmUceEventId = 0x80e01801U;
    bool res = IsFaultEventOccur(hbmUceEventId, faultEventInfo, 0);
    EXPECT_EQ(res, false);
    res = IsHitBlacklist(faultEventInfo, 0, eventIdBlkList);
    EXPECT_EQ(res, false);
    delete errorProc;
}

TEST_F(DavidTaskTest, ProcessStarsSdmaErrorInfo03)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));
    dev_->SetDeviceRas(false);
    errorInfo.u.sdmaErrorInfo.comm.type = SDMA_ERROR;
    errorInfo.u.sdmaErrorInfo.comm.coreNum = 1;
    errorInfo.u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_DDRC_ERROR;
    faultEventFlag = 1;
    rtError_t ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    faultEventFlag = 2;
    ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    faultEventFlag = 3;
    ret = ProcessStarsSdmaErrorInfo(&errorInfo, 0, dev_, nullptr);
    faultEventFlag = 0;
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, aicore_timeout_task_dev_error_proc)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);

    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.starsV2CoreTimeoutDfxInfo.comm.chipId = 1;
    errorInfo.u.starsV2CoreTimeoutDfxInfo.comm.dieId = 0;
    errorInfo.u.starsV2CoreTimeoutDfxInfo.comm.streamId = 6;
    errorInfo.u.starsV2CoreTimeoutDfxInfo.comm.taskId = 6;
    errorInfo.u.starsV2CoreTimeoutDfxInfo.comm.coreNum = 5;

    for (uint16_t i = 0; i < 5; i++) {
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].currentPc = 0x3000 + i;
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].coreId = 30 + i;
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].subError = 0 + i;
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].coreType = 0;
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].streamId = 8;
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].sqHead = 8;
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].taskSn = 300 + i;
        errorInfo.u.starsV2CoreTimeoutDfxInfo.coreInfo[i].sqId = 0;
    }

    const uint64_t errorNumber = 11ULL;
    rtError_t error = ProcessStarsV2CoreTimeoutDfxInfo(nullptr, errorNumber, device, errorProc);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    error = ProcessStarsV2CoreTimeoutDfxInfo(&errorInfo, errorNumber, device, errorProc);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

void TaskFailCallBackForCcuTaskStub(rtExceptionInfo_t* exceptionInfo)
{
    EXPECT_EQ(exceptionInfo->expandInfo.u.ccuInfo.ccuMissionNum, 1U);
    EXPECT_EQ(exceptionInfo->expandInfo.type, RT_EXCEPTION_CCU);
    for (uint32_t idx = 0U; idx < exceptionInfo->expandInfo.u.ccuInfo.ccuMissionNum; idx++) {
        EXPECT_EQ(exceptionInfo->expandInfo.u.ccuInfo.missionInfo[idx].dieId, 1U);
        EXPECT_EQ(exceptionInfo->expandInfo.u.ccuInfo.missionInfo[idx].instrId, 2U);
        EXPECT_EQ(exceptionInfo->expandInfo.u.ccuInfo.missionInfo[idx].missionId, 4U);
    }
    for (uint8_t idx = 0U; idx < 5; idx++) {
        EXPECT_EQ(exceptionInfo->expandInfo.u.ccuInfo.missionInfo[0U].args[idx], 0xFFFFFFFFFFFFFFFF);
    }
    for (uint8_t idx = 5U; idx < 13U; idx++) {
        EXPECT_EQ(exceptionInfo->expandInfo.u.ccuInfo.missionInfo[0U].args[idx], 0U);
    }
}

TEST_F(DavidTaskTest, ccu_task_dev_error_proc)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.ccuErrorInfo.comm.coreNum = 1U;
    rtError_t ret = rtRegTaskFailCallbackByModule("TaskFailCallBackForCcuTask", TaskFailCallBackForCcuTaskStub);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo task = {};
    task.errorCode = 0x1U;
    task.type = TS_TASK_TYPE_CCU_LAUNCH;
    InitByStream(&task, stream_);
    MOCKER(GetTaskInfo).stubs().will(returnValue(&task));

    ret = ProcessDavidStarsCcuErrorInfo(nullptr, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtDavidSqe_t* sqe = const_cast<rtDavidSqe_t*>(errorInfo.u.ccuErrorInfo.davidSqe);
    RtDavidStarsCcuSqe* ccuSqe = reinterpret_cast<RtDavidStarsCcuSqe*>(sqe);
    ccuSqe[0].resv.ccuResvDesc1.dieId = 1U;
    ccuSqe[0].instStartId = 2U;
    ccuSqe[0].resv.ccuResvDesc1.missionId = 4U;
    for (uint8_t idx = 0U; idx < 10; idx++) {
        ccuSqe[0].usrData[idx] = 0xFFFFFFFF;
    }
    ret = ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, dev_, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtRegTaskFailCallbackByModule("TaskFailCallBackForCcuTask", nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
}

TEST_F(DavidTaskTest, MapFusionCcuErrorCodeForFastRecovery)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = AICPU_HCCL_OP_UB_DDRC_FAILED;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.u.fusionKernelTask.ccuSqeNum = 1u;

    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.ccuErrorInfo.comm.coreNum = 1U;
    rtDavidSqe_t* sqe = const_cast<rtDavidSqe_t*>(errorInfo.u.ccuErrorInfo.davidSqe);
    RtDavidStarsCcuSqe* ccuSqe = reinterpret_cast<RtDavidStarsCcuSqe*>(sqe);
    ccuSqe[0].resv.ccuResvDesc1.dieId = 1U;
    ccuSqe[0].instStartId = 2U;
    ccuSqe[0].resv.ccuResvDesc1.missionId = 4U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0x2;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].dieId = 1U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].missionId = 4U;
    for (uint8_t idx = 0U; idx < 10; idx++) {
        ccuSqe[0].usrData[idx] = 0xFFFFFFFF;
    }

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    taskInfo.stream->Device_()->SetDeviceRas(true);
    faultEventFlag = 7;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_LOCAL_MEM_ERROR);

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0x3;
    taskInfo.stream->Device_()->SetDeviceRas(false);
    faultEventFlag = 7;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_REMOTE_MEM_ERROR);

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0x5;
    taskInfo.stream->Device_()->SetDeviceRas(true);
    faultEventFlag = 0;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_LINK_ERROR);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskTest, MapFusionCcuErrorCodeForFastRecovery2)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = AICPU_HCCL_OP_UB_DDRC_FAILED;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.u.fusionKernelTask.ccuSqeNum = 1u;

    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.ccuErrorInfo.comm.coreNum = 1U;
    rtDavidSqe_t* sqe = const_cast<rtDavidSqe_t*>(errorInfo.u.ccuErrorInfo.davidSqe);
    RtDavidStarsCcuSqe* ccuSqe = reinterpret_cast<RtDavidStarsCcuSqe*>(sqe);
    ccuSqe[0].resv.ccuResvDesc1.dieId = 1U;
    ccuSqe[0].instStartId = 2U;
    ccuSqe[0].resv.ccuResvDesc1.missionId = 4U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].dieId = 1U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].missionId = 4U;
    for (uint8_t idx = 0U; idx < 10; idx++) {
        ccuSqe[0].usrData[idx] = 0xFFFFFFFF;
    }

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0xA;
    taskInfo.stream->Device_()->SetDeviceRas(true);
    faultEventFlag = 7;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_NE(taskInfo.mte_error, TS_ERROR_LOCAL_MEM_ERROR);
    errorInfo.u.ccuErrorInfo.dfxInfo[0].subStatus = 0xC;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_LOCAL_MEM_ERROR);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskTest, MapCcuErrorCodeForFastRecovery)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = AICPU_HCCL_OP_UB_DDRC_FAILED;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_CCU_LAUNCH;
    taskInfo.u.fusionKernelTask.ccuSqeNum = 1u;

    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.ccuErrorInfo.comm.coreNum = 1U;
    rtDavidSqe_t* sqe = const_cast<rtDavidSqe_t*>(errorInfo.u.ccuErrorInfo.davidSqe);
    RtDavidStarsCcuSqe* ccuSqe = reinterpret_cast<RtDavidStarsCcuSqe*>(sqe);
    ccuSqe[0].resv.ccuResvDesc1.dieId = 1U;
    ccuSqe[0].instStartId = 2U;
    ccuSqe[0].resv.ccuResvDesc1.missionId = 4U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0x2;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].dieId = 1U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].missionId = 4U;
    for (uint8_t idx = 0U; idx < 10; idx++) {
        ccuSqe[0].usrData[idx] = 0xFFFFFFFF;
    }

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    taskInfo.stream->Device_()->SetDeviceRas(true);
    faultEventFlag = 7;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_LOCAL_MEM_ERROR);

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0x3;
    taskInfo.stream->Device_()->SetDeviceRas(false);
    faultEventFlag = 7;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_REMOTE_MEM_ERROR);

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0x5;
    taskInfo.stream->Device_()->SetDeviceRas(true);
    faultEventFlag = 0;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_LINK_ERROR);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskTest, base_MapCcuErrorCodeForFastRecovery)
{
    rtError_t ret;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo taskInfo = {0};
    taskInfo.errorCode = AICPU_HCCL_OP_UB_DDRC_FAILED;
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_CCU_LAUNCH;
    taskInfo.u.fusionKernelTask.ccuSqeNum = 1u;

    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.ccuErrorInfo.comm.coreNum = 1U;
    rtDavidSqe_t* sqe = const_cast<rtDavidSqe_t*>(errorInfo.u.ccuErrorInfo.davidSqe);
    RtDavidStarsCcuSqe* ccuSqe = reinterpret_cast<RtDavidStarsCcuSqe*>(sqe);
    ccuSqe[0].resv.ccuResvDesc1.dieId = 1U;
    ccuSqe[0].instStartId = 2U;
    ccuSqe[0].resv.ccuResvDesc1.missionId = 4U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0x2;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].dieId = 1U;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].missionId = 4U;
    for (uint8_t idx = 0U; idx < 10; idx++) {
        ccuSqe[0].usrData[idx] = 0xFFFFFFFF;
    }

    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    taskInfo.stream->Device_()->SetDeviceRas(true);
    errorInfo.u.ccuErrorInfo.dfxInfo[0].status = 0xA;
    errorInfo.u.ccuErrorInfo.dfxInfo[0].subStatus = 0xC;
    faultEventFlag = 4;
    ProcessDavidStarsCcuErrorInfo(&errorInfo, 0, taskInfo.stream->Device_(), nullptr);
    EXPECT_EQ(taskInfo.mte_error, TS_ERROR_LOCAL_MEM_ERROR);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskTest, base_task_ubdma_direct)
{
    TaskInfo task = {};

    rtStream_t stream = NULL;
    rtError_t error;
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    InitByStream(&task, streamObj);
    TaskCommonInfoInit(&task);
    DirectSendTaskInfo* directSend = &(task.u.directSendTask);
    task.type = TS_TASK_TYPE_DIRECT_SEND;
    task.typeName = const_cast<char_t*>("UB_DIRECT_SEND");
    directSend->wrCqe = 1;
    directSend->wqeSize = 0;
    directSend->dieId = 0;
    directSend->jettyId = 10;
    directSend->funcId = 1;
    directSend->wqe = (uint8_t*)malloc(2 * 64 * sizeof(uint8_t));
    directSend->wqePtrLen = 128;

    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(2 * sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    Complete(&task, 0);
    free(directSend->wqe);
    directSend->wqe = nullptr;
    free(sqe);
    sqe = nullptr;
    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, toConstructDavidSqeForModelUpdateTask)
{
    TaskInfo task = {};

    rtStream_t stream = NULL;
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    InitByStream(&task, streamObj);
    uint16_t desStreamId = 0;
    uint16_t destaskId = 0;
    uint16_t exeStreamId = 0;
    void* devCopyMem = nullptr;
    uint32_t tilingTabLen = 1;
    rtMdlTaskUpdateInfo_t para;
    para.tilingKeyAddr = nullptr;
    para.hdl = nullptr;
    rtError_t ret = ModelTaskUpdateInit(&task, desStreamId, destaskId, exeStreamId, devCopyMem, tilingTabLen, &para);
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = streamObj->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    streamObj->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(newSqAddr + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {newSqAddr, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->phSqe.taskType, TS_TASK_TYPE_MODEL_TASK_UPDATE);
    Complete(&task, 0);
    streamObj->SetSqBaseAddr(oldSqAddr);
    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, toConstructDavidSqeForAicpuInfoLoadTask)
{
    TaskInfo task = {};

    rtStream_t stream = NULL;
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    InitByStream(&task, streamObj);
    const void* const aicpuInfo = nullptr;
    uint32_t length = 0;
    rtError_t ret = AicpuInfoLoadTaskInit(&task, aicpuInfo, length);
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->phSqe.taskType, TS_TASK_TYPE_AICPU_INFO_LOAD);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = streamObj->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    streamObj->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(newSqAddr + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {newSqAddr, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    Complete(&task, 0);
    streamObj->SetSqBaseAddr(oldSqAddr);
    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, toConstructDavidSqeForNopTask)
{
    TaskInfo task = {};

    rtStream_t stream = NULL;
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    InitByStream(&task, streamObj);
    rtError_t ret = NopTaskInit(&task);
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->phSqe.taskType, TS_TASK_TYPE_NOP);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = streamObj->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    streamObj->SetSqBaseAddr(newSqAddr);

    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(newSqAddr + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {newSqAddr, 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    Complete(&task, 0);
    streamObj->SetSqBaseAddr(oldSqAddr);
    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(sqe);
    sqe = nullptr;
}

TEST_F(DavidTaskTest, AixKernelTaskInitForFusion_test)
{
    TaskInfo task = {};
    rtAicAivFusionInfo_t info = {};
    LaunchTaskCfgInfo_t cfg = {};
    info.launchTaskCfg = &cfg;
    info.mixType = MIX_AIC;
    AixKernelTaskInitForFusion(&task, &info, &cfg);
    EXPECT_EQ(task.u.fusionKernelTask.aicAivType, 0U);

    info.mixType = MIX_AIV;
    AixKernelTaskInitForFusion(&task, &info, &cfg);
    EXPECT_EQ(task.u.fusionKernelTask.aicAivType, 1U);

    info.mixType = NO_MIX;
    info.kernelAttrType = RT_KERNEL_ATTR_TYPE_VECTOR;
    AixKernelTaskInitForFusion(&task, &info, &cfg);
    EXPECT_EQ(task.u.fusionKernelTask.aicAivType, 1U);
}

TEST_F(DavidTaskTest, mutiple_task_construct_sqe_test_error)
{
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_MULTIPLE_TASK;
    InitByStream(&task, stream_);
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};

    MOCKER_CPP_VIRTUAL(stream_->Device_()->ArgLoader_(), &ArgLoader::GetKernelInfoDevAddr).stubs().will(returnValue(1));

    DavinciMultiTaskInfo* const davinciMultiTaskInfo = &(task.u.davinciMultiTaskInfo);
    rtMultipleTaskInfo_t multipleTask = {};
    rtTaskDesc_t taskDesc[1];
    multipleTask.taskDesc = taskDesc;
    davinciMultiTaskInfo->multipleTaskInfo = &multipleTask;
    rtMultipleTaskInfo_t* const multipleTaskInfo =
        static_cast<rtMultipleTaskInfo_t*>(const_cast<void*>(davinciMultiTaskInfo->multipleTaskInfo));
    multipleTaskInfo->taskNum = 1;
    multipleTaskInfo->taskDesc[0].type = RT_MULTIPLE_TASK_TYPE_AICPU;
    multipleTaskInfo->taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.soName = nullptr;
    multipleTaskInfo->taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.kernelName = "test";
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->commonSqe.sqeHeader.type, RT_STARS_SQE_TYPE_INVALID);
    multipleTaskInfo->taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.soName = "test";
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe->commonSqe.sqeHeader.type, RT_STARS_SQE_TYPE_INVALID);
    free(sqe);
}

void TaskFailCallBackForDirectWqe(rtExceptionInfo_t* exceptionInfo)
{
    // TS_ERROR_TASK_BUS_ERROR -> RT_ERROR_TSFW_TASK_BUS_ERROR -> ACL_ERROR_RT_TS_ERROR
    EXPECT_EQ(exceptionInfo->retcode, ACL_ERROR_RT_TS_ERROR);
    EXPECT_EQ(exceptionInfo->expandInfo.type, RT_EXCEPTION_UB);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.ubNum, 1U);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.ubType, RT_UB_TYPE_DIRECT_WQE);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[0].dieId, 0);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[0].functionId, 1);
    EXPECT_EQ(exceptionInfo->expandInfo.u.ubInfo.info[0].jettyId, 10);
}

TEST_F(DavidTaskTest, base_task_ubdma_direct_DoCompleteSuccess)
{
    rtError_t error;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    error = rtRegTaskFailCallbackByModule("taskFailCallBackForDirectWqe", TaskFailCallBackForDirectWqe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo task = {};
    rtUbWqeInfo_t wqeInfo;
    wqeInfo.wrCqe = 1;
    wqeInfo.dieId = 0;
    wqeInfo.functionId = 1;
    wqeInfo.jettyId = 10;
    wqeInfo.wqeSize = 0;
    wqeInfo.wqe = (uint8_t*)malloc(2 * 64 * sizeof(uint8_t));
    wqeInfo.wqePtrLen = 128U;
    InitByStream(&task, stream);
    UbDirectSendTaskInit(&task, &wqeInfo);

    rtCqReport_t cqe = {};
    cqe.errorType = 2U;
    SetStarsResult(&task, cqe);
    Complete(&task, 0);

    free(wqeInfo.wqe);
    wqeInfo.wqe = nullptr;
    rtStreamDestroy(streamHandle);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtRegTaskFailCallbackByModule("taskFailCallBackForDirectWqe", nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

bool IsDavidUbDmaStub(const uint32_t copyTypeFlag) { return true; }

drvError_t halAsyncDmaCreateStub(uint32_t devId, struct halAsyncDmaInputPara* in, struct halAsyncDmaOutputPara* out)
{
    out->wqe = (uint8_t*)malloc(64);
    out->dieId = 1;
    out->functionId = 10;
    out->jettyId = 12;
    out->size = 64;
    return DRV_ERROR_NONE;
}

drvError_t halAsyncDmaDestoryStub(uint32_t devId, halAsyncDmaDestoryPara* para)
{
    para->size = 64;
    free(para->wqe);

    return DRV_ERROR_NONE;
}

TEST_F(DavidTaskTest1, memcpy_async_to_ConstructDavidAsyncDmaSqe)
{
    rtError_t error;
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    TaskInfo memcpyTask = {};
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    Driver* drv;
    drv = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    ((RawDevice*)(stream->device_))->driver_ = drv;
    memcpyTask.type = TS_TASK_TYPE_MEMCPY;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(drv), &NpuDriver::GetRunMode)
        .stubs()
        .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
    InitByStream(&memcpyTask, stream);

    MOCKER(IsDavidUbDma).stubs().will(invoke(IsDavidUbDmaStub));
    MOCKER(halAsyncDmaCreate).stubs().will(invoke(halAsyncDmaCreateStub));
    MOCKER(halAsyncDmaDestory).stubs().will(invoke(halAsyncDmaDestoryStub));
    rtDavidSqe_t sqe[2];
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&memcpyTask, static_cast<void*>(sqe), sqeInfo);
    TaskUnInitProc(&memcpyTask);
    rtStreamDestroy(streamHandle);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest1, memcpy_async_to_ConstructDavidAsyncUbDbSqe)
{
    rtError_t error;
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    TaskInfo memcpyTask = {};
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&streamHandle, 0);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    stream->SetBindFlag(true);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Driver* drv;
    drv = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    ((RawDevice*)(stream->device_))->driver_ = drv;
    memcpyTask.type = TS_TASK_TYPE_MEMCPY;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(drv), &NpuDriver::GetRunMode)
        .stubs()
        .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
    InitByStream(&memcpyTask, stream);

    MOCKER(IsDavidUbDma).stubs().will(invoke(IsDavidUbDmaStub));
    MOCKER(halAsyncDmaCreate).stubs().will(invoke(halAsyncDmaCreateStub));
    MOCKER(halAsyncDmaDestory).stubs().will(invoke(halAsyncDmaDestoryStub));
    rtDavidSqe_t sqe[2];
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&memcpyTask, static_cast<void*>(sqe), sqeInfo);
    TaskUnInitProc(&memcpyTask);
    rtStreamDestroy(streamHandle);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest1, memcpy_async_task_init_d2h_ex_for_ubdma)
{
    TaskInfo memcpyTask = {};
    Runtime* rt = ((Runtime*)Runtime::Instance());
    Device* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    stream->streamId_ = 1;
    NpuDriver drv;
    rtError_t error;

    void* src = malloc(100);
    void* dst = malloc(100);
    uint64_t size = sizeof(void*);

    InitByStream(&memcpyTask, stream);
    memcpyTask.type = TS_TASK_TYPE_MEMCPY;
    ASSERT_EQ(MemcpyAsyncTaskInitV3(&memcpyTask, RT_MEMCPY_DEVICE_TO_HOST_EX, src, dst, size, 0, NULL), RT_ERROR_NONE);

    MOCKER(IsDavidUbDma).stubs().will(invoke(IsDavidUbDmaStub));
    // 发送 SQE 数由上游 AllocTask 按 GetSqeNumForMemcopyAsync 赋值（UB DMA 单算子 D2H_EX 为 2），
    // GetSendDavidSqeNum 直接上报 taskInfo->sqeNum；赋值规则需在 ConnectUbFlag 开启下验证（与真实链路一致）。
    const bool previousUbFlag = Runtime::Instance()->GetConnectUbFlag();
    Runtime::Instance()->SetConnectUbFlag(true);
    memcpyTask.sqeNum = GetSqeNumForMemcopyAsync(
        RT_MEMCPY_DEVICE_TO_HOST_EX, false, UINT32_MAX, static_cast<uint32_t>(rtAsyncCpyMethod::RT_ASYNC_CPY), stream);
    Runtime::Instance()->SetConnectUbFlag(previousUbFlag);
    uint32_t sqeNum = GetSendDavidSqeNum(&memcpyTask);
    EXPECT_EQ(sqeNum, 2U);
    // PERSISTENT 流发送侧不再截断为 1，上报全部预留 SQE。
    stream->flags_ |= RT_STREAM_PERSISTENT;
    sqeNum = GetSendDavidSqeNum(&memcpyTask);
    EXPECT_EQ(sqeNum, 2U);
    // 2D/批量拷贝在上游赋值阶段即只占 1 个 SQE。
    memcpyTask.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint32_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    Runtime::Instance()->SetConnectUbFlag(true);
    memcpyTask.sqeNum = GetSqeNumForMemcopyAsync(
        RT_MEMCPY_DEVICE_TO_HOST_EX, false, UINT32_MAX, static_cast<uint32_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D),
        stream);
    Runtime::Instance()->SetConnectUbFlag(previousUbFlag);
    sqeNum = GetSendDavidSqeNum(&memcpyTask);
    EXPECT_EQ(sqeNum, 1U);

    memcpyTask.u.memcpyAsyncTaskInfo.copyMethod = 0U;
    TaskUnInitProc(&memcpyTask);
    free(src);
    free(dst);
    delete stream;
    delete device;
}

TEST_F(DavidTaskTest, InitFuncStreamSwitchTaskV1)
{
    TaskInfo switchtask = {};
    rtError_t error;
    RawDevice* stub = new RawDevice(0);
    NpuDriver drv;
    drv.chipType_ = CHIP_DAVID;
    stub->driver_ = &drv;
    void* buf = malloc(2);

    InitByStream(&switchtask, stream_);
    switchtask.u.streamswitchTask.trueStream = stream_;
    stream_->executedTimesSvm_ = static_cast<uint16_t*>(buf);
    rtStarsStreamSwitchFcPara_t switchfcPara = {};
    stub->starsRegBaseAddr_ = 0x55;
    error = InitFuncCallParaForStreamSwitchTaskV1(&switchtask, switchfcPara, CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_DEVICE_INVALID);
    error = InitFuncCallParaForStreamSwitchTaskV1(&switchtask, switchfcPara, CHIP_MINI_V3);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsStreamSwitchExFcPara_t switchfcExPara = {};
    error = InitFuncCallParaForStreamSwitchTaskV2(&switchtask, switchfcExPara, CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_DEVICE_INVALID);
    error = InitFuncCallParaForStreamSwitchTaskV2(&switchtask, switchfcExPara, CHIP_MINI_V3);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsStreamActiveFcPara_t activeExPara = {};
    switchtask.u.streamactiveTask.activeStream = stream_;
    switchtask.u.streamactiveTask.activeLogicSqId = UINT32_MAX;
    error = InitFuncCallParaForStreamActiveTask(&switchtask, activeExPara, CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_DEVICE_INVALID);
    error = InitFuncCallParaForStreamActiveTask(&switchtask, activeExPara, CHIP_MINI_V3);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = InitFuncCallParaForStreamActiveTask(&switchtask, activeExPara, CHIP_ASCEND_031);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stub->starsRegBaseAddr_ = 0;
    error = InitFuncCallParaForStreamSwitchTaskV1(&switchtask, switchfcPara, CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_DEVICE_INVALID);
    error = InitFuncCallParaForStreamSwitchTaskV1(&switchtask, switchfcPara, CHIP_ASCEND_031);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = InitFuncCallParaForStreamSwitchTaskV2(&switchtask, switchfcExPara, CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_DEVICE_INVALID);
    error = InitFuncCallParaForStreamActiveTask(&switchtask, activeExPara, CHIP_DAVID);
    EXPECT_EQ(error, RT_ERROR_DEVICE_INVALID);
    free(buf);
    stream_->executedTimesSvm_ = nullptr;

    delete stub;
}

TEST_F(DavidTaskTest, InitFuncStreamSwitchTaskNotSupport)
{
    TaskInfo switchtask = {};
    void* buf = malloc(2);
    ASSERT_NE(buf, nullptr);

    InitByStream(&switchtask, stream_);
    switchtask.u.streamswitchTask.trueStream = stream_;
    switchtask.u.streamactiveTask.activeStream = stream_;
    stream_->executedTimesSvm_ = static_cast<uint16_t*>(buf);

    rtStarsStreamSwitchFcPara_t switchfcPara = {};
    rtError_t error = InitFuncCallParaForStreamSwitchTaskV1(&switchtask, switchfcPara, CHIP_ADC);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtStarsStreamSwitchExFcPara_t switchfcExPara = {};
    error = InitFuncCallParaForStreamSwitchTaskV2(&switchtask, switchfcExPara, CHIP_ADC);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    stream_->executedTimesSvm_ = nullptr;
    free(buf);
}

TEST_F(DavidTaskTest1, InitFuncStreamSwitchTaskV2)
{
    TaskInfo switchtask = {};
    rtError_t error;
    RawDevice* stub = new RawDevice(0);
    NpuDriver drv;
    drv.chipType_ = CHIP_DAVID;
    stub->driver_ = &drv;
    void* buf = malloc(2);

    InitByStream(&switchtask, stream_);
    switchtask.u.streamswitchTask.trueStream = stream_;
    stream_->executedTimesSvm_ = static_cast<uint16_t*>(buf);
    rtStarsStreamSwitchExFcPara_t switchfcExPara = {};
    stub->starsRegBaseAddr_ = 0;
    error = InitFuncCallParaForStreamSwitchTaskV2(&switchtask, switchfcExPara, CHIP_ASCEND_031);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStarsStreamActiveFcPara_t activeExPara = {};
    free(buf);
    stream_->executedTimesSvm_ = nullptr;

    delete stub;
}

TEST_F(DavidTaskTest1, model_maintaince_init_david)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    RawDevice* stub = new RawDevice(0);
    NpuDriver drv;
    drv.chipType_ = CHIP_DAVID;
    stub->driver_ = &drv;
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    TaskInfo maintainceTask = {};
    TaskInfo* task = &maintainceTask;
    InitByStream(&maintainceTask, stream_);
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_STREAM_ADD, model, stream_, RT_MODEL_HEAD_STREAM, 0U);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete stub;
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_aicpu_kernel_mc2_type)
{
    TaskInfo task = {};

    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    InitByStream(&task, stream_);
    AicpuTaskInit(&task, 1, (uint32_t)0);
    stream_->SetDebugRegister(true);
    task.u.aicpuTaskInfo.aicpuKernelType = KERNEL_TYPE_AICPU_KFC;
    ToConstructSqe(&task, static_cast<void*>(sqe), sqeInfo);
    task.id = 0;
    rtDavidSqe_t* sqeAddr = sqe;
    uint16_t pos = task.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    stream_->SetSqBaseAddr(newSqAddr);

    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(&task, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe->aicpuSqe.resv.fusionSubTypeDesc.subType, 0U);
    EXPECT_EQ(sqe->aicpuSqe.header.type, RT_DAVID_SQE_TYPE_AICPU_D);
    TaskUnInitProc(&task);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    sqe = nullptr;
}

void TaskFailCallBackStubfunc(
    const uint32_t streamId, const uint32_t taskId, const uint32_t threadId, const uint32_t retCode,
    const Device* const dev)
{
    // stub
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_fusion_kernel_launch_1)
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

    kernTask.u.fusionKernelTask.aicAivType = 1; // aiv no mix
    fusionInfo.subTask[0].task.aicpuInfo.flags = RT_KERNEL_HOST_FIRST;
    ToConstructSqe(&kernTask, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe[0].aicpuSqe.header.type, RT_DAVID_SQE_TYPE_FUSION);

    kernTask.u.fusionKernelTask.aicPart.kernel = kernel;
    kernTask.u.fusionKernelTask.aicPart.kernel->mixType_ = MIX_AIC_AIV_MAIN_AIC;
    fusionInfo.subTask[0].task.aicpuInfo.flags = RT_KERNEL_HOST_ONLY;
    ToConstructSqe(&kernTask, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe[0].aicpuSqe.header.type, RT_DAVID_SQE_TYPE_FUSION);

    kernTask.u.fusionKernelTask.aicPart.kernel->mixType_ = MIX_AIV;
    fusionInfo.subTask[0].task.aicpuInfo.flags = RT_KERNEL_DEVICE_FIRST;
    ToConstructSqe(&kernTask, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe[0].aicpuSqe.header.type, RT_DAVID_SQE_TYPE_FUSION);

    MOCKER(TaskFailCallBack).stubs().will(invoke(TaskFailCallBackStubfunc));
    MOCKER_CPP(&H2DCopyMgr::H2DMemCopyWaitFinish).stubs().will(returnValue(RT_ERROR_NONE));

    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    cqe.errorCode = 1U;

    Handle argHdl = {};
    argHdl.freeArgs = true;
    kernTask.u.fusionKernelTask.argHandle = static_cast<void*>(&argHdl);

    WaitAsyncCopyComplete(&kernTask);
    SetStarsResult(&kernTask, cqe);
    Complete(&kernTask, 0);
    PrintErrorInfo(&kernTask, 0);
    kernTask.u.fusionKernelTask.argHandle = static_cast<void*>(&argHdl);
    TaskUnInitProc(&kernTask);
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    TaskUnInitProc(&kernTask);
    delete kernel;
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_fusion_kernel_launch_2)
{
    rtDavidSqe_t sqe[5];
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);

    uint64_t arg = 0x123456789;
    rtFusionArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    argsInfo.aicpuNum = 0U;

    rtFunsionTaskInfo_t fusionInfo = {};
    fusionInfo.subTaskNum = 2U;
    fusionInfo.subTask[0].type = RT_FUSION_CCU;
    fusionInfo.subTask[0].task.ccuInfo.taskNum = 4U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[0].argSize = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[0].dieId = 0U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[0].missionId = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[0].instCnt = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[1].argSize = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[1].dieId = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[1].missionId = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[1].instCnt = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[2].argSize = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[2].dieId = 0U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[2].missionId = 2U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[2].instCnt = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[3].argSize = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[3].dieId = 1U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[3].missionId = 2U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[3].instCnt = 1U;

    rtLaunchAttribute_t attrs[1];
    attrs[0].id = RT_LAUNCH_ATTRIBUTE_BLOCKDIM;
    attrs[0].value.blockDim = 1;

    rtLaunchConfig_t launchConfig = {};
    launchConfig.numAttrs = 1;
    launchConfig.attrs = attrs;
    fusionInfo.subTask[1].type = RT_FUSION_AICORE;
    fusionInfo.subTask[1].task.aicoreInfo.hdl = nullptr;
    fusionInfo.subTask[1].task.aicoreInfo.config = &launchConfig;

    kernTask.u.fusionKernelTask.fusionKernelInfo = static_cast<void*>(&fusionInfo);
    kernTask.u.fusionKernelTask.argsInfo = &argsInfo;
    kernTask.u.fusionKernelTask.argsSize = argsInfo.argsSize;
    kernTask.u.fusionKernelTask.args = argsInfo.args;
    kernTask.u.fusionKernelTask.sqeLen = 5U;

    rtAicAivFusionInfo_t aicAivInfo = {};
    LaunchTaskCfgInfo_t taskCfgInfo;
    aicAivInfo.launchTaskCfg = &taskCfgInfo;
    FusionKernelTaskInit(&kernTask);
    AixKernelTaskInitForFusion(&kernTask, &aicAivInfo, &taskCfgInfo);
    kernTask.u.fusionKernelTask.aicAivType = 0; // aic no mix
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&kernTask, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe[0].ccuSqe.header.type, RT_DAVID_SQE_TYPE_FUSION);

    TaskUnInitProc(&kernTask);
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_fusion_kernel_launch_3)
{
    rtDavidSqe_t sqe[5];
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);

    uint64_t arg = 0x123456789;
    rtFusionArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    argsInfo.aicpuNum = 0U;

    rtFunsionTaskInfo_t fusionInfo = {};
    fusionInfo.subTaskNum = 2U;
    fusionInfo.subTask[0].type = RT_FUSION_CCU;
    fusionInfo.subTask[0].task.ccuInfo.taskNum = 1U;
    for (int32_t i = 0; i < 13; ++i) {
        fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[0].args[i] = UINT64_MAX;
    }
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[0].argSize = 13U;
    fusionInfo.subTask[0].task.ccuInfo.ccuTaskInfo[0].instCnt = 1U;

    rtLaunchAttribute_t attrs[1];
    attrs[0].id = RT_LAUNCH_ATTRIBUTE_BLOCKDIM;
    attrs[0].value.blockDim = 1;

    rtLaunchConfig_t launchConfig = {};
    launchConfig.numAttrs = 1;
    launchConfig.attrs = attrs;
    fusionInfo.subTask[1].type = RT_FUSION_AICORE;
    fusionInfo.subTask[1].task.aicoreInfo.hdl = nullptr;
    fusionInfo.subTask[1].task.aicoreInfo.config = &launchConfig;

    kernTask.u.fusionKernelTask.fusionKernelInfo = static_cast<void*>(&fusionInfo);
    kernTask.u.fusionKernelTask.argsInfo = &argsInfo;
    kernTask.u.fusionKernelTask.argsSize = argsInfo.argsSize;
    kernTask.u.fusionKernelTask.args = argsInfo.args;
    kernTask.u.fusionKernelTask.sqeLen = 3U;

    rtAicAivFusionInfo_t aicAivInfo = {};
    LaunchTaskCfgInfo_t taskCfgInfo;
    aicAivInfo.launchTaskCfg = &taskCfgInfo;
    FusionKernelTaskInit(&kernTask);
    AixKernelTaskInitForFusion(&kernTask, &aicAivInfo, &taskCfgInfo);
    kernTask.u.fusionKernelTask.aicAivType = 0; // aic no mix

    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    ToConstructSqe(&kernTask, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe[0].ccuSqe.usrData[0], UINT32_MAX);
    EXPECT_EQ(sqe[1].ccuSqe.header.type, 0x3F);

    TaskUnInitProc(&kernTask);
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_fusion_kernel_launch_error_type)
{
    rtDavidSqe_t sqe[5];
    TaskInfo kernTask = {};
    kernTask.type = TS_TASK_TYPE_FUSION_KERNEL;
    InitByStream(&kernTask, stream_);

    uint64_t arg = 0x123456789;
    rtFusionArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    argsInfo.aicpuNum = 0U;

    rtFunsionTaskInfo_t fusionInfo = {};
    fusionInfo.subTaskNum = 1U;
    fusionInfo.subTask[0].type = RT_FUSION_END;

    kernTask.u.fusionKernelTask.fusionKernelInfo = static_cast<void*>(&fusionInfo);
    kernTask.u.fusionKernelTask.argsInfo = &argsInfo;
    kernTask.u.fusionKernelTask.argsSize = argsInfo.argsSize;
    kernTask.u.fusionKernelTask.args = argsInfo.args;
    kernTask.u.fusionKernelTask.sqeLen = 1U;

    sqe[0].ccuSqe.header.type = 0x3F;
    TaskSqeInfo sqeInfo = {1ULL, 0ULL};
    ToConstructSqe(&kernTask, static_cast<void*>(sqe), sqeInfo);
    EXPECT_EQ(sqe[0].ccuSqe.header.type, 0x3F);

    TaskUnInitProc(&kernTask);
}

TEST_F(DavidTaskTest1, load_args_for_aicore_task)
{
    rtError_t error = RT_ERROR_NONE;
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);

    uint64_t arg = 0x123456789;
    rtArgsEx_t argsInfo = {};
    argsInfo.isNoNeedH2DCopy = 1U;
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    Kernel* aicKernel8 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(&kernTask, aicKernel8, aicKernel8->GetKernelAttrType(), 1, nullptr);
    delete aicKernel8;
    EXPECT_EQ(kernTask.type, TS_TASK_TYPE_KERNEL_AICORE);
    kernTask.u.aicTaskInfo.argsInfo = &argsInfo;
    stream_->isHasPcieBar_ = true;
    stream_->taskResMang_->taskRes_[0].copyDev = (void*)1000;

    uint32_t args[128];
    void* kerArgs = static_cast<void*>(args);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    error = LoadArgsInfo(&kernTask, stream_, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TaskUnInitProc(&kernTask);
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_cmo_addr)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    TaskInfo cmoAddrTask = {};
    TaskInfo* task = &cmoAddrTask;
    rtDavidSqe_t sqe = {};
    task->id = 0;
    InitByStream(&cmoAddrTask, stream);

    uint8_t addr[64];
    stream->SetModel(model);
    (void)CmoAddrTaskInit(&cmoAddrTask, (void*)addr, RT_CMO_INVALID);
    PrintErrorInfo(&cmoAddrTask, 0);
    stream->SetModel(nullptr);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_cmo_addr_error)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    TaskInfo cmoAddrTask = {};
    TaskInfo* task = &cmoAddrTask;
    rtDavidSqe_t sqe = {};
    task->id = 0;
    InitByStream(&cmoAddrTask, stream);
    uint8_t addr[64];
    (void)CmoAddrTaskInit(&cmoAddrTask, (void*)addr, RT_CMO_INVALID);
    PrintErrorInfo(&cmoAddrTask, 0);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_cmo_addr_error2)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    TaskInfo cmoAddrTask = {};
    TaskInfo* task = &cmoAddrTask;
    rtDavidSqe_t sqe = {};
    task->id = 0;
    InitByStream(&cmoAddrTask, stream);
    stream->SetModel(model);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    uint8_t addr[64];
    (void)CmoAddrTaskInit(&cmoAddrTask, (void*)addr, RT_CMO_INVALID);
    PrintErrorInfo(&cmoAddrTask, 0);
    stream->SetModel(nullptr);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest1, load_args_for_aicpu_task)
{
    rtError_t error = RT_ERROR_NONE;
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);

    uint64_t arg = 0x123456789;
    rtAicpuArgsEx_t argsInfo = {};
    argsInfo.isNoNeedH2DCopy = 1U;
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    argsInfo.soNameAddrOffset = 0U;
    argsInfo.kernelNameAddrOffset = 0U;
    AicpuTaskInit(&kernTask, 1, 1);
    kernTask.u.aicpuTaskInfo.aicpuArgsInfo = &argsInfo;
    stream_->isHasPcieBar_ = true;
    stream_->taskResMang_->taskRes_[0].copyDev = (void*)1000;

    uint32_t args[128];
    void* kerArgs = static_cast<void*>(args);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    error = LoadArgsInfo(&kernTask, stream_, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TaskUnInitProc(&kernTask);
}

TEST_F(DavidTaskTest, stream_launch_aicpu_kernel_preserves_name_address_precedence)
{
    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    g_aicpuTask = &taskInfo;
    g_aicpuArgsAddr = reinterpret_cast<void*>(0x10000U);
    StarsArgLoaderResult loadResult = {};
    loadResult.kerArgs = g_aicpuArgsAddr;
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(g_aicpuTask));
    MOCKER_CPP(&DavidStream::LoadArgsInfo<rtAicpuArgsEx_t>)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&loadResult, sizeof(loadResult)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(invoke(SendAicpuTaskStub));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    uint64_t args = 0U;
    rtAicpuArgsEx_t argsInfo = {};
    argsInfo.args = &args;
    argsInfo.argsSize = sizeof(args);

    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICPU);
    Kernel kernel("RawAicpuFunction", 0U, &program, RT_KERNEL_ATTR_TYPE_AICPU, 0U);
    kernel.SetKernelLiteralNameDevAddr(
        reinterpret_cast<void*>(0x20000U), reinterpret_cast<void*>(0x30000U), stream_->Device_()->Id_());
    argsInfo.soNameAddrOffset = 8U;
    argsInfo.kernelNameAddrOffset = 16U;
    g_expectedAicpuSoNameAddr = reinterpret_cast<void*>(0x10008U);
    g_expectedAicpuFuncNameAddr = reinterpret_cast<void*>(0x10010U);
    const rtError_t error =
        StreamLaunchCpuKernelExWithArgs(1U, &argsInfo, nullptr, stream_, RT_KERNEL_DEFAULT, KERNEL_TYPE_AICPU, &kernel);
    EXPECT_EQ(error, RT_ERROR_NONE);
    g_aicpuTask = nullptr;
    g_aicpuArgsAddr = nullptr;
    g_expectedAicpuSoNameAddr = nullptr;
    g_expectedAicpuFuncNameAddr = nullptr;
}

TEST_F(DavidTaskTest, uninit_aicpu_task_clears_exception_name_addresses)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.u.aicpuTaskInfo.soName = reinterpret_cast<void*>(0x1000U);
    taskInfo.u.aicpuTaskInfo.funcName = reinterpret_cast<void*>(0x2000U);

    StarsV2DavinciTaskUnInit(&taskInfo);

    EXPECT_EQ(taskInfo.u.aicpuTaskInfo.soName, nullptr);
    EXPECT_EQ(taskInfo.u.aicpuTaskInfo.funcName, nullptr);
}

TEST_F(DavidTaskTest1, notify_task_wait_timeout_error_proc)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.timeoutErrorInfo.waitType = RT_DAVID_SQE_TYPE_NOTIFY_WAIT;

    rtError_t ret = ProcessDavidStarsWaitTimeoutErrorInfo(nullptr, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = ProcessDavidStarsWaitTimeoutErrorInfo(&errorInfo, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

class DavidVnpuApiTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        originType_ = Runtime::Instance()->GetChipType();
        Runtime::Instance()->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);

        int64_t hardwareVersion = CHIP_DAVID << 8;
        driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL(driver_, &Driver::GetDevInfo)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hardwareVersion, sizeof(hardwareVersion)))
            .will(returnValue(RT_ERROR_NONE));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));

        capability_group_info capGroupInfos;
        (void)memset_s(&capGroupInfos, sizeof(capability_group_info), 0U, sizeof(capability_group_info));

        MOCKER_CPP_VIRTUAL(driver_, &Driver::GetCapabilityGroupInfo)
            .stubs()
            .with(
                mockcpp::any(), mockcpp::any(), mockcpp::any(),
                outBoundP(&capGroupInfos, sizeof(capability_group_info)), mockcpp::any())
            .will(returnValue(RT_ERROR_NONE));

        (void)rtSetDevice(0);
        MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    }

    virtual void TearDown()
    {
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(originType_);
        GlobalContainer::SetRtChipType(originType_);
        rtInstance->SetDisableThread(false); // Recover.
        GlobalMockObject::verify();
    }

public:
    Stream* stm_ = nullptr;
    Device* dev_ = nullptr;
    static rtChipType_t originType_;
    static Driver* driver_;
};
rtChipType_t DavidVnpuApiTest::originType_ = CHIP_MINI;
Driver* DavidVnpuApiTest::driver_ = NULL;

class DavidVfApiTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        originType_ = Runtime::Instance()->GetChipType();
        Runtime::Instance()->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);

        int64_t hardwareVersion = CHIP_DAVID << 8;
        driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL(driver_, &Driver::GetDevInfo)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hardwareVersion, sizeof(hardwareVersion)))
            .will(returnValue(RT_ERROR_NONE));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));

        (void)rtSetDevice(0);
        (void)rtSetTSDevice(1);
    }

    static void TearDownTestCase()
    {
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(originType_);
        GlobalContainer::SetRtChipType(originType_);
        rtInstance->SetDisableThread(false); // Recover.
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }

public:
    Stream* stm_ = nullptr;
    Device* dev_ = nullptr;
    static rtChipType_t originType_;
    static Driver* driver_;
};

rtChipType_t DavidVfApiTest::originType_ = CHIP_MINI;
Driver* DavidVfApiTest::driver_ = NULL;

TEST_F(DavidVfApiTest, test_setgroup_for_david)
{
    rtError_t error;
    error = rtSetGroup(1);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtSetGroup(8);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtSetGroup(0);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    int64_t aic_num = 0;
    error = rtGetDeviceInfo(0, MODULE_TYPE_AICORE, INFO_TYPE_CORE_NUM, &aic_num);
    EXPECT_EQ(error, 0);
    EXPECT_NE(aic_num, 0);

    int64_t aiv_num = 0;
    error = rtGetDeviceInfo(0, MODULE_TYPE_VECTOR_CORE, INFO_TYPE_CORE_NUM, &aiv_num);
    EXPECT_EQ(error, 0);
    EXPECT_NE(aiv_num, 0);

    uint32_t aiCoreCnt = 0;
    error = rtGetAiCoreCount(&aiCoreCnt);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t aiCpuCnt = 0;
    error = rtGetAiCpuCount(&aiCpuCnt);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    MOCKER_CPP_VIRTUAL(device, &Device::SetCurGroupInfo).stubs().will(returnValue(RT_ERROR_STREAM_NEW));
    error = rtSetGroup(1);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidVfApiTest, test_rtGetAddrAndPrefCntWithHandle)
{
    uint32_t prefetchCnt = 0;
    rtError_t error = rtGetAddrAndPrefCntWithHandle(NULL, NULL, NULL, &prefetchCnt);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidVfApiTest, test_rtKernelGetAddrAndPrefCnt)
{
    void* addr = NULL;
    uint32_t cnt = 0U;
    rtError_t error = rtKernelGetAddrAndPrefCnt(NULL, 355, NULL, 1, &addr, &cnt);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(DavidVfApiTest, test_rtKernelGetAddrAndPrefCntV2)
{
    void* addr = NULL;
    uint32_t cnt = 0U;
    rtError_t error = rtKernelGetAddrAndPrefCntV2(NULL, 355, NULL, RT_DYNAMIC_SHAPE_KERNEL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest2, fusion_kernel_task_dev_error_proc)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};

    rtError_t ret = ProcessDavidStarsFusionKernelErrorInfo(nullptr, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = ProcessDavidStarsFusionKernelErrorInfo(&errorInfo, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(DavidTaskTest2, fusion_kernel_task_wait_timeout_error_proc)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.timeoutErrorInfo.waitType = RT_DAVID_SQE_TYPE_FUSION;

    rtError_t ret = ProcessDavidStarsWaitTimeoutErrorInfo(nullptr, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = ProcessDavidStarsWaitTimeoutErrorInfo(&errorInfo, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DavidTaskTest2, ccu_task_wait_timeout_error_proc)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    StarsDeviceErrorInfo errorInfo = {};
    errorInfo.u.timeoutErrorInfo.waitType = RT_DAVID_SQE_TYPE_CCU;

    rtError_t ret = ProcessDavidStarsWaitTimeoutErrorInfo(nullptr, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = ProcessDavidStarsWaitTimeoutErrorInfo(&errorInfo, 0, device, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DavidTaskTest2, set_stars_result_for_fusion_kernel_task)
{
    rtError_t error;
    rtDavidSqe_t sqe[5];
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);
    FusionKernelTaskInit(&kernTask);

    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    cqe.errorCode = 0x404U;
    SetStarsResult(&kernTask, cqe);
    EXPECT_EQ(kernTask.errorCode, TS_ERROR_AICORE_EXCEPTION);
    TaskUnInitProc(&kernTask);
    EXPECT_EQ(kernTask.u.fusionKernelTask.args, nullptr);
}

TEST_F(DavidTaskTest2, set_stars_result_for_aicpu_task_on_end_of_seq)
{
    rtError_t error;
    rtDavidSqe_t sqe[5];
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);
    AicpuTaskInit(&kernTask, 1U, 0U);

    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    cqe.errorCode = 0x60004U;
    SetStarsResult(&kernTask, cqe);
    EXPECT_EQ(kernTask.errorCode, TS_ERROR_END_OF_SEQUENCE);
    TaskUnInitProc(&kernTask);
}

TEST_F(DavidTaskTest1, construct_davidsqe_for_stream_active)
{
    TaskInfo streamActiveTask = {};
    InitByStream(&streamActiveTask, stream_);

    rtError_t ret = RT_ERROR_NONE;
    uint32_t addr = 0x111;
    ((RawDevice*)(stream_->Device_()))->starsRegBaseAddr_ = reinterpret_cast<uint64_t>(&addr);
    ret = StreamActiveTaskInit(&streamActiveTask, stream_);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo* tsk = &streamActiveTask;
    rtDavidSqe_t* command = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    RtDavidStarsFunctionCallSqe sqe = command->fuctionCallSqe;
    ToConstructSqe(tsk, static_cast<void*>(command), sqeInfo);
    streamActiveTask.id = 0;
    rtDavidSqe_t* sqeAddr = (rtDavidSqe_t*)(&sqe);
    uint16_t pos = streamActiveTask.id;
    uint64_t oldSqAddr = stream_->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(&sqe);
    stream_->SetSqBaseAddr(newSqAddr);
    sqeAddr = reinterpret_cast<rtDavidSqe_t*>(stream_->GetSqBaseAddr() + (pos << SHIFT_SIX_SIZE));
    TaskSqeInfo sqeInfoAddr = {stream_->GetSqBaseAddr(), 0ULL};
    ToConstructSqe(tsk, static_cast<void*>(sqeAddr), sqeInfoAddr);
    EXPECT_EQ(sqe.header.type, RT_DAVID_SQE_TYPE_COND);
    EXPECT_EQ(sqe.csc, 1U);
    stream_->SetSqBaseAddr(oldSqAddr);
    free(command);
    command = nullptr;
}

static rtError_t MemcpyAsyncTaskInitV1Stub(TaskInfo* const taskInfo, void* memcpyAddrInfo, const uint64_t cpySize)
{
    MemcpyAsyncTaskInfo* memcpyAsyncTaskInfo = &(taskInfo->u.memcpyAsyncTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_MEMCPY;
    taskInfo->typeName = const_cast<char_t*>("MEMCPY_ASYNC");
    Stream* const stream = taskInfo->stream;
    const int32_t devId = static_cast<int32_t>(stream->Device_()->Id_());

    memcpyAsyncTaskInfo->dmaAddr.offsetAddr.devid = static_cast<uint32_t>(devId);
    memcpyAsyncTaskInfo->memcpyAddrInfo = memcpyAddrInfo;
    memcpyAsyncTaskInfo->size = cpySize;
    memcpyAsyncTaskInfo->copyType = RT_MEMCPY_ADDR_D2D_SDMA;
    memcpyAsyncTaskInfo->copyKind = RT_MEMCPY_RESERVED;
    return RT_ERROR_NONE;
}

TEST_F(DavidApiTest, test_memcpy_async_ptr_for_david)
{
    rtError_t error;
    rtStream_t stream;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    streamObj->SetSqMemAttr(false);
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)(malloc(sizeof(rtDavidSqe_t)));
    uint64_t oldSqAddr = streamObj->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    streamObj->SetSqBaseAddr(newSqAddr);
    MOCKER(MemcpyAsyncTaskInitV1).stubs().will(invoke(MemcpyAsyncTaskInitV1Stub));

    void* addr = (void*)0x100;
    ApiImplDavid apiImpl;
    streamObj->Context_()->SetCtxMode(STOP_ON_FAILURE);
    streamObj->Context_()->SetFailureError(RT_ERROR_CONTEXT_ABORT_ON_FAILURE);
    streamObj->SetFailureMode(STOP_ON_FAILURE);
    error = apiImpl.MemcpyAsyncPtr(addr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, streamObj, 0);
    EXPECT_EQ(error, RT_ERROR_CONTEXT_ABORT_ON_FAILURE);
    streamObj->SetSqBaseAddr(oldSqAddr);
    free(sqe);
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(DavidApiTest, test_judge_head_tail_pos_for_david0)
{
    rtError_t error;
    rtStream_t stream;
    rtEventStatus_t status;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);

    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);

    NpuDriver drv;
    struct halSqCqQueryInfo queryInfoIn = {};
    uint16_t head;

    queryInfoIn.type = DRV_NORMAL_TYPE;
    queryInfoIn.tsId = 0U;
    queryInfoIn.sqId = 1U;
    queryInfoIn.cqId = 1U;
    queryInfoIn.prop = DRV_SQCQ_PROP_SQ_HEAD;
    queryInfoIn.value[0] = 0x3;

    MOCKER(halSqCqQuery)
        .stubs()
        .with(mockcpp::any(), outBoundP(&queryInfoIn, sizeof(queryInfoIn)))
        .will(returnValue(DRV_ERROR_NONE));
    error = drv.GetSqHead(0U, 0U, 1U, head);
    EXPECT_EQ(error, RT_ERROR_NONE);
    TaskResManageDavid* taskRes = reinterpret_cast<TaskResManageDavid*>(davidStream->taskResMang_);
    uint16_t tail = taskRes->taskResATail_.Value();
    taskRes->taskResATail_.Set(2);
    davidStream->JudgeHeadTailPos(&status, 3);
    taskRes->taskResATail_.Set(tail);

    Device* dev = davidStream->Device_();
    davidStream->device_ = nullptr;
    davidStream->JudgeHeadTailPos(&status, 3);
    davidStream->device_ = dev;
    GlobalMockObject::reset();
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, test_judge_head_tail_pos_for_david00)
{
    rtError_t error;
    rtStream_t stream;
    rtEventStatus_t status;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);

    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);

    NpuDriver drv;
    struct halSqCqQueryInfo queryInfoIn = {};
    uint16_t head;

    queryInfoIn.type = DRV_NORMAL_TYPE;
    queryInfoIn.tsId = 0U;
    queryInfoIn.sqId = 1U;
    queryInfoIn.cqId = 1U;
    queryInfoIn.prop = DRV_SQCQ_PROP_SQ_HEAD;
    queryInfoIn.value[0] = 0x1;

    MOCKER(halSqCqQuery)
        .stubs()
        .with(mockcpp::any(), outBoundP(&queryInfoIn, sizeof(queryInfoIn)))
        .will(returnValue(DRV_ERROR_NONE));
    error = drv.GetSqHead(0U, 0U, 1U, head);
    EXPECT_EQ(error, RT_ERROR_NONE);
    TaskResManageDavid* taskRes = reinterpret_cast<TaskResManageDavid*>(davidStream->taskResMang_);
    uint16_t tail = taskRes->taskResATail_.Value();
    taskRes->taskResATail_.Set(2);
    davidStream->JudgeHeadTailPos(&status, 3);
    taskRes->taskResATail_.Set(tail);

    Device* dev = davidStream->Device_();
    davidStream->device_ = nullptr;
    davidStream->JudgeHeadTailPos(&status, 3);
    davidStream->device_ = dev;
    GlobalMockObject::reset();
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, test_judge_head_tail_pos_for_david1)
{
    rtError_t error;
    rtEvent_t event;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);

    error = rtEventCreateWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    eventObj->SetRecord(true);
    eventObj->Context_()->SetCtxMode(CONTINUE_ON_FAILURE);
    error = rtEventQueryStatus(event, &status);
    if (status == RT_EVENT_RECORDED) {
        EXPECT_EQ(status, RT_EVENT_RECORDED);
    } else {
        EXPECT_EQ(status, RT_EVENT_INIT);
    }

    eventObj->SetRecord(false);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, test_judge_head_tail_pos_for_david2)
{
    rtError_t error;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetSqHead).stubs().will(returnValue((int32_t)RT_ERROR_NONE));
    TaskResManageDavid* taskRes = reinterpret_cast<TaskResManageDavid*>(davidStream->taskResMang_);
    uint16_t tail = taskRes->taskResATail_.Value();
    davidStream->taskPosTail_.Set(2);
    davidStream->JudgeHeadTailPos(&status, 1);
    davidStream->taskPosTail_.Set(tail);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, test_judge_head_tail_pos_for_david3)
{
    rtError_t error;
    rtStream_t stream;
    rtEventStatus_t status;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetSqHead).stubs().will(returnValue((int32_t)RT_ERROR_NONE));
    TaskResManageDavid* taskRes = reinterpret_cast<TaskResManageDavid*>(davidStream->taskResMang_);
    uint16_t tail = taskRes->taskResATail_.Value();
    davidStream->taskPosTail_.Set(2);
    davidStream->JudgeHeadTailPos(&status, 3);
    davidStream->taskPosTail_.Set(tail);

    Device* dev = davidStream->Device_();
    davidStream->device_ = nullptr;
    davidStream->JudgeHeadTailPos(&status, 3);
    davidStream->device_ = dev;
    GlobalMockObject::reset();
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, test_query_wait_task_for_david0)
{
    rtError_t error;
    rtStream_t stream;
    uint32_t taskId = 0;
    bool isWaitFlag = false;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);

    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);

    error = davidStream->GetLastTaskIdFromRtsq(taskId);
    EXPECT_EQ(taskId, RT_ERROR_NONE);

    NpuDriver drv;
    struct halSqCqQueryInfo queryInfoIn = {};
    uint16_t head;

    queryInfoIn.type = DRV_NORMAL_TYPE;
    queryInfoIn.tsId = 0U;
    queryInfoIn.sqId = 1U;
    queryInfoIn.cqId = 1U;
    queryInfoIn.prop = DRV_SQCQ_PROP_SQ_HEAD;
    queryInfoIn.value[0] = 0x1;

    MOCKER(halSqCqQuery)
        .stubs()
        .with(mockcpp::any(), outBoundP(&queryInfoIn, sizeof(queryInfoIn)))
        .will(returnValue(DRV_ERROR_NONE));
    error = drv.GetSqHead(0U, 0U, 1U, head);
    EXPECT_EQ(error, RT_ERROR_NONE);
    TaskResManageDavid* taskRes = reinterpret_cast<TaskResManageDavid*>(davidStream->taskResMang_);
    uint16_t tail = taskRes->taskResATail_.Value();
    taskRes->taskResATail_.Set(2);
    davidStream->QueryWaitTask(isWaitFlag, 3);
    taskRes->taskResATail_.Set(tail);

    Device* dev = davidStream->Device_();
    davidStream->device_ = nullptr;
    davidStream->QueryWaitTask(isWaitFlag, 3);
    davidStream->device_ = dev;
    GlobalMockObject::reset();
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, test_query_wait_task_for_david1)
{
    rtError_t error;
    rtStream_t stream;
    bool isWaitFlag = false;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);

    struct halSqCqQueryInfo queryInfoIn = {};
    queryInfoIn.type = DRV_NORMAL_TYPE;
    queryInfoIn.tsId = 0U;
    queryInfoIn.sqId = 1U;
    queryInfoIn.cqId = 1U;
    queryInfoIn.prop = DRV_SQCQ_PROP_SQ_HEAD;
    queryInfoIn.value[0] = 0x4;

    MOCKER(halSqCqQuery)
        .stubs()
        .with(mockcpp::any(), outBoundP(&queryInfoIn, sizeof(queryInfoIn)))
        .will(returnValue(DRV_ERROR_NONE));
    TaskResManageDavid* taskRes = reinterpret_cast<TaskResManageDavid*>(davidStream->taskResMang_);
    uint16_t tail = taskRes->taskResATail_.Value();
    davidStream->taskPosTail_.Set(2);
    davidStream->QueryWaitTask(isWaitFlag, 3);
    davidStream->taskPosTail_.Set(tail);
    GlobalMockObject::reset();
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidApiTest, TestRtsDeviceGetCapabilityTaskIdBitWidthOnDavid)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    int32_t value = 0;

    rtError_t error = rtsDeviceGetCapability(0, RT_FEATURE_SYSTEM_TASKID_BIT_WIDTH, &value);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(value, 32);
}

TEST_F(DavidApiTest, test_query_wait_task_for_david2)
{
    rtError_t error;
    rtStream_t stream;
    bool isWaitFlag = false;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    Stream* davidStream = rt_ut::UnwrapOrNull<Stream>(stream);
    davidStream->SetSqMemAttr(false);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetSqHead).stubs().will(returnValue((int32_t)RT_ERROR_NONE));
    TaskResManageDavid* taskRes = reinterpret_cast<TaskResManageDavid*>(davidStream->taskResMang_);
    uint16_t tail = taskRes->taskResATail_.Value();
    davidStream->taskPosTail_.Set(2);
    davidStream->QueryWaitTask(isWaitFlag, 3);
    davidStream->taskPosTail_.Set(tail);
    GlobalMockObject::reset();
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(DavidTaskTest, test_sdma_mte_error)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    if (ctlInfo != nullptr) {
        ctlInfo->tail = 1;
        ctlInfo->head = 0;
        ctlInfo->magic = RINGBUFFER_MAGIC;
        ctlInfo->ringBufferLen = RINGBUFFER_LEN;
        ctlInfo->elementSize = RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;
        uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
        uintptr_t infoAddr =
            reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
        RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.comm.type = SDMA_ERROR;
        errorInfo->u.sdmaErrorInfo.comm.coreNum = 1;
        errorInfo->u.sdmaErrorInfo.sdma.starsInfoForDavid[0].cqeStatus = TS_SDMA_STATUS_POISON_ERROR;
        rtError_t error = errorProc->ProcessStarsOneElementInRingBuffer(ctlInfo, 0, 1);
        EXPECT_EQ(error, RT_ERROR_NONE);
        free(ctlInfo);
    }
    GlobalMockObject::verify();
    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
}

uint64_t g_simtStackPhySize = 0;
rtError_t NpuDriverDevMemAllocStub(NpuDriver* a, void** dptr, uint64_t size)
{
    if (dptr == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *dptr = (void*)malloc(size);
    if (*dptr == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    g_simtStackPhySize = size;
    return RT_ERROR_NONE;
}

rtError_t NpuDriverDevMemFreeStub(NpuDriver* a, void* dptr)
{
    if (dptr == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    free(dptr);
    g_simtStackPhySize = 0;
    return RT_ERROR_NONE;
}

TEST_F(DavidTaskTest, Subscribe_David)
{
    TaskInfo taskInfo = {};
    rtExceptionArgsInfo_t argsInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    AicTaskInfo* aicTaskInfo = &(taskInfo.u.aicTaskInfo);
    uint32_t infoAddr = 0U;
    aicTaskInfo->comm.args = &infoAddr;
    aicTaskInfo->inputArgsSize.infoAddr = &infoAddr;
    aicTaskInfo->comm.argsSize = 1U;
    GetExceptionArgs(&taskInfo, &argsInfo);
    EXPECT_EQ(argsInfo.sizeInfo.atomicIndex, aicTaskInfo->inputArgsSize.atomicIndex);
    EXPECT_EQ(argsInfo.argsize, aicTaskInfo->comm.argsSize);

    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, CheckTaskCanSend_device_down)
{
    rtCmoTaskInfo_t cmoTask = {0};
    cmoTask.opCode = RT_CMO_PREFETCH;
    cmoTask.qos = 1;
    cmoTask.partId = 1;
    rtStream_t stream;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_DEFAULT);
    EXPECT_EQ(res, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    Engine* engine = ((RawDevice*)(streamObj->Device_()))->Engine_();
    engine->GetDevice()->SetDevStatus(RT_ERROR_LOST_HEARTBEAT);
    rtError_t error = rtCmoTaskLaunch(&cmoTask, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_LOST_HEARTBEAT);
    engine->GetDevice()->SetDevStatus(RT_ERROR_NONE);
    rtStreamDestroy(stream);
}

TEST_F(DavidTaskTest, CheckTaskCanSend_abortStatus_abnormal)
{
    rtCmoTaskInfo_t cmoTask = {0};
    cmoTask.opCode = RT_CMO_PREFETCH;
    cmoTask.qos = 1;
    cmoTask.partId = 1;
    rtStream_t stream;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_DEFAULT);
    EXPECT_EQ(res, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    streamObj->Device_()->SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    rtError_t error = rtCmoTaskLaunch(&cmoTask, stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_DEVICE_TASK_ABORT);
    rtStreamDestroy(stream);
}

TEST_F(DavidTaskTest, get_connect_ub_flag_success)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    bool connectUbFlag = false;
    rtError_t err = GetConnectUbFlagFromDrv(0, connectUbFlag);
    EXPECT_EQ(err, RT_ERROR_NONE);
}

TEST_F(DavidTaskErrTest, get_connect_ub_flag_fail)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    bool connectUbFlag = false;
    rtError_t err = GetConnectUbFlagFromDrv(0, connectUbFlag);
    EXPECT_EQ(err, RT_ERROR_DRV_INPUT);
}

TEST_F(DavidTaskErrTest, get_connect_ub_flag_fail2)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtError_t err = rtInstance->InitSocVersion();
    EXPECT_EQ(err, RT_ERROR_DRV_INPUT);
}

TEST_F(DavidTaskTest, get_connect_ub_flag_fail4)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    MOCKER_CPP(&Runtime::InitSocVersionAndChipType).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t err = rtInstance->InitSocVersion();
    EXPECT_EQ(err, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, test_enter_failure0)
{
    rtStream_t stream;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_DEFAULT);
    EXPECT_EQ(res, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    streamObj->Context_()->SetCtxMode(STOP_ON_FAILURE);
    streamObj->EnterFailureAbort();
    EXPECT_EQ(streamObj->GetFailureMode(), 2);
    rtStreamDestroy(stream);
}

TEST_F(DavidTaskTest, test_enter_failure1)
{
    rtStream_t stream;
    rtError_t res = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_DEFAULT);
    ASSERT_EQ(res, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(streamObj, nullptr);
    streamObj->Context_()->SetCtxMode(CONTINUE_ON_FAILURE);
    Context* context = streamObj->Context_();
    streamObj->SetContext(nullptr);
    streamObj->EnterFailureAbort();
    EXPECT_EQ(streamObj->GetFailureMode(), 0);
    streamObj->SetContext(context);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, get_tseg_info_failed)
{
    Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER(halGetTsegInfoByVa).stubs().will(returnValue(1));
    rtError_t err = ((NpuDriver*)(driver_))->GetTsegInfoByVa(0, 0, 0, 0, nullptr);
    EXPECT_NE(err, RT_ERROR_NONE);
    MOCKER(halPutTsegInfo).stubs().will(returnValue(1));
    err = ((NpuDriver*)(driver_))->PutTsegInfo(0, nullptr);
    EXPECT_NE(err, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, rtDeviceGetHostAtomicCapabilities_pcie)
{
    rtError_t error;
    int32_t devId = 0;
    uint32_t capabilities[1] = {0};
    rtAtomicOperation operations[1] = {RT_ATOMIC_OPERATION_INTEGER_ADD};

    int64_t topoType = HOST_DEVICE_CONNECT_TYPE_PCIE;
    Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver_, &Driver::GetDevInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topoType, sizeof(topoType)))
        .will(returnValue(RT_ERROR_NONE));

    error = rtDeviceGetHostAtomicCapabilities(capabilities, operations, 1, devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(capabilities[0], 0U);
}

TEST_F(DavidTaskTest, rtDeviceGetHostAtomicCapabilities_ub)
{
    rtError_t error;
    int32_t devId = 0;
    uint32_t capabilities[21] = {0};
    rtAtomicOperation operations[21] = {
        RT_ATOMIC_OPERATION_INTEGER_ADD,
        RT_ATOMIC_OPERATION_INTEGER_MIN,
        RT_ATOMIC_OPERATION_INTEGER_MAX,
        RT_ATOMIC_OPERATION_INTEGER_INCREMENT,
        RT_ATOMIC_OPERATION_INTEGER_DECREMENT,
        RT_ATOMIC_OPERATION_AND,
        RT_ATOMIC_OPERATION_OR,
        RT_ATOMIC_OPERATION_XOR,
        RT_ATOMIC_OPERATION_EXCHANGE,
        RT_ATOMIC_OPERATION_CAS,
        RT_ATOMIC_OPERATION_FLOAT_ADD,
        RT_ATOMIC_OPERATION_FLOAT_MIN,
        RT_ATOMIC_OPERATION_FLOAT_MAX,
        RT_ATOMIC_OPERATION_DMA_ADD,
        RT_ATOMIC_OPERATION_DMA_MIN,
        RT_ATOMIC_OPERATION_DMA_MAX,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_ADD,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_MIN,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_MAX,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_CAS,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_EXCH};

    int64_t topoType = HOST_DEVICE_CONNECT_TYPE_UB;
    Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver_, &Driver::GetDevInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topoType, sizeof(topoType)))
        .will(returnValue(RT_ERROR_NONE));

    error = rtDeviceGetHostAtomicCapabilities(capabilities, operations, 21, devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    VerifyDavidAtomicCapabilities(capabilities, 21);
}

TEST_F(DavidTaskTest, rtDeviceGetP2PAtomicCapabilities_pix)
{
    rtError_t error;
    int32_t devId = 0;
    uint32_t capabilities[1] = {0};
    rtAtomicOperation operations[1] = {RT_ATOMIC_OPERATION_INTEGER_ADD};

    int64_t topoType = TOPOLOGY_PIX;
    Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver_, &Driver::GetPairDevicesInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topoType, sizeof(topoType)))
        .will(returnValue(RT_ERROR_NONE));

    error = rtDeviceGetP2PAtomicCapabilities(capabilities, operations, 1, devId, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(capabilities[0], 0U);
}

TEST_F(DavidTaskTest, rtDeviceGetP2PAtomicCapabilities_ub)
{
    rtError_t error;
    int32_t devId = 0;
    uint32_t capabilities[21] = {0};
    rtAtomicOperation operations[21] = {
        RT_ATOMIC_OPERATION_INTEGER_ADD,
        RT_ATOMIC_OPERATION_INTEGER_MIN,
        RT_ATOMIC_OPERATION_INTEGER_MAX,
        RT_ATOMIC_OPERATION_INTEGER_INCREMENT,
        RT_ATOMIC_OPERATION_INTEGER_DECREMENT,
        RT_ATOMIC_OPERATION_AND,
        RT_ATOMIC_OPERATION_OR,
        RT_ATOMIC_OPERATION_XOR,
        RT_ATOMIC_OPERATION_EXCHANGE,
        RT_ATOMIC_OPERATION_CAS,
        RT_ATOMIC_OPERATION_FLOAT_ADD,
        RT_ATOMIC_OPERATION_FLOAT_MIN,
        RT_ATOMIC_OPERATION_FLOAT_MAX,
        RT_ATOMIC_OPERATION_DMA_ADD,
        RT_ATOMIC_OPERATION_DMA_MIN,
        RT_ATOMIC_OPERATION_DMA_MAX,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_ADD,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_MIN,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_MAX,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_CAS,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_EXCH};

    int64_t topoType = TOPOLOGY_UB;
    Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver_, &Driver::GetPairDevicesInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topoType, sizeof(topoType)))
        .will(returnValue(RT_ERROR_NONE));

    error = rtDeviceGetP2PAtomicCapabilities(capabilities, operations, 21, devId, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    VerifyDavidAtomicCapabilities(capabilities, 21);
}

TEST_F(DavidTaskTest, GetCCUCredit_timeout_zero)
{
    uint16_t credit = GetCCUCredit(0);
    EXPECT_EQ(credit, RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT);
}

TEST_F(DavidTaskTest, GetCCUCredit_timeout_exceed_threshold)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->timeoutConfig_.isInit = true;
    rtInstance->timeoutConfig_.interval = 1.0;
    uint16_t credit = GetCCUCredit(UINT16_MAX);
    EXPECT_EQ(credit, RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT);
}

TEST_F(DavidTaskTest, GetCCUCredit_normal_timeout)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->timeoutConfig_.isInit = true;
    // 2^20 = 1048576
    rtInstance->timeoutConfig_.interval = 1048576;
    uint16_t credit = GetCCUCredit(2);
    EXPECT_NE(credit, RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT);
    EXPECT_NE(credit, 0);
}

TEST_F(DavidTaskTest, GetFastRingBufferErrorMap_check_mapping)
{
    std::unordered_map<uint32_t, std::unordered_map<uint32_t, uint32_t>> errorMap;
    GetFastRingBufferErrorMap(errorMap);

    EXPECT_TRUE(errorMap.find(RT_DAVID_SQE_TYPE_AIC) != errorMap.end());
    EXPECT_TRUE(errorMap[RT_DAVID_SQE_TYPE_AIC].find(TS_ERROR_TASK_EXCEPTION) != errorMap[RT_DAVID_SQE_TYPE_AIC].end());
    EXPECT_EQ(errorMap[RT_DAVID_SQE_TYPE_AIC][TS_ERROR_TASK_EXCEPTION], TS_ERROR_AICORE_EXCEPTION);

    EXPECT_TRUE(errorMap.find(RT_DAVID_SQE_TYPE_AIV) != errorMap.end());
    EXPECT_TRUE(errorMap[RT_DAVID_SQE_TYPE_AIV].find(TS_ERROR_TASK_EXCEPTION) != errorMap[RT_DAVID_SQE_TYPE_AIV].end());
    EXPECT_EQ(errorMap[RT_DAVID_SQE_TYPE_AIV][TS_ERROR_TASK_EXCEPTION], TS_ERROR_AICORE_EXCEPTION);

    EXPECT_TRUE(errorMap.find(RT_DAVID_SQE_TYPE_AICPU_H) != errorMap.end());
    EXPECT_TRUE(
        errorMap[RT_DAVID_SQE_TYPE_AICPU_H].find(TS_ERROR_TASK_EXCEPTION) != errorMap[RT_DAVID_SQE_TYPE_AICPU_H].end());
    EXPECT_EQ(errorMap[RT_DAVID_SQE_TYPE_AICPU_H][TS_ERROR_TASK_EXCEPTION], TS_ERROR_AICPU_EXCEPTION);

    EXPECT_TRUE(errorMap.find(RT_DAVID_SQE_TYPE_AICPU_D) != errorMap.end());
    EXPECT_TRUE(
        errorMap[RT_DAVID_SQE_TYPE_AICPU_D].find(TS_ERROR_TASK_EXCEPTION) != errorMap[RT_DAVID_SQE_TYPE_AICPU_D].end());
    EXPECT_EQ(errorMap[RT_DAVID_SQE_TYPE_AICPU_D][TS_ERROR_TASK_EXCEPTION], TS_ERROR_AICPU_EXCEPTION);

    EXPECT_TRUE(errorMap.find(RT_DAVID_SQE_TYPE_SDMA) != errorMap.end());
    EXPECT_TRUE(
        errorMap[RT_DAVID_SQE_TYPE_SDMA].find(TS_ERROR_TASK_EXCEPTION) != errorMap[RT_DAVID_SQE_TYPE_SDMA].end());
    EXPECT_EQ(errorMap[RT_DAVID_SQE_TYPE_SDMA][TS_ERROR_TASK_EXCEPTION], TS_ERROR_SDMA_ERROR);
}

TEST_F(DavidTaskTest, InitFastRingBuffer_basic)
{
    std::unique_ptr<char[]> buffer(new (std::nothrow) char[100]);
    memset_s(buffer.get(), 100, 0, 100);

    InitFastRingBuffer(buffer.get());

    DevRingBufferCtlInfo* ctrlInfo = RtPtrToPtr<DevRingBufferCtlInfo*>(buffer.get());
    EXPECT_EQ(ctrlInfo->magic, 0U);
    EXPECT_EQ(ctrlInfo->head, 0U);
    EXPECT_EQ(ctrlInfo->tail, 0U);
    EXPECT_EQ(ctrlInfo->ringBufferLen, 2U);
}

TEST_F(DavidTaskTest, ProcessReportFastRingBuffer_device_nullptr)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(nullptr);
    errorProc->ProcessReportFastRingBuffer();
    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, ProcessReportFastRingBuffer_addr_nullptr)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    errorProc->fastRingBufferAddr_ = nullptr;
    errorProc->ProcessReportFastRingBuffer();
    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, ProcessReportFastRingBuffer_with_valid_task)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    std::unique_ptr<char[]> buffer(new (std::nothrow) char[4096]);
    memset_s(buffer.get(), 4096, 0, 4096);

    DevRingBufferCtlInfo* ctrlInfo = RtPtrToPtr<DevRingBufferCtlInfo*>(buffer.get());
    ctrlInfo->magic = RINGBUFFER_MAGIC;
    ctrlInfo->head = 0U;
    ctrlInfo->tail = 1U;
    ctrlInfo->ringBufferLen = 2U;

    StarsV2OpExceptionInfo* starsReport = RtValueToPtr<StarsV2OpExceptionInfo*>(
        RtPtrToValue(buffer.get()) + sizeof(DevRingBufferCtlInfo) + sizeof(RingBufferElementInfo));
    starsReport->sqeType = RT_DAVID_SQE_TYPE_AIC;
    starsReport->streamId = 0U;
    starsReport->sqHead = 0U;
    starsReport->taskSn = 0U;
    starsReport->errorCode = TS_ERROR_TASK_EXCEPTION;

    TaskInfo taskInfo;
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.tid = 1U;
    InitByStream(&taskInfo, stream_);

    errorProc->fastRingBufferAddr_ = buffer.get();
    MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
    MOCKER(TaskFailCallBack).stubs().will(ignoreReturnValue());
    errorProc->ProcessReportFastRingBuffer();

    EXPECT_EQ(taskInfo.stream->GetErrCode(), TS_ERROR_AICORE_EXCEPTION);

    errorProc->fastRingBufferAddr_ = nullptr;
    delete errorProc;
    GlobalMockObject::verify();
}

// fast ringbuffer 反查任务已被回收：打印 task_sn 定位日志并推进 head，不上报回调。
TEST_F(DavidTaskTest, ProcessReportFastRingBuffer_task_recycled)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    std::unique_ptr<char[]> buffer(new (std::nothrow) char[4096]);
    memset_s(buffer.get(), 4096, 0, 4096);

    DevRingBufferCtlInfo* ctrlInfo = RtPtrToPtr<DevRingBufferCtlInfo*>(buffer.get());
    ctrlInfo->magic = RINGBUFFER_MAGIC;
    ctrlInfo->head = 0U;
    ctrlInfo->tail = 1U;
    ctrlInfo->ringBufferLen = 2U;

    StarsV2OpExceptionInfo* starsReport = RtValueToPtr<StarsV2OpExceptionInfo*>(
        RtPtrToValue(buffer.get()) + sizeof(DevRingBufferCtlInfo) + sizeof(RingBufferElementInfo));
    starsReport->sqeType = RT_DAVID_SQE_TYPE_AIC;
    starsReport->streamId = 0U;
    starsReport->sqHead = 3U;
    starsReport->taskSn = 7U;
    starsReport->errorCode = TS_ERROR_TASK_EXCEPTION;

    errorProc->fastRingBufferAddr_ = buffer.get();
    MOCKER(GetTaskInfo).stubs().will(returnValue(static_cast<TaskInfo*>(nullptr)));
    MOCKER(TaskFailCallBack).expects(never());
    errorProc->ProcessReportFastRingBuffer();

    EXPECT_EQ(ctrlInfo->head, 1U);

    errorProc->fastRingBufferAddr_ = nullptr;
    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_guard_non_fusion_task_type)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.tid = 1U;
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_EXCEPTION;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_TASK_EXCEPTION);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_guard_non_fusion_sqe_type)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_AIC;
    report.errorCode = TS_ERROR_TASK_EXCEPTION;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_TASK_EXCEPTION);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_aicore_exception)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    taskInfo.u.fusionKernelTask.sqeSubType = (1U << 2);
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_EXCEPTION;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_AICORE_EXCEPTION);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_aicore_timeout)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    taskInfo.u.fusionKernelTask.sqeSubType = (1U << 2);
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_TIMEOUT;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_AICORE_TIMEOUT);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_ccu_exception)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    taskInfo.u.fusionKernelTask.sqeSubType = 0x18U;
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_EXCEPTION;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_CCU_EXCEPTION);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_ccu_timeout)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    taskInfo.u.fusionKernelTask.sqeSubType = 0x18U;
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_TIMEOUT;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_CCU_TIMEOUT);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_aicpu_exception)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    taskInfo.u.fusionKernelTask.sqeSubType = 0x01U;
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_EXCEPTION;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_AICPU_EXCEPTION);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_aicpu_timeout)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    taskInfo.u.fusionKernelTask.sqeSubType = 0x01U;
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_TIMEOUT;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_AICPU_TIMEOUT);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, MapFusionTaskErrorCode_no_matching_sub_task)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    taskInfo.tid = 1U;
    taskInfo.u.fusionKernelTask.sqeSubType = 0x02U;
    InitByStream(&taskInfo, stream_);

    StarsV2OpExceptionInfo report = {};
    report.sqeType = RT_DAVID_SQE_TYPE_FUSION;
    report.errorCode = TS_ERROR_TASK_EXCEPTION;

    errorProc->MapFusionTaskErrorCode(&taskInfo, &report);
    EXPECT_EQ(report.errorCode, TS_ERROR_TASK_EXCEPTION);

    delete errorProc;
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, SetStarsResultForFusionKernelTask_aicore_exception)
{
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    InitByStream(&taskInfo, stream_);
    taskInfo.errorCode = 0U;

    rtCqReport_t logicCq = {};
    logicCq.errorType = 0x01U;
    logicCq.errorCode = 0x00000400U;

    SetStarsResultForFusionKernelTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_AICORE_EXCEPTION);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, SetStarsResultForFusionKernelTask_aicpu_exception)
{
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    InitByStream(&taskInfo, stream_);
    taskInfo.errorCode = 0U;

    rtCqReport_t logicCq = {};
    logicCq.errorType = 0x01U;
    logicCq.errorCode = 0x00000044U;

    SetStarsResultForFusionKernelTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_AICPU_EXCEPTION);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, SetStarsResultForFusionKernelTask_ccu_exception)
{
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    InitByStream(&taskInfo, stream_);
    taskInfo.errorCode = 0U;

    rtCqReport_t logicCq = {};
    logicCq.errorType = 0x01U;
    logicCq.errorCode = 0x00044000U;

    SetStarsResultForFusionKernelTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_CCU_EXCEPTION);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, SetStarsResultForFusionKernelTask_no_matching_subsys)
{
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    InitByStream(&taskInfo, stream_);
    taskInfo.errorCode = 0U;

    rtCqReport_t logicCq = {};
    logicCq.errorType = 0x01U;
    logicCq.errorCode = 0U;

    SetStarsResultForFusionKernelTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_TASK_EXCEPTION);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, SetStarsResultForFusionKernelTask_timeout)
{
    TaskInfo taskInfo = {};
    memset_s(&taskInfo, sizeof(TaskInfo), 0, sizeof(TaskInfo));
    InitByStream(&taskInfo, stream_);
    taskInfo.errorCode = 0U;

    rtCqReport_t logicCq = {};
    logicCq.errorType = 0x04U;
    logicCq.errorCode = 0x00000400U;

    SetStarsResultForFusionKernelTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_TASK_TIMEOUT);
    GlobalMockObject::verify();
}

TEST_F(DavidTaskTest, ClearFastRingBuffer_basic)
{
    std::unique_ptr<char[]> buffer(new (std::nothrow) char[100]);
    memset_s(buffer.get(), 100, 0, 100);
    DeviceErrorProc* errorProc = new DeviceErrorProc(dev_);
    errorProc->fastRingBufferAddr_ = buffer.get();
    DevRingBufferCtlInfo* ctrlInfo = RtPtrToPtr<DevRingBufferCtlInfo*>(buffer.get());
    ctrlInfo->tail = 1U;
    errorProc->ProcClearFastRingBuffer();
    EXPECT_EQ(ctrlInfo->head, 1U);
}

TEST_F(DavidTaskTest, LoadArgsInfoForAicpuKernelTask_LoadFailed)
{
    rtError_t error = RT_ERROR_NONE;
    TaskInfo kernTask = {};
    InitByStream(&kernTask, stream_);

    uint64_t arg = 0x123456789;
    rtArgsEx_t argsInfo = {};
    argsInfo.isNoNeedH2DCopy = 1U;
    argsInfo.args = &arg;
    argsInfo.argsSize = 2048U; // 超过 RTS_LITE_PCIE_BAR_COPY_SIZE_NEW (1024)，触发 Load 失败

    AicpuTaskInit(&kernTask, 1, 1);
    kernTask.u.aicpuTaskInfo.argsInfo = &argsInfo;
    stream_->isHasPcieBar_ = true;
    stream_->taskResMang_->taskRes_[0].copyDev = (void*)1000;

    error = LoadArgsInfo(&kernTask, stream_, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    TaskUnInitProc(&kernTask);
}

TEST_F(DavidTaskTest, GetPageFaultCount_stub_no_support)
{
    MOCKER(NpuDriver::GetPageFaultCount).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->ReportPageFaultProc();
    EXPECT_EQ(rtInstance->pageFaultSupportFlag_, false);
}

// 驱动不支持 INFO_TYPE_REAL_TIME 查询时，GetDeviceCurrentTime 返回 0 并打印 INFO 日志
TEST_F(DavidTaskTest, GetDeviceCurrentTime_driver_not_support)
{
    Driver* driver = dev_->Driver_();
    MOCKER_CPP_VIRTUAL((NpuDriver*)driver, &NpuDriver::GetDevInfo)
        .stubs()
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    int64_t currTime = dev_->GetDeviceCurrentTime();
    EXPECT_EQ(currTime, 0);
    GlobalMockObject::verify();
}

static TaskWqeRecord MakeTaskWqeRecordForTest(uint32_t count)
{
    TaskWqeRecord record;
    record.wqeCount = count;
    TaskJettySlice slice;
    slice.jettyHandle = 1ULL;
    slice.wqeCount = count;
    record.jettySlices.push_back(slice);
    return record;
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_NullStream)
{
    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(nullptr, &context);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_NullContext)
{
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_EmptyTaskWqeRecords)
{
    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_TaskInfoNullSkipped)
{
    RawDevice* const rawDev = static_cast<RawDevice*>(dev_);
    auto originalJettyManager = std::move(rawDev->jettyManager_);
    rawDev->jettyManager_ = std::make_unique<JettyManager>(dev_->Id_());
    ScopeGuard restoreJettyManager([&]() { rawDev->jettyManager_ = std::move(originalJettyManager); });
    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    context.taskWqeRecords.push_back({nullptr, MakeTaskWqeRecordForTest(1U)});
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_JettyManagerNull)
{
    RawDevice* const rawDev = static_cast<RawDevice*>(dev_);
    auto originalJettyManager = std::move(rawDev->jettyManager_);
    ScopeGuard restoreJettyManager([&]() { rawDev->jettyManager_ = std::move(originalJettyManager); });
    TaskInfo taskInfo = {};
    taskInfo.sqeNum = 1U;
    taskInfo.stream = stream_;
    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    context.taskWqeRecords.push_back({&taskInfo, MakeTaskWqeRecordForTest(1U)});

    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.pi, 0U);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_JettyInfoFieldsUpdated)
{
    RawDevice* const rawDev = static_cast<RawDevice*>(dev_);
    auto originalJettyManager = std::move(rawDev->jettyManager_);
    rawDev->jettyManager_ = std::make_unique<JettyManager>(dev_->Id_());
    ScopeGuard restoreJettyManager([&]() { rawDev->jettyManager_ = std::move(originalJettyManager); });
    TaskInfo taskInfo = {};
    taskInfo.sqeNum = 1U;
    taskInfo.stream = stream_;
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.id = 0;
    taskInfo.pos = 0;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.size = 64;

    uint8_t sqeBuffer[SQE_SIZE_PER_TASK_MAX] = {};
    const bool oldSoftwareSqEnable = stream_->isSoftwareSqEnable_;
    uint8_t* const oldSqeBuffer = stream_->sqeBuffer_;
    const uint64_t oldSqeBufferSize = stream_->sqeBufferSize_;
    ScopeGuard restoreSqeBuffer([&]() {
        stream_->sqeBuffer_ = oldSqeBuffer;
        stream_->sqeBufferSize_ = oldSqeBufferSize;
        stream_->isSoftwareSqEnable_ = oldSoftwareSqEnable;
    });
    stream_->isSoftwareSqEnable_ = false;
    stream_->sqeBuffer_ = sqeBuffer;
    stream_->sqeBufferSize_ = sizeof(sqeBuffer);

    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    context.taskWqeRecords.push_back({&taskInfo, MakeTaskWqeRecordForTest(1U)});
    JettyInfo jettyInfo = {};
    jettyInfo.jettyId = 10;
    jettyInfo.dieId = 5;
    jettyInfo.functionId = 3;

    MOCKER_CPP(&JettyManager::GetJettyInfoByHandle)
        .stubs()
        .with(eq(static_cast<uint64_t>(1U)), outBound(jettyInfo))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.jettyId, 10);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.dieId, 5);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.functionId, 3);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.pi, 1);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_MultipleTasks)
{
    RawDevice* const rawDev = static_cast<RawDevice*>(dev_);
    auto originalJettyManager = std::move(rawDev->jettyManager_);
    rawDev->jettyManager_ = std::make_unique<JettyManager>(dev_->Id_());
    ScopeGuard restoreJettyManager([&]() { rawDev->jettyManager_ = std::move(originalJettyManager); });
    TaskInfo taskInfo0 = {};
    taskInfo0.sqeNum = 1U;
    taskInfo0.stream = stream_;
    taskInfo0.type = TS_TASK_TYPE_MEMCPY;
    taskInfo0.id = 0;
    taskInfo0.pos = 0;
    taskInfo0.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo0.u.memcpyAsyncTaskInfo.size = 64;

    uint8_t sqeBuffer[SQE_SIZE_PER_TASK_MAX] = {};
    const bool oldSoftwareSqEnable = stream_->isSoftwareSqEnable_;
    uint8_t* const oldSqeBuffer = stream_->sqeBuffer_;
    const uint64_t oldSqeBufferSize = stream_->sqeBufferSize_;
    ScopeGuard restoreSqeBuffer([&]() {
        stream_->sqeBuffer_ = oldSqeBuffer;
        stream_->sqeBufferSize_ = oldSqeBufferSize;
        stream_->isSoftwareSqEnable_ = oldSoftwareSqEnable;
    });
    stream_->isSoftwareSqEnable_ = false;
    stream_->sqeBuffer_ = sqeBuffer;
    stream_->sqeBufferSize_ = sizeof(sqeBuffer);

    TaskInfo taskInfo1 = taskInfo0;
    taskInfo1.id = 1U;
    taskInfo1.pos = 1U;
    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    context.taskWqeRecords.push_back({&taskInfo0, MakeTaskWqeRecordForTest(2U)});
    context.taskWqeRecords.push_back({&taskInfo1, MakeTaskWqeRecordForTest(3U)});
    context.taskWqeRecords.back().second.hostWqeBufferFirstPos = 2U;
    JettyInfo jettyInfo = {};
    jettyInfo.jettyId = 20;
    jettyInfo.dieId = 8;
    jettyInfo.functionId = 7;

    MOCKER_CPP(&JettyManager::GetJettyInfoByHandle)
        .stubs()
        .with(eq(static_cast<uint64_t>(1U)), outBound(jettyInfo))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.jettyId, 20);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.dieId, 8);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.functionId, 7);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.pi, 2U);
    EXPECT_EQ(taskInfo1.u.memcpyAsyncTaskInfo.ubDma.pi, 3U);
    EXPECT_EQ(taskInfo1.u.memcpyAsyncTaskInfo.ubDma.jettyId, 20U);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_PartialNullTaskInfo)
{
    RawDevice* const rawDev = static_cast<RawDevice*>(dev_);
    auto originalJettyManager = std::move(rawDev->jettyManager_);
    rawDev->jettyManager_ = std::make_unique<JettyManager>(dev_->Id_());
    ScopeGuard restoreJettyManager([&]() { rawDev->jettyManager_ = std::move(originalJettyManager); });
    TaskInfo taskInfo0 = {};
    taskInfo0.sqeNum = 1U;
    taskInfo0.stream = stream_;
    taskInfo0.type = TS_TASK_TYPE_MEMCPY;
    taskInfo0.id = 0;
    taskInfo0.pos = 0;
    taskInfo0.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;

    uint8_t sqeBuffer[SQE_SIZE_PER_TASK_MAX] = {};
    const bool oldSoftwareSqEnable = stream_->isSoftwareSqEnable_;
    uint8_t* const oldSqeBuffer = stream_->sqeBuffer_;
    const uint64_t oldSqeBufferSize = stream_->sqeBufferSize_;
    ScopeGuard restoreSqeBuffer([&]() {
        stream_->sqeBuffer_ = oldSqeBuffer;
        stream_->sqeBufferSize_ = oldSqeBufferSize;
        stream_->isSoftwareSqEnable_ = oldSoftwareSqEnable;
    });
    stream_->isSoftwareSqEnable_ = false;
    stream_->sqeBuffer_ = sqeBuffer;
    stream_->sqeBufferSize_ = sizeof(sqeBuffer);

    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    context.taskWqeRecords.push_back({&taskInfo0, MakeTaskWqeRecordForTest(1U)});
    context.taskWqeRecords.push_back({nullptr, MakeTaskWqeRecordForTest(2U)});
    JettyInfo jettyInfo = {};
    jettyInfo.jettyId = 15;
    jettyInfo.dieId = 3;
    jettyInfo.functionId = 2;

    MOCKER_CPP(&JettyManager::GetJettyInfoByHandle)
        .stubs()
        .with(eq(static_cast<uint64_t>(1U)), outBound(jettyInfo))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.jettyId, 15);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.dieId, 3);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.functionId, 2);
    EXPECT_EQ(taskInfo0.u.memcpyAsyncTaskInfo.ubDma.pi, 1);
}

TEST_F(DavidTaskTest, UpdateUbdmaSqeWithJettyInfo_ClearsHeadUpdate)
{
    RawDevice* const rawDev = static_cast<RawDevice*>(dev_);
    auto originalJettyManager = std::move(rawDev->jettyManager_);
    rawDev->jettyManager_ = std::make_unique<JettyManager>(dev_->Id_());
    ScopeGuard restoreJettyManager([&]() { rawDev->jettyManager_ = std::move(originalJettyManager); });
    TaskInfo taskInfo = {};
    taskInfo.sqeNum = 3U;
    taskInfo.stream = stream_;
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.id = 0;
    taskInfo.pos = 0;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.size = 64;

    uint8_t sqeBuffer[SQE_SIZE_PER_TASK_MAX] = {};
    const bool oldSoftwareSqEnable = stream_->isSoftwareSqEnable_;
    uint8_t* const oldSqeBuffer = stream_->sqeBuffer_;
    const uint64_t oldSqeBufferSize = stream_->sqeBufferSize_;
    ScopeGuard restoreSqeBuffer([&]() {
        stream_->sqeBuffer_ = oldSqeBuffer;
        stream_->sqeBufferSize_ = oldSqeBufferSize;
        stream_->isSoftwareSqEnable_ = oldSoftwareSqEnable;
    });
    stream_->isSoftwareSqEnable_ = false;
    stream_->sqeBuffer_ = sqeBuffer;
    stream_->sqeBufferSize_ = sizeof(sqeBuffer);
    auto* const oldSqe = reinterpret_cast<rtDavidSqe_t*>(sqeBuffer);
    oldSqe->commonSqe.sqeHeader.headUpdate = 1U;
    rtDavidSqe_t unusedSqes[2] = {};
    for (uint32_t i = 1U; i < taskInfo.sqeNum; ++i) {
        auto* const reservedSqe = reinterpret_cast<rtDavidSqe_t*>(sqeBuffer + i * SQE_SIZE_UNIT);
        ConstructDavidPlaceHolderSqe(&taskInfo, reservedSqe, TaskSqeInfo{});
        unusedSqes[i - 1U] = *reservedSqe;
    }

    StreamJettyContext context;
    context.jettyType = JettyType::JETTY_TYPE_H2D;
    context.taskWqeRecords.push_back({&taskInfo, MakeTaskWqeRecordForTest(1U)});
    JettyInfo jettyInfo = {};
    jettyInfo.jettyId = 1;
    jettyInfo.dieId = 1;
    jettyInfo.functionId = 1;

    MOCKER_CPP(&JettyManager::GetJettyInfoByHandle)
        .stubs()
        .with(eq(static_cast<uint64_t>(1U)), outBound(jettyInfo))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.jettyId, 1);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.dieId, 1);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.functionId, 1);
    EXPECT_EQ(oldSqe->commonSqe.sqeHeader.headUpdate, 0U);
    EXPECT_EQ(oldSqe->davidUbdmaDbSqe.piValue1, 1U);
    for (uint32_t i = 1U; i < taskInfo.sqeNum; ++i) {
        const auto* const reservedSqe = reinterpret_cast<const rtDavidSqe_t*>(sqeBuffer + i * SQE_SIZE_UNIT);
        EXPECT_EQ(reservedSqe->commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(std::memcmp(reservedSqe, &unusedSqes[i - 1U], sizeof(rtDavidSqe_t)), 0);
    }
}

TEST_F(DavidTaskTest, LaunchKernelArgsLog_UnhandledValuesKeepUnsignedWidth)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    ApiImplDavid impl;
    Stream stream(Runtime::Instance()->CurrentContext()->Device_(), 0);
    RtArgsWithType args = {};
    args.type = static_cast<ArgsType>(-1);
    TaskCfg cfg = {};
    ClearLastDlogRecordLine();
    // Unsupported argument types are rejected after their original unsigned value is logged.
    EXPECT_EQ(impl.LaunchKernelByArgsWithType(nullptr, 32U, &stream, &args, cfg), RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("blockDim=32, argsType=UNKNOWN(4294967295)."));
#else
    EXPECT_TRUE(DlogRecordContains("blockDim=32, argsType=4294967295."));
#endif
    EXPECT_EQ(args.type, static_cast<ArgsType>(-1));
}

TEST_F(DavidTaskTest, DeviceFaultLog_UsesDefaultAndUnknownNames)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    const DeviceFaultType previous = device->GetDeviceFaultType();
    ApiImplDavid david;
    for (const DeviceFaultType type : {DeviceFaultType::NO_ERROR, static_cast<DeviceFaultType>(UINT8_MAX)}) {
        device->SetDeviceFaultType(type);
        rtErrorInfo info = {};
        ClearLastDlogRecordLine();
        EXPECT_EQ(david.GetErrorVerbose(device->Id_(), &info), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
        EXPECT_TRUE(DlogRecordContains(
            type == DeviceFaultType::NO_ERROR ? "device_id=0, type=NO_ERROR(7)" : "device_id=0, type=UNKNOWN(255)"));
#else
        EXPECT_TRUE(
            DlogRecordContains(type == DeviceFaultType::NO_ERROR ? "device_id=0, type=7" : "device_id=0, type=255"));
#endif
    }
    device->SetDeviceFaultType(previous);
}
