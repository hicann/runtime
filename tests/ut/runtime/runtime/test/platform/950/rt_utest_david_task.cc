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
#include <cstring>
#include <iostream>
#include <thread>
#include <unistd.h>
#include <fstream>
#include <cstdio>
#include <vector>
#include <limits>
#include <memory>

#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "rt_external_mem.h"
#include <map>
#include <string>
#include "gtest/gtest.h"
#include "../../common/rt_utest_errmsg_helper.hpp"
#include "mockcpp/mockcpp.hpp"
#include "nlohmann/json.hpp"
#define private public
#define protected public
#include "api.hpp"
#include "api_impl.hpp"
#include "api_impl_david.hpp"
#include "api_decorator.hpp"
#include "aicpu_timeout_control.h"
#include "engine.hpp"
#include "cond_c.hpp"
#include "task_res.hpp"
#include "task.hpp"
#include "stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "scheduler.hpp"
#include "runtime.hpp"
#include "event.hpp"
#include "event_david.hpp"
#include "raw_device.hpp"
#include "task_info.hpp"
#include "event_task.h"
#include "context.hpp"
#include "stream_david.hpp"
#include "stars_david.hpp"
#include "stars_david_task.hpp"
#include "stream_jetty_handler.h"
#include "task_david.hpp"
#include "notify.hpp"
#include "device_error_proc.hpp"
#undef private
#undef protected
#include "../../common/rt_utest_task_state_errmsg_fixture.hpp"
#include "event_c.hpp"
#include "notify_c.hpp"
#include "stream_c.hpp"
#include "cond_c.hpp"
#include "aicpu_c.hpp"
#include "aix_c.hpp"
#include "kernel.hpp"
#include "program.hpp"
#include "memcpy_c.hpp"
#include "model_c.hpp"
#include "jetty_manager.h"
#include "task_recycle.hpp"
#include "securec.h"
#include "npu_driver.hpp"
#include "osal.hpp"
#include "task_submit.hpp"
#include "thread_local_container.hpp"
#include "../../rt_utest_config_define.hpp"
#include "task_res_da.hpp"
#include "stars_model_execute_cond_isa_define.hpp"
#include "stars_cond_isa_helper.hpp"
#include "cond_op_manager.hpp"
#include "rt_unwrap.h"
#include "rt_capture_model_mock_helper.hpp"
#include "davinci_kernel_task.h"
#include "task_scheduler_error.h"
#include "capture_adapt.hpp"
#include "program.hpp"
#include "fusion_c.hpp"
#include "aix_c.hpp"
#include "memory_task.h"
#include "memory_c.hpp"
#include "memset_common.h"
#include "cc_manager.h"
#include "stream_task.h"
#include "runtime_task_manager.h"
#include "notify_task.h"
#include "inner_kernel.h"
#include "device_debug_c.hpp"
#include "inner_thread_local.hpp"
#include "model_maintaince_task.h"
#include "model_to_aicpu_task.h"
#include "capture_model.hpp"
#include "sq_exec_times_addr_task.h"
#include "model_execute_task.h"
#include "cond_handle/cond_handle.hpp"
#include "aclgraph_cond_task.h"
#include "runtime/rt_inner_model.h"
#include "capture_model_utils.hpp"
#include "logic_sq.hpp"
#include "aic_aiv_sqe_common.hpp"
#include "david_sqe_adapter.hpp"
#include "davinci_multiple_task.h"
#include "kernel_utils.hpp"
#include "ini_parse_utils.h"

using namespace testing;
using namespace cce::runtime;

extern int32_t stubPlatformManagerV2GetSocSpec(
    const std::string& socVersion, const std::string& label, const std::string& key, std::string& value);

namespace {
int32_t GetDebugMemorySocSpec(
    const std::string& socVersion, const std::string& label, const std::string& key, std::string& value)
{
    if ((label != "AICoreSpec") || (socVersion == "missing")) {
        return RT_ERROR_NOT_FOUND;
    }
    if (socVersion == "query_error") {
        return RT_ERROR_INVALID_VALUE;
    }
    if (socVersion == "valid") {
        const std::map<std::string, std::string> sizes = {
            {"l0_a_size", "32768"},
            {"l0_b_size", "131072"},
            {"l0_c_size", "524288"},
            {"l1_size", "1048576"},
            {"ub_size", "253952"}};
        const auto it = sizes.find(key);
        if (it == sizes.end()) {
            return RT_ERROR_NOT_FOUND;
        }
        value = it->second;
    } else if (socVersion == "partial") {
        if (key != "ub_size") {
            return RT_ERROR_NOT_FOUND;
        }
        value = "253952";
    } else {
        value = socVersion;
    }
    return RT_ERROR_NONE;
}

} // namespace

TEST(DavidAicpuSqeLayoutTest, KernelUserDataPreservesWireWords)
{
    rtDavidSqe_t sqe = {};
    auto& userData = sqe.aicpuSqe.usrData;
    userData.taskSoAddrLow = 0x11223344U;
    userData.taskSoAddrHigh = 0x5566U;
    userData.res4 = 0x7788U;
    userData.paramAddrLow = 0x99AABBCCU;
    userData.paramAddrHigh = 0xDDEEU;
    userData.res5 = 0x1234U;
    userData.taskNameStrPtrLow = 0x13572468U;
    userData.taskNameStrPtrHigh = 0xABCDU;
    userData.res6 = 0x5678U;
    userData.pL2ctrlLow = 0x10203040U;
    userData.pL2ctrlHigh = 0x9ABCU;
    userData.overflowEn = 1U;
    userData.dumpEn = 1U;
    userData.debugDumpEn = 1U;
    userData.res7 = 0x1A2BU;
    userData.extraFieldLow = 0xCAFEBABEU;
    userData.extraFieldHigh = 0xDEADBEEFU;

    const uint32_t expected[16] = {0U,          0U,          0U,          0U,          0x11223344U, 0x77885566U,
                                   0x99AABBCCU, 0x1234DDEEU, 0x13572468U, 0x5678ABCDU, 0x10203040U, 0xD15F9ABCU,
                                   0xCAFEBABEU, 0xDEADBEEFU, 0U,          0U};
    EXPECT_EQ(std::memcmp(&sqe, expected, sizeof(sqe)), 0);
}

TEST(DavidAicpuSqeLayoutTest, ControlUserDataPreservesMessageLengths)
{
    rtDavidSqe_t sqe = {};
    auto& control = sqe.aicpuControlSqe;
    control.usrData.pid = 0x11223344U;
    control.usrData.vfId = 0x22U;
    control.usrData.tid = 0x33U;
    control.usrData.tsId = 0x44U;

    control.usrData.cmdType = static_cast<uint8_t>(TS_AICPU_MSG_VERSION);
    control.usrData.u.msgVersion.magicNum = 0x5A5AU;
    control.usrData.u.msgVersion.version = 1U;
    control.usrDataLen = 12U;
    const uint32_t versionWords[6] = {0x11223344U, 0x44332200U, 0x00015A5AU, 0U, 0U, 0U};
    EXPECT_EQ(control.usrDataLen, 12U);
    EXPECT_EQ(std::memcmp(&(control.usrData), versionWords, sizeof(versionWords)), 0);

    control.usrData.u = {};
    control.usrData.cmdType = static_cast<uint8_t>(TS_AICPU_TIMEOUT_CONFIG);
    control.usrData.u.timeoutCfg.opWaitTimeoutEn = 1U;
    control.usrData.u.timeoutCfg.opExecuteTimeoutEn = 1U;
    control.usrData.u.timeoutCfg.opWaitTimeout = 0x10203040U;
    control.usrData.u.timeoutCfg.opExecuteTimeout = 0x50607080U;
    control.usrDataLen = 20U;
    const uint32_t timeoutWords[6] = {0x11223344U, 0x44332208U, 0x00000003U, 0x10203040U, 0x50607080U, 0U};
    EXPECT_EQ(control.usrDataLen, 20U);
    EXPECT_EQ(std::memcmp(&(control.usrData), timeoutWords, sizeof(timeoutWords)), 0);

    control.usrData.u = {};
    control.usrData.cmdType = static_cast<uint8_t>(TS_AICPU_MODEL_OPERATE);
    control.usrData.u.modelOperate.modelInfoAddrLow = 0xAABBCCDDU;
    control.usrData.u.modelOperate.modelInfoAddrHigh = 0x1234U;
    control.usrData.u.modelOperate.streamId = 0x5678U;
    control.usrData.u.modelOperate.modelId = 0x9ABCU;
    control.usrData.u.modelOperate.cmdType = 0x21U;
    control.usrDataLen = 24U;
    const uint32_t modelWords[6] = {0x11223344U, 0x44332201U, 0xAABBCCDDU, 0x00001234U, 0x9ABC5678U, 0x21U};
    EXPECT_EQ(control.usrDataLen, 24U);
    EXPECT_EQ(std::memcmp(&(control.usrData), modelWords, sizeof(modelWords)), 0);
}

using NothrowNewFunc = void* (*)(size_t, const std::nothrow_t&);

static void* NothrowNewFail(size_t size, const std::nothrow_t& tag)
{
    UNUSED(size);
    UNUSED(tag);
    return nullptr;
}

namespace {
std::vector<RtDebugSendInfo> g_davidDebugRequests;
uint32_t g_hostMemFreeCount = 0U;

rtError_t CountHostMemFree(Driver* const driver, void* const hostAddr)
{
    UNUSED(driver);
    UNUSED(hostAddr);
    ++g_hostMemFreeCount;
    return RT_ERROR_NONE;
}

struct UbMemcpyCall {
    void* dst;
    uint64_t destMax;
    const void* src;
    uint64_t size;
    rtMemcpyKind_t kind;
};

std::vector<addr_range> g_addrRanges;
std::vector<UbMemcpyCall> g_ubMemcpyCalls;
uint64_t g_ubMemcpyMaxRealSize = UINT64_MAX;
uint64_t g_queriedHostAddr = 0U;
uint64_t g_queriedCopySize = 0U;

rtError_t GetAddrRangesStub(
    uint32_t devId, uint64_t hostAddr, uint64_t cpySize, struct addr_range* outRange, uint32_t* outRangeCnt)
{
    UNUSED(devId);
    g_queriedHostAddr = hostAddr;
    g_queriedCopySize = cpySize;
    if (*outRangeCnt < g_addrRanges.size()) {
        return RT_ERROR_INVALID_VALUE;
    }
    for (size_t i = 0U; i < g_addrRanges.size(); ++i) {
        outRange[i] = g_addrRanges[i];
    }
    *outRangeCnt = static_cast<uint32_t>(g_addrRanges.size());
    return RT_ERROR_NONE;
}

rtError_t RecordUbMemcpyAsyncStub(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t cpySize, const rtMemcpyKind_t kind,
    Stream* const stm, uint64_t* const realSize, const std::shared_ptr<void>& guardMem,
    const rtTaskCfgInfo_t* const cfgInfo, const rtD2DAddrCfgInfo_t* const addrCfg, MemcpyCaptureArgs* const captureArgs)
{
    UNUSED(captureArgs);
    UNUSED(stm);
    UNUSED(guardMem);
    UNUSED(cfgInfo);
    UNUSED(addrCfg);
    g_ubMemcpyCalls.push_back({dst, destMax, src, cpySize, kind});
    *realSize = (cpySize > g_ubMemcpyMaxRealSize) ? g_ubMemcpyMaxRealSize : cpySize;
    return RT_ERROR_NONE;
}

void ResetUbMemcpyStubState()
{
    g_addrRanges.clear();
    g_ubMemcpyCalls.clear();
    g_ubMemcpyMaxRealSize = UINT64_MAX;
    g_queriedHostAddr = 0U;
    g_queriedCopySize = 0U;
}

rtError_t RecordDavidDebugRequest(
    Driver* const driver, const uint32_t sqId, uint8_t* const sqe, const uint32_t deviceId, const uint32_t tsId)
{
    UNUSED(driver);
    UNUSED(sqId);
    UNUSED(deviceId);
    UNUSED(tsId);
    g_davidDebugRequests.push_back(*RtPtrToPtr<RtDebugSendInfo*>(sqe));
    return RT_ERROR_NONE;
}

rtError_t SetInvalidDavidDebugReport(
    Driver* const driver, const uint32_t devId, const uint32_t tsId, const uint32_t cqId, uint8_t* const report,
    uint32_t& realCnt)
{
    UNUSED(driver);
    UNUSED(devId);
    UNUSED(tsId);
    UNUSED(cqId);
    realCnt = 1U;
    RtPtrToPtr<rtDebugReportInfo_t*>(report)->returnVal = 1U;
    return RT_ERROR_NONE;
}

uint32_t GetCondIsaWord(const RtStarsCondOpStreamActiveR& op)
{
    uint32_t word = 0U;
    std::memcpy(&word, &op, sizeof(word));
    return word;
}

rtError_t MemCopySyncCopyStub(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    UNUSED(drv);
    UNUSED(kind);
    const errno_t ret = memcpy_s(dst, destMax, src, size);
    return (ret == EOK) ? RT_ERROR_NONE : RT_ERROR_SEC_HANDLE;
}

void* g_expectedAicpuDeviceArgs = nullptr;

rtError_t DavidSendAicpuTaskStub(TaskInfo* task, Stream* stream)
{
    EXPECT_NE(task, nullptr);
    EXPECT_NE(stream, nullptr);
    if (task != nullptr) {
        EXPECT_EQ(task->type, TS_TASK_TYPE_KERNEL_AICPU);
        EXPECT_EQ(task->u.aicpuTaskInfo.comm.args, g_expectedAicpuDeviceArgs);
    }
    return RT_ERROR_NONE;
}

class TaskTagStateGuard {
public:
    TaskTagStateGuard(Stream* const stream, const uint16_t taskId)
        : runtime_(Runtime::Instance()),
          stream_(stream),
          taskId_(taskId),
          oldCollectFlag_(runtime_->GetNpuCollectFlag()),
          oldStreamTaskTag_(stream_->GetTaskTag(taskId))
    {
        ThreadLocalContainer::GetTaskTag(oldThreadTaskTag_);
        ThreadLocalContainer::ResetTaskTag();
        stream_->DelTaskTag(taskId_);
    }

    ~TaskTagStateGuard()
    {
        runtime_->SetNpuCollectFlag(oldCollectFlag_);
        ThreadLocalContainer::ResetTaskTag();
        if (!oldThreadTaskTag_.empty()) {
            (void)ThreadLocalContainer::SetTaskTag(oldThreadTaskTag_.c_str());
        }
        if (oldStreamTaskTag_.empty()) {
            stream_->DelTaskTag(taskId_);
        } else {
            stream_->AddTaskTag(taskId_, oldStreamTaskTag_);
        }
    }

    Runtime* RuntimeInstance() const { return runtime_; }

private:
    Runtime* const runtime_;
    Stream* const stream_;
    const uint16_t taskId_;
    const bool oldCollectFlag_;
    std::string oldThreadTaskTag_;
    const std::string oldStreamTaskTag_;
};

} // namespace

extern int64_t g_device_driver_version_stub;
static rtChipType_t g_chipType;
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

static TaskInfo BuildDebugJsonAicpuTask(Stream* const stm)
{
    TaskInfo task = {};
    InitByStream(&task, stm);
    task.id = 9U;
    task.taskSn = task.id;
    task.sqeNum = 1U;
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    task.u.aicpuTaskInfo.kernel = nullptr;
    task.typeName = "AICPU";
    return task;
}

class TaskTestDavid : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        MOCKER(halGetDeviceInfo).stubs().will(invoke(stubDavidGetDeviceInfo));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        std::cout << "TaskTestDavid SetUP" << std::endl;
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(true);
        g_chipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtInstance->SetConnectUbFlag(false);
        std::cout << "TaskTestDavid start" << std::endl;
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(g_chipType);
        GlobalContainer::SetRtChipType(g_chipType);
        rtInstance->SetDisableThread(false);
        rtInstance->SetConnectUbFlag(false);
        std::cout << "UbStreamTest end" << std::endl;
    }

    virtual void SetUp()
    {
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
        ((RawDevice*)(stream_->Device_()))->PrimaryStream_()->SetSqBaseAddr(0U);
        TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(static_cast<Stream*>(stream_)->taskResMang_));
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqHead)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(taskResMang->GetResTail()))
            .will(returnValue(RT_ERROR_NONE));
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
        ResetUbMemcpyStubState();
        GlobalMockObject::reset();
    }

public:
    Device* device_ = nullptr;
    Stream* stream_ = nullptr;
    Engine* engine_ = nullptr;
    rtStream_t streamHandle_ = 0;
};

namespace {
uint32_t memcpyUpdateRunMode = RT_RUN_MODE_ONLINE;
#if defined(__x86_64__)
constexpr uint32_t MEMCPY_HOST_MAPPING_QUERY_COUNT = 0U;
#else
constexpr uint32_t MEMCPY_HOST_MAPPING_QUERY_COUNT = 1U;
#endif
uint32_t memcpyAttributeQueryCount = 0U;
uint32_t memcpyAttributeQueryFailAt = 0U;
const void* memcpyHostSource = nullptr;
rtPtrAttributes_t memcpyDeviceAttributes = {};

rtError_t QueryMemcpyUpdateAttributes(Driver*, const void* address, rtPtrAttributes_t* attributes)
{
    if (++memcpyAttributeQueryCount == memcpyAttributeQueryFailAt) {
        return RT_ERROR_DRV_ERR;
    }
    *attributes = memcpyDeviceAttributes;
    if (address == memcpyHostSource) {
        attributes->location.type = RT_MEMORY_LOC_HOST;
    }
    return RT_ERROR_NONE;
}

uint32_t GetMemcpyUpdateRunMode(Driver*) { return memcpyUpdateRunMode; }
} // namespace

TEST_F(TaskTestDavid, MemsetCaptureNativeReportsOriginalCountsAndOwnsPhysicalSlots)
{
    // Use software SQ capture on the David HAL stub.
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    ASSERT_EQ(static_cast<RawDevice*>(device_)->InitResourceIdAllocator(), RT_ERROR_NONE);
    MOCKER_CPP(&Model::UnBindSqPerStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::StarsWaitForTask).stubs().will(returnValue(RT_ERROR_NONE));
    memcpyDeviceAttributes = {};
    memcpyDeviceAttributes.location.type = RT_MEMORY_LOC_DEVICE;
    memcpyDeviceAttributes.location.id = device_->Id_();
    memcpyHostSource = nullptr;
    memcpyAttributeQueryFailAt = 0U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PtrGetAttributes).stubs().will(invoke(QueryMemcpyUpdateAttributes));
    // The graph is captured only. Neither size requires backing device memory.
    void* const dst = RtValueToPtr<void*>(0x100000000000ULL);
    constexpr size_t count = MEMSET_SQE_MAX_LEN + 1U;
    ASSERT_EQ(rtStreamBeginCapture(streamHandle_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream_);
    ASSERT_EQ(rtMemsetAsync(dst, 16U, 0x12U, 16U, streamHandle_), RT_ERROR_NONE);
    ASSERT_EQ(rtMemsetAsync(dst, count, 0x34U, count, streamHandle_), RT_ERROR_NONE);
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamEndCapture(streamHandle_, &model), RT_ERROR_NONE);
    ScopeGuard destroyModel([model]() { EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE); });
    uint32_t numTasks = 0U;
    ASSERT_EQ(rtModelGetTasks(model, nullptr, &numTasks), RT_ERROR_NONE);
    std::vector<rtTask_t> tasks(numTasks);
    ASSERT_EQ(rtModelGetTasks(model, tasks.data(), &numTasks), RT_ERROR_NONE);
    uint32_t found = 0U;
    for (rtTask_t task : tasks) {
        auto* const info = static_cast<TaskInfo*>(task);
        if (info->type != TS_TASK_TYPE_MEMSET) {
            continue;
        }
        ASSERT_NE(info->u.memsetAsyncTaskInfo.memsetCaptureInfo, nullptr);
        const auto& slots = info->u.memsetAsyncTaskInfo.memsetCaptureInfo->splitTasks;
        rtTaskParams params = {};
        ASSERT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
        ASSERT_EQ(params.type, RT_TASK_MEMSET);
        EXPECT_EQ(params.memsetTaskParams.devPtr, dst);
        ASSERT_FALSE(slots.empty());
        EXPECT_EQ(slots.front(), info);
        if (params.memsetTaskParams.value == 0x12) {
            EXPECT_EQ(params.memsetTaskParams.count, 16U);
            EXPECT_EQ(slots.size(), 1U);
        } else {
            EXPECT_EQ(params.memsetTaskParams.value, 0x34);
            EXPECT_EQ(params.memsetTaskParams.count, count);
            ASSERT_EQ(slots.size(), 2U);
            EXPECT_EQ(slots[1]->u.memsetAsyncTaskInfo.fillCount, 1U);
            EXPECT_EQ(slots[1]->taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_INNER));
        }
        ++found;
    }
    EXPECT_EQ(found, 2U);
}

TEST_F(TaskTestDavid, MemsetD32CaptureNativeReportsOriginalParams)
{
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    ASSERT_EQ(static_cast<RawDevice*>(device_)->InitResourceIdAllocator(), RT_ERROR_NONE);
    MOCKER_CPP(&Model::UnBindSqPerStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::StarsWaitForTask).stubs().will(returnValue(RT_ERROR_NONE));
    memcpyDeviceAttributes = {};
    memcpyDeviceAttributes.location.type = RT_MEMORY_LOC_DEVICE;
    memcpyDeviceAttributes.location.id = device_->Id_();
    memcpyHostSource = nullptr;
    memcpyAttributeQueryFailAt = 0U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PtrGetAttributes).stubs().will(invoke(QueryMemcpyUpdateAttributes));

    void* const dst = RtValueToPtr<void*>(0x100000000000ULL);
    constexpr uint64_t count = 16U;
    ASSERT_EQ(rtStreamBeginCapture(streamHandle_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE(stream_);
    ASSERT_EQ(rtMemsetD32Async(dst, count * sizeof(uint32_t), 0x12345678U, count, streamHandle_), RT_ERROR_NONE);
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamEndCapture(streamHandle_, &model), RT_ERROR_NONE);
    ScopeGuard destroyModel([model]() { EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE); });

    uint32_t numTasks = 0U;
    ASSERT_EQ(rtModelGetTasks(model, nullptr, &numTasks), RT_ERROR_NONE);
    std::vector<rtTask_t> tasks(numTasks);
    ASSERT_EQ(rtModelGetTasks(model, tasks.data(), &numTasks), RT_ERROR_NONE);
    ASSERT_EQ(numTasks, 1U);
    auto* const task = static_cast<TaskInfo*>(tasks.front());
    ASSERT_EQ(task->type, TS_TASK_TYPE_MEMSET);
    ASSERT_NE(task->u.memsetAsyncTaskInfo.memsetCaptureInfo, nullptr);
    EXPECT_EQ(task->u.memsetAsyncTaskInfo.memsetCaptureInfo->type, RT_TASK_MEMSET);
    EXPECT_EQ(task->u.memsetAsyncTaskInfo.memsetCaptureInfo->splitTasks.size(), 1U);
    rtTaskParams params = {};
    ASSERT_EQ(rtModelTaskGetParams(tasks.front(), &params), RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_MEMSET);
    EXPECT_EQ(params.memsetTaskParams.devPtr, dst);
    EXPECT_EQ(params.memsetTaskParams.value, 0x12345678);
    EXPECT_EQ(params.memsetTaskParams.count, count);
    EXPECT_EQ(params.memsetTaskParams.elementSize, 4U);
}

class MemcpyCaptureParamsTest : public TaskTestDavid {
protected:
    void SetUp() override
    {
        TaskTestDavid::SetUp();
        memcpyUpdateRunMode = RT_RUN_MODE_ONLINE;
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetRunMode).stubs().will(invoke(GetMemcpyUpdateRunMode));
        captureModel_ = std::make_unique<CaptureModel>();
        captureModel_->context_ = stream_->Context_();
        captureModel_->executedTimesSvm_ = &executedTimesSvm_;
        captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
        stream_->SetModel(captureModel_.get());
        MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
        attributes_.location.type = RT_MEMORY_LOC_DEVICE;
        attributes_.pageSize = 4096U;
        memcpyDeviceAttributes = attributes_;
        memcpyAttributeQueryCount = 0U;
        memcpyAttributeQueryFailAt = 0U;
        memcpyHostSource = nullptr;
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PtrGetAttributes)
            .stubs()
            .will(invoke(QueryMemcpyUpdateAttributes));
        first_.stream = stream_;
        first_.id = 1U;
        first_.type = TS_TASK_TYPE_MEMCPY;
        first_.typeName = "MEMCPY_ASYNC";
        first_.isEnabled = 1U;
        first_.u.memcpyAsyncTaskInfo.isFirstUserTask = true;
        first_.u.memcpyAsyncTaskInfo.size = 40U;
        child_ = first_;
        child_.id = 2U;
        child_.u.memcpyAsyncTaskInfo.size = 60U;
        captureArgs_.originalParams = {dst_, src_, sizeof(src_), RT_MEMCPY_KIND_DEVICE_TO_DEVICE};
        captureArgs_.singleMaxSize = MAX_MEMCPY_SIZE_OF_D2D;
    }

    void TearDown() override
    {
        TaskUpdateInfoFree(&first_);
        TaskUpdateInfoFree(&child_);
        delete first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
        first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo = nullptr;
        delete child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
        child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo = nullptr;
        stream_->delayRecycleTaskid_.clear();
        stream_->SetModel(nullptr);
        captureModel_->streams_.clear();
        captureModel_->executedTimesSvm_ = nullptr;
        captureModel_.reset();
        TaskTestDavid::TearDown();
    }

    TaskInfo first_ = {};
    TaskInfo child_ = {};
    char src_[100] = {};
    char dst_[100] = {};
    rtPtrAttributes_t attributes_ = {};
    MemcpyCaptureArgs captureArgs_ = {};
    uint64_t executedTimesSvm_ = 0ULL;
    std::unique_ptr<CaptureModel> captureModel_;
};

TEST_F(MemcpyCaptureParamsTest, GroupsActualFragmentsOnlyOnFirstTask)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    const MemcpyCaptureInfo* const captureInfo = first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
    ASSERT_NE(captureInfo, nullptr);
    EXPECT_EQ(captureInfo->singleMaxSize, captureArgs_.singleMaxSize);
    EXPECT_TRUE(first_.u.memcpyAsyncTaskInfo.isFirstUserTask);
    EXPECT_FALSE(child_.u.memcpyAsyncTaskInfo.isFirstUserTask);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    EXPECT_EQ(child_.taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_INNER));
    ASSERT_EQ(captureInfo->splitTasks.size(), 2U);
    EXPECT_EQ(captureInfo->splitTasks[0], &first_);
    EXPECT_EQ(captureInfo->splitTasks[1], &child_);
    EXPECT_EQ(first_.updateInfo, nullptr);
    EXPECT_EQ(child_.updateInfo, nullptr);
    rtTaskParams params = {};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskGetParams(&first_, &params), RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_MEMCPY);
    EXPECT_EQ(params.memcpyTaskParams.src, src_);
    EXPECT_EQ(params.memcpyTaskParams.dst, dst_);
    EXPECT_EQ(params.memcpyTaskParams.count, 100U);
}

TEST_F(MemcpyCaptureParamsTest, SetCachesFullParamsAndRunsCommonPostProcessing)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    char newSrc[100] = {};
    char newDst[100] = {};
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {newDst, newSrc, 20U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    ASSERT_NE(first_.updateInfo, nullptr);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.src, newSrc);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.dst, newDst);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 20U);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.kind, RT_MEMCPY_KIND_DEVICE_TO_DEVICE);
    params.memcpyTaskParams.count = 90U;
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    rtTaskParams queried = {};
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.src, newSrc);
    EXPECT_EQ(queried.memcpyTaskParams.dst, newDst);
    EXPECT_EQ(queried.memcpyTaskParams.count, 90U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalParams.count, 100U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 60U);
    ASSERT_NE(first_.updateInfo, nullptr);
    EXPECT_EQ(first_.updateInfo->latestParams.isValid, 1U);
    EXPECT_EQ(first_.updateInfo->latestParams.type, RT_TASK_MEMCPY);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 90U);
    EXPECT_EQ(first_.updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_EQ(captureModel_->GetGraphUpdateInfo().updateTask.size(), 1U);
    EXPECT_EQ(captureModel_->GetGraphUpdateInfo().updateTask.count(&first_), 1U);
    ASSERT_NE(child_.updateInfo, nullptr);
    EXPECT_EQ(child_.updateInfo->latestParams.type, RT_TASK_MEMCPY);
    EXPECT_EQ(child_.updateInfo->latestParams.isValid, 0U);
    EXPECT_TRUE(child_.updateInfo->updateQueue.empty());
    EXPECT_EQ(child_.updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    EXPECT_EQ(captureModel_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    params.memcpyTaskParams.count = 101U;
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.count, 101U);
    EXPECT_EQ(captureModel_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    params.memcpyTaskParams.count = 80U;
    params.memcpyTaskParams.kind = RT_MEMCPY_KIND_HOST_TO_DEVICE;
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureModel_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.count, 101U);
    EXPECT_EQ(queried.memcpyTaskParams.kind, RT_MEMCPY_KIND_DEVICE_TO_DEVICE);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 101U);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.kind, RT_MEMCPY_KIND_DEVICE_TO_DEVICE);
}

TEST_F(MemcpyCaptureParamsTest, CcRejectsMemsetUpdatesThroughCommonErrorHandling)
{
    auto& memcpyAsync = static_cast<RawDevice*>(device_)->devInfoProcFuncCache_.memProcFunc.memcpyAsync;
    const auto original = memcpyAsync;
    ScopeGuard restore([&memcpyAsync, original]() { memcpyAsync = original; });
    memcpyAsync = &CCManager::CCMemcpyAsync;

    ApiImpl impl;
    uint32_t dst[16] = {};
    for (const uint32_t elementSize : {1U, 4U}) {
        SCOPED_TRACE(elementSize);
        TaskInfo native = {};
        native.stream = stream_;
        native.type = TS_TASK_TYPE_MEMSET;
        MemsetCaptureArgs args = {{dst, 0x12, 16U, elementSize}, attributes_, nullptr};
        ASSERT_EQ(RegisterMemsetCaptureTask(native, &args), RT_ERROR_NONE);
        ScopeGuard cleanup([&native]() {
            TaskUpdateInfoFree(&native);
            delete native.u.memsetAsyncTaskInfo.memsetCaptureInfo;
        });
        rtTaskParams params = {};
        params.type = RT_TASK_MEMSET;
        params.memsetTaskParams = {dst, 0x34, 8U, elementSize};
        EXPECT_EQ(CacheMemsetTaskParams(native, params), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(native.updateInfo, nullptr);
        ASSERT_EQ(impl.TaskSetParams(&native, &params, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(captureModel_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
        EXPECT_TRUE(captureModel_->GetGraphUpdateInfo().updateTask.empty());
        ASSERT_NE(native.updateInfo, nullptr);
        EXPECT_EQ(native.updateInfo->latestParams.isValid, 0U);
        ASSERT_EQ(impl.TaskGetParams(&native, &params), RT_ERROR_NONE);
        EXPECT_EQ(params.memsetTaskParams.value, 0x12);
        EXPECT_EQ(params.memsetTaskParams.count, 16U);
        captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    }

    // CC does not restrict ordinary memcpy parameter updates.
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {dst_, src_, 20U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE};
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
}

TEST_F(MemcpyCaptureParamsTest, MemsetD32RejectsCountOverflow)
{
    TaskInfo d32 = {};
    d32.stream = stream_;
    d32.type = TS_TASK_TYPE_MEMSET;
    MemsetCaptureArgs d32Args = {{dst_, 0x12, 4U, 4U}, attributes_, nullptr};
    ASSERT_EQ(RegisterMemsetCaptureTask(d32, &d32Args), RT_ERROR_NONE);
    ScopeGuard cleanup([&d32]() {
        TaskUpdateInfoFree(&d32);
        delete d32.u.memsetAsyncTaskInfo.memsetCaptureInfo;
    });
    rtTaskParams params = {};
    params.type = RT_TASK_MEMSET;
    params.memsetTaskParams = {dst_, 0x34, UINT64_MAX / sizeof(uint32_t) + 1U, 4U};
    EXPECT_EQ(CacheMemsetTaskParams(d32, params), RT_ERROR_INVALID_VALUE);
}

TEST_F(MemcpyCaptureParamsTest, MemsetD32RejectsUnalignedDestination)
{
    alignas(uint32_t) uint8_t storage[16] = {};
    MemsetCaptureArgs args = {{storage, 0x12, 4U, 4U}, attributes_, nullptr};
    ASSERT_EQ(RegisterMemsetCaptureTask(first_, &args), RT_ERROR_NONE);
    rtTaskParams params = {};
    params.type = RT_TASK_MEMSET;
    params.memsetTaskParams = {storage + 1U, 0x34, 1U, 4U};
    EXPECT_EQ(CacheMemsetTaskParams(first_, params), RT_ERROR_MEMORY_ADDRESS_UNALIGNED);
}

TEST_F(MemcpyCaptureParamsTest, MemsetD32FallbackCachesHostSourceByByteCount)
{
    MemsetCaptureArgs d32Args = {{dst_, 0x12, 8U, sizeof(uint32_t)}, attributes_, nullptr};
    d32Args.singleMaxSize = 16U;
    MemcpyCaptureArgs captureArgs = {};
    captureArgs.memsetArgs = &d32Args;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs), RT_ERROR_NONE);

    rtTaskParams params = {};
    params.type = RT_TASK_MEMSET;
    params.memsetTaskParams = {dst_, static_cast<int32_t>(0x89ABCDEFU), 3U, sizeof(uint32_t)};
    ASSERT_EQ(CacheMemsetTaskParams(first_, params), RT_ERROR_NONE);

    const auto* const capture = first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
    ASSERT_NE(capture, nullptr);
    ASSERT_NE(capture->pendingMemsetSource, nullptr);
    const auto* const source = static_cast<const uint32_t*>(capture->pendingMemsetSource.get());
    EXPECT_EQ(source[0], 0x89ABCDEFU);
    EXPECT_EQ(source[1], 0x89ABCDEFU);
    EXPECT_EQ(source[2], 0x89ABCDEFU);
    EXPECT_EQ(capture->singleMaxSize, 16U);
}

TEST_F(TaskTestDavid, MemsetD32CaptureFallbackHonorsDeviceCallback)
{
    auto& devMemset32 = static_cast<RawDevice*>(device_)->devInfoProcFuncCache_.memProcFunc.devMemset32;
    const auto original = devMemset32;
    ScopeGuard restore([&devMemset32, original]() { devMemset32 = original; });
    devMemset32 = [](void*, uint64_t, uint32_t, uint64_t, Stream*, bool) -> rtError_t {
        return RT_ERROR_CC_INIT_FAILED;
    };
    uint32_t dst = 0U;
    MemsetCaptureArgs args = {{&dst, 0x12, 1U, 4U}, {}, nullptr};
    // A different memory device forces the non-native path.
    EXPECT_EQ(
        MemsetD32OnDevice(&dst, sizeof(dst), 0x12U, 1U, stream_, true, device_->Id_() + 1U, device_, &args),
        RT_ERROR_CC_INIT_FAILED);
}

TEST_F(MemcpyCaptureParamsTest, MemsetSetParamsReturnsFullOriginalAndLatestZeroLength)
{
    MemsetCaptureArgs args = {{dst_, -1, sizeof(dst_), 1U}, attributes_, nullptr};
    ASSERT_EQ(RegisterMemsetCaptureTask(first_, &args), RT_ERROR_NONE);
    ASSERT_NE(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->singleMaxSize, MEM_BLOCK_SIZE);
    ASSERT_EQ(RegisterMemsetCaptureTask(child_, &args), RT_ERROR_NONE);
    first_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    child_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    ApiImpl impl;
    rtTaskParams params = {};
    ASSERT_EQ(impl.TaskGetParams(&first_, &params), RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_MEMSET);
    EXPECT_EQ(params.memsetTaskParams.count, sizeof(dst_));
    params.memsetTaskParams = {src_, 0x1234, 0U, 1U};
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    rtTaskParams latest = {};
    ASSERT_EQ(impl.TaskGetParams(&first_, &latest), RT_ERROR_NONE);
    EXPECT_EQ(latest.type, RT_TASK_MEMSET);
    EXPECT_EQ(latest.memsetTaskParams.devPtr, src_);
    EXPECT_EQ(latest.memsetTaskParams.value, 0x1234);
    EXPECT_EQ(latest.memsetTaskParams.count, 0U);
    EXPECT_EQ(latest.memsetTaskParams.elementSize, 1U);
    ASSERT_NE(child_.updateInfo, nullptr);
    EXPECT_EQ(child_.updateInfo->latestParams.type, RT_TASK_MEMSET);
    params.memsetTaskParams.count = 20U;
    for (const auto location : {RT_MEMORY_LOC_HOST, RT_MEMORY_LOC_UNREGISTERED, RT_MEMORY_LOC_MANAGED}) {
        memcpyDeviceAttributes.location.type = location;
        EXPECT_EQ(CacheMemsetTaskParams(first_, params), RT_ERROR_INVALID_VALUE);
    }
    memcpyDeviceAttributes = attributes_;
    ++memcpyDeviceAttributes.location.id;
    EXPECT_EQ(CacheMemsetTaskParams(first_, params), RT_ERROR_INVALID_VALUE);
    memcpyDeviceAttributes = attributes_;
    ++memcpyDeviceAttributes.pageSize;
    EXPECT_EQ(CacheMemsetTaskParams(first_, params), RT_ERROR_INVALID_VALUE);
    memcpyDeviceAttributes = attributes_;
    params.memsetTaskParams.elementSize = 4U;
    EXPECT_EQ(CacheMemsetTaskParams(first_, params), RT_ERROR_INVALID_VALUE);
    params.memsetTaskParams.elementSize = 1U;
    EXPECT_EQ(CacheMemsetTaskParams(child_, params), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(impl.TaskGetParams(&first_, &latest), RT_ERROR_NONE);
    EXPECT_EQ(latest.memsetTaskParams.count, 0U);
}

TEST_F(MemcpyCaptureParamsTest, UbUpdateIsRejectedBeforePreparingDma)
{
    Runtime* const runtime = const_cast<Runtime*>(Runtime::Instance());
    const bool connectUb = runtime->GetConnectUbFlag();
    ScopeGuard restoreConnectUb([runtime, connectUb]() { runtime->SetConnectUbFlag(connectUb); });
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {dst_, src_, 20U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);

    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    runtime->SetConnectUbFlag(true);
    const uint32_t copyTypes[] = {RT_MEMCPY_DIR_D2D_UB, RT_MEMCPY_DIR_H2D, RT_MEMCPY_DIR_D2H};
    for (const uint32_t copyType : copyTypes) {
        first_.u.memcpyAsyncTaskInfo.copyType = copyType;
        EXPECT_EQ(captureModel_->CheckUpdateTask(), RT_ERROR_NONE);
        EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(captureModel_->PrepareTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_MODEL_EXE_FAILED);
        EXPECT_TRUE(dsts.empty());
        EXPECT_TRUE(srcs.empty());
        EXPECT_TRUE(sizes.empty());
    }
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 60U);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 20U);
    EXPECT_NE(child_.updateInfo, nullptr);
}

TEST_F(MemcpyCaptureParamsTest, RegisterAttributeFailuresDoNotPublishCaptureInformation)
{
    memcpyAttributeQueryFailAt = 1U;
    EXPECT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(captureArgs_.firstTask, nullptr);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    memcpyAttributeQueryCount = 0U;
    memcpyAttributeQueryFailAt = 2U;
    EXPECT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(captureArgs_.firstTask, nullptr);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
}

TEST_F(MemcpyCaptureParamsTest, GraphUpdateFrameworkSkipsMemcpyParameterChecks)
{
    first_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    // Request producers allocate updateInfo before inserting the task into the update set.
    first_.updateInfo = new TaskUpdateInfo{};
    captureModel_->InsertGraphUpdateTask(&first_);
    EXPECT_EQ(captureModel_->CheckUpdateTask(), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    EXPECT_EQ(captureModel_->CheckUpdateTask(), RT_ERROR_NONE);

    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {dst_, src_, 20U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    first_.updateInfo->latestParams.isValid = 0U;
    EXPECT_EQ(captureModel_->CheckUpdateTask(), RT_ERROR_NONE);
    first_.updateInfo->latestParams.isValid = 1U;
    first_.updateInfo->latestParams.type = RT_TASK_EVENT_RECORD;
    EXPECT_EQ(captureModel_->CheckUpdateTask(), RT_ERROR_NONE);
    first_.updateInfo->latestParams.type = RT_TASK_MEMCPY;
    EXPECT_EQ(captureModel_->CheckUpdateTask(), RT_ERROR_NONE);
}

TEST_F(MemcpyCaptureParamsTest, GetAndSetPreserveUserDefaultKindRatherThanConvertedKind)
{
    captureArgs_.originalParams.kind = RT_MEMCPY_KIND_DEFAULT;
    first_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {dst_, src_, 20U, RT_MEMCPY_KIND_DEFAULT};
    ApiImpl impl;
    rtTaskParams queried = {};
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.kind, RT_MEMCPY_KIND_DEFAULT);
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 60U);
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.count, 20U);
    EXPECT_EQ(queried.memcpyTaskParams.kind, RT_MEMCPY_KIND_DEFAULT);
    params.memcpyTaskParams.kind = RT_MEMCPY_KIND_DEVICE_TO_DEVICE;
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.kind, RT_MEMCPY_KIND_DEFAULT);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalParams.count, 100U);
}

namespace {
uint32_t sdmaAllocationCount = 0U;
uint8_t sdmaUpdateChannel = 0U;
uint32_t sdmaAllocationFailAt = 0U;
uint32_t sdmaFreeCount = 0U;
bool sdmaNullAllocation = false;
uint32_t sdmaUploadCallCount = 0U;
uint32_t sdmaUploadFailAt = 0U;
std::vector<void*> releasedMemcpyUpdateDma;
uint32_t memcpyUpdateDescriptorCount = 0U;
rtError_t memcpyUpdateDestroyError = RT_ERROR_NONE;

rtError_t ConvertMemcpyUpdateAddress(Driver*, uint64_t src, uint64_t, uint64_t size, DMA_ADDR* dmaAddr)
{
    EXPECT_NE(src, 0U);
    dmaAddr->phyAddr.src = RtValueToPtr<void*>(0x1000UL + 0x100UL * ++memcpyUpdateDescriptorCount);
    dmaAddr->fixed_size = size;
    return RT_ERROR_NONE;
}

rtError_t DestroyMemcpyUpdateAddress(Driver*, DMA_ADDR* dmaAddr)
{
    if (memcpyUpdateDestroyError != RT_ERROR_NONE) {
        return memcpyUpdateDestroyError;
    }
    releasedMemcpyUpdateDma.push_back(dmaAddr->phyAddr.src);
    return RT_ERROR_NONE;
}

rtError_t GetSdmaUpdateChannel(Driver*, void*, void*, uint8_t* channel)
{
    *channel = sdmaUpdateChannel;
    return RT_ERROR_NONE;
}

rtError_t AllocateSdmaUpdateHostMemory(Driver*, void** addr, uint64_t size, uint32_t, uint16_t, uint32_t)
{
    sdmaAllocationCount++;
    if (sdmaAllocationCount == sdmaAllocationFailAt) {
        return RT_ERROR_DRV_ERR;
    }
    if (sdmaNullAllocation) {
        *addr = nullptr;
        return RT_ERROR_NONE;
    }
    *addr = std::malloc(size);
    return (*addr == nullptr) ? RT_ERROR_MEMORY_ALLOCATION : RT_ERROR_NONE;
}

rtError_t FreeSdmaUpdateHostMemory(Driver*, void* addr)
{
    sdmaFreeCount++;
    std::free(addr);
    return RT_ERROR_NONE;
}

rtError_t UploadSdmaUpdateBuffer(
    void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind, Stream*, uint64_t* realSize,
    const std::shared_ptr<void>& guard, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*, MemcpyCaptureArgs*)
{
    sdmaUploadCallCount++;
    if (sdmaUploadCallCount == sdmaUploadFailAt) {
        return RT_ERROR_DRV_ERR;
    }
    EXPECT_EQ(kind, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(destMax, size);
    EXPECT_EQ(guard, nullptr);
    const errno_t ret = memcpy_s(dst, destMax, src, size);
    if (ret != EOK) {
        return RT_ERROR_SEC_HANDLE;
    }
    *realSize = size;
    return RT_ERROR_NONE;
}

rtError_t ConvertSnapshotSqeUpload(TaskInfo* task, TaskInfo* updateTask)
{
    task->u.memcpyAsyncTaskInfo.destPtr = updateTask->stream->GetDeviceSqeAddrByPos(updateTask->pos);
    return RT_ERROR_NONE;
}

rtError_t UploadSnapshotTaskSqes(TaskInfo* task, Stream* stream)
{
    if (++sdmaUploadCallCount == sdmaUploadFailAt) {
        return RT_ERROR_DRV_ERR;
    }
    auto& info = task->u.memcpyAsyncTaskInfo;
    EXPECT_TRUE(info.isSqeUpdateH2D);
    const errno_t ret = memcpy_s(info.destPtr, info.size, info.src, info.size);
    if (ret != EOK) {
        return RT_ERROR_SEC_HANDLE;
    }
    const uint32_t pos = task->id;
    TaskUnInitProc(task);
    TaskRollBack(stream, pos);
    return RT_ERROR_NONE;
}
} // namespace

static rtError_t PrepareSdmaPreExecute(CaptureModel* model, Stream* stream, ExternalEventRefreshInfo*, bool& acquired)
{
    acquired = false;
    return model->PrepareGraphUpdateProc(stream);
}

class DavidDynamicTaskEnabledTest : public TaskTestDavid {
protected:
    void SetUp() override
    {
        TaskTestDavid::SetUp();
        model_ = std::make_unique<CaptureModel>();
        model_->context_ = stream_->Context_();
        model_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
        stream_->SetModel(model_.get());
        task_.stream = stream_;
        task_.id = 1U;
        task_.sqeNum = 1U;
        task_.isEnabled = 1U;
        sdmaAllocationCount = 0U;
        sdmaAllocationFailAt = 0U;
        sdmaFreeCount = 0U;
        sdmaNullAllocation = false;
        MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP(&Stream::IsSoftwareSqEnable).stubs().will(returnValue(true));
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos).stubs().will(returnValue(reinterpret_cast<uint8_t*>(&host_)));
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(&deviceSqe_)));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostMemAlloc)
            .stubs()
            .will(invoke(AllocateSdmaUpdateHostMemory));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostMemFree).stubs().will(invoke(FreeSdmaUpdateHostMemory));
        MOCKER(BatchSendH2DAsyncTask).stubs().will(returnValue(RT_ERROR_NONE));
    }

    void TearDown() override
    {
        model_->GetGraphUpdateInfo().curApplyUpdateTask.clear();
        TaskUpdateInfoFree(&task_);
        stream_->SetModel(nullptr);
        model_.reset();
        EXPECT_EQ(sdmaAllocationCount, sdmaFreeCount);
        TaskTestDavid::TearDown();
    }

    void CheckRoundTrip()
    {
        const rtDavidSqe_t normal = host_;
        const uint32_t previousLaunch = model_->GetGraphUpdateInfo().launchCnt;
        ApiImpl api;
        ASSERT_TRUE(model_->SupportsFixedTask(&task_));
        ASSERT_EQ(api.ModelTaskDisable(&task_), RT_ERROR_NONE);
        ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
        EXPECT_EQ(host_.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(host_.phSqe.header.wrCqe, 0U);
        EXPECT_EQ(host_.phSqe.taskType, TS_TASK_TYPE_NOP);
        EXPECT_FALSE(task_.isEnabled);
        ASSERT_EQ(api.ModelTaskEnable(&task_), RT_ERROR_NONE);
        ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
        EXPECT_TRUE(task_.isEnabled);
        EXPECT_EQ(memcmp(&host_, &normal, sizeof(normal)), 0);
        EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
        ASSERT_EQ(task_.updateInfo->updateQueue.size(), 2U);
        EXPECT_EQ(task_.updateInfo->updateQueue.front().enabledUpdate, TaskEnabledUpdate::DISABLE);
        EXPECT_FALSE(task_.updateInfo->updateQueue.front().hasParams);
        EXPECT_EQ(task_.updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
        const auto validSqe = task_.updateInfo->latestValidSqe;
        ASSERT_NE(validSqe, nullptr);
        PopCompletedUpdateItems(&task_, previousLaunch + 1U);
        ASSERT_EQ(task_.updateInfo->updateQueue.size(), 1U);
        EXPECT_EQ(task_.updateInfo->updateQueue.front().enabledUpdate, TaskEnabledUpdate::ENABLE);
        EXPECT_TRUE(task_.isEnabled);
        PopCompletedUpdateItems(&task_, previousLaunch + 2U);
        EXPECT_TRUE(task_.isEnabled);
        EXPECT_TRUE(task_.updateInfo->updateQueue.empty());
        EXPECT_EQ(task_.updateInfo->latestValidSqe, validSqe);
        // The fixture reuses this TaskInfo for a different captured task in its next iteration.
        task_.updateInfo->latestValidSqe.reset();
    }

    TaskInfo task_ = {};
    rtDavidSqe_t host_ = {};
    rtDavidSqe_t deviceSqe_ = {};
    std::unique_ptr<CaptureModel> model_;
};

TEST_F(DavidDynamicTaskEnabledTest, HostFuncTogglesRemainSupportedWithConditionalNode)
{
    ASSERT_EQ(CallbackLaunchTaskInit(&task_, nullptr, nullptr, false, 17), RT_ERROR_NONE);
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    CondHandle condition(model_.get(), static_cast<rtCondHandleFlag_t>(0));
    ScopeGuard clearConditions([this]() { model_->condHandleTaskMap_.clear(); });
    ASSERT_EQ(model_->StoreCondHandleTaskInfo(stream_->Id_(), UINT16_MAX, &condition), RT_ERROR_NONE);
    ASSERT_EQ(model_->GetCondHandleTaskMap().size(), 1U);

    CheckRoundTrip();

    EXPECT_EQ(model_->GetCondHandleTaskMap().size(), 1U);
}

TEST_F(DavidDynamicTaskEnabledTest, ConditionalNodeRejectsToggleRequestsWithoutChangingModel)
{
    task_.type = TS_TASK_TYPE_CAPTURE_CONDITION;
    task_.typeName = "CONDITIONAL_NODE";
    task_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);
    const auto status = model_->GetCaptureModelStatus();
    ApiImpl api;
    EXPECT_FALSE(model_->SupportsFixedTask(&task_));

    EXPECT_EQ(api.ModelTaskDisable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.ModelTaskEnable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(task_.isEnabled);
    EXPECT_EQ(task_.updateInfo, nullptr);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), status);
}

TEST_F(DavidDynamicTaskEnabledTest, MemsetRequestsPreserveSqesAndRejectStaticUpdate)
{
    MemsetAsyncTaskInit(&task_, reinterpret_cast<void*>(0x12340000ULL), 64U, 0xA5U, 64U, 1U);
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    const auto original = host_;
    model_->streams_.push_back(stream_);
    stream_->delayRecycleTaskid_.push_back(task_.id);
    ScopeGuard restore([this]() {
        model_->streams_.clear();
        stream_->delayRecycleTaskid_.clear();
    });
    MOCKER(GetStreamTaskInfo).stubs().will(returnValue(&task_));
    ApiImpl api;
    ASSERT_EQ(api.ModelTaskDisable(&task_), RT_ERROR_NONE);
    bool hasWork = false;
    EXPECT_EQ(model_->PrepareCompactTaskUpdates(hasWork), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(hasWork);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_FALSE(task_.updateInfo->latestEnabled);
    EXPECT_NE(task_.updateInfo, nullptr);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(&task_), 1U);
    EXPECT_EQ(memcmp(&host_, &original, sizeof(original)), 0);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(api.ModelTaskEnable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_FALSE(task_.updateInfo->latestEnabled);
    EXPECT_EQ(task_.updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
}

TEST_F(RtUtestTaskStateErrmsgFixture, NativeMemsetDefersSoftwareSqCheckToPreparation)
{
    MemsetAsyncTaskInit(&task_, reinterpret_cast<void*>(0x12340000ULL), 64U, 0xA5U, 64U, 1U);
    EXPECT_EQ(GetUserTaskTypeDescription(&task_), "TASK_MEMSET(9)");
    ApiImpl api;
    ASSERT_EQ(api.ModelTaskDisable(&task_), RT_ERROR_NONE);
    ASSERT_FALSE(stream_.IsSoftwareSqEnable());
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    ut::ExpectNoErrMsgIfEnabled();

    rtStarsSqe_t sqe{};
    const auto original = sqe;
    task_.sqeNum = 1U;
    MOCKER_CPP(&Stream::GetHostSqeAddrByPos).stubs().will(returnValue(reinterpret_cast<uint8_t*>(&sqe)));
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(&sqe)));
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(model_->PrepareTaskEnabledUpdate(&task_, false, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    ut::ExpectNoErrMsgIfEnabled();
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(sizes.empty());
    EXPECT_TRUE(task_.updateInfo->updateQueue.empty());
    EXPECT_EQ(memcmp(&sqe, &original, sizeof(sqe)), 0);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(&task_), 1U);
    EXPECT_FALSE(task_.updateInfo->latestEnabled);
    EXPECT_TRUE(task_.isEnabled);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
}

TEST_F(RtUtestTaskStateErrmsgFixture, InternalTaskStateErrorReportsPublicParameter)
{
    task_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(api_.ModelTaskDisable(&task_), RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017",
        {"Parameter task is invalid.", "task (task_id=", "model (model_id=", "through its user-visible owner task"},
        {"Parameter taskInfo is invalid", "internal_task_type", ".."});
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(task_.isEnabled);
}

TEST_F(DavidDynamicTaskEnabledTest, MemsetTypeAdmissionLeavesResourceChecksToPreparation)
{
    MemsetAsyncTaskInit(&task_, reinterpret_cast<void*>(0x12340000ULL), 64U, 0x12345678U, 64U, 4U);
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    const auto original = host_;
    ApiImpl api;
    model_->updateLayout_ = CaptureUpdateLayout::DYNAMIC;
    EXPECT_TRUE(model_->SupportsFixedTask(&task_));
    host_.memcpyAsyncSqe.opcode = 0U;
    EXPECT_TRUE(model_->SupportsFixedTask(&task_));
    ASSERT_EQ(api.ModelTaskDisable(&task_), RT_ERROR_NONE);
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    host_ = original;
    host_.memcpyAsyncSqe.header.postP = 1U;
    EXPECT_TRUE(model_->SupportsFixedTask(&task_));
    host_ = original;
    task_.sqeNum = 2U;
    EXPECT_TRUE(model_->SupportsFixedTask(&task_));
    task_.sqeNum = 1U;
    EXPECT_FALSE(task_.updateInfo->latestEnabled);
    EXPECT_NE(task_.updateInfo, nullptr);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(&task_), 1U);
    ASSERT_EQ(api.ModelTaskEnable(&task_), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    EXPECT_EQ(api.ModelTaskEnable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(task_.updateInfo->latestEnabled);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(api.ModelTaskDisable(&task_), RT_ERROR_MODEL_UPDATE_FAILED);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(task_.updateInfo->latestEnabled);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(DavidDynamicTaskEnabledTest, PureSimtKernelSupportsDynamicDisableAndEnable)
{
    Kernel kernel("dynamic_simt", 0ULL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    task_.type = TS_TASK_TYPE_KERNEL_AICORE;
    task_.typeName = "KERNEL";
    task_.u.aicTaskInfo.kernel = &kernel;
    task_.u.aicTaskInfo.comm.dim = 2U;
    task_.u.aicTaskInfo.comm.args = reinterpret_cast<void*>(0x12340000ULL);
    task_.u.aicTaskInfo.simtParamOffset = SIMT_IMPLICIT_PARAM_SIZE;
    task_.u.aicTaskInfo.gridDim = {2U, 1U, 1U};
    task_.u.aicTaskInfo.blockDim = {32U, 1U, 1U};
    rtTaskType type = RT_TASK_DEFAULT;
    ASSERT_EQ(ConvertTaskType(&task_, &type), RT_ERROR_NONE);
    ASSERT_EQ(type, RT_TASK_SIMT_KERNEL);
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    ASSERT_NO_FATAL_FAILURE(CheckRoundTrip());
    EXPECT_EQ(task_.u.aicTaskInfo.simtParamOffset, SIMT_IMPLICIT_PARAM_SIZE);
    EXPECT_EQ(task_.u.aicTaskInfo.comm.args, reinterpret_cast<void*>(0x12340000ULL));
    task_.u.aicTaskInfo.kernel = nullptr;
}

TEST_F(DavidDynamicTaskEnabledTest, AivAndMixRestoreTheirOriginalSqe)
{
    Kernel kernel("dynamic_mix", 0ULL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    task_.typeName = "KERNEL";
    task_.u.aicTaskInfo.kernel = &kernel;
    task_.u.aicTaskInfo.comm.dim = 2U;
    task_.u.aicTaskInfo.comm.args = reinterpret_cast<void*>(0x12340000ULL);
    for (const uint8_t mixType : {NO_MIX, MIX_AIC, MIX_AIV, MIX_AIC_AIV_MAIN_AIC, MIX_AIC_AIV_MAIN_AIV}) {
        SCOPED_TRACE(mixType);
        kernel.SetMixType(mixType);
        task_.type = (mixType == NO_MIX || mixType == MIX_AIV || mixType == MIX_AIC_AIV_MAIN_AIV) ?
                         TS_TASK_TYPE_KERNEL_AIVEC :
                         TS_TASK_TYPE_KERNEL_AICORE;
        task_.u.aicTaskInfo.mixOpt = mixType == NO_MIX ? 0U : 1U;
        host_ = {};
        ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(
            host_.aicAivSqe.header.type,
            task_.type == TS_TASK_TYPE_KERNEL_AIVEC ? RT_DAVID_SQE_TYPE_AIV : RT_DAVID_SQE_TYPE_AIC);
        EXPECT_EQ(host_.aicAivSqe.mix, mixType == MIX_AIC_AIV_MAIN_AIC || mixType == MIX_AIC_AIV_MAIN_AIV);
        ASSERT_NO_FATAL_FAILURE(CheckRoundTrip());
    }
    host_.aicAivSqe.header.postP = 1U;
    EXPECT_TRUE(model_->SupportsFixedTask(&task_));
    host_.aicAivSqe.header.postP = 0U;
    host_.aicAivSqe.sqeLength = 1U;
    EXPECT_TRUE(model_->SupportsFixedTask(&task_));
    task_.u.aicTaskInfo.kernel = nullptr;
}

TEST_F(DavidDynamicTaskEnabledTest, HardwareAndSoftwareResetRestoreWithoutReregisteringTasks)
{
    DavidEvent event(device_, RT_EVENT_DEFAULT, stream_->Context_());
    task_.u.davidEventResetTaskInfo.event = &event;
    task_.typeName = "EVENT_RESET";
    task_.type = TS_TASK_TYPE_DAVID_EVENT_RESET;
    task_.u.davidEventResetTaskInfo.eventId = 12U;
    for (const uint8_t countNotify : {0U, 1U}) {
        task_.u.davidEventResetTaskInfo.isCountNotify = countNotify;
        host_ = {};
        ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(host_.notifySqe.clrFlag, 1U);
        ASSERT_NO_FATAL_FAILURE(CheckRoundTrip());
        event.DeleteRecordResetFromMap(&task_);
    }
    task_.type = TS_TASK_TYPE_EVENT_RESET;
    EXPECT_FALSE(model_->SupportsFixedTask(&task_));
    task_.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    ASSERT_EQ(MemWriteValueTaskInit(&task_, reinterpret_cast<void*>(0x12340000ULL), 0U), RT_ERROR_NONE);
    task_.typeName = "EVENT_RESET";
    host_ = {};
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    ASSERT_NO_FATAL_FAILURE(CheckRoundTrip());
    EXPECT_EQ(task_.u.memWriteValueTask.devAddr, 0x12340000ULL);
    task_.typeName = "MEM_WRITE_VALUE";
    EXPECT_FALSE(model_->SupportsFixedTask(&task_));
}

TEST_F(DavidDynamicTaskEnabledTest, HostCallbackTypeAdmissionDoesNotValidateSqeFields)
{
    ASSERT_EQ(CallbackLaunchTaskInit(&task_, nullptr, nullptr, false, 17), RT_ERROR_NONE);
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(host_.phSqe.taskType, TS_TASK_TYPE_HOSTFUNC_CALLBACK);
    EXPECT_EQ(host_.phSqe.header.preP, 1U);
    ASSERT_NO_FATAL_FAILURE(CheckRoundTrip());
    host_.phSqe.taskType = TS_TASK_TYPE_NOP;
    EXPECT_TRUE(model_->SupportsFixedTask(&task_));
}

TEST_F(DavidDynamicTaskEnabledTest, EnableRestoresCachedSqeWithSoftwareSqHeadUpdate)
{
    ASSERT_EQ(CallbackLaunchTaskInit(&task_, nullptr, nullptr, false, 17), RT_ERROR_NONE);
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    const auto original = host_;
    ApiImpl api;
    ASSERT_EQ(api.ModelTaskDisable(&task_), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_NE(task_.updateInfo->latestValidSqe, nullptr);
    EXPECT_EQ(original.phSqe.header.headUpdate, 0U);
    EXPECT_EQ(host_.phSqe.header.headUpdate, 0U);

    ASSERT_EQ(api.ModelTaskEnable(&task_), RT_ERROR_NONE);
    ASSERT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(host_.phSqe.header.headUpdate, 0U);
    EXPECT_EQ(memcmp(&host_, &original, sizeof(original)), 0);
    EXPECT_EQ(host_.phSqe.taskType, TS_TASK_TYPE_HOSTFUNC_CALLBACK);
    EXPECT_NE(task_.updateInfo->latestValidSqe, nullptr);
    ASSERT_EQ(task_.updateInfo->updateQueue.size(), 2U);
    EXPECT_FALSE(task_.updateInfo->updateQueue.front().hasParams);
    EXPECT_EQ(task_.updateInfo->updateQueue.front().enabledUpdate, TaskEnabledUpdate::DISABLE);
    EXPECT_FALSE(task_.updateInfo->updateQueue.back().hasParams);
    EXPECT_EQ(task_.updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
}

TEST_F(DavidDynamicTaskEnabledTest, HostParametersAreUploadedAndRetainedInValidSqe)
{
    ASSERT_EQ(CallbackLaunchTaskInit(&task_, nullptr, nullptr, true, 17), RT_ERROR_NONE);
    ToConstructSqe(&task_, &host_, TaskSqeInfo{0ULL, 0ULL});
    task_.updateInfo = new TaskUpdateInfo{};
    const rtCallback_t callback = +[](void*) {};
    uint32_t data = 123U;
    task_.updateInfo->latestParams.u.hostUpdateParams = {callback, &data};
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(model_->PrepareHostFuncTaskUpdateInfo(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 1U);
    ASSERT_NE(task_.updateInfo->latestValidSqe, nullptr);
    EXPECT_EQ(srcs[0], task_.updateInfo->latestValidSqe.get());
    const auto& info = host_.phSqe.u.callBackInfo;
    EXPECT_EQ(
        static_cast<uint64_t>(info.hostfuncAddrLow) | (static_cast<uint64_t>(info.hostfuncAddrHigh) << 32U),
        RtPtrToValue(callback));
    EXPECT_EQ(
        static_cast<uint64_t>(info.fndataLow) | (static_cast<uint64_t>(info.fndataHigh) << 32U), RtPtrToValue(&data));
    EXPECT_EQ(info.notifyId, 17U);
    EXPECT_EQ(info.isBlock, 1U);
    EXPECT_EQ(task_.updateInfo->updateQueue.front().hostSqeBuffer, task_.updateInfo->latestValidSqe);
    PopCompletedUpdateItems(&task_, 1U);
    EXPECT_TRUE(task_.updateInfo->updateQueue.empty());
    EXPECT_NE(task_.updateInfo->latestValidSqe, nullptr);
}

class SdmaMemcpyUpdateTest : public MemcpyCaptureParamsTest {
protected:
    void SetUp() override
    {
        MemcpyCaptureParamsTest::SetUp();
        originalSoftwareSqEnable_ = stream_->IsSoftwareSqEnable();
        sdmaAllocationCount = 0U;
        sdmaUpdateChannel = 0U;
        sdmaAllocationFailAt = 0U;
        sdmaFreeCount = 0U;
        sdmaNullAllocation = false;
        sdmaUploadCallCount = 0U;
        sdmaUploadFailAt = 0U;
        releasedMemcpyUpdateDma.clear();
        memcpyUpdateDescriptorCount = 0U;
        memcpyUpdateDestroyError = RT_ERROR_NONE;
        originalAddrFlat_ = g_isAddrFlatDevice;
        g_isAddrFlatDevice = true;
        captureArgs_.singleMaxSize = 40U;
        captureArgs_.originalParams.count = 80U;
        child_.u.memcpyAsyncTaskInfo.size = 40U;
        first_.pos = 1U;
        child_.pos = 2U;
        for (TaskInfo* task : {&first_, &child_}) {
            task->sqeNum = 1U;
            task->taskSn = task->id;
            task->u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
            task->u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
            task->u.memcpyAsyncTaskInfo.qos = 3U;
            task->u.memcpyAsyncTaskInfo.partId = 5U;
        }
        first_.u.memcpyAsyncTaskInfo.src = src_;
        first_.u.memcpyAsyncTaskInfo.destPtr = dst_;
        child_.u.memcpyAsyncTaskInfo.src = src_ + 40U;
        child_.u.memcpyAsyncTaskInfo.destPtr = dst_ + 40U;
        for (uint32_t index = 0U; index < 2U; index++) {
            auto& header = hostSqes_[index].memcpyAsyncSqe.header;
            header.type = RT_DAVID_SQE_TYPE_SDMA;
            header.taskId = index + 1U;
            header.wrCqe = 1U;
            header.headUpdate = 0U; // Software SQ does not request hardware head updates.
            header.postP = 1U;
        }
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos)
            .stubs()
            .with(eq(1U))
            .will(returnValue(reinterpret_cast<uint8_t*>(&hostSqes_[0])));
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos)
            .stubs()
            .with(eq(2U))
            .will(returnValue(reinterpret_cast<uint8_t*>(&hostSqes_[1])));
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos)
            .stubs()
            .with(eq(1U))
            .will(returnValue(static_cast<void*>(&deviceSqes_[0])));
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos)
            .stubs()
            .with(eq(2U))
            .will(returnValue(static_cast<void*>(&deviceSqes_[1])));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostMemAlloc)
            .stubs()
            .will(invoke(AllocateSdmaUpdateHostMemory));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostMemFree).stubs().will(invoke(FreeSdmaUpdateHostMemory));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetTransWayByAddr).stubs().will(invoke(GetSdmaUpdateChannel));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemDestroyAddr)
            .stubs()
            .will(invoke(DestroyMemcpyUpdateAddress));
        ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
        ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    }

    void TearDown() override
    {
        ReleaseMemcpyUpdateDma(&first_, &first_.u.memcpyAsyncTaskInfo.dmaAddr);
        ReleaseMemcpyUpdateDma(&child_, &child_.u.memcpyAsyncTaskInfo.dmaAddr);
        g_isAddrFlatDevice = originalAddrFlat_;
        stream_->isSoftwareSqEnable_ = originalSoftwareSqEnable_;
        MemcpyCaptureParamsTest::TearDown();
    }

    void SetCount(size_t count)
    {
        rtTaskParams params = {};
        params.type = RT_TASK_MEMCPY;
        params.memcpyTaskParams = {newDst_, newSrc_, count, captureArgs_.originalParams.kind};
        ApiImpl impl;
        ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    }

    void FinishPreviousUpdate()
    {
        captureModel_->GetGraphUpdateInfo().curApplyUpdateTask.clear();
        PopCompletedTaskGroupUpdateItems(&first_, std::numeric_limits<uint32_t>::max());
        captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    }

    void ResetCaptureKind(rtMemcpyKind kind, uint32_t copyKind, uint32_t copyType)
    {
        captureArgs_.originalParams.kind = kind;
        first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalParams.kind = kind;
        captureArgs_.singleMaxSize = 40U;
        first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->singleMaxSize = captureArgs_.singleMaxSize;
        first_.u.memcpyAsyncTaskInfo.size = 40U;
        child_.u.memcpyAsyncTaskInfo.size = 40U;
        first_.u.memcpyAsyncTaskInfo.copyKind = copyKind;
        first_.u.memcpyAsyncTaskInfo.copyType = copyType;
        child_.u.memcpyAsyncTaskInfo.copyKind = copyKind;
        child_.u.memcpyAsyncTaskInfo.copyType = copyType;
        memcpyHostSource = nullptr;
        first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalSrcAttributes = attributes_;
        if (kind == RT_MEMCPY_KIND_HOST_TO_DEVICE) {
            hostAttributes_ = attributes_;
            hostAttributes_.location.type = RT_MEMORY_LOC_HOST;
            first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalSrcAttributes = hostAttributes_;
            memcpyHostSource = newSrc_;
        }
    }

    void PrepareSnapshotTask(const bool enabled, const bool softwareSq = true)
    {
        ResetCaptureKind(RT_MEMCPY_KIND_HOST_TO_DEVICE, RT_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_DIR_H2D);
        SetCount(70U);
        first_.u.memcpyAsyncTaskInfo.copySize = first_.u.memcpyAsyncTaskInfo.size;
        first_.isEnabled = enabled;
        first_.updateInfo->latestEnabled = !enabled;
        first_.updateInfo->latestValidSqe = std::make_shared<rtDavidSqe_t>();
        stream_->delayRecycleTaskid_.push_back(first_.id);
        stream_->isSoftwareSqEnable_ = softwareSq;
        MOCKER(GetTaskInfo).stubs().will(returnValue(&first_));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemConvertAddr)
            .stubs()
            .will(invoke(ConvertMemcpyUpdateAddress));
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncCopyStub));
        MOCKER(ConvertAsyncDmaForTaskUpdate).stubs().will(invoke(ConvertSnapshotSqeUpload));
        MOCKER(DavidSendTask).stubs().will(invoke(UploadSnapshotTaskSqes));
    }

    rtDavidSqe_t hostSqes_[2] = {};
    rtDavidSqe_t deviceSqes_[2] = {};
    char newSrc_[100] = {};
    char newDst_[100] = {};
    rtPtrAttributes_t hostAttributes_ = {};
    bool originalAddrFlat_ = false;
    bool originalSoftwareSqEnable_ = false;
};

TEST_F(SdmaMemcpyUpdateTest, MemsetUpdateOnUbAcceptsNativeTaskAndRejectsMemcpyFallback)
{
    Runtime* const runtime = Runtime::Instance();
    const bool originalUb = runtime->GetConnectUbFlag();
    ScopeGuard restoreUb([runtime, originalUb]() { runtime->SetConnectUbFlag(originalUb); });
    runtime->SetConnectUbFlag(true);

    TaskInfo native = {};
    native.type = TS_TASK_TYPE_MEMSET;
    native.stream = stream_;
    native.id = 1U;
    native.pos = 1U;
    native.sqeNum = 1U;
    MemcpyCaptureInfo capture = {};
    capture.type = RT_TASK_MEMSET;
    capture.originalMemsetParams = {dst_, 0, sizeof(dst_), 1U};
    capture.originalDstAttributes = attributes_;
    capture.splitTasks = {&native};
    native.u.memsetAsyncTaskInfo.memsetCaptureInfo = &capture;
    ScopeGuard releaseUpdate([&native]() { TaskUpdateInfoFree(&native); });
    rtTaskParams params = {};
    params.type = RT_TASK_MEMSET;
    params.memsetTaskParams = {newDst_, 0x5a, 16U, 1U};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskSetParams(&native, &params, nullptr), RT_ERROR_NONE);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(captureModel_->PrepareTaskUpdate(&native, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 1U);
    const auto& sqe = static_cast<rtDavidSqe_t*>(srcs.front())->memcpyAsyncSqe;
    EXPECT_EQ(sqe.opcode, RT_STARS_MEMCPY_ASYNC_OP_KIND_MEMSET);
    EXPECT_EQ(sqe.u.strideMode0.dstAddrLow, 0x5a5a5a5aU);
    EXPECT_EQ(sqe.u.strideMode0.lengthMove, 16U);

    first_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    MemsetCaptureArgs args = {{dst_, 0, sizeof(dst_), 1U}, attributes_, nullptr};
    DELETE_O(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo);
    ASSERT_EQ(RegisterMemsetCaptureTask(first_, &args), RT_ERROR_NONE);
    runtime->SetConnectUbFlag(false);
    EXPECT_EQ(CacheMemsetTaskParams(first_, params), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel_->PrepareTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_FEATURE_NOT_SUPPORT);

    DELETE_O(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo);
    args.firstTask = nullptr;
    ASSERT_EQ(RegisterMemsetCaptureTask(first_, &args), RT_ERROR_NONE);
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    runtime->SetConnectUbFlag(true);
    EXPECT_EQ(captureModel_->PrepareTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

class NativeMemsetDynamicUpdateTest : public SdmaMemcpyUpdateTest {
protected:
    void SetUp() override
    {
        SdmaMemcpyUpdateTest::SetUp();
        stream_->isSoftwareSqEnable_ = true;
        MOCKER(BatchSendH2DAsyncTask).stubs().will(returnValue(RT_ERROR_NONE));
        MemsetCaptureArgs args = {{dst_, 0x12, MEMSET_SQE_MAX_LEN + 64U, 1U}, attributes_, nullptr};
        for (uint32_t i = 0U; i < 2U; ++i) {
            auto& task = native_[i];
            task.stream = stream_;
            task.id = i + 1U;
            task.pos = i + 1U;
            task.sqeNum = 1U;
            const uint64_t count = i == 0U ? MEMSET_SQE_MAX_LEN : 64U;
            void* const dst = RtValueToPtr<void*>(RtPtrToValue(dst_) + i * MEMSET_SQE_MAX_LEN);
            MemsetAsyncTaskInit(&task, dst, count, 0x12U, count, 1U);
            ASSERT_EQ(RegisterMemsetCaptureTask(task, &args), RT_ERROR_NONE);
            ASSERT_EQ(UpdateHostSqeBufferByTask(&task), RT_ERROR_NONE);
            original_[i] = hostSqes_[i];
        }
    }

    void TearDown() override
    {
        captureModel_->GetGraphUpdateInfo().updateTask.clear();
        captureModel_->GetGraphUpdateInfo().curApplyUpdateTask.clear();
        for (auto& task : native_) {
            TaskUpdateInfoFree(&task);
        }
        delete native_[0].u.memsetAsyncTaskInfo.memsetCaptureInfo;
        native_[0].u.memsetAsyncTaskInfo.memsetCaptureInfo = nullptr;
        SdmaMemcpyUpdateTest::TearDown();
    }

    rtError_t SetParams(size_t count, int32_t value = 0x1a5)
    {
        rtTaskParams params = {};
        params.type = RT_TASK_MEMSET;
        params.memsetTaskParams = {newDst_, value, count, 1U};
        ApiImpl impl;
        return impl.TaskSetParams(&native_[0], &params, nullptr);
    }

    rtError_t SetD32Params(void* dst, size_t count, int32_t value = 0x1a5)
    {
        rtTaskParams params = {};
        params.type = RT_TASK_MEMSET;
        params.memsetTaskParams = {dst, value, count, sizeof(uint32_t)};
        ApiImpl impl;
        return impl.TaskSetParams(&native_[0], &params, nullptr);
    }

    void CompleteLaunch()
    {
        PopCompletedTaskGroupUpdateItems(&native_[0], captureModel_->GetGraphUpdateInfo().launchCnt);
        captureModel_->GetGraphUpdateInfo().curApplyUpdateTask.clear();
        captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    }

    TaskInfo native_[2] = {};
    rtDavidSqe_t original_[2] = {};
};

TEST_F(NativeMemsetDynamicUpdateTest, StateOnlyUpdatesEveryFragmentAndReclaimsEveryQueue)
{
    const auto group = GetTaskEnabledUpdateGroup(&native_[0]);
    ASSERT_EQ(group.size(), 2U);
    EXPECT_EQ(group[0], &native_[0]);
    EXPECT_EQ(group[1], &native_[1]);
    for (const bool enabled : {false, true, false, true}) {
        ASSERT_EQ(captureModel_->RequestTaskEnabled(&native_[0], enabled), RT_ERROR_NONE);
        ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
        for (uint32_t i = 0U; i < 2U; ++i) {
            const auto& task = native_[i];
            EXPECT_EQ(task.isEnabled, static_cast<uint8_t>(enabled));
            ASSERT_NE(task.updateInfo, nullptr);
            ASSERT_EQ(task.updateInfo->updateQueue.size(), 1U);
            const auto& item = task.updateInfo->updateQueue.front();
            EXPECT_FALSE(item.hasParams);
            EXPECT_EQ(item.enabledUpdate, enabled ? TaskEnabledUpdate::ENABLE : TaskEnabledUpdate::DISABLE);
            if (enabled) {
                EXPECT_EQ(std::memcmp(&hostSqes_[i], &original_[i], sizeof(rtDavidSqe_t)), 0);
            } else {
                EXPECT_EQ(hostSqes_[i].memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
            }
        }
        CompleteLaunch();
        for (const auto& task : native_) {
            EXPECT_TRUE(task.updateInfo->updateQueue.empty());
            EXPECT_NE(task.updateInfo->latestValidSqe, nullptr);
        }
    }
}

TEST_F(NativeMemsetDynamicUpdateTest, DisabledParametersAreDeferredAndEnablePublishesAllFragments)
{
    ASSERT_EQ(captureModel_->RequestTaskEnabled(&native_[0], false), RT_ERROR_NONE);
    ASSERT_EQ(SetParams(MEMSET_SQE_MAX_LEN + 7U), RT_ERROR_NONE);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    for (uint32_t i = 0U; i < 2U; ++i) {
        EXPECT_EQ(hostSqes_[i].memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
        ASSERT_NE(native_[i].updateInfo, nullptr);
        ASSERT_EQ(native_[i].updateInfo->updateQueue.size(), 1U);
        EXPECT_FALSE(native_[i].updateInfo->updateQueue.front().hasParams);
    }
    EXPECT_EQ(captureModel_->GetGraphUpdateInfo().updateTask.count(&native_[0]), 1U);
    CompleteLaunch();
    ASSERT_EQ(SetParams(MEMSET_SQE_MAX_LEN + 11U, 0x2b6), RT_ERROR_NONE);
    ASSERT_EQ(captureModel_->RequestTaskEnabled(&native_[0], true), RT_ERROR_NONE);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    for (const auto& task : native_) {
        EXPECT_EQ(task.isEnabled, 1U);
        ASSERT_EQ(task.updateInfo->updateQueue.size(), 1U);
        EXPECT_TRUE(task.updateInfo->updateQueue.front().hasParams);
        EXPECT_EQ(task.updateInfo->updateQueue.front().enabledUpdate, TaskEnabledUpdate::ENABLE);
    }
    EXPECT_EQ(hostSqes_[1].memcpyAsyncSqe.u.strideMode0.lengthMove, 11U);
    CompleteLaunch();
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.targetPtr, newDst_);
    EXPECT_EQ(native_[1].u.memsetAsyncTaskInfo.fillCount, 11U);
    EXPECT_EQ(native_[1].u.memsetAsyncTaskInfo.fillValue, 0xb6b6b6b6U);
    EXPECT_TRUE(native_[0].updateInfo->updateQueue.empty());
    EXPECT_TRUE(native_[1].updateInfo->updateQueue.empty());
}

TEST_F(NativeMemsetDynamicUpdateTest, ZeroAndShortenedParametersRemainCachedAcrossStateOnlyRestore)
{
    for (const size_t count : {size_t{0U}, size_t{1U}, size_t{MEMSET_SQE_MAX_LEN + 3U}}) {
        ASSERT_EQ(SetParams(count), RT_ERROR_NONE);
        ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
        rtDavidSqe_t expected[2] = {hostSqes_[0], hostSqes_[1]};
        CompleteLaunch();
        for (const bool enabled : {false, true}) {
            ASSERT_EQ(captureModel_->RequestTaskEnabled(&native_[0], enabled), RT_ERROR_NONE);
            ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
            if (enabled) {
                for (uint32_t i = 0U; i < 2U; ++i) {
                    EXPECT_EQ(std::memcmp(&hostSqes_[i], &expected[i], sizeof(rtDavidSqe_t)), 0);
                }
            }
            CompleteLaunch();
            EXPECT_TRUE(native_[0].updateInfo->updateQueue.empty());
            EXPECT_TRUE(native_[1].updateInfo->updateQueue.empty());
        }
    }
}

TEST_F(NativeMemsetDynamicUpdateTest, D32UpdateUsesByteCountForSqeAndExecutionInfo)
{
    alignas(uint32_t) uint8_t d32Dst[32] = {};
    auto* const capture = native_[0].u.memsetAsyncTaskInfo.memsetCaptureInfo;
    ASSERT_NE(capture, nullptr);
    capture->splitTasks = {&native_[0]};
    capture->originalMemsetParams = {dst_, 0x12, 2U, sizeof(uint32_t)};
    MemsetAsyncTaskInit(&native_[0], dst_, 8U, 0x12U, 8U, sizeof(uint32_t));
    native_[0].u.memsetAsyncTaskInfo.memsetCaptureInfo = capture;
    ASSERT_EQ(UpdateHostSqeBufferByTask(&native_[0]), RT_ERROR_NONE);

    constexpr uint32_t value = 0x89ABCDEFU;
    ASSERT_EQ(SetD32Params(d32Dst, 3U, static_cast<int32_t>(value)), RT_ERROR_NONE);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.u.strideMode0.lengthMove, 12U);
    CompleteLaunch();
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.targetPtr, d32Dst);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.targetSize, 12U);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.fillCount, 12U);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.fillValue, value);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.elementSize, sizeof(uint32_t));
}

TEST_F(NativeMemsetDynamicUpdateTest, D32NativePrepareUsesByteCountAndRestoresElementCount)
{
    auto* const capture = native_[0].u.memsetAsyncTaskInfo.memsetCaptureInfo;
    ASSERT_NE(capture, nullptr);
    capture->originalMemsetParams = {dst_, 0x12, 2U, sizeof(uint32_t)};
    ASSERT_EQ(CreateUpdateInfoForSplitTask(capture), RT_ERROR_NONE);

    constexpr uint64_t blockBytes = MEMSET_SQE_MAX_LEN;
    constexpr uint64_t count = blockBytes / sizeof(uint32_t) + 3U;
    native_[0].updateInfo->latestParams.u.memsetUpdateParams = {
        newDst_, static_cast<int32_t>(0x89ABCDEFU), count, sizeof(uint32_t)};

    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemsetTaskUpdate(native_[0], dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 2U);
    const auto& headSqe = static_cast<rtDavidSqe_t*>(srcs[0])->memcpyAsyncSqe;
    const auto& tailSqe = static_cast<rtDavidSqe_t*>(srcs[1])->memcpyAsyncSqe;
    EXPECT_EQ(headSqe.opcode, RT_STARS_MEMCPY_ASYNC_OP_KIND_MEMSET);
    EXPECT_EQ(headSqe.u.strideMode0.lengthMove, static_cast<uint32_t>(blockBytes));
    EXPECT_EQ(tailSqe.opcode, RT_STARS_MEMCPY_ASYNC_OP_KIND_MEMSET);
    EXPECT_EQ(tailSqe.u.strideMode0.lengthMove, 12U);

    PopCompletedUpdateItems(&native_[0], 1U);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.targetSize, blockBytes);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.fillCount, blockBytes);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.fillValue, 0x89ABCDEFU);
    EXPECT_EQ(native_[0].u.memsetAsyncTaskInfo.elementSize, sizeof(uint32_t));
    EXPECT_EQ(native_[1].u.memsetAsyncTaskInfo.targetSize, 12U);
    EXPECT_EQ(native_[1].u.memsetAsyncTaskInfo.fillCount, 12U);
    EXPECT_EQ(native_[1].u.memsetAsyncTaskInfo.elementSize, sizeof(uint32_t));
}

TEST_F(SdmaMemcpyUpdateTest, MemsetPrepareNativeShrinksToZeroAndRestoresCapturedSlots)
{
    TaskInfo native[2] = {};
    TaskUpdateInfo updates[2] = {};
    MemcpyCaptureInfo capture = {};
    capture.type = RT_TASK_MEMSET;
    for (uint32_t i = 0; i < 2U; ++i) {
        native[i].type = TS_TASK_TYPE_MEMSET;
        native[i].stream = stream_;
        native[i].id = i + 1U;
        native[i].pos = i + 1U;
        native[i].sqeNum = 1U;
        native[i].isEnabled = 1U;
        native[i].updateInfo = &updates[i];
        capture.splitTasks.push_back(&native[i]);
    }
    native[0].u.memsetAsyncTaskInfo.memsetCaptureInfo = &capture;
    constexpr size_t block = MEMSET_SQE_MAX_LEN;
    for (const size_t count : {block + 1U, size_t{1}, size_t{0}, block + 2U, block * 2U + 1U}) {
        updates[0].latestParams.u.memsetUpdateParams = {newDst_, 0x1a5, count, 1U};
        std::vector<void*> dsts;
        std::vector<void*> srcs;
        std::vector<size_t> sizes;
        if (count > 2U * block) {
            updates[0].latestParams.isValid = 1U;
            updates[0].latestParams.type = RT_TASK_MEMSET;
            native[0].updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
            captureModel_->InsertGraphUpdateTask(&native[0]);
            EXPECT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_INVALID_VALUE);
            EXPECT_EQ(captureModel_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
            EXPECT_TRUE(updates[0].updateQueue.empty());
            EXPECT_TRUE(updates[1].updateQueue.empty());
            break;
        }
        ASSERT_EQ(PrepareMemsetTaskUpdate(native[0], dsts, srcs, sizes), RT_ERROR_NONE);
        ASSERT_EQ(srcs.size(), 2U);
        for (uint32_t i = 0; i < 2U; ++i) {
            const auto& sqe = static_cast<rtDavidSqe_t*>(srcs[i])->memcpyAsyncSqe;
            const size_t offset = i * block;
            if (count <= offset) {
                EXPECT_EQ(sqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
            } else {
                EXPECT_EQ(sqe.opcode, RT_STARS_MEMCPY_ASYNC_OP_KIND_MEMSET);
                EXPECT_EQ(sqe.u.strideMode0.lengthMove, static_cast<uint32_t>(std::min(block, count - offset)));
                EXPECT_EQ(sqe.u.strideMode0.dstAddrLow, 0xa5a5a5a5U);
                EXPECT_EQ(
                    CombineTo64Bit(sqe.u.strideMode0.srcAddrHigh, sqe.u.strideMode0.srcAddrLow),
                    RtPtrToValue(newDst_) + offset);
            }
        }
        PopCompletedUpdateItems(&native[0], 1U);
        EXPECT_TRUE(updates[1].updateQueue.empty());
    }
}

TEST_F(SdmaMemcpyUpdateTest, PreparationQueuesNewAddressesAndCompletionRefreshesExecutionMetadata)
{
    SetCount(55U);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 2U);
    ASSERT_EQ(dsts.size(), 2U);
    ASSERT_EQ(sizes.size(), 2U);
    EXPECT_EQ(dsts[0], &deviceSqes_[0]);
    EXPECT_EQ(dsts[1], &deviceSqes_[1]);
    EXPECT_NE(srcs[0], srcs[1]);
    EXPECT_EQ(sizes[0], sizeof(rtDavidSqe_t));
    auto* firstSqe = static_cast<rtDavidSqe_t*>(srcs[0]);
    auto* childSqe = static_cast<rtDavidSqe_t*>(srcs[1]);
    EXPECT_EQ(firstSqe->memcpyAsyncSqe.u.strideMode0.lengthMove, 40U);
    EXPECT_EQ(childSqe->memcpyAsyncSqe.u.strideMode0.lengthMove, 15U);
    EXPECT_EQ(
        CombineTo64Bit(
            childSqe->memcpyAsyncSqe.u.strideMode0.srcAddrHigh, childSqe->memcpyAsyncSqe.u.strideMode0.srcAddrLow),
        RtPtrToValue(newSrc_ + 40U));
    EXPECT_EQ(firstSqe->memcpyAsyncSqe.mapamPartId, 0U);
    EXPECT_EQ(std::memcmp(srcs[0], &hostSqes_[0], sizeof(hostSqes_[0])), 0);
    EXPECT_EQ(std::memcmp(srcs[1], &hostSqes_[1], sizeof(hostSqes_[1])), 0);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.destPtr, dst_ + 40U);
    EXPECT_EQ(deviceSqes_[0].memcpyAsyncSqe.header.type, 0U);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    ASSERT_NE(child_.updateInfo, nullptr);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 15U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.destPtr, newDst_ + 40U);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_TRUE(child_.updateInfo->updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdateTest, ShrinkZeroAndGrowPreserveTopologyAndLatestCache)
{
    first_.taskSn = 0x00110007U;
    child_.taskSn = 0x00220009U;
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    for (const size_t count : {55U, 20U, 0U, 70U, 80U}) {
        SetCount(count);
        ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
        PopCompletedTaskGroupUpdateItems(&first_, captureModel_->GetGraphUpdateInfo().launchCnt);
        EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.size, std::min(count, 40UL));
        EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, (count > 40U) ? count - 40U : 0U);
        EXPECT_EQ(
            hostSqes_[0].memcpyAsyncSqe.header.type,
            (count == 0U) ? RT_DAVID_SQE_TYPE_PLACE_HOLDER : RT_DAVID_SQE_TYPE_SDMA);
        EXPECT_EQ(
            hostSqes_[1].memcpyAsyncSqe.header.type,
            (count <= 40U) ? RT_DAVID_SQE_TYPE_PLACE_HOLDER : RT_DAVID_SQE_TYPE_SDMA);
        EXPECT_EQ(hostSqes_[0].commonSqe.sqeHeader.taskId, first_.taskSn);
        EXPECT_EQ(hostSqes_[1].commonSqe.sqeHeader.taskId, child_.taskSn);
        EXPECT_EQ(std::memcmp(hostSqes_, deviceSqes_, sizeof(hostSqes_)), 0);
        EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalParams.count, 80U);
        EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks[0], &first_);
        EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks[1], &child_);
        EXPECT_NE(child_.updateInfo, nullptr);
        EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, count);
        FinishPreviousUpdate();
    }
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, newSrc_ + 40U);
}

TEST_F(SdmaMemcpyUpdateTest, LatestSqeBufferRemainsOwnedAfterMatchingLaunchIsPopped)
{
    SetCount(80U);
    MOCKER(MemcopyAsync).expects(exactly(4)).will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    std::weak_ptr<void> buffer = first_.updateInfo->updateQueue.front().hostSqeBuffer;
    EXPECT_EQ(first_.updateInfo->latestValidSqe, buffer.lock());
    PopCompletedTaskGroupUpdateItems(&first_, 0U);
    EXPECT_FALSE(buffer.expired());
    PopCompletedTaskGroupUpdateItems(&first_, captureModel_->GetGraphUpdateInfo().launchCnt);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_FALSE(buffer.expired());
    EXPECT_EQ(std::memcmp(hostSqes_, deviceSqes_, sizeof(hostSqes_)), 0);
    FinishPreviousUpdate();
    SetCount(40U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_TRUE(buffer.expired());
    EXPECT_EQ(first_.updateInfo->latestValidSqe, first_.updateInfo->updateQueue.back().hostSqeBuffer);
    EXPECT_EQ(std::memcmp(hostSqes_, deviceSqes_, sizeof(hostSqes_)), 0);
}

TEST_F(SdmaMemcpyUpdateTest, SetParamsCachesNewAddressesWithoutQueryingTransferChannel)
{
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetTransWayByAddr).expects(never());
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {newDst_ + 1, newSrc_ + 1, 60U, captureArgs_.originalParams.kind};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    const auto& cached = first_.updateInfo->latestParams.u.memcpyUpdateParams;
    EXPECT_EQ(cached.dst, params.memcpyTaskParams.dst);
    EXPECT_EQ(cached.src, params.memcpyTaskParams.src);
    EXPECT_EQ(cached.count, params.memcpyTaskParams.count);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdateTest, UbConnectionFlagDoesNotRejectSdmaUpdates)
{
    SetCount(70U);
    Runtime* const runtime = const_cast<Runtime*>(Runtime::Instance());
    const bool originalConnectUbFlag = runtime->GetConnectUbFlag();
    ScopeGuard restoreConnectUbFlag(
        [runtime, originalConnectUbFlag]() { runtime->SetConnectUbFlag(originalConnectUbFlag); });
    runtime->SetConnectUbFlag(true);
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_SDMA);
}

TEST_F(SdmaMemcpyUpdateTest, PreparationFailurePreservesAllExecutionState)
{
    SetCount(70U);
    MOCKER(MemcpyAsyncTaskInitV3).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    const rtDavidSqe_t oldFirst = hostSqes_[0];
    MOCKER(MemcopyAsync).expects(never());
    EXPECT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(std::memcmp(&oldFirst, &hostSqes_[0], sizeof(oldFirst)), 0);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 70U);
}

TEST_F(SdmaMemcpyUpdateTest, PcieDescriptorsTransferToTasksAndOldDescriptorsAreReleasedOnCompletion)
{
    first_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    child_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    SetCount(70U);
    sdmaUpdateChannel = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemConvertAddr)
        .expects(exactly(2))
        .will(invoke(ConvertMemcpyUpdateAddress));
    MOCKER(MemcopyAsync).expects(exactly(2)).will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    ASSERT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    ASSERT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    void* const firstDma = first_.updateInfo->updateQueue.front().memcpyInfo.dmaAddr.phyAddr.src;
    void* const childDma = child_.updateInfo->updateQueue.front().memcpyInfo.dmaAddr.phyAddr.src;
    EXPECT_NE(firstDma, nullptr);
    EXPECT_NE(childDma, nullptr);
    EXPECT_EQ(deviceSqes_[0].pcieDmaSqe.header.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(deviceSqes_[0].commonSqe.sqeHeader.taskId, first_.taskSn);
    EXPECT_EQ(deviceSqes_[1].commonSqe.sqeHeader.taskId, child_.taskSn);
    EXPECT_TRUE(releasedMemcpyUpdateDma.empty());
    first_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src = src_;
    child_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src = dst_;
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_EQ(releasedMemcpyUpdateDma, (std::vector<void*>{src_, dst_}));
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, firstDma);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, childDma);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.destPtr, newDst_ + 40U);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_TRUE(child_.updateInfo->updateQueue.empty());
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_EQ(releasedMemcpyUpdateDma.size(), 2U);
}

TEST_F(SdmaMemcpyUpdateTest, UploadFailureKeepsPreparedStateAndProtectsSubmittedBuffers)
{
    SetCount(70U);
    sdmaUploadFailAt = 2U;
    MOCKER(MemcopyAsync).expects(exactly(2)).will(invoke(UploadSdmaUpdateBuffer));
    EXPECT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.u.strideMode0.lengthMove, 40U);
    EXPECT_EQ(deviceSqes_[0].memcpyAsyncSqe.u.strideMode0.lengthMove, 40U);
    EXPECT_EQ(deviceSqes_[1].memcpyAsyncSqe.u.strideMode0.lengthMove, 0U);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(captureModel_->GetGraphUpdateInfo().launchCnt, 0U);
    std::weak_ptr<void> buffer = first_.updateInfo->updateQueue.front().hostSqeBuffer;
    EXPECT_FALSE(buffer.expired());
    PopCompletedTaskGroupUpdateItems(&first_, std::numeric_limits<uint32_t>::max());
    EXPECT_FALSE(buffer.expired());
    EXPECT_EQ(first_.updateInfo->latestValidSqe, buffer.lock());
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 30U);
}

TEST_F(SdmaMemcpyUpdateTest, SnapshotPublishesNormalCacheAndKeepsDisabledExecution)
{
    PrepareSnapshotTask(false);
    const auto oldCache = first_.updateInfo->latestValidSqe;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(stream_->UpdateSnapShotSqe(), RT_ERROR_NONE);
    const auto newCache = first_.updateInfo->latestValidSqe;
    ASSERT_NE(newCache, nullptr);
    EXPECT_NE(newCache, oldCache);
    EXPECT_EQ(static_cast<rtDavidSqe_t*>(newCache.get())->commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(hostSqes_[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(std::memcmp(hostSqes_, deviceSqes_, sizeof(rtDavidSqe_t)), 0);
    EXPECT_FALSE(first_.isEnabled);
    EXPECT_TRUE(first_.updateInfo->latestEnabled);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(captureModel_->PrepareTaskEnabledUpdate(&first_, true, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 1U);
    EXPECT_EQ(srcs.front(), newCache.get());
    EXPECT_EQ(std::memcmp(hostSqes_, newCache.get(), sizeof(rtDavidSqe_t)), 0);
    EXPECT_FALSE(first_.updateInfo->updateQueue.back().hasParams);
    EXPECT_EQ(memcpyUpdateDescriptorCount, 1U);
}

TEST_F(SdmaMemcpyUpdateTest, SnapshotSynchronizationFailureRetainsOldCache)
{
    PrepareSnapshotTask(true);
    const auto oldCache = first_.updateInfo->latestValidSqe;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(stream_->UpdateSnapShotSqe(), RT_ERROR_DRV_ERR);
    EXPECT_EQ(first_.updateInfo->latestValidSqe, oldCache);
    EXPECT_TRUE(first_.isEnabled);
    EXPECT_FALSE(first_.updateInfo->latestEnabled);
    EXPECT_EQ(hostSqes_[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(memcpyUpdateDescriptorCount, 1U);
}

TEST_F(SdmaMemcpyUpdateTest, SnapshotEnabledTaskPublishesConvertedDescriptorAndEnableReusesIt)
{
    PrepareSnapshotTask(true);
    const auto oldCache = first_.updateInfo->latestValidSqe;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(stream_->UpdateSnapShotSqe(), RT_ERROR_NONE);
    const auto newCache = first_.updateInfo->latestValidSqe;
    ASSERT_NE(newCache, nullptr);
    EXPECT_NE(newCache, oldCache);
    const auto* const sqe = static_cast<const rtDavidSqe_t*>(newCache.get());
    const uint64_t descriptor = static_cast<uint64_t>(sqe->pcieDmaSqe.pcieDmaSqAddrLow) |
                                (static_cast<uint64_t>(sqe->pcieDmaSqe.pcieDmaSqAddrHigh) << 32U);
    EXPECT_EQ(descriptor, RtPtrToValue(first_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src));
    EXPECT_EQ(sqe->pcieDmaSqe.pcieDmaSqTailPtr, first_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.len);
    EXPECT_EQ(std::memcmp(hostSqes_, newCache.get(), sizeof(rtDavidSqe_t)), 0);
    EXPECT_EQ(std::memcmp(deviceSqes_, newCache.get(), sizeof(rtDavidSqe_t)), 0);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(captureModel_->PrepareTaskEnabledUpdate(&first_, true, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 1U);
    EXPECT_EQ(srcs.front(), newCache.get());
    EXPECT_EQ(memcpyUpdateDescriptorCount, 1U);
}

TEST_F(SdmaMemcpyUpdateTest, SnapshotZeroLengthTailSkipsDescriptorConversion)
{
    PrepareSnapshotTask(false);
    first_.u.memcpyAsyncTaskInfo.size = 0U;
    first_.u.memcpyAsyncTaskInfo.copySize = 0U;
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(stream_->UpdateSnapShotSqe(), RT_ERROR_NONE);
    ASSERT_NE(first_.updateInfo->latestValidSqe, nullptr);
    const auto* const sqe = static_cast<const rtDavidSqe_t*>(first_.updateInfo->latestValidSqe.get());
    EXPECT_EQ(sqe->commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(hostSqes_[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(memcpyUpdateDescriptorCount, 0U);
}

TEST_F(SdmaMemcpyUpdateTest, SnapshotPreparationFailureLeavesOutputAndCacheUnchanged)
{
    PrepareSnapshotTask(false);
    auto* const davidStream = dynamic_cast<DavidStream*>(stream_);
    ASSERT_NE(davidStream, nullptr);
    const auto oldCache = first_.updateInfo->latestValidSqe;
    std::shared_ptr<void> normal = oldCache;
    Stream* const ctrlStream = stream_->Context_()->GetCtrlSQStream();
    first_.sqeNum = 0U;
    EXPECT_EQ(davidStream->UpdateMemcpyTaskAndSqe(&first_, ctrlStream, normal), RT_ERROR_INVALID_VALUE);
    first_.sqeNum = SQE_NUM_PER_TASK_MAX + 1U;
    EXPECT_EQ(davidStream->UpdateMemcpyTaskAndSqe(&first_, ctrlStream, normal), RT_ERROR_INVALID_VALUE);
    first_.sqeNum = 1U;
    sdmaAllocationFailAt = sdmaAllocationCount + 1U;
    EXPECT_EQ(davidStream->UpdateMemcpyTaskAndSqe(&first_, ctrlStream, normal), RT_ERROR_DRV_ERR);
    sdmaAllocationFailAt = sdmaAllocationCount + 2U;
    EXPECT_EQ(davidStream->UpdateMemcpyTaskAndSqe(&first_, ctrlStream, normal), RT_ERROR_DRV_ERR);
    EXPECT_EQ(sdmaFreeCount, 1U);
    sdmaAllocationFailAt = 0U;
    sdmaUploadFailAt = 1U;
    EXPECT_EQ(davidStream->UpdateMemcpyTaskAndSqe(&first_, ctrlStream, normal), RT_ERROR_DRV_ERR);
    EXPECT_EQ(sdmaFreeCount, 3U);
    EXPECT_EQ(normal, oldCache);
    EXPECT_EQ(first_.updateInfo->latestValidSqe, oldCache);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdateTest, SnapshotHardwareSqKeepsOriginalPreparation)
{
    PrepareSnapshotTask(false, false);
    const auto oldCache = first_.updateInfo->latestValidSqe;
    auto* const davidStream = dynamic_cast<DavidStream*>(stream_);
    ASSERT_NE(davidStream, nullptr);
    std::shared_ptr<void> normal;
    ASSERT_EQ(
        davidStream->UpdateMemcpyTaskAndSqe(&first_, stream_->Context_()->GetCtrlSQStream(), normal), RT_ERROR_NONE);
    EXPECT_EQ(normal, nullptr);
    EXPECT_EQ(first_.updateInfo->latestValidSqe, oldCache);
    EXPECT_EQ(hostSqes_[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_SDMA);
    EXPECT_EQ(deviceSqes_[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(sdmaAllocationCount, 1U);
    EXPECT_EQ(sdmaFreeCount, 1U);
}

TEST_F(SdmaMemcpyUpdateTest, SnapshotMemcpy2DKeepsOriginalPreparation)
{
    PrepareSnapshotTask(false);
    first_.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    first_.u.memcpyAsyncTaskInfo.dmaAddr.fixed_size = 40U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopy2D).stubs().will(returnValue(RT_ERROR_NONE));
    const auto oldCache = first_.updateInfo->latestValidSqe;
    auto* const davidStream = dynamic_cast<DavidStream*>(stream_);
    ASSERT_NE(davidStream, nullptr);
    std::shared_ptr<void> normal;
    ASSERT_EQ(
        davidStream->UpdateMemcpyTaskAndSqe(&first_, stream_->Context_()->GetCtrlSQStream(), normal), RT_ERROR_NONE);
    EXPECT_EQ(normal, nullptr);
    EXPECT_EQ(first_.updateInfo->latestValidSqe, oldCache);
    EXPECT_EQ(hostSqes_[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(deviceSqes_[0].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(memcpyUpdateDescriptorCount, 0U);
    EXPECT_EQ(sdmaAllocationCount, 1U);
    EXPECT_EQ(sdmaFreeCount, 1U);
}

TEST_F(SdmaMemcpyUpdateTest, MultipleLaunchesKeepIndependentSnapshotsUntilEachCompletion)
{
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    SetCount(55U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    std::weak_ptr<void> firstBuffer = first_.updateInfo->updateQueue.front().hostSqeBuffer;
    SetCount(20U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    ASSERT_EQ(first_.updateInfo->updateQueue.size(), 2U);
    ASSERT_EQ(child_.updateInfo->updateQueue.size(), 2U);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_TRUE(firstBuffer.expired());
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 15U);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 20U);
    PopCompletedTaskGroupUpdateItems(&first_, 2U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.size, 20U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 0U);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_TRUE(child_.updateInfo->updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdateTest, CountExceedingSlotCapacityFailsAfterPreparingAvailableSlots)
{
    SetCount(81U);
    MOCKER(MemcopyAsync).expects(never());
    EXPECT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_.updateInfo->updateQueue.front().memcpyInfo.count, 40U);
    EXPECT_EQ(child_.updateInfo->updateQueue.front().memcpyInfo.count, 40U);
    EXPECT_EQ(captureModel_->GetGraphUpdateInfo().launchCnt, 0U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
}

TEST_F(SdmaMemcpyUpdateTest, AllocationAndInitializationFailuresReleaseAllPreparedBuffers)
{
    SetCount(70U);
    sdmaAllocationFailAt = 2U;
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_DRV_ERR);
    EXPECT_EQ(sdmaFreeCount, 0U);
    ASSERT_EQ(srcs.size(), 1U);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);

    sdmaAllocationFailAt = 0U;
    sdmaNullAllocation = true;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_MEMORY_ALLOCATION);
    sdmaNullAllocation = false;
    MOCKER(MemcpyAsyncTaskInitV3).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_DRV_ERR);
    EXPECT_EQ(sdmaFreeCount, 0U);
    EXPECT_EQ(srcs.size(), 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    TaskUpdateInfoFree(&first_);
    EXPECT_EQ(sdmaFreeCount, 1U);
    EXPECT_EQ(first_.updateInfo, nullptr);
}

TEST_F(SdmaMemcpyUpdateTest, AddressResolutionFailureDoesNotAllocateOrPublish)
{
    SetCount(70U);
    MOCKER(ConvertCpyType).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(sdmaAllocationCount, 0U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdateTest, HostSourceUsesThePlatformMappingOrPciePath)
{
    constexpr bool useMapping = MEMCPY_HOST_MAPPING_QUERY_COUNT != 0U;
    ResetCaptureKind(
        RT_MEMCPY_KIND_HOST_TO_DEVICE, useMapping ? RT_MEMCPY_DEVICE_TO_DEVICE : RT_MEMCPY_HOST_TO_DEVICE,
        useMapping ? RT_MEMCPY_DIR_D2D_SDMA : RT_MEMCPY_DIR_H2D);
    SetCount(70U);
    char mapped[100] = {};
    void* mappedAddress = mapped;
    auto* const mappedAddressOutput = outBoundP(&mappedAddress, sizeof(mappedAddress));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostGetDevPointer)
        .expects(exactly(MEMCPY_HOST_MAPPING_QUERY_COUNT))
        .with(eq(static_cast<void*>(newSrc_)), mockcpp::any(), mappedAddressOutput, eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemConvertAddr)
        .expects(exactly(useMapping ? 0U : 2U))
        .will(invoke(ConvertMemcpyUpdateAddress));
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    char* const expectedSource = useMapping ? mapped : newSrc_;
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, expectedSource);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, expectedSource + 40U);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.src, newSrc_);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.kind, RT_MEMCPY_KIND_HOST_TO_DEVICE);
}

TEST_F(SdmaMemcpyUpdateTest, CapturedH2DFragmentsKeepPciePathOnUpdate)
{
    ResetCaptureKind(RT_MEMCPY_KIND_HOST_TO_DEVICE, RT_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_DIR_H2D);
    SetCount(70U);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostGetDevPointer).expects(never());
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemConvertAddr)
        .expects(exactly(2))
        .will(invoke(ConvertMemcpyUpdateAddress));
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(hostSqes_[0].pcieDmaSqe.header.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(hostSqes_[1].pcieDmaSqe.header.type, RT_DAVID_SQE_TYPE_ASYNCDMA);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, newSrc_ + 40U);
    EXPECT_NE(first_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, nullptr);
    EXPECT_NE(child_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, nullptr);
}

TEST_F(SdmaMemcpyUpdateTest, AddressModeOnDavidRebuildsSqeWithoutOptionalCaptureConfiguration)
{
    ResetCaptureKind(
        static_cast<rtMemcpyKind>(RT_MEMCPY_ADDR_DEVICE_TO_DEVICE), RT_MEMCPY_ADDR_DEVICE_TO_DEVICE,
        RT_MEMCPY_ADDR_D2D_SDMA);
    SetCount(70U);
    first_.u.memcpyAsyncTaskInfo.d2dOffsetFlag = true;
    first_.u.memcpyAsyncTaskInfo.srcOffset = 9U;
    first_.u.memcpyAsyncTaskInfo.dstOffset = 17U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemAddressTranslate).expects(never());
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.header.preP, 1U);
    EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.d2dOffsetFlag, 0U);
    EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.u.strideMode0.srcOffsetLow, 0U);
    EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.u.strideMode0.dstOffsetLow, 0U);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
}

TEST_F(SdmaMemcpyUpdateTest, CqeRefreshesCompletedLaunchWithoutConsumingTheNextUpdate)
{
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    SetCount(55U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    SetCount(70U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    uint64_t executedTimes = 0U;
    const size_t copySize = sizeof(executedTimes);
    const void* const timesAddress = static_cast<const void*>(captureModel_->GetExecutedTimesSvm());
    constexpr auto copyKind = RT_MEMCPY_DEVICE_TO_HOST;
    constexpr auto moduleId = INVALID_COPY_MODULEID;
    auto* const executedTimesOutput = outBoundP(static_cast<void*>(&executedTimes), copySize);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync)
        .expects(once())
        .with(executedTimesOutput, eq(copySize), eq(timesAddress), eq(copySize), eq(copyKind), eq(true), eq(moduleId))
        .will(returnValue(RT_ERROR_NONE));
    PopTaskUpdateItemsOnCqe(&first_);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 40U);
    ASSERT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    ASSERT_EQ(child_.updateInfo->updateQueue.size(), 2U);
    EXPECT_EQ(child_.updateInfo->updateQueue.front().launchNo, 1U);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 15U);
    ASSERT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    ASSERT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_.updateInfo->updateQueue.front().launchNo, 2U);
    EXPECT_EQ(child_.updateInfo->updateQueue.front().launchNo, 2U);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 70U);
}

TEST_F(SdmaMemcpyUpdateTest, OfflineHostCopiesUseSdmaRatherThanBackendPlaceholders)
{
    memcpyUpdateRunMode = RT_RUN_MODE_OFFLINE;
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    const rtMemcpyKind kinds[] = {RT_MEMCPY_KIND_HOST_TO_DEVICE, RT_MEMCPY_KIND_DEVICE_TO_HOST};
    const uint32_t copyKinds[] = {RT_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_DEVICE_TO_HOST};
    const uint32_t copyTypes[] = {RT_MEMCPY_DIR_H2D, RT_MEMCPY_DIR_D2H};
    for (size_t index = 0U; index < 2U; index++) {
        FinishPreviousUpdate();
        ResetCaptureKind(kinds[index], copyKinds[index], copyTypes[index]);
        SetCount(70U);
        ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
        PopCompletedTaskGroupUpdateItems(&first_, captureModel_->GetGraphUpdateInfo().launchCnt);
        EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.header.type, RT_DAVID_SQE_TYPE_SDMA);
        EXPECT_EQ(hostSqes_[0].memcpyAsyncSqe.u.strideMode0.lengthMove, 40U);
        EXPECT_EQ(hostSqes_[1].memcpyAsyncSqe.u.strideMode0.lengthMove, 30U);
        EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
        EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.destPtr, newDst_ + 40U);
        EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.copyType, copyTypes[index]);
    }
}

TEST_F(SdmaMemcpyUpdateTest, ModelExecutionFailureReturnsErrorAndRetainsBuffers)
{
    SetCount(70U);
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    MOCKER_CPP(&CaptureModel::PreModelExecute).stubs().will(invoke(PrepareSdmaPreExecute));
    MOCKER_CPP(&CaptureModel::ExecuteModel).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(captureModel_->ExecuteAsync(stream_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    ASSERT_NE(child_.updateInfo, nullptr);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_.updateInfo->latestParams.u.memcpyUpdateParams.count, 70U);
    EXPECT_NE(first_.updateInfo->updateQueue.front().hostSqeBuffer, nullptr);
    EXPECT_NE(child_.updateInfo->updateQueue.front().hostSqeBuffer, nullptr);
}

TEST_F(SdmaMemcpyUpdateTest, ChildCqeRefreshesOnlyItselfBeforeTheParentCompletes)
{
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    SetCount(55U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    SetCount(70U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    PopCompletedUpdateItems(&child_, 1U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, newSrc_ + 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 15U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 2U);
    ASSERT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(child_.updateInfo->updateQueue.front().launchNo, 2U);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 15U);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    PopCompletedUpdateItems(&child_, 2U);
    PopCompletedTaskGroupUpdateItems(&first_, 2U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 30U);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_TRUE(child_.updateInfo->updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdateTest, CqeReadFailurePreservesPendingUpdatesAndExecutionAddresses)
{
    SetCount(55U);
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    PopTaskUpdateItemsOnCqe(&first_);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, src_ + 40U);
}

TEST_F(SdmaMemcpyUpdateTest, CqeWithoutExecutedTimesSvmDoesNotReadExecutionCount)
{
    SetCount(55U);
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    captureModel_->executedTimesSvm_ = nullptr;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).expects(never());
    PopTaskUpdateItemsOnCqe(&first_);
    EXPECT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(child_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, src_ + 40U);
}

TEST_F(SdmaMemcpyUpdateTest, TasksWithoutAModelOrUpdateInformationDoNotReadExecutionCount)
{
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).expects(never());
    PopTaskUpdateItemsOnCqe(&first_);
    SetCount(20U);
    stream_->SetModel(nullptr);
    ScopeGuard restoreModel([this]() { stream_->SetModel(captureModel_.get()); });
    PopTaskUpdateItemsOnCqe(&first_);
    PopCompletedUpdateItems(nullptr, 1U);
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.src, src_);
}

TEST_F(SdmaMemcpyUpdateTest, PendingPcieDmaAndSqeBuffersAreFreedWithoutReleasingTheActiveDescriptor)
{
    first_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    child_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    sdmaUpdateChannel = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemConvertAddr)
        .expects(exactly(4))
        .will(invoke(ConvertMemcpyUpdateAddress));
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    SetCount(55U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    PopCompletedTaskGroupUpdateItems(&first_, 1U);
    void* const activeFirstDma = first_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src;
    void* const activeChildDma = child_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src;
    SetCount(70U);
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    void* const pendingFirstDma = first_.updateInfo->updateQueue.front().memcpyInfo.dmaAddr.phyAddr.src;
    void* const pendingChildDma = child_.updateInfo->updateQueue.front().memcpyInfo.dmaAddr.phyAddr.src;
    std::weak_ptr<void> firstBuffer = first_.updateInfo->updateQueue.front().hostSqeBuffer;
    std::weak_ptr<void> childBuffer = child_.updateInfo->updateQueue.front().hostSqeBuffer;
    TaskUpdateInfoFree(&first_);
    TaskUpdateInfoFree(&child_);
    EXPECT_EQ(releasedMemcpyUpdateDma, (std::vector<void*>{pendingFirstDma, pendingChildDma}));
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, activeFirstDma);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, activeChildDma);
    EXPECT_EQ(first_.updateInfo, nullptr);
    EXPECT_EQ(child_.updateInfo, nullptr);
    EXPECT_TRUE(firstBuffer.expired());
    EXPECT_TRUE(childBuffer.expired());
    TaskUpdateInfoFree(&first_);
    EXPECT_EQ(releasedMemcpyUpdateDma.size(), 2U);
}

TEST_F(SdmaMemcpyUpdateTest, FailedDmaDestructionKeepsTheDescriptorForTheCaller)
{
    DMA_ADDR descriptor = {};
    descriptor.phyAddr.src = src_;
    memcpyUpdateDestroyError = RT_ERROR_DRV_ERR;
    ReleaseMemcpyUpdateDma(&first_, &descriptor);
    EXPECT_EQ(descriptor.phyAddr.src, src_);
    DMA_ADDR emptyDescriptor = {};
    ReleaseMemcpyUpdateDma(&first_, &emptyDescriptor);
    EXPECT_EQ(emptyDescriptor.phyAddr.src, nullptr);
    EXPECT_TRUE(releasedMemcpyUpdateDma.empty());
    memcpyUpdateDestroyError = RT_ERROR_NONE;
}

TEST_F(SdmaMemcpyUpdateTest, MissingDeviceSqeAddressReleasesTheTemporaryPcieDescriptorAndBuffer)
{
    first_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    child_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    first_.pos = 3U;
    SetCount(55U);
    sdmaUpdateChannel = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemConvertAddr)
        .expects(once())
        .will(invoke(ConvertMemcpyUpdateAddress));
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().with(eq(3U)).will(returnValue(static_cast<void*>(nullptr)));
    MOCKER_CPP(&Stream::GetHostSqeAddrByPos)
        .stubs()
        .with(eq(3U))
        .will(returnValue(reinterpret_cast<uint8_t*>(&hostSqes_[0])));
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&first_, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(first_.updateInfo->updateQueue.empty());
    EXPECT_EQ(releasedMemcpyUpdateDma.size(), 1U);
    EXPECT_EQ(sdmaAllocationCount, sdmaFreeCount);
}

TEST_F(SdmaMemcpyUpdateTest, GrowthBeyondCapturedCountFitsTheOriginalSlotCapacity)
{
    first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalParams.count = 50U;
    child_.u.memcpyAsyncTaskInfo.size = 10U;
    SetCount(80U);
    MOCKER(MemcopyAsync).stubs().will(invoke(UploadSdmaUpdateBuffer));
    ASSERT_EQ(captureModel_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(first_.updateInfo->updateQueue.front().memcpyInfo.count, 40U);
    EXPECT_EQ(child_.updateInfo->updateQueue.front().memcpyInfo.count, 40U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalParams.count, 50U);
}

TEST_F(SdmaMemcpyUpdateTest, EnqueueRequiresPreallocatedUpdateInformation)
{
    TaskUpdateItem update = {};
    update.launchNo = 1U;
    EXPECT_EQ(EnqueueTaskUpdate(&first_, update), RT_ERROR_INVALID_VALUE);
    SetCount(20U);
    ASSERT_EQ(EnqueueTaskUpdate(&first_, update), RT_ERROR_NONE);
    ASSERT_EQ(first_.updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_.updateInfo->updateQueue.front().launchNo, 1U);
}

TEST_F(MemcpyCaptureParamsTest, RejectsChangedAttributesAndPreservesOriginalCache)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = captureArgs_.originalParams;
    MemcpyCaptureInfo* const captureInfo = first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
    ApiImpl impl;
    ++captureInfo->originalSrcAttributes.location.id;
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_INVALID_VALUE);
    captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    captureInfo->originalSrcAttributes = attributes_;
    captureInfo->originalDstAttributes.location.type = RT_MEMORY_LOC_HOST;
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_INVALID_VALUE);
    captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    captureInfo->originalDstAttributes = attributes_;
    ++captureInfo->originalDstAttributes.pageSize;
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureInfo->originalParams.count, 100U);
    ASSERT_NE(first_.updateInfo, nullptr);
    EXPECT_EQ(first_.updateInfo->latestParams.isValid, 0U);
    rtTaskParams queried = {};
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.src, src_);
    EXPECT_EQ(queried.memcpyTaskParams.dst, dst_);
    EXPECT_EQ(queried.memcpyTaskParams.count, 100U);
    EXPECT_EQ(captureModel_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
}

TEST_F(MemcpyCaptureParamsTest, EverySourceAndDestinationAttributeMustMatchTheInitialCapture)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = captureArgs_.originalParams;
    MemcpyCaptureInfo* const capture = first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
    for (rtPtrAttributes_t* const original : {&capture->originalSrcAttributes, &capture->originalDstAttributes}) {
        const rtPtrAttributes_t saved = *original;
        original->location.type = RT_MEMORY_LOC_HOST;
        EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_INVALID_VALUE);
        *original = saved;
        ++original->location.id;
        EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_INVALID_VALUE);
        *original = saved;
        ++original->pageSize;
        EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_INVALID_VALUE);
        *original = saved;
    }
    EXPECT_EQ(first_.updateInfo, nullptr);
    EXPECT_EQ(capture->originalParams.count, 100U);
}

TEST_F(MemcpyCaptureParamsTest, InvalidUserParametersDoNotOverwriteTheLatestSuccessfulSet)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {dst_, src_, 20U, captureArgs_.originalParams.kind};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_NONE);
    const rtTaskParams validParams = params;
    for (uint32_t invalidField = 0U; invalidField < 6U; ++invalidField) {
        params = validParams;
        switch (invalidField) {
            case 0U:
                params.memcpyTaskParams.src = nullptr;
                break;
            case 1U:
                params.memcpyTaskParams.dst = nullptr;
                break;
            case 2U:
                params.memcpyTaskParams.kind = RT_MEMCPY_KIND_HOST_TO_DEVICE;
                break;
            case 3U:
                params.taskGrp = reinterpret_cast<decltype(params.taskGrp)>(src_);
                break;
            case 4U:
                params.opInfoPtr = src_;
                break;
            default:
                params.opInfoSize = 1U;
                break;
        }
        EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_INVALID_VALUE);
        rtTaskParams queried = {};
        ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
        EXPECT_EQ(queried.memcpyTaskParams.src, src_);
        EXPECT_EQ(queried.memcpyTaskParams.dst, dst_);
        EXPECT_EQ(queried.memcpyTaskParams.count, 20U);
        EXPECT_EQ(queried.memcpyTaskParams.kind, validParams.memcpyTaskParams.kind);
    }
}

TEST_F(MemcpyCaptureParamsTest, AttributeQueryFailuresDoNotAllocateChildUpdateInformation)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    char newSrc[100] = {};
    char newDst[100] = {};
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = {newDst, newSrc, 20U, captureArgs_.originalParams.kind};
    memcpyAttributeQueryCount = 0U;
    memcpyAttributeQueryFailAt = 1U;
    EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_DRV_ERR);
    memcpyAttributeQueryCount = 0U;
    memcpyAttributeQueryFailAt = 2U;
    EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_DRV_ERR);
    EXPECT_EQ(first_.updateInfo, nullptr);
    EXPECT_EQ(child_.updateInfo, nullptr);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->originalParams.count, 100U);
}

TEST_F(MemcpyCaptureParamsTest, CacheRejectsInternalWrongTypeAndMissingCaptureInformation)
{
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = captureArgs_.originalParams;
    first_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_INVALID_VALUE);
    first_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);
    first_.type = TS_TASK_TYPE_NOTIFY_RECORD;
    EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_INVALID_VALUE);
    first_.type = TS_TASK_TYPE_MEMCPY;
    EXPECT_EQ(CacheMemcpyTaskParams(&first_, &params), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(first_.updateInfo, nullptr);
}

TEST_F(MemcpyCaptureParamsTest, NonAsyncCopiesKeepOriginalGetParams)
{
    MemcpyAsyncTaskInfo& memcpyInfo = first_.u.memcpyAsyncTaskInfo;
    memcpyInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    memcpyInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
    memcpyInfo.src = src_;
    memcpyInfo.destPtr = dst_;
    memcpyInfo.srcPitch = 32U;
    memcpyInfo.dstPitch = 24U;
    memcpyInfo.width = 16U;
    memcpyInfo.height = 2U;
    ApiImpl impl;
    rtTaskParams params = {};
    ASSERT_EQ(impl.TaskGetParams(&first_, &params), RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_MEMCPY_2D);
    EXPECT_EQ(params.memcpy2DTaskParams.src, src_);
    EXPECT_EQ(params.memcpy2DTaskParams.dst, dst_);
    EXPECT_EQ(params.memcpy2DTaskParams.spitch, 32U);
    EXPECT_EQ(params.memcpy2DTaskParams.dpitch, 24U);
    EXPECT_EQ(params.memcpy2DTaskParams.width, 16U);
    EXPECT_EQ(params.memcpy2DTaskParams.height, 2U);
    EXPECT_EQ(params.memcpy2DTaskParams.kind, RT_MEMCPY_KIND_DEVICE_TO_DEVICE);
    void* srcs[] = {src_};
    void* dsts[] = {dst_};
    size_t sizes[] = {sizeof(src_)};
    rtMemcpyBatchAttr attrs[1] = {};
    size_t attrsIndexes[] = {0U};
    MemcpyBatchTaskParamsInfo batchParams = {dsts, sizes, srcs, sizes, 1U, attrs, attrsIndexes, 1U};
    memcpyInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH);
    memcpyInfo.batchParams = &batchParams;
    ASSERT_EQ(impl.TaskGetParams(&first_, &params), RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_MEMCPY_BATCH);
    EXPECT_EQ(params.memcpyBatchTaskParams.srcs, srcs);
    EXPECT_EQ(params.memcpyBatchTaskParams.dsts, dsts);
    EXPECT_EQ(params.memcpyBatchTaskParams.destMaxs, sizes);
    EXPECT_EQ(params.memcpyBatchTaskParams.sizes, sizes);
    EXPECT_EQ(params.memcpyBatchTaskParams.numBatches, 1U);
    EXPECT_EQ(params.memcpyBatchTaskParams.attrs, attrs);
    EXPECT_EQ(params.memcpyBatchTaskParams.attrsIndexes, attrsIndexes);
    EXPECT_EQ(params.memcpyBatchTaskParams.numAttrs, 1U);
    EXPECT_EQ(memcpyInfo.memcpyCaptureInfo, nullptr);
    EXPECT_EQ(captureArgs_.firstTask, nullptr);
}

TEST_F(MemcpyCaptureParamsTest, NonAsyncCopiesRejectMemcpyParamsAndKeepOwnSetPath)
{
    const rtAsyncCpyMethod copyMethods[] = {rtAsyncCpyMethod::RT_ASYNC_CPY_2D, rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH};
    ApiImpl impl;
    for (const rtAsyncCpyMethod copyMethod : copyMethods) {
        first_.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(copyMethod);
        const auto originalType =
            (copyMethod == rtAsyncCpyMethod::RT_ASYNC_CPY_2D) ? RT_TASK_MEMCPY_2D : RT_TASK_MEMCPY_BATCH;
        for (const auto paramType : {originalType, RT_TASK_MEMCPY}) {
            captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
            rtTaskParams params = {};
            params.type = paramType;
            EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_INVALID_VALUE);
            EXPECT_EQ(captureModel_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
            ASSERT_NE(first_.updateInfo, nullptr);
            EXPECT_EQ(first_.updateInfo->latestParams.isValid, 0U);
            EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
            EXPECT_TRUE(captureModel_->GetGraphUpdateInfo().updateTask.empty());
            TaskUpdateInfoFree(&first_);
        }
    }
}

TEST_F(MemcpyCaptureParamsTest, RejectsInternalAndSplitHandlesBeforeReadingCache)
{
    ApiImpl impl;
    rtTaskParams params = {};
    params.type = RT_TASK_MEMCPY;
    params.memcpyTaskParams = captureArgs_.originalParams;
    child_.u.memcpyAsyncTaskInfo.isFirstUserTask = false;
    child_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    TaskUpdateInfo cached = {};
    cached.latestParams.isValid = 1U;
    child_.updateInfo = &cached;
    EXPECT_EQ(impl.TaskGetParams(&child_, &params), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.TaskSetParams(&child_, &params, nullptr), RT_ERROR_INVALID_VALUE);
    captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    child_.u.memcpyAsyncTaskInfo.isFirstUserTask = true;
    child_.type = TS_TASK_TYPE_NOTIFY_RECORD;
    child_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    EXPECT_EQ(impl.TaskGetParams(&child_, &params), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.TaskSetParams(&child_, &params, nullptr), RT_ERROR_INVALID_VALUE);
    child_.updateInfo = nullptr;
    captureModel_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    EXPECT_EQ(impl.TaskSetParams(&first_, &params, nullptr), RT_ERROR_INVALID_VALUE);
}

TEST_F(MemcpyCaptureParamsTest, RegisterKeepsThreeFragmentsInCaptureOrder)
{
    captureArgs_.singleMaxSize = 40U;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    child_.u.memcpyAsyncTaskInfo.size = 40U;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    TaskInfo lastFragment = child_;
    lastFragment.id = 3U;
    lastFragment.u.memcpyAsyncTaskInfo.size = 20U;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&lastFragment, &captureArgs_), RT_ERROR_NONE);
    const auto& fragments = first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks;
    ASSERT_EQ(fragments.size(), 3U);
    EXPECT_EQ(fragments[0], &first_);
    EXPECT_EQ(fragments[1], &child_);
    EXPECT_EQ(fragments[2], &lastFragment);
    EXPECT_EQ(child_.taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_INNER));
    EXPECT_EQ(lastFragment.taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_INNER));
    EXPECT_EQ(lastFragment.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
}

TEST_F(MemcpyCaptureParamsTest, NonCapturedMemcpyGetKeepsTheOriginalTaskInfoSemantics)
{
    first_.u.memcpyAsyncTaskInfo.src = src_;
    first_.u.memcpyAsyncTaskInfo.destPtr = dst_;
    first_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
    rtTaskParams params = {};
    params.taskGrp = reinterpret_cast<decltype(params.taskGrp)>(src_);
    params.opInfoPtr = dst_;
    params.opInfoSize = 1U;
    ASSERT_EQ(GetMemcpyTaskParams(&first_, &params), RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_MEMCPY);
    EXPECT_EQ(params.memcpyTaskParams.src, src_);
    EXPECT_EQ(params.memcpyTaskParams.dst, dst_);
    EXPECT_EQ(params.memcpyTaskParams.count, 40U);
    EXPECT_EQ(params.memcpyTaskParams.kind, static_cast<rtMemcpyKind>(RT_MEMCPY_DEVICE_TO_DEVICE));
    EXPECT_EQ(params.taskGrp, nullptr);
    EXPECT_EQ(params.opInfoPtr, nullptr);
    EXPECT_EQ(params.opInfoSize, 0U);
}

TEST_F(MemcpyCaptureParamsTest, NonCaptureDoesNotAllocateMetadata)
{
    EXPECT_EQ(RegisterMemcpyCaptureTask(&first_, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    EXPECT_TRUE(first_.u.memcpyAsyncTaskInfo.isFirstUserTask);
}

TEST_F(MemcpyCaptureParamsTest, UnsplitCallsKeepIndependentCaptureInformation)
{
    captureArgs_.originalParams.count = 40U;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    MemcpyCaptureArgs nextCaptureArgs = {captureArgs_.originalParams, nullptr, captureArgs_.singleMaxSize};
    child_.u.memcpyAsyncTaskInfo.size = 40U;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &nextCaptureArgs), RT_ERROR_NONE);
    EXPECT_EQ(captureArgs_.firstTask, &first_);
    EXPECT_EQ(nextCaptureArgs.firstTask, &child_);
    EXPECT_NE(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo);
    ASSERT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks.size(), 1U);
    ASSERT_EQ(child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks.size(), 1U);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks.front(), &first_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks.front(), &child_);
    EXPECT_EQ(child_.taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_USER));
}

TEST_F(MemcpyCaptureParamsTest, FullCountDoesNotTruncateToFragmentOr32Bits)
{
    const size_t count = static_cast<size_t>((1ULL << 32U) + 100U);
    captureArgs_.originalParams.count = count;
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    rtTaskParams queried = {};
    ApiImpl impl;
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.count, count);
    queried.memcpyTaskParams.count = count - 1U;
    ASSERT_EQ(impl.TaskSetParams(&first_, &queried, nullptr), RT_ERROR_NONE);
    ASSERT_EQ(impl.TaskGetParams(&first_, &queried), RT_ERROR_NONE);
    EXPECT_EQ(queried.memcpyTaskParams.count, count - 1U);
}

TEST_F(MemcpyCaptureParamsTest, UninitReleasesOnlyOwnedCaptureInformation)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    StarsV2MemcpyAsyncTaskUnInit(&first_);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    EXPECT_EQ(child_.stream, stream_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 60U);
    TaskUnInitProc(&first_);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    TaskUnInitProc(&child_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
}

TEST_F(MemcpyCaptureParamsTest, RegistersPersistentTasksAfterTaskInfoCopy)
{
    TaskInfo savedFirst = {};
    TaskInfo savedChild = {};
    savedFirst.stream = stream_;
    savedChild.stream = stream_;
    const ScopeGuard releaseCapture([&savedFirst]() { delete savedFirst.u.memcpyAsyncTaskInfo.memcpyCaptureInfo; });
    SaveTaskInfo(&savedFirst, &first_);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&savedFirst, &captureArgs_), RT_ERROR_NONE);
    EXPECT_EQ(first_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    EXPECT_EQ(captureArgs_.firstTask, &savedFirst);
    SaveTaskInfo(&savedChild, &child_);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&savedChild, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(savedFirst.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks.size(), 2U);
    EXPECT_EQ(savedFirst.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks[0], &savedFirst);
    EXPECT_EQ(savedFirst.u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks[1], &savedChild);
    EXPECT_EQ(savedChild.u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    EXPECT_FALSE(savedChild.u.memcpyAsyncTaskInfo.isFirstUserTask);
    EXPECT_TRUE(child_.u.memcpyAsyncTaskInfo.isFirstUserTask);
}

TEST_F(MemcpyCaptureParamsTest, EnumerationCountsAndReturnsOnlyVisibleTasks)
{
    ASSERT_EQ(RegisterMemcpyCaptureTask(&first_, &captureArgs_), RT_ERROR_NONE);
    ASSERT_EQ(RegisterMemcpyCaptureTask(&child_, &captureArgs_), RT_ERROR_NONE);
    TaskInfo internal = {};
    internal.id = 3U;
    internal.type = TS_TASK_TYPE_NOTIFY_RECORD;
    internal.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    stream_->delayRecycleTaskid_ = {1U, 2U, 3U};
    MOCKER_CPP(&TaskFactory::GetTask)
        .stubs()
        .with(mockcpp::any(), eq(static_cast<uint16_t>(1U)))
        .will(returnValue(&first_));
    MOCKER_CPP(&TaskFactory::GetTask)
        .stubs()
        .with(mockcpp::any(), eq(static_cast<uint16_t>(2U)))
        .will(returnValue(&child_));
    MOCKER_CPP(&TaskFactory::GetTask)
        .stubs()
        .with(mockcpp::any(), eq(static_cast<uint16_t>(3U)))
        .will(returnValue(&internal));
    captureModel_->streams_.push_back(stream_);
    uint32_t count = 0U;
    ASSERT_EQ(stream_->StreamGetTasks(nullptr, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 1U);
    void* tasks[3] = {&child_, &child_, &child_};
    count = 0U;
    EXPECT_EQ(stream_->StreamGetTasks(tasks, &count), RT_ERROR_INSUFFICIENT_INPUT_ARRAY);
    count = 3U;
    ASSERT_EQ(stream_->StreamGetTasks(tasks, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 1U);
    EXPECT_EQ(tasks[0], &first_);
    EXPECT_EQ(tasks[1], nullptr);
    EXPECT_EQ(tasks[2], nullptr);
    count = 0U;
    ASSERT_EQ(captureModel_->ModelGetTasks(nullptr, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 1U);
    count = 0U;
    EXPECT_EQ(captureModel_->ModelGetTasks(tasks, &count), RT_ERROR_INSUFFICIENT_INPUT_ARRAY);
    count = 3U;
    ASSERT_EQ(captureModel_->ModelGetTasks(tasks, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 1U);
    EXPECT_EQ(tasks[0], &first_);
    EXPECT_EQ(tasks[1], nullptr);
    EXPECT_EQ(stream_->delayRecycleTaskid_.size(), 3U);
    first_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    count = 0U;
    EXPECT_EQ(stream_->StreamGetTasks(nullptr, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 0U);
    EXPECT_EQ(captureModel_->ModelGetTasks(nullptr, &count), RT_ERROR_NONE);
    EXPECT_EQ(count, 0U);
}

TEST_F(TaskTestDavid, SaveTaskCommonInfoConsumesTaskTagAndSetsMetadata)
{
    constexpr uint16_t taskId = UINT16_MAX - 5U;
    TaskTagStateGuard guard(stream_, taskId);
    TaskInfo savedTask = {};
    savedTask.id = taskId;

    guard.RuntimeInstance()->SetNpuCollectFlag(true);
    ASSERT_EQ(rtSetTaskTag("save_task_common_info"), RT_ERROR_NONE);
    SaveTaskCommonInfo(&savedTask, stream_, 3U);

    EXPECT_EQ(savedTask.stream, stream_);
    EXPECT_EQ(savedTask.id, taskId);
    EXPECT_EQ(savedTask.sqeNum, 3U);
    EXPECT_EQ(stream_->GetTaskTag(taskId), "save_task_common_info");
    EXPECT_FALSE(ThreadLocalContainer::IsTaskTagValid());
}

TEST_F(TaskTestDavid, TestDavidModelMaintainceTaskInit)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint32_t value = 0U;
    void* addr = &value;
    rtError_t error = DavidModelMaintainceTaskInit(&task, MMT_STREAM_ADD, nullptr, stream_, RT_MODEL_HEAD_STREAM, 0U);
    EXPECT_EQ(task.type, TS_TASK_TYPE_MODEL_MAINTAINCE);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, CaptureModelPreviousExecutionDependency)
{
    Event event;
    CaptureModel captureModel;
    captureModel.context_ = stream_->Context_();
    captureModel.executionOrderEvent_ = &event;

    MOCKER(EvtWait).expects(once()).with(&event, stream_, MAX_UINT32_NUM).will(returnValue(RT_ERROR_INVALID_VALUE));

    captureModel.SetExeStream(nullptr);
    EXPECT_EQ(captureModel.AddPreviousExecutionDependency(stream_), RT_ERROR_NONE);
    captureModel.SetExeStream(stream_);
    EXPECT_EQ(captureModel.AddPreviousExecutionDependency(stream_), RT_ERROR_NONE);

    Stream previousStream(stream_->Device_(), 0U);
    captureModel.SetExeStream(&previousStream);
    EXPECT_EQ(captureModel.AddPreviousExecutionDependency(stream_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureModel.GetExeStream(), &previousStream);

    captureModel.executionOrderEvent_ = nullptr;
    captureModel.SetExeStream(nullptr);
}

TEST_F(TaskTestDavid, CaptureModelExecutionOrderEventUsesDavidCountNotify)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);

    CaptureModel captureModel;
    Model* const model = &captureModel;
    ASSERT_EQ(model->Setup(context), RT_ERROR_NONE);
    Event*& event = captureModel.executionOrderEvent_;
    const DavidEvent* const davidEvent = dynamic_cast<const DavidEvent*>(event);
    ASSERT_NE(davidEvent, nullptr);
    EXPECT_EQ(davidEvent->EventOwner_(), EventOwner::EVENT_INNER);
    EXPECT_TRUE(davidEvent->IsCntNotify());

    TryToFreeEventIdAndDestroyEvent(&event, event->EventId_(), true);
    EXPECT_EQ(event, nullptr);
}

TEST_F(TaskTestDavid, AicAivBiuPerfStreamSupportKeepsBindLimit)
{
    stream_->SetBindFlag(false);
    EXPECT_TRUE(IsAicAivBiuPerfStreamSupported(stream_));

    stream_->SetBindFlag(true);
    EXPECT_FALSE(IsAicAivBiuPerfStreamSupported(stream_));

    stream_->SetBindFlag(false);
}

TEST_F(TaskTestDavid, TestNtyWaitNtyRecord)
{
    rtStream_t stream;
    rtNotify_t notify;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtNotifyCreate(0, &notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(NotifyWaitTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER(NotifyRecordTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    TaskInfo staleTask = {};
    TaskInfo* capturedTask = &staleTask;
    ret = NtyWait(rt_ut::UnwrapOrNull<Notify>(notify), rt_ut::UnwrapOrNull<Stream>(stream), 0U, &capturedTask);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(capturedTask, nullptr);
    ret = NtyRecord(rt_ut::UnwrapOrNull<Notify>(notify), rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    (rt_ut::UnwrapOrNull<Notify>(notify))->isIpcNotify_ = true;
    ret = NtyRecord(rt_ut::UnwrapOrNull<Notify>(notify), rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    ret = rtNotifyDestroy(notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, NtyWaitReturnsOnlyPersistentCapturedTask)
{
    rtNotify_t notify = nullptr;
    ASSERT_EQ(rtNotifyCreate(0, &notify), RT_ERROR_NONE);
    rtModel_t model = nullptr;
    const ScopeGuard cleanup([&]() {
        if (stream_->IsCapturing()) {
            EXPECT_EQ(rtStreamEndCapture(streamHandle_, &model), RT_ERROR_NONE);
        }
        if (model != nullptr) {
            EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
        }
        EXPECT_EQ(rtNotifyDestroy(notify), RT_ERROR_NONE);
    });
    Notify* const notifyObj = rt_ut::UnwrapOrNull<Notify>(notify);
    TaskInfo* task = nullptr;
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    static_cast<RawDevice*>(device_)->InitResourceIdAllocator();
    ASSERT_EQ(rtStreamBeginCapture(streamHandle_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(NtyWait(notifyObj, stream_, 0U, &task), RT_ERROR_NONE);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(task->type, TS_TASK_TYPE_NOTIFY_WAIT);
    EXPECT_EQ(task->u.notifywaitTask.notifyId, notifyObj->GetNotifyId());
    ASSERT_EQ(rtStreamEndCapture(streamHandle_, &model), RT_ERROR_NONE);
    EXPECT_EQ(task->stream->Model_(), rt_ut::UnwrapOrNull<Model>(model));
}

TEST_F(TaskTestDavid, NtyWaitClearsCapturedTaskOutsideCapture)
{
    MOCKER(halSqTaskSend).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    rtNotify_t notify = nullptr;
    ASSERT_EQ(rtNotifyCreate(0, &notify), RT_ERROR_NONE);
    const ScopeGuard cleanup([&]() {
        static_cast<TaskResManageDavid*>(stream_->taskResMang_)->ResetTaskRes();
        EXPECT_EQ(rtNotifyDestroy(notify), RT_ERROR_NONE);
    });
    TaskInfo staleTask = {};
    TaskInfo* task = &staleTask;
    EXPECT_EQ(NtyWait(rt_ut::UnwrapOrNull<Notify>(notify), stream_, 0U, &task), RT_ERROR_NONE);
    EXPECT_EQ(task, nullptr);
}

TEST_F(TaskTestDavid, NtyWaitSubmitFailureReleasesExternalWaitRetainedOwner)
{
    rtNotify_t notify = nullptr;
    ASSERT_EQ(rtNotifyCreate(0, &notify), RT_ERROR_NONE);
    Notify* notifyObj = rt_ut::UnwrapOrNull<Notify>(notify);
    ASSERT_NE(notifyObj, nullptr);
    Event event(stream_->Device_(), RT_EVENT_DEFAULT, nullptr);
    CaptureModel captureModel;
    captureModel.context_ = stream_->Context_();
    captureModel.SetSoftwareSqEnable();
    uint8_t eventStatus = 1U;
    const int32_t eventId = 7;
    ASSERT_EQ(event.TrySwitchToSoftwareMode(), RT_ERROR_NONE);
    event.SetEventAddr(&eventStatus);
    event.SetEventId(eventId);
    event.SetRecord(true);
    event.SetHasReset(false);
    event.EventIdCountAdd(eventId);
    std::vector<EventResource> retainedResources;
    retainedResources.push_back({&event, reinterpret_cast<uint64_t>(&eventStatus), eventId});
    captureModel.curReplayExternalEventsRes_ = &retainedResources;
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    notifyObj->SetEndGraphModel(&captureModel);
    EXPECT_EQ(EndGraphNtyWait(notifyObj, stream_, 0U), RT_ERROR_DRV_ERR);

    EXPECT_TRUE(retainedResources.empty());
    EXPECT_EQ(event.idMap_.find(eventId), event.idMap_.end());
    EXPECT_EQ(rtNotifyDestroy(notify), RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, NtyWaitOwnerAllocationFailureKeepsReplayResources)
{
    rtNotify_t notify = nullptr;
    ASSERT_EQ(rtNotifyCreate(0, &notify), RT_ERROR_NONE);
    Notify* notifyObj = rt_ut::UnwrapOrNull<Notify>(notify);
    ASSERT_NE(notifyObj, nullptr);
    CaptureModel captureModel;
    captureModel.context_ = stream_->Context_();
    captureModel.SetSoftwareSqEnable();
    std::vector<EventResource> retainedResources;
    retainedResources.push_back({nullptr, 0U, INVALID_EVENT_ID});
    captureModel.curReplayExternalEventsRes_ = &retainedResources;
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(static_cast<NothrowNewFunc>(&operator new)).expects(once()).will(invoke(NothrowNewFail));

    notifyObj->SetEndGraphModel(&captureModel);
    EXPECT_EQ(EndGraphNtyWait(notifyObj, stream_, 0U), RT_ERROR_MEMORY_ALLOCATION);

    EXPECT_EQ(retainedResources.size(), 1U);
    EXPECT_EQ(rtNotifyDestroy(notify), RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, AllocTaskAndSendIPCNotify)
{
    rtStream_t stream;
    rtNotify_t notify;
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtNotifyCreate(0, &notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(halSqTaskSend).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    (rt_ut::UnwrapOrNull<Stream>(stream))->SetSqBaseAddr(reinterpret_cast<uint64_t>(sqe));
    (rt_ut::UnwrapOrNull<Notify>(notify))->isIpcNotify_ = true;
    ret = NtyRecord(rt_ut::UnwrapOrNull<Notify>(notify), rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_NE(ret, RT_ERROR_NONE);
    MOCKER(GetIpcSqeWriteAddrForNotifyRecordTask).stubs().will(returnValue(1));
    ret = NtyRecord(rt_ut::UnwrapOrNull<Notify>(notify), rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = rtNotifyDestroy(notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    free(sqe);
}

TEST_F(TaskTestDavid, AllocTaskAndSendNotifyReset)
{
    Context* curCtx = Runtime::Instance()->CurrentContext();
    Stream* defaultStm = curCtx->GetCtrlSQStream();
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    uint64_t oldSqAddr = defaultStm->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    defaultStm->SetSqBaseAddr(newSqAddr);

    rtNotify_t notify;
    rtError_t ret = rtNotifyCreate(0, &notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::StarsWaitForTask).stubs().will(returnValue(RT_ERROR_NONE));

    ret = rtNotifyReset(notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtNotifyDestroy(notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    defaultStm->SetSqBaseAddr(oldSqAddr);
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(static_cast<Stream*>(defaultStm)->taskResMang_));
    taskResMang->ResetTaskRes();
    free(sqe);
    sqe = nullptr;
}

TEST_F(TaskTestDavid, AllocTaskAndSendNotifyResetAbnormal)
{
    Context* curCtx = Runtime::Instance()->CurrentContext();
    Stream* defaultStm = curCtx->GetCtrlSQStream();
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    uint64_t oldSqAddr = defaultStm->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    defaultStm->SetSqBaseAddr(newSqAddr);

    rtNotify_t notify;
    rtError_t ret = rtNotifyCreate(0, &notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(halSqTaskSend).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    ret = rtNotifyReset(notify);
    EXPECT_EQ(ret, ACL_ERROR_RT_DRV_INTERNAL_ERROR);

    ret = rtNotifyDestroy(notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    defaultStm->SetSqBaseAddr(oldSqAddr);
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(static_cast<Stream*>(defaultStm)->taskResMang_));
    taskResMang->ResetTaskRes();
    free(sqe);
    sqe = nullptr;
}

TEST_F(TaskTestDavid, AllocTaskAndSendIpcNotifyReset)
{
    Context* curCtx = Runtime::Instance()->CurrentContext();
    Stream* defaultStm = curCtx->GetCtrlSQStream();
    rtDavidSqe_t* sqe = (rtDavidSqe_t*)malloc(sizeof(rtDavidSqe_t));
    uint64_t oldSqAddr = defaultStm->GetSqBaseAddr();
    uint64_t newSqAddr = reinterpret_cast<uint64_t>(sqe);
    defaultStm->SetSqBaseAddr(newSqAddr);

    rtNotify_t notify;
    rtError_t ret = rtNotifyCreate(0, &notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::StarsWaitForTask).stubs().will(returnValue(RT_ERROR_NONE));
    (rt_ut::UnwrapOrNull<Notify>(notify))->isIpcNotify_ = true;

    ret = rtNotifyReset(notify);
    EXPECT_EQ(ret, ACL_ERROR_RT_TASK_TYPE_NOT_SUPPORT);

    ret = rtNotifyDestroy(notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    defaultStm->SetSqBaseAddr(oldSqAddr);
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(static_cast<Stream*>(defaultStm)->taskResMang_));
    taskResMang->ResetTaskRes();
    free(sqe);
    sqe = nullptr;
}

TEST_F(TaskTestDavid, TestCondStreamActive)
{
    rtStream_t stream1;
    rtStream_t stream2;
    rtError_t ret = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Stream* stm1 = rt_ut::UnwrapOrNull<Stream>(stream1);
    stm1->flags_ = RT_STREAM_DEFAULT;
    Stream* stm2 = rt_ut::UnwrapOrNull<Stream>(stream2);
    stm2->flags_ = RT_STREAM_AICPU;
    ret = CondStreamActive(stm2, stm1);
    EXPECT_EQ(ret, RT_ERROR_MODEL_NULL);
    stm2->flags_ = RT_STREAM_DEFAULT;
    ret = rtStreamDestroy(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}
// rtError_t Memcpy2DAsync(nullptr, 0ULL, nullptr, 0ULL, 0ULL, 0ULL, RT_MEMCPY_HOST_TO_DEVICE, &size, stm, 0U)

TEST_F(TaskTestDavid, TestMemcpy2DAsync)
{
    rtStream_t stream;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Device* dev = stm->Device_();
    uint64_t size = 0ULL;
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskInitV2).stubs().will(returnValue(RT_ERROR_NONE));
    ret = Memcpy2DAsync(nullptr, 0ULL, nullptr, 0ULL, 0ULL, 0ULL, RT_MEMCPY_HOST_TO_DEVICE, &size, stm, 0U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stm->taskResMang_));
    taskResMang->ResetTaskRes();
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestMemcpy2DAsyncFail)
{
    rtStream_t stream;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Device* dev = stm->Device_();
    uint64_t size = 0ULL;
    MOCKER(MemcpyAsyncTaskInitV2).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ret = Memcpy2DAsync(nullptr, 0ULL, nullptr, 0ULL, 0ULL, 0ULL, RT_MEMCPY_HOST_TO_DEVICE, &size, stm, 0U);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestMemcopyBatchAsync)
{
    rtStream_t stream;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    uint64_t realSize = 0ULL;
    uint64_t realCnt = 0ULL;
    uint64_t count = 1ULL;
    uint64_t fixedSize = 0ULL;
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncBatchTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    AsyncDmaBatchInfo batchInfo = {nullptr, nullptr, nullptr, count, 0U, fixedSize};
    ret = MemcopyBatchAsync(batchInfo, &realCnt, &realSize, stm);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stm->taskResMang_));
    taskResMang->ResetTaskRes();
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestMemcopyBatchAsyncFail)
{
    rtStream_t stream;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    uint64_t realSize = 0ULL;
    uint64_t realCnt = 0ULL;
    uint64_t count = 1ULL;
    uint64_t fixedSize = 0ULL;
    MOCKER(MemcpyAsyncBatchTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    AsyncDmaBatchInfo batchInfo = {nullptr, nullptr, nullptr, count, 0U, fixedSize};
    ret = MemcopyBatchAsync(batchInfo, &realCnt, &realSize, stm);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestMemcopyAsyncFail)
{
    rtStream_t stream;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Device* dev = stm->Device_();
    uint64_t size = 0ULL;
    rtTaskCfgInfo_t cfgInfo = {};
    std::shared_ptr<void> hostPtrGuard;
    MOCKER(MemcpyAsyncTaskInitV3).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ret = MemcopyAsync(nullptr, 0ULL, nullptr, 0ULL, RT_MEMCPY_HOST_TO_DEVICE, stm, &size, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, MemcopyAsyncForUBDmaUsesDriverSegmentSizesForH2D)
{
    uint8_t hostBuffer[10] = {};
    uint8_t deviceBuffer[10] = {};
    Model model;
    model.SetUseDwqe(true);
    Model* const originalModel = stream_->Model_();
    stream_->SetModel(&model);
    const ScopeGuard restoreModel([this, originalModel]() { stream_->SetModel(originalModel); });
    ResetUbMemcpyStubState();
    g_addrRanges = {{0x1000U, 4U}, {0x2000U, 6U}};
    MOCKER(NpuDriver::MemGetAddrSegOfUB).expects(once()).will(invoke(GetAddrRangesStub));
    MOCKER(MemcopyAsync).expects(exactly(2)).will(invoke(RecordUbMemcpyAsyncStub));

    const rtError_t error = MemcopyAsyncForUBDma(
        deviceBuffer, sizeof(deviceBuffer), hostBuffer, sizeof(deviceBuffer), RT_MEMCPY_HOST_TO_DEVICE, stream_);

    ASSERT_EQ(error, RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());
    EXPECT_EQ(g_queriedHostAddr, RtPtrToValue(hostBuffer));
    EXPECT_EQ(g_queriedCopySize, sizeof(deviceBuffer));
    ASSERT_EQ(g_ubMemcpyCalls.size(), 2U);
    EXPECT_EQ(g_ubMemcpyCalls[0].dst, static_cast<void*>(deviceBuffer));
    EXPECT_EQ(g_ubMemcpyCalls[0].destMax, sizeof(deviceBuffer));
    EXPECT_EQ(g_ubMemcpyCalls[0].src, static_cast<const void*>(hostBuffer));
    EXPECT_EQ(g_ubMemcpyCalls[0].size, 4U);
    EXPECT_EQ(g_ubMemcpyCalls[0].kind, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(g_ubMemcpyCalls[1].dst, static_cast<void*>(deviceBuffer + 4U));
    EXPECT_EQ(g_ubMemcpyCalls[1].destMax, sizeof(deviceBuffer) - 4U);
    EXPECT_EQ(g_ubMemcpyCalls[1].src, static_cast<const void*>(hostBuffer + 4U));
    EXPECT_EQ(g_ubMemcpyCalls[1].size, 6U);
    EXPECT_EQ(g_ubMemcpyCalls[1].kind, RT_MEMCPY_HOST_TO_DEVICE);
}

TEST_F(TaskTestDavid, MemcopyAsyncForUBDmaUsesDriverSegmentSizesForD2H)
{
    uint8_t hostBuffer[10] = {};
    uint8_t deviceBuffer[10] = {};
    ResetUbMemcpyStubState();
    g_addrRanges = {{0x1000U, 4U}, {0x2000U, 6U}};
    MOCKER(NpuDriver::MemGetAddrSegOfUB).expects(once()).will(invoke(GetAddrRangesStub));
    MOCKER(MemcopyAsync).expects(exactly(2)).will(invoke(RecordUbMemcpyAsyncStub));

    const rtError_t error = MemcopyAsyncForUBDma(
        hostBuffer, sizeof(hostBuffer), deviceBuffer, sizeof(deviceBuffer), RT_MEMCPY_DEVICE_TO_HOST, stream_);

    ASSERT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_queriedHostAddr, RtPtrToValue(hostBuffer));
    ASSERT_EQ(g_ubMemcpyCalls.size(), 2U);
    EXPECT_EQ(g_ubMemcpyCalls[0].dst, static_cast<void*>(hostBuffer));
    EXPECT_EQ(g_ubMemcpyCalls[0].destMax, sizeof(deviceBuffer));
    EXPECT_EQ(g_ubMemcpyCalls[0].src, static_cast<const void*>(deviceBuffer));
    EXPECT_EQ(g_ubMemcpyCalls[0].size, 4U);
    EXPECT_EQ(g_ubMemcpyCalls[0].kind, RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(g_ubMemcpyCalls[1].dst, static_cast<void*>(hostBuffer + 4U));
    EXPECT_EQ(g_ubMemcpyCalls[1].destMax, sizeof(deviceBuffer) - 4U);
    EXPECT_EQ(g_ubMemcpyCalls[1].src, static_cast<const void*>(deviceBuffer + 4U));
    EXPECT_EQ(g_ubMemcpyCalls[1].size, 6U);
    EXPECT_EQ(g_ubMemcpyCalls[1].kind, RT_MEMCPY_DEVICE_TO_HOST);
}

TEST_F(TaskTestDavid, MemcopyAsyncForUBDmaRejectsInvalidDriverSegments)
{
    uint8_t hostBuffer[10] = {};
    uint8_t deviceBuffer[10] = {};
    ResetUbMemcpyStubState();
    g_addrRanges = {{RtPtrToValue(hostBuffer), 4U}, {RtPtrToValue(hostBuffer + 4U), 5U}};
    MOCKER(NpuDriver::MemGetAddrSegOfUB).expects(once()).will(invoke(GetAddrRangesStub));
    MOCKER(MemcopyAsync).expects(never());

    const rtError_t error = MemcopyAsyncForUBDma(
        deviceBuffer, sizeof(deviceBuffer), hostBuffer, sizeof(deviceBuffer), RT_MEMCPY_HOST_TO_DEVICE, stream_);

    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    EXPECT_TRUE(g_ubMemcpyCalls.empty());
}

TEST_F(TaskTestDavid, MemcopyAsyncForUBDmaRejectsPartialSegmentCopy)
{
    uint8_t hostBuffer[10] = {};
    uint8_t deviceBuffer[10] = {};
    ResetUbMemcpyStubState();
    g_addrRanges = {{0x1000U, sizeof(hostBuffer)}};
    g_ubMemcpyMaxRealSize = 4U;
    MOCKER(NpuDriver::MemGetAddrSegOfUB).expects(once()).will(invoke(GetAddrRangesStub));
    MOCKER(MemcopyAsync).expects(once()).will(invoke(RecordUbMemcpyAsyncStub));

    const rtError_t error = MemcopyAsyncForUBDma(
        deviceBuffer, sizeof(deviceBuffer), hostBuffer, sizeof(hostBuffer), RT_MEMCPY_HOST_TO_DEVICE, stream_);

    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    ASSERT_EQ(g_ubMemcpyCalls.size(), 1U);
    EXPECT_EQ(g_ubMemcpyCalls[0].size, sizeof(hostBuffer));
}

TEST_F(TaskTestDavid, MemcopyAsyncForUBDmaRejectsSegmentCountOverflow)
{
    uint8_t hostBuffer = 0U;
    uint8_t deviceBuffer = 0U;
    ResetUbMemcpyStubState();
    MOCKER(NpuDriver::MemGetAddrSegOfUB).expects(never());
    MOCKER(MemcopyAsync).expects(never());

    const rtError_t error =
        MemcopyAsyncForUBDma(&deviceBuffer, UINT64_MAX, &hostBuffer, UINT64_MAX, RT_MEMCPY_HOST_TO_DEVICE, stream_);

    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(TaskTestDavid, DwqeReservationChecksGraphCopyCountAndKind)
{
    auto* const runtime = Runtime::Instance();
    const bool oldUb = runtime->GetConnectUbFlag();
    runtime->SetConnectUbFlag(true);
    JettyManager manager(device_->Id_());
    Model model;
    model.SetAutoSplitSq(true);
    model.SetUseDwqe(true);
    model.ModelPushFrontStream(stream_);
    stream_->SetModel(&model);
    stream_->SetBindFlag(true);
    stream_->SetAutoSplitSq(true);
    const ScopeGuard restore([&]() {
        GlobalMockObject::reset();
        model.ModelRemoveStream(stream_);
        stream_->SetModel(nullptr);
        stream_->SetBindFlag(false);
        stream_->SetAutoSplitSq(false);
        runtime->SetConnectUbFlag(oldUb);
    });

    MOCKER_CPP_VIRTUAL(device_, &Device::GetJettyManager).stubs().will(returnValue(&manager));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    TaskInfo task = {};
    task.stream = stream_;
    task.u.memcpyAsyncTaskInfo.size = 8U;
    std::vector<uint32_t> reservedSqes;
    auto recordSqeNum = [&](uint32_t sqeNum) mutable {
        reservedSqes.push_back(sqeNum);
        return true;
    };
    MOCKER_CPP(&Stream::AllocTask)
        .stubs()
        .with(mockcpp::any(), eq(TS_TASK_TYPE_MEMCPY), mockcpp::any(), checkWith(recordSqeNum))
        .will(returnValue(&task));
    MOCKER(MemcpyAsyncTaskInitV3).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));

    uint64_t size = 8U;
    uint64_t src = 0U;
    uint64_t dst = 0U;
    ASSERT_EQ(MemcopyAsync(&dst, size, &src, size, RT_MEMCPY_HOST_TO_DEVICE, stream_, &size), RT_ERROR_NONE);

    auto* const ctx = manager.GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ctx->taskWqeRecords.resize(MAX_DWQE_MEMCPY_TASK_NUM - 1U, std::make_pair(&task, TaskWqeRecord{1U}));
    ASSERT_EQ(MemcopyAsync(&dst, 8U, &src, 8U, RT_MEMCPY_DEVICE_TO_HOST, stream_, &size), RT_ERROR_NONE);
    EXPECT_TRUE(model.IsUseDwqe());

    ctx->taskWqeRecords.emplace_back(&task, TaskWqeRecord{1U});
    ASSERT_EQ(MemcopyAsync(&dst, 8U, &src, 8U, RT_MEMCPY_HOST_TO_DEVICE, stream_, &size), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());

    model.SetUseDwqe(true);
    ASSERT_EQ(MemcopyAsync(&dst, 8U, &src, 8U, RT_MEMCPY_HOST_TO_DEVICE_EX, stream_, &size), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());

    model.SetUseDwqe(true);
    runtime->SetConnectUbFlag(false);
    ASSERT_EQ(MemcopyAsync(&dst, 8U, &src, 8U, RT_MEMCPY_HOST_TO_DEVICE, stream_, &size), RT_ERROR_NONE);
    EXPECT_TRUE(model.IsUseDwqe());
    const std::vector<uint32_t> expectedSqes{2U, 2U, 1U, 1U, 1U};
    EXPECT_EQ(reservedSqes, expectedSqes);
}

TEST_F(TaskTestDavid, DwqeUnsupportedCopyMethodsDisableOptimization)
{
    auto* const runtime = Runtime::Instance();
    const bool oldUb = runtime->GetConnectUbFlag();
    runtime->SetConnectUbFlag(true);
    Model model;
    model.SetAutoSplitSq(true);
    stream_->SetModel(&model);
    stream_->SetBindFlag(true);
    stream_->SetAutoSplitSq(true);
    const ScopeGuard restore([&]() {
        GlobalMockObject::reset();
        stream_->SetModel(nullptr);
        stream_->SetBindFlag(false);
        stream_->SetAutoSplitSq(false);
        runtime->SetConnectUbFlag(oldUb);
    });
    TaskInfo task = {};
    task.stream = stream_;
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskInitV1).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskInitV2).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncBatchTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));

    rtDavidMemcpyAddrInfo desc = {};
    model.SetUseDwqe(true);
    EXPECT_EQ(MemcopyAsyncPtr(&desc, sizeof(desc), 8U, stream_, nullptr, nullptr, true), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());

    uint64_t size = 0U;
    model.SetUseDwqe(true);
    EXPECT_EQ(
        Memcpy2DAsync(nullptr, 0U, nullptr, 0U, 0U, 0U, RT_MEMCPY_HOST_TO_DEVICE, &size, stream_, 0U), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());

    uint64_t count = 0U;
    AsyncDmaBatchInfo batchInfo = {nullptr, nullptr, nullptr, 1U, 0U, 0U};
    model.SetUseDwqe(true);
    EXPECT_EQ(MemcopyBatchAsync(batchInfo, &count, &size, stream_), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, DwqeMemsetMemcpyFallbackDisablesOptimization)
{
    auto* const runtime = Runtime::Instance();
    const bool oldUb = runtime->GetConnectUbFlag();
    runtime->SetConnectUbFlag(true);
    Model model;
    model.SetUseDwqe(true);
    model.SetAutoSplitSq(true);
    stream_->SetModel(&model);
    stream_->SetBindFlag(true);
    stream_->SetAutoSplitSq(true);
    const ScopeGuard restore([&]() {
        GlobalMockObject::reset();
        stream_->SetModel(nullptr);
        stream_->SetBindFlag(false);
        stream_->SetAutoSplitSq(false);
        runtime->SetConnectUbFlag(oldUb);
    });
    ResetUbMemcpyStubState();
    MOCKER(MemcopyAsync).expects(once()).will(invoke(RecordUbMemcpyAsyncStub));
    uint8_t dst[16] = {};
    uint8_t hostBuffer[sizeof(dst)] = {};
    void* hostAddr = hostBuffer;
    Driver* const driver = device_->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc)
        .stubs()
        .with(outBoundP(&hostAddr, sizeof(hostAddr)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(DevMemSetAsyncByMemcpy(stream_, dst, sizeof(dst), 0x5AU, sizeof(dst)), RT_ERROR_NONE);
    EXPECT_FALSE(model.IsUseDwqe());
    ASSERT_EQ(g_ubMemcpyCalls.size(), 1U);
    EXPECT_EQ(g_ubMemcpyCalls.front().size, sizeof(dst));
    EXPECT_EQ(g_ubMemcpyCalls.front().kind, RT_MEMCPY_HOST_TO_DEVICE);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, DwqeMemcpyRecordPreservesBothSqes)
{
    auto* const runtime = Runtime::Instance();
    const bool oldUb = runtime->GetConnectUbFlag();
    runtime->SetConnectUbFlag(true);
    stream_->SetAutoSplitSq(true);
    stream_->SetBindFlag(true);
    const ScopeGuard restore([&]() {
        GlobalMockObject::reset();
        stream_->SetAutoSplitSq(false);
        stream_->SetBindFlag(false);
        runtime->SetConnectUbFlag(oldUb);
    });
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_MEMCPY;
    task.sqeNum = 2U;
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    rtDavidSqe_t sqes[2] = {};
    ConstructDavidSqeForMemcpyAsyncTask(&task, sqes, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqes[1].commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(GetSendSqeNumForAsyncDmaTask(&task), 2U);
    task.sqeNum = 3U;
    EXPECT_EQ(GetSendSqeNumForAsyncDmaTask(&task), 3U);
}

TEST_F(TaskTestDavid, DwqeControlTaskPreservesModeOnAutoSplitStream)
{
    auto* const runtime = Runtime::Instance();
    const bool oldUb = runtime->GetConnectUbFlag();
    runtime->SetConnectUbFlag(true);
    Model model;
    model.SetAutoSplitSq(true);
    AutoSplitSqContext split = {};
    split.curStreamSqeCount = 1U;
    rtDavidSqe_t hostSqe = {};
    uint8_t* const oldSqe = stream_->GetSqeBuffer();
    const uint32_t oldSize = stream_->GetSqeBufferSize();
    stream_->SetModel(&model);
    stream_->SetAutoSplitSq(true);
    stream_->SetAutoSplitCtx(&split);
    stream_->SetSqeBuffer(RtPtrToPtr<uint8_t*>(&hostSqe));
    stream_->SetSqeBufferSize(sizeof(hostSqe));
    const ScopeGuard restore([this, runtime, oldUb, oldSqe, oldSize]() {
        GlobalMockObject::reset();
        stream_->SetModel(nullptr);
        stream_->SetAutoSplitSq(false);
        stream_->SetAutoSplitCtx(nullptr);
        stream_->SetSqeBuffer(oldSqe);
        stream_->SetSqeBufferSize(oldSize);
        runtime->SetConnectUbFlag(oldUb);
    });
    MOCKER_CPP_VIRTUAL(stream_, &Stream::StarsAddTaskToStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&TaskFactory::SetSerialId).stubs().will(ignoreReturnValue());
    MOCKER(ToConstructSqe).stubs().will(ignoreReturnValue());
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.sqeNum = 1U;
    for (const tsTaskType_t type : {TS_TASK_TYPE_STREAM_SWITCH, TS_TASK_TYPE_STREAM_LABEL_SWITCH_BY_INDEX}) {
        SCOPED_TRACE(type);
        task.type = type;
        for (const bool enabled : {false, true}) {
            model.SetUseDwqe(enabled);
            EXPECT_EQ(DavidSendTask(&task, stream_), RT_ERROR_NONE);
            EXPECT_EQ(model.IsUseDwqe(), enabled);
        }
    }
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, TestMdlEndGraphForAicpuStream)
{
    rtStream_t stream;
    rtModel_t model;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    mdl->executorFlag_ = EXECUTOR_AICPU;
    stm->flags_ = RT_STREAM_AICPU;
    MOCKER(ProcAicpuTask).stubs().will(returnValue(RT_ERROR_NONE));
    ret = ModelAddEndGraph(mdl, stm, 0U);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stm->flags_ = RT_STREAM_DEFAULT;
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestModelSubmitExecuteTask)
{
    rtStream_t stream;
    rtModel_t model;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    mdl->executorFlag_ = EXECUTOR_AICPU;

    MOCKER(ModelToAicpuTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    RtIniAttributes iniAttrs = {};
    iniAttrs.ioDieNum = 2U;
    ((Runtime*)Runtime::Instance())->UpdateDevPropertiesFromIniAttrs(CHIP_DAVID, iniAttrs);
    ret = ModelSubmitExecuteTask(mdl, nullptr, stm);
    EXPECT_EQ(ret, RT_ERROR_MODEL_EXECUTOR);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestModelUbSubmitExecuteTask)
{
    rtStream_t stream;
    rtModel_t model;
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* mdl = rt_ut::UnwrapOrNull<Model>(model);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    mdl->executorFlag_ = EXECUTOR_AICPU;
    mdl->SetFirstExecute(false);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(ModelToAicpuTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ret = ModelSubmitExecuteTask(mdl, nullptr, stm);
    EXPECT_EQ(ret, RT_ERROR_MODEL_EXECUTOR);
    UbAsyncJettyInfo info = {};
    info.jettyId = 1;
    info.dieId = 1;
    info.functionId = 1;
    info.piValue = 1;
    info.sqId = 1;
    mdl->SetJettyInfo(info);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(ModelToAicpuTaskInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ret = ModelSubmitExecuteTask(mdl, nullptr, stm);
    EXPECT_EQ(ret, RT_ERROR_MODEL_EXECUTOR);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, DebugReadAICore_register_direct_uses_va_and_releases_memory)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* const device = ctx->Device_();
    Driver* const driver = device->Driver_();
    device->SetCoredumpEnable();
    uint8_t buffer[4096U] = {};
    uint8_t output[4113U] = {};
    void* deviceMemory = buffer;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&deviceMemory, sizeof(deviceMemory)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemAddressTranslate).expects(never());
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree)
        .expects(once())
        .with(eq(deviceMemory), eq(device->Id_()))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemSetSync).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugSqTaskSend).expects(exactly(3)).will(invoke(RecordDavidDebugRequest));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugCqReport).expects(exactly(3)).will(returnValue(RT_ERROR_NONE));

    rtDebugMemoryParam_t param = {};
    param.debugMemType = RT_MEM_TYPE_REGISTER_DIRECT;
    param.dstAddr = PtrToValue(output);
    param.memLen = sizeof(output);
    g_davidDebugRequests.clear();
    ApiImplDavid api;
    EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_NONE);
    ASSERT_EQ(g_davidDebugRequests.size(), 3U);
    for (size_t index = 0U; index < 2U; ++index) {
        const auto& request = g_davidDebugRequests[index];
        const auto* memoryParam = RtPtrToPtr<const rtStarsLocalMemoryParam_t*>(request.params);
        EXPECT_EQ(request.reqId, READ_REGISTER_DIRECT_BY_CURPROCESS);
        EXPECT_EQ(memoryParam->dstAddr, PtrToValue(buffer));
        EXPECT_EQ(memoryParam->srcAddr, index * 4096U);
        EXPECT_EQ(memoryParam->memLen, (index == 0U) ? 4096U : 17U);
    }
    EXPECT_EQ(g_davidDebugRequests.back().reqId, RELEASE_COREDUMP_MEMORY);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, DebugReadAICore_release_report_failure_frees_memory)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* const device = ctx->Device_();
    Driver* const driver = device->Driver_();
    device->SetCoredumpEnable();
    uint8_t buffer[4096U] = {};
    void* deviceMemory = buffer;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&deviceMemory, sizeof(deviceMemory)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree)
        .expects(once())
        .with(eq(deviceMemory), eq(device->Id_()))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugSqTaskSend).expects(exactly(2)).will(invoke(RecordDavidDebugRequest));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugCqReport)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_NONE))
        .then(invoke(SetInvalidDavidDebugReport));

    rtDebugMemoryParam_t param = {};
    param.debugMemType = RT_MEM_TYPE_L0A;
    param.memLen = 8U;
    g_davidDebugRequests.clear();
    ApiImplDavid api;
    EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(g_davidDebugRequests.size(), 2U);
    EXPECT_EQ(g_davidDebugRequests.back().reqId, RELEASE_COREDUMP_MEMORY);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, DebugReadAICore_l1_boundary)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* const device = ctx->Device_();
    device->SetCoredumpEnable();
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::DevMemAllocWithBackupFlag).expects(never());

    rtDebugMemoryParam_t param = {};
    param.debugMemType = RT_MEM_TYPE_L1;
    param.srcAddr = 524288U;
    param.memLen = 1U;
    ApiImplDavid api;
    EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, DebugReadAICore_uses_independent_ini_memory_boundaries)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* const device = ctx->Device_();
    ASSERT_NE(device, nullptr);
    ASSERT_EQ(device->GetChipType(), CHIP_DAVID);
    Driver* const driver = device->Driver_();
    const DevProperties originalDeviceProps = device->GetDevProperties();
    DevProperties originalProps;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, originalProps), RT_ERROR_NONE);
    ScopeGuard restoreProperties([&]() {
        SET_DEV_PROPERTIES(CHIP_DAVID, originalProps);
        device->RefreshDevProperties(originalDeviceProps);
    });

    MOCKER(stubPlatformManagerV2GetSocSpec).stubs().will(invoke(GetDebugMemorySocSpec));
    RtIniAttributes iniAttrs = {};
    ParseIniFile("valid", iniAttrs);
    ((Runtime*)Runtime::Instance())->UpdateDevPropertiesFromIniAttrs(CHIP_DAVID, iniAttrs);
    DevProperties props;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, props), RT_ERROR_NONE);
    device->RefreshDevProperties(props);
    device->SetCoredumpEnable();

    uint8_t buffer[4096U] = {};
    uint8_t output = 0U;
    void* deviceMemory = buffer;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithBackupFlag)
        .expects(exactly(5))
        .with(outBoundP(&deviceMemory, sizeof(deviceMemory)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree).expects(exactly(5)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemSetSync).expects(exactly(5)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).expects(exactly(5)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugSqTaskSend).expects(exactly(10)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugCqReport).expects(exactly(10)).will(returnValue(RT_ERROR_NONE));

    const std::pair<rtDebugMemoryType_t, uint64_t> boundaries[] = {
        {RT_MEM_TYPE_L0A, 32768U},
        {RT_MEM_TYPE_L0B, 131072U},
        {RT_MEM_TYPE_L0C, 524288U},
        {RT_MEM_TYPE_L1, 1048576U},
        {RT_MEM_TYPE_UB, 253952U}};
    ApiImplDavid api;
    for (const auto& boundary : boundaries) {
        SCOPED_TRACE(boundary.first);
        rtDebugMemoryParam_t param = {};
        param.debugMemType = boundary.first;
        param.dstAddr = PtrToValue(&output);
        param.srcAddr = boundary.second - 1U;
        param.memLen = 1U;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_NONE);
        param.memLen = 2U;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
        param.srcAddr = boundary.second;
        param.memLen = 1U;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
        param.srcAddr = UINT64_MAX;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
        param.srcAddr = 1U;
        param.memLen = UINT64_MAX;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
    }
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, LocalMemoryIni_invalid_or_missing_values_keep_properties)
{
    DevProperties originalProps;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, originalProps), RT_ERROR_NONE);
    ScopeGuard restoreProperties([&]() { SET_DEV_PROPERTIES(CHIP_DAVID, originalProps); });
    MOCKER(stubPlatformManagerV2GetSocSpec).stubs().will(invoke(GetDebugMemorySocSpec));

    for (const std::string& value : {"missing", "query_error", "invalid", "0", "-1", "4294967296"}) {
        SCOPED_TRACE(value);
        RtIniAttributes iniAttrs = {};
        ParseIniFile(value, iniAttrs);
        ((Runtime*)Runtime::Instance())->UpdateDevPropertiesFromIniAttrs(CHIP_DAVID, iniAttrs);
        DevProperties props;
        ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, props), RT_ERROR_NONE);
        EXPECT_EQ(props.l0ASize, originalProps.l0ASize);
        EXPECT_EQ(props.l0BSize, originalProps.l0BSize);
        EXPECT_EQ(props.l0CSize, originalProps.l0CSize);
        EXPECT_EQ(props.l1Size, originalProps.l1Size);
        EXPECT_EQ(props.ubSize, originalProps.ubSize);
    }
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, LocalMemoryIni_partial_config_only_updates_ub)
{
    DevProperties originalProps;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, originalProps), RT_ERROR_NONE);
    ScopeGuard restoreProperties([&]() { SET_DEV_PROPERTIES(CHIP_DAVID, originalProps); });
    MOCKER(stubPlatformManagerV2GetSocSpec).stubs().will(invoke(GetDebugMemorySocSpec));

    RtIniAttributes iniAttrs = {};
    ParseIniFile("partial", iniAttrs);
    ((Runtime*)Runtime::Instance())->UpdateDevPropertiesFromIniAttrs(CHIP_DAVID, iniAttrs);
    DevProperties props;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, props), RT_ERROR_NONE);
    EXPECT_EQ(props.l0ASize, originalProps.l0ASize);
    EXPECT_EQ(props.l0BSize, originalProps.l0BSize);
    EXPECT_EQ(props.l0CSize, originalProps.l0CSize);
    EXPECT_EQ(props.l1Size, originalProps.l1Size);
    EXPECT_EQ(props.ubSize, 253952U);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, DavidAndArch920xShareRegistryContractWithSpecializedLeaves)
{
    const TaskFuncArrays& arch9201Funcs = g_taskFuncArrays[CHIP_CLOUD_V5];
    const TaskFuncArrays& arch9202Funcs = g_taskFuncArrays[CHIP_CLOUD_V6];
    for (const tsTaskType_t taskType :
         {TS_TASK_TYPE_KERNEL_AICPU, TS_TASK_TYPE_KERNEL_AICORE, TS_TASK_TYPE_KERNEL_AIVEC, TS_TASK_TYPE_CMO,
          TS_TASK_TYPE_FUSION_KERNEL}) {
        ASSERT_NE(arch9201Funcs.toSqeFunc[taskType], nullptr);
        EXPECT_EQ(arch9202Funcs.toSqeFunc[taskType], arch9201Funcs.toSqeFunc[taskType]);
    }
    ASSERT_NE(arch9201Funcs.sqeHeaderPostProcFunc, nullptr);
    EXPECT_EQ(arch9202Funcs.sqeHeaderPostProcFunc, arch9201Funcs.sqeHeaderPostProcFunc);

    EXPECT_EQ(
        g_taskFuncArrays[CHIP_CLOUD_V5].toSqeFunc[TS_TASK_TYPE_KERNEL_AICPU],
        g_taskFuncArrays[CHIP_DAVID].toSqeFunc[TS_TASK_TYPE_KERNEL_AICPU]);
    EXPECT_NE(
        g_taskFuncArrays[CHIP_CLOUD_V5].toSqeFunc[TS_TASK_TYPE_KERNEL_AICORE],
        g_taskFuncArrays[CHIP_DAVID].toSqeFunc[TS_TASK_TYPE_KERNEL_AICORE]);
    EXPECT_NE(
        g_taskFuncArrays[CHIP_CLOUD_V5].toSqeFunc[TS_TASK_TYPE_KERNEL_AIVEC],
        g_taskFuncArrays[CHIP_DAVID].toSqeFunc[TS_TASK_TYPE_KERNEL_AIVEC]);
    EXPECT_NE(
        g_taskFuncArrays[CHIP_CLOUD_V5].toSqeFunc[TS_TASK_TYPE_CMO],
        g_taskFuncArrays[CHIP_DAVID].toSqeFunc[TS_TASK_TYPE_CMO]);
    EXPECT_NE(
        g_taskFuncArrays[CHIP_CLOUD_V5].toSqeFunc[TS_TASK_TYPE_FUSION_KERNEL],
        g_taskFuncArrays[CHIP_DAVID].toSqeFunc[TS_TASK_TYPE_FUSION_KERNEL]);
    EXPECT_EQ(
        g_taskFuncArrays[CHIP_CLOUD_V5].toSqeFunc[TS_TASK_TYPE_KERNEL_AICORE],
        g_taskFuncArrays[CHIP_CLOUD_V5].toSqeFunc[TS_TASK_TYPE_KERNEL_AIVEC]);

    const PfnTaskToSqe davidConstruct = g_taskFuncArrays[CHIP_DAVID].toSqeFunc[TS_TASK_TYPE_PROFILING_ENABLE];
    const PfnTaskToSqe arch920xConstruct = g_taskFuncArrays[CHIP_CLOUD_V6].toSqeFunc[TS_TASK_TYPE_PROFILING_ENABLE];
    ASSERT_NE(davidConstruct, nullptr);
    ASSERT_NE(arch920xConstruct, nullptr);
    EXPECT_EQ(arch920xConstruct, davidConstruct);

    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_PROFILING_ENABLE;
    task.sqeNum = 1U;
    task.u.profilingEnableTaskInfo.pid = 0x1234U;
    task.u.profilingEnableTaskInfo.isTaskBasedProfEn = 1U;
    task.u.profilingEnableTaskInfo.isHwtsLogEn = 1U;
    TaskSqeBuffer sqeBuffer = {};
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};

    arch920xConstruct(&task, sqeBuffer.data, sqeInfo);

    const rtDavidSqe_t* const sqe = reinterpret_cast<const rtDavidSqe_t*>(sqeBuffer.data);
    EXPECT_EQ(sqe->phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe->phSqe.taskType, TS_TASK_TYPE_PROFILER_DYNAMIC_ENABLE);
    EXPECT_EQ(sqe->phSqe.u.dynamicProfilingInfo.pid, 0x1234U);
    EXPECT_EQ(sqe->phSqe.u.dynamicProfilingInfo.isTaskBasedProfEn, 1U);
    EXPECT_EQ(sqe->phSqe.u.dynamicProfilingInfo.isSocLogEn, 1U);
}

TEST_F(TaskTestDavid, DavidSqeFinalizePreservesNormalizedExpectedPackage)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_MULTIPLE_TASK;
    task.sqeNum = 3U;
    task.u.davinciMultiTaskInfo.sqeNum = 1U;
    task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 3U;
    rtDavidSqe_t sqe = {};

    UpdateDavidSqeHeadUpdate(&task, &sqe);

    EXPECT_EQ(task.sqeNum, 3U);
    EXPECT_EQ(task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 3U);
}

TEST_F(TaskTestDavid, DavinciMultipleTaskInitDoesNotCreateSendSnapshot)
{
    constexpr uint32_t sqeNum = 3U;
    rtTaskDesc_t taskDesc[sqeNum] = {};
    rtMultipleTaskInfo_t multipleTaskInfo = {};
    multipleTaskInfo.taskNum = sqeNum;
    multipleTaskInfo.taskDesc = taskDesc;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.sqeNum = 0U;

    ASSERT_EQ(DavinciMultipleTaskInit(&task, &multipleTaskInfo, 0U), RT_ERROR_NONE);
    EXPECT_EQ(task.sqeNum, 0U);
    EXPECT_EQ(task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 1U);
    EXPECT_EQ(task.u.davinciMultiTaskInfo.sqeNum, sqeNum);

    delete task.u.davinciMultiTaskInfo.cmdListVec;
    task.u.davinciMultiTaskInfo.cmdListVec = nullptr;
    delete task.u.davinciMultiTaskInfo.argHandleVec;
    task.u.davinciMultiTaskInfo.argHandleVec = nullptr;
}

TEST_F(TaskTestDavid, SetExpectedTaskReportNumUsesDavidReportSemantics)
{
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 7U;
    SetExpectedTaskReportNum(&task, MEM_WAIT_V2_SQE_NUM);
    EXPECT_EQ(task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 7U);

    task.type = TS_TASK_TYPE_MULTIPLE_TASK;
    SetExpectedTaskReportNum(&task, 4U);
    EXPECT_EQ(task.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 4U);
}

TEST_F(TaskTestDavid, read_aicore_mem)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(dev->Driver_(), &Driver::DebugCqReport).stubs().will(returnValue(RT_ERROR_NONE));
    ApiImpl impl;
    ApiDecorator api(&impl);
    EXPECT_EQ(rtDebugSetDumpMode(RT_DEBUG_DUMP_ON_EXCEPTION), ACL_RT_SUCCESS);
    EXPECT_EQ(api.DebugSetDumpMode(RT_DEBUG_DUMP_ON_EXCEPTION), ACL_RT_SUCCESS);

    ApiImplDavid apiImpl;
    uint8_t data[8192U];
    rtDebugMemoryParam_t param = {};
    param.debugMemType = RT_MEM_TYPE_L0A;
    param.coreType = 0U;
    param.coreId = 0U;
    param.elementSize = 0U;
    param.srcAddr = 0U;
    param.dstAddr = reinterpret_cast<uint64_t>(&data[0U]);
    param.memLen = 8192U;
    EXPECT_EQ(apiImpl.DebugReadAICore(&param), ACL_RT_SUCCESS);

    param.debugMemType = RT_MEM_TYPE_REGISTER;
    param.elementSize = 8U;
    EXPECT_EQ(apiImpl.DebugReadAICore(&param), ACL_RT_SUCCESS);

    param.memLen = 0U;
    param.debugMemType = RT_MEM_TYPE_REGISTER_DIRECT;
    EXPECT_EQ(apiImpl.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);

    param.memLen = 8192U;
    EXPECT_EQ(apiImpl.DebugReadAICore(&param), ACL_RT_SUCCESS);

    GlobalMockObject::verify();
}

static unsigned char g_bin_data[] = {
    0x7f, 0x45, 0x4c, 0x46, 0x2,  0x1,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x29,
    0x10, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x70, 0x21, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x40, 0x0,  0x0,  0x0,  0x0,
    0x0,  0x40, 0x0,  0x11, 0x0,  0x1,  0x0,  0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x0,  0x0,  0x4,  0x7,
    0xf8, 0x1f, 0xc2, 0x3,  0x53, 0x4b, 0x85, 0x7,  0x54, 0x52, 0xc5, 0x7,  0xe,  0x11, 0x0,  0x0,  0xd,  0x0,  0x20,
    0x40, 0xc0, 0x3f, 0x3a, 0x7,  0x10, 0x0,  0x7b, 0x7,  0x80, 0x38, 0x80, 0x2,  0x1,  0xd0, 0x3b, 0x0,  0x80, 0x8,
    0x1,  0x2,  0xff, 0x7f, 0x2,  0x7,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x40, 0x2,  0x7,  0x84, 0x0,  0x3a, 0x0,  0x0,
    0xd8, 0x3d, 0x2,  0x80, 0x48, 0x0,  0x2,  0x6,  0x0,  0x0,  0x40, 0x40, 0x0,  0x0,  0x7,  0x2,  0xe0, 0x3d, 0x0,
    0x40, 0x0,  0x22, 0x7,  0x2,  0xd0, 0x3b, 0x0,  0x82, 0xe8, 0x3d, 0x0,  0x0,  0x40, 0x2,  0x7,  0x0,  0x18, 0xe0,
    0x40, 0x0,  0x0,  0x0,  0x7,  0x10, 0x0,  0x43, 0x7,  0x0,  0x0,  0x2e, 0x40, 0xf0, 0x1f, 0xc4, 0x3,  0x80, 0x28,
    0x0,  0x2,  0x20, 0x5,  0x6,  0x7,  0x8a, 0x1,  0xc0, 0x0,  0xb,  0x20, 0xc4, 0x0,  0xf0, 0x1f, 0xc4, 0x4,  0xe0,
    0x1f, 0xc2, 0x3,  0x0,  0x0,  0x4,  0x7,  0x1f, 0x20, 0x0,  0x0,  0xf,  0x11, 0x2,  0x0,  0x8a, 0x0,  0xc0, 0x0,
    0x0,  0x9,  0x16, 0x2,  0x2,  0x0,  0x20, 0x40, 0xf,  0x0,  0x0,  0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43,
    0x7,  0x80, 0x18, 0x0,  0x2,  0xe8, 0x1f, 0xc0, 0x4,  0x80, 0x8,  0x0,  0x2,  0xcc, 0xff, 0x4,  0x7,  0xff, 0xff,
    0x45, 0x7,  0xff, 0xff, 0x85, 0x7,  0xff, 0x3f, 0xc5, 0x7,  0x2,  0x2,  0xc4, 0x2,  0x1,  0x1,  0x0,  0x0,  0x10,
    0x0,  0x4,  0x7,  0x1,  0x1,  0x0,  0x0,  0xe0, 0x1f, 0xc0, 0x4,  0x0,  0x40, 0x0,  0x7,  0x10, 0x0,  0x41, 0x7,
    0x0,  0x0,  0x2,  0x7,  0xf8, 0xf,  0xc0, 0x3,  0x53, 0x4b, 0x83, 0x7,  0x54, 0x52, 0xc3, 0x7,  0x8e, 0x0,  0x0,
    0x0,  0x2,  0x0,  0x20, 0x40, 0x0,  0x0,  0x60, 0x41, 0x40, 0x0,  0x22, 0x7,  0x81, 0xe8, 0x3d, 0x0,  0x40, 0x0,
    0x0,  0x7,  0x1,  0xd0, 0x3b, 0x0,  0x1,  0xe0, 0x3d, 0x0,  0x0,  0xf0, 0x61, 0x40, 0x0,  0x40, 0x2,  0x7,  0x10,
    0x0,  0x43, 0x7,  0x0,  0x0,  0x4,  0x7,  0xf8, 0x1f, 0xc2, 0x3,  0x53, 0x4b, 0x85, 0x7,  0x54, 0x52, 0xc5, 0x7,
    0xe,  0x11, 0x0,  0x0,  0xd,  0x0,  0x20, 0x40, 0xc0, 0x3f, 0x3a, 0x7,  0x10, 0x0,  0x7b, 0x7,  0x80, 0x38, 0x80,
    0x2,  0x1,  0xd0, 0x3b, 0x0,  0x80, 0x8,  0x1,  0x2,  0xff, 0x7f, 0x2,  0x7,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x40,
    0x2,  0x7,  0x84, 0x0,  0x3a, 0x0,  0x0,  0xd8, 0x3d, 0x2,  0x80, 0x48, 0x0,  0x2,  0x6,  0x0,  0x0,  0x40, 0x40,
    0x0,  0x0,  0x7,  0x2,  0xe0, 0x3d, 0x0,  0x40, 0x0,  0x22, 0x7,  0x2,  0xd0, 0x3b, 0x0,  0x82, 0xe8, 0x3d, 0x0,
    0x0,  0x0,  0x0,  0x7,  0x0,  0x18, 0xe0, 0x40, 0x0,  0x0,  0x2e, 0x40, 0xfe, 0xff, 0x0,  0x40, 0x0,  0x40, 0x2,
    0x7,  0x10, 0x0,  0x43, 0x7,  0x0,  0x0,  0x4,  0x7,  0xf8, 0x1f, 0xc2, 0x3,  0x53, 0x4b, 0x85, 0x7,  0x54, 0x52,
    0xc5, 0x7,  0xe,  0x11, 0x0,  0x0,  0xd,  0x0,  0x20, 0x40, 0xc0, 0x3f, 0x3a, 0x7,  0x10, 0x0,  0x7b, 0x7,  0x80,
    0x38, 0x80, 0x2,  0x1,  0xd0, 0x3b, 0x0,  0x80, 0x8,  0x1,  0x2,  0xff, 0x7f, 0x2,  0x7,  0x8a, 0x0,  0xc0, 0x0,
    0x0,  0x40, 0x2,  0x7,  0x84, 0x0,  0x3a, 0x0,  0x0,  0xd8, 0x3d, 0x2,  0x80, 0x48, 0x0,  0x2,  0x6,  0x0,  0x0,
    0x40, 0x40, 0x0,  0x0,  0x7,  0x2,  0xe0, 0x3d, 0x0,  0x40, 0x0,  0x22, 0x7,  0x2,  0xd0, 0x3b, 0x0,  0x82, 0xe8,
    0x3d, 0x0,  0x0,  0x40, 0x2,  0x7,  0x0,  0x18, 0xe0, 0x40, 0x0,  0x0,  0x0,  0x7,  0x10, 0x0,  0x43, 0x7,  0x0,
    0x0,  0x2e, 0x40, 0xf0, 0x1f, 0xc4, 0x3,  0x80, 0x28, 0x0,  0x2,  0x20, 0x5,  0x6,  0x7,  0x8a, 0x1,  0xc0, 0x0,
    0xb,  0x20, 0xc4, 0x0,  0xf0, 0x1f, 0xc4, 0x4,  0xe0, 0x1f, 0xc2, 0x3,  0x0,  0x0,  0x4,  0x7,  0x1f, 0x20, 0x0,
    0x0,  0xf,  0x11, 0x2,  0x0,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x9,  0x16, 0x2,  0x2,  0x0,  0x20, 0x40, 0xf,  0x0,
    0x0,  0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x80, 0x18, 0x0,  0x2,  0xe8, 0x1f, 0xc0, 0x4,  0x80,
    0x8,  0x0,  0x2,  0xcc, 0xff, 0x4,  0x7,  0xff, 0xff, 0x45, 0x7,  0xff, 0xff, 0x85, 0x7,  0xff, 0x3f, 0xc5, 0x7,
    0x2,  0x2,  0xc4, 0x2,  0x1,  0x1,  0x0,  0x0,  0x10, 0x0,  0x4,  0x7,  0x1,  0x1,  0x0,  0x0,  0xe0, 0x1f, 0xc0,
    0x4,  0x0,  0x40, 0x0,  0x7,  0x10, 0x0,  0x41, 0x7,  0x0,  0x0,  0x2,  0x7,  0xf8, 0xf,  0xc0, 0x3,  0x53, 0x4b,
    0x83, 0x7,  0x54, 0x52, 0xc3, 0x7,  0x8e, 0x0,  0x0,  0x0,  0x2,  0x0,  0x20, 0x40, 0x0,  0x0,  0x60, 0x41, 0x40,
    0x0,  0x22, 0x7,  0x81, 0xe8, 0x3d, 0x0,  0x40, 0x0,  0x0,  0x7,  0x1,  0xd0, 0x3b, 0x0,  0x1,  0xe0, 0x3d, 0x0,
    0x0,  0xf0, 0x61, 0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x0,  0x0,  0x4,  0x7,  0xf8, 0x1f, 0xc2,
    0x3,  0x53, 0x4b, 0x85, 0x7,  0x54, 0x52, 0xc5, 0x7,  0xe,  0x11, 0x0,  0x0,  0xd,  0x0,  0x20, 0x40, 0xc0, 0x3f,
    0x3a, 0x7,  0x10, 0x0,  0x7b, 0x7,  0x80, 0x38, 0x80, 0x2,  0x1,  0xd0, 0x3b, 0x0,  0x80, 0x8,  0x1,  0x2,  0xff,
    0x7f, 0x2,  0x7,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x40, 0x2,  0x7,  0x84, 0x0,  0x3a, 0x0,  0x0,  0xd8, 0x3d, 0x2,
    0x80, 0x48, 0x0,  0x2,  0x6,  0x0,  0x0,  0x40, 0x40, 0x0,  0x0,  0x7,  0x2,  0xe0, 0x3d, 0x0,  0x40, 0x0,  0x22,
    0x7,  0x2,  0xd0, 0x3b, 0x0,  0x82, 0xe8, 0x3d, 0x0,  0x80, 0x48, 0x0,  0x2,  0x0,  0x0,  0x6,  0x7,  0x10, 0x0,
    0xc2, 0x3,  0x8,  0x0,  0xc4, 0x3,  0x0,  0x0,  0xc0, 0x3,  0x0,  0x39, 0x1a, 0x2,  0x80, 0x38, 0x8,  0x2,  0x38,
    0x0,  0xa,  0x7,  0x0,  0x54, 0xc8, 0x2,  0x0,  0x49, 0x6,  0x2,  0x80, 0x38, 0x8,  0x2,  0x6,  0x0,  0xa,  0x7,
    0x0,  0x54, 0xc8, 0x2,  0x7,  0x0,  0xa,  0x7,  0x0,  0x54, 0xc8, 0x2,  0x8,  0x0,  0xa,  0x7,  0x80, 0x18, 0xc,
    0x2,  0x0,  0x54, 0xc8, 0x2,  0x9,  0x2,  0xcc, 0x2,  0x10, 0x0,  0xe,  0x7,  0x0,  0x49, 0x6,  0x2,  0x0,  0x0,
    0x8,  0x7,  0x1,  0x3,  0x0,  0x0,  0x10, 0x0,  0x4f, 0x7,  0x0,  0x2,  0xa,  0x7,  0x1,  0x23, 0x4,  0x0,  0xa0,
    0x3,  0x8,  0x71, 0xa0, 0x23, 0xa,  0x71, 0x0,  0x0,  0x0,  0x7,  0x80, 0x11, 0xa0, 0x40, 0x1,  0x0,  0x41, 0x7,
    0x80, 0x11, 0xc0, 0x40, 0x5,  0x50, 0x8,  0x60, 0x0,  0x8d, 0xe0, 0x41, 0x0,  0x40, 0x8,  0x60, 0x10, 0x0,  0x0,
    0x7,  0x1,  0x10, 0x41, 0x7,  0x0,  0x80, 0xc1, 0x7,  0x20, 0x8d, 0xe0, 0x41, 0x0,  0x42, 0xc8, 0xf0, 0x1,  0x13,
    0x0,  0x0,  0x0,  0x0,  0x2,  0x7,  0x0,  0x1,  0x4,  0x7,  0x0,  0x49, 0xa0, 0x40, 0x4,  0x0,  0x83, 0x7,  0x10,
    0x0,  0x45, 0x7,  0x0,  0x49, 0xc0, 0x40, 0x4,  0x41, 0x0,  0xc2, 0x0,  0x18, 0xe0, 0x40, 0x0,  0x30, 0x2e, 0x40,
    0x0,  0x40, 0x2,  0x7,  0x0,  0x18, 0xe0, 0x40, 0x10, 0x0,  0x43, 0x7,  0x0,  0x30, 0x2e, 0x40, 0xf0, 0x1f, 0xc4,
    0x3,  0x80, 0x28, 0x0,  0x2,  0x20, 0x5,  0x6,  0x7,  0x8a, 0x1,  0xc0, 0x0,  0xb,  0x20, 0xc4, 0x0,  0xf0, 0x1f,
    0xc4, 0x4,  0xe0, 0x1f, 0xc2, 0x3,  0x0,  0x0,  0x4,  0x7,  0x1f, 0x20, 0x0,  0x0,  0xf,  0x11, 0x2,  0x0,  0x8a,
    0x0,  0xc0, 0x0,  0x0,  0x9,  0x16, 0x2,  0x2,  0x0,  0x20, 0x40, 0xf,  0x0,  0x0,  0x40, 0x0,  0x40, 0x2,  0x7,
    0x10, 0x0,  0x43, 0x7,  0x80, 0x18, 0x0,  0x2,  0xe8, 0x1f, 0xc0, 0x4,  0x80, 0x8,  0x0,  0x2,  0x9b, 0xff, 0x4,
    0x7,  0xff, 0xff, 0x45, 0x7,  0xff, 0xff, 0x85, 0x7,  0xff, 0x3f, 0xc5, 0x7,  0x2,  0x2,  0xc4, 0x2,  0x1,  0x1,
    0x0,  0x0,  0x10, 0x0,  0x4,  0x7,  0x1,  0x1,  0x0,  0x0,  0xe0, 0x1f, 0xc0, 0x4,  0x0,  0x40, 0x0,  0x7,  0x10,
    0x0,  0x41, 0x7,  0x0,  0x0,  0x2,  0x7,  0xf8, 0xf,  0xc0, 0x3,  0x53, 0x4b, 0x83, 0x7,  0x54, 0x52, 0xc3, 0x7,
    0x8e, 0x0,  0x0,  0x0,  0x2,  0x0,  0x20, 0x40, 0x0,  0x0,  0x60, 0x41, 0x40, 0x0,  0x22, 0x7,  0x81, 0xe8, 0x3d,
    0x0,  0x40, 0x0,  0x0,  0x7,  0x1,  0xd0, 0x3b, 0x0,  0x1,  0xe0, 0x3d, 0x0,  0x0,  0xf0, 0x61, 0x40, 0x0,  0x40,
    0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x0,  0x0,  0x4,  0x7,  0xf8, 0x1f, 0xc2, 0x3,  0x53, 0x4b, 0x85, 0x7,  0x54,
    0x52, 0xc5, 0x7,  0xe,  0x11, 0x0,  0x0,  0xd,  0x0,  0x20, 0x40, 0xc0, 0x3f, 0x3a, 0x7,  0x10, 0x0,  0x7b, 0x7,
    0x80, 0x38, 0x80, 0x2,  0x1,  0xd0, 0x3b, 0x0,  0x80, 0x8,  0x1,  0x2,  0xff, 0x7f, 0x2,  0x7,  0x8a, 0x0,  0xc0,
    0x0,  0x0,  0x40, 0x2,  0x7,  0x84, 0x0,  0x3a, 0x0,  0x0,  0xd8, 0x3d, 0x2,  0x80, 0x48, 0x0,  0x2,  0x6,  0x0,
    0x0,  0x40, 0x40, 0x0,  0x0,  0x7,  0x2,  0xe0, 0x3d, 0x0,  0x40, 0x0,  0x22, 0x7,  0x2,  0xd0, 0x3b, 0x0,  0x82,
    0xe8, 0x3d, 0x0,  0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x20, 0x5,  0x6,  0x7,  0xf0, 0x1f, 0xc4, 0x3,
    0x80, 0x28, 0x0,  0x2,  0x8a, 0x1,  0xc0, 0x0,  0xb,  0x20, 0xc4, 0x0,  0xf0, 0x1f, 0xc4, 0x4,  0xe0, 0x1f, 0xc2,
    0x3,  0x0,  0x0,  0x4,  0x7,  0x1f, 0x20, 0x0,  0x0,  0xf,  0x11, 0x2,  0x0,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x9,
    0x16, 0x2,  0x2,  0x0,  0x20, 0x40, 0xf,  0x0,  0x0,  0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x80,
    0x18, 0x0,  0x2,  0xe8, 0x1f, 0xc0, 0x4,  0x80, 0x8,  0x0,  0x2,  0xcf, 0xff, 0x4,  0x7,  0xff, 0xff, 0x45, 0x7,
    0xff, 0xff, 0x85, 0x7,  0xff, 0x3f, 0xc5, 0x7,  0x2,  0x2,  0xc4, 0x2,  0x1,  0x1,  0x0,  0x0,  0x10, 0x0,  0x4,
    0x7,  0x1,  0x1,  0x0,  0x0,  0xe0, 0x1f, 0xc0, 0x4,  0x0,  0x40, 0x0,  0x7,  0x10, 0x0,  0x41, 0x7,  0x0,  0x0,
    0x2,  0x7,  0xf8, 0xf,  0xc0, 0x3,  0x53, 0x4b, 0x83, 0x7,  0x54, 0x52, 0xc3, 0x7,  0x8e, 0x0,  0x0,  0x0,  0x2,
    0x0,  0x20, 0x40, 0x0,  0x0,  0x60, 0x41, 0x40, 0x0,  0x22, 0x7,  0x81, 0xe8, 0x3d, 0x0,  0x40, 0x0,  0x0,  0x7,
    0x1,  0xd0, 0x3b, 0x0,  0x1,  0xe0, 0x3d, 0x0,  0x0,  0xf0, 0x61, 0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43,
    0x7,  0x0,  0x0,  0x4,  0x7,  0xf8, 0x1f, 0xc2, 0x3,  0x53, 0x4b, 0x85, 0x7,  0x54, 0x52, 0xc5, 0x7,  0xe,  0x11,
    0x0,  0x0,  0xd,  0x0,  0x20, 0x40, 0xa0, 0x3f, 0x3a, 0x7,  0x10, 0x0,  0x7b, 0x7,  0x80, 0x38, 0x80, 0x2,  0x1,
    0xd0, 0x3b, 0x0,  0x80, 0x8,  0x1,  0x2,  0xff, 0x7f, 0x2,  0x7,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x40, 0x2,  0x7,
    0x84, 0x0,  0x3a, 0x0,  0x0,  0xd8, 0x3d, 0x2,  0x80, 0x48, 0x0,  0x2,  0x6,  0x0,  0x0,  0x40, 0x60, 0x0,  0x0,
    0x7,  0x2,  0xe0, 0x3d, 0x0,  0x60, 0x0,  0x22, 0x7,  0x2,  0xd0, 0x3b, 0x0,  0x82, 0xe8, 0x3d, 0x0,  0x0,  0x40,
    0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x20, 0x5,  0x6,  0x7,  0xf0, 0x1f, 0xc4, 0x3,  0x80, 0x28, 0x0,  0x2,  0x8a,
    0x1,  0xc0, 0x0,  0xb,  0x20, 0xc4, 0x0,  0xf0, 0x1f, 0xc4, 0x4,  0xe0, 0x1f, 0xc2, 0x3,  0x0,  0x0,  0x4,  0x7,
    0x1f, 0x20, 0x0,  0x0,  0xf,  0x11, 0x2,  0x0,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x9,  0x16, 0x2,  0x2,  0x0,  0x20,
    0x40, 0xf,  0x0,  0x0,  0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x80, 0x18, 0x0,  0x2,  0xe8, 0x1f,
    0xc0, 0x4,  0x80, 0x8,  0x0,  0x2,  0xcf, 0xff, 0x4,  0x7,  0xff, 0xff, 0x45, 0x7,  0xff, 0xff, 0x85, 0x7,  0xff,
    0x3f, 0xc5, 0x7,  0x2,  0x2,  0xc4, 0x2,  0x1,  0x1,  0x0,  0x0,  0x10, 0x0,  0x4,  0x7,  0x1,  0x1,  0x0,  0x0,
    0xe0, 0x1f, 0xc0, 0x4,  0x0,  0x40, 0x0,  0x7,  0x10, 0x0,  0x41, 0x7,  0x0,  0x0,  0x2,  0x7,  0xf8, 0xf,  0xc0,
    0x3,  0x53, 0x4b, 0x83, 0x7,  0x54, 0x52, 0xc3, 0x7,  0x8e, 0x0,  0x0,  0x0,  0x2,  0x0,  0x20, 0x40, 0x0,  0x0,
    0x60, 0x41, 0x60, 0x0,  0x22, 0x7,  0x81, 0xe8, 0x3d, 0x0,  0x60, 0x0,  0x0,  0x7,  0x1,  0xd0, 0x3b, 0x0,  0x1,
    0xe0, 0x3d, 0x0,  0x0,  0xf0, 0x61, 0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x0,  0x0,  0x4,  0x7,
    0xf8, 0x1f, 0xc2, 0x3,  0x53, 0x4b, 0x85, 0x7,  0x54, 0x52, 0xc5, 0x7,  0xe,  0x11, 0x0,  0x0,  0xd,  0x0,  0x20,
    0x40, 0xc0, 0x3f, 0x3a, 0x7,  0x10, 0x0,  0x7b, 0x7,  0x80, 0x38, 0x80, 0x2,  0x1,  0xd0, 0x3b, 0x0,  0x80, 0x8,
    0x1,  0x2,  0xff, 0x7f, 0x2,  0x7,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x40, 0x2,  0x7,  0x84, 0x0,  0x3a, 0x0,  0x0,
    0xd8, 0x3d, 0x2,  0x80, 0x48, 0x0,  0x2,  0x6,  0x0,  0x0,  0x40, 0x40, 0x0,  0x0,  0x7,  0x2,  0xe0, 0x3d, 0x0,
    0x40, 0x0,  0x22, 0x7,  0x2,  0xd0, 0x3b, 0x0,  0x82, 0xe8, 0x3d, 0x0,  0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43,
    0x7,  0x20, 0x5,  0x6,  0x7,  0xf0, 0x1f, 0xc4, 0x3,  0x80, 0x28, 0x0,  0x2,  0x8a, 0x1,  0xc0, 0x0,  0xb,  0x20,
    0xc4, 0x0,  0xf0, 0x1f, 0xc4, 0x4,  0xe0, 0x1f, 0xc2, 0x3,  0x0,  0x0,  0x4,  0x7,  0x1f, 0x20, 0x0,  0x0,  0xf,
    0x11, 0x2,  0x0,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x9,  0x16, 0x2,  0x2,  0x0,  0x20, 0x40, 0xf,  0x0,  0x0,  0x40,
    0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x80, 0x18, 0x0,  0x2,  0xe8, 0x1f, 0xc0, 0x4,  0x80, 0x8,  0x0,
    0x2,  0xcf, 0xff, 0x4,  0x7,  0xff, 0xff, 0x45, 0x7,  0xff, 0xff, 0x85, 0x7,  0xff, 0x3f, 0xc5, 0x7,  0x2,  0x2,
    0xc4, 0x2,  0x1,  0x1,  0x0,  0x0,  0x10, 0x0,  0x4,  0x7,  0x1,  0x1,  0x0,  0x0,  0xe0, 0x1f, 0xc0, 0x4,  0x0,
    0x40, 0x0,  0x7,  0x10, 0x0,  0x41, 0x7,  0x0,  0x0,  0x2,  0x7,  0xf8, 0xf,  0xc0, 0x3,  0x53, 0x4b, 0x83, 0x7,
    0x54, 0x52, 0xc3, 0x7,  0x8e, 0x0,  0x0,  0x0,  0x2,  0x0,  0x20, 0x40, 0x0,  0x0,  0x60, 0x41, 0x40, 0x0,  0x22,
    0x7,  0x81, 0xe8, 0x3d, 0x0,  0x40, 0x0,  0x0,  0x7,  0x1,  0xd0, 0x3b, 0x0,  0x1,  0xe0, 0x3d, 0x0,  0x0,  0xf0,
    0x61, 0x40, 0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x0,  0x0,  0x4,  0x7,  0xf8, 0x1f, 0xc2, 0x3,  0x53,
    0x4b, 0x85, 0x7,  0x54, 0x52, 0xc5, 0x7,  0xe,  0x11, 0x0,  0x0,  0xd,  0x0,  0x20, 0x40, 0xc0, 0x3f, 0x3a, 0x7,
    0x10, 0x0,  0x7b, 0x7,  0x80, 0x38, 0x80, 0x2,  0x1,  0xd0, 0x3b, 0x0,  0x80, 0x8,  0x1,  0x2,  0xff, 0x7f, 0x2,
    0x7,  0x8a, 0x0,  0xc0, 0x0,  0x0,  0x40, 0x2,  0x7,  0x84, 0x0,  0x3a, 0x0,  0x0,  0xd8, 0x3d, 0x2,  0x80, 0x48,
    0x0,  0x2,  0x6,  0x0,  0x0,  0x40, 0x40, 0x0,  0x0,  0x7,  0x2,  0xe0, 0x3d, 0x0,  0x40, 0x0,  0x22, 0x7,  0x2,
    0xd0, 0x3b, 0x0,  0x82, 0xe8, 0x3d, 0x0,  0x0,  0x40, 0x2,  0x7,  0x10, 0x0,  0x43, 0x7,  0x20, 0x5,  0x6,  0x7,
    0xf0, 0x1f, 0xc4, 0x3,  0x80, 0x28, 0x0,  0x2,  0x8a, 0x1,  0xc0, 0x0,  0xb,  0x20, 0xc4, 0x0,  0xf0, 0x1f, 0xc4,
    0x4,  0xe0, 0x1f, 0xc2, 0x3,  0x0,  0x0,  0x4,  0x7,  0x1f, 0x20, 0x0,  0x0,  0xf,  0x11, 0x2,  0x0,  0x8a, 0x0,
    0xc0, 0x0,  0x0,  0x9,  0x16, 0x2,  0x2,  0x0,  0x20, 0x40, 0xf,  0x0,  0x0,  0x40, 0x0,  0x40, 0x2,  0x7,  0x10,
    0x0,  0x43, 0x7,  0x80, 0x18, 0x0,  0x2,  0xe8, 0x1f, 0xc0, 0x4,  0x80, 0x8,  0x0,  0x2,  0xcf, 0xff, 0x4,  0x7,
    0xff, 0xff, 0x45, 0x7,  0xff, 0xff, 0x85, 0x7,  0xff, 0x3f, 0xc5, 0x7,  0x2,  0x2,  0xc4, 0x2,  0x1,  0x1,  0x0,
    0x0,  0x10, 0x0,  0x4,  0x7,  0x1,  0x1,  0x0,  0x0,  0xe0, 0x1f, 0xc0, 0x4,  0x0,  0x40, 0x0,  0x7,  0x10, 0x0,
    0x41, 0x7,  0x0,  0x0,  0x2,  0x7,  0xf8, 0xf,  0xc0, 0x3,  0x53, 0x4b, 0x83, 0x7,  0x54, 0x52, 0xc3, 0x7,  0x8e,
    0x0,  0x0,  0x0,  0x2,  0x0,  0x20, 0x40, 0x0,  0x0,  0x60, 0x41, 0x40, 0x0,  0x22, 0x7,  0x81, 0xe8, 0x3d, 0x0,
    0x40, 0x0,  0x0,  0x7,  0x1,  0xd0, 0x3b, 0x0,  0x1,  0xe0, 0x3d, 0x0,  0x0,  0xf0, 0x61, 0x40, 0x32, 0x30, 0x32,
    0x31, 0x2d, 0x31, 0x32, 0x2d, 0x32, 0x33, 0x20, 0x31, 0x30, 0x3a, 0x34, 0x36, 0x3a, 0x35, 0x34, 0x20, 0x2b, 0x30,
    0x38, 0x30, 0x30, 0x20, 0x63, 0x6c, 0x61, 0x6e, 0x67, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x38,
    0x2e, 0x30, 0x2e, 0x31, 0x20, 0x20, 0x28, 0x62, 0x61, 0x73, 0x65, 0x64, 0x20, 0x6f, 0x6e, 0x20, 0x4c, 0x4c, 0x56,
    0x4d, 0x20, 0x38, 0x2e, 0x30, 0x2e, 0x31, 0x29, 0x0,  0x61, 0x6c, 0x6c, 0x4b, 0x65, 0x72, 0x6e, 0x65, 0x6c, 0x73,
    0x5f, 0x66, 0x6f, 0x72, 0x5f, 0x70, 0x72, 0x6f, 0x64, 0x75, 0x63, 0x74, 0x73, 0x2e, 0x63, 0x63, 0x65, 0x0,  0x2f,
    0x68, 0x6f, 0x6d, 0x65, 0x2f, 0x68, 0x30, 0x30, 0x33, 0x36, 0x32, 0x32, 0x30, 0x39, 0x2f, 0x74, 0x72, 0x75, 0x6e,
    0x6b, 0x5f, 0x61, 0x69, 0x2f, 0x68, 0x6c, 0x74, 0x2f, 0x72, 0x75, 0x6e, 0x74, 0x69, 0x6d, 0x65, 0x2f, 0x66, 0x75,
    0x6e, 0x63, 0x2f, 0x61, 0x6c, 0x6c, 0x63, 0x63, 0x65, 0x0,  0x68, 0x61, 0x6c, 0x66, 0x0,  0x66, 0x6c, 0x6f, 0x61,
    0x74, 0x0,  0x6c, 0x6f, 0x6e, 0x67, 0x20, 0x69, 0x6e, 0x74, 0x0,  0x5f, 0x5f, 0x69, 0x6e, 0x74, 0x36, 0x34, 0x5f,
    0x74, 0x0,  0x69, 0x6e, 0x74, 0x36, 0x34, 0x5f, 0x74, 0x0,  0x75, 0x6e, 0x73, 0x69, 0x67, 0x6e, 0x65, 0x64, 0x20,
    0x63, 0x68, 0x61, 0x72, 0x0,  0x5f, 0x5f, 0x75, 0x69, 0x6e, 0x74, 0x38, 0x5f, 0x74, 0x0,  0x75, 0x69, 0x6e, 0x74,
    0x38, 0x5f, 0x74, 0x0,  0x73, 0x69, 0x67, 0x6e, 0x65, 0x64, 0x20, 0x63, 0x68, 0x61, 0x72, 0x0,  0x5f, 0x5f, 0x69,
    0x6e, 0x74, 0x38, 0x5f, 0x74, 0x0,  0x69, 0x6e, 0x74, 0x38, 0x5f, 0x74, 0x0,  0x6f, 0x70, 0x5f, 0x75, 0x69, 0x6e,
    0x74, 0x36, 0x34, 0x5f, 0x6d, 0x61, 0x78, 0x69, 0x6d, 0x75, 0x6d, 0x5f, 0x31, 0x38, 0x34, 0x34, 0x36, 0x37, 0x34,
    0x34, 0x30, 0x37, 0x33, 0x37, 0x30, 0x39, 0x35, 0x35, 0x31, 0x36, 0x31, 0x35, 0x0,  0x6f, 0x70, 0x5f, 0x63, 0x6f,
    0x72, 0x65, 0x54, 0x69, 0x6d, 0x6f, 0x75, 0x74, 0x5f, 0x39, 0x39, 0x39, 0x39, 0x39, 0x39, 0x39, 0x39, 0x0,  0x6f,
    0x70, 0x5f, 0x6d, 0x61, 0x78, 0x4b, 0x65, 0x72, 0x6e, 0x61, 0x6c, 0x4e, 0x61, 0x6d, 0x65, 0x5f, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x62, 0x5f, 0x4d, 0x65, 0x72,
    0x67, 0x65, 0x5f, 0x38, 0x31, 0x39, 0x32, 0x38, 0x31, 0x39, 0x32, 0x0,  0x6f, 0x70, 0x5f, 0x4d, 0x61, 0x74, 0x4d,
    0x75, 0x6c, 0x5f, 0x6f, 0x72, 0x5f, 0x56, 0x65, 0x63, 0x74, 0x6f, 0x72, 0x41, 0x64, 0x64, 0x5f, 0x33, 0x30, 0x37,
    0x32, 0x33, 0x30, 0x37, 0x32, 0x0,  0x6f, 0x70, 0x5f, 0x41, 0x64, 0x64, 0x5f, 0x31, 0x30, 0x32, 0x34, 0x31, 0x30,
    0x32, 0x34, 0x0,  0x6f, 0x70, 0x5f, 0x41, 0x64, 0x64, 0x5f, 0x31, 0x30, 0x32, 0x34, 0x32, 0x30, 0x34, 0x38, 0x0,
    0x6f, 0x70, 0x5f, 0x72, 0x65, 0x64, 0x75, 0x63, 0x65, 0x73, 0x75, 0x6d, 0x5f, 0x32, 0x30, 0x34, 0x38, 0x32, 0x30,
    0x34, 0x38, 0x0,  0x6f, 0x76, 0x65, 0x72, 0x66, 0x6c, 0x6f, 0x77, 0x41, 0x74, 0x6f, 0x6d, 0x69, 0x63, 0x5f, 0x72,
    0x65, 0x64, 0x75, 0x63, 0x65, 0x73, 0x75, 0x6d, 0x5f, 0x34, 0x30, 0x39, 0x36, 0x34, 0x30, 0x39, 0x36, 0x0,  0x64,
    0x61, 0x74, 0x61, 0x5f, 0x69, 0x6e, 0x70, 0x75, 0x74, 0x0,  0x72, 0x65, 0x64, 0x75, 0x63, 0x65, 0x5f, 0x30, 0x5f,
    0x72, 0x65, 0x70, 0x6c, 0x5f, 0x0,  0x64, 0x61, 0x74, 0x61, 0x5f, 0x31, 0x0,  0x64, 0x61, 0x74, 0x61, 0x5f, 0x32,
    0x0,  0x61, 0x64, 0x64, 0x5f, 0x30, 0x0,  0x74, 0x65, 0x6e, 0x73, 0x6f, 0x72, 0x5f, 0x61, 0x0,  0x74, 0x65, 0x6e,
    0x73, 0x6f, 0x72, 0x5f, 0x62, 0x0,  0x74, 0x65, 0x6e, 0x73, 0x6f, 0x72, 0x5f, 0x63, 0x5f, 0x67, 0x6d, 0x0,  0x74,
    0x65, 0x6e, 0x73, 0x6f, 0x72, 0x5f, 0x61, 0x5f, 0x6c, 0x6f, 0x63, 0x61, 0x6c, 0x5f, 0x4c, 0x31, 0x0,  0x74, 0x65,
    0x6e, 0x73, 0x6f, 0x72, 0x5f, 0x62, 0x5f, 0x6d, 0x61, 0x74, 0x72, 0x69, 0x78, 0x0,  0x74, 0x65, 0x6e, 0x73, 0x6f,
    0x72, 0x5f, 0x61, 0x5f, 0x6d, 0x61, 0x74, 0x72, 0x69, 0x78, 0x0,  0x74, 0x65, 0x6e, 0x73, 0x6f, 0x72, 0x5f, 0x63,
    0x5f, 0x6d, 0x61, 0x74, 0x72, 0x69, 0x78, 0x0,  0x74, 0x65, 0x6e, 0x73, 0x6f, 0x72, 0x5f, 0x62, 0x5f, 0x6c, 0x6f,
    0x63, 0x61, 0x6c, 0x5f, 0x4c, 0x31, 0x0,  0x74, 0x69, 0x6c, 0x69, 0x6e, 0x67, 0x44, 0x61, 0x74, 0x61, 0x4f, 0x75,
    0x74, 0x0,  0x74, 0x69, 0x6c, 0x69, 0x6e, 0x67, 0x44, 0x61, 0x74, 0x61, 0x0,  0xbc, 0x2,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x34, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x0,  0x90, 0x40, 0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xbc, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x30, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x0,  0x90, 0x42, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xbc, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2c, 0x3,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x0,  0x90, 0x41, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x78, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa4, 0x4,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x2,  0x0,  0x90, 0x44, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x78, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa4, 0x4,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x2,  0x0,  0x90, 0x44, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x78, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa4, 0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x2,  0x0,  0x90, 0x44, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x78, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa4, 0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x0,
    0x90, 0x44, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x84,
    0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa4, 0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x0,  0x90, 0x45,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x11, 0x1,
    0x25, 0xe,  0x13, 0x5,  0x3,  0xe,  0x10, 0x17, 0x1b, 0xe,  0x11, 0x1,  0x12, 0x6,  0x0,  0x0,  0x2,  0xf,  0x0,
    0x49, 0x13, 0x33, 0xb,  0x0,  0x0,  0x3,  0x24, 0x0,  0x3,  0xe,  0x3e, 0xb,  0xb,  0xb,  0x0,  0x0,  0x4,  0x16,
    0x0,  0x49, 0x13, 0x3,  0xe,  0x3a, 0xb,  0x3b, 0xb,  0x0,  0x0,  0x5,  0x2e, 0x1,  0x11, 0x1,  0x12, 0x6,  0x40,
    0x18, 0x3,  0xe,  0x3a, 0xb,  0x3b, 0xb,  0x8d, 0x1,  0xb,  0x3f, 0x19, 0x0,  0x0,  0x6,  0x5,  0x0,  0x3,  0xe,
    0x3a, 0xb,  0x3b, 0xb,  0x33, 0xb,  0x49, 0x13, 0x0,  0x0,  0x7,  0x5,  0x0,  0x2,  0x17, 0x3,  0xe,  0x3a, 0xb,
    0x3b, 0xb,  0x33, 0xb,  0x49, 0x13, 0x0,  0x0,  0x8,  0x34, 0x0,  0x2,  0x17, 0x3,  0xe,  0x3a, 0xb,  0x3b, 0xb,
    0x33, 0xb,  0x49, 0x13, 0x0,  0x0,  0x9,  0x2e, 0x1,  0x11, 0x1,  0x12, 0x6,  0x40, 0x18, 0x3,  0xe,  0x3a, 0xb,
    0x3b, 0x5,  0x8d, 0x1,  0xb,  0x3f, 0x19, 0x0,  0x0,  0xa,  0x5,  0x0,  0x3,  0xe,  0x3a, 0xb,  0x3b, 0x5,  0x33,
    0xb,  0x49, 0x13, 0x0,  0x0,  0xb,  0x37, 0x0,  0x49, 0x13, 0x0,  0x0,  0x0,  0xcc, 0x2,  0x0,  0x0,  0x4,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x8,  0x1,  0x0,  0x0,  0x0,  0x0,  0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x9,  0x0,  0x0,  0x2,  0x30,
    0x0,  0x0,  0x0,  0x40, 0x3,  0x0,  0x0,  0x0,  0x0,  0x4,  0x2,  0x2,  0x3d, 0x0,  0x0,  0x0,  0x40, 0x3,  0x0,
    0x0,  0x0,  0x0,  0x4,  0x4,  0x4,  0x4f, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1b, 0x4,  0x5a, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x2b, 0x3,  0x0,  0x0,  0x0,  0x0,  0x5,  0x8,  0x4,  0x6c, 0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x3,  0x18, 0x4,  0x77, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x25, 0x3,
    0x0,  0x0,  0x0,  0x0,  0x8,  0x1,  0x4,  0x89, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x18, 0x4,  0x94,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x24, 0x3,  0x0,  0x0,  0x0,  0x0,  0x6,  0x1,  0x5,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x24, 0x1,  0x0,  0x0,  0x2,  0x90, 0x5e, 0x0,  0x0,  0x0,  0x0,  0x4,  0x1d,
    0x6,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0x1d, 0x1,  0xc5, 0x2,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,
    0x1d, 0x1,  0xc5, 0x2,  0x0,  0x0,  0x0,  0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x74, 0x0,  0x0,
    0x0,  0x2,  0x90, 0x5e, 0x0,  0x0,  0x0,  0x0,  0x4,  0x22, 0x6,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0x22, 0x1,
    0xca, 0x2,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0x22, 0x1,  0xca, 0x2,  0x0,  0x0,  0x6,  0x0,  0x0,
    0x0,  0x0,  0x4,  0x22, 0x1,  0xca, 0x2,  0x0,  0x0,  0x0,  0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x24, 0x1,  0x0,  0x0,  0x2,  0x90, 0x5e, 0x0,  0x0,  0x0,  0x0,  0x4,  0x2a, 0x6,  0x6,  0x0,  0x0,  0x0,  0x0,
    0x4,  0x2a, 0x1,  0xc5, 0x2,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0x2a, 0x1,  0xc5, 0x2,  0x0,  0x0,
    0x0,  0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xe8, 0x1,  0x0,  0x0,  0x2,  0x90, 0x5e, 0x0,  0x0,
    0x0,  0x0,  0x4,  0x2f, 0x6,  0x7,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x2f, 0x1,  0xca, 0x2,
    0x0,  0x0,  0x7,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x2f, 0x1,  0xca, 0x2,  0x0,  0x0,  0x7,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x2f, 0x1,  0xc5, 0x2,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x35, 0x2,  0x2a, 0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x4,  0x37, 0x8,  0x2a, 0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,
    0x38, 0x4,  0x2a, 0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x39, 0x10, 0x37,
    0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x36, 0x2,  0x2a, 0x0,  0x0,  0x0,
    0x0,  0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x2,  0x90, 0x5e, 0x0,  0x0,
    0x0,  0x0,  0x4,  0x68, 0x6,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0x68, 0x1,  0xca, 0x2,  0x0,  0x0,  0x6,  0x0,
    0x0,  0x0,  0x0,  0x4,  0x68, 0x1,  0xca, 0x2,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0x68, 0x1,  0xca,
    0x2,  0x0,  0x0,  0x0,  0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x2,  0x90,
    0x5e, 0x0,  0x0,  0x0,  0x0,  0x4,  0xb2, 0x6,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0xb2, 0x1,  0xca, 0x2,  0x0,
    0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0xb2, 0x1,  0xca, 0x2,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,
    0xb2, 0x1,  0xca, 0x2,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x4,  0xb3, 0x1,  0xca, 0x2,  0x0,  0x0,  0x6,
    0x0,  0x0,  0x0,  0x0,  0x4,  0xb3, 0x1,  0xca, 0x2,  0x0,  0x0,  0x0,  0x9,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x2,  0x90, 0x5e, 0x0,  0x0,  0x0,  0x0,  0x4,  0x9,  0x1,  0x6,  0xa,  0x0,
    0x0,  0x0,  0x0,  0x4,  0x9,  0x1,  0x1,  0xc5, 0x2,  0x0,  0x0,  0xa,  0x0,  0x0,  0x0,  0x0,  0x4,  0x9,  0x1,
    0x1,  0xc5, 0x2,  0x0,  0x0,  0x0,  0x9,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,
    0x2,  0x90, 0x5e, 0x0,  0x0,  0x0,  0x0,  0x4,  0x65, 0x1,  0x6,  0xa,  0x0,  0x0,  0x0,  0x0,  0x4,  0x65, 0x1,
    0x1,  0xc5, 0x2,  0x0,  0x0,  0xa,  0x0,  0x0,  0x0,  0x0,  0x4,  0x65, 0x1,  0x1,  0xc5, 0x2,  0x0,  0x0,  0x0,
    0xb,  0x37, 0x0,  0x0,  0x0,  0xb,  0x2a, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x32, 0x30, 0x32, 0x31, 0x2d, 0x31,
    0x32, 0x2d, 0x32, 0x33, 0x20, 0x31, 0x30, 0x3a, 0x34, 0x36, 0x3a, 0x35, 0x34, 0x20, 0x2b, 0x30, 0x38, 0x30, 0x30,
    0x20, 0x63, 0x6c, 0x61, 0x6e, 0x67, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x38, 0x2e, 0x30, 0x2e,
    0x31, 0x20, 0x20, 0x28, 0x62, 0x61, 0x73, 0x65, 0x64, 0x20, 0x6f, 0x6e, 0x20, 0x4c, 0x4c, 0x56, 0x4d, 0x20, 0x38,
    0x2e, 0x30, 0x2e, 0x31, 0x29, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x14, 0x0,  0x0,  0x0,  0xff, 0xff, 0xff,
    0xff, 0x4,  0x0,  0x8,  0x0,  0x4,  0x78, 0x5f, 0xc,  0x5e, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1c, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x24, 0x1,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x52, 0xe,  0x40, 0x47, 0xc,  0x5d, 0x10, 0x0,  0x1c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x74, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x52, 0xe,  0x40,
    0x47, 0xc,  0x5d, 0x10, 0x0,  0x1c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x24, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x52, 0xe,  0x40, 0x47, 0xc,  0x5d, 0x10, 0x0,  0x1c,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xe8, 0x1,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x52, 0xe,  0x40, 0x47, 0xc,  0x5d, 0x10, 0x0,  0x1c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x52, 0xe,
    0x40, 0x47, 0xc,  0x5d, 0x10, 0x0,  0x1c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x52, 0xe,  0x60, 0x47, 0xc,  0x5d, 0x10, 0x0,
    0x1c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x52, 0xe,  0x40, 0x47, 0xc,  0x5d, 0x10, 0x0,  0x1c, 0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x52,
    0xe,  0x40, 0x47, 0xc,  0x5d, 0x10, 0x0,  0xc6, 0x1,  0x0,  0x0,  0x4,  0x0,  0x84, 0x0,  0x0,  0x0,  0x4,  0x1,
    0x1,  0xfb, 0xe,  0xd,  0x0,  0x1,  0x1,  0x1,  0x1,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x1,  0x2f, 0x75, 0x73,
    0x72, 0x2f, 0x69, 0x6e, 0x63, 0x6c, 0x75, 0x64, 0x65, 0x2f, 0x78, 0x38, 0x36, 0x5f, 0x36, 0x34, 0x2d, 0x6c, 0x69,
    0x6e, 0x75, 0x78, 0x2d, 0x67, 0x6e, 0x75, 0x2f, 0x62, 0x69, 0x74, 0x73, 0x0,  0x0,  0x74, 0x79, 0x70, 0x65, 0x73,
    0x2e, 0x68, 0x0,  0x1,  0x0,  0x0,  0x73, 0x74, 0x64, 0x69, 0x6e, 0x74, 0x2d, 0x69, 0x6e, 0x74, 0x6e, 0x2e, 0x68,
    0x0,  0x1,  0x0,  0x0,  0x73, 0x74, 0x64, 0x69, 0x6e, 0x74, 0x2d, 0x75, 0x69, 0x6e, 0x74, 0x6e, 0x2e, 0x68, 0x0,
    0x1,  0x0,  0x0,  0x61, 0x6c, 0x6c, 0x4b, 0x65, 0x72, 0x6e, 0x65, 0x6c, 0x73, 0x5f, 0x66, 0x6f, 0x72, 0x5f, 0x70,
    0x72, 0x6f, 0x64, 0x75, 0x63, 0x74, 0x73, 0x2e, 0x63, 0x63, 0x65, 0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x4,  0x0,
    0x9,  0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3,  0x1d, 0x1,  0x5,  0x1,  0xa,  0x8,  0x84, 0x5,
    0x5,  0x1f, 0x5,  0x1,  0x2f, 0x5,  0x5,  0x1f, 0x5,  0x1,  0x21, 0x6,  0x3,  0x60, 0x8,  0xac, 0x3,  0x20, 0x82,
    0x3,  0x60, 0x20, 0x5,  0x0,  0x6,  0x3,  0x23, 0x66, 0x5,  0x9,  0xa,  0x8,  0x92, 0x5,  0x5,  0x2d, 0x5,  0x0,
    0x27, 0x5,  0x1,  0xa,  0x8,  0x84, 0x5,  0x5,  0x1f, 0x5,  0x1,  0x2f, 0x5,  0x5,  0x1f, 0x5,  0x1,  0x21, 0x6,
    0x3,  0x53, 0x8,  0xac, 0x3,  0x2d, 0x82, 0x3,  0x53, 0x20, 0x5,  0x0,  0x6,  0x3,  0x30, 0x66, 0x5,  0x5,  0xa,
    0x8,  0xca, 0x21, 0x4b, 0x5,  0x62, 0x3,  0x9,  0x66, 0x5,  0x5,  0x3,  0x77, 0x20, 0x5,  0x56, 0x3,  0x9,  0x20,
    0x5,  0x5,  0x3,  0x77, 0x2e, 0x5,  0x3e, 0x21, 0x5,  0x56, 0x28, 0x5,  0x3e, 0x3,  0x79, 0x2e, 0x5,  0x56, 0x28,
    0x5,  0x7,  0x1f, 0x21, 0x2f, 0x2f, 0x21, 0x21, 0x21, 0x4b, 0x21, 0x5,  0x39, 0x25, 0x5,  0x7,  0x38, 0x3d, 0x23,
    0x21, 0x5,  0x1,  0x3,  0x1b, 0x2e, 0x5,  0x7,  0x3,  0x66, 0x20, 0x5,  0x1,  0x3,  0x1a, 0x20, 0x5,  0x7,  0x3,
    0x66, 0x20, 0x5,  0x1,  0x3,  0x1a, 0x20, 0x6,  0x3,  0x9a, 0x7f, 0x8,  0xac, 0x3,  0xe6, 0x0,  0x82, 0x3,  0x9a,
    0x7f, 0x20, 0x5,  0x0,  0x6,  0x3,  0xe9, 0x0,  0x66, 0x5,  0x1,  0xa,  0x3,  0xc7, 0x0,  0x8,  0x82, 0x6,  0x3,
    0xd0, 0x7e, 0x8,  0xc8, 0x3,  0xb0, 0x1,  0x82, 0x3,  0xd0, 0x7e, 0x20, 0x5,  0x0,  0x6,  0x3,  0xb4, 0x1,  0x66,
    0x5,  0x1,  0xa,  0x3,  0xd2, 0x0,  0x8,  0x82, 0x6,  0x3,  0xfa, 0x7d, 0x8,  0xc8, 0x3,  0x86, 0x2,  0x82, 0x3,
    0xfa, 0x7d, 0x20, 0x5,  0x0,  0x6,  0x3,  0x8a, 0x2,  0x66, 0x5,  0x1,  0xa,  0x3,  0xd9, 0x0,  0x8,  0x82, 0x6,
    0x3,  0x9d, 0x7d, 0x8,  0xc8, 0x3,  0xe3, 0x2,  0x82, 0x3,  0x9d, 0x7d, 0x20, 0x5,  0x0,  0x6,  0x3,  0xe6, 0x2,
    0x66, 0x5,  0x1,  0xa,  0x3,  0xd5, 0x0,  0x8,  0x82, 0x6,  0x3,  0xc5, 0x7c, 0x8,  0xc8, 0x3,  0xbb, 0x3,  0x82,
    0x3,  0xc5, 0x7c, 0x20, 0x2,  0x6,  0x0,  0x1,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x8a, 0x0,  0x0,  0x0,  0x4,  0x0,  0xf1, 0xff, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x9e, 0x2,  0x0,  0x0,  0x0,  0x0,  0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x99, 0x2,  0x0,  0x0,  0x0,  0x0,  0x4,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x70, 0x1,  0x0,
    0x0,  0x0,  0x0,  0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x6b, 0x1,  0x0,  0x0,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x56, 0x1,  0x0,  0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2a, 0x1,  0x0,  0x0,  0x0,  0x0,  0x9,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3,  0x1,
    0x0,  0x0,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0xfe, 0x0,  0x0,  0x0,  0x0,  0x0,  0xd,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa3, 0x2,  0x0,  0x0,  0x0,  0x0,  0x2,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3,  0x0,
    0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x3,  0x0,  0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3,  0x0,  0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3,  0x0,  0x5,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3,
    0x0,  0xb,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x3,  0x0,  0xd,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x5b, 0x1,  0x0,  0x0,  0x12, 0x0,  0x2,  0x0,  0xa4, 0x4,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xee, 0x0,  0x0,  0x0,  0x12, 0x0,  0x2,  0x0,  0xbc,
    0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x79, 0x2,  0x0,  0x0,
    0x12, 0x0,  0x2,  0x0,  0xbc, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xe8, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0xc1, 0x0,  0x0,  0x0,  0x12, 0x0,  0x2,  0x0,  0x24, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x74, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x75, 0x1,  0x0,  0x0,  0x12, 0x0,  0x2,  0x0,  0x98, 0x1,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x24, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xd8, 0x0,  0x0,  0x0,  0x12, 0x0,  0x2,  0x0,
    0xd4, 0x6,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2f, 0x1,  0x0,
    0x0,  0x12, 0x0,  0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x24, 0x1,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x8,  0x1,  0x0,  0x0,  0x12, 0x0,  0x2,  0x0,  0xec, 0x7,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18,
    0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,
    0xe,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x12, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x45, 0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x16, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0x10, 0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1a, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,
    0x0,  0xc,  0x0,  0x0,  0x0,  0x61, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1e, 0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x31,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x92, 0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x3e, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,
    0x0,  0x97, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x49, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,
    0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xb0, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x54, 0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xa6, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x5b, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x9d, 0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x66, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,
    0x0,  0x0,  0xd0, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x71, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,
    0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xc6, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x78, 0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xb8, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x83, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xed, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x8e, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,
    0x0,  0x0,  0x0,  0xe4, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x95, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xd8, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x9c, 0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0xab, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xf4,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xb3, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,
    0xc,  0x0,  0x0,  0x0,  0xae, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xbf, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xb9, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xcc, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x24, 0x1,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0xdb, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,
    0x1b, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xe3, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,
    0x0,  0xc,  0x0,  0x0,  0x0,  0xc8, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xef, 0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xcf, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xfb,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xd6, 0x2,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x8,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,
    0x0,  0x98, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x17, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,
    0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x32, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1f, 0x1,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xae, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x2b, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xb9, 0x2,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x38, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,
    0x0,  0x0,  0xbc, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x47, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,
    0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x36, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4f, 0x1,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xd,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x53, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xdc, 0x2,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x5f, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xd,
    0x0,  0x0,  0x0,  0x24, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x63, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xe5, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x6f, 0x1,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xd,  0x0,  0x0,  0x0,  0x48, 0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x73, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xee,
    0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x7f, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,
    0xd,  0x0,  0x0,  0x0,  0x6c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x83, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xfa, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x8f, 0x1,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xd,  0x0,  0x0,  0x0,  0x90, 0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x93, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,
    0xc,  0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x9f, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,
    0x0,  0xd,  0x0,  0x0,  0x0,  0xb4, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa3, 0x1,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x1c, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xaf,
    0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xd,  0x0,  0x0,  0x0,  0xd8, 0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0xb3, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,
    0x0,  0x2c, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xbf, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,
    0x0,  0x0,  0xd,  0x0,  0x0,  0x0,  0xfc, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xc3, 0x1,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x3c, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0xd0, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0xa4, 0x4,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0xdf, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,
    0x0,  0x0,  0x56, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xe7, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,
    0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xc8, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xf3, 0x1,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xcf, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0xff, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xd6, 0x2,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xc,  0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,
    0x0,  0x0,  0x0,  0xbc, 0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1b, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x66, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x23, 0x2,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xc8, 0x2,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x2f, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xcf,
    0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3b, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,
    0xc,  0x0,  0x0,  0x0,  0xd6, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x47, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x4e, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x53, 0x2,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x5c, 0x3,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x60, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,
    0xd4, 0x6,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x6f, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,
    0x0,  0xc,  0x0,  0x0,  0x0,  0x76, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x78, 0x2,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xae, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x85,
    0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xb9, 0x2,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x93, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,
    0x0,  0xec, 0x7,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa2, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,
    0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0x8c, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xab, 0x2,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xae, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0xb8, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xc,  0x0,  0x0,  0x0,  0xb9, 0x2,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x1c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xf,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x20, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,
    0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3c, 0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xf,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x40, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x24, 0x1,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x5c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xf,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x60, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x98, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x7c, 0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xf,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x80, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0xbc,
    0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x9c, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,
    0xf,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa0, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0xa4, 0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xbc, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xf,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0xc0, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,
    0xbc, 0x5,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xdc, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,
    0x0,  0xf,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xe0, 0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0xd4, 0x6,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xfc,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2,  0x1,  0x0,  0x0,  0xf,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,  0x0,  0x0,  0xb,  0x0,  0x0,
    0x0,  0xec, 0x7,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x93, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x1,
    0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x2e, 0x64, 0x65, 0x62,
    0x75, 0x67, 0x5f, 0x61, 0x62, 0x62, 0x72, 0x65, 0x76, 0x0,  0x2e, 0x74, 0x65, 0x78, 0x74, 0x0,  0x2e, 0x63, 0x6f,
    0x6d, 0x6d, 0x65, 0x6e, 0x74, 0x0,  0x2e, 0x64, 0x65, 0x62, 0x75, 0x67, 0x5f, 0x73, 0x74, 0x72, 0x0,  0x2e, 0x64,
    0x65, 0x62, 0x75, 0x67, 0x5f, 0x6d, 0x61, 0x63, 0x69, 0x6e, 0x66, 0x6f, 0x0,  0x2e, 0x72, 0x65, 0x6c, 0x61, 0x2e,
    0x64, 0x65, 0x62, 0x75, 0x67, 0x5f, 0x69, 0x6e, 0x66, 0x6f, 0x0,  0x2e, 0x6e, 0x6f, 0x74, 0x65, 0x2e, 0x47, 0x4e,
    0x55, 0x2d, 0x73, 0x74, 0x61, 0x63, 0x6b, 0x0,  0x2e, 0x6c, 0x6c, 0x76, 0x6d, 0x5f, 0x61, 0x64, 0x64, 0x72, 0x73,
    0x69, 0x67, 0x0,  0x2e, 0x72, 0x65, 0x6c, 0x61, 0x2e, 0x64, 0x65, 0x62, 0x75, 0x67, 0x5f, 0x6c, 0x69, 0x6e, 0x65,
    0x0,  0x2e, 0x72, 0x65, 0x6c, 0x61, 0x2e, 0x64, 0x65, 0x62, 0x75, 0x67, 0x5f, 0x66, 0x72, 0x61, 0x6d, 0x65, 0x0,
    0x61, 0x6c, 0x6c, 0x4b, 0x65, 0x72, 0x6e, 0x65, 0x6c, 0x73, 0x5f, 0x66, 0x6f, 0x72, 0x5f, 0x70, 0x72, 0x6f, 0x64,
    0x75, 0x63, 0x74, 0x73, 0x2e, 0x63, 0x63, 0x65, 0x0,  0x2e, 0x64, 0x65, 0x62, 0x75, 0x67, 0x5f, 0x6c, 0x6f, 0x63,
    0x0,  0x2e, 0x73, 0x74, 0x72, 0x74, 0x61, 0x62, 0x0,  0x2e, 0x73, 0x79, 0x6d, 0x74, 0x61, 0x62, 0x0,  0x6f, 0x70,
    0x5f, 0x63, 0x6f, 0x72, 0x65, 0x54, 0x69, 0x6d, 0x6f, 0x75, 0x74, 0x5f, 0x39, 0x39, 0x39, 0x39, 0x39, 0x39, 0x39,
    0x39, 0x0,  0x6f, 0x70, 0x5f, 0x72, 0x65, 0x64, 0x75, 0x63, 0x65, 0x73, 0x75, 0x6d, 0x5f, 0x32, 0x30, 0x34, 0x38,
    0x32, 0x30, 0x34, 0x38, 0x0,  0x6f, 0x70, 0x5f, 0x41, 0x64, 0x64, 0x5f, 0x31, 0x30, 0x32, 0x34, 0x32, 0x30, 0x34,
    0x38, 0x0,  0x24, 0x64, 0x2e, 0x38, 0x0,  0x24, 0x64, 0x2e, 0x37, 0x0,  0x6f, 0x76, 0x65, 0x72, 0x66, 0x6c, 0x6f,
    0x77, 0x41, 0x74, 0x6f, 0x6d, 0x69, 0x63, 0x5f, 0x72, 0x65, 0x64, 0x75, 0x63, 0x65, 0x73, 0x75, 0x6d, 0x5f, 0x34,
    0x30, 0x39, 0x36, 0x34, 0x30, 0x39, 0x36, 0x0,  0x24, 0x64, 0x2e, 0x36, 0x0,  0x6f, 0x70, 0x5f, 0x75, 0x69, 0x6e,
    0x74, 0x36, 0x34, 0x5f, 0x6d, 0x61, 0x78, 0x69, 0x6d, 0x75, 0x6d, 0x5f, 0x31, 0x38, 0x34, 0x34, 0x36, 0x37, 0x34,
    0x34, 0x30, 0x37, 0x33, 0x37, 0x30, 0x39, 0x35, 0x35, 0x31, 0x36, 0x31, 0x35, 0x0,  0x24, 0x64, 0x2e, 0x35, 0x0,
    0x6f, 0x70, 0x5f, 0x41, 0x64, 0x64, 0x5f, 0x31, 0x30, 0x32, 0x34, 0x31, 0x30, 0x32, 0x34, 0x0,  0x24, 0x64, 0x2e,
    0x34, 0x0,  0x24, 0x64, 0x2e, 0x33, 0x0,  0x6f, 0x70, 0x5f, 0x6d, 0x61, 0x78, 0x4b, 0x65, 0x72, 0x6e, 0x61, 0x6c,
    0x4e, 0x61, 0x6d, 0x65, 0x5f, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61,
    0x61, 0x61, 0x61, 0x62, 0x5f, 0x4d, 0x65, 0x72, 0x67, 0x65, 0x5f, 0x38, 0x31, 0x39, 0x32, 0x38, 0x31, 0x39, 0x32,
    0x0,  0x6f, 0x70, 0x5f, 0x4d, 0x61, 0x74, 0x4d, 0x75, 0x6c, 0x5f, 0x6f, 0x72, 0x5f, 0x56, 0x65, 0x63, 0x74, 0x6f,
    0x72, 0x41, 0x64, 0x64, 0x5f, 0x33, 0x30, 0x37, 0x32, 0x33, 0x30, 0x37, 0x32, 0x0,  0x24, 0x64, 0x2e, 0x32, 0x0,
    0x24, 0x64, 0x2e, 0x31, 0x0,  0x24, 0x78, 0x2e, 0x30, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xb1, 0x0,
    0x0,  0x0,  0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0xc8, 0x1e, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa8, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0xf,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x40, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,
    0x9,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x4,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1e, 0x0,  0x0,  0x0,  0x1,  0x0,  0x0,
    0x0,  0x30, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x44, 0x9,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x67, 0x3,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0xa6, 0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0xab, 0xc,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x20, 0x1,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xcb, 0xd,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0xa8, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x3d, 0x0,  0x0,  0x0,  0x1,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x73, 0xe,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xd0, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x38, 0x0,  0x0,  0x0,  0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xd0, 0x16, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x60, 0x6,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x10, 0x0,  0x0,  0x0,  0x6,  0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x18, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x29, 0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x43, 0x11, 0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x15, 0x0,  0x0,
    0x0,  0x1,  0x0,  0x0,  0x0,  0x30, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x44, 0x11, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x46, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x49, 0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x8a, 0x11, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x7d, 0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x90, 0x11, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x78,
    0x0,  0x0,  0x0,  0x4,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x30, 0x1d, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x80, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x10, 0x0,  0x0,  0x0,  0xb,  0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x6c, 0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xa8, 0x12, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0xca, 0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x67, 0x0,  0x0,  0x0,  0x4,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xb0,
    0x1e, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x10, 0x0,  0x0,  0x0,
    0xd,  0x0,  0x0,  0x0,  0x8,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x59, 0x0,  0x0,  0x0,  0x3,  0x4c, 0xff, 0x6f, 0x0,  0x0,  0x0,  0x80, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xc8, 0x1e, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x10, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0xb9, 0x0,  0x0,  0x0,  0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x78, 0x14, 0x0,  0x0,  0x0,  0x0,
    0x0,  0x0,  0x58, 0x2,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x1,  0x0,  0x0,  0x0,  0x11, 0x0,  0x0,  0x0,  0x8,
    0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x18, 0x0,  0x0,  0x0,  0x0,  0x0,  0x0,  0x0};

TEST_F(TaskTestDavid, get_stack_buffer)
{
    unsigned char* bin_data = g_bin_data;
    size_t bin_len = sizeof(g_bin_data) / sizeof(g_bin_data[0]);
    rtBinHandle bin_handle = nullptr;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF_AICUBE;
    bin.version = 2;
    bin.data = bin_data;
    bin.length = bin_len;
    EXPECT_EQ(rtBinaryLoad(&bin, &bin_handle), RT_ERROR_NONE);
    Program* const program = rt_ut::UnwrapOrNull<Program>(bin_handle);
    ASSERT_NE(program, nullptr);

    ApiImplDavid apiImpl;
    const void* stack = nullptr;
    uint32_t stackSize = 0U;
    EXPECT_EQ(rtGetStackBuffer(bin_handle, 0, 1, 0, 0, &stack, &stackSize), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.GetStackBuffer(RtPtrToPtr<rtBinHandle>(program), 0, 1, 0, 0, &stack, &stackSize),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.GetStackBuffer(RtPtrToPtr<rtBinHandle>(program), 0, 0, 0, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.GetStackBuffer(RtPtrToPtr<rtBinHandle>(program), 0, 0, 1, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.GetStackBuffer(RtPtrToPtr<rtBinHandle>(program), 0, 0, 1, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(rtBinaryUnLoad(bin_handle), RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, get_stack_buffer_customer)
{
    unsigned char* bin_data = g_bin_data;
    size_t bin_len = sizeof(g_bin_data) / sizeof(g_bin_data[0]);
    rtBinHandle bin_handle = nullptr;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF_AICUBE;
    bin.version = 2;
    bin.data = bin_data;
    bin.length = bin_len;
    EXPECT_EQ(rtBinaryLoad(&bin, &bin_handle), RT_ERROR_NONE);
    Program* const program = rt_ut::UnwrapOrNull<Program>(bin_handle);
    ASSERT_NE(program, nullptr);

    ApiImplDavid apiImpl;
    const void* stack = nullptr;
    uint32_t stackSize = 0U;
    MOCKER_CPP(&Program::GetMaxMinStackSize).stubs().will(returnValue(KERNEL_STACK_SIZE_32K * 2U));
    EXPECT_EQ(apiImpl.GetStackBuffer(RtPtrToPtr<rtBinHandle>(program), 0, 0, 0, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(rtBinaryUnLoad(bin_handle), RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, get_stack_buffer_simt)
{
    unsigned char* bin_data = g_bin_data;
    size_t bin_len = sizeof(g_bin_data) / sizeof(g_bin_data[0]);
    rtBinHandle bin_handle = nullptr;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF_AICUBE;
    bin.version = 2;
    bin.data = bin_data;
    bin.length = bin_len;
    EXPECT_EQ(rtBinaryLoad(&bin, &bin_handle), RT_ERROR_NONE);
    Program* const program = rt_ut::UnwrapOrNull<Program>(bin_handle);
    ASSERT_NE(program, nullptr);

    ApiImplDavid apiImpl;
    const void* stack = nullptr;
    uint32_t stackSize = 0U;
    EXPECT_EQ(apiImpl.GetStackBuffer(RtPtrToPtr<rtBinHandle>(program), 0, 1, 1, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(rtBinaryUnLoad(bin_handle), RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, GetStackBuffer_DeviceLimitsCustomerStackAndDieOffset)
{
    Device* const device = Runtime::Instance()->CurrentContext()->Device_();
    const auto& properties = device->GetDevProperties();
    ASSERT_GT(properties.aicNum, 0U);
    ASSERT_GT(properties.aivNum, 0U);
    ASSERT_GT(properties.aicNumPerDie, 0U);
    ASSERT_GT(properties.aivNumPerDie, 0U);
    PlainProgram program;
    uint8_t storage[8] = {};
    const void* base = storage;
    const void* stack = nullptr;
    uint32_t size = 0U;
    const uint32_t customerSize = KERNEL_STACK_SIZE_32K * 2U;
    MOCKER_CPP(&Program::GetMaxMinStackSize).stubs().will(returnValue(customerSize));
    MOCKER_CPP_VIRTUAL(device, &Device::GetDeviceAllocStackSize).stubs().will(returnValue(customerSize));
    MOCKER_CPP_VIRTUAL(device, &Device::GetCustomerStackPhyBase).stubs().will(returnValue(base));
    const uint32_t coresPerDie = properties.aicNumPerDie + properties.aivNumPerDie;
    const uint32_t aicId = properties.aicNum - 1U;
    const uint32_t aivId = properties.aivNum - 1U;
    EXPECT_EQ(cce::runtime::GetStackBuffer(&program, 0U, 0U, 0U, aicId, &stack, &size), RT_ERROR_NONE);
    EXPECT_EQ(size, customerSize);
    EXPECT_EQ(
        PtrToValue(stack), PtrToValue(base) + customerSize * (coresPerDie * (aicId / properties.aicNumPerDie) +
                                                              aicId % properties.aicNumPerDie));
    EXPECT_EQ(cce::runtime::GetStackBuffer(&program, 0U, 0U, 1U, aivId, &stack, &size), RT_ERROR_NONE);
    EXPECT_EQ(
        PtrToValue(stack),
        PtrToValue(base) + customerSize * (coresPerDie * (aivId / properties.aivNumPerDie) + properties.aicNumPerDie +
                                           aivId % properties.aivNumPerDie));
    EXPECT_EQ(cce::runtime::GetStackBuffer(&program, 0U, 2U, 0U, 0U, &stack, &size), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(cce::runtime::GetStackBuffer(&program, 0U, 0U, 2U, 0U, &stack, &size), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        cce::runtime::GetStackBuffer(&program, 0U, 0U, 0U, properties.aicNum, &stack, &size), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        cce::runtime::GetStackBuffer(&program, 0U, 0U, 1U, properties.aivNum, &stack, &size), RT_ERROR_INVALID_VALUE);
    GlobalMockObject::verify();

    MOCKER_CPP_VIRTUAL(Runtime::Instance(), static_cast<Context* (Runtime::*)() const>(&Runtime::CurrentContext))
        .stubs()
        .will(returnValue(static_cast<Context*>(nullptr)));
    EXPECT_EQ(cce::runtime::GetStackBuffer(&program, 0U, 0U, 0U, 0U, &stack, &size), RT_ERROR_CONTEXT_NULL);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, Test_CondIsaHelper)
{
    rtStarsCondIsaRegister_t rs1Reg = RT_STARS_COND_ISA_REGISTER_R0;
    rtStarsCondIsaRegister_t dstReg = RT_STARS_COND_ISA_REGISTER_R1;
    RtStarsCondOpStreamActiveR opActiveR = {};
    ConstructActiveR(rs1Reg, dstReg, opActiveR);
    EXPECT_EQ(opActiveR.opCode, RT_STARS_COND_ISA_OP_CODE_STREAM);
    ConstructDeActiveR(rs1Reg, dstReg, opActiveR);
    EXPECT_EQ(opActiveR.opCode, RT_STARS_COND_ISA_OP_CODE_STREAM);
    RtStarsCondOpStreamGotoR opGotoR = {};
    ConstructGotoR(rs1Reg, dstReg, opGotoR);
    EXPECT_EQ(opGotoR.func3, RT_STARS_COND_ISA_STREAM_FUNC3_GOTO_R);

    rtStarsModelExeFuncCallPara_t funcCallPara = {};
    RtStarsModelExeScanSq scanSq = {};
    ConstrucModelExeScanSq(funcCallPara, scanSq);

    RtStarsModelExeCheckSqFsm checkSqFsm = {};
    ConstrucModelExeCheckSqFsm(funcCallPara, checkSqFsm);

    RtStarsModelExeCheckSqDisable checkSqDisable = {};
    ConstrucModelExeCheckSqDisable(funcCallPara, checkSqDisable);

    RtStarsModelExeCheckSqHeadTail checkSqHeadTail = {};
    ConstrucModelExeCheckSqHeadTail(funcCallPara, checkSqHeadTail);

    RtStarsModelExeDeactiveSq deactiveSq = {};
    ConstrucModelExeDeactiveSq(deactiveSq);

    RtStarsModelExeActiveSq activeHeadSq = {};
    ConstrucModelExeActiveHeadSq(funcCallPara, activeHeadSq);

    RtStarsModelExeExeErrInstr errInstr = {};
    ConstrucModelExeErrInstr(errInstr);

    RtStarsModelExeCheckSqErrInstr errInstr1 = {};
    ConstrucModelExeCheckSqDisableErrInstr(funcCallPara, errInstr1);

    ConstrucModelExeCheckSqHeadTailErrInstr(funcCallPara, errInstr1);

    RtStarsModelExeExeEndInstr endInstr = {};
    ConstrucModelExeEndInstrr(endInstr);

    RtStarsModelExeFuncCall funcCall = {};
    ConstrucModelExeFuncCall(funcCallPara, funcCall);

    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop0.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop1.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop2.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop3.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop4.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop5.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop6.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);

    funcCallPara.modelExecTimesAddr = 0x12345678ULL;
    ConstrucModelExeFuncCall(funcCallPara, funcCall);
    const RtStarsModelExeAddTimes& addTimes = funcCall.addModelExecTimes;
    EXPECT_EQ(addTimes.u.instrs.loadExecTimesAddr.opCode, RT_STARS_COND_ISA_OP_CODE_LOAD_IMM);
    EXPECT_EQ(addTimes.u.instrs.loadExecTimesAddr.func3, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
    EXPECT_EQ(addTimes.u.instrs.loadExecTimesAddr.rd, RT_STARS_COND_ISA_REGISTER_R2);
    EXPECT_EQ(addTimes.u.instrs.addi.opCode, RT_STARS_COND_ISA_OP_CODE_OP_IMM);
    EXPECT_EQ(addTimes.u.instrs.addi.func3, RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI);
    EXPECT_EQ(addTimes.u.instrs.addi.immd, 1U);
    EXPECT_EQ(addTimes.u.instrs.sd.opCode, RT_STARS_COND_ISA_OP_CODE_STORE);
    EXPECT_EQ(addTimes.u.instrs.sd.func3, RT_STARS_COND_ISA_STORE_FUNC3_SD);

    RtStarsLabelSwitchByIdxCheck labelSwitchByIdx = {};
    ConstructLabelSwitchByIdxCheckFc(0, 0, 0, labelSwitchByIdx);

    RtStarsSwitchDisableStreamI disableStream = {};
    ConstructSwitchDisableStreamFcI(rs1Reg, disableStream);
    rtStarsLabelSwitchByIndexFc_t labelSwitchByIdxFc = {};
    ConstructSwitchGetSqVirtualAddrFcI(rs1Reg, dstReg, 0, labelSwitchByIdxFc);

    RtStarsSwitchGetSqEnableI getSqEnable = {};
    ConstructSwitchGetSqEnableFcI(rs1Reg, dstReg, getSqEnable);

    RtStarsSwitchGetSqHeadAndTailI getSqheadAndTail = {};
    rtStarsLabelSwitchByIndexFcPara_t fcPara = {};
    ConstructSwitchGetSqHeadAndTailFcI(rs1Reg, dstReg, dstReg, getSqheadAndTail, fcPara);

    ConstructLabelSwitchByIndexFc(labelSwitchByIdxFc, fcPara, 0);
    RtStarsAddExecTimesFc fc = {};
    ConstructAddExecTimesFc(0, 0, fc);
    rtStarsStreamSwitchFc_t fc1 = {};
    rtStarsStreamSwitchFcPara_t fcPara1 = {};
    ConstructStreamSwitchFc(fc1, fcPara1);
}

TEST_F(TaskTestDavid, CaptureCondModelExecuteUsesEmbeddedJumpOffsets)
{
    const rtChipType_t originalChipType = InnerThreadLocalContainer::GetCurrentChipType();
    InnerThreadLocalContainer::SetCurrentChipType(CHIP_DAVID);
    rtStarsCaptureCondFcPara_t para = {};

    RtStarsCaptureIfCondFc ifFc = {};
    para.deltaOffset = offsetof(RtStarsCaptureIfCondFc, modelExe) / sizeof(uint32_t);
    ConstructCaptureIfCondFc(para, ifFc);
    uint64_t expectedOffset = para.deltaOffset + offsetof(RtStarsModelExeFuncCall, endInstr) / sizeof(uint32_t);
    EXPECT_EQ(ifFc.modelExe.scanSq.llwi3.immdLow, expectedOffset >> 4U);
    EXPECT_EQ(ifFc.modelExe.scanSq.bgeu.jumpInstrOffset, expectedOffset & 0xFU);

    RtStarsCaptureWhileCondFc whileFc = {};
    para.deltaOffset = offsetof(RtStarsCaptureWhileCondFc, modelExe) / sizeof(uint32_t);
    ConstructCaptureWhileCondFc(para, whileFc);
    expectedOffset = para.deltaOffset + offsetof(RtStarsModelExeFuncCall, endInstr) / sizeof(uint32_t);
    EXPECT_EQ(whileFc.modelExe.scanSq.llwi3.immdLow, expectedOffset >> 4U);
    EXPECT_EQ(whileFc.modelExe.scanSq.bgeu.jumpInstrOffset, expectedOffset & 0xFU);

    RtStarsCaptureSwitchCondFc switchFc = {};
    para.deltaOffset = offsetof(RtStarsCaptureSwitchCondFc, modelExe) / sizeof(uint32_t);
    ConstructCaptureSwitchCondFc(para, switchFc);
    expectedOffset = para.deltaOffset + offsetof(RtStarsModelExeFuncCall, endInstr) / sizeof(uint32_t);
    EXPECT_EQ(switchFc.modelExe.scanSq.llwi3.immdLow, expectedOffset >> 4U);
    EXPECT_EQ(switchFc.modelExe.scanSq.bgeu.jumpInstrOffset, expectedOffset & 0xFU);
    for (const auto* modelExe : {&ifFc.modelExe, &whileFc.modelExe, &switchFc.modelExe}) {
        EXPECT_EQ(modelExe->addModelExecTimes.u.nops.nop0.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
        EXPECT_EQ(modelExe->addModelExecTimes.u.nops.nop1.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
        EXPECT_EQ(modelExe->addModelExecTimes.u.nops.nop2.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
        EXPECT_EQ(modelExe->addModelExecTimes.u.nops.nop3.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
        EXPECT_EQ(modelExe->addModelExecTimes.u.nops.nop4.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
        EXPECT_EQ(modelExe->addModelExecTimes.u.nops.nop5.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
        EXPECT_EQ(modelExe->addModelExecTimes.u.nops.nop6.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
        EXPECT_EQ(modelExe->endInstr.nop.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    }
    InnerThreadLocalContainer::SetCurrentChipType(originalChipType);
}

TEST_F(TaskTestDavid, CondModelExecuteClearsReusedCounterAddress)
{
    rtStarsCaptureCondFcPara_t para = {};
    rtStarsModelExeFuncCallPara_t modelPara = {};
    modelPara.modelExecTimesAddr = 0x12345678ULL;

    TransParaToModelExecuteFuncCallPara(para, modelPara);

    EXPECT_TRUE(modelPara.isCondTaskModelExec);
    EXPECT_EQ(modelPara.modelExecTimesAddr, 0ULL);
    EXPECT_EQ(modelPara.endInstrDistance, offsetof(RtStarsModelExeFuncCall, endInstr));
}

TEST_F(TaskTestDavid, RootModelExecuteAddsExecTimesBeforeSqScan)
{
    Model model;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.u.modelExecuteTaskInfo.model = &model;
    rtStarsModelExeFuncCallPara_t para = {};
    MOCKER(AllocFuncCallMemForModelExecuteTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetStarsRegBaseAddr)
        .stubs()
        .will(returnValue(static_cast<uint64_t>(0x100000000ULL)));

    EXPECT_EQ(ConstructFuncCallParaForModelExecuteTask(&task, para), RT_ERROR_NONE);
    EXPECT_FALSE(para.isCondTaskModelExec);
    EXPECT_EQ(para.endInstrDistance, offsetof(RtStarsModelExeFuncCall, endInstr));
    EXPECT_EQ(offsetof(RtStarsModelExeFuncCall, addModelExecTimes), 0U);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, RootModelExecuteWritesDwqePiRefreshPrefix)
{
    const rtChipType_t originalChip = InnerThreadLocalContainer::GetCurrentChipType();
    InnerThreadLocalContainer::SetCurrentChipType(CHIP_DAVID);
    Model model;
    UbDwqePiInfo piInfos[2] = {};
    uint8_t hostInstr[2U * sizeof(DwqePiRefreshInstr) + sizeof(RtStarsModelExeFuncCall)] = {};
    model.SetDwqePiInfoDevice({&piInfos[0], &piInfos[1]});
    model.SetFuncCallHostMem(hostInstr);
    model.SetFunCallMemSize(sizeof(hostInstr));
    model.SetFuncCallInstrSize(sizeof(hostInstr));
    model.SetFuncCallSvmMem(RtPtrToValue(hostInstr));
    model.SetFirstExecute(true);
    const ScopeGuard restore([&]() {
        GlobalMockObject::reset();
        InnerThreadLocalContainer::SetCurrentChipType(originalChip);
        model.SetDwqePiInfoDevice({});
        model.SetFuncCallHostMem(nullptr);
        model.SetFuncCallSvmMem(0ULL);
    });
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.u.modelExecuteTaskInfo.model = &model;
    MOCKER(AllocFuncCallMemForModelExecuteTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetStarsRegBaseAddr)
        .stubs()
        .will(returnValue(static_cast<uint64_t>(0x100000000ULL)));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemAdvise).stubs().will(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(PrepareSqeInfoForModelExecuteTask(&task), RT_ERROR_NONE);
    EXPECT_FALSE(model.GetFirstExecute());
    DwqePiRefreshInstr expected = {};
    ConstructDwqePiRefreshInstr(RtPtrToValue(&piInfos[1]), expected, sizeof(DwqePiRefreshInstr) / sizeof(uint32_t));
    EXPECT_EQ(std::memcmp(hostInstr + sizeof(DwqePiRefreshInstr), &expected, sizeof(expected)), 0);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, CondIsaConstructFuncSwitchByCurrentChipType)
{
    const rtChipType_t originalChipType = InnerThreadLocalContainer::GetCurrentChipType();
    constexpr uint32_t registerMaskV100 = 0x7U;
    constexpr uint32_t registerMaskV200 = 0xFU;
    constexpr uint32_t rdOffset = 7U;
    constexpr uint32_t func3Offset = 12U;
    constexpr uint32_t rs1Offset = 15U;
    constexpr uint32_t rs1Value = 10U;
    constexpr uint32_t dstValue = 9U;
    constexpr uint32_t defaultWord = RT_STARS_COND_ISA_OP_CODE_STREAM | ((dstValue & registerMaskV100) << rdOffset) |
                                     (RT_STARS_COND_ISA_STREAM_FUNC3_ACTIVE_R << func3Offset) |
                                     ((rs1Value & registerMaskV100) << rs1Offset);
    constexpr uint32_t cloudV5Word = RT_STARS_COND_ISA_OP_CODE_STREAM | ((dstValue & registerMaskV200) << rdOffset) |
                                     (RT_STARS_COND_ISA_STREAM_FUNC3_ACTIVE_R << func3Offset) |
                                     ((rs1Value & registerMaskV200) << rs1Offset);
    const auto rs1Reg = static_cast<rtStarsCondIsaRegister_t>(rs1Value);
    const auto dstReg = static_cast<rtStarsCondIsaRegister_t>(dstValue);

    InnerThreadLocalContainer::SetCurrentChipType(CHIP_DAVID);
    RtStarsCondOpStreamActiveR defaultOp = {};
    ConstructActiveR(rs1Reg, dstReg, defaultOp);
    EXPECT_EQ(GetCondIsaWord(defaultOp), defaultWord);

    InnerThreadLocalContainer::SetCurrentChipType(CHIP_CLOUD_V5);
    RtStarsCondOpStreamActiveR cloudV5Op = {};
    ConstructActiveR(rs1Reg, dstReg, cloudV5Op);
    EXPECT_EQ(GetCondIsaWord(cloudV5Op), cloudV5Word);
    InnerThreadLocalContainer::SetCurrentChipType(originalChipType);
}

TEST_F(TaskTestDavid, CondIsaDefaultTaskFuncsUseNullFallback)
{
    const rtChipType_t originalChipType = InnerThreadLocalContainer::GetCurrentChipType();
    InnerThreadLocalContainer::SetCurrentChipType(CHIP_DAVID);

    EXPECT_EQ(GetCurrentCondIsaTaskFuncs(), nullptr);

    InnerThreadLocalContainer::SetCurrentChipType(originalChipType);
}

TEST_F(TaskTestDavid, CondIsaConstructRejectsInvalidCurrentChipType)
{
    constexpr uint32_t initialWord = 0x5A5A5A5AU;
    const rtChipType_t originalChipType = InnerThreadLocalContainer::GetCurrentChipType();
    InnerThreadLocalContainer::SetCurrentChipType(CHIP_END);
    RtStarsCondOpNop nop = {};
    static_assert(sizeof(nop) == sizeof(initialWord), "Unexpected Cond ISA NOP size");
    std::memcpy(&nop, &initialWord, sizeof(initialWord));

    ConstructNop(nop);

    uint32_t actualWord = 0U;
    std::memcpy(&actualWord, &nop, sizeof(actualWord));
    EXPECT_EQ(actualWord, initialWord);
    InnerThreadLocalContainer::SetCurrentChipType(originalChipType);
}

TEST_F(TaskTestDavid, CondIsaConstructChipTypeIsThreadLocal)
{
    constexpr uint32_t registerMaskV100 = 0x7U;
    constexpr uint32_t registerMaskV200 = 0xFU;
    constexpr uint32_t rdOffset = 7U;
    constexpr uint32_t func3Offset = 12U;
    constexpr uint32_t rs1Offset = 15U;
    constexpr uint32_t rs1Value = 10U;
    constexpr uint32_t dstValue = 9U;
    constexpr uint32_t loopCount = 1000U;
    constexpr uint32_t defaultWord = RT_STARS_COND_ISA_OP_CODE_STREAM | ((dstValue & registerMaskV100) << rdOffset) |
                                     (RT_STARS_COND_ISA_STREAM_FUNC3_ACTIVE_R << func3Offset) |
                                     ((rs1Value & registerMaskV100) << rs1Offset);
    constexpr uint32_t cloudV5Word = RT_STARS_COND_ISA_OP_CODE_STREAM | ((dstValue & registerMaskV200) << rdOffset) |
                                     (RT_STARS_COND_ISA_STREAM_FUNC3_ACTIVE_R << func3Offset) |
                                     ((rs1Value & registerMaskV200) << rs1Offset);
    const auto rs1Reg = static_cast<rtStarsCondIsaRegister_t>(rs1Value);
    const auto dstReg = static_cast<rtStarsCondIsaRegister_t>(dstValue);
    std::atomic<uint32_t> readyCount{0U};
    std::atomic<bool> start{false};
    bool defaultResult = true;
    bool cloudV5Result = true;

    const auto constructAndCheck = [&](const rtChipType_t chipType, const uint32_t expectedWord, bool& result) {
        InnerThreadLocalContainer::SetCurrentChipType(chipType);
        readyCount.fetch_add(1U, std::memory_order_release);
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (uint32_t i = 0U; i < loopCount; ++i) {
            RtStarsCondOpStreamActiveR op = {};
            ConstructActiveR(rs1Reg, dstReg, op);
            if (GetCondIsaWord(op) != expectedWord) {
                result = false;
                break;
            }
        }
    };

    std::thread defaultThread(constructAndCheck, CHIP_DAVID, defaultWord, std::ref(defaultResult));
    std::thread cloudV5Thread(constructAndCheck, CHIP_CLOUD_V5, cloudV5Word, std::ref(cloudV5Result));
    while (readyCount.load(std::memory_order_acquire) != 2U) {
        std::this_thread::yield();
    }
    start.store(true, std::memory_order_release);
    defaultThread.join();
    cloudV5Thread.join();

    EXPECT_TRUE(defaultResult);
    EXPECT_TRUE(cloudV5Result);
}

TEST_F(TaskTestDavid, Test_CheckTaskCanSend)
{
    rtStream_t stream;
    rtError_t ret = RT_ERROR_NONE;
    ret = rtStreamCreate(&stream, 0);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    TaskResManage* oldTaskResMang = stm->taskResMang_;
    stm->taskResMang_ = nullptr;
    ret = CheckTaskCanSend(stm);
    EXPECT_EQ(ret, RT_ERROR_STREAM_INVALID);
    stm->taskResMang_ = oldTaskResMang;
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, device_error_proc_ringbuffer_create_stop_on_david)
{
    DeviceErrorProc* errorProc = new DeviceErrorProc(device_);
    void* memBase = (void*)100;
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = errorProc->CreateDeviceRingBufferAndSendTask();
    EXPECT_EQ(error, RT_ERROR_NONE);

    errorProc->deviceRingBufferAddr_ = (void*)0xffff;
    MOCKER_CPP(&DeviceErrorProc::ProcRingBufferTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemFree)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    error = errorProc->SendTaskToStopUseRingBuffer();
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = errorProc->DestroyDeviceRingBuffer();
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* primaryStm = stream_->Device_()->PrimaryStream_();
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(primaryStm->taskResMang_));
    taskResMang->ResetTaskRes();

    delete errorProc;
}

TEST_F(TaskTestDavid, proc_cq_report_exception_timeout)
{
    TaskInfo reportTask = {};
    InitByStream(&reportTask, stream_);
    rtCqReport_t report = {0};
    report.sqeType = RT_STARS_SQE_TYPE_PLACE_HOLDER;
    report.errorType = RT_STARS_CQE_ERR_TYPE_SW_STATUS;
    report.errorCode = TS_ERROR_TASK_TIMEOUT;
    ProcCqReportException(device_, report, &reportTask, 0U);
    EXPECT_EQ(reportTask.type, 0);
}

TEST_F(TaskTestDavid, TaskIdCamelbackNaming)
{
    // error msg, need check
    std::string actual_string = std::string(TaskIdCamelbackNaming());
    EXPECT_EQ("taskPos", actual_string);
}

TEST_F(TaskTestDavid, SetStarsResultForDavinciTask)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_KERNEL_AIVEC;
    task.errorCode = 0;
    rtCqReport_t logicCq;
    logicCq.errorType = RT_STARS_EXIST_ERROR;
    logicCq.errorCode = AE_STATUS_SILENT_FAULT;
    StarsV2SetStarsResultForDavinciTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_VECTOR_CORE_EXCEPTION);
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    StarsV2SetStarsResultForDavinciTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_AICPU_EXCEPTION);
}

extern int32_t faultEventFlag;
TEST_F(TaskTestDavid, SetStarsResultForHcclUbDdrcDavinciTask)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtStream_t newStream;
    auto ret = rtStreamCreate(&newStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(newStream);

    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.stream = stream;
    rtCqReport_t logicCq = {};
    logicCq.errorCode = AE_STATUS_TASK_ABORT;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);

    taskInfo.stream->Device_()->SetDeviceRas(true);
    logicCq.errorCode = static_cast<uint32_t>(AICPU_HCCL_OP_UB_DDRC_FAILED) << RT_AICPU_ERROR_CODE_BIT_MOVE;
    faultEventFlag = 2;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_LOCAL_MEM_ERROR);

    taskInfo.stream->Device_()->SetDeviceRas(true);
    logicCq.errorCode = static_cast<uint32_t>(AICPU_HCCL_OP_UB_DDRC_FAILED) << RT_AICPU_ERROR_CODE_BIT_MOVE;
    faultEventFlag = 3;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_LOCAL_MEM_ERROR);

    taskInfo.stream->Device_()->SetDeviceRas(true);
    logicCq.errorCode = static_cast<uint32_t>(AICPU_HCCL_OP_UB_DDRC_FAILED) << RT_AICPU_ERROR_CODE_BIT_MOVE;
    faultEventFlag = 7;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_LOCAL_MEM_ERROR);

    taskInfo.stream->Device_()->SetDeviceRas(true);
    logicCq.errorCode = static_cast<uint32_t>(AICPU_HCCL_OP_UB_DDRC_FAILED) << RT_AICPU_ERROR_CODE_BIT_MOVE;
    faultEventFlag = 9;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_AICPU_EXCEPTION);

    taskInfo.stream->Device_()->SetDeviceRas(false);
    logicCq.errorCode = static_cast<uint32_t>(AICPU_HCCL_OP_UB_DDRC_FAILED) << RT_AICPU_ERROR_CODE_BIT_MOVE;
    faultEventFlag = 0;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_AICPU_EXCEPTION);

    ret = rtStreamDestroy(newStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

extern int32_t faultEventFlag;
TEST_F(TaskTestDavid, SetStarsResultForHcclUbPoisonDavinciTask)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtStream_t newStream;
    auto ret = rtStreamCreate(&newStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(newStream);

    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.stream = stream;
    rtCqReport_t logicCq = {};
    taskInfo.stream->Device_()->SetDeviceRas(false);
    logicCq.errorCode = static_cast<uint32_t>(AICPU_HCCL_OP_UB_POISON_FAILED) << RT_AICPU_ERROR_CODE_BIT_MOVE;
    faultEventFlag = 7;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_REMOTE_MEM_ERROR);
    faultEventFlag = 0;

    ret = rtStreamDestroy(newStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, SetStarsResultForHcclLinkDavinciTask)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtStream_t newStream;
    auto ret = rtStreamCreate(&newStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(newStream);

    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.stream = stream;
    rtCqReport_t logicCq = {};
    taskInfo.stream->Device_()->SetDeviceRas(false);
    logicCq.errorCode = static_cast<uint32_t>(AICPU_HCCL_OP_UB_LINK_FAILED) << RT_AICPU_ERROR_CODE_BIT_MOVE;
    faultEventFlag = 0;
    StarsV2SetStarsResultForDavinciTask(&taskInfo, logicCq);
    EXPECT_EQ(taskInfo.errorCode, TS_ERROR_LINK_ERROR);

    ret = rtStreamDestroy(newStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TaskGroupCheck)
{
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    bool isSupport = TaskTypeIsSupportTaskGroup(&task);
    EXPECT_EQ(isSupport, true);
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    isSupport = TaskTypeIsSupportTaskGroup(&task);
    EXPECT_EQ(isSupport, false);
    task.type = TS_TASK_TYPE_FUSION_KERNEL;
    task.u.fusionKernelTask.sqeSubType = 4U; // 仅有aic任务
    isSupport = TaskTypeIsSupportTaskGroup(&task);
    EXPECT_EQ(isSupport, true);
    task.u.fusionKernelTask.sqeSubType = 6U; // aic+aicpu
    isSupport = TaskTypeIsSupportTaskGroup(&task);
    EXPECT_EQ(isSupport, true);
    task.u.fusionKernelTask.sqeSubType = 10U; // aicpu+ccu
    isSupport = TaskTypeIsSupportTaskGroup(&task);
    EXPECT_EQ(isSupport, false);
}

TEST_F(TaskTestDavid, UpdateTaskKernelTypeGet)
{
    uint8_t kernelType = 0;
    GetAicAivTypeForFusion(NO_MIX, RT_KERNEL_ATTR_TYPE_VECTOR, kernelType);
    EXPECT_EQ(kernelType, 1);
    GetAicAivTypeForFusion(NO_MIX, RT_KERNEL_ATTR_TYPE_AICORE, kernelType);
    EXPECT_EQ(kernelType, 0);
    GetAicAivTypeForFusion(MIX_AIC, RT_KERNEL_ATTR_TYPE_AICORE, kernelType);
    EXPECT_EQ(kernelType, 0);
    GetAicAivTypeForFusion(MIX_AIC_AIV_MAIN_AIC, RT_KERNEL_ATTR_TYPE_AICORE, kernelType);
    EXPECT_EQ(kernelType, 0);
    GetAicAivTypeForFusion(MIX_AIV, RT_KERNEL_ATTR_TYPE_AICORE, kernelType);
    EXPECT_EQ(kernelType, 1);
}

TEST_F(TaskTestDavid, SubmitUpdateDavidKernelTask)
{
    rtStream_t stream = 0;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    TaskInfo* pTask = nullptr;
    uint32_t pos = UINT32_MAX;
    TaskResManageDavid* taskResMng = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));
    error = taskResMng->AllocTaskInfoAndPos(2U, pos, &pTask);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtFunsionTaskInfo_t fusionInfo = {};
    fusionInfo.subTaskNum = 0;
    pTask->stream = rt_ut::UnwrapOrNull<Stream>(stream);
    pTask->u.fusionKernelTask.sqeLen = 2U;
    pTask->u.fusionKernelTask.fusionKernelInfo = static_cast<void*>(&fusionInfo);
    pTask->type = TS_TASK_TYPE_FUSION_KERNEL;

    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcpyAsyncTaskCommonInit).stubs().will(returnValue(RT_ERROR_NONE));
    error = UpdateDavidKernelTaskSubmit(pTask, rt_ut::UnwrapOrNull<Stream>(stream), 2U);
    EXPECT_EQ(error, RT_ERROR_NONE);

    taskResMng->ResetTaskRes();
    taskResMng->ReleaseTaskResource(rt_ut::UnwrapOrNull<Stream>(stream));

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, SubmitUpdateDavidKernelTaskSendFailFreesHostMemoryOnce)
{
    RefreshTaskFuncPointer(CHIP_DAVID);
    ASSERT_EQ(g_taskUnInitFunc[TS_TASK_TYPE_MEMCPY], &StarsV2MemcpyAsyncTaskUnInit);
    rtStream_t stream = 0;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    TaskResManageDavid* const taskResMng = static_cast<TaskResManageDavid*>(stm->taskResMang_);
    TaskInfo* updateTask = nullptr;
    uint32_t pos = UINT32_MAX;
    error = taskResMng->AllocTaskInfoAndPos(2U, pos, &updateTask);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtFunsionTaskInfo_t fusionInfo = {};
    updateTask->stream = stm;
    updateTask->u.fusionKernelTask.sqeLen = 2U;
    updateTask->u.fusionKernelTask.fusionKernelInfo = static_cast<void*>(&fusionInfo);
    updateTask->type = TS_TASK_TYPE_FUSION_KERNEL;

    uint8_t hostMemory[256U] = {};
    void* hostAddr = hostMemory;
    Driver* const driver = stm->Device_()->Driver_();
    g_hostMemFreeCount = 0U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc)
        .stubs()
        .with(outBoundP(&hostAddr, sizeof(hostAddr)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(invoke(MemCopySyncCopyStub));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).stubs().will(invoke(CountHostMemFree));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    error = UpdateDavidKernelTaskSubmit(updateTask, stm, 2U);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    EXPECT_EQ(g_hostMemFreeCount, 1U);

    taskResMng->ResetTaskRes();
    taskResMng->ReleaseTaskResource(stm);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, test_recycle_thread_do_for_david_non_null_device)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);

    RecycleThreadDoForStarsV2(dev);

    EXPECT_NO_THROW(RecycleThreadDoForStarsV2(dev));
}

TEST_F(TaskTestDavid, TestNonSeparateSendAndRecycleCase)
{
    rtStream_t stream;
    rtError_t ret = RT_ERROR_NONE;
    ret = rtStreamCreate(&stream, 0);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(false));
}

TEST_F(TaskTestDavid, TestSeparateSendAndRecycleSuccess)
{
    rtStream_t stream;
    Stream* stm;
    Device* dev;
    rtError_t ret;

    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stream);
    dev = stm->Device_();

    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    MOCKER(SyncTaskForSeparateSendAndRecycle).stubs().will(returnValue(RT_ERROR_NONE));
    ret = SubmitTaskPostProc(stm, 0, true, 100);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestSeparateSendAndRecycleSuccess3)
{
    rtStream_t stream;
    Stream* stm;
    Device* dev;
    rtError_t ret;

    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stream);
    dev = stm->Device_();

    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    MOCKER(SyncTaskForSeparateSendAndRecycle).stubs().will(returnValue(RT_ERROR_NONE));
    ret = SubmitTaskPostProc(stm, 0, true, 100);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, TestSyncTaskSuccess)
{
    rtStream_t stream;
    Stream* stm;
    Device* dev;
    rtError_t ret;

    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stm = rt_ut::UnwrapOrNull<Stream>(stream);
    dev = stm->Device_();

    bool isNeedStreamSync = true;
    bool isSeparate = stm->IsSeparateSendAndRecycle();
    isSeparate = true;

    MOCKER(SyncTask).stubs().will(returnValue(RT_ERROR_NONE));
    ret = SubmitTaskPostProc(stm, 0, true, 100);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, SyncTaskCheckResultSkipWhenTaskResMangIsNull)
{
    rtStream_t stream = 0;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard streamGuard([&stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);

    // 临时置空管理器并模拟超时，验证局部判空保护。
    TaskResManage* const savedTaskResMang = stm->taskResMang_;
    ScopeGuard taskResGuard([stm, savedTaskResMang]() { stm->taskResMang_ = savedTaskResMang; });
    stm->taskResMang_ = nullptr;

    MOCKER(SyncTask).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    EXPECT_EQ(SubmitTaskPostProc(stm, 0, true, 1), RT_ERROR_STREAM_SYNC_TIMEOUT);
}

TEST_F(TaskTestDavid, StarsGetMaxTryCountZeroWhenTaskResMangIsNull)
{
    rtStream_t stream = 0;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard streamGuard([&stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);

    // 空管理器流的 pendingNum 为 0，StarsWaitForTask 会提前返回，不会进入 record 任务的同步超时路径。
    TaskResManage* const savedTaskResMang = stm->taskResMang_;
    ScopeGuard taskResGuard([stm, savedTaskResMang]() { stm->taskResMang_ = savedTaskResMang; });
    stm->taskResMang_ = nullptr;

    EXPECT_EQ(stm->GetPendingNum(), 0U);
#ifdef CFG_DEV_PLATFORM_PC
    // PC/仿真构建走固定阈值分支；空管理器流 maxTryCount==0 的守卫仅在非 PC 构建生效。
    EXPECT_EQ(stm->StarsGetMaxTryCount(), static_cast<rtError_t>(RT_QUERY_TIMES_THRESHOLD_STARS));
#else
    EXPECT_EQ(stm->StarsGetMaxTryCount(), RT_ERROR_NONE);
#endif
}

TEST_F(TaskTestDavid, SyncTaskCheckResultClearsOnlyTargetTaskOnTimeout)
{
    rtStream_t stream = 0;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard streamGuard([&stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    TaskResManageDavid* const taskResMng = static_cast<TaskResManageDavid*>(stm->taskResMang_);
    ASSERT_NE(taskResMng, nullptr);
    ScopeGuard taskResGuard([taskResMng]() { taskResMng->ResetTaskRes(); });

    TaskInfo* firstTask = nullptr;
    uint32_t firstPos = UINT32_MAX;
    ASSERT_EQ(taskResMng->AllocTaskInfoAndPos(1U, firstPos, &firstTask), RT_ERROR_NONE);
    ASSERT_NE(firstTask, nullptr);

    TaskInfo* secondTask = nullptr;
    uint32_t secondPos = UINT32_MAX;
    ASSERT_EQ(taskResMng->AllocTaskInfoAndPos(1U, secondPos, &secondTask), RT_ERROR_NONE);
    ASSERT_NE(secondTask, nullptr);
    ASSERT_NE(firstPos, secondPos);
    firstTask->isCqeNeedConcern = true;
    secondTask->isCqeNeedConcern = true;

    MOCKER(SyncTask).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    EXPECT_EQ(SubmitTaskPostProc(stm, secondPos, true, 1), RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_FALSE(secondTask->isCqeNeedConcern);
    EXPECT_TRUE(firstTask->isCqeNeedConcern);
}

TEST_F(TaskTestDavid, SyncTaskCheckResultSkipWhenErrorIsNotTimeout)
{
    rtStream_t stream = 0;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard streamGuard([&stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    Stream* const stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    TaskResManageDavid* const taskResMng = static_cast<TaskResManageDavid*>(stm->taskResMang_);
    ASSERT_NE(taskResMng, nullptr);
    ScopeGuard taskResGuard([taskResMng]() { taskResMng->ResetTaskRes(); });

    TaskInfo* task = nullptr;
    uint32_t pos = UINT32_MAX;
    ASSERT_EQ(taskResMng->AllocTaskInfoAndPos(1U, pos, &task), RT_ERROR_NONE);
    ASSERT_NE(task, nullptr);
    task->isCqeNeedConcern = true;

    // 非超时错误直接返回，不查询任务，也不清理标志。
    MOCKER(SyncTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(SubmitTaskPostProc(stm, pos, true, 1), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(task->isCqeNeedConcern);
}

TEST_F(TaskTestDavid, TestAllocAutoSplitTaskInfo)
{
    TaskInfo* taskInfo = nullptr;
    Device* dev;

    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    MOCKER_CPP(&Runtime::AllocTaskSn).stubs().will(ignoreReturnValue());

    Stream* realStream = stream_;
    ASSERT_NE(realStream, nullptr);
    AutoSplitSqContext* autoSplitCtx = new (std::nothrow) AutoSplitSqContext();
    ASSERT_NE(autoSplitCtx, nullptr);
    realStream->SetAutoSplitSq(true);
    realStream->SetAutoSplitCtx(autoSplitCtx);

    rtError_t error = RT_ERROR_NONE;
    taskInfo = realStream->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error, 1U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    realStream->SetAutoSplitCtx(nullptr);
    realStream->SetAutoSplitSq(false);
    delete autoSplitCtx;
}

TEST_F(TaskTestDavid, NonblockingHostFuncSubscribesAutoSplitTaskStream)
{
    Runtime* const runtime = Runtime::Instance();
    Stream* const master = runtime->CurrentContext()->DefaultStream_();
    Stream* const slave = stream_;
    ASSERT_NE(master, slave);
    AutoSplitSqContext masterCtx{};
    AutoSplitSqContext slaveCtx{};
    masterCtx.curStreamSqeCount = HOST_SQ_MAX_COUNT - 1U;
    master->SetAutoSplitCtx(&masterCtx);
    slave->SetAutoSplitCtx(&slaveCtx);
    master->SetAutoSplitSq(true);
    const ScopeGuard restoreSplit([master, slave]() {
        master->SetAutoSplitSq(false);
        master->SetAutoSplitCtx(nullptr);
        slave->SetAutoSplitCtx(nullptr);
    });

    Stream* createdSlave = slave;
    MOCKER_CPP(&Context::CreateAutoSplitSlaveStream)
        .expects(once())
        .with(eq(master), outBoundP(&createdSlave))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(CondStreamActive)
        .expects(once())
        .with(eq(static_cast<const Stream*>(slave)), eq(master), mockcpp::any(), eq(true))
        .will(returnValue(RT_ERROR_NONE));
    TaskInfo task{};
    MOCKER_CPP(&TaskFactory::Alloc)
        .expects(once())
        .with(eq(slave), eq(TS_TASK_TYPE_RESERVED), mockcpp::any())
        .will(returnValue(&task));
    MOCKER(DavidSendTask).expects(once()).with(eq(&task), eq(slave)).will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    constexpr uint64_t threadId = 42U;
    ASSERT_EQ(CallbackLaunchForDavidNoBlock([](void*) {}, nullptr, master, threadId), RT_ERROR_NONE);
    const ScopeGuard unsubscribe([runtime, slave]() { (void)runtime->UnSubscribeReport(slave); });
    ASSERT_EQ(masterCtx.slaveStreams.size(), 1U);
    EXPECT_EQ(masterCtx.slaveStreams.front(), slave);
    EXPECT_EQ(slaveCtx.curStreamSqeCount, 1U);
    EXPECT_EQ(task.stream, slave);
    uint32_t cqId = 0U;
    uint32_t groupId = 0U;
    ASSERT_EQ(runtime->GetCqIdByStreamId(device_->Id_(), slave->Id_(), &cqId), RT_ERROR_NONE);
    ASSERT_EQ(runtime->GetGroupIdByStreamId(device_->Id_(), slave->Id_(), &groupId), RT_ERROR_NONE);
    rtDavidSqe_t sqe{};
    ConstructDavidSqeForCallbackLaunchTask(&task, &sqe, TaskSqeInfo{});
    EXPECT_EQ(static_cast<uint32_t>(sqe.phSqe.u.callBackInfo.cbCqId), cqId);
    EXPECT_EQ(static_cast<uint32_t>(sqe.phSqe.u.callBackInfo.cbGroupId), groupId);
    EXPECT_EQ(static_cast<int32_t>(sqe.phSqe.u.callBackInfo.streamId), slave->Id_());
    EXPECT_FALSE(sqe.phSqe.u.callBackInfo.isBlock);
}

TEST_F(TaskTestDavid, NonblockingAutoSplitCallbackReusesConcurrentSubscription)
{
    Runtime* const runtime = Runtime::Instance();
    Stream* const master = runtime->CurrentContext()->DefaultStream_();
    Stream* const slave = stream_;
    constexpr uint64_t threadId = 42U;
    Notify* existing = nullptr;
    ASSERT_EQ(runtime->ApiImpl_()->NotifyCreate(static_cast<int32_t>(device_->Id_()), &existing), RT_ERROR_NONE);
    ASSERT_EQ(runtime->SubscribeCallback(threadId, slave, existing), RT_ERROR_NONE);
    const ScopeGuard unsubscribe([runtime, slave]() { (void)runtime->UnSubscribeReport(slave); });

    master->SetAutoSplitSq(true);
    const ScopeGuard restoreSplit([master]() { master->SetAutoSplitSq(false); });
    TaskInfo task{};
    task.stream = slave;
    TaskInfo* allocated = &task;
    MOCKER(AllocAutoSplitTaskInfo)
        .stubs()
        .with(outBoundP(&allocated), eq(master), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    // Model a stale check: another caller registered the slave before the insert.
    MOCKER_CPP(&Runtime::JudgeNeedSubscribe)
        .expects(once())
        .with(eq(threadId), eq(slave), eq(device_->Id_()))
        .will(returnValue(true));
    MOCKER(DavidSendTask).expects(once()).with(eq(&task), eq(slave)).will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(CallbackLaunchForDavidNoBlock([](void*) {}, nullptr, master, threadId), RT_ERROR_NONE);
    Notify* reused = nullptr;
    ASSERT_EQ(runtime->GetNotifyByStreamId(device_->Id_(), slave->Id_(), &reused), RT_ERROR_NONE);
    EXPECT_EQ(reused, existing);
}

TEST_F(TaskTestDavid, TestAllocAutoSplitTaskInfo2)
{
    TaskInfo* taskInfo = nullptr;
    Device* dev;

    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    MOCKER_CPP(&Runtime::AllocTaskSn).stubs().will(ignoreReturnValue());

    Stream* realStream = stream_;
    ASSERT_NE(realStream, nullptr);
    AutoSplitSqContext* autoSplitCtx = new (std::nothrow) AutoSplitSqContext();
    ASSERT_NE(autoSplitCtx, nullptr);
    realStream->SetAutoSplitSq(true);
    realStream->SetAutoSplitCtx(autoSplitCtx);

    rtError_t error = RT_ERROR_NONE;
    taskInfo = realStream->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error, 3270U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    realStream->SetAutoSplitCtx(nullptr);
    realStream->SetAutoSplitSq(false);
    delete autoSplitCtx;
}

TEST_F(TaskTestDavid, TestTaskInfoAllocationWithQueueFull)
{
    TaskInfo taskInfoMem = {};
    TaskInfo* mockTask = &taskInfoMem;
    rtStream_t stream;
    Stream* stm;
    Device* dev;
    rtError_t ret;

    ret = rtStreamCreate(&stream, 0);
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));
    MOCKER_CPP(&TaskResManageDavid::AllocTaskInfoAndPos)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&mockTask), mockcpp::any())
        .will(returnValue(RT_ERROR_TASKRES_QUEUE_FULL))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    MOCKER_CPP(&Runtime::AllocTaskSn).stubs().will(ignoreReturnValue());

    uint32_t sqeNum = 1;
    rtError_t error = RT_ERROR_NONE;
    TaskInfo* taskInfo = rt_ut::UnwrapOrNull<Stream>(stream)->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error, sqeNum);
    EXPECT_EQ(error, RT_ERROR_NONE);

    taskResMang->ReleaseTaskResource(rt_ut::UnwrapOrNull<Stream>(stream));
    rtStreamDestroy(stream);
}

TEST_F(TaskTestDavid, TestTaskInfoAllocationWithQueueFull2)
{
    TaskInfo taskInfoMem = {};
    TaskInfo* mockTask = &taskInfoMem;
    rtStream_t stream;
    Stream* stm;
    Device* dev;
    rtError_t ret;

    ret = rtStreamCreate(&stream, 0);
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(rt_ut::UnwrapOrNull<Stream>(stream)->taskResMang_));
    MOCKER_CPP(&TaskResManageDavid::AllocTaskInfoAndPos)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&mockTask), mockcpp::any())
        .will(returnValue(RT_ERROR_TASKRES_QUEUE_FULL))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(false));
    MOCKER_CPP(&Runtime::AllocTaskSn).stubs().will(ignoreReturnValue());

    uint32_t sqeNum = 1;
    rtError_t error = RT_ERROR_NONE;
    TaskInfo* taskInfo = rt_ut::UnwrapOrNull<Stream>(stream)->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error, sqeNum);
    EXPECT_EQ(error, RT_ERROR_NONE);

    taskResMang->ReleaseTaskResource(rt_ut::UnwrapOrNull<Stream>(stream));
    rtStreamDestroy(stream);
}

TEST_F(TaskTestDavid, PersistentStreamReportsFullTaskResourceQueue)
{
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT), ACL_RT_SUCCESS);
    Stream* const realStream = rt_ut::UnwrapOrNull<Stream>(stream);
    rtError_t error = RT_ERROR_NONE;
    MOCKER_CPP(&TaskResManageDavid::AllocTaskInfoAndPos).expects(once()).will(returnValue(RT_ERROR_TASKRES_QUEUE_FULL));

    EXPECT_EQ(AllocNonCaptureTask(realStream, nullptr, TS_TASK_TYPE_RESERVED, error, 1U), nullptr);
    EXPECT_EQ(error, RT_ERROR_STREAM_FULL);
    EXPECT_EQ(rtStreamDestroy(stream), ACL_RT_SUCCESS);
}

TEST_F(TaskTestDavid, CaptureModeExecute)
{
    rtStream_t stream1;
    rtStream_t stream2;
    rtStream_t streamExe;
    rtModel_t model1;

    NpuDriver* rawDrv = new NpuDriver();
    rtPointerAttributes_t rtAttributes;
    rtAttributes.deviceID = 0;
    rtAttributes.memoryType = RT_MEMORY_TYPE_DEVICE;
    rtAttributes.locationType = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::PointerGetAttributes)
        .stubs()
        .with(outBoundP(&rtAttributes, sizeof(rtAttributes)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    rtError_t error = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport).stubs().will(returnValue(true));

    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    error = rtStreamGetCaptureInfo(stream1, &status, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamAddToModel(stream2, model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::SqSwitchStreamBatch).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::StreamTaskFill).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Model::BindSqPerStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Model::UnBindSqPerStream).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::ConfigLogicSqTail).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(rt_ut::UnwrapOrNull<Stream>(stream1), &Stream::Synchronize)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rt_ut::UnwrapOrNull<Stream>(stream2), &Stream::Synchronize)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    CaptureModel* captureMdl1 = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model1));
    captureMdl1->CaptureModelExecuteFinish(RT_ERROR_NONE);
    uint32_t releaseSqNum = 0U;
    uint32_t releaseNtyNum = 0;
    captureMdl1->ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum);
    EXPECT_EQ(captureMdl1->BuildSqCq(rt_ut::UnwrapOrNull<Stream>(streamExe)), RT_ERROR_INVALID_VALUE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(TaskTestDavid, AllocCaptureTask)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t streamExe;
    rtModel_t model1;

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

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport).stubs().will(returnValue(true));

    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    error = rtStreamGetCaptureInfo(stream1, &status, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TaskInfo* taskInfo = nullptr;
    error = RT_ERROR_NONE;
    taskInfo = rt_ut::UnwrapOrNull<Stream>(stream1)->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error, 1U);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (void)dev->GetTaskFactory()->Recycle(taskInfo);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(TaskTestDavid, AllocCaptureStreamNotify)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t streamExe;
    rtModel_t model1;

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

    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport).stubs().will(returnValue(true));

    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

    error = rtStreamBeginCapture(stream1, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStreamCaptureStatus status;
    error = rtStreamGetCaptureInfo(stream1, &status, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* captureStream = (rt_ut::UnwrapOrNull<Stream>(stream1))->GetCaptureStream();
    TaskInfo* taskInfo2 = nullptr;
    error = RT_ERROR_NONE;
    taskInfo2 = static_cast<Stream*>(captureStream)->AllocTask(nullptr, TS_TASK_TYPE_RESERVED, error, 1U);
    EXPECT_NE(taskInfo2, nullptr);
    (void)dev->GetTaskFactory()->Recycle(taskInfo2);

    error = rtStreamEndCapture(stream1, &model1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(TaskTestDavid, StreamSetupTryAlloc)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const device = curCtx->Device_();
    EXPECT_EQ(device != nullptr, true);

    MOCKER_CPP(&StreamSqCqManage::AllocDavidStreamSqCq).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    rtStream_t stream;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_RESOURCE_ALLOC_FAIL);

    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();
    uint32_t allcocNum = 1U;
    rtDeviceSqCqInfo_t sqCqList = {};
    deviceSqCqPool->PreAllocSqCq();

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_RESOURCE_ALLOC_FAIL);

    error = deviceSqCqPool->GetSqCqPoolFreeResNum();
    EXPECT_EQ(error, 0U);
}

TEST_F(TaskTestDavid, rtCacheLastTaskExtendInfo_debug_json_success_950)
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

    TaskInfo task = BuildDebugJsonAicpuTask(stm);

    const char extendInfo[] = "{\"taskType\":\"communication\"}";
    SET_THREAD_TASKID_AND_STREAMID(stm->Id_(), task.taskSn);

    error = rtCacheLastTaskExtendInfo(extendInfo, sizeof(extendInfo) - 1U);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stm->SetBindFlag(true);
    stm->SetSoftWareSqEnable();
    stm->delayRecycleTaskid_.push_back(task.id);

    MOCKER(GetTaskInfo)
        .stubs()
        .with(mockcpp::any(), eq(static_cast<uint32_t>(stm->Id_())), eq(static_cast<uint32_t>(task.id)), eq(false))
        .will(returnValue(&task));

    std::vector<TraceEvent> records;
    (void)stm->CollectTraceEventsForModelStm(records, 0U, 0.0, 0U);
    ASSERT_EQ(records.size(), 1U);
    const std::string content = Stream::TraceEventToJson(records[0]);

    const std::string expectedExtendInfo = "\"ExtendInfo\":\"{\\\"taskType\\\":\\\"communication\\\"}\"";
    EXPECT_NE(content.find(expectedExtendInfo), std::string::npos);

    TraceEvent record = {};
    stm->FillTaskExtendInfo(&task, record);
    EXPECT_EQ(record.args.extendInfo, std::string(extendInfo, sizeof(extendInfo) - 1U));

    mdl->ClearTaskExtendInfo(stm->Id_(), task.taskSn);
    record.args.extendInfo.clear();
    stm->FillTaskExtendInfo(&task, record);
    EXPECT_TRUE(record.args.extendInfo.empty());

    stm->SetBindFlag(false);
    stm->SetModel(nullptr);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

static drvError_t stubHalAsyncDmaCreate2D(
    uint32_t devId, struct halAsyncDmaInput2DPara* in, struct halAsyncDmaOutputPara* out)
{
    out->dieId = 1;
    out->functionId = 10;
    out->jettyId = 12;
    out->size = 64;
    out->wqe = reinterpret_cast<uint8_t*>(0x3000);
    out->pi = 1;
    out->fixedSize = 1000;
    return DRV_ERROR_NONE;
}

static uint8_t* g_destroy2DWqe = nullptr;

static drvError_t stubHalAsyncDmaDestroy2D(uint32_t devId, struct halAsyncDmaDestroy2DPara* para)
{
    UNUSED(devId);
    g_destroy2DWqe = para->wqe;
    return DRV_ERROR_NONE;
}

TEST_F(TaskTestDavid, ConstructSqeForEndGraphNotifyWaitTask)
{
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;
    task.id = 1U;
    task.u.endGraphNotifyWaitTask.notifyId = 101U;
    task.u.endGraphNotifyWaitTask.timeout = 5U;
    rtDavidSqe_t sqe = {};

    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_WAIT);
    EXPECT_EQ(sqe.notifySqe.notifyId, 101U);
    EXPECT_EQ(sqe.notifySqe.timeout, 5U);
    EXPECT_FALSE(sqe.notifySqe.cntFlag);
    EXPECT_TRUE(sqe.notifySqe.clrFlag);
}

TEST_F(TaskTestDavid, memcpy2d_async_ub_dma_h2d_test)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtInstance->SetConnectUbFlag(true);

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
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    MOCKER(halAsyncDmaCreate2D).stubs().will(invoke(stubHalAsyncDmaCreate2D));
    MOCKER(halAsyncDmaDestroy2D).stubs().will(invoke(stubHalAsyncDmaDestroy2D));
    g_destroy2DWqe = nullptr;

    rtStarsSqe_t sqe;
    InitByStream(&task, stm);
    MemcpyAsyncTaskInitV2(&task, dst, size, src, size, size, 1, kind, size);
    task.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.dmaKernelConvertFlag, true);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.ubDma.wqePtr, reinterpret_cast<uint8_t*>(0x3000));
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.ubDma.wqeLen, 64);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    Complete(&task, 0);
    TaskUnInitProc(&task);
    EXPECT_EQ(g_destroy2DWqe, reinterpret_cast<uint8_t*>(0x3000));
    rtStreamDestroy(stream);
    rtInstance->SetConnectUbFlag(false);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, memcpy_async_ub_dma_h2d_aclgraph_test)
{
    TaskInfo memcpyTask = {};
    Device* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    stream->SetSoftWareSqEnable();
    stream->streamId_ = 1;
    NpuDriver drv;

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

TEST_F(TaskTestDavid, memcpy2d_async_ub_dma_h2d_aclgraph_test)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtInstance->SetConnectUbFlag(true);

    void* dst = nullptr;
    void* src = nullptr;
    rtMemcpyKind_t kind = RT_MEMCPY_HOST_TO_DEVICE;
    uint64_t size = 1000;

    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    stm->SetSoftWareSqEnable();
    MOCKER(halAsyncDmaCreate2D).stubs().will(invoke(stubHalAsyncDmaCreate2D));

    rtStarsSqe_t sqe;
    InitByStream(&task, stm);
    MemcpyAsyncTaskInitV2(&task, dst, size, src, size, size, 1, kind, size);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.dmaKernelConvertFlag, false);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    Complete(&task, 0);
    TaskUnInitProc(&task);
    rtStreamDestroy(stream);
    rtInstance->SetConnectUbFlag(false);
    GlobalMockObject::verify();
}

static rtError_t stubCreateAsyncDmaWqeBatchSuccess(
    Driver* drv, uint32_t devId, const AsyncDmaWqeInputInfoBatch& input, AsyncDmaWqeOutputInfo* output)
{
    output->dieId = 1;
    output->functionId = 10;
    output->jettyId = 12;
    output->wqeLen = 64;
    output->pi = 1;
    output->fixedCnt = input.count;
    return RT_ERROR_NONE;
}

static rtError_t ReturnBatchWithoutProgress(
    AsyncDmaBatchInfo&, uint64_t* const realCnt, uint64_t* const realSize, Stream*)
{
    *realCnt = 0U;
    *realSize = 0U;
    return RT_ERROR_NONE;
}

static rtError_t ReturnBatchWithProgress(AsyncDmaBatchInfo&, uint64_t* const realCnt, uint64_t* const realSize, Stream*)
{
    *realCnt = 1U;
    *realSize = 1U;
    return RT_ERROR_NONE;
}

TEST_F(TaskTestDavid, BatchSendH2DRetriesAfterZeroProgress)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    runtime->SetConnectUbFlag(true);
    uint8_t dstValue = 0U;
    uint8_t srcValue = 1U;
    void* dsts[] = {&dstValue};
    void* srcs[] = {&srcValue};
    size_t sizes[] = {sizeof(srcValue)};
    MOCKER(MemcopyBatchAsync)
        .expects(exactly(2))
        .will(invoke(ReturnBatchWithoutProgress))
        .then(invoke(ReturnBatchWithProgress));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    const rtError_t error = BatchSendH2DAsyncTask(dsts, sizes, srcs, sizes, 1U, stream_);
    runtime->SetConnectUbFlag(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, memcpy_async_batch_ub_dma_test)
{
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtInstance->SetConnectUbFlag(true);

    void* dsts[2] = {nullptr, nullptr};
    void* srcs[2] = {nullptr, nullptr};
    uint64_t sizes[2] = {100, 200};
    uint64_t count = 2;
    uint64_t fixedSize = 300;

    TaskInfo task = {};
    rtError_t error;
    rtStream_t stream = NULL;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);

    MOCKER(MemcpyAsyncTaskCommonInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stm->Device_(), &Device::IsSupportFeature).stubs().will(returnValue(true));

    // not ub: copyType=D2D_SDMA, not UB DMA type
    InitByStream(&task, stm);
    task.type = TS_TASK_TYPE_MEMCPY;
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    AsyncDmaBatchInfo batchInfo1 = {dsts, srcs, sizes, count, 0, 0};
    error = MemcpyAsyncBatchTaskInit(&task, batchInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // drv not support: mock CreateAsyncDmaWqeBatch to return error
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2H;
    MOCKER_CPP_VIRTUAL(driver, &Driver::CreateAsyncDmaWqeBatch).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    AsyncDmaBatchInfo batchInfo2 = {dsts, srcs, sizes, count, 0, 0};
    error = MemcpyAsyncBatchTaskInit(&task, batchInfo2);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    GlobalMockObject::verify();

    // succ: need to re-set mocks after verify/reset
    MOCKER(MemcpyAsyncTaskCommonInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stm->Device_(), &Device::IsSupportFeature).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::CreateAsyncDmaWqeBatch).stubs().will(invoke(stubCreateAsyncDmaWqeBatchSuccess));
    AsyncDmaBatchInfo batchInfo3 = {dsts, srcs, sizes, count, 0, 0};
    task.u.memcpyAsyncTaskInfo.ubDma.fixedSize = 123U;
    error = MemcpyAsyncBatchTaskInit(&task, batchInfo3);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.ubDma.fixedSize, 0U);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.ubDma.jettyId, 12u);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.ubDma.functionId, 10u);

    // succ: software sq
    MOCKER(MemcpyAsyncTaskCommonInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stm->Device_(), &Device::IsSupportFeature).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaWqeConvert).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaJettyCreate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).stubs().will(returnValue(RT_ERROR_NONE));

    stm->SetSoftWareSqEnable();
    AsyncDmaBatchInfo batchInfo4 = {dsts, srcs, sizes, count, 0, 0};
    error = MemcpyAsyncBatchTaskInit(&task, batchInfo4);
    EXPECT_NE(error, RT_ERROR_NONE);

    TaskUnInitProc(&task);
    rtStreamDestroy(stream);
    rtInstance->SetConnectUbFlag(false);
    GlobalMockObject::verify();
}

static rtError_t ConvertPartialBatchTask(
    const TaskInfo*, JettyType, AsyncWqeInputPara* input, AsyncWqeOutputPara* output)
{
    output->fixedCnt = (input->batch.count == 3U) ? 1U : input->batch.count;
    output->fixedSize = (input->batch.count == 3U) ? 20U : 0U;
    return RT_ERROR_NONE;
}

TEST_F(TaskTestDavid, memcpy_async_batch_params_per_task)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    runtime->SetConnectUbFlag(true);
    MOCKER(MemcpyAsyncTaskCommonInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Stream::IsSoftwareSqEnable).stubs().will(returnValue(true));
    MOCKER(StreamJettyHandler::HandleUbDmaTask).stubs().will(invoke(ConvertPartialBatchTask));
    void* dsts[] = {
        reinterpret_cast<void*>(0x1000U), reinterpret_cast<void*>(0x2000U), reinterpret_cast<void*>(0x3000U)};
    void* srcs[] = {
        reinterpret_cast<void*>(0x4000U), reinterpret_cast<void*>(0x5000U), reinterpret_cast<void*>(0x6000U)};
    size_t destMaxs[] = {100U, 200U, 300U};
    size_t sizes[] = {50U, 150U, 250U};
    rtMemcpyBatchAttr attrs[2] = {};
    attrs[0].srcLoc.id = 3U;
    attrs[1].srcLoc.id = 5U;
    size_t attrsIndexes[] = {0U, 2U};
    const MemcpyBatchTaskParamsInput input = {dsts, destMaxs, srcs, sizes, 3U, attrs, attrsIndexes, 2U};
    void* localDsts[] = {dsts[0], dsts[1], dsts[2]};
    void* localSrcs[] = {srcs[0], srcs[1], srcs[2]};
    uint64_t localSizes[] = {sizes[0], sizes[1], sizes[2]};
    TaskInfo first = {};
    InitByStream(&first, stream_);
    first.type = TS_TASK_TYPE_MEMCPY;
    first.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    AsyncDmaBatchInfo firstBatch = {localDsts, localSrcs, localSizes, 3U, 0U, 0U};
    ASSERT_EQ(MemcpyAsyncBatchTaskInit(&first, firstBatch, &input), RT_ERROR_NONE);
    auto* saved = first.u.memcpyAsyncTaskInfo.batchParams;
    ASSERT_NE(saved, nullptr);
    EXPECT_EQ(saved->numBatches, 2U);
    EXPECT_EQ(saved->sizes[0], 50U);
    EXPECT_EQ(saved->sizes[1], 20U);
    EXPECT_EQ(saved->numAttrs, 1U);
    EXPECT_EQ(saved->attrsIndexes[0], 0U);
    EXPECT_EQ(saved->attrs[0].srcLoc.id, 3U);
    TaskUnInitProc(&first);

    TaskInfo second = {};
    InitByStream(&second, stream_);
    second.type = TS_TASK_TYPE_MEMCPY;
    second.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    AsyncDmaBatchInfo secondBatch = {localDsts, localSrcs, localSizes, 2U, 1U, 20U};
    ASSERT_EQ(MemcpyAsyncBatchTaskInit(&second, secondBatch, &input), RT_ERROR_NONE);
    saved = second.u.memcpyAsyncTaskInfo.batchParams;
    ASSERT_NE(saved, nullptr);
    localDsts[0] = nullptr;
    localSrcs[0] = nullptr;
    destMaxs[1] = 0U;
    localSizes[0] = 0U;
    attrs[1].srcLoc.id = 99U;
    attrsIndexes[1] = 99U;
    EXPECT_EQ(saved->numBatches, 2U);
    EXPECT_EQ(saved->srcs[0], reinterpret_cast<void*>(0x5014U));
    EXPECT_EQ(saved->dsts[0], reinterpret_cast<void*>(0x2014U));
    EXPECT_EQ(saved->sizes[0], 130U);
    EXPECT_EQ(saved->sizes[1], 250U);
    EXPECT_EQ(saved->destMaxs[0], 180U);
    EXPECT_EQ(saved->numAttrs, 2U);
    EXPECT_EQ(saved->attrsIndexes[0], 0U);
    EXPECT_EQ(saved->attrsIndexes[1], 1U);
    EXPECT_EQ(saved->attrs[1].srcLoc.id, 5U);
    TaskUnInitProc(&second);
    EXPECT_EQ(second.u.memcpyAsyncTaskInfo.batchParams, nullptr);
    runtime->SetConnectUbFlag(false);
}

TEST_F(TaskTestDavid, memcpy_async_batch_params_copy_failure)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_MEMCPY;
    void* dsts[] = {reinterpret_cast<void*>(0x1000U)};
    void* srcs[] = {reinterpret_cast<void*>(0x2000U)};
    size_t sizes[] = {64U};
    const MemcpyBatchTaskParamsInput params = {dsts, sizes, srcs, sizes, 1U, nullptr, nullptr, 0U};
    AsyncDmaBatchInfo batchInfo = {dsts, srcs, sizes, 1U, 0U, 0U};
    MOCKER(MemcpyAsyncTaskCommonInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(memcpy_s).stubs().will(returnValue(ERANGE));
    EXPECT_EQ(MemcpyAsyncBatchTaskInit(&task, batchInfo, &params), RT_ERROR_SEC_HANDLE);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.batchParams, nullptr);
    TaskUnInitProc(&task);
}

TEST_F(TaskTestDavid, ConstructMemWaitValueInstr2ExWithDynamicProf_basic)
{
    RtStarsMemWaitValueInstrFcParaWithDynamicProf fcPara = {};
    fcPara.devAddr = 0x1000;
    fcPara.value = 0x1;
    fcPara.maxLoop = 100;
    fcPara.sqIdMemAddr = 0x2000;
    fcPara.profSwitchAddr = 0x3000;
    fcPara.profSwitchValue = 0x1;
    fcPara.profDisableAddr = 0x4000;
    fcPara.swapBufferProfCfgAddr = 0x5000;
    fcPara.swapBufferBaseAddr = 0x6000;
    fcPara.swapBufferUpdateAddr = 0x7000;
    fcPara.sqSwapShift = 4;
    fcPara.swapBufferProfCfgOffset = 8;
    fcPara.swapBufferUpdateValue = 0x80000000;
    fcPara.sqId = 1;
    fcPara.flag = RT_EQUAL;
    fcPara.sqHeadPre = 0;
    fcPara.awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_64BIT;

    RtStarsMemWaitValueLastInstrFcExWithDynamicProf fcEx = {};
    ConstructMemWaitValueInstr2ExWithDynamicProf(fcEx, fcPara);
}

TEST_F(TaskTestDavid, MemWaitLoadInstructionMatchesAccessWidth)
{
    const auto checkLoadOp = [](const RtStarsWriteValueSizeType width, const rtStarsCondIsaLoadImmFunc3_t expected) {
        RtStarsMemWaitValueInstrFcPara params = {};
        params.awSize = static_cast<uint16_t>(width);
        RtStarsMemWaitValueLastInstrFc result = {};
        ConstructMemWaitValueInstr2(result, params);
        EXPECT_EQ(result.loadValue.func3, expected) << "width=" << static_cast<uint16_t>(width);
    };

    checkLoadOp(RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LBU);
    checkLoadOp(RT_STARS_WRITE_VALUE_SIZE_TYPE_16BIT, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LHU);
    checkLoadOp(RT_STARS_WRITE_VALUE_SIZE_TYPE_32BIT, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LWU);
    checkLoadOp(RT_STARS_WRITE_VALUE_SIZE_TYPE_64BIT, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
    checkLoadOp(RT_STARS_WRITE_VALUE_SIZE_TYPE_128BIT, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
}

TEST_F(TaskTestDavid, ExternalWaitRebuildUsesOriginalTaskPosition)
{
    TaskInfo taskInfo = {};
    rtDavidSqe_t sqes[MEM_WAIT_V2_SQE_NUM] = {};
    uint8_t funcCallMem[sizeof(RtStarsExternalWaitFuncCall)] = {};
    TaskResManage* oldTaskResMang = stream_->taskResMang_;

    InitByStream(&taskInfo, stream_);
    taskInfo.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    taskInfo.pos = 0U;
    taskInfo.id = 0U;
    taskInfo.u.memWaitValueTask.devAddr = 0x12340000U;
    taskInfo.u.memWaitValueTask.value = 1U;
    taskInfo.u.memWaitValueTask.funcCallSvmMem2 = funcCallMem;
    taskInfo.u.memWaitValueTask.funCallMemSize2 = sizeof(funcCallMem);

    stream_->SetSoftWareSqEnable();
    stream_->sqId_ = UINT32_MAX;
    stream_->taskPersistentTail_.Set(6U);
    stream_->taskResMang_ = nullptr;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncCopyStub));

    ConstructDavidSqeForMemWaitValueTask(&taskInfo, sqes, {0ULL, 0ULL});
    stream_->taskResMang_ = oldTaskResMang;

    const auto* funcCall = reinterpret_cast<const RtStarsExternalWaitFuncCall*>(funcCallMem);
    const uint8_t gotoPreOffset =
        static_cast<uint8_t>(offsetof(RtStarsExternalWaitFuncCall, gotoPreDynamic) / sizeof(uint32_t));
    const uint8_t endOffset = static_cast<uint8_t>(offsetof(RtStarsExternalWaitFuncCall, end) / sizeof(uint32_t));
    EXPECT_EQ(funcCall->gotoPreDynamic.loadSqId.func3, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
    EXPECT_EQ(funcCall->gotoPreDynamic.loadSqId.rd, RT_STARS_COND_ISA_REGISTER_R3);
    EXPECT_EQ(funcCall->gotoPreDynamic.loadSqId.immdAddrHigh, (stream_->GetSqIdMemAddr() >> 32U) & 0x1FFFFU);
    EXPECT_EQ(funcCall->gotoPreDynamic.loadSqId.immdAddrLow, stream_->GetSqIdMemAddr() & 0xFFFFFFFFU);
    EXPECT_EQ(funcCall->gotoPreDynamic.llwiSqHead.immdLow, 1U);
    EXPECT_EQ(funcCall->gotoPreDynamic.gotoDynamic.func3, RT_STARS_COND_ISA_STREAM_FUNC3_GOTO_R);
    EXPECT_EQ(funcCall->zeroSatisfied.jumpInstrOffset, endOffset & 0xFU);
    EXPECT_EQ(funcCall->waitSatisfied.jumpInstrOffset, endOffset & 0xFU);
    EXPECT_EQ(funcCall->loadMaxLoop.immd, 15U);
    EXPECT_EQ(funcCall->loopLimit.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BGEU);
    EXPECT_EQ(funcCall->loopLimit.jumpInstrOffset, gotoPreOffset & 0xFU);
}

class DavidCondHandleTest : public testing::Test {
protected:
    void CheckConditionFlattening(rtCondTaskType_t type, uint32_t branchCount, bool onNonMainStream);

    static void SetUpTestCase() {}
    static void TearDownTestCase() {}

    Device* device_ = nullptr;
    Engine* engine_ = nullptr;
    Driver* driver_ = nullptr;

    virtual void SetUp()
    {
        int64_t hardwareVersion = ((ARCH_V100 << 16) | (CHIP_DAVID << 8) | (VER_NA));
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
        MOCKER_CPP_VIRTUAL(driver_, &Driver::StreamBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver_, &Driver::StreamUnBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));

        bool enable = false;
        MOCKER_CPP_VIRTUAL(driver_, &Driver::GetSqEnable)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(enable))
            .will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver_, &Driver::SetSqHead).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver_, &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));

        rtSetDevice(0);
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        device_->SetChipType(CHIP_DAVID);
        engine_ = ((RawDevice*)device_)->engine_;

        MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SOFTWARE_SQ_ENABLE))
            .will(returnValue(true));
        MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_ACLGRAPH_COND_OP))
            .will(returnValue(true));
        MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
            .will(returnValue(true));

        const uint32_t pcieBar = RT_CAPABILITY_SUPPORT;
        MOCKER_CPP_VIRTUAL(driver_, &Driver::CheckSupportPcieBarCopy)
            .stubs()
            .with(mockcpp::any(), outBound(pcieBar), mockcpp::any())
            .will(returnValue(RT_ERROR_NONE));
        MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    }

    virtual void TearDown()
    {
        while (engine_->GetPendingNum() > 0) {
            engine_->pendingNum_.Set(0U);
        }
        ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
        rtDeviceReset(0);
        GlobalMockObject::verify();
    }
};

TEST_F(DavidCondHandleTest, NonDecoupledConditionUsesCombinedSqes)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    CaptureModel parent;
    parent.context_ = ctx;
    ASSERT_FALSE(parent.IsSupportDecoupling());
    CaptureModel child;
    child.context_ = ctx;
    for (const auto type : {RT_COND_TASK_TYPE_IF, RT_COND_TASK_TYPE_SWITCH, RT_COND_TASK_TYPE_WHILE}) {
        CondHandle condition(&parent, static_cast<rtCondHandleFlag_t>(0));
        condition.SetCondType(type);
        condition.PushBackSubModel(&child);
        Notify* const notify = new Notify(device_->Id_(), device_->DevGetTsId());
        condition.SetSubModelNotify(notify);
        ASSERT_EQ(notify->SetupWithoutAllocNtyId(), RT_ERROR_NONE);
        TaskInfo task = {};
        task.stream = ctx->DefaultStream_();
        task.id = 123U;
        const ScopeGuard cleanup([&]() {
            CaptureConditionTaskUnInit(&task);
            condition.GetSubCaptureModels().clear();
        });
        ASSERT_EQ(CaptureOneToOneConditionTaskInit(&task, &condition), RT_ERROR_NONE);
        EXPECT_EQ(task.sqeNum, type == RT_COND_TASK_TYPE_WHILE ? 3U : 2U);
        EXPECT_EQ(task.u.captureConditionTask.controlTaskCount, 0U);
        task.u.captureConditionTask.notifyId = 37U;
        rtDavidSqe_t sqes[3] = {};
        ConstructDavidSqeForCaptureConditionTask(&task, sqes, {0ULL, 0ULL});
        EXPECT_EQ(sqes[0].fuctionCallSqe.header.type, RT_DAVID_SQE_TYPE_COND);
        EXPECT_EQ(sqes[1].notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_WAIT);
        EXPECT_EQ(sqes[1].notifySqe.notifyId, 37U);
        EXPECT_EQ(sqes[1].notifySqe.clrFlag, 1U);
        task.u.captureConditionTask.notifyId = 38U;
        ConstructStarsSqeForConditionNotifyWait(&task, reinterpret_cast<uint8_t*>(&sqes[1]));
        EXPECT_EQ(sqes[1].notifySqe.notifyId, 38U);
        EXPECT_EQ(sqes[1].notifySqe.header.type, RT_DAVID_SQE_TYPE_NOTIFY_WAIT);
        EXPECT_EQ(sqes[1].notifySqe.clrFlag, 1U);
        if (type == RT_COND_TASK_TYPE_WHILE) {
            EXPECT_EQ(sqes[2].fuctionCallSqe.header.type, RT_DAVID_SQE_TYPE_COND);
            EXPECT_EQ(sqes[2].fuctionCallSqe.condsSubType, CONDS_SUB_TYPE_CAPTURE_MODEL_COND_JUMPBACK);
            EXPECT_NE(task.u.captureConditionTask.jumpBackFuncCallSvmMem, nullptr);
        }
    }
}

// 从 David 的公开 API 入口验证控制任务组、子图延迟构建和最终跨 Stream 的位置映射。
void DavidCondHandleTest::CheckConditionFlattening(
    const rtCondTaskType_t type, const uint32_t branchCount, const bool onNonMainStream)
{
    ASSERT_TRUE(device_->IsDavidPlatform());
    ASSERT_EQ(static_cast<RawDevice*>(device_)->InitResourceIdAllocator(), RT_ERROR_NONE);
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0U, 0), RT_ERROR_NONE);
    rtStream_t mainStream = nullptr;
    ASSERT_EQ(rtStreamCreate(&mainStream, 0), RT_ERROR_NONE);
    rtStream_t conditionStream = mainStream;
    rtEvent_t forkEvent = nullptr;
    rtEvent_t joinEvent = nullptr;
    if (onNonMainStream) {
        ASSERT_EQ(rtStreamCreate(&conditionStream, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtEventCreateExWithFlag(&forkEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
        ASSERT_EQ(rtEventCreateExWithFlag(&joinEvent, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    }
    void* data = nullptr;
    ASSERT_EQ(rtMalloc(&data, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(mainStream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    if (onNonMainStream) {
        ASSERT_EQ(rtEventRecord(forkEvent, mainStream), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamWaitEvent(conditionStream, forkEvent), RT_ERROR_NONE);
    }
    Stream* const conditionCapture = rt_ut::UnwrapOrNull<Stream>(conditionStream)->GetCaptureStream();
    ASSERT_NE(conditionCapture, nullptr);
    rtStreamCaptureStatus status;
    rtModel_t parentHandle = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(mainStream, &status, &parentHandle), RT_ERROR_NONE);
    auto* const parent = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentHandle));
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(parentHandle);
    rtCondHandle_t condition = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(parentHandle, 0U, static_cast<rtCondHandleFlag_t>(0), &condition), RT_ERROR_NONE);
    std::vector<rtModel_t> children(branchCount, nullptr);
    rtCondTaskParams params = {};
    params.handle = condition;
    params.type = type;
    params.size = branchCount;
    params.modelRIArray = children.data();
    ASSERT_EQ(rtStreamAddCondTask(params, conditionStream, 0U), RT_ERROR_NONE);
    ASSERT_EQ(parent->GetCondHandleTaskMap().size(), 1U);
    const auto& entry = *parent->GetCondHandleTaskMap().begin();
    TaskInfo* const conditionTask = GetTaskInfo(device_, std::get<0>(entry.first), std::get<1>(entry.first));
    ASSERT_NE(conditionTask, nullptr);
    EXPECT_EQ(conditionTask->sqeNum, 1U);
    EXPECT_EQ(conditionTask->u.captureConditionTask.branchTargetCount, branchCount);
    EXPECT_NE(conditionTask->u.captureConditionTask.branchTargets, nullptr);
    EXPECT_EQ(conditionTask->stream, conditionCapture);

    std::vector<rtStream_t> childStreams;
    std::vector<Stream*> childCaptures;
    for (uint32_t i = 0U; i < branchCount; ++i) {
        auto* const child = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(children[i]));
        ASSERT_TRUE(child->IsSubCaptureModel());
        rtStream_t childStream = nullptr;
        ASSERT_EQ(rtStreamCreate(&childStream, 0), RT_ERROR_NONE);
        childStreams.push_back(childStream);
        ASSERT_EQ(
            rtStreamBeginCaptureToModel(childStream, children[i], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL), RT_ERROR_NONE);
        MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(children[i]);
        ASSERT_EQ(rtMemsetAsync(data, 64U, i + 1U, 64U, childStream), RT_ERROR_NONE);
        Stream* const childCapture = rt_ut::UnwrapOrNull<Stream>(childStream)->GetCaptureStream();
        childCaptures.push_back(childCapture);
        const uint32_t payloadSqeNum = childCapture->GetDelayRecycleTaskSqeNum();
        rtModel_t result = nullptr;
        ASSERT_EQ(rtStreamEndCapture(childStream, &result), RT_ERROR_NONE);
        EXPECT_EQ(childCapture->GetDelayRecycleTaskSqeNum(), payloadSqeNum);
        EXPECT_TRUE(child->GetLogicSqs().empty());
        EXPECT_FALSE(child->GetFlattenedMainRanges().empty());
    }
    if (onNonMainStream) {
        ASSERT_EQ(rtEventRecord(joinEvent, conditionStream), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamWaitEvent(mainStream, joinEvent), RT_ERROR_NONE);
    }
    ASSERT_EQ(rtStreamEndCapture(mainStream, &parentHandle), RT_ERROR_NONE);
    ASSERT_EQ(parent->GetLogicSqs().size(), onNonMainStream ? 2U : 1U);
    LogicSq* const mergedSq = conditionCapture->GetLogicSqByPos(conditionTask->pos);
    ASSERT_NE(mergedSq, nullptr);
    for (uint32_t i = 0U; i < branchCount; ++i) {
        Stream* const childCapture = childCaptures[i];
        EXPECT_EQ(childCapture->GetLogicSqByPos(0U), mergedSq);
        uint32_t streamId = UINT32_MAX;
        uint32_t taskPos = UINT32_MAX;
        ASSERT_TRUE(mergedSq->GetStreamIdAndPosByHwPos(childCapture->GetHwPosByPos(0U), streamId, taskPos));
        EXPECT_EQ(streamId, static_cast<uint32_t>(childCapture->Id_()));
        EXPECT_EQ(taskPos, 0U);
        EXPECT_NE(conditionTask->u.captureConditionTask.branchTargets[i].taskId, UINT32_MAX);
    }
    EXPECT_NE(conditionTask->u.captureConditionTask.defaultTarget.taskId, UINT32_MAX);

    ASSERT_EQ(rtModelDestroy(parentHandle), RT_ERROR_NONE);
    for (rtStream_t childStream : childStreams) {
        EXPECT_EQ(rtStreamDestroy(childStream), RT_ERROR_NONE);
    }
    if (onNonMainStream) {
        EXPECT_EQ(rtEventDestroy(forkEvent), RT_ERROR_NONE);
        EXPECT_EQ(rtEventDestroy(joinEvent), RT_ERROR_NONE);
        EXPECT_EQ(rtStreamDestroy(conditionStream), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtStreamDestroy(mainStream), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(data), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE);
}

TEST_F(DavidCondHandleTest, MainIfUsesFlattenedLayout) { CheckConditionFlattening(RT_COND_TASK_TYPE_IF, 2U, false); }

TEST_F(DavidCondHandleTest, NonMainIfUsesFlattenedLayout) { CheckConditionFlattening(RT_COND_TASK_TYPE_IF, 2U, true); }

TEST_F(DavidCondHandleTest, MainSwitchUsesFlattenedLayout)
{
    CheckConditionFlattening(RT_COND_TASK_TYPE_SWITCH, 3U, false);
}

TEST_F(DavidCondHandleTest, NonMainSwitchUsesFlattenedLayout)
{
    CheckConditionFlattening(RT_COND_TASK_TYPE_SWITCH, 3U, true);
}

TEST_F(DavidCondHandleTest, MainWhileUsesFlattenedLayout)
{
    CheckConditionFlattening(RT_COND_TASK_TYPE_WHILE, 1U, false);
}

TEST_F(DavidCondHandleTest, NonMainWhileUsesFlattenedLayout)
{
    CheckConditionFlattening(RT_COND_TASK_TYPE_WHILE, 1U, true);
}

TEST_F(DavidCondHandleTest, CondHandleWhileE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(parentModel);

    rtCondHandle_t condHandle = nullptr;
    ret = rtModelCondHandleCreate(parentModel, 0, static_cast<rtCondHandleFlag_t>(0), &condHandle);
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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(subModels[0]);

    rtModel_t subModelResult;
    ret = rtStreamEndCapture(subStream, &subModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    const rtModel_t originalSubModel = subModels[0];
    subModels[0] = reinterpret_cast<rtModel_t>(0x1000U);
    auto* const captured = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(parentModelResult));
    ASSERT_NE(captured, nullptr);
    const auto& condTasks = captured->GetCondHandleTaskMap();
    ASSERT_EQ(condTasks.size(), 1U);
    const auto& location = condTasks.begin()->first;
    const TaskInfo* const condTask = GetTaskInfo(
        captured->Context_()->Device_(), static_cast<uint32_t>(std::get<0>(location)), std::get<1>(location));
    ASSERT_NE(condTask, nullptr);
    rtTaskParams queriedParams = {};
    ret = GetCondTaskParams(condTask, &queriedParams);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(queriedParams.type, RT_TASK_COND);
    EXPECT_EQ(queriedParams.condTaskParams.handle, condHandle);
    EXPECT_EQ(queriedParams.condTaskParams.type, RT_COND_TASK_TYPE_WHILE);
    EXPECT_EQ(queriedParams.condTaskParams.size, 1U);
    ASSERT_NE(queriedParams.condTaskParams.modelRIArray, subModels);
    EXPECT_EQ(queriedParams.condTaskParams.modelRIArray[0], originalSubModel);

    Model* const debugModel = rt_ut::UnwrapOrNull<Model>(parentModelResult);
    std::vector<TraceEvent> debugRecords;
    const float debugDuration =
        debugModel->StreamList_().front()->CollectTraceEventsForModelStm(debugRecords, debugModel->Id_(), 100.0F, 0U);
    ASSERT_EQ(debugRecords.size(), 4U);
    EXPECT_EQ(debugRecords[0].name, "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(condDevPtr)));
    for (const TraceEvent& record : debugRecords) {
        EXPECT_EQ(
            record.tid,
            "model" + std::to_string(record.args.modelId) + "_stream" + std::to_string(record.args.streamId));
    }
    EXPECT_EQ(debugRecords[0].args.conditionalNodeType, "WHILE");
    EXPECT_EQ(debugRecords[0].args.conditionalNodeSize, 1U);
    const std::string expectedSubGraphs = std::to_string(rt_ut::UnwrapOrNull<Model>(originalSubModel)->Id_());
    EXPECT_EQ(debugRecords[0].args.subGraphIdList, expectedSubGraphs);
    EXPECT_EQ(debugRecords[0].args.parentGraphId, MAX_UINT32_NUM);
    // 空子图不再生成结束任务；平铺控制任务和图结束通知都属于父图。
    for (size_t i = 1U; i < debugRecords.size(); ++i) {
        EXPECT_EQ(debugRecords[i].args.modelId, debugModel->Id_());
        EXPECT_EQ(debugRecords[i].args.parentGraphId, MAX_UINT32_NUM);
        const nlohmann::json taskJson = nlohmann::json::parse(Stream::TraceEventToJson(debugRecords[i]));
        EXPECT_EQ(taskJson["args"].count("Parent model id"), 0U);
    }
    EXPECT_FLOAT_EQ(debugRecords[0].ts, 100.0F);
    EXPECT_FLOAT_EQ(debugRecords[0].dur, 0.0F);
    EXPECT_FLOAT_EQ(debugDuration, 30.0F);
    for (uint32_t i = 0U; i < 1U; ++i) {
        EXPECT_EQ(debugRecords[i + 1U].args.taskType, "CAPTURE_CONDITION_JUMP_BACK");
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].ts, 100.5F + 10.0F * i);
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].dur, 9.5F);
    }
    EXPECT_EQ(debugRecords[2U].args.taskType, "NOP");
    EXPECT_EQ(debugRecords.back().args.taskType, "NOTIFY_RECORD");
    const std::string conditionJson = Stream::TraceEventToJson(debugRecords[0]);
    const nlohmann::json conditionArgs = nlohmann::json::parse(conditionJson)["args"];
    EXPECT_EQ(conditionArgs.value("Sub model id", std::string{}), expectedSubGraphs);
    EXPECT_EQ(conditionArgs.count("Parent model id"), 0U);
    EXPECT_NE(conditionJson.find("\"Conditional node types\":\"WHILE\""), std::string::npos);
    EXPECT_NE(conditionJson.find("\"Conditional node size\":1"), std::string::npos);

    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidCondHandleTest, CondHandleWhileWithAssignDefault)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(parentModel);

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(subModels[0]);

    rtModel_t subModelResult;
    ret = rtStreamEndCapture(subStream, &subModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidCondHandleTest, CondHandleIfE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(parentModel);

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(subModels[0]);
    rtModel_t subModelResult1;
    ret = rtStreamEndCapture(subStream1, &subModelResult1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(subStream2, subModels[1], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(subModels[1]);
    rtModel_t subModelResult2;
    ret = rtStreamEndCapture(subStream2, &subModelResult2);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* const debugModel = rt_ut::UnwrapOrNull<Model>(parentModelResult);
    std::vector<TraceEvent> debugRecords;
    const float debugDuration =
        debugModel->StreamList_().front()->CollectTraceEventsForModelStm(debugRecords, debugModel->Id_(), 100.0F, 0U);
    ASSERT_EQ(debugRecords.size(), 5U);
    EXPECT_EQ(debugRecords[0].args.conditionalNodeType, "IF");
    EXPECT_EQ(debugRecords[0].args.conditionalNodeSize, 2U);
    const std::string expectedSubGraphs = std::to_string(rt_ut::UnwrapOrNull<Model>(subModels[0])->Id_()) + " " +
                                          std::to_string(rt_ut::UnwrapOrNull<Model>(subModels[1])->Id_());
    EXPECT_EQ(debugRecords[0].args.subGraphIdList, expectedSubGraphs);
    EXPECT_EQ(debugRecords[0].args.parentGraphId, MAX_UINT32_NUM);
    // 空子图不再生成结束任务；平铺控制任务和图结束通知都属于父图。
    for (size_t i = 1U; i < debugRecords.size(); ++i) {
        EXPECT_EQ(debugRecords[i].args.modelId, debugModel->Id_());
        EXPECT_EQ(debugRecords[i].args.parentGraphId, MAX_UINT32_NUM);
        const nlohmann::json taskJson = nlohmann::json::parse(Stream::TraceEventToJson(debugRecords[i]));
        EXPECT_EQ(taskJson["args"].count("Parent model id"), 0U);
    }
    EXPECT_FLOAT_EQ(debugRecords[0].ts, 100.0F);
    EXPECT_FLOAT_EQ(debugRecords[0].dur, 0.0F);
    EXPECT_FLOAT_EQ(debugDuration, 40.0F);
    for (uint32_t i = 0U; i < 2U; ++i) {
        EXPECT_EQ(debugRecords[i + 1U].args.taskType, "CAPTURE_CONDITION_GOTO");
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].ts, 100.5F + 10.0F * i);
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].dur, 9.5F);
    }
    EXPECT_EQ(debugRecords[3U].args.taskType, "NOP");
    EXPECT_EQ(debugRecords.back().args.taskType, "NOTIFY_RECORD");
    const std::string conditionJson = Stream::TraceEventToJson(debugRecords[0]);
    const nlohmann::json conditionArgs = nlohmann::json::parse(conditionJson)["args"];
    EXPECT_EQ(conditionArgs.value("Sub model id", std::string{}), expectedSubGraphs);
    EXPECT_EQ(conditionArgs.count("Parent model id"), 0U);
    EXPECT_NE(conditionJson.find("\"Conditional node types\":\"IF\""), std::string::npos);
    EXPECT_NE(conditionJson.find("\"Conditional node size\":2"), std::string::npos);

    ret = rtModelDestroy(parentModelResult);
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

TEST_F(DavidCondHandleTest, RejectsConditionalTaskOnStreamAddedToGraph)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxCreate(&ctx, 0, 0), ACL_RT_SUCCESS);
    RawDevice* const device = dynamic_cast<RawDevice*>(Runtime::Instance()->CurrentContext()->Device_());
    ASSERT_NE(device, nullptr);
    device->InitResourceIdAllocator();

    rtStream_t stream = nullptr;
    rtStream_t addedStream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), ACL_RT_SUCCESS);
    ASSERT_EQ(rtStreamCreate(&addedStream, 0), ACL_RT_SUCCESS);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), ACL_RT_SUCCESS);
    rtStreamCaptureStatus status = RT_STREAM_CAPTURE_STATUS_NONE;
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), ACL_RT_SUCCESS);
    ASSERT_EQ(rtStreamAddToModel(addedStream, model), ACL_RT_SUCCESS);

    rtCondHandle_t condHandle = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(model, 0, static_cast<rtCondHandleFlag_t>(0), &condHandle), ACL_RT_SUCCESS);
    rtModel_t subModels[1] = {};
    rtCondTaskParams params = {};
    params.handle = condHandle;
    params.type = RT_COND_TASK_TYPE_WHILE;
    params.size = 1U;
    params.modelRIArray = subModels;
    EXPECT_EQ(rtStreamAddCondTask(params, addedStream, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(subModels[0], nullptr);

    EXPECT_EQ(rtStreamEndCapture(stream, &model), ACL_RT_SUCCESS);
    EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
    EXPECT_EQ(rtStreamDestroy(addedStream), ACL_RT_SUCCESS);
    EXPECT_EQ(rtStreamDestroy(stream), ACL_RT_SUCCESS);
    EXPECT_EQ(rtCtxDestroy(ctx), ACL_RT_SUCCESS);
}

TEST_F(DavidCondHandleTest, SubmitCaptureConditionTaskInitFailedWithOriginalCaptureStream)
{
    rtContext_t ctx = nullptr;
    ASSERT_EQ(rtCtxCreate(&ctx, 0, 0), RT_ERROR_NONE);
    RawDevice* const rawDevice = dynamic_cast<RawDevice*>(Runtime::Instance()->CurrentContext()->Device_());
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->InitResourceIdAllocator();

    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);

    rtStreamCaptureStatus status = RT_STREAM_CAPTURE_STATUS_NONE;
    rtModel_t parentModel = nullptr;
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &parentModel), RT_ERROR_NONE);

    Stream* const originalStream = rt_ut::UnwrapOrNull<Stream>(stream);
    Model* const parentModelObj = rt_ut::UnwrapOrNull<Model>(parentModel);
    ASSERT_NE(originalStream, nullptr);
    ASSERT_NE(parentModelObj, nullptr);
    ASSERT_EQ(originalStream->Model_(), nullptr);
    ASSERT_NE(originalStream->GetCaptureStream(), nullptr);
    ASSERT_EQ(originalStream->GetCaptureStream()->Model_(), parentModelObj);

    rtCondHandle_t condHandle = nullptr;
    ASSERT_EQ(rtModelCondHandleCreate(parentModel, 0U, static_cast<rtCondHandleFlag_t>(0), &condHandle), RT_ERROR_NONE);
    rtModel_t childModel = nullptr;
    rtCondTaskParams params = {};
    params.handle = condHandle;
    params.type = RT_COND_TASK_TYPE_IF;
    params.size = 1U;
    params.modelRIArray = &childModel;

    MOCKER(CaptureConditionTaskInit).expects(once()).will(returnValue(RT_ERROR_MEMORY_ALLOCATION));

    EXPECT_EQ(rtStreamAddCondTask(params, stream, 0U), ACL_ERROR_RT_MEMORY_ALLOCATION);
    EXPECT_EQ(childModel, nullptr);
    EXPECT_FALSE(originalStream->HasConditionTasks());
    EXPECT_TRUE(originalStream->GetCaptureStream()->GetConditionTaskIds().empty());

    rtModel_t capturedModel = nullptr;
    EXPECT_EQ(rtStreamEndCapture(stream, &capturedModel), RT_ERROR_NONE);
    EXPECT_EQ(rtModelDestroy(capturedModel), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(ctx), RT_ERROR_NONE);
}

TEST_F(DavidCondHandleTest, CondHandleIfSizeOneE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(parentModel);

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(subModels[0]);
    rtModel_t subModelResult1;
    ret = rtStreamEndCapture(subStream1, &subModelResult1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(subStream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidCondHandleTest, CondHandleSwitchE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(parentModel);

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
        MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(subModels[i]);
        rtModel_t subModelResult;
        ret = rtStreamEndCapture(subStreams[i], &subModelResult);
        EXPECT_EQ(ret, RT_ERROR_NONE);
    }

    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(stream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* const debugModel = rt_ut::UnwrapOrNull<Model>(parentModelResult);
    std::vector<TraceEvent> debugRecords;
    const float debugDuration =
        debugModel->StreamList_().front()->CollectTraceEventsForModelStm(debugRecords, debugModel->Id_(), 100.0F, 0U);
    ASSERT_EQ(debugRecords.size(), 6U);
    EXPECT_EQ(debugRecords[0].name, "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(condDevPtr)));
    for (const TraceEvent& record : debugRecords) {
        EXPECT_EQ(
            record.tid,
            "model" + std::to_string(record.args.modelId) + "_stream" + std::to_string(record.args.streamId));
    }
    EXPECT_EQ(debugRecords[0].args.conditionalNodeType, "SWITCH");
    EXPECT_EQ(debugRecords[0].args.conditionalNodeSize, 3U);
    std::string expectedSubGraphs;
    for (uint32_t i = 0U; i < 3U; ++i) {
        if (i != 0U) {
            expectedSubGraphs += " ";
        }
        expectedSubGraphs += std::to_string(rt_ut::UnwrapOrNull<Model>(subModels[i])->Id_());
    }
    EXPECT_EQ(debugRecords[0].args.subGraphIdList, expectedSubGraphs);
    EXPECT_EQ(debugRecords[0].args.parentGraphId, MAX_UINT32_NUM);
    // 空子图不再生成结束任务；平铺控制任务和图结束通知都属于父图。
    for (size_t i = 1U; i < debugRecords.size(); ++i) {
        EXPECT_EQ(debugRecords[i].args.modelId, debugModel->Id_());
        EXPECT_EQ(debugRecords[i].args.parentGraphId, MAX_UINT32_NUM);
        const nlohmann::json taskJson = nlohmann::json::parse(Stream::TraceEventToJson(debugRecords[i]));
        EXPECT_EQ(taskJson["args"].count("Parent model id"), 0U);
    }
    EXPECT_FLOAT_EQ(debugRecords[0].ts, 100.0F);
    EXPECT_FLOAT_EQ(debugRecords[0].dur, 0.0F);
    EXPECT_FLOAT_EQ(debugDuration, 50.0F);
    for (uint32_t i = 0U; i < 3U; ++i) {
        EXPECT_EQ(debugRecords[i + 1U].args.taskType, "CAPTURE_CONDITION_GOTO");
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].ts, 100.5F + 10.0F * i);
        EXPECT_FLOAT_EQ(debugRecords[i + 1U].dur, 9.5F);
    }
    EXPECT_EQ(debugRecords[4U].args.taskType, "NOP");
    EXPECT_EQ(debugRecords.back().args.taskType, "NOTIFY_RECORD");
    const std::string conditionJson = Stream::TraceEventToJson(debugRecords[0]);
    const nlohmann::json conditionArgs = nlohmann::json::parse(conditionJson)["args"];
    EXPECT_EQ(conditionArgs.value("Sub model id", std::string{}), expectedSubGraphs);
    EXPECT_EQ(conditionArgs.count("Parent model id"), 0U);
    EXPECT_NE(conditionJson.find("\"Conditional node types\":\"SWITCH\""), std::string::npos);
    EXPECT_NE(conditionJson.find("\"Conditional node size\":3"), std::string::npos);

    ret = rtModelDestroy(parentModelResult);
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

TEST_F(DavidCondHandleTest, CondHandleIfNestedIfE2E)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    RawDevice* rawDev = dynamic_cast<RawDevice*>(dev);
    rawDev->InitResourceIdAllocator();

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(parentModel);

    EXPECT_EQ(rtNopTask(parentStream), RT_ERROR_NONE);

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(ifTrueModel);

    EXPECT_EQ(rtNopTask(ifTrueSubStream), RT_ERROR_NONE);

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
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(innerSubModels[0]);
    EXPECT_EQ(rtNopTask(innerIfSubStream), RT_ERROR_NONE);
    EXPECT_EQ(rtNopTask(innerIfSubStream), RT_ERROR_NONE);

    rtModel_t innerSubModelResult;
    ret = rtStreamEndCapture(innerIfSubStream, &innerSubModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t ifTrueModelResult;
    ret = rtStreamEndCapture(ifTrueSubStream, &ifTrueModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCaptureToModel(ifFalseSubStream, outerSubModels[1], RT_STREAM_CAPTURE_MODE_THREAD_LOCAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCK_CAPTURE_MODEL_LOAD_COMPLETE_BY_MODEL(outerSubModels[1]);
    EXPECT_EQ(rtNopTask(ifFalseSubStream), RT_ERROR_NONE);

    rtModel_t ifFalseModelResult;
    ret = rtStreamEndCapture(ifFalseSubStream, &ifFalseModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    EXPECT_EQ(rtNopTask(parentStream), RT_ERROR_NONE);

    rtModel_t parentModelResult;
    ret = rtStreamEndCapture(parentStream, &parentModelResult);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Model* const root = rt_ut::UnwrapOrNull<Model>(parentModelResult);
    Stream* const rootStream = root->StreamList_().front();
    std::vector<TraceEvent> records;
    const float duration = rootStream->CollectTraceEventsForModelStm(records, root->Id_(), 0.0F, 0U);
    ASSERT_EQ(records.size(), 13U);
    EXPECT_FLOAT_EQ(duration, 99.5F);
    EXPECT_FLOAT_EQ(records[1].ts, 10.0F);
    EXPECT_FLOAT_EQ(records[1].dur, 39.5F);
    EXPECT_EQ(records[1].name, "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(outerCondDevPtr)));
    EXPECT_EQ(records[3].name, "CONDITIONAL_NODE_" + std::to_string(RtPtrToValue(innerCondDevPtr)));
    for (const TraceEvent& record : records) {
        EXPECT_EQ(
            record.tid,
            "model" + std::to_string(record.args.modelId) + "_stream" + std::to_string(record.args.streamId));
    }
    EXPECT_EQ(records[1].args.conditionalNodeType, "IF");
    EXPECT_EQ(records[1].args.conditionalNodeSize, 2U);
    EXPECT_FLOAT_EQ(records[3].ts, 20.0F);
    EXPECT_FLOAT_EQ(records[3].dur, 19.5F);
    EXPECT_EQ(records[3].args.conditionalNodeSize, 1U);
    Model* const trueModel = rt_ut::UnwrapOrNull<Model>(outerSubModels[0]);
    Model* const nestedModel = rt_ut::UnwrapOrNull<Model>(innerSubModels[0]);
    EXPECT_EQ(
        records[1].args.subGraphIdList,
        std::to_string(trueModel->Id_()) + " " + std::to_string(rt_ut::UnwrapOrNull<Model>(outerSubModels[1])->Id_()));
    EXPECT_EQ(records[3].args.subGraphIdList, std::to_string(nestedModel->Id_()));
    for (size_t i = 0U; i < records.size(); ++i) {
        const uint32_t modelId = records[i].args.modelId;
        const uint32_t expectedParent = modelId == root->Id_()        ? MAX_UINT32_NUM :
                                        modelId == nestedModel->Id_() ? trueModel->Id_() :
                                                                        root->Id_();
        EXPECT_EQ(records[i].args.parentGraphId, expectedParent);
    }
    std::vector<TraceEvent> childRecords;
    (void)trueModel->StreamList_().front()->CollectTraceEventsForModelStm(childRecords, trueModel->Id_(), 0.0, 0U);
    ASSERT_FALSE(childRecords.empty());
    for (const TraceEvent& record : childRecords) {
        EXPECT_EQ(record.args.parentGraphId, record.args.modelId == trueModel->Id_() ? root->Id_() : trueModel->Id_());
    }

    EXPECT_EQ(records[2].args.modelId, rt_ut::UnwrapOrNull<Model>(outerSubModels[0])->Id_());
    EXPECT_EQ(records[4].args.modelId, rt_ut::UnwrapOrNull<Model>(innerSubModels[0])->Id_());
    EXPECT_EQ(records[7].args.modelId, rt_ut::UnwrapOrNull<Model>(outerSubModels[1])->Id_());
    EXPECT_FLOAT_EQ(records[2].ts, records[1].ts);
    EXPECT_FLOAT_EQ(records[4].ts, records[3].ts);
    EXPECT_FLOAT_EQ(records[7].ts, records[1].ts);
    EXPECT_EQ(records[8].args.taskType, "CAPTURE_CONDITION_GOTO");
    EXPECT_EQ(records[9].args.taskType, "CAPTURE_CONDITION_GOTO");
    EXPECT_EQ(records[10].args.taskType, "NOP");
    EXPECT_EQ(records.back().args.taskType, "NOTIFY_RECORD");
    EXPECT_FLOAT_EQ(records[8].ts, 50.0F);
    EXPECT_FLOAT_EQ(records[9].ts, 60.0F);
    EXPECT_FLOAT_EQ(records[10].ts, 70.0F);
    EXPECT_FLOAT_EQ(records[10].dur, 9.5F);
    EXPECT_FLOAT_EQ(records[11].ts, 80.0F);
    EXPECT_FLOAT_EQ(records[12].ts, 90.0F);
    EXPECT_EQ(root->ModelDebugDotPrint(), RT_ERROR_NONE);

    // Add a second parent stream from an existing leaf fixture. The first
    // parent's true/nested tracks must stay ahead of this next parent stream.
    Model* falseModel = rt_ut::UnwrapOrNull<Model>(outerSubModels[1]);
    Stream* secondParentStream = falseModel->StreamList_().front();
    falseModel->ModelRemoveStream(secondParentStream);
    root->streams_.push_back(secondParentStream);
    secondParentStream->SetModel(root);
    std::vector<TraceEvent> groupedRecords;
    for (Stream* const stm : root->StreamList_()) {
        (void)stm->CollectTraceEventsForModelStm(groupedRecords, root->Id_(), 0.0, 0U);
    }
    const char* path = "/tmp/rt_cond_debug_tracks_950.json";
    const rtError_t printRet = root->ModelDebugJsonPrint(path, 0U);
    root->ModelRemoveStream(secondParentStream);
    falseModel->ModelPushFrontStream(secondParentStream);
    secondParentStream->SetModel(falseModel);
    ASSERT_EQ(printRet, RT_ERROR_NONE);
    ASSERT_EQ(groupedRecords.size(), records.size());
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
    ASSERT_EQ(sortRecords.size(), 4U);
    const size_t streamRecordIndices[] = {0U, 2U, 4U, 12U};
    for (size_t i = 0U; i < sortRecords.size(); ++i) {
        EXPECT_EQ(sortRecords[i]["name"].get<std::string>(), "thread_sort_index");
        EXPECT_EQ(sortRecords[i]["pid"].get<std::string>(), records[streamRecordIndices[i]].pid);
        EXPECT_EQ(sortRecords[i]["tid"].get<std::string>(), groupedRecords[streamRecordIndices[i]].tid);
        EXPECT_EQ(sortRecords[i]["args"]["sort_index"].get<uint32_t>(), i);
    }
    ASSERT_EQ(taskRecords.size(), groupedRecords.size());
    for (size_t i = 0U; i < groupedRecords.size(); ++i) {
        EXPECT_EQ(taskRecords[i]["ph"].get<std::string>(), "X");
        EXPECT_EQ(taskRecords[i]["pid"].get<std::string>(), groupedRecords[i].pid);
        EXPECT_EQ(taskRecords[i]["tid"].get<std::string>(), groupedRecords[i].tid);
        EXPECT_DOUBLE_EQ(taskRecords[i]["ts"].get<double>(), groupedRecords[i].ts);
        EXPECT_DOUBLE_EQ(taskRecords[i]["dur"].get<double>(), groupedRecords[i].dur);
        EXPECT_EQ(taskRecords[i]["args"]["Model Id"].get<uint32_t>(), groupedRecords[i].args.modelId);
        if (groupedRecords[i].args.parentGraphId == MAX_UINT32_NUM) {
            EXPECT_EQ(taskRecords[i]["args"].count("Parent model id"), 0U);
        } else {
            EXPECT_EQ(taskRecords[i]["args"]["Parent model id"].get<uint32_t>(), groupedRecords[i].args.parentGraphId);
        }
        if (groupedRecords[i].args.taskType == "CONDITIONAL_NODE") {
            EXPECT_EQ(
                taskRecords[i]["args"].value("Sub model id", std::string{}), groupedRecords[i].args.subGraphIdList);
        } else {
            EXPECT_EQ(taskRecords[i]["args"].count("Sub model id"), 0U);
        }
    }

    ret = rtModelDestroy(parentModelResult);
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

TEST_F(DavidCondHandleTest, CheckCaptureModelSupportCondOp_RequiresConditionFirmwareFeature)
{
    GlobalMockObject::reset();

    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_ACLGRAPH_COND_OP))
        .will(returnValue(false));

    EXPECT_FALSE(device_->CheckFeatureSupport(TS_FEATURE_ACLGRAPH_COND_OP));

    rtError_t ret = CheckCaptureModelSupportCondOp(device_);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(DavidCondHandleTest, CheckCaptureModelSupportCondOp_PropagatesSoftwareSqError)
{
    GlobalMockObject::reset();
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    EXPECT_EQ(CheckCaptureModelSupportCondOp(device_), RT_ERROR_DRV_NOT_SUPPORT);
}

TEST_F(DavidCondHandleTest, FindStreamIdInSubModels_FoundInNestedSubModel)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    Context* currentCtx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(currentCtx, nullptr);

    auto* parentModel = new CaptureModel(RT_MODEL_CAPTURE_MODEL);
    parentModel->context_ = currentCtx;
    parentModel->SetSoftwareSqEnable();

    auto* subModel = new CaptureModel(RT_MODEL_CAPTURE_MODEL);
    subModel->context_ = currentCtx;
    subModel->SetSubCaptureModelEnable();
    subModel->SetSoftwareSqEnable();

    auto* nestedModel = new CaptureModel(RT_MODEL_CAPTURE_MODEL);
    nestedModel->context_ = currentCtx;
    nestedModel->SetSubCaptureModelEnable();
    nestedModel->SetSoftwareSqEnable();

    auto* outerCond = new CondHandle(parentModel, static_cast<rtCondHandleFlag_t>(0));
    auto* innerCond = new CondHandle(subModel, static_cast<rtCondHandleFlag_t>(0));
    outerCond->PushBackSubModel(subModel);
    innerCond->PushBackSubModel(nestedModel);
    parentModel->condHandleTaskMap_[std::make_tuple(-1, static_cast<uint16_t>(0))] = outerCond;
    subModel->condHandleTaskMap_[std::make_tuple(-1, static_cast<uint16_t>(0))] = innerCond;

    auto* nestedStream = new Stream(device_, 0);
    nestedStream->sqId_ = 10U;
    nestedStream->streamId_ = 5;
    nestedModel->ModelPushFrontStream(nestedStream);

    EXPECT_EQ(FindStreamIdInSubModels(parentModel, 10U), 5U);
    EXPECT_EQ(FindStreamIdInSubModels(parentModel, 11U), UINT32_MAX);

    nestedModel->ModelRemoveStream(nestedStream);
    outerCond->GetSubCaptureModels().clear();
    innerCond->GetSubCaptureModels().clear();
    parentModel->condHandleTaskMap_.clear();
    subModel->condHandleTaskMap_.clear();

    delete nestedStream;
    delete innerCond;
    delete outerCond;
    delete nestedModel;
    delete subModel;
    delete parentModel;

    ret = rtCtxDestroy(ctx);
    ASSERT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, ConstructMemWaitValueInstr2ExWithDynamicProf_8bit_size)
{
    RtStarsMemWaitValueInstrFcParaWithDynamicProf fcPara = {};
    fcPara.devAddr = 0x1000;
    fcPara.value = 0x1;
    fcPara.maxLoop = 50;
    fcPara.sqIdMemAddr = 0x2000;
    fcPara.profSwitchAddr = 0x3000;
    fcPara.profSwitchValue = 0x1;
    fcPara.profDisableAddr = 0x4000;
    fcPara.swapBufferProfCfgAddr = 0x5000;
    fcPara.swapBufferBaseAddr = 0x6000;
    fcPara.swapBufferUpdateAddr = 0x7000;
    fcPara.sqSwapShift = 4;
    fcPara.swapBufferProfCfgOffset = 8;
    fcPara.swapBufferUpdateValue = 0x80000000;
    fcPara.sqId = 1;
    fcPara.flag = RT_NOT_EQUAL;
    fcPara.sqHeadPre = 0;
    fcPara.awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT;

    RtStarsMemWaitValueLastInstrFcExWithDynamicProf fcEx = {};
    ConstructMemWaitValueInstr2ExWithDynamicProf(fcEx, fcPara);
}

TEST_F(TaskTestDavid, CpuKernelLaunchForAicpuStream)
{
    rtStream_t streamHandle = nullptr;
    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stm, nullptr);
    stm->flags_ = RT_STREAM_AICPU;

    void* memBase = reinterpret_cast<void*>(100);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(ProcAicpuTask).stubs().will(returnValue(RT_ERROR_NONE));

    uint64_t stubArgs = 0x1234567890;
    char soName[] = "libDvpp.so";
    char kernelName[] = "DvppResize";
    rtKernelLaunchNames_t name = {soName, kernelName, ""};
    rtArgsEx_t argsInfo = {};
    argsInfo.args = static_cast<void*>(&stubArgs);
    argsInfo.argsSize = sizeof(stubArgs);

    rtError_t error = StreamLaunchCpuKernel(&name, 1, &argsInfo, stm, RT_KERNEL_HOST_ONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtKernelLaunchNames_t nullName = {nullptr, nullptr, ""};
    error = StreamLaunchCpuKernel(&nullName, 1, &argsInfo, stm, RT_KERNEL_HOST_ONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stm->flags_ = RT_STREAM_DEFAULT;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stm->taskResMang_));
    taskResMang->ResetTaskRes();
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, CpuKernelLaunchForAicpuStreamFail)
{
    rtStream_t streamHandle = nullptr;
    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stm, nullptr);
    stm->flags_ = RT_STREAM_AICPU;

    void* memBase = reinterpret_cast<void*>(100);
    MOCKER(memcpy_s).stubs().will(returnValue(0));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device_->Driver_()), &NpuDriver::DevMemAllocWithBackupFlag)
        .stubs()
        .with(outBoundP(&memBase, sizeof(memBase)), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(ProcAicpuTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    uint64_t stubArgs = 0x1234567890;
    char soName[] = "libDvpp.so";
    char kernelName[] = "DvppResize";
    rtKernelLaunchNames_t name = {soName, kernelName, ""};
    rtArgsEx_t argsInfo = {};
    argsInfo.args = static_cast<void*>(&stubArgs);
    argsInfo.argsSize = sizeof(stubArgs);

    rtError_t error = StreamLaunchCpuKernel(&name, 1, &argsInfo, stm, RT_KERNEL_HOST_ONLY);
    EXPECT_NE(error, RT_ERROR_NONE);

    stm->flags_ = RT_STREAM_DEFAULT;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stm->taskResMang_));
    taskResMang->ResetTaskRes();
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, CpuKernelLaunchWithDeviceArgs)
{
    char kernelName[] = "CheckKernelSupported";
    rtKernelLaunchNames_t name = {nullptr, kernelName, kernelName};
    void* const devArgs = reinterpret_cast<void*>(0x1000UL);
    rtArgsEx_t argsInfo = {};
    argsInfo.args = devArgs;
    argsInfo.argsSize = sizeof(uint64_t);
    argsInfo.isNoNeedH2DCopy = 1U;
    g_expectedAicpuDeviceArgs = devArgs;
    MOCKER(DavidSendTask).stubs().will(invoke(DavidSendAicpuTaskStub));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(StreamLaunchCpuKernel(&name, 1U, &argsInfo, stream_, RT_KERNEL_DEFAULT), RT_ERROR_NONE);
    static_cast<TaskResManageDavid*>(stream_->taskResMang_)->ResetTaskRes();
    g_expectedAicpuDeviceArgs = nullptr;
}

TEST_F(TaskTestDavid, CpuKernelLaunchWithDeviceArgsSendFail)
{
    char kernelName[] = "CheckKernelSupported";
    rtKernelLaunchNames_t name = {nullptr, kernelName, kernelName};
    void* const devArgs = reinterpret_cast<void*>(0x1000UL);
    rtArgsEx_t argsInfo = {};
    argsInfo.args = devArgs;
    argsInfo.argsSize = sizeof(uint64_t);
    argsInfo.isNoNeedH2DCopy = 1U;
    TaskResManageDavid* const taskRes = static_cast<TaskResManageDavid*>(stream_->taskResMang_);
    const uint32_t tail = taskRes->GetResTail();
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(StreamLaunchCpuKernel(&name, 1U, &argsInfo, stream_, RT_KERNEL_DEFAULT), RT_ERROR_DRV_ERR);
    EXPECT_EQ(taskRes->GetResTail(), tail);
}

TEST_F(TaskTestDavid, KernelLaunchExForAicpuStream)
{
    rtStream_t streamHandle = nullptr;
    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stm, nullptr);
    stm->flags_ = RT_STREAM_AICPU;

    MOCKER(ProcAicpuTask).stubs().will(returnValue(RT_ERROR_NONE));

    uint64_t stubArgs = 0x1234567890;
    auto args = static_cast<void*>(&stubArgs);
    auto argsSize = sizeof(stubArgs);
    rtError_t error = StreamLaunchKernelEx(args, argsSize, RT_KERNEL_DEFAULT, stm);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stm->flags_ = RT_STREAM_DEFAULT;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stm->taskResMang_));
    taskResMang->ResetTaskRes();
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, KernelLaunchExForAicpuStreamFail)
{
    rtStream_t streamHandle = nullptr;
    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stm, nullptr);
    stm->flags_ = RT_STREAM_AICPU;

    MOCKER(ProcAicpuTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    uint64_t stubArgs = 0x1234567890;
    auto args = static_cast<void*>(&stubArgs);
    auto argsSize = sizeof(stubArgs);
    rtError_t error = StreamLaunchKernelEx(args, argsSize, RT_KERNEL_DEFAULT, stm);
    EXPECT_NE(error, RT_ERROR_NONE);

    stm->flags_ = RT_STREAM_DEFAULT;
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stm->taskResMang_));
    taskResMang->ResetTaskRes();
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TaskTestDavid, StreamLaunchKernelV2ForDavid)
{
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    ASSERT_NE(kernel, nullptr);

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    rtStreamLaunchKernelV2ExtendArgs_t extendArgs = {};
    extendArgs.argsInfo = &argsInfo;

    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    rtError_t error = StreamLaunchKernelV2(kernel, 8, stream_, &extendArgs, true);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(TaskTestDavid, StreamLaunchKernelV2ForDavid_NullProgram)
{
    Kernel* kernel = new (std::nothrow) Kernel("", 0UL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    ASSERT_NE(kernel, nullptr);

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    rtStreamLaunchKernelV2ExtendArgs_t extendArgs = {};
    extendArgs.argsInfo = &argsInfo;

    rtError_t error = StreamLaunchKernelV2(kernel, 8, stream_, &extendArgs, true);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(TaskTestDavid, StreamLaunchSimtArgsArrayDispatchToLoadSimtArgsFromArray)
{
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    ASSERT_NE(kernel, nullptr);
    kernel->SetParamTotalSize(0);

    ASSERT_EQ(stream_->CreateStreamArgRes(), RT_ERROR_NONE);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsArray = nullptr;
    simtArgs.dynUbufSize = 0;

    TaskCfg taskCfg = {};
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    UbArgManage* argManage = static_cast<UbArgManage*>(static_cast<DavidStream*>(stream_)->ArgManagePtr());
    MOCKER_CPP_VIRTUAL(argManage, &UbArgManage::LoadSimtArgsFromArray).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = StreamLaunchSimtArgsArray(kernel, 8, stream_, &simtArgs, taskCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stream_->ReleaseStreamArgRes();
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stream_->taskResMang_));
    taskResMang->ResetTaskRes();
    delete kernel;
}

TEST_F(TaskTestDavid, StreamLaunchSimtArgsHostDispatchToLoadSimtHostArgs)
{
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Program* program = &stubProg;
    Kernel* kernel = new (std::nothrow) Kernel("", 0UL, program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    ASSERT_NE(kernel, nullptr);
    kernel->SetParamTotalSize(0);

    ASSERT_EQ(stream_->CreateStreamArgRes(), RT_ERROR_NONE);

    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.hostArgs = nullptr;
    simtArgs.argsSize = 0;
    simtArgs.placeHolderArray = nullptr;
    simtArgs.placeHolderNum = 0;
    simtArgs.dynUbufSize = 0;

    TaskCfg taskCfg = {};
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    UbArgManage* argManage = static_cast<UbArgManage*>(static_cast<DavidStream*>(stream_)->ArgManagePtr());
    MOCKER_CPP_VIRTUAL(argManage, &UbArgManage::LoadSimtHostArgs).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = StreamLaunchSimtArgsHost(kernel, 8, stream_, &simtArgs, taskCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stream_->ReleaseStreamArgRes();
    TaskResManageDavid* taskResMang = ((TaskResManageDavid*)(stream_->taskResMang_));
    taskResMang->ResetTaskRes();
    delete kernel;
}

TEST_F(TaskTestDavid, SimtSchedulingCountCapsSqeAndPreservesLogicalDimensions)
{
    struct GridCase {
        rtDim3 grid;
        uint32_t expected;
    };
    const GridCase cases[] = {
        {{1U, 1U, 1U}, 1U},         {{65534U, 1U, 1U}, 65534U},     {{257U, 255U, 1U}, 65535U},
        {{65536U, 1U, 1U}, 65535U}, {{65536U, 2U, 32768U}, 65535U}, {{INT32_MAX, UINT16_MAX, UINT16_MAX}, 65535U},
    };
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("simt", 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    for (const auto& value : cases) {
        SCOPED_TRACE(value.grid.x);
        TaskInfo task = {};
        InitByStream(&task, stream_);
        const uint32_t count = GetSimtLaunchBlockDim(value.grid);
        EXPECT_EQ(count, value.expected);
        AicTaskInit(&task, &kernel, kernel.GetKernelAttrType(), static_cast<uint16_t>(count), nullptr, false);
        task.u.aicTaskInfo.kernel = &kernel;
        task.u.aicTaskInfo.gridDim = value.grid;
        task.u.aicTaskInfo.blockDim = {1U, 1U, 1U};
        task.u.aicTaskInfo.simtParamOffset = SIMT_IMPLICIT_PARAM_SIZE;
        rtDavidSqe_t sqe = {};
        TaskSqeInfo sqeInfo = {};
        ToConstructSqe(&task, &sqe, sqeInfo);
        EXPECT_EQ(sqe.aicAivSqe.header.blockDim, value.expected);
        EXPECT_EQ(sqe.aicAivSqe.groupDim, value.expected == 1U ? 1U : 2U);
        EXPECT_EQ(sqe.aicAivSqe.groupBlockdim, (value.expected + 1U) / 2U);
        EXPECT_EQ(task.u.aicTaskInfo.gridDim.x, value.grid.x);
        EXPECT_EQ(task.u.aicTaskInfo.gridDim.y, value.grid.y);
        EXPECT_EQ(task.u.aicTaskInfo.gridDim.z, value.grid.z);
    }
    // The helper runs before API validation and must also be safe for invalid inputs.
    EXPECT_EQ(GetSimtLaunchBlockDim({UINT32_MAX, UINT32_MAX, UINT32_MAX}), UINT16_MAX);
    EXPECT_EQ(GetSimtLaunchBlockDim({0U, 1U, 1U}), 0U);
    EXPECT_EQ(GetSimtLaunchBlockDim({1U, 0U, 1U}), 0U);
    EXPECT_EQ(GetSimtLaunchBlockDim({UINT32_MAX, UINT32_MAX, 0U}), 0U);
}

TEST_F(TaskTestDavid, SimtLaunchAndSetCachesRetainLargeGrid)
{
    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("simt", 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetParamCount(0U);
    kernel.SetParamTotalSize(0U);
    const rtDim3 grid = {65536U, 2U, 32768U};
    const rtDim3 block = {8U, 8U, 32U};
    uint64_t hostArgs = 0x12345678ULL;
    SimtArgsArray array = {};
    array.gridDim = grid;
    array.blockDim = block;
    SimtArgsHost host = {};
    host.gridDim = grid;
    host.blockDim = block;
    host.hostArgs = &hostArgs;
    host.argsSize = sizeof(hostArgs);
    TaskUpdateInfo update = {};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    AicTaskInit(&task, &kernel, kernel.GetKernelAttrType(), UINT16_MAX, nullptr, false);
    task.u.aicTaskInfo.kernel = &kernel;
    task.u.aicTaskInfo.simtParamOffset = SIMT_IMPLICIT_PARAM_SIZE;
    task.updateInfo = &update;
    CaptureModel model;
    model.context_ = stream_->Context_();
    Model* previousModel = stream_->Model_();
    const auto previousStatus = stream_->GetCaptureStatus();
    stream_->SetModel(&model);
    stream_->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    for (const bool hostForm : {false, true}) {
        rtStreamLaunchKernelV2ExtendArgs_t extend = {};
        extend.simtArgsArray = hostForm ? nullptr : &array;
        extend.simtArgsHost = hostForm ? &host : nullptr;
        EXPECT_EQ(SetKernelLaunchParams(stream_, nullptr, task, &extend), RT_ERROR_NONE);
        EXPECT_EQ(update.latestParams.u.simtKernelUpdateParams.numBlocks, UINT16_MAX);
        EXPECT_EQ(update.latestParams.u.simtKernelUpdateParams.gridDim.x, grid.x);
        FreeKernelUpdateInfoBuffers(update.latestParams.u.simtKernelUpdateParams);
        update.latestParams = {};

        rtTaskParams params = {};
        params.type = RT_TASK_SIMT_KERNEL;
        auto& simt = params.simtKernelTaskParams;
        simt.gridDimX = grid.x;
        simt.gridDimY = grid.y;
        simt.gridDimZ = grid.z;
        simt.blockDimX = block.x;
        simt.blockDimY = block.y;
        simt.blockDimZ = block.z;
        simt.argsType = hostForm ? RT_KERNEL_ARGS_HOST_BUFFER : RT_KERNEL_ARGS_ARRAY;
        if (hostForm) {
            simt.hostBuffer.hostArgs = &hostArgs;
            simt.hostBuffer.hostArgsSize = sizeof(hostArgs);
        }
        EXPECT_EQ(CacheSimtKernelTaskParams(&task, &params, &kernel), RT_ERROR_NONE);
        EXPECT_EQ(update.latestParams.u.simtKernelUpdateParams.numBlocks, UINT16_MAX);
        update.latestParams.isValid = 1U;
        rtTaskParams result = {};
        EXPECT_EQ(GetSimtKernelTaskParams(&task, &result), RT_ERROR_NONE);
        EXPECT_EQ(result.simtKernelTaskParams.gridDimX, grid.x);
        EXPECT_EQ(result.simtKernelTaskParams.gridDimY, grid.y);
        EXPECT_EQ(result.simtKernelTaskParams.gridDimZ, grid.z);
        EXPECT_EQ(result.simtKernelTaskParams.blockDimX, block.x);
        EXPECT_EQ(result.simtKernelTaskParams.blockDimY, block.y);
        EXPECT_EQ(result.simtKernelTaskParams.blockDimZ, block.z);
        FreeKernelUpdateInfoBuffers(update.latestParams.u.simtKernelUpdateParams);
        update.latestParams = {};
    }
    task.updateInfo = nullptr;
    stream_->SetCaptureStatus(previousStatus);
    stream_->SetModel(previousModel);
}

TEST_F(TaskTestDavid, HandleTaskGroupUpdateUnsupportedFlag)
{
    rtError_t error = RT_ERROR_NONE;
    TaskInfo* result = stream_->HandleTaskGroupUpdate(TS_TASK_TYPE_RESERVED, UpdateTaskFlag::NOT_SUPPORT, error);
    EXPECT_EQ(result, nullptr);
    EXPECT_EQ(error, RT_ERROR_TASK_NOT_SUPPORT);
}

TEST_F(TaskTestDavid, AllocCaptureTaskByTaskResAllocFail)
{
    rtStream_t stream;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    Stream* captureStm = stm;
    stm->UpdateCaptureStream(captureStm);
    stm->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);

    MOCKER_CPP(&TaskResManageDavid::AllocTaskInfoAndPos).stubs().will(returnValue(RT_ERROR_TASKRES_QUEUE_FULL));

    TaskInfo* task = nullptr;
    rtError_t ret = AllocCaptureTaskByTaskRes(captureStm, 1U, &task);
    EXPECT_EQ(ret, RT_ERROR_TASKRES_QUEUE_FULL);
    EXPECT_EQ(task, nullptr);

    stm->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_NONE);
    stm->UpdateCaptureStream(nullptr);
    rtStreamDestroy(stream);
}

TEST_F(TaskTestDavid, AllocTaskSn_DefaultHookUsesProcessSequence)
{
    Runtime* const runtime = Runtime::Instance();
    // This target uses the David runtime, whose task SN hook must remain unset.
    EXPECT_EQ(runtime->allocTaskSnHook_, nullptr);
    TaskInfo task = {};
    task.stream = stream_;
    task.id = 17U;
    uint32_t first = 0U;
    uint32_t second = 0U;
    runtime->AllocTaskSn(&task, first);
    runtime->AllocTaskSn(&task, second);
    EXPECT_EQ(second, (first + 1U) & 0x7FFFFFFFU);
}

TEST_F(TaskTestDavid, GetModelTaskId_PreservesPlatformSemantics)
{
    Runtime* const runtime = Runtime::Instance();
    EXPECT_EQ(runtime->allocTaskSnHook_, nullptr);
    TaskInfo task = {};
    task.id = 17U;
    task.taskSn = 0x00110007U;
    EXPECT_EQ(runtime->GetModelTaskId(task), 0x00110007U);
    EXPECT_EQ(task.taskSn, 0x00110007U);
}

TEST_F(TaskTestDavid, GetExceptionTaskId_PreservesFullTaskSn)
{
    Runtime* const runtime = Runtime::Instance();
    EXPECT_EQ(runtime->allocTaskSnHook_, nullptr);
    TaskInfo task = {};
    task.id = 17U;
    for (const uint32_t taskSn : {0U, 5U, 0x00110007U, 0x7FFFFFFFU}) {
        task.taskSn = taskSn;
        EXPECT_EQ(runtime->GetExceptionTaskId(task), taskSn);
        EXPECT_EQ(task.taskSn, taskSn);
    }
}

TEST_F(TaskTestDavid, GetDvppReportTaskId_PreservesFullTaskSn)
{
    Runtime* const runtime = Runtime::Instance();
    EXPECT_EQ(runtime->allocTaskSnHook_, nullptr);
    for (const uint32_t taskSn : {0U, 5U, 0x00110007U, 0x7FFFFFFFU}) {
        EXPECT_EQ(runtime->GetDvppReportTaskId(taskSn), taskSn);
    }
}

TEST_F(TaskTestDavid, SqExecTimesAddrTaskConstructsAllocateAndFreeSqe)
{
    for (const bool freeFlag : {false, true}) {
        const uint64_t address = freeFlag ? 0ULL : 0x123456789ABCULL;
        TaskInfo task = {};
        InitByStream(&task, stream_);
        task.id = 19U;
        task.taskSn = 37U;
        ASSERT_EQ(SqExecTimesAddrTaskInit(&task, address, freeFlag), RT_ERROR_NONE);
        EXPECT_EQ(task.type, TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR);
        EXPECT_EQ(task.u.sqExecTimesAddrTask.execTimesAddr, address);
        EXPECT_EQ(task.u.sqExecTimesAddrTask.freeFlag, freeFlag);

        rtDavidSqe_t sqe = {};
        ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(sqe.phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(sqe.phSqe.header.preP, 1U);
        EXPECT_EQ(sqe.phSqe.taskType, TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR);
        EXPECT_EQ(sqe.phSqe.header.taskId, task.taskSn);
        EXPECT_EQ(sqe.phSqe.u.sqExecTimesAddrInfo.addr, address);
        EXPECT_EQ(sqe.phSqe.u.sqExecTimesAddrInfo.freeFlag, freeFlag);
    }
}

TEST_F(TaskTestDavid, SqExecTimesAddrRejectsNullDeviceAndMissingSvm)
{
    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(nullptr), RT_ERROR_DEVICE_NULL);
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(nullptr), RT_ERROR_DEVICE_NULL);
    Device* const dev = device_;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetSqExecTimesSvmBaseAddr_).stubs().will(returnValue(static_cast<void*>(nullptr)));
    MOCKER_CPP(&Stream::AllocTask).expects(never());
    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(dev), RT_ERROR_DRV_MEMORY);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, SqExecTimesAddrRejectsMissingControlStream)
{
    Device* const dev = device_;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlSQStream).stubs().will(returnValue(static_cast<Stream*>(nullptr)));
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_STREAM_NULL);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, SqExecTimesAddrAllocateUsesStreamTaskEntry)
{
    Device* const dev = device_;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    uint16_t svm = 0U;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetSqExecTimesSvmBaseAddr_).stubs().will(returnValue(static_cast<void*>(&svm)));
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlSQStream).stubs().will(returnValue(stream_));
    MOCKER_CPP(&Stream::AllocTask)
        .expects(once())
        .with(mockcpp::any(), eq(TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR))
        .will(returnValue(&task));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).expects(once()).with(eq(&task), eq(stream_)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(dev), RT_ERROR_NONE);
    EXPECT_EQ(task.u.sqExecTimesAddrTask.execTimesAddr, RtPtrToValue(&svm));
    EXPECT_EQ(task.u.sqExecTimesAddrTask.freeFlag, false);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, SqExecTimesAddrFreeUsesStreamTaskEntry)
{
    Device* const dev = device_;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlSQStream).stubs().will(returnValue(stream_));
    MOCKER_CPP(&Stream::AllocTask)
        .expects(once())
        .with(mockcpp::any(), eq(TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR))
        .will(returnValue(&task));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).expects(once()).with(eq(&task), eq(stream_)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_NONE);
    EXPECT_EQ(task.u.sqExecTimesAddrTask.execTimesAddr, 0ULL);
    EXPECT_EQ(task.u.sqExecTimesAddrTask.freeFlag, true);
    GlobalMockObject::verify();
}

// Fail allocation, initialization, submission and synchronization independently.
class SqExecTimesAddrFailureDavid : public TaskTestDavid, public testing::WithParamInterface<int> {};

TEST_P(SqExecTimesAddrFailureDavid, PropagatesFailureAndRecyclesOnlyOwnedTask)
{
    const int stage = GetParam();
    Device* const dev = device_;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_SQ_EXEC_TIMES_ADDR;
    MOCKER_CPP_VIRTUAL(dev, &Device::GetCtrlSQStream).stubs().will(returnValue(stream_));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    if (stage == 0) {
        MOCKER_CPP(&Stream::AllocTask)
            .expects(once())
            .with(mockcpp::any(), mockcpp::any(), outBound(RT_ERROR_STREAM_FULL))
            .will(returnValue(static_cast<TaskInfo*>(nullptr)));
        MOCKER(DavidSendTask).expects(never());
        MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(never());
        EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_STREAM_FULL);
        GlobalMockObject::verify();
        return;
    }
    MOCKER_CPP(&Stream::AllocTask).expects(once()).will(returnValue(&task));
    MOCKER(TaskRollBack).expects(exactly(stage == 3 ? 0 : 1)).with(eq(stream_), eq(static_cast<uint32_t>(task.id)));
    if (stage == 1) {
        MOCKER(SqExecTimesAddrTaskInit).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
        MOCKER(DavidSendTask).expects(never());
    } else {
        MOCKER(DavidSendTask).expects(once()).will(returnValue(stage == 2 ? RT_ERROR_DRV_ERR : RT_ERROR_NONE));
    }
    if (stage == 3) {
        MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    } else {
        MOCKER_CPP_VIRTUAL(stream_, &Stream::Synchronize).expects(never());
    }
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(dev), RT_ERROR_DRV_ERR);
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(SqExecTimesAddr, SqExecTimesAddrFailureDavid, testing::Values(0, 1, 2, 3));

TEST_F(TaskTestDavid, SqExecTimesAddrRejectedStreamDoesNotAllocateTask)
{
    const Stream* const expectedStream = stream_;
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).stubs().will(returnValue(stream_));
    MOCKER(CheckTaskCanSend).expects(once()).with(eq(expectedStream)).will(returnValue(RT_ERROR_STREAM_ABORT));
    MOCKER_CPP(&Stream::AllocTask).expects(never());
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(device_), RT_ERROR_STREAM_ABORT);
    GlobalMockObject::verify();
}

TEST_F(TaskTestDavid, TimestampRegisterMapping)
{
    auto* const device = static_cast<RawDevice*>(device_);
    const uint64_t oldBase = device->starsRegBaseAddr_;
    const DevProperties oldProperties = device->GetDevProperties();
    ScopeGuard restore([&]() {
        device->starsRegBaseAddr_ = oldBase;
        device->RefreshDevProperties(oldProperties);
    });
    device->starsRegBaseAddr_ = 0x80000000ULL;
    TimestampRegisterInfo info = {};
    ASSERT_EQ(GetTimestampRegisterInfo(device, info), RT_ERROR_NONE);
    EXPECT_EQ(info.syscntAddr, 0x800A1000ULL);
    EXPECT_EQ(info.ticksPerUs, 1000U);
    device->starsRegBaseAddr_ = 0ULL;
    EXPECT_EQ(GetTimestampRegisterInfo(device, info), RT_ERROR_FEATURE_NOT_SUPPORT);
    device->starsRegBaseAddr_ = 0x80000000ULL;
    DevProperties properties = oldProperties;
    properties.syscntConfig.ticksPerUs = 0U;
    device->RefreshDevProperties(properties);
    MOCKER(ConstructTimestampTaskFc).expects(never());
    EXPECT_EQ(
        rtWriteTimestampAndCountToMem(
            reinterpret_cast<void*>(0x10000ULL), 64U, reinterpret_cast<void*>(0x20000ULL), streamHandle_, 0U),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TaskTestDavid, TimestampTaskUsesDavidResultCallbacks)
{
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.type = TS_TASK_TYPE_WRITE_TIMESTAMP;
    const uint32_t expectedErrors[] = {
        TS_ERROR_TASK_EXCEPTION, TS_ERROR_TASK_BUS_ERROR,          TS_ERROR_TASK_TIMEOUT,
        TS_ERROR_TASK_SQE_ERROR, TS_ERROR_TASK_RES_CONFLICT_ERROR, TS_ERROR_TASK_SW_STATUS_ERROR};
    rtCqReport_t report = {};
    for (uint32_t bit = 0U; bit < sizeof(expectedErrors) / sizeof(expectedErrors[0]); ++bit) {
        task.errorCode = TS_SUCCESS;
        report.errorType = static_cast<uint8_t>(1U << bit);
        SetStarsResult(&task, report);
        EXPECT_EQ(task.errorCode, expectedErrors[bit]);
    }
    report.errorCode = TS_ERROR_TASK_TIMEOUT;
    SetStarsResult(&task, report);
    EXPECT_EQ(task.errorCode, TS_ERROR_TASK_TIMEOUT);
    task.errorCode = TS_SUCCESS;
    const uint32_t legacyResult = TS_ERROR_TASK_EXCEPTION;
    SetResult(&task, &legacyResult, sizeof(legacyResult));
    EXPECT_EQ(task.errorCode, TS_SUCCESS);
}

TEST_F(TaskTestDavid, TimestampTaskUsesOneCondSqeAndReleasesProgram)
{
    const TimestampRegisterInfo registerInfo = {0x800A1000ULL, 1000U};
    MOCKER(GetTimestampRegisterInfo)
        .stubs()
        .with(mockcpp::any(), outBound(registerInfo))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(CheckTaskCanSend).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(DavidSendTask).expects(once()).will(invoke(+[](TaskInfo* task, Stream* stream) {
        return stream->StarsAddTaskToStream(task, task->sqeNum);
    }));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(
        MemWriteTimestamp(
            reinterpret_cast<void*>(0x100000000ULL), 48U, reinterpret_cast<void*>(0x200000000ULL), stream_),
        RT_ERROR_NONE);
    TaskInfo* const task = stream_->taskResMang_->GetTaskInfo(stream_->GetLastTaskId());
    ASSERT_NE(task, nullptr);
    const ScopeGuard programGuard([task]() { WriteTimestampTaskUnInit(task); });
    ASSERT_NE(task->u.writeTimestampTask.baseFuncCallSvmMem, nullptr);
    rtDavidSqe_t sqe = {};
    EXPECT_EQ(GetSendSqeNum(task), 1U);
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.fuctionCallSqe.header.type, RT_DAVID_SQE_TYPE_COND);
    EXPECT_EQ(sqe.fuctionCallSqe.condsSubType, CONDS_SUB_TYPE_WRITE_TIMESTAMP);
    TryReclaimToTask(task);
    EXPECT_EQ(task->u.writeTimestampTask.baseFuncCallSvmMem, nullptr);
    EXPECT_TRUE(stream_->taskResMang_->IsEmpty());
    GlobalMockObject::verify();
}

// 复用同一组输入，检查提交各阶段的错误返回、解锁和任务回滚
class TimestampSubmitDavid : public TaskTestDavid, public testing::WithParamInterface<int> {};

TEST_P(TimestampSubmitDavid, ReturnsErrorAndRecyclesOnlyUnsubmittedTask)
{
    const int stage = GetParam(); // 0成功，1流不可用，2申请失败，3初始化失败，4发送失败，5后处理失败
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.id = 7U;
    const bool allocated = stage != 1 && stage != 2;
    const bool rollback = stage == 3 || stage == 4;
    MOCKER(GetTimestampRegisterInfo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(CheckTaskCanSend).expects(once()).will(returnValue(stage == 1 ? RT_ERROR_DRV_ERR : RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::StreamLock).expects(exactly(stage == 1 ? 0 : 1));
    MOCKER_CPP_VIRTUAL(stream_, &Stream::StreamUnLock).expects(exactly(stage == 1 ? 0 : 1));
    MOCKER_CPP(&Stream::AllocTask)
        .expects(exactly(stage == 1 ? 0 : 1))
        .with(mockcpp::any(), eq(TS_TASK_TYPE_WRITE_TIMESTAMP), outBound(RT_ERROR_DRV_ERR))
        .will(returnValue(stage == 2 ? static_cast<TaskInfo*>(nullptr) : &task));
    MOCKER(WriteTimestampTaskInit)
        .expects(exactly(allocated ? 1 : 0))
        .with(eq(&task), eq(reinterpret_cast<void*>(0x10000ULL)), eq(64U), eq(reinterpret_cast<void*>(0x20000ULL)))
        .will(returnValue(stage == 3 ? RT_ERROR_DRV_ERR : RT_ERROR_NONE));
    MOCKER(DavidSendTask)
        .expects(exactly(allocated && stage != 3 ? 1 : 0))
        .with(eq(&task), eq(stream_))
        .will(returnValue(stage == 4 ? RT_ERROR_DRV_ERR : RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc)
        .expects(exactly(stage == 0 || stage == 5 ? 1 : 0))
        .with(eq(stream_), eq(static_cast<uint32_t>(task.id)))
        .will(returnValue(stage == 5 ? RT_ERROR_DRV_ERR : RT_ERROR_NONE));
    MOCKER(TaskUnInitProc).expects(exactly(rollback ? 1 : 0)).with(eq(&task));
    MOCKER(TaskRollBack).expects(exactly(rollback ? 1 : 0)).with(eq(stream_), eq(static_cast<uint32_t>(task.id)));
    EXPECT_EQ(
        MemWriteTimestamp(reinterpret_cast<void*>(0x10000ULL), 64U, reinterpret_cast<void*>(0x20000ULL), stream_),
        stage == 0 ? RT_ERROR_NONE : RT_ERROR_DRV_ERR);
    if (allocated && stage != 3) {
        EXPECT_EQ(task.stmArgPos, static_cast<DavidStream*>(stream_)->GetArgPos());
    }
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(TimestampSubmit, TimestampSubmitDavid, testing::Values(0, 1, 2, 3, 4, 5));
