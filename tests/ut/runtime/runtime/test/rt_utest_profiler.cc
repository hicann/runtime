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
#include <thread>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include "toolchain/prof_acl_api.h"
#define private public
#define protected public
#include "runtime.hpp"
#include "rt_unwrap.h"
#include "profiler.hpp"
#include "api_profile_decorator.hpp"
#include "api_profile_log_decorator.hpp"
#include "profile_log_record.hpp"
#include "profiler_struct.hpp"
#include "context.hpp"
#include "context_manage.hpp"
#include "raw_device.hpp"
#include "event.hpp"
#include "notify.hpp"
#include "stream.hpp"
#include "stars.hpp"
#include "hwts.hpp"
#include "api_impl.hpp"
#include "api_impl_rt_config.hpp"
#include "api_impl_device_topology.hpp"
#include "api_impl_kernel_args.hpp"
#include "kernel.hpp"
#include "program.hpp"
#include "api_impl.hpp"
#include "logger.hpp"
#include "profiling/prof_api.h"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "profiling_agent.hpp"
#include "onlineprof.hpp"
#include "data/elf.h"
#include "profile_log_record.hpp"
#include "npu_driver_record.hpp"
#undef protected
#undef private

using namespace testing;
using namespace cce::runtime;

namespace cce {
namespace runtime {
extern void FillKernelLaunchExtInfo(struct MsprofRuntimeTrack& runtimeTrack, const TaskInfo* const taskInfo);
extern void ChangeTrackDataTaskType(struct MsprofRuntimeTrack& runtimeTrack, const TaskInfo* const taskInfo);
extern bool FillRecordWaitTrackInfo(const TaskInfo& taskInfo, struct MsprofRuntimeTrack& runtimeTrack);
} // namespace runtime
} // namespace cce

Api* g_apiPtrOld = NULL;
MsprofCompactInfo g_lastRuntimeTrackV2 = {};

#define ENV_VAR_NAME "CCE_PROF_SWITCH"
#define PROF_SWITCH_ON "on"
#define PROF_SWITCH_OFF "off"

int32_t MsprofReporterCallbackStub(uint32_t moduleId, uint32_t type, void* data, uint32_t len)
{
    std::cout << "MsprofCtrlCallbackStub moduleId=" << moduleId << ", type=" << type << ", len=" << len << std::endl;
    return MSPROF_ERROR_NONE;
}

int32_t MsprofReportRuntimeTrackV2CaptureStub(uint32_t agingFlag, const VOID_PTR data, uint32_t length)
{
    if ((data != nullptr) && (length == sizeof(MsprofCompactInfo))) {
        g_lastRuntimeTrackV2 = *static_cast<const MsprofCompactInfo*>(data);
    }
    return MSPROF_ERROR_NONE;
}

void SetEnvVarOn() { setenv(ENV_VAR_NAME, PROF_SWITCH_ON, 1); }

void SetEnvVarOff() { setenv(ENV_VAR_NAME, PROF_SWITCH_OFF, 1); }

void SetProfilerOn()
{
    Runtime* runtime = ((Runtime*)Runtime::Instance());
    if (NULL != runtime) {
        SetEnvVarOn();
    }
    rtSetDevice(0);
}

void SetProfilerOff()
{
    rtDeviceReset(0);
    SetEnvVarOff();
}

static Context* GetPrimaryContextForProfiler(int32_t& devId)
{
    rtError_t error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RefObject<Context*>* refObject = (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);
    return refObject->GetVal();
}

static void ReleasePrimaryContextForProfiler(int32_t devId)
{
    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

typedef enum {
    RT_PROF_TIMELINE_STATE_WAIT,
    RT_PROF_TIMELINE_STATE_RUN,
    RT_PROF_TIMELINE_STATE_COMPLETE,
    RT_PROF_TIMELINE_STATE_PENDING,
    RT_PROF_TIMELINE_STATE_BUTT
} rtProfTimelineState;

class ProfilerTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        SetProfilerOn();
        std::cout << "ProfilerTest SetUpTestCase" << std::endl;
    }

    static void TearDownTestCase()
    {
        std::cout << "ProfilerTest TearDownTestCase" << std::endl;
        SetProfilerOff();
    }

    virtual void SetUp()
    {
        rtError_t error = ((Runtime*)Runtime::Instance())->SetMsprofReporterCallback(MsprofReporterCallbackStub);
        EXPECT_EQ(error, ACL_RT_SUCCESS);
    }

    virtual void TearDown()
    {
        // TBD delete all tmp files
        GlobalMockObject::verify();
        // rtDeviceReset(0);
    }

    Runtime* runtime;
    Profiler* profiler;
    rtContext_t ctx_;
};

void SpiltReportPcs(
    void* buf, uint8_t len, rtTaskReport_t* rptPcs, uint8_t* pcsNum, uint16_t streamID, uint16_t taskID, uint16_t SQ_id,
    uint8_t packageType)
{
    uint8_t loopPcs = 0;
    uint8_t* loopBuf = (uint8_t*)buf;
    rtTaskReport_t* loopPcsptr = NULL;

    *pcsNum = len / sizeof(uint32_t);
    for (loopPcs = 0; loopPcs < *pcsNum; loopPcs++) {
        loopPcsptr = &rptPcs[loopPcs];
        memset_s(loopPcsptr, sizeof(rtTaskReport_t), 0, sizeof(rtTaskReport_t));
        loopPcsptr->streamID = streamID;
        loopPcsptr->taskID = taskID;
        loopPcsptr->SQ_id = SQ_id;
        loopPcsptr->packageType = packageType;
        if (0 == loopPcs) {
            loopPcsptr->SOP = 1;
        } else if (*pcsNum - 1 == loopPcs) {
            loopPcsptr->EOP = 1;
        } else {
            loopPcsptr->MOP = 1;
        }
        memcpy_s(&loopPcsptr->payLoad, sizeof(uint32_t), loopBuf + loopPcs * sizeof(uint32_t), sizeof(uint32_t));
    }
}

uint64_t g_streamTimestamp = 0;
uint32_t g_reportedApiTypes[4] = {};
uint32_t g_reportedApiTypeNum = 0;

void ResetReportedApiTypes()
{
    errno_t rc = memset_s(g_reportedApiTypes, sizeof(g_reportedApiTypes), 0, sizeof(g_reportedApiTypes));
    EXPECT_EQ(rc, EOK);
    g_reportedApiTypeNum = 0;
}

int32_t MsprofReportApiOrderStub(uint32_t nonPersistantFlag, const MsprofApi* api)
{
    UNUSED(nonPersistantFlag);
    if ((api != nullptr) && (g_reportedApiTypeNum < (sizeof(g_reportedApiTypes) / sizeof(g_reportedApiTypes[0])))) {
        g_reportedApiTypes[g_reportedApiTypeNum++] = api->type;
    }
    return MSPROF_ERROR_NONE;
}

void ClearApiProfContextStack(Profiler* profiler)
{
    ProfApiContext profApiContext{};
    while (profiler->PopProfApiContext(profApiContext)) {
    }
    profiler->GetProfApiData() = RuntimeProfApiData{};
    profiler->GetProfTaskTrackData() = TaskTrackInfo{};
}

void PrepareRuntimeProfCallApiTest(Profiler* profiler)
{
    ClearApiProfContextStack(profiler);
    ResetReportedApiTypes();
    profiler->SetTrackProfEnable(false);
    profiler->SetApiProfEnable(true);
}

void PrepareRuntimeProfDecoratorTest(Profiler* profiler)
{
    ClearApiProfContextStack(profiler);
    profiler->SetTrackProfEnable(false);
    profiler->SetApiProfEnable(true);
}

class ScopedRuntimeProfiler {
public:
    explicit ScopedRuntimeProfiler(Profiler* const profiler) : runtime_(Runtime::Instance()), oldProfiler_(nullptr)
    {
        if (runtime_ != nullptr) {
            oldProfiler_ = runtime_->profiler_;
            runtime_->profiler_ = profiler;
        }
    }

    ~ScopedRuntimeProfiler()
    {
        if (runtime_ != nullptr) {
            runtime_->profiler_ = oldProfiler_;
        }
    }

private:
    Runtime* runtime_;
    Profiler* oldProfiler_;
};

uint16_t GetExpectedRuntimeProfileDeviceId()
{
    int32_t curDeviceId = 0;
    const rtError_t error = Runtime::Instance()->GetCurrentDeviceId(&curDeviceId);
    if ((error == RT_ERROR_NONE) && (curDeviceId >= 0) && (curDeviceId <= static_cast<int32_t>(UINT16_MAX))) {
        return static_cast<uint16_t>(curDeviceId);
    }
    return static_cast<uint16_t>(UINT16_MAX);
}

class RuntimeProfTestApiImpl : public ApiImpl {
public:
    explicit RuntimeProfTestApiImpl(
        Context* const ctx = nullptr, const rtError_t getDeviceRet = RT_ERROR_INVALID_VALUE, const int32_t deviceId = 0)
        : ctx_(ctx), getDeviceRet_(getDeviceRet), deviceId_(deviceId)
    {}

    rtError_t ContextGetCurrent(Context** const ctx) override
    {
        if (ctx == nullptr) {
            return RT_ERROR_INVALID_VALUE;
        }
        *ctx = ctx_;
        return (ctx_ == nullptr) ? RT_ERROR_INVALID_VALUE : RT_ERROR_NONE;
    }

    rtError_t GetDevice(int32_t* const devId) override
    {
        if (devId == nullptr) {
            return RT_ERROR_INVALID_VALUE;
        }
        if (getDeviceRet_ != RT_ERROR_NONE) {
            return getDeviceRet_;
        }
        *devId = deviceId_;
        return RT_ERROR_NONE;
    }

private:
    Context* ctx_;
    rtError_t getDeviceRet_;
    int32_t deviceId_;
};

class UbSegmentDecoratorApiImpl : public RuntimeProfTestApiImpl {
public:
    rtError_t MemRegisterUbSegment(void* const addr, const size_t size) override
    {
        ++calls;
        lastAddr = addr;
        lastSize = size;
        return result;
    }

    rtError_t result = RT_ERROR_NONE;
    void* lastAddr = nullptr;
    size_t lastSize = 0U;
    uint32_t calls = 0U;
};

class UbSegmentDecoratorTest : public TestWithParam<rtError_t> {
protected:
    void SetUp() override
    {
        oldThreadId_ = Profiler::threadId_;
        oldSeq_ = Profiler::seq_;
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        Profiler::threadId_ = oldThreadId_;
        Profiler::seq_ = oldSeq_;
    }

private:
    uint32_t oldThreadId_ = 0U;
    uint32_t oldSeq_ = 0U;
};

TEST_P(UbSegmentDecoratorTest, BaseDecoratorPreservesArgumentsAndResult)
{
    UbSegmentDecoratorApiImpl impl;
    impl.result = GetParam();
    ApiDecorator decorator(&impl);
    uint8_t buffer[64] = {};

    EXPECT_EQ(decorator.MemRegisterUbSegment(buffer, sizeof(buffer)), GetParam());
    EXPECT_EQ(impl.lastAddr, buffer);
    EXPECT_EQ(impl.lastSize, sizeof(buffer));
    EXPECT_EQ(impl.calls, 1U);
}

TEST_P(UbSegmentDecoratorTest, ProfileDecoratorForwardsWithoutReporting)
{
    UbSegmentDecoratorApiImpl impl;
    impl.result = GetParam();
    Profiler localProfiler(&impl);
    localProfiler.SetApiProfEnable(true);
    ApiProfileDecorator decorator(&impl, &localProfiler);
    uint8_t buffer[64] = {};
    MOCKER(MsprofReportApi).expects(never());

    EXPECT_EQ(decorator.MemRegisterUbSegment(buffer, sizeof(buffer)), GetParam());
    EXPECT_EQ(impl.lastAddr, buffer);
    EXPECT_EQ(impl.lastSize, sizeof(buffer));
    EXPECT_EQ(impl.calls, 1U);
    EXPECT_EQ(localProfiler.GetTopProfApiContext(), nullptr);
}

TEST_P(UbSegmentDecoratorTest, ProfileLogDecoratorForwardsWithoutRecording)
{
    UbSegmentDecoratorApiImpl impl;
    impl.result = GetParam();
    Profiler localProfiler(&impl);
    ApiProfileLogDecorator decorator(&impl, &localProfiler);
    uint8_t buffer[64] = {};
    MOCKER_CPP(&ProfileLogRecord::PrintRecord).expects(never());

    EXPECT_EQ(decorator.MemRegisterUbSegment(buffer, sizeof(buffer)), GetParam());
    EXPECT_EQ(impl.lastAddr, buffer);
    EXPECT_EQ(impl.lastSize, sizeof(buffer));
    EXPECT_EQ(impl.calls, 1U);
}

INSTANTIATE_TEST_SUITE_P(
    UbSegmentRegistration, UbSegmentDecoratorTest, Values(RT_ERROR_NONE, RT_ERROR_DRV_NOT_SUPPORT));

class RuntimeProfSuccessApiImpl : public RuntimeProfTestApiImpl {
public:
    static constexpr uint64_t DEV_ADDR = 0x1000U;
    static constexpr uint64_t DEV_CACHED_ADDR = 0x1100U;
    static constexpr uint64_t HOST_ADDR = 0x1200U;
    static constexpr uint64_t HOST_CFG_ADDR = 0x1300U;
    static constexpr uint64_t MANAGED_ADDR = 0x1400U;
    static constexpr uint64_t NEW_DEV_ADDR = 0x1700U;

    explicit RuntimeProfSuccessApiImpl(Context* const ctx = nullptr) : RuntimeProfTestApiImpl(ctx) {}

    rtError_t DevMalloc(void** const devPtr, const uint64_t, const rtMemType_t, const uint16_t) override
    {
        if (devPtr != nullptr) {
            *devPtr = reinterpret_cast<void*>(DEV_ADDR);
        }
        return RT_ERROR_NONE;
    }

    rtError_t DevFree(void* const) override { return RT_ERROR_NONE; }

    rtError_t DevMallocCached(void** const devPtr, const uint64_t, const rtMemType_t, const uint16_t) override
    {
        if (devPtr != nullptr) {
            *devPtr = reinterpret_cast<void*>(DEV_CACHED_ADDR);
        }
        return RT_ERROR_NONE;
    }

    rtError_t ManagedMemAlloc(void** const ptr, const uint64_t, const uint32_t, const uint16_t) override
    {
        if (ptr != nullptr) {
            *ptr = reinterpret_cast<void*>(MANAGED_ADDR);
        }
        return RT_ERROR_NONE;
    }

    rtError_t ManagedMemFree(const void* const) override { return RT_ERROR_NONE; }

    rtError_t MemCopySync(
        void* const, const uint64_t, const void* const, const uint64_t, const rtMemcpyKind_t, const uint32_t) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t MemcpyAsync(
        void* const, const uint64_t, const void* const, const uint64_t, const rtMemcpyKind_t, Stream* const,
        const rtTaskCfgInfo_t* const, const rtD2DAddrCfgInfo_t* const, bool, const rtMemcpyConfig_t* const,
        MemcpyCaptureArgs* const) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t MemsetD32(void* const, const uint64_t, const uint32_t, const uint64_t) override { return RT_ERROR_NONE; }

    rtError_t MemsetD32Async(void* const, const uint64_t, const uint32_t, const uint64_t, Stream* const) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t MemSetSync(const void* const, const uint64_t, const uint32_t, const uint64_t) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t MemsetAsync(void* const, const uint64_t, const uint32_t, const uint64_t, Stream* const) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t MemCopy2DSync(
        void* const, const uint64_t, const void* const, const uint64_t, const uint64_t, const uint64_t,
        const rtMemcpyKind_t, const rtMemcpyKind) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t MemCopy2DAsync(
        void* const, const uint64_t, const void* const, const uint64_t, const uint64_t, const uint64_t, Stream* const,
        const rtMemcpyKind_t, const rtMemcpyKind) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t SetMemcpyDesc(
        rtMemcpyDesc_t, const void* const, const void* const, const size_t, const rtMemcpyKind,
        rtMemcpyConfig_t* const) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t DevMalloc(
        void** const devPtr, const uint64_t, rtMallocPolicy, rtMallocAdvise, const rtMallocConfig_t* const) override
    {
        if (devPtr != nullptr) {
            *devPtr = reinterpret_cast<void*>(NEW_DEV_ADDR);
        }
        return RT_ERROR_NONE;
    }

    rtError_t MemcpyBatch(void**, void**, size_t*, size_t, rtMemcpyBatchAttr*, size_t*, size_t, size_t*) override
    {
        return RT_ERROR_NONE;
    }

    rtError_t MemcpyBatchAsync(
        void** const, const size_t* const, void** const, const size_t* const, const size_t,
        const rtMemcpyBatchAttr* const, const size_t* const, const size_t, size_t* const, Stream* const) override
    {
        return RT_ERROR_NONE;
    }
};

TEST_F(ProfilerTest, SketchOneProcess)
{
    // MemcpyAsyncTask memTask;
    // DavinciKernelTask kernelTask;
    TaskInfo memTask = {};
    TaskInfo kernelTask = {};
    RawDevice* device = new RawDevice(0);
    EXPECT_NE(device, nullptr);
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;

    // api prof not enable
    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_MEMCPY_ASYNC);
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);

    // api prof enable
    profiler->SetApiProfEnable(true);

    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_MEMCPY_ASYNC, 64, RT_MEMCPY_HOST_TO_DEVICE);
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);

    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_SET_DEVICE);
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);

    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_rtProcessReport);
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);

    // task track
    profiler->ReportTaskTrack(&kernelTask, 0);

    profiler->SetTrackProfEnable(true);
    profiler->ReportTaskTrack(&kernelTask, 0);

    TaskTrackInfo& trackMngInfo = profiler->GetProfTaskTrackData();
    trackMngInfo.taskNum = 5;

    trackMngInfo = profiler->GetProfTaskTrackData();
    profiler->ReportTaskTrack(&kernelTask, 0);
    delete device;
}

TEST_F(ProfilerTest, MemCpyAsync)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    bool tmp = rt->isHaveDevice_;
    rt->isHaveDevice_ = true;
    profiler = rt->profiler_;
    // api and track prof enable
    profiler->SetApiProfEnable(true);
    profiler->SetTrackProfEnable(true);
    TaskInfo memTask = {};
    memTask.type = TS_TASK_TYPE_MEMCPY;
    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_MEMCPY_ASYNC);
    RuntimeProfApiData& profApiData = profiler->GetProfApiData();
    profApiData.entryTime = 1;
    // task track
    profiler->ReportTaskTrack(&memTask, 1);
    RuntimeProfTrackData trackData = profiler->GetProfTaskTrackData().trackBuff[0];
    EXPECT_EQ(trackData.compactInfo.timeStamp, 2);
    profiler->GetProfTaskTrackData().taskNum = 0;
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);
    rt->isHaveDevice_ = tmp;
}

TEST_F(ProfilerTest, ProfilerCallApiBeginEndDirectReportApiData)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).expects(once()).will(invoke(MsprofReportApiOrderStub));
    MOCKER(MsprofReportCompactInfo).expects(once()).will(returnValue(static_cast<int32_t>(MSPROF_ERROR_NONE)));

    profiler->CallApiBegin(RT_PROF_API_MEMCPY_ASYNC, 2048U, RT_MEMCPY_HOST_TO_DEVICE);
    ProfApiContext* const profApiContext = profiler->GetTopProfApiContext();
    ASSERT_NE(profApiContext, nullptr);
    EXPECT_TRUE(profApiContext->needReport);

    RuntimeProfApiData& profData = profApiContext->apiData;
    EXPECT_EQ(profData.magicNumber, static_cast<uint16_t>(MSPROF_DATA_HEAD_MAGIC_NUM));
    EXPECT_EQ(profData.dataTag, static_cast<uint16_t>(MSPROF_RUNTIME_DATA_TAG_API));
    EXPECT_EQ(profData.dataSize, 2048U);
    EXPECT_EQ(profData.memcpyDirection, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(profData.streamId, static_cast<uint32_t>(UINT16_MAX));
    EXPECT_EQ(profData.taskNum, 0U);
    EXPECT_EQ(profData.profileType, RT_PROF_API_MEMCPY_ASYNC);
    EXPECT_EQ(profData.extInfoCount, 0U);

    profiler->CallApiEnd(RT_ERROR_NONE);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    ASSERT_EQ(g_reportedApiTypeNum, 1U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_MEMCPY_ASYNC + RT_PROFILE_TYPE_API_BEGIN);

    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ProfilerCallApiEndWithEmptyStack)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    PrepareRuntimeProfCallApiTest(profiler);

    profiler->CallApiEnd(RT_ERROR_NONE, 0);

    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ProfilerCallApiEndReportsTaskTrack)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).expects(once()).will(invoke(MsprofReportApiOrderStub));
    MOCKER(MsprofReportCompactInfo).expects(once()).will(returnValue(static_cast<int32_t>(MSPROF_ERROR_NONE)));

    profiler->CallApiBegin(RT_PROF_API_MEMCPY_ASYNC);
    ProfApiContext* const profApiContext = profiler->GetTopProfApiContext();
    ASSERT_NE(profApiContext, nullptr);
    profApiContext->taskTrackInfo.taskNum = 1U;
    profApiContext->taskTrackInfo.trackBuff[0].isModel = 1U;

    profiler->CallApiEnd(RT_ERROR_NONE, 0);

    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    ASSERT_EQ(g_reportedApiTypeNum, 1U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_MEMCPY_ASYNC + RT_PROFILE_TYPE_API_BEGIN);
    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ProfilerCallApiEndStopsWhenTaskTrackReportFails)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).expects(never());
    MOCKER(MsprofReportCompactInfo).expects(once()).will(returnValue(static_cast<int32_t>(MSPROF_ERROR)));

    profiler->CallApiBegin(RT_PROF_API_MEMCPY_ASYNC);
    ProfApiContext* const profApiContext = profiler->GetTopProfApiContext();
    ASSERT_NE(profApiContext, nullptr);
    profApiContext->taskTrackInfo.taskNum = 1U;
    profApiContext->taskTrackInfo.trackBuff[0].isModel = 0U;

    profiler->CallApiEnd(RT_ERROR_NONE, 0);

    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    EXPECT_EQ(g_reportedApiTypeNum, 0U);
    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ProfilerCallApiBeginOffKeepsNestedStackPaired)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    ClearApiProfContextStack(profiler);

    profiler->SetApiProfEnable(false);
    profiler->CallApiBegin(RT_PROF_API_DEV_FREE);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);

    PrepareRuntimeProfCallApiTest(profiler);
    profiler->CallApiBegin(RT_PROF_API_STREAM_DESTROY);
    EXPECT_EQ(profiler->GetProfApiData().profileType, RT_PROF_API_STREAM_DESTROY);

    profiler->SetApiProfEnable(false);
    profiler->CallApiBegin(RT_PROF_API_DEV_FREE);
    ProfApiContext* const placeholderContext = profiler->GetTopProfApiContext();
    ASSERT_NE(placeholderContext, nullptr);
    EXPECT_FALSE(placeholderContext->needReport);
    profiler->CallApiEnd(RT_ERROR_NONE, 0);
    EXPECT_EQ(profiler->GetProfApiData().profileType, RT_PROF_API_STREAM_DESTROY);

    profiler->SetApiProfEnable(true);
    MOCKER(MsprofReportApi).expects(once()).will(invoke(MsprofReportApiOrderStub));
    profiler->CallApiEnd(RT_ERROR_NONE, 0);
    ASSERT_EQ(g_reportedApiTypeNum, 1U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_STREAM_DESTROY + RT_PROFILE_TYPE_API_BEGIN);

    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, RuntimeCallApiBeginEndForwardAndIgnoreNullProfiler)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    Profiler* const oldProfiler = rt->profiler_;
    ASSERT_NE(oldProfiler, nullptr);
    profiler = oldProfiler;

    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).expects(once()).will(invoke(MsprofReportApiOrderStub));
    rt->CallApiBegin(RT_PROF_API_SET_DEVICE);
    EXPECT_EQ(profiler->GetProfApiData().profileType, RT_PROF_API_SET_DEVICE);
    rt->CallApiEnd(RT_ERROR_NONE, 0);
    ASSERT_EQ(g_reportedApiTypeNum, 1U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_SET_DEVICE + RT_PROFILE_TYPE_API_BEGIN);

    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);

    rt->profiler_ = nullptr;
    rt->CallApiBegin(RT_PROF_API_DEV_FREE);
    rt->CallApiEnd(RT_ERROR_NONE, 0);
    rt->profiler_ = oldProfiler;
}

TEST_F(ProfilerTest, ApiImplRtConfigCtxSysParamOptKeepsErrorAndProfileOrder)
{
    Runtime* const rt = static_cast<Runtime*>(Runtime::Instance());
    profiler = rt->profiler_;
    ASSERT_NE(profiler, nullptr);
    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).stubs().will(invoke(MsprofReportApiOrderStub));

    ApiImplRtConfig apiImpl;
    int64_t configVal = 0;
    EXPECT_EQ(apiImpl.CtxSetSysParamOpt(SYS_OPT_RESERVED, 0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(g_reportedApiTypeNum, 0U);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);

    EXPECT_EQ(apiImpl.CtxSetSysParamOpt(SYS_OPT_DETERMINISTIC, 2), RT_ERROR_NONE);
    EXPECT_EQ(apiImpl.CtxGetSysParamOpt(SYS_OPT_DETERMINISTIC, &configVal), RT_ERROR_NONE);

    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
    ASSERT_EQ(g_reportedApiTypeNum, 2U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_CtxSetSysParamOpt + RT_PROFILE_TYPE_API_BEGIN);
    EXPECT_EQ(g_reportedApiTypes[1], RT_PROF_API_CtxGetSysParamOpt + RT_PROFILE_TYPE_API_BEGIN);
}

TEST_F(ProfilerTest, ApiImplDeviceTopologyConversionFailureKeepsProfilePair)
{
    Runtime* const rt = static_cast<Runtime*>(Runtime::Instance());
    profiler = rt->profiler_;
    ASSERT_NE(profiler, nullptr);
    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).expects(once()).will(invoke(MsprofReportApiOrderStub));
    MOCKER_CPP_VIRTUAL(rt, &Runtime::ChgUserDevIdToDeviceId).expects(once()).will(returnValue(RT_ERROR_DEVICE_ID));

    ApiImplDeviceTopology apiImpl;
    int32_t logicDevId = -1;
    EXPECT_EQ(apiImpl.GetLogicDevIdByUserDevId(1, &logicDevId), RT_ERROR_DEVICE_ID);
    EXPECT_EQ(logicDevId, -1);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);

    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
    ASSERT_EQ(g_reportedApiTypeNum, 1U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_USER_TO_LOGIC_ID + RT_PROFILE_TYPE_API_BEGIN);
}

TEST_F(ProfilerTest, ApiImplDeviceTopologyAtomicFailureKeepsProfilePair)
{
    Runtime* const rt = static_cast<Runtime*>(Runtime::Instance());
    profiler = rt->profiler_;
    ASSERT_NE(profiler, nullptr);
    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).expects(once()).will(invoke(MsprofReportApiOrderStub));

    Driver* const driver = rt->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevInfo).expects(once()).will(returnValue(RT_ERROR_DRV_TIMEOUT));

    ApiImplDeviceTopology apiImpl;
    uint32_t capabilities[1] = {UINT32_MAX};
    const rtAtomicOperation operations[1] = {RT_ATOMIC_OPERATION_INTEGER_ADD};
    EXPECT_EQ(apiImpl.GetHostAtomicCapabilities(capabilities, operations, 1U, 0), RT_ERROR_DRV_TIMEOUT);
    EXPECT_EQ(capabilities[0], 0U);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);

    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
    ASSERT_EQ(g_reportedApiTypeNum, 1U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_GET_HOST_ATOMIC_CAPABILITIES + RT_PROFILE_TYPE_API_BEGIN);
}

TEST_F(ProfilerTest, KernelArgsModuleProfileIsPairedForSuccessAndRawFailure)
{
    Runtime* const rt = static_cast<Runtime*>(Runtime::Instance());
    profiler = rt->profiler_;
    PrepareRuntimeProfCallApiTest(profiler);
    MOCKER(MsprofReportApi).expects(exactly(2)).will(invoke(MsprofReportApiOrderStub));

    PlainProgram program(RT_KERNEL_ATTR_TYPE_AICPU);
    Kernel kernel("", 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICPU, 10U);
    kernel.kernelRegisterType_ = RT_KERNEL_REG_TYPE_CPU;
    ApiImplKernelArgs api;

    size_t actualArgsSize = 0U;
    EXPECT_EQ(api.KernelArgsGetMemSize(nullptr, 8U, &actualArgsSize), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);

    EXPECT_EQ(api.KernelArgsGetMemSize(&kernel, 8U, &actualArgsSize), RT_ERROR_NONE);
    EXPECT_EQ(actualArgsSize, 8U);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);

    RtArgsHandle argsHandle{};
    argsHandle.funcHandle = &kernel;
    argsHandle.isFinalized = 1U;
    ParaDetail* paraHandle = nullptr;
    EXPECT_EQ(api.KernelArgsAppendPlaceHolder(&argsHandle, &paraHandle), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);

    ASSERT_EQ(g_reportedApiTypeNum, 2U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_KERNEL_ARGS_GET_MEM_SIZE + RT_PROFILE_TYPE_API_BEGIN);
    EXPECT_EQ(g_reportedApiTypes[1], RT_PROF_API_KERNEL_ARGS_APEND_PLACE_HOLDER + RT_PROFILE_TYPE_API_BEGIN);
    profiler->SetApiProfEnable(false);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ApiProfileStackOverflowPreservesOuterFrames)
{
    profiler = Runtime::Instance()->profiler_;
    ClearApiProfContextStack(profiler);
    ProfApiContext* outer = profiler->PushProfApiContext();
    ASSERT_NE(outer, nullptr);
    outer->apiData.profileType = RT_PROF_API_STREAM_DESTROY;
    for (size_t i = 1U; i < 64U; ++i) {
        EXPECT_NE(profiler->PushProfApiContext(), nullptr);
    }
    ProfApiContext* top = profiler->GetTopProfApiContext();
    EXPECT_EQ(outer->apiData.profileType, RT_PROF_API_STREAM_DESTROY);
    EXPECT_EQ(profiler->PushProfApiContext(), nullptr);
    EXPECT_EQ(profiler->PushProfApiContext(), nullptr);
    ProfApiContext context{};
    EXPECT_FALSE(profiler->PopProfApiContext(context));
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    EXPECT_FALSE(profiler->PopProfApiContext(context));
    EXPECT_EQ(profiler->GetTopProfApiContext(), top);
    for (size_t i = 0U; i < 63U; ++i) {
        EXPECT_TRUE(profiler->PopProfApiContext(context));
    }
    EXPECT_EQ(profiler->GetTopProfApiContext(), outer);
    EXPECT_EQ(outer->apiData.profileType, RT_PROF_API_STREAM_DESTROY);
    EXPECT_TRUE(profiler->PopProfApiContext(context));
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
}

TEST_F(ProfilerTest, ApiProfileStackOverflowIsolatesOuterData)
{
    Runtime* rt = Runtime::Instance();
    profiler = rt->profiler_;
    const bool oldApiEnable = profiler->GetApiProfEnable();
    const bool oldTrackEnable = profiler->GetTrackProfEnable();
    ClearApiProfContextStack(profiler);
    profiler->SetApiProfEnable(true);
    profiler->SetTrackProfEnable(true);
    for (size_t i = 0U; i < 64U; ++i) {
        EXPECT_NE(profiler->PushProfApiContext(), nullptr);
    }
    ProfApiContext* outer = profiler->GetTopProfApiContext();
    ASSERT_NE(outer, nullptr);
    outer->needReport = true;
    outer->taskTrackInfo.taskNum = 1U;
    profiler->CallApiBegin(RT_PROF_API_DEV_FREE);
    EXPECT_EQ(rt->GetRuntimeReportProfApiData(), nullptr);
    rt->FillRuntimeMemMngExtInfo(0x1234ULL, 16U, RT_PROF_MEM_MNG_TYPE_FREE, 0U, nullptr);
    TaskInfo task{};
    task.type = TS_TASK_TYPE_MEMCPY;
    MOCKER(MsprofReportCompactInfo).expects(never());
    profiler->ReportTaskTrack(&task, 0U);
    EXPECT_EQ(outer->apiData.extInfoCount, 0U);
    EXPECT_EQ(outer->taskTrackInfo.taskNum, 1U);
    profiler->CallApiEnd(RT_ERROR_NONE, 0U);
    EXPECT_EQ(profiler->GetTopProfApiContext(), outer);
    profiler->SetApiProfEnable(oldApiEnable);
    profiler->SetTrackProfEnable(oldTrackEnable);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ApiProfileStackOverflowKeepsPairingAcrossSwitchChanges)
{
    profiler = Runtime::Instance()->profiler_;
    const bool oldEnable = profiler->GetApiProfEnable();
    ClearApiProfContextStack(profiler);
    for (size_t i = 0U; i < 64U; ++i) {
        EXPECT_NE(profiler->PushProfApiContext(), nullptr);
    }
    ProfApiContext* outer = profiler->GetTopProfApiContext();
    profiler->SetApiProfEnable(true);
    profiler->CallApiBegin(RT_PROF_API_DEV_FREE);
    profiler->SetApiProfEnable(false);
    profiler->CallApiBegin(RT_PROF_API_STREAM_DESTROY);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    profiler->CallApiEnd(RT_ERROR_NONE, 0U);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    profiler->SetApiProfEnable(true);
    profiler->CallApiBegin(RT_PROF_API_DEV_FREE);
    profiler->CallApiEnd(RT_ERROR_NONE, 0U);
    EXPECT_EQ(profiler->GetTopProfApiContext(), nullptr);
    profiler->CallApiEnd(RT_ERROR_NONE, 0U);
    EXPECT_EQ(profiler->GetTopProfApiContext(), outer);
    profiler->SetApiProfEnable(oldEnable);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ApiProfileNestedContextLifo)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    ClearApiProfContextStack(profiler);
    ResetReportedApiTypes();
    MOCKER(MsprofReportApi).stubs().will(invoke(MsprofReportApiOrderStub));

    profiler->SetApiProfEnable(true);
    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_STREAM_DESTROY);
    EXPECT_EQ(profiler->GetProfApiData().profileType, RT_PROF_API_STREAM_DESTROY);

    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_DEV_FREE);
    EXPECT_EQ(profiler->GetProfApiData().profileType, RT_PROF_API_DEV_FREE);

    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);
    EXPECT_EQ(profiler->GetProfApiData().profileType, RT_PROF_API_STREAM_DESTROY);

    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);
    profiler->SetApiProfEnable(false);

    ASSERT_EQ(g_reportedApiTypeNum, 2U);
    EXPECT_EQ(g_reportedApiTypes[0], RT_PROF_API_DEV_FREE + RT_PROFILE_TYPE_API_BEGIN);
    EXPECT_EQ(g_reportedApiTypes[1], RT_PROF_API_STREAM_DESTROY + RT_PROFILE_TYPE_API_BEGIN);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ApiProfilePlaceholderFramePreserveOuterContext)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    ClearApiProfContextStack(profiler);
    ResetReportedApiTypes();
    MOCKER(MsprofReportApi).stubs().will(invoke(MsprofReportApiOrderStub));

    profiler->SetApiProfEnable(true);
    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_STREAM_DESTROY);
    profiler->GetProfTaskTrackData().taskNum = 3U;

    profiler->SetApiProfEnable(false);
    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_DEV_FREE);
    profiler->GetProfTaskTrackData().taskNum = 4U;
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);

    EXPECT_EQ(profiler->GetProfApiData().profileType, RT_PROF_API_STREAM_DESTROY);
    EXPECT_EQ(profiler->GetProfTaskTrackData().taskNum, 3U);

    profiler->GetProfTaskTrackData().taskNum = 0U;
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);

    ASSERT_EQ(g_reportedApiTypeNum, 0U);
    ClearApiProfContextStack(profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemCopySyncExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_MEM_CPY, 1024U, RT_MEMCPY_HOST_TO_DEVICE);
    api.FillMemcpyExtInfo(1024U, RT_MEMCPY_HOST_TO_DEVICE, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    EXPECT_EQ(profData.dataSize, 1024U);
    EXPECT_EQ(profData.memcpyDirection, RT_MEMCPY_HOST_TO_DEVICE);
    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMCPY_EXT_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.bytes, 1024U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.copyKind, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.deviceId, static_cast<uint16_t>(UINT16_MAX));
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.streamId, UINT32_MAX);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemCopySyncFailedNoExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_MEM_CPY, 1024U, RT_MEMCPY_HOST_TO_DEVICE);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    EXPECT_EQ(profData.dataSize, 1024U);
    EXPECT_EQ(profData.extInfoCount, 0U);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorUserDeviceIdGetDeviceFailed)
{
    RuntimeProfTestApiImpl impl(nullptr, RT_ERROR_INVALID_VALUE);
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_MEM_CPY);
    api.FillMemcpyExtInfo(1024U, RT_MEMCPY_HOST_TO_DEVICE, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();
    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.deviceId, static_cast<uint16_t>(UINT16_MAX));
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorUserDeviceIdFromGetDevice)
{
    RuntimeProfTestApiImpl impl(nullptr, RT_ERROR_NONE, 2);
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_MEM_CPY);
    api.FillMemcpyExtInfo(1024U, RT_MEMCPY_HOST_TO_DEVICE, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();
    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.deviceId, static_cast<uint16_t>(2U));
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, RuntimeGetCurrentDeviceIdMatchesRtGetDevice)
{
    int32_t apiDeviceId = 0;
    int32_t runtimeDeviceId = 0;
    const rtError_t apiError = rtGetDevice(&apiDeviceId);
    const rtError_t runtimeError = Runtime::Instance()->GetCurrentDeviceId(&runtimeDeviceId);

    EXPECT_EQ(runtimeError, apiError);
    if (apiError == RT_ERROR_NONE) {
        EXPECT_EQ(runtimeDeviceId, apiDeviceId);
    }
}

TEST_F(ProfilerTest, ApiProfileDecoratorUserDeviceIdOverflow)
{
    RuntimeProfTestApiImpl impl(nullptr, RT_ERROR_NONE, static_cast<int32_t>(UINT16_MAX) + 1);
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_MEM_CPY);
    api.FillMemcpyExtInfo(1024U, RT_MEMCPY_HOST_TO_DEVICE, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();
    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.deviceId, static_cast<uint16_t>(UINT16_MAX));
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorContextDestroyWithoutDevice)
{
    ApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    Context context(nullptr, false);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::ContextDestroy).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(api.ContextDestroy(&context), RT_ERROR_NONE);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemSetSyncExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_Memset);
    api.FillMemsetExtInfo(1024U, 7U, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMSET_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memsetInfo.bytes, 1024U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memsetInfo.value, 7);
    EXPECT_EQ(profData.extInfos[0].extInfo.memsetInfo.deviceId, static_cast<uint16_t>(UINT16_MAX));
    EXPECT_EQ(profData.extInfos[0].extInfo.memsetInfo.streamId, UINT32_MAX);
    EXPECT_EQ(profData.extInfos[0].extInfo.memsetInfo.rsv[0], 0U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memsetInfo.rsv[1], 0U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memsetInfo.rsv[2], 0U);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemSetSyncFailedNoExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_Memset);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    EXPECT_EQ(profData.extInfoCount, 0U);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorDevMallocExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_DEV_MALLOC);
    Runtime::Instance()->FillRuntimeMemMngExtInfo(
        0x1234U, 4096U, RT_PROF_MEM_MNG_TYPE_MALLOC, MSPROF_MEMORY_TYPE_DEVICE, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMMNG_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.address, 0x1234U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.size, 4096U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.memoryType, MSPROF_MEMORY_TYPE_DEVICE);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.memMngType, RT_PROF_MEM_MNG_TYPE_MALLOC);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.deviceId, GetExpectedRuntimeProfileDeviceId());
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.streamId, UINT32_MAX);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.rsv, 0U);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorDevMallocFailedNoExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_DEV_MALLOC);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    EXPECT_EQ(profData.extInfoCount, 0U);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorDevFreeExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_DEV_FREE);
    Runtime::Instance()->FillRuntimeMemMngExtInfo(
        0x5678U, 0U, RT_PROF_MEM_MNG_TYPE_FREE, MSPROF_MEMORY_TYPE_DEVICE, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMMNG_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.address, 0x5678U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.size, 0U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.memoryType, MSPROF_MEMORY_TYPE_DEVICE);
    EXPECT_EQ(profData.extInfos[0].extInfo.memMngInfo.memMngType, RT_PROF_MEM_MNG_TYPE_FREE);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemMngMemoryTypeExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_HOST_MALLOC);
    Runtime::Instance()->FillRuntimeMemMngExtInfo(
        0x1234U, 1024U, RT_PROF_MEM_MNG_TYPE_MALLOC, MSPROF_MEMORY_TYPE_HOST, nullptr);
    RuntimeProfApiData& hostProfData = profiler.GetProfApiData();

    ASSERT_EQ(hostProfData.extInfoCount, 1U);
    EXPECT_EQ(hostProfData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMMNG_INFO);
    EXPECT_EQ(hostProfData.extInfos[0].extInfo.memMngInfo.memoryType, MSPROF_MEMORY_TYPE_HOST);
    ClearApiProfContextStack(&profiler);

    PrepareRuntimeProfDecoratorTest(&profiler);
    api.CallApiBegin(RT_PROF_API_MANAGEDMEM_ALLOC);
    Runtime::Instance()->FillRuntimeMemMngExtInfo(
        0x5678U, 2048U, RT_PROF_MEM_MNG_TYPE_MALLOC, MSPROF_MEMORY_TYPE_MANAGED, nullptr);
    RuntimeProfApiData& managedProfData = profiler.GetProfApiData();

    ASSERT_EQ(managedProfData.extInfoCount, 1U);
    EXPECT_EQ(managedProfData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMMNG_INFO);
    EXPECT_EQ(managedProfData.extInfos[0].extInfo.memMngInfo.memoryType, MSPROF_MEMORY_TYPE_MANAGED);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorSetMemcpyDescExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);

    api.CallApiBegin(RT_PROF_API_SET_MEMCPY_DESC);
    api.FillMemcpyExtInfo(4096U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    EXPECT_EQ(profData.profileType, RT_PROF_API_SET_MEMCPY_DESC);
    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMCPY_EXT_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.bytes, 4096U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_DEVICE_TO_DEVICE);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.streamId, UINT32_MAX);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemcpyBatchSingleKindExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);
    size_t sizes[3] = {10U, 20U, 30U};
    rtMemcpyBatchAttr attrs[1] = {};
    attrs[0].dstLoc.type = RT_MEMORY_LOC_DEVICE;
    attrs[0].srcLoc.type = RT_MEMORY_LOC_HOST;
    size_t attrsIdxs[1] = {0U};

    api.CallApiBegin(RT_PROF_API_MEMCPY_BATCH);
    api.FillMemcpyBatchExtInfoByCopyKind(sizes, 3U, attrs, attrsIdxs, 1U, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMCPY_EXT_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.bytes, 60U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_HOST_TO_DEVICE);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.streamId, UINT32_MAX);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemcpyBatchMultiKindExtInfo)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);
    size_t sizes[3] = {10U, 20U, 30U};
    rtMemcpyBatchAttr attrs[2] = {};
    attrs[0].dstLoc.type = RT_MEMORY_LOC_DEVICE;
    attrs[0].srcLoc.type = RT_MEMORY_LOC_HOST;
    attrs[1].dstLoc.type = RT_MEMORY_LOC_HOST;
    attrs[1].srcLoc.type = RT_MEMORY_LOC_DEVICE;
    size_t attrsIdxs[2] = {0U, 2U};

    api.CallApiBegin(RT_PROF_API_MEMCPY_BATCH);
    api.FillMemcpyBatchExtInfoByCopyKind(sizes, 3U, attrs, attrsIdxs, 2U, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    ASSERT_EQ(profData.extInfoCount, 2U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMCPY_EXT_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.bytes, 30U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_HOST_TO_DEVICE);
    EXPECT_EQ(profData.extInfos[1].extInfoType, RT_PROFILE_TYPE_MEMCPY_EXT_INFO);
    EXPECT_EQ(profData.extInfos[1].extInfo.memcpyInfo.bytes, 30U);
    EXPECT_EQ(profData.extInfos[1].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_DEVICE_TO_HOST);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemcpyBatchAsyncStreamId)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);
    size_t sizes[1] = {10U};
    rtMemcpyBatchAttr attrs[1] = {};
    attrs[0].dstLoc.type = RT_MEMORY_LOC_DEVICE;
    attrs[0].srcLoc.type = RT_MEMORY_LOC_HOST;
    size_t attrsIdxs[1] = {0U};
    Stream stream(static_cast<Device*>(nullptr), 0U);
    stream.streamId_ = 9;

    api.CallApiBegin(RT_PROF_API_MEMCPY_ASYNC_BATCH);
    api.FillMemcpyBatchExtInfoByCopyKind(sizes, 1U, attrs, attrsIdxs, 1U, &stream);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    ASSERT_EQ(profData.extInfoCount, 1U);
    EXPECT_EQ(profData.extInfos[0].extInfoType, RT_PROFILE_TYPE_MEMCPY_EXT_INFO);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.bytes, 10U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_HOST_TO_DEVICE);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.streamId, 9U);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemcpyBatchCopyKindBranches)
{
    RuntimeProfTestApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    PrepareRuntimeProfDecoratorTest(&profiler);
    size_t sizes[3] = {10U, 20U, 30U};
    rtMemcpyBatchAttr attrs[3] = {};
    attrs[0].srcLoc.type = RT_MEMORY_LOC_HOST;
    attrs[0].dstLoc.type = RT_MEMORY_LOC_HOST;
    attrs[1].srcLoc.type = RT_MEMORY_LOC_DEVICE;
    attrs[1].dstLoc.type = RT_MEMORY_LOC_DEVICE;
    attrs[2].srcLoc.type = RT_MEMORY_LOC_MANAGED;
    attrs[2].dstLoc.type = RT_MEMORY_LOC_HOST;
    size_t attrsIdxs[3] = {0U, 1U, 2U};

    api.CallApiBegin(RT_PROF_API_MEMCPY_BATCH);
    api.FillMemcpyBatchExtInfoByCopyKind(sizes, 3U, attrs, attrsIdxs, 3U, nullptr);
    RuntimeProfApiData& profData = profiler.GetProfApiData();

    ASSERT_EQ(profData.extInfoCount, 3U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.bytes, 10U);
    EXPECT_EQ(profData.extInfos[0].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_HOST_TO_HOST);
    EXPECT_EQ(profData.extInfos[1].extInfo.memcpyInfo.bytes, 20U);
    EXPECT_EQ(profData.extInfos[1].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_DEVICE_TO_DEVICE);
    EXPECT_EQ(profData.extInfos[2].extInfo.memcpyInfo.bytes, 30U);
    EXPECT_EQ(profData.extInfos[2].extInfo.memcpyInfo.copyKind, RT_MEMCPY_KIND_MAX);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemoryWrappersFillExtInfo)
{
    RuntimeProfSuccessApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);

    void* ptr = nullptr;
    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.DevMalloc(&ptr, 4096U, static_cast<rtMemType_t>(0), MODULEID_RUNTIME), RT_ERROR_NONE);
    EXPECT_EQ(RtPtrToValue(ptr), RuntimeProfSuccessApiImpl::DEV_ADDR);

    ptr = nullptr;
    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.DevMallocCached(&ptr, 2048U, static_cast<rtMemType_t>(0), MODULEID_RUNTIME), RT_ERROR_NONE);
    EXPECT_EQ(RtPtrToValue(ptr), RuntimeProfSuccessApiImpl::DEV_CACHED_ADDR);

    ptr = nullptr;
    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.ManagedMemAlloc(&ptr, 256U, 0U, MODULEID_RUNTIME), RT_ERROR_NONE);
    EXPECT_EQ(RtPtrToValue(ptr), RuntimeProfSuccessApiImpl::MANAGED_ADDR);

    ptr = nullptr;
    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(
        api.DevMalloc(&ptr, 32U, static_cast<rtMallocPolicy>(0), static_cast<rtMallocAdvise>(0), nullptr),
        RT_ERROR_NONE);
    EXPECT_EQ(RtPtrToValue(ptr), RuntimeProfSuccessApiImpl::NEW_DEV_ADDR);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.DevFree(reinterpret_cast<void*>(RuntimeProfSuccessApiImpl::DEV_ADDR)), RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.ManagedMemFree(reinterpret_cast<void*>(RuntimeProfSuccessApiImpl::MANAGED_ADDR)), RT_ERROR_NONE);

    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemcpyAndMemsetWrappersFillExtInfo)
{
    RuntimeProfSuccessApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    void* dst = reinterpret_cast<void*>(0x2000U);
    void* src = reinterpret_cast<void*>(0x3000U);
    Stream stream(static_cast<Device*>(nullptr), 0U);
    stream.streamId_ = 9U;

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.MemCopySync(dst, 1024U, src, 128U, RT_MEMCPY_HOST_TO_DEVICE, INVALID_CHECK_KIND), RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.MemcpyAsync(dst, 1024U, src, 256U, RT_MEMCPY_DEVICE_TO_HOST, &stream), RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(
        api.MemCopy2DSync(dst, 64U, src, 64U, 8U, 4U, RT_MEMCPY_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_MAX), RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(
        api.MemCopy2DAsync(dst, 64U, src, 64U, 8U, 4U, &stream, RT_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_KIND_MAX),
        RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(
        api.SetMemcpyDesc(
            reinterpret_cast<rtMemcpyDesc_t>(0x4000U), src, dst, 512U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE, nullptr),
        RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.MemSetSync(dst, 1024U, 7U, 33U), RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.MemsetAsync(dst, 1024U, 8U, 34U, &stream), RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.MemsetD32(dst, 1024U, 9U, 10U), RT_ERROR_NONE);

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.MemsetD32Async(dst, 1024U, 10U, 11U, &stream), RT_ERROR_NONE);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, ApiProfileDecoratorMemcpyBatchWrappersFillExtInfo)
{
    RuntimeProfSuccessApiImpl impl;
    Profiler profiler(&impl);
    ApiProfileDecorator api(&impl, &profiler);
    ScopedRuntimeProfiler scopedRuntimeProfiler(&profiler);
    void* dsts[3] = {};
    void* srcs[3] = {};
    size_t destMaxs[3] = {10U, 20U, 30U};
    size_t sizes[3] = {10U, 20U, 30U};
    rtMemcpyBatchAttr attrs[2] = {};
    attrs[0].dstLoc.type = RT_MEMORY_LOC_DEVICE;
    attrs[0].srcLoc.type = RT_MEMORY_LOC_HOST;
    attrs[1].dstLoc.type = RT_MEMORY_LOC_HOST;
    attrs[1].srcLoc.type = RT_MEMORY_LOC_DEVICE;
    size_t attrsIdxs[2] = {0U, 2U};
    size_t failIdx = 0U;

    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(api.MemcpyBatch(dsts, srcs, sizes, 3U, attrs, attrsIdxs, 2U, &failIdx), RT_ERROR_NONE);

    Stream stream(static_cast<Device*>(nullptr), 0U);
    stream.streamId_ = 9U;
    PrepareRuntimeProfDecoratorTest(&profiler);
    EXPECT_EQ(
        api.MemcpyBatchAsync(dsts, destMaxs, srcs, sizes, 3U, attrs, attrsIdxs, 2U, &failIdx, &stream), RT_ERROR_NONE);
    ClearApiProfContextStack(&profiler);
}

TEST_F(ProfilerTest, OnlyTaskTrack)
{
    // MemcpyAsyncTask memTask;
    // DavinciKernelTask kernelTask;
    TaskInfo memTask = {};
    TaskInfo kernelTask = {};
    RawDevice* device = new RawDevice(0);
    EXPECT_NE(device, nullptr);

    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;

    // api prof not enable
    profiler->SetApiProfEnable(false);
    // tasktrace prof enable
    profiler->SetTrackProfEnable(true);

    profiler->apiProfileDecorator_->CallApiBegin(RT_PROF_API_SET_DEVICE);
    profiler->apiProfileDecorator_->CallApiEnd(RT_ERROR_NONE, 0);

    // task track
    profiler->ReportTaskTrack(&kernelTask, 0);
    delete device;
}

TEST_F(ProfilerTest, GetKenerlName)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    const Kernel* kernel = NULL;

    rtError_t error;

    uint32_t binary[32];
    rtDevBinary_t devBin;

    void* bin_handle = (void*)NULL;
    static uint32_t stub_func;

    memset_s(&devBin, sizeof(rtDevBinary_t), 0, sizeof(rtDevBinary_t));

    devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
    devBin.version = 2;
    devBin.data = (void*)elf_o;
    devBin.length = elf_o_len;

    error = rtDevBinaryRegister(&devBin, &bin_handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFunctionRegister(bin_handle, &stub_func, "__foo__", NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    kernel = rt->KernelLookup(&stub_func);
    EXPECT_EQ("__foo__", kernel->StubName_());

    error = rtDevBinaryUnRegister(bin_handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, GetFunctionByName)
{
    rtError_t error;
    void* stubFunc;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetFunctionByName).stubs().will(returnValue(RT_ERROR_NONE));

    error = profiler->apiProfileDecorator_->GetFunctionByName("foo", &stubFunc);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

TEST_F(ProfilerTest, QueryFunctionRegistered)
{
    rtError_t error;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* api = new ApiImpl();
    MOCKER_CPP_VIRTUAL(api, &ApiImpl::QueryFunctionRegistered).stubs().will(returnValue(RT_ERROR_NONE));

    error = profiler->apiProfileDecorator_->QueryFunctionRegistered("foo");
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete api;
}

TEST_F(ProfilerTest, DatadumpInfoLoad)
{
    rtError_t error;
    uint32_t datdumpinfo[32];

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DatadumpInfoLoad).stubs().will(returnValue(RT_ERROR_NONE));

    error = profiler->apiProfileDecorator_->DatadumpInfoLoad(datdumpinfo, sizeof(datdumpinfo), RT_KERNEL_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

TEST_F(ProfilerTest, MemcpyAsyncPtr)
{
    rtError_t error;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemcpyAsyncPtr).stubs().will(returnValue(RT_ERROR_NONE));

    rtMemcpyAddrInfo memcpyAddrInfo{};
    error = profiler->apiProfileDecorator_->MemcpyAsyncPtr(&memcpyAddrInfo, 0, 0, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

TEST_F(ProfilerTest, LaunchKernel)
{
    rtError_t error;
    Kernel* kernel = nullptr;
    uint32_t blockDim = 0;
    rtArgsEx_t argsInfo;
    argsInfo.argsSize = 40960;
    Stream* const stm = nullptr;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LaunchKernel).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->LaunchKernel(kernel, blockDim, &argsInfo, stm);
    EXPECT_EQ(error, RT_ERROR_NONE);
    argsInfo.argsSize = 2048;
    error = profiler->apiProfileDecorator_->LaunchKernel(kernel, blockDim, &argsInfo, stm);
    EXPECT_EQ(error, RT_ERROR_NONE);
    argsInfo.argsSize = 100;
    error = profiler->apiProfileDecorator_->LaunchKernel(kernel, blockDim, &argsInfo, stm);
    EXPECT_EQ(error, RT_ERROR_NONE);
    argsInfo.argsSize = 40000;
    error = profiler->apiProfileDecorator_->LaunchKernel(kernel, blockDim, &argsInfo, stm);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, LabelDestroy)
{
    rtError_t error;
    Label* label = nullptr;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LabelDestroy).stubs().will(returnValue(RT_ERROR_NONE));

    error = profiler->apiProfileDecorator_->LabelDestroy(label);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

TEST_F(ProfilerTest, StreamMode)
{
    rtStream_t streamHandle = nullptr;
    rtError_t error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    ApiImpl* apiImpl_ = new ApiImpl();
    uint64_t mode = 0;

    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamSetMode).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->StreamSetMode(stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamGetMode).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->StreamGetMode(stream, &mode);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, FftsPlusTaskLaunch)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::FftsPlusTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->FftsPlusTaskLaunch(nullptr, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, UnSubscribeReport)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    ApiImpl* apiImpl_ = new ApiImpl();
    rtStream_t streamHandle = nullptr;
    error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::UnSubscribeReport).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->UnSubscribeReport((uint64_t)pthread_self(), stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, FunctionRegister)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::FunctionRegister).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileDecorator_->FunctionRegister(nullptr, "stubFunc", "stubName", nullptr, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl;
}

TEST_F(ProfilerTest, KernelLaunchWithHandle)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* apiImpl_ = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 4;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::KernelLaunchWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, KernelLaunchWithHandle_40k)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* apiImpl_ = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 40000U;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::KernelLaunchWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, KernelLaunch)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* api = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 4;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(api, &ApiImpl::KernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete api;
}

TEST_F(ProfilerTest, KernelLaunch_40k)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* api = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 40000U;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(api, &ApiImpl::KernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete api;
}

TEST_F(ProfilerTest, KernelLaunch_log_false)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* api = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 4;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(false);
    MOCKER_CPP_VIRTUAL(api, &ApiImpl::KernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete api;
}

TEST_F(ProfilerTest, KernelLaunchWithHandle_1)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* apiImpl_ = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 1025;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::KernelLaunchWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, KernelLaunchWithHandle_log_false)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* apiImpl_ = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 1025;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(false);
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::KernelLaunchWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, KernelLaunch_1)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* api = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 1025;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(api, &ApiImpl::KernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete api;
}

TEST_F(ProfilerTest, KernelLaunchWithHandle_2)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* apiImpl_ = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 4097;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::KernelLaunchWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, KernelLaunch_2)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* api = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 4097;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(api, &ApiImpl::KernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunch(nullptr, 1, &argsInfo, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete api;
}

TEST_F(ProfilerTest, KernelLaunchWithHandle_FlowCtrl)
{
    rtStream_t streamHandle = nullptr;
    rtError_t error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    stream->SetFlowCtrlFlag();

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* apiImpl_ = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 4097;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::KernelLaunchWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, stream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = profiler->apiProfileLogDecorator_->KernelLaunchWithHandle(nullptr, 0, 1, &argsInfo, stream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, KernelLaunch_FlowCtrl)
{
    rtStream_t streamHandle = nullptr;
    rtError_t error = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    stream->SetFlowCtrlFlag();
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    ApiImpl* api = new ApiImpl();
    rtArgsEx_t argsInfo = {};
    argsInfo.args = nullptr;
    argsInfo.argsSize = 4097;
    argsInfo.hostInputInfoNum = 4;
    profiler->SetProfLogEnable(true);
    MOCKER_CPP_VIRTUAL(api, &ApiImpl::KernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->KernelLaunch(nullptr, 1, &argsInfo, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->KernelLaunch(nullptr, 1, &argsInfo, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete api;
    error = rtStreamDestroy(streamHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, Stars_Launch)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StarsTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));

    cce::runtime::rtStarsCommonSqe_t commonSqe = {{0}, {0}};
    commonSqe.sqeHeader.type = RT_STARS_SQE_TYPE_VPC;
    error = profiler->apiProfileDecorator_->StarsTaskLaunch(
        &commonSqe, sizeof(cce::runtime::rtStarsCommonSqe_t), nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

class ProfilerLogTest : public testing::Test {
protected:
    static void SetUpTestCase() { rtSetDevice(0); }

    static void TearDownTestCase() { rtDeviceReset(0); }

    virtual void SetUp()
    {
        rtError_t error = ((Runtime*)Runtime::Instance())->SetMsprofReporterCallback(MsprofReporterCallbackStub);
        EXPECT_EQ(error, ACL_RT_SUCCESS);
    }

    virtual void TearDown()
    {
        // TBD delete all tmp files
        GlobalMockObject::verify();
    }
};

#define PROF_RUNTIME_PROFILE_LOG_MASK 0x00002000
#if 0
#define rtProfilerLogStart rtProfilerStart
#define rtProfilerLogStop rtProfilerStop

TEST_F(ProfilerLogTest, ProfilerLog_Mixed_Test_01)
{
    rtError_t error;
    uint16_t type_ori = PROF_RUNTIME_API;
    uint16_t type_log = PROF_RUNTIME_PROFILE_LOG_MASK;
    uint32_t deviceList[5]={1,2,3,4,5};

    error = rtProfilerStart(type_ori, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStart(type_log, -1, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtProfilerLogStop(type_log, -1, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtProfilerStop(type_ori, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStart(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStop(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogTest, ProfilerLog_Mixed_Test_02)
{
    rtError_t error;
    uint16_t type_ori = PROF_RUNTIME_API;
    uint16_t type_log = PROF_RUNTIME_PROFILE_LOG_MASK;
    uint32_t deviceList[5]={1,2,3,4,5};

    error = rtProfilerLogStart(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerStart(type_ori, -1, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtProfilerLogStop(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStart(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStop(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogTest, ProfilerLog_Mixed_Test_03)
{
    rtError_t error;
    uint16_t type_ori = PROF_RUNTIME_API;
    uint16_t type_log = PROF_RUNTIME_PROFILE_LOG_MASK;
    uint32_t deviceList[5]={1,2,3,4,5};

    error = rtProfilerLogStart(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStart(type_log, -1, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtProfilerStart(type_ori, -1, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtProfilerLogStop(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStart(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtProfilerLogStop(type_log, -1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
#endif

class ProfilerLogFunctionTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        oldChipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_CLOUD);
        GlobalContainer::SetRtChipType(CHIP_CLOUD);
        rtSetDevice(0);
        uint16_t type_log = PROF_RUNTIME_PROFILE_LOG_MASK;
        rtError_t error1 = rtEventCreate(&event_);

        for (uint32_t i = 0; i < sizeof(binary_) / sizeof(uint32_t); i++) {
            binary_[i] = i;
        }

        rtDevBinary_t devBin;
        devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
        devBin.version = 2;
        devBin.data = (void*)elf_o;
        devBin.length = elf_o_len;
        rtError_t error2 = rtDevBinaryRegister(&devBin, &binHandle_);
        rtError_t error3 = rtFunctionRegister(binHandle_, &function_, "foo", NULL, 0);
    }

    static void TearDownTestCase()
    {
        Context* context = NULL;

        rtError_t error1 = rtEventDestroy(event_);
        rtError_t error2 = rtDevBinaryUnRegister(binHandle_);

        rtDeviceReset(0);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(oldChipType);
        GlobalContainer::SetRtChipType(oldChipType);
        std::cout << "tear down" << std::endl;
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }

    void AddObserver() {}

    void DecObserver() {}

public:
    static rtStream_t stream_;
    static rtEvent_t event_;
    static void* binHandle_;
    static char function_;
    static uint32_t binary_[32];
    static rtChipType_t oldChipType;
};

rtStream_t ProfilerLogFunctionTest::stream_ = NULL;
rtEvent_t ProfilerLogFunctionTest::event_ = NULL;
void* ProfilerLogFunctionTest::binHandle_ = NULL;
char ProfilerLogFunctionTest::function_ = 'a';
uint32_t ProfilerLogFunctionTest::binary_[32] = {};
rtChipType_t ProfilerLogFunctionTest::oldChipType = CHIP_CLOUD;

TEST_F(ProfilerLogFunctionTest, stream_wait_event_default_stream)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamWaitEvent(NULL, event);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, kernel_launch)
{
    rtError_t error;
    void* args[] = {&error, NULL};

    error = rtKernelLaunch(&error, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function_, 1, NULL, 0, NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, kernel_launch_l2_preload)
{
    rtError_t error;
    rtL2Ctrl_t ctrl;
    void* args[] = {&error, NULL};

    memset_s(&ctrl, sizeof(rtL2Ctrl_t), 0, sizeof(rtL2Ctrl_t));

    ctrl.size = 0;

    /* preload is right */
    ctrl.size = 128;
    error = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), &ctrl, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, kernel_launch_config)
{
    rtSmDesc_t desc;
    rtError_t error;
    void* args[] = {(void*)100, (void*)200};

    // MOCKER(rtKernelLaunch).stubs().will(invoke(kernel_launch_stub));

    desc.size = 128;

    error = rtConfigureCall(1, NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtConfigureCall(1, &desc, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetupArgument(&args[0], sizeof(void*), 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetupArgument(&args[1], sizeof(void*), sizeof(void*));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetupArgument(NULL, sizeof(void*), 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLaunch(&function_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, kernel_launch_ex)
{
    rtError_t error;
    error = rtKernelLaunchEx((void*)1, 1, 0, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, kernel_launch_with_default_stream)
{
    rtError_t error;
    void* args[] = {&error, NULL};

    error = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, get_device_count)
{
    rtError_t error;
    int32_t count;

    error = rtGetDeviceCount(&count);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, get_device_handle)
{
    rtError_t error;
    int32_t handle;

    error = rtGetDevice(&handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, set_device_repeat)
{
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, get_priority_range)
{
    rtError_t error;
    int32_t leastPriority;
    int32_t greatestPriority;

    error = rtDeviceGetStreamPriorityRange(&leastPriority, &greatestPriority);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, host_mem_alloc_free)
{
    rtError_t error;
    void* hostPtr;

    error = rtMallocHost(&hostPtr, 64, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, device_mem_alloc_free)
{
    rtError_t error;
    void* devPtr;

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemset(&devPtr, 64, 0, 64);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, device_dvpp_mem_alloc_free)
{
    rtError_t error;
    void* devPtr;

    error = rtDvppMalloc(&devPtr, 64, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDvppFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, memcpy_host_to_device)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, memcpy_async_host_to_device)
{
    uint8_t hostBuffer[64] = {};
    void* devPtr = nullptr;
    ASSERT_EQ(rtMalloc(&devPtr, sizeof(hostBuffer), RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    const ScopeGuard memoryGuard([&]() { EXPECT_EQ(rtFree(devPtr), RT_ERROR_NONE); });
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    const ScopeGuard streamGuard([&]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });

    EXPECT_EQ(
        rtMemcpyAsync(devPtr, sizeof(hostBuffer), hostBuffer, sizeof(hostBuffer), RT_MEMCPY_HOST_TO_DEVICE, stream),
        RT_ERROR_NONE);
    EXPECT_EQ(rtMemsetAsync(devPtr, sizeof(hostBuffer), 1, sizeof(hostBuffer), stream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamSynchronize(stream), RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, memcpy_async_host_to_device_default_stream)
{
    uint8_t hostBuffer[64] = {};
    void* devPtr = nullptr;
    ASSERT_EQ(rtMalloc(&devPtr, sizeof(hostBuffer), RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    const ScopeGuard memoryGuard([&]() { EXPECT_EQ(rtFree(devPtr), RT_ERROR_NONE); });

    EXPECT_EQ(
        rtMemcpyAsync(devPtr, sizeof(hostBuffer), hostBuffer, sizeof(hostBuffer), RT_MEMCPY_HOST_TO_DEVICE, nullptr),
        RT_ERROR_NONE);
    EXPECT_EQ(rtStreamSynchronize(nullptr), RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, dev_sync_null)
{
    int32_t devId;
    rtError_t error;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);

    error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDeviceSynchronizeWithTimeout(1000);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsDeviceSynchronize(1000);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetDevice(devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceReset(devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

TEST_F(ProfilerLogFunctionTest, dev_sync_ok)
{
    rtError_t error;

    error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, dev_get_all)
{
    int32_t devId;
    rtError_t error;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(devId, 0);

    error = rtSetDevice(devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceReset(devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

TEST_F(ProfilerLogFunctionTest, managed_mem)
{
    // A distinct driver allocation avoids aliasing the stub's shared SPM buffer.
    uint8_t buffer[128] = {};
    void* allocation = buffer;
    MOCKER(halMemAlloc)
        .expects(once())
        .with(outBoundP(&allocation, sizeof(allocation)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(halMemFree).expects(once()).with(eq(allocation)).will(returnValue(DRV_ERROR_NONE));

    void* ptr = nullptr;
    ASSERT_EQ(rtMemAllocManaged(&ptr, sizeof(buffer), 0, DEFAULT_MODULEID), RT_ERROR_NONE);
    EXPECT_EQ(ptr, allocation);
    EXPECT_EQ(rtMemFreeManaged(ptr), RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, SET_DEVICE_TEST_1)
{
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, SET_DEVICE_TEST_2)
{
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, notify_record_cloud)
{
    rtNotify_t notify;
    rtError_t error;
    int32_t device_id = 0;

    error = rtNotifyCreate(device_id, &notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyRecord(notify, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyWait(notify, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyDestroy(notify);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerLogFunctionTest, notify_record_mini)
{
    rtNotify_t notify;
    rtError_t error;
    int32_t device_id = 0;

    error = rtNotifyCreate(device_id, &notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyRecord(notify, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyWait(notify, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyDestroy(notify);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, memcpy2dsync_profiler)
{
    void* dst = NULL;
    const void* src = NULL;
    uint64_t count = 10;
    rtMemcpyKind_t kind;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    rtError_t error = profiler->apiProfileDecorator_->MemCopy2DSync(dst, count, src, count, count, 1, kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, memcpy2dasync_profiler)
{
    void* dst = NULL;
    const void* src = NULL;
    uint64_t count = 10;
    rtMemcpyKind_t kind;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    rtError_t error = profiler->apiProfileDecorator_->MemCopy2DAsync(dst, count, src, count, 0, 0, NULL, kind);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, tsprofilerstart_profiler)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->TsProfilerStart(0, 0, NULL);
    EXPECT_EQ(profiler->profCfg_.isRtsProfEn, 0);
}

TEST_F(ProfilerTest, tsprofilerstart2_profiler)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->TsProfilerStart(0, 0, NULL, false);
    EXPECT_EQ(profiler->profCfg_.isRtsProfEn, 0);
}

TEST_F(ProfilerTest, tsprofilerstart3_profiler)
{
    GlobalMockObject::verify();
    rtError_t error;
    Context* ctx = nullptr;
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = ((Runtime*)Runtime::Instance())->Api_()->ContextGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ASSERT_NE(ctx, nullptr);
    RawDevice* device = static_cast<RawDevice*>(ctx->device_);
    ASSERT_NE(device, nullptr);
    ASSERT_NE(device->Driver_(), nullptr);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->TsProfilerStart(0xFF, 0, device);
    EXPECT_EQ(profiler->profCfg_.isRtsProfEn, 0);

    auto preVal = ((Runtime*)Runtime::Instance())->chipType_;
    ((Runtime*)Runtime::Instance())->chipType_ = CHIP_DC;
    GlobalContainer::SetRtChipType(CHIP_DC);
    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(true));
    profiler->TsProfilerStart(0xFF, 0, device);
    profiler->TsProfilerStart(0xFF, 0, device, false);
    profiler->TsProfilerStop(0xFF, 0, device, false);
    ((Runtime*)Runtime::Instance())->chipType_ = preVal;
    GlobalContainer::SetRtChipType(preVal);
    GlobalMockObject::verify();
}

TEST_F(ProfilerTest, tsprofilerstop_profiler)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->TsProfilerStop(0, 0, NULL);
    EXPECT_EQ(profiler->profCfg_.isRtsProfEn, 0);
}

TEST_F(ProfilerTest, tsprofilerstop2_profiler)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->TsProfilerStop(0, 0, NULL, false);
    EXPECT_EQ(profiler->profCfg_.isRtsProfEn, 0);
}

TEST_F(ProfilerTest, tsprofilerstop3_profiler)
{
    GlobalMockObject::verify();
    rtError_t error;
    Context* ctx = nullptr;
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = ((Runtime*)Runtime::Instance())->Api_()->ContextGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ASSERT_NE(ctx, nullptr);
    RawDevice* device = static_cast<RawDevice*>(ctx->device_);
    ASSERT_NE(device, nullptr);
    ASSERT_NE(device->Driver_(), nullptr);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->TsProfilerStop(0xFF, 0, device);
    EXPECT_EQ(profiler->profCfg_.isRtsProfEn, 0);

    auto preVal = ((Runtime*)Runtime::Instance())->chipType_;
    ((Runtime*)Runtime::Instance())->chipType_ = CHIP_DC;
    GlobalContainer::SetRtChipType(CHIP_DC);
    MOCKER_CPP_VIRTUAL(device, &RawDevice::CheckFeatureSupport).stubs().will(returnValue(true));
    profiler->TsProfilerStop(0xFF, 0, device);

    ((Runtime*)Runtime::Instance())->chipType_ = preVal;
    GlobalContainer::SetRtChipType(preVal);
    GlobalMockObject::verify();
}

TEST_F(ProfilerTest, DevBinaryRegister_ProfileLog)
{
    uint32_t binary[32];
    rtDevBinary_t devBin;
    devBin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    devBin.version = 1;
    devBin.length = sizeof(binary);
    devBin.data = binary;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    rtError_t error = profiler->apiProfileLogDecorator_->DevBinaryRegister(&devBin, &program);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ProfilerTest, AllKernelLaunch_ProfileLog)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::RegisterAllKernel).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->RegisterAllKernel(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}
TEST_F(ProfilerTest, notifyreset_ProfileLog)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::NotifyReset).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->NotifyReset(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, StreamClear_ProfileLog)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamClear).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->StreamClear(nullptr, RT_STREAM_STOP);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, FunctionRegister_ProfileLog)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::FunctionRegister).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->FunctionRegister(nullptr, "stubFunc", "stubName", nullptr, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl;
}

TEST_F(ProfilerTest, DatadumpInfoLoad_ProfileLog)
{
    rtError_t error;
    uint32_t datdumpinfo[32];

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DatadumpInfoLoad).stubs().will(returnValue(RT_ERROR_NONE));

    error = profiler->apiProfileLogDecorator_->DatadumpInfoLoad(datdumpinfo, sizeof(datdumpinfo), RT_KERNEL_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

TEST_F(ProfilerTest, ModelSetSchGroupId_Profile)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelSetSchGroupId).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileDecorator_->ModelSetSchGroupId(nullptr, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, notifyreset_Profile)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::NotifyReset).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileDecorator_->NotifyReset(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, StreamClear_Profile)
{
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamClear).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileDecorator_->StreamClear(nullptr, RT_STREAM_STOP);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, RDMASend_ProfileLog)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::RDMASend).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->RDMASend(0, 0, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, RdmaDbSend_ProfileLog)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::RdmaDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->RdmaDbSend(0, 0, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, StreamDestroy_ProfileLog)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamSynchronize).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->StreamSynchronize(stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->StreamDestroy(stream, false);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, EventCreate_ProfileLog)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Event* evt = new Event();
    Event* evt2 = new Event();
    InitEmbeddedInnerHandle<Event>(evt);
    InitEmbeddedInnerHandle<Event>(evt2);
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::EventCreate).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileLogDecorator_->EventCreate(&evt, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::EventRecord).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->EventRecord(evt, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::EventDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->EventDestroy(evt);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->EventDestroy(evt2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete evt;
    delete evt2;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, RDMASend_Profiler)
{
    rtError_t error;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::RDMASend).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->RDMASend(0, 0, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, RdmaDbSend_Profiler)
{
    rtError_t error;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::RdmaDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->RdmaDbSend(0, 0, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, GetNotifyAddress_Profiler)
{
    rtError_t error;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetNotifyAddress).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->GetNotifyAddress(0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, GetNotifyAddress_Profiler_Ipc_Notify)
{
    rtError_t error;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    Notify* notify = new Notify(0, 0);
    uint64_t* notifyAddress = (uint64_t*)malloc(sizeof(uint64_t));
    notify->isIpcNotify_ = true;
    error = profiler->apiProfileDecorator_->GetNotifyAddress(notify, notifyAddress);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(notifyAddress);
    delete notify;
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, ContextSetCurrent_ProfilerLog)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ContextSetCurrent).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->ContextSetCurrent(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ModelBindStream_ProfilerLog)
{
    rtError_t error;
    rtModel_t model;
    rtModelCreate(&model, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelBindStream).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->ModelBindStream(rt_ut::UnwrapOrNull<Model>(model), stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, ModelUnbindStream_ProfilerLog)
{
    rtError_t error;
    rtModel_t model;
    rtModelCreate(&model, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelUnbindStream).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->ModelUnbindStream(rt_ut::UnwrapOrNull<Model>(model), stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, ModelExecute_ProfilerLog)
{
    rtError_t error;
    rtModel_t model;
    rtModelCreate(&model, 0);

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelExecute).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->ModelExecute(rt_ut::UnwrapOrNull<Model>(model), stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, StreamWaitEvent_ProfilerLog)
{
    rtError_t error;
    rtEvent_t event;

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    error = rtEventCreate(&event);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamWaitEvent).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->StreamWaitEvent(stream, rt_ut::UnwrapOrNull<Event>(event), 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, NotifyCreate_ProfilerLog)
{
    rtError_t error;
    rtNotify_t* notify;

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::NotifyCreate).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->NotifyCreate(0, (Notify**)&notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, NotifyDestroy_ProfilerLog)
{
    rtError_t error;

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::NotifyDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->NotifyDestroy(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, NotifyRecord_ProfilerLog)
{
    rtError_t error;

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::NotifyRecord).stubs().will(returnValue(RT_ERROR_NONE));
    profiler->apiProfileLogDecorator_->NotifyRecord(nullptr, stream);

    rtCmoTaskInfo_t cmoTask = {0};
    rtBarrierTaskInfo_t barrierTask = {0};
    // MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CmoTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->CmoTaskLaunch(&cmoTask, stream, 0);
    EXPECT_EQ(error, RT_ERROR_STREAM_CONTEXT);

    // MOCKER_CPP_VIRTUAL(apiImpl_,  &ApiImpl::BarrierTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->BarrierTaskLaunch(&barrierTask, stream, 0);
    EXPECT_EQ(error, RT_ERROR_STREAM_CONTEXT);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, CmoAddrTaskLaunch_ProfilerLog)
{
    rtError_t error;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    Stream* stream = new Stream(device, 0);

    ApiImpl* apiImpl_ = new ApiImpl();
    rtCmoAddrInfo cmoAddrTask;
    error = memset_s(&cmoAddrTask, sizeof(rtCmoAddrInfo), 0U, sizeof(rtCmoAddrInfo));
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    uint64_t destMax = sizeof(rtCmoAddrInfo);
    rtCmoOpCode_t cmoOpCode = RT_CMO_PREFETCH;
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CmoAddrTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->CmoAddrTaskLaunch(&cmoAddrTask, destMax, cmoOpCode, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, MemcpyHostTask_ProfilerLog)
{
    rtError_t error;
    void* hostPtr = (void*)0x41;
    void* devPtr = (void*)0x42;
    uint64_t count = 64 * 1024 * 1024 + 1;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemcpyHostTask).stubs().will(returnValue(RT_ERROR_NONE));

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    error = profiler->apiProfileLogDecorator_->MemcpyHostTask(
        devPtr, count, hostPtr, count, RT_MEMCPY_DEVICE_TO_DEVICE, (cce::runtime::Stream*)stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ReduceAsync_ProfilerLog)
{
    rtError_t error;
    void* devMemSrc = (void*)0x41;
    void* devMem = (void*)0x42;
    uint64_t count = 100;

    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ReduceAsync).stubs().will(returnValue(RT_ERROR_NONE));

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    error = profiler->apiProfileLogDecorator_->ReduceAsync(
        devMem, devMemSrc, count, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_FP32, (cce::runtime::Stream*)stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    delete apiImpl_;
}

TEST_F(ProfilerTest, StreamGetMode_ProfilerLog)
{
    rtError_t error;

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    uint64_t mode = 0LLU;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamGetMode).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->StreamGetMode(stream, &mode);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, NameStream_ProfilerLog)
{
    rtError_t error;

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    uint64_t mode = 0LLU;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    error = profiler->apiProfileLogDecorator_->NameStream(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete stream;
    delete device;
}

TEST_F(ProfilerTest, GetDevArgsAddr_ProfilerLog)
{
    rtError_t error;
    rtArgsEx_t* argsInfo = nullptr;
    void* devArgsAddr = nullptr;
    void* argsHandle = nullptr;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetDevArgsAddr).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->GetDevArgsAddr(stream, argsInfo, &devArgsAddr, &argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = profiler->apiProfileDecorator_->GetDevArgsAddr(stream, argsInfo, &devArgsAddr, &argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, ModelTaskUpdate001)
{
    rtError_t error;
    uint32_t streamId = 1;
    uint32_t taskId = 0;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    RawDevice* device = new RawDevice(0);
    device->Init();

    Stream* desStm = new Stream(device, 0);
    Stream* sinkStm = new Stream(device, 0);
    uint32_t desTaskId = 1;
    rtMdlTaskUpdateInfo_t para;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelTaskUpdate).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->ModelTaskUpdate(desStm, desTaskId, sinkStm, &para);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete desStm;
    delete sinkStm;
    delete apiImpl_;
    delete device;
}

TEST_F(ProfilerTest, EventCreateEx)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    Event* event = nullptr;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::EventCreateEx).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->EventCreateEx(&event, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, AicpuInfoLoad001)
{
    rtError_t error;
    uint32_t streamId = 1;
    uint32_t taskId = 0;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    RawDevice* device = new RawDevice(0);
    device->Init();

    Stream* desStm = new Stream(device, 0);
    Stream* sinkStm = new Stream(device, 0);
    uint32_t desTaskId = 1;
    char aicpu_info[16] = "aicpu info";

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::AicpuInfoLoad).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->AicpuInfoLoad(aicpu_info, 16);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete desStm;
    delete sinkStm;
    delete apiImpl_;
    delete device;
}

TEST_F(ProfilerTest, get_srvid_by_sdid_test)
{
    rtError_t error;
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    Api* apiImpl_ = new ApiImpl();
    uint32_t sdid = 0x66660000U;
    uint32_t srvid = 0;
    profiler->apiProfileDecorator_->GetServerIDBySDID(sdid, &srvid);
    error = profiler->apiProfileLogDecorator_->GetServerIDBySDID(sdid, &srvid);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetApiProfEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, GetCntNotifyAddress)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetCntNotifyAddress).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->GetCntNotifyAddress(NULL, NULL, NOTIFY_CNT_ST_SLICE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, WriteValue)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::WriteValue).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->WriteValue(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, CntNotifyWaitWithTimeout)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyWaitWithTimeout).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->CntNotifyWaitWithTimeout(NULL, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, CntNotifyCreate)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyCreate).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->CntNotifyCreate(0, NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, CntNotifyDestroy)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->CntNotifyDestroy(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, CntNotifyRecord)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyRecord).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->CntNotifyRecord(NULL, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, CntNotifyReset)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyReset).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->CntNotifyReset(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, UbDbSend)
{
    rtError_t error;
    rtUbDbInfo_t dbInfo;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::UbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->UbDbSend(&dbInfo, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, UbDbSend_ProfileLog)
{
    rtError_t error;
    rtUbDbInfo_t dbInfo;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::UbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->UbDbSend(&dbInfo, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, UbDirectSend)
{
    rtError_t error;
    rtUbWqeInfo_t wqeInfo;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::UbDirectSend).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileDecorator_->UbDirectSend(&wqeInfo, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, UbDirectSend_ProfileLog)
{
    rtError_t error;
    rtUbWqeInfo_t wqeInfo;
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    RtIniAttributes iniAttrs = {};
    iniAttrs.ioDieNum = 1U;
    ((Runtime*)Runtime::Instance())->UpdateDevPropertiesFromIniAttrs(CHIP_DAVID, iniAttrs);

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::UbDirectSend).stubs().will(returnValue(RT_ERROR_NONE));
    error = profiler->apiProfileLogDecorator_->UbDirectSend(&wqeInfo, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, CCULaunchProfi)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    rtCcuTaskInfo_t info = {0};
    info.argSize = RT_CCU_SQE_ARGS_LEN;

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CCULaunch).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = profiler->apiProfileDecorator_->CCULaunch(&info, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->CCULaunch(&info, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, fusion_kernel_launch_profile)
{
    rtError_t error;
    rtFusionArgsEx_t argsInfo = {};
    rtFunsionTaskInfo_t fusionInfo = {};

    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stream = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stream);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    ApiDecorator* apiDecorator_ = new ApiDecorator(oldApi_);
    error = apiDecorator_->FusionLaunch(&fusionInfo, stream, &argsInfo);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
    Profiler* profiler = new Profiler(oldApi_);
    profiler->Init();

    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::FusionLaunch).stubs().will(returnValue(RT_ERROR_NONE));

    error = profiler->apiProfileDecorator_->FusionLaunch(&fusionInfo, stream, &argsInfo);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
    profiler->SetProfLogEnable(true);
    error = profiler->apiProfileLogDecorator_->FusionLaunch(&fusionInfo, stream, &argsInfo);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
    profiler->SetProfLogEnable(false);
    error = profiler->apiProfileLogDecorator_->FusionLaunch(&fusionInfo, stream, &argsInfo);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    delete profiler;
    delete apiDecorator_;
    delete apiImpl_;
    delete stream;
    delete device;
}

TEST_F(ProfilerTest, RegisterAllKernel)
{
    uint32_t binary[32];
    rtDevBinary_t devBin;
    devBin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    devBin.version = 1;
    devBin.length = sizeof(binary);
    devBin.data = binary;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::RegisterAllKernel).stubs().will(returnValue(RT_ERROR_NONE));

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->RegisterAllKernel(&devBin, &program);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

TEST_F(ProfilerTest, BuffGetInfo)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BuffGetInfo).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->BuffGetInfo(RT_BUFF_GET_MBUF_BUILD_INFO, NULL, 0, NULL, NULL);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, BinaryLoad)
{
    uint32_t binary[32];
    rtDevBinary_t devBin;
    devBin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    devBin.version = 1;
    devBin.length = sizeof(binary);
    devBin.data = binary;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BinaryLoad).stubs().will(returnValue(RT_ERROR_NONE));

    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->BinaryLoad(&devBin, &program);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl_;
}

TEST_F(ProfilerTest, BinaryLoad_02)
{
    uint32_t binary[32];
    rtDevBinary_t devBin;
    devBin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    devBin.version = 1;
    devBin.length = sizeof(binary);
    devBin.data = binary;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    ApiImpl* apiImpl_ = new ApiImpl();
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    NpuDriver drv;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemAllocWithFlag).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    auto error = profiler->apiProfileDecorator_->BinaryLoad(&devBin, &program);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    profiler->SetApiProfEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, BinaryLoad_03)
{
    uint32_t binary[32];
    rtDevBinary_t devBin;
    devBin.magic = RT_DEV_BINARY_MAGIC_PLAIN;
    devBin.version = 1;
    devBin.length = sizeof(binary);
    devBin.data = binary;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    ApiImpl* apiImpl_ = new ApiImpl();
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    NpuDriver drv;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::MemCopySync).stubs().will(returnValue(RT_ERROR_DEVICE_NULL));
    auto error = profiler->apiProfileDecorator_->BinaryLoad(&devBin, &program);
    EXPECT_EQ(error, RT_ERROR_DEVICE_NULL);
    profiler->SetApiProfEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, BinaryGetFunction)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BinaryGetFunction).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->BinaryGetFunction(NULL, 1, NULL);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, BinaryUnLoad)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BinaryUnLoad).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->BinaryUnLoad(NULL);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, DevMallocCached)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DevMallocCached).stubs().will(returnValue(RT_ERROR_NONE));
    void* m_ptr = NULL;
    uint64_t m_size = 100 * sizeof(uint32_t);
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->DevMallocCached(&m_ptr, m_size, 2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetApiProfEnable(false);
    profiler->SetProfLogEnable(true);
    error = profiler->apiProfileLogDecorator_->DevMallocCached(&m_ptr, m_size, 2);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ReduceAsyncV2)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ReduceAsyncV2).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->ReduceAsyncV2(
        NULL, NULL, 1, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_FP32, NULL, NULL);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ReduceAsyncV2_CLOUD)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ReduceAsyncV2).stubs().will(returnValue(RT_ERROR_NONE));
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Profiler* profiler = rtInstance->profiler_;
    profiler->SetApiProfEnable(true);

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    int32_t version = device->GetTschVersion();
    device->SetTschVersion(TS_VERSION_REDUCE_V2_ID);

    auto error = profiler->apiProfileDecorator_->ReduceAsyncV2(
        NULL, NULL, 1, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_FP32, NULL, NULL);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    device->SetTschVersion(version);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    delete apiImpl_;
}

TEST_F(ProfilerTest, IpcOpenNotify)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::IpcOpenNotify).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->IpcOpenNotify(NULL, "test_ipc");
    profiler->SetApiProfEnable(false);
    profiler->SetProfLogEnable(true);
    error = profiler->apiProfileLogDecorator_->IpcOpenNotify(NULL, "test_ipc");
    profiler->SetProfLogEnable(false);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, SubscribeReport)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::SubscribeReport).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->SubscribeReport(0, NULL);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, CallbackLaunch)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CallbackLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->CallbackLaunch(NULL, NULL, NULL, true);
    profiler->SetApiProfEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProcessReport)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ProcessReport).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetApiProfEnable(true);
    auto error = profiler->apiProfileDecorator_->ProcessReport(0);
    profiler->SetApiProfEnable(false);
    profiler->SetProfLogEnable(true);
    error = profiler->apiProfileLogDecorator_->ProcessReport(0);
    profiler->SetProfLogEnable(false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete apiImpl_;
}

TEST_F(ProfilerTest, LaunchTest)
{
    rtError_t error;
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CmoTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BarrierTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::KernelLaunchEx).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MultipleTaskInfoLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;

    profiler->SetApiProfEnable(true);
    error = profiler->apiProfileDecorator_->CmoTaskLaunch(NULL, NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->BarrierTaskLaunch(NULL, NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetApiProfEnable(false);
    profiler->SetProfLogEnable(true);
    error = profiler->apiProfileLogDecorator_->KernelLaunchEx("", (void*)1, 1, 0, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MultipleTaskInfoLaunch(NULL, NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, DevDvppTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DevDvppMalloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DevDvppFree).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->DevDvppMalloc(NULL, 1, 0, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->DevDvppFree(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ManagedMemTest)
{
    void* hostPtr;
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ManagedMemAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ManagedMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->ManagedMemAlloc(&hostPtr, 1, 0, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ManagedMemFree(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, MemCpyTest)
{
    void* hostPtr;
    void* devPtr;
    uint64_t memsize = 64 * 1024 * 1024 + 1;
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemcpyAsync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemCopy2DSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemCopy2DAsync).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->MemcpyAsync(
        devPtr, memsize, hostPtr, memsize, RT_MEMCPY_HOST_TO_DEVICE, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error =
        profiler->apiProfileLogDecorator_->MemCopy2DSync(devPtr, 100, hostPtr, 100, 10, 1, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MemCopy2DAsync(
        devPtr, 100, hostPtr, 100, 10, 1, NULL, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, MemSetTest)
{
    void* devPtr;
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemsetAsync).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->MemSetSync(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MemsetAsync(devPtr, 60, 0, 60, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, LableTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LabelSwitchByIndex).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LabelGotoEx).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LabelListCpy).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->LabelSwitchByIndex(NULL, 2, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->LabelGotoEx(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->LabelListCpy(NULL, 0, NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, OnlineProfMallocMemsetFailure)
{
    Device* const device = Runtime::Instance()->DeviceRetain(0U, 0U);
    ASSERT_NE(device, nullptr);
    Driver* const drv = device->Driver_();
    Stream* const stream = new Stream(device, 0U);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportFeature).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(drv, &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &Driver::MemSetSync).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(drv, &Driver::HostMemAlloc).expects(never());
    EXPECT_EQ(OnlineProf::OnlineProfMalloc(stream), RT_ERROR_DRV_ERR);
    delete stream;
    Runtime::Instance()->DeviceRelease(device);
}

TEST_F(ProfilerTest, OnlineProfMallocTest)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(device, nullptr);
    RawDevice* dev = dynamic_cast<RawDevice*>(device);
    EXPECT_NE(dev, nullptr);
    NpuDriver* drv = dynamic_cast<NpuDriver*>(dev->driver_);
    EXPECT_NE(drv, nullptr);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemFlushCache).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(memset_s).stubs().will(returnValue(EOK)).then(returnValue(EOK - 1));
    auto error = OnlineProf::OnlineProfMalloc(stream);
    EXPECT_NE(error, RT_ERROR_NONE);
    delete stream;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ProfilerTest, OnlineProfFreeTest)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(device, nullptr);
    RawDevice* dev = dynamic_cast<RawDevice*>(device);
    EXPECT_NE(dev, nullptr);
    NpuDriver* drv = dynamic_cast<NpuDriver*>(dev->driver_);
    EXPECT_NE(drv, nullptr);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    auto error = OnlineProf::OnlineProfFree(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete stream;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ProfilerTest, GetOnlineProfilingDataTest)
{
    uint8_t deviceMem[512];
    uint8_t hostRtMem[512];
    uint8_t hostTsMem[512];
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(device, nullptr);
    RawDevice* dev = dynamic_cast<RawDevice*>(device);
    EXPECT_NE(dev, nullptr);
    NpuDriver* drv = dynamic_cast<NpuDriver*>(dev->driver_);
    EXPECT_NE(drv, nullptr);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    stream->SetOnProfDeviceAddr((void*)&deviceMem);
    stream->SetOnProfHostRtAddr((void*)&hostRtMem);
    stream->SetOnProfHostTsAddr((void*)&hostTsMem);
    rtProfDataInfo_t pProfData = {0};
    auto error = OnlineProf::GetOnlineProfilingData(stream, &pProfData, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete stream;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(ProfilerTest, GetOnlineProfilingDataCopyDataTest)
{
    uint8_t* deviceMem = new uint8_t[ONLINEPROF_MEM_SIZE]();
    uint8_t* hostRtMem = new uint8_t[ONLINEPROF_MEM_SIZE]();
    uint8_t* hostTsMem = new uint8_t[ONLINEPROF_MEM_SIZE]();
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    EXPECT_NE(device, nullptr);
    RawDevice* dev = dynamic_cast<RawDevice*>(device);
    EXPECT_NE(dev, nullptr);
    NpuDriver* drv = dynamic_cast<NpuDriver*>(dev->driver_);
    EXPECT_NE(drv, nullptr);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    Stream* otherStream = new Stream(device, 0);
    EXPECT_NE(otherStream, nullptr);

    stream->SetOnProfDeviceAddr(deviceMem);
    stream->SetOnProfHostRtAddr(hostRtMem);
    stream->SetOnProfHostTsAddr(hostTsMem);
    uint64_t* const rtReadAddr = RtPtrToPtr<uint64_t*>(hostRtMem);
    uint64_t* const rtWriteAddr = RtValueToPtr<uint64_t*>(RtPtrToValue(hostRtMem) + (ONLINEPROF_HEAD_SIZE / 2U));
    rtProfDataInfo_t* const profRtSourceData =
        RtValueToPtr<rtProfDataInfo_t*>(RtPtrToValue(hostRtMem) + ONLINEPROF_HEAD_SIZE);
    uint64_t* const tsReadAddr = RtPtrToPtr<uint64_t*>(hostTsMem);
    uint64_t* const tsWriteAddr = RtValueToPtr<uint64_t*>(RtPtrToValue(hostTsMem) + (ONLINEPROF_HEAD_SIZE / 2U));
    rtProfDataInfo_t* const profTsSourceData =
        RtValueToPtr<rtProfDataInfo_t*>(RtPtrToValue(hostTsMem) + ONLINEPROF_HEAD_SIZE);

    *rtReadAddr = 1U;
    *rtWriteAddr = 3U;
    *tsReadAddr = 0U;
    *tsWriteAddr = 0U;
    int32_t args0 = 10;
    int32_t args1 = 20;
    rtSmDesc_t smDesc0 = {};
    rtSmDesc_t smDesc1 = {};
    profRtSourceData[1].stubFunc = reinterpret_cast<void*>(0x1000UL);
    profRtSourceData[1].blockDim = 4U;
    profRtSourceData[1].args = &args0;
    profRtSourceData[1].argsSize = sizeof(args0);
    profRtSourceData[1].smDesc = &smDesc0;
    profRtSourceData[1].stream = reinterpret_cast<rtStream_t>(stream);
    profTsSourceData[1].totalcycle = 101U;
    profTsSourceData[1].ovcycle = 11U;
    profRtSourceData[2].stubFunc = reinterpret_cast<void*>(0x2000UL);
    profRtSourceData[2].blockDim = 8U;
    profRtSourceData[2].args = &args1;
    profRtSourceData[2].argsSize = sizeof(args1);
    profRtSourceData[2].smDesc = &smDesc1;
    profRtSourceData[2].stream = reinterpret_cast<rtStream_t>(otherStream);
    profTsSourceData[2].totalcycle = 202U;
    profTsSourceData[2].ovcycle = 22U;

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::MemCopySync).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    rtProfDataInfo_t profData[2] = {};
    auto error = OnlineProf::GetOnlineProfilingData(stream, profData, 2U);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(profData[0].stubFunc, profRtSourceData[1].stubFunc);
    EXPECT_EQ(profData[0].blockDim, profRtSourceData[1].blockDim);
    EXPECT_EQ(profData[0].args, profRtSourceData[1].args);
    EXPECT_EQ(profData[0].argsSize, profRtSourceData[1].argsSize);
    EXPECT_EQ(profData[0].smDesc, profRtSourceData[1].smDesc);
    EXPECT_EQ(profData[0].stream, profRtSourceData[1].stream);
    EXPECT_EQ(profData[0].totalcycle, profTsSourceData[1].totalcycle);
    EXPECT_EQ(profData[0].ovcycle, profTsSourceData[1].ovcycle);
    EXPECT_EQ(profData[1].stubFunc, profRtSourceData[2].stubFunc);
    EXPECT_EQ(profData[1].blockDim, profRtSourceData[2].blockDim);
    EXPECT_EQ(profData[1].args, profRtSourceData[2].args);
    EXPECT_EQ(profData[1].argsSize, profRtSourceData[2].argsSize);
    EXPECT_EQ(profData[1].smDesc, profRtSourceData[2].smDesc);
    EXPECT_EQ(profData[1].stream, profRtSourceData[2].stream);
    EXPECT_EQ(profData[1].totalcycle, profTsSourceData[2].totalcycle);
    EXPECT_EQ(profData[1].ovcycle, profTsSourceData[2].ovcycle);
    EXPECT_EQ(*rtReadAddr, 3U);
    EXPECT_EQ(*tsReadAddr, *rtReadAddr);
    EXPECT_EQ(*tsWriteAddr, *rtWriteAddr);

    stream->SetOnProfDeviceAddr(nullptr);
    stream->SetOnProfHostRtAddr(nullptr);
    stream->SetOnProfHostTsAddr(nullptr);
    delete otherStream;
    delete stream;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    delete[] hostTsMem;
    delete[] hostRtMem;
    delete[] deviceMem;
}

TEST_F(ProfilerTest, ProfileDecoratorNotifyApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyCreate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyRecord).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyReset).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CntNotifyWaitWithTimeout).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetCntNotifyAddress).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileDecorator_->CntNotifyCreate(0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->CntNotifyDestroy(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->CntNotifyRecord(nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->CntNotifyReset(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->CntNotifyWaitWithTimeout(nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->GetCntNotifyAddress(nullptr, nullptr, NOTIFY_TABLE_SLICE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileDecoratorMemApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ReduceAsync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetRunMode).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CmoAddrTaskLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CtxGetOverflowAddr).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileDecorator_->ReduceAsync(
        nullptr, nullptr, 0, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_FP32, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->GetRunMode(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->CmoAddrTaskLaunch(nullptr, 0, RT_CMO_PREFETCH, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->CtxGetOverflowAddr(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileDecoratorDeviceApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetDeviceSatStatus).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CleanDeviceSatStatus).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemWriteValue).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemWaitValue).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LaunchHostFunc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::WriteValue).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelExecuteSync).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileDecorator_->GetDeviceSatStatus(nullptr, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->CleanDeviceSatStatus(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->MemWriteValue(nullptr, 0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->MemWaitValue(nullptr, 0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->LaunchHostFunc(nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->WriteValue(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->ModelExecuteSync(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileLogDecoratorBinaryApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DevBinaryUnRegister).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MetadataRegister).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DependencyRegister).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BinaryLoad).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BinaryGetFunction).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BinaryGetFunctionByName).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BinaryUnLoad).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->DevBinaryUnRegister(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MetadataRegister(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->DependencyRegister(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->BinaryLoad(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->BinaryGetFunction(nullptr, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->BinaryGetFunctionByName(nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->BinaryUnLoad(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileLogDecoratorKernelApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CpuKernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CpuKernelLaunchExWithArgs).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LaunchKernel).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::AicpuInfoLoad).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->CpuKernelLaunch(nullptr, 0, nullptr, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->CpuKernelLaunchExWithArgs(nullptr, 0, nullptr, nullptr, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->LaunchKernel(nullptr, 0, nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->AicpuInfoLoad(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileLogDecoratorMemApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetNotifyAddress).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::BuffGetInfo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(
        apiImpl_, static_cast<rtError_t (ApiImpl::*)(void** const, const uint64_t, const rtMemType_t, const uint16_t)>(
                      &ApiImpl::DevMalloc))
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DevFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ReduceAsyncV2).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->GetNotifyAddress(nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->BuffGetInfo(RT_BUFF_GET_MBUF_TIMEOUT_INFO, nullptr, 0, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->DevMalloc(nullptr, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->DevFree(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MemCopySync(nullptr, 0, nullptr, 0, RT_MEMCPY_HOST_TO_HOST, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ReduceAsyncV2(
        nullptr, nullptr, 0, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_FP32, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileLogDecoratorStreamApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamCreate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::StreamSetMode).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->StreamCreate(nullptr, 0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->StreamSetMode(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileLogDecoratorDeviceApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::SetDevice).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DeviceReset).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::DeviceResetForce).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ContextCreate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ContextDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CtxGetOverflowAddr).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetDeviceSatStatus).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CleanDeviceSatStatus).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->SetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->DeviceReset(0, true);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->DeviceResetForce(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ContextCreate(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ContextDestroy(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->CtxGetOverflowAddr(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->GetDeviceSatStatus(nullptr, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->CleanDeviceSatStatus(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileLogDecoratorNormalApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::EventSynchronize).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::NotifyWait).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::CallbackLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::GetRunMode).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::SubscribeReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::UnSubscribeReport).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemWriteValue).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemWaitValue).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::MemcpyBatchAsync).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->EventSynchronize(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->NotifyWait(nullptr, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->CallbackLaunch(nullptr, nullptr, nullptr, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->GetRunMode(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->SubscribeReport(0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->UnSubscribeReport(0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MemWriteValue(nullptr, 0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MemWaitValue(nullptr, 0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->MemcpyBatchAsync(
        nullptr, nullptr, nullptr, nullptr, 0, nullptr, nullptr, 0, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, ProfileLogDecoratorModelApiTest)
{
    ApiImpl* apiImpl_ = new ApiImpl();
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelCreate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelExecuteSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelSetSchGroupId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::ModelTaskUpdate).stubs().will(returnValue(RT_ERROR_NONE));
    Profiler* profiler = ((Runtime*)Runtime::Instance())->profiler_;
    profiler->SetProfLogEnable(true);
    auto error = profiler->apiProfileLogDecorator_->ModelCreate(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ModelDestroy(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ModelExecuteSync(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ModelSetSchGroupId(nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileLogDecorator_->ModelTaskUpdate(nullptr, 0, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    profiler->SetProfLogEnable(false);
    delete apiImpl_;
}

TEST_F(ProfilerTest, get_overflow_capability_david)
{
    rtError_t error;
    int64_t value = 0;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    error = rtGetRtCapability(FEATURE_TYPE_AICPU_OVERFLOW_DUMP, 0, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
}

// 测试 FillKernelLaunchExtInfo 函数 - 非 AICore 任务
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_NonAICoreTask)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    MsprofRuntimeTrack runtimeTrack = {};
    runtimeTrack.taskType = taskInfo.type;
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    // 非 AICore 任务，taskType 保持不变
    EXPECT_EQ(runtimeTrack.taskType, TS_TASK_TYPE_MEMCPY);
}

// 测试 FillKernelLaunchExtInfo 函数 - AICore 任务但 kernel 为 null
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_AICoreKernelNull)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.dim = 512U;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;
    taskInfo.u.aicTaskInfo.kernel = nullptr;
    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);
    // kernel 为 null 时仍填充 numBlocks 和 argsSize，ratio = 0
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.numBlocks, 512U);
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.argsSize, 256U);
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.ratio, 0U);
}

// 测试 FillKernelLaunchExtInfo 函数 - 非 SIMT AICore 任务
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_NonSimtTask)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.dim = 1024U;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(NO_MIX);
    kernel.SetTaskRation(0U);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.numBlocks, 1024U);
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.argsSize, 256U);
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.ratio, 0U);
}

// 测试 FillKernelLaunchExtInfo 函数 - SIMT AICore 任务
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_SimtTask)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.argsSize = 512U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 64U;

    rtDim3 gridDim = {16U, 8U, 1U};
    rtDim3 blockDim = {256U, 1U, 1U};
    taskInfo.u.aicTaskInfo.gridDim = gridDim;
    taskInfo.u.aicTaskInfo.blockDim = blockDim;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.gridDim.x, 16U);
    EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.gridDim.y, 8U);
    EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.gridDim.z, 1U);
    EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.blockDim.x, 256U);
    EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.blockDim.y, 1U);
    EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.blockDim.z, 1U);
    EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.argsSize, 448U); // 512 - 64
}

// 测试 FillKernelLaunchExtInfo 函数 - argsSize 截断
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_ArgsSizeTruncate)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.argsSize = 100000U; // 大于 UINT16_MAX
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;
    taskInfo.u.aicTaskInfo.comm.dim = 10U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(NO_MIX);
    kernel.SetTaskRation(0U);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    // argsSize = 100000 - 100 = 99900，截断为 UINT16_MAX (65535)
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.argsSize, UINT16_MAX);
}

// Profiling retains its uint16_t ABI and saturates grid x without changing task dimensions.
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_GridDimSaturate)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 1U;

    rtDim3 gridDim = {70000U, 8U, 1U}; // x 超出 uint16_t
    rtDim3 blockDim = {256U, 1U, 1U};
    taskInfo.u.aicTaskInfo.gridDim = gridDim;
    taskInfo.u.aicTaskInfo.blockDim = blockDim;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    for (const uint32_t x : {65534U, 65535U, 65536U, 70000U, static_cast<uint32_t>(INT32_MAX)}) {
        taskInfo.u.aicTaskInfo.gridDim.x = x;
        FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);
        EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.gridDim.x, x > UINT16_MAX ? UINT16_MAX : x);
        EXPECT_EQ(taskInfo.u.aicTaskInfo.gridDim.x, x);
        EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.gridDim.y, 8U);
        EXPECT_EQ(runtimeTrack.extInfo.simtKernelInfo.blockDim.x, 256U);
    }
}

// 测试 FillKernelLaunchExtInfo 函数 - MIX_AIC 伪混合不采集 ratio
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_MixAicNoRatio)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.dim = 100U;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(MIX_AIC);
    kernel.SetTaskRation(100U);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    // MIX_AIC 伪混合不采集 ratio，期望 0
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.ratio, 0U);
}

// 测试 FillKernelLaunchExtInfo 函数 - MIX_AIV 伪混合不采集 ratio
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_MixAivNoRatio)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.dim = 100U;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(MIX_AIV);
    kernel.SetTaskRation(100U);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    // MIX_AIV 伪混合不采集 ratio，期望 0
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.ratio, 0U);
}

// 测试 FillKernelLaunchExtInfo 函数 - MIX_AIC_AIV_MAIN_AIC 采集 ratio
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_MixAicAivMainAicRatio)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.dim = 100U;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(MIX_AIC_AIV_MAIN_AIC);
    kernel.SetTaskRation(2U);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    // MIX_AIC_AIV_MAIN_AIC 采集 ratio = taskRation & 0x7 = 2
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.ratio, static_cast<uint8_t>(2U & 0x7U));
}

// 测试 FillKernelLaunchExtInfo 函数 - MIX_AIC_AIV_MAIN_AIV 采集 ratio
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_MixAicAivMainAivRatio)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.dim = 100U;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(MIX_AIC_AIV_MAIN_AIV);
    kernel.SetTaskRation(2U);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    // MIX_AIC_AIV_MAIN_AIV 采集 ratio = taskRation & 0x7 = 2
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.ratio, static_cast<uint8_t>(2U & 0x7U));
}

// 测试 FillKernelLaunchExtInfo 函数 - MIX_AIC_AIV_MAIN_AIC ratio 截断
TEST_F(ProfilerTest, FillKernelLaunchExtInfo_MixAicAivMainAicRatioTruncate)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.dim = 100U;
    taskInfo.u.aicTaskInfo.comm.argsSize = 256U;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(MIX_AIC_AIV_MAIN_AIC);
    kernel.SetTaskRation(100U); // 超出 3位范围
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    FillKernelLaunchExtInfo(runtimeTrack, &taskInfo);

    // ratio 截断为 3位 (100 & 0x7 = 4)
    EXPECT_EQ(runtimeTrack.extInfo.kernelInfo.ratio, static_cast<uint8_t>(100U & 0x7U));
}

// 测试 ChangeTrackDataTaskType 函数 - SIMT 任务
TEST_F(ProfilerTest, ChangeTrackDataTaskType_SimtTask)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.simtParamOffset = 100U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    runtimeTrack.taskType = taskInfo.type;
    ChangeTrackDataTaskType(runtimeTrack, &taskInfo);

    EXPECT_EQ(runtimeTrack.taskType, static_cast<uint64_t>(ProfTaskType::PROF_TASK_TYPE_KERNEL_SIMT));
}

// 测试 ChangeTrackDataTaskType 函数 - MIX_AIC 任务
TEST_F(ProfilerTest, ChangeTrackDataTaskType_MixAicTask)
{
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.simtParamOffset = 0U;

    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("", 0ULL, &stubProg, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetMixType(MIX_AIC);
    taskInfo.u.aicTaskInfo.kernel = &kernel;

    MsprofRuntimeTrack runtimeTrack = {};
    runtimeTrack.taskType = taskInfo.type;
    ChangeTrackDataTaskType(runtimeTrack, &taskInfo);

    EXPECT_EQ(runtimeTrack.taskType, TS_TASK_TYPE_KERNEL_MIX_AIC);
}

// ==================== RuntimeProfilerStop和CaptureModel复位覆盖 ====================

// RuntimeProfilerStop不再依赖当前Context，只负责UnInit
TEST_F(ProfilerTest, RuntimeProfilerStop_NullContext)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    ASSERT_NE(profiler, nullptr);

    // 确保当前线程无 ctx
    InnerThreadLocalContainer::SetCurCtx(nullptr);

    MOCKER_CPP(&ProfilingAgent::UnInit).stubs().will(returnValue(RT_ERROR_NONE));
    profiler->RuntimeProfilerStop();
    GlobalMockObject::verify();
}

// Profiling控制线程没有Context时，仍复位所有Context中的CaptureModel
TEST_F(ProfilerTest, ResetCaptureModelTrackDataReportFlag_WithoutCurrentContext)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    ASSERT_NE(profiler, nullptr);

    int32_t devId = 0;
    Context* ctx = GetPrimaryContextForProfiler(devId);
    ASSERT_NE(ctx, nullptr);

    CaptureModel* captureMdl = new CaptureModel();
    captureMdl->context_ = ctx;
    captureMdl->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;
    captureMdl->trackDataReportFlag_ = true;
    ctx->models_.push_back(captureMdl);

    Context* resetThreadCtx = ctx;
    std::thread resetThread([&]() {
        resetThreadCtx = rt->CurrentContext();
        ContextManage::ResetCaptureModelTrackDataReportFlag();
    });
    resetThread.join();

    EXPECT_EQ(resetThreadCtx, nullptr);
    EXPECT_FALSE(captureMdl->trackDataReportFlag_);

    ctx->models_.remove(captureMdl);
    delete captureMdl;
    ReleasePrimaryContextForProfiler(devId);
}

// 全Context复位忽略非CaptureModel
TEST_F(ProfilerTest, ResetCaptureModelTrackDataReportFlag_WithNormalModel)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    ASSERT_NE(profiler, nullptr);

    int32_t devId = 0;
    Context* ctx = GetPrimaryContextForProfiler(devId);
    ASSERT_NE(ctx, nullptr);

    Model* normalMdl = new Model(ModelType::RT_MODEL_NORMAL);
    normalMdl->context_ = ctx;
    ctx->models_.push_back(normalMdl);

    ContextManage::ResetCaptureModelTrackDataReportFlag();

    ctx->models_.remove(normalMdl);
    delete normalMdl;
    ReleasePrimaryContextForProfiler(devId);
}

// RuntimeProfilerStop: UnInit 失败 → COND_RETURN_VOID 提前返回
TEST_F(ProfilerTest, RuntimeProfilerStop_UnInitFailed)
{
    Runtime* rt = ((Runtime*)Runtime::Instance());
    profiler = rt->profiler_;
    ASSERT_NE(profiler, nullptr);

    InnerThreadLocalContainer::SetCurCtx(nullptr);

    MOCKER_CPP(&ProfilingAgent::UnInit).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    profiler->RuntimeProfilerStop();
    GlobalMockObject::verify();
}

TEST_F(ProfilerTest, RuntimeTrackRecordWaitStructSize)
{
    EXPECT_EQ(sizeof(MSprofEventInfo), 16U);
    EXPECT_EQ(sizeof(MSprofNotifyInfo), 16U);
    EXPECT_EQ(sizeof(MsprofRuntimeTrack), 40U);
    EXPECT_EQ(sizeof(MsprofRuntimeTrackV2), 40U);
}

TEST_F(ProfilerTest, ModifyTrackData_ClearsReusedEventExtInfoForAicpu)
{
    Event event(nullptr, RT_EVENT_TIME_LINE, nullptr);
    TaskInfo eventTask = {};
    eventTask.type = TS_TASK_TYPE_EVENT_RECORD;
    eventTask.u.eventRecordTaskInfo.event = &event;
    eventTask.u.eventRecordTaskInfo.eventid = TIMELINE_EVENT_ID;

    RuntimeProfTrackData trackData = {};
    MsprofRuntimeTrack& runtimeTrack = trackData.compactInfo.data.runtimeTrack;
    runtimeTrack.taskType = eventTask.type;
    ASSERT_TRUE(FillRecordWaitTrackInfo(eventTask, runtimeTrack));
    ASSERT_EQ(runtimeTrack.extInfo.kernelInfo.numBlocks, static_cast<uint16_t>(TIMELINE_EVENT_ID));

    TaskInfo aicpuTask = {};
    aicpuTask.type = TS_TASK_TYPE_KERNEL_AICPU;
    Profiler profiler(nullptr);
    profiler.ModifyTrackData(&aicpuTask, 0U, &trackData);

    EXPECT_EQ(runtimeTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_KERNEL_AICPU));
    EXPECT_EQ(static_cast<uint32_t>(runtimeTrack.tsId), 0U);
    for (const uint8_t value : runtimeTrack.extInfo.rsv) {
        EXPECT_EQ(value, 0U);
    }
}

TEST_F(ProfilerTest, ReportTrackDataV2_DoesNotCopyRecordWaitExtInfo)
{
    Stream stream(static_cast<Device*>(nullptr), 0U);
    Model captureModel(RT_MODEL_CAPTURE_MODEL);
    stream.SetModel(&captureModel);

    TaskInfo taskInfo = {};
    RuntimeProfTrackData v1TrackData = {};
    v1TrackData.compactInfo.data.runtimeTrack.taskId = 7U;
    v1TrackData.compactInfo.data.runtimeTrack.taskType = TS_TASK_TYPE_EVENT_RECORD;
    v1TrackData.compactInfo.data.runtimeTrack.kernelName = 11U;
    (void)memset_s(
        &v1TrackData.compactInfo.data.runtimeTrack.extInfo, sizeof(v1TrackData.compactInfo.data.runtimeTrack.extInfo),
        0xFF, sizeof(v1TrackData.compactInfo.data.runtimeTrack.extInfo));

    g_lastRuntimeTrackV2 = {};
    MOCKER(MsprofReportCompactInfo).expects(once()).will(invoke(MsprofReportRuntimeTrackV2CaptureStub));
    Profiler profiler(nullptr);
    profiler.ReportTrackDataV2(&stream, &taskInfo, 3U, v1TrackData, true);

    EXPECT_EQ(g_lastRuntimeTrackV2.type, RT_PROFILE_TYPE_TASK_TRACK_V2);
    EXPECT_EQ(g_lastRuntimeTrackV2.data.runtimeTrackV2.taskId, 7U);
    EXPECT_EQ(g_lastRuntimeTrackV2.data.runtimeTrackV2.taskType, TS_TASK_TYPE_EVENT_RECORD);
    const uint8_t* const extInfo = reinterpret_cast<const uint8_t*>(&g_lastRuntimeTrackV2.data.runtimeTrackV2.extInfo);
    for (size_t i = 0U; i < sizeof(g_lastRuntimeTrackV2.data.runtimeTrackV2.extInfo); ++i) {
        EXPECT_EQ(extInfo[i], 0U);
    }
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_EventRecordAndWait)
{
    constexpr uint64_t eventFlag = 0x35U;
    constexpr uint32_t recordFlag = 3U;
    constexpr uint32_t waitFlag = 5U;
    constexpr int32_t eventId = 17;
    Event event(nullptr, eventFlag, nullptr);
    event.SetRecordFlag(recordFlag);
    event.SetWaitFlag(waitFlag);

    TaskInfo recordTask = {};
    recordTask.type = TS_TASK_TYPE_EVENT_RECORD;
    recordTask.u.eventRecordTaskInfo.event = &event;
    recordTask.u.eventRecordTaskInfo.eventid = eventId;
    MsprofRuntimeTrack recordTrack = {};
    recordTrack.taskType = recordTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(recordTask, recordTrack));
    EXPECT_EQ(recordTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_EVENT_RECORD));
    EXPECT_EQ(recordTrack.extInfo.eventInfo.key, static_cast<uint64_t>(eventId));
    EXPECT_EQ(recordTrack.extInfo.eventInfo.eventFlag, static_cast<uint32_t>(eventFlag));
    EXPECT_EQ(recordTrack.extInfo.eventInfo.flag, recordFlag);

    TaskInfo waitTask = {};
    waitTask.type = TS_TASK_TYPE_STREAM_WAIT_EVENT;
    waitTask.u.eventWaitTaskInfo.event = &event;
    waitTask.u.eventWaitTaskInfo.eventId = eventId;
    MsprofRuntimeTrack waitTrack = {};
    waitTrack.taskType = waitTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(waitTask, waitTrack));
    EXPECT_EQ(waitTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_STREAM_WAIT_EVENT));
    EXPECT_EQ(waitTrack.extInfo.eventInfo.key, static_cast<uint64_t>(eventId));
    EXPECT_EQ(waitTrack.extInfo.eventInfo.eventFlag, static_cast<uint32_t>(eventFlag));
    EXPECT_EQ(waitTrack.extInfo.eventInfo.flag, waitFlag);
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_DavidCountEvent)
{
    constexpr int32_t eventId = 0x1234;
    constexpr uint32_t countValue = 0x56789ABCU;
    const uint64_t expectedKey =
        (static_cast<uint64_t>(static_cast<uint32_t>(eventId)) << 32U) | static_cast<uint64_t>(countValue);
    Event event(nullptr, RT_EVENT_DEFAULT, nullptr);

    TaskInfo recordTask = {};
    recordTask.type = TS_TASK_TYPE_DAVID_EVENT_RECORD;
    recordTask.u.davidEventRecordTaskInfo.event = &event;
    recordTask.u.davidEventRecordTaskInfo.eventId = eventId;
    recordTask.u.davidEventRecordTaskInfo.isCountNotify = 1U;
    recordTask.u.davidEventRecordTaskInfo.countValue = countValue;
    MsprofRuntimeTrack recordTrack = {};
    recordTrack.taskType = recordTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(recordTask, recordTrack));
    EXPECT_EQ(recordTrack.extInfo.eventInfo.key, expectedKey);

    TaskInfo waitTask = {};
    waitTask.type = TS_TASK_TYPE_DAVID_EVENT_WAIT;
    waitTask.u.davidEventWaitTaskInfo.event = &event;
    waitTask.u.davidEventWaitTaskInfo.eventId = eventId;
    waitTask.u.davidEventWaitTaskInfo.isCountNotify = 1U;
    waitTask.u.davidEventWaitTaskInfo.countValue = countValue;
    MsprofRuntimeTrack waitTrack = {};
    waitTrack.taskType = waitTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(waitTask, waitTrack));
    EXPECT_EQ(waitTrack.extInfo.eventInfo.key, expectedKey);
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_MemoryEventMapping)
{
    constexpr uint64_t eventAddr = 0x12345678ULL;
    Event event(nullptr, RT_EVENT_DEFAULT, nullptr);

    TaskInfo recordTask = {};
    recordTask.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    recordTask.u.memWriteValueTask.event = &event;
    recordTask.u.memWriteValueTask.devAddr = eventAddr;
    recordTask.u.memWriteValueTask.value = 1U;
    MsprofRuntimeTrack recordTrack = {};
    recordTrack.taskType = recordTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(recordTask, recordTrack));
    EXPECT_EQ(recordTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_EVENT_RECORD));
    EXPECT_EQ(recordTrack.extInfo.eventInfo.key, eventAddr);

    TaskInfo resetTask = {};
    resetTask.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    resetTask.u.memWriteValueTask.event = &event;
    resetTask.u.memWriteValueTask.devAddr = eventAddr;
    resetTask.u.memWriteValueTask.value = 0U;
    MsprofRuntimeTrack resetTrack = {};
    (void)memset_s(&resetTrack.extInfo, sizeof(resetTrack.extInfo), 0xFF, sizeof(resetTrack.extInfo));
    resetTrack.taskType = resetTask.type;
    EXPECT_FALSE(FillRecordWaitTrackInfo(resetTask, resetTrack));
    EXPECT_EQ(resetTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_EVENT_RESET));
    for (const uint8_t value : resetTrack.extInfo.rsv) {
        EXPECT_EQ(value, 0U);
    }

    TaskInfo waitTask = {};
    waitTask.type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    waitTask.u.memWaitValueTask.event = &event;
    waitTask.u.memWaitValueTask.devAddr = eventAddr;
    MsprofRuntimeTrack waitTrack = {};
    waitTrack.taskType = waitTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(waitTask, waitTrack));
    EXPECT_EQ(waitTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_STREAM_WAIT_EVENT));
    EXPECT_EQ(waitTrack.extInfo.eventInfo.key, eventAddr);

    TaskInfo memoryTask = {};
    memoryTask.type = TS_TASK_TYPE_MEM_WRITE_VALUE;
    memoryTask.u.memWriteValueTask.event = nullptr;
    MsprofRuntimeTrack memoryTrack = {};
    memoryTrack.taskType = memoryTask.type;
    EXPECT_FALSE(FillRecordWaitTrackInfo(memoryTask, memoryTrack));
    EXPECT_EQ(memoryTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_MEM_WRITE_VALUE));

    TaskInfo memoryWaitTask = {};
    memoryWaitTask.type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    memoryWaitTask.u.memWaitValueTask.event = nullptr;
    MsprofRuntimeTrack memoryWaitTrack = {};
    memoryWaitTrack.taskType = memoryWaitTask.type;
    EXPECT_FALSE(FillRecordWaitTrackInfo(memoryWaitTask, memoryWaitTrack));
    EXPECT_EQ(memoryWaitTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_MEM_WAIT_VALUE));
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_RevisedNotifyWait)
{
    constexpr int32_t eventId = 0x2AB;
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_STREAM_WAIT_EVENT;
    taskInfo.u.eventWaitTaskInfo.event = nullptr;
    taskInfo.u.eventWaitTaskInfo.eventId = eventId;
    taskInfo.u.eventWaitTaskInfo.eventWaitFlag = 1U;

    MsprofRuntimeTrack runtimeTrack = {};
    runtimeTrack.taskType = taskInfo.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(taskInfo, runtimeTrack));
    EXPECT_EQ(runtimeTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_NOTIFY_WAIT));
    EXPECT_EQ(runtimeTrack.extInfo.notifyInfo.key, static_cast<uint64_t>(eventId));
    for (const uint8_t value : runtimeTrack.extInfo.notifyInfo.rsv) {
        EXPECT_EQ(value, 0U);
    }
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_NotifyRecordKinds)
{
    constexpr uint32_t notifyId = 39U;

    TaskInfo notifyTask = {};
    notifyTask.type = TS_TASK_TYPE_NOTIFY_RECORD;
    notifyTask.u.notifyrecordTask.notifyId = notifyId;
    notifyTask.u.notifyrecordTask.isCountNotify = false;
    notifyTask.u.notifyrecordTask.uInfo.singleBitNtfyInfo.isNotifyReset = false;
    MsprofRuntimeTrack notifyTrack = {};
    notifyTrack.taskType = notifyTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(notifyTask, notifyTrack));
    EXPECT_EQ(notifyTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_NOTIFY_RECORD));
    EXPECT_EQ(notifyTrack.extInfo.notifyInfo.key, static_cast<uint64_t>(notifyId));

    notifyTask.u.notifyrecordTask.uInfo.singleBitNtfyInfo.isNotifyReset = true;
    MsprofRuntimeTrack resetTrack = {};
    (void)memset_s(&resetTrack.extInfo, sizeof(resetTrack.extInfo), 0xFF, sizeof(resetTrack.extInfo));
    resetTrack.taskType = notifyTask.type;
    EXPECT_FALSE(FillRecordWaitTrackInfo(notifyTask, resetTrack));
    EXPECT_EQ(resetTrack.taskType, static_cast<uint64_t>(ProfTaskType::PROF_TASK_TYPE_NOTIFY_RESET));
    for (const uint8_t value : resetTrack.extInfo.rsv) {
        EXPECT_EQ(value, 0U);
    }

    TaskInfo countTask = {};
    countTask.type = TS_TASK_TYPE_NOTIFY_RECORD;
    countTask.u.notifyrecordTask.notifyId = notifyId;
    countTask.u.notifyrecordTask.isCountNotify = true;
    MsprofRuntimeTrack countTrack = {};
    countTrack.taskType = countTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(countTask, countTrack));
    EXPECT_EQ(countTrack.taskType, static_cast<uint64_t>(ProfTaskType::PROF_TASK_TYPE_COUNT_NOTIFY_RECORD));
    EXPECT_EQ(countTrack.extInfo.notifyInfo.key, static_cast<uint64_t>(notifyId));
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_NotifyWaitKinds)
{
    constexpr uint32_t notifyId = 41U;

    TaskInfo notifyTask = {};
    notifyTask.type = TS_TASK_TYPE_NOTIFY_WAIT;
    notifyTask.u.notifywaitTask.notifyId = notifyId;
    MsprofRuntimeTrack notifyTrack = {};
    notifyTrack.taskType = notifyTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(notifyTask, notifyTrack));
    EXPECT_EQ(notifyTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_NOTIFY_WAIT));
    EXPECT_EQ(notifyTrack.extInfo.notifyInfo.key, static_cast<uint64_t>(notifyId));

    notifyTask.u.notifywaitTask.isCountNotify = true;
    MsprofRuntimeTrack countTrack = {};
    countTrack.taskType = notifyTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(notifyTask, countTrack));
    EXPECT_EQ(countTrack.taskType, static_cast<uint64_t>(ProfTaskType::PROF_TASK_TYPE_COUNT_NOTIFY_WAIT));
    EXPECT_EQ(countTrack.extInfo.notifyInfo.key, static_cast<uint64_t>(notifyId));

    notifyTask.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;
    notifyTask.u.endGraphNotifyWaitTask.notifyId = notifyId;
    notifyTask.u.endGraphNotifyWaitTask.isSoftwareSqCaptureModel = false;
    MsprofRuntimeTrack endGraphNotifyTrack = {};
    endGraphNotifyTrack.taskType = notifyTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(notifyTask, endGraphNotifyTrack));
    EXPECT_EQ(endGraphNotifyTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT));
    EXPECT_EQ(endGraphNotifyTrack.extInfo.notifyInfo.key, static_cast<uint64_t>(notifyId));

    notifyTask.u.endGraphNotifyWaitTask.endGraphModel = reinterpret_cast<Model*>(static_cast<uintptr_t>(1U));
    notifyTask.u.endGraphNotifyWaitTask.isSoftwareSqCaptureModel = true;
    MsprofRuntimeTrack softwareEndGraphTrack = {};
    softwareEndGraphTrack.taskType = static_cast<uint64_t>(ProfTaskType::PROF_TASK_TYPE_MODEL_WAIT_COMPLETE);
    softwareEndGraphTrack.extInfo.modelInfo.modelId = 7U;
    EXPECT_FALSE(FillRecordWaitTrackInfo(notifyTask, softwareEndGraphTrack));
    EXPECT_EQ(softwareEndGraphTrack.taskType, static_cast<uint64_t>(ProfTaskType::PROF_TASK_TYPE_MODEL_WAIT_COMPLETE));
    EXPECT_EQ(softwareEndGraphTrack.extInfo.modelInfo.modelId, 7U);
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_CaptureExternalAndIpc)
{
    constexpr uint64_t captureAddr = 0x12345678ULL;
    constexpr uint64_t ipcRecordAddr = 0x98765432ULL;
    constexpr uint64_t ipcWaitAddr = 0x87654321ULL;
    Event event(nullptr, RT_EVENT_DEFAULT, nullptr);

    TaskInfo externalRecordTask = {};
    externalRecordTask.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    externalRecordTask.u.memWriteValueTask.event = &event;
    MsprofRuntimeTrack externalRecordTrack = {};
    externalRecordTrack.taskType = externalRecordTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(externalRecordTask, externalRecordTrack));
    EXPECT_EQ(externalRecordTrack.extInfo.eventInfo.key, RtPtrToValue(&event));

    TaskInfo externalWaitTask = {};
    externalWaitTask.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    externalWaitTask.u.memWaitValueTask.event = &event;
    MsprofRuntimeTrack externalWaitTrack = {};
    externalWaitTrack.taskType = externalWaitTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(externalWaitTask, externalWaitTrack));
    EXPECT_EQ(externalWaitTrack.extInfo.eventInfo.key, RtPtrToValue(&event));

    TaskInfo captureRecordTask = {};
    captureRecordTask.type = TS_TASK_TYPE_CAPTURE_RECORD;
    captureRecordTask.u.memWriteValueTask.event = &event;
    captureRecordTask.u.memWriteValueTask.devAddr = captureAddr;
    MsprofRuntimeTrack captureRecordTrack = {};
    captureRecordTrack.taskType = captureRecordTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(captureRecordTask, captureRecordTrack));
    EXPECT_EQ(captureRecordTrack.extInfo.eventInfo.key, captureAddr);

    TaskInfo captureWaitTask = {};
    captureWaitTask.type = TS_TASK_TYPE_CAPTURE_WAIT;
    captureWaitTask.u.memWaitValueTask.event = &event;
    captureWaitTask.u.memWaitValueTask.devAddr = captureAddr;
    MsprofRuntimeTrack captureWaitTrack = {};
    captureWaitTrack.taskType = captureWaitTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(captureWaitTask, captureWaitTrack));
    EXPECT_EQ(captureWaitTrack.extInfo.eventInfo.key, captureAddr);

    TaskInfo ipcRecordTask = {};
    ipcRecordTask.type = TS_TASK_TYPE_IPC_RECORD;
    ipcRecordTask.u.memWriteValueTask.event = &event;
    ipcRecordTask.u.memWriteValueTask.devAddr = ipcRecordAddr;
    MsprofRuntimeTrack ipcRecordTrack = {};
    ipcRecordTrack.taskType = ipcRecordTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(ipcRecordTask, ipcRecordTrack));
    EXPECT_EQ(ipcRecordTrack.extInfo.eventInfo.key, ipcRecordAddr);

    TaskInfo ipcWaitTask = {};
    ipcWaitTask.type = TS_TASK_TYPE_IPC_WAIT;
    ipcWaitTask.u.memWaitValueTask.event = &event;
    ipcWaitTask.u.memWaitValueTask.devAddr = ipcWaitAddr;
    MsprofRuntimeTrack ipcWaitTrack = {};
    ipcWaitTrack.taskType = ipcWaitTask.type;
    EXPECT_TRUE(FillRecordWaitTrackInfo(ipcWaitTask, ipcWaitTrack));
    EXPECT_EQ(ipcWaitTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_IPC_WAIT));
    EXPECT_EQ(ipcWaitTrack.extInfo.eventInfo.key, ipcWaitAddr);
}

TEST_F(ProfilerTest, FillRecordWaitTrackInfo_UnhandledTypes)
{
    TaskInfo remoteTask = {};
    remoteTask.type = TS_TASK_TYPE_REMOTE_EVENT_WAIT;
    MsprofRuntimeTrack remoteTrack = {};
    remoteTrack.taskType = remoteTask.type;
    EXPECT_FALSE(FillRecordWaitTrackInfo(remoteTask, remoteTrack));
    EXPECT_EQ(remoteTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_REMOTE_EVENT_WAIT));

    TaskInfo serialTask = {};
    serialTask.type = TS_TASK_TYPE_MODEL_SERIAL_SCHED_NOTIFY_WAIT;
    MsprofRuntimeTrack serialTrack = {};
    serialTrack.taskType = serialTask.type;
    EXPECT_FALSE(FillRecordWaitTrackInfo(serialTask, serialTrack));
    EXPECT_EQ(serialTrack.taskType, static_cast<uint64_t>(TS_TASK_TYPE_MODEL_SERIAL_SCHED_NOTIFY_WAIT));
}

namespace {
int32_t CheckDestroyFlipTaskWithoutStream(uint32_t agingFlag, const VOID_PTR data, uint32_t length)
{
    EXPECT_EQ(length, sizeof(MsprofCompactInfo));
    const auto* const info = static_cast<const MsprofCompactInfo*>(data);
    if (info->type == RT_PROFILE_TYPE_TASK_TRACK) {
        EXPECT_EQ(static_cast<uint32_t>(info->data.runtimeTrack.tsId), 0U);
        EXPECT_EQ(info->data.runtimeTrack.streamId, RT_MAX_STREAM_ID);
        EXPECT_EQ(info->data.runtimeTrack.taskId, 0xFFFFFFFFU);
    } else {
        EXPECT_EQ(info->type, RT_PROFILE_TYPE_TASK_TRACK_V2);
        EXPECT_EQ(info->data.runtimeTrackV2.taskId, 0xFFFFFFFFU);
    }
    return MSPROF_ERROR_NONE;
}
} // namespace

TEST_F(ProfilerTest, ReportDestroyFlipTask_NullStreamUsesTsZero)
{
    MOCKER(MsprofReportCompactInfo).expects(exactly(2)).will(invoke(CheckDestroyFlipTaskWithoutStream));
    Profiler profiler(nullptr);
    profiler.ReportDestroyFlipTask(nullptr, 0U);
}

TEST_F(ProfilerTest, ModifyTrackData_UsesStreamTsId)
{
    RawDevice device(0U);
    // Stream destruction queries the device engine, which is created by Init().
    ASSERT_EQ(device.Init(), RT_ERROR_NONE);
    const uint32_t originalTsId = device.DevGetTsId();
    EXPECT_EQ(device.DevSetTsId(1U), RT_ERROR_NONE);
    Stream stream(&device, 0U);
    TaskInfo task = {};
    task.stream = &stream;
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    RuntimeProfTrackData trackData = {};
    Profiler profiler(nullptr);
    profiler.ModifyTrackData(&task, 0U, &trackData);
    EXPECT_EQ(static_cast<uint32_t>(trackData.compactInfo.data.runtimeTrack.tsId), 1U);
    EXPECT_EQ(static_cast<uint32_t>(trackData.compactInfo.data.runtimeTrack.deviceId), 0U);
    // Release the resources using the TS ID under which Init() allocated them.
    EXPECT_EQ(device.DevSetTsId(originalTsId), RT_ERROR_NONE);
}

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

#if RUNTIME_ENABLE_ENUM_LOG_NAMES
TEST(EnumLogNamesTest, ProfApiTypeUsesRegisteredNames)
{
    EXPECT_STREQ(RtProfApiTypeToString(RT_PROF_API_GET_HOST_ATOMIC_CAPABILITIES), "GetHostAtomicCapabilities");
    EXPECT_STREQ(RtProfApiTypeToString(RT_PROF_API_BUTT), "UNKNOWN");
    EXPECT_STREQ(RtProfApiTypeToString(UINT32_MAX), "UNKNOWN");
}
#endif

TEST_F(ProfilerTest, RecordTypeLog_PreservesUnknownTypeAndFollowingFields)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    const Profiler* const profiler = Runtime::Instance()->Profiler_();
    ASSERT_NE(profiler, nullptr);
    ProfileLogRecord record(17U, profiler);
    rtProfileRecordSyncRt_t info = {};
    info.type = UINT16_MAX;
    info.rtOpType = 17U;
    info.pid = 23U;
    info.startStamp = 4294967301ULL;
    ClearLastDlogRecordLine();
    record.PrintRecord(info);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("RecordType=UNKNOWN(65535) OperationType=HostFree(17) pid=23"));
#else
    EXPECT_TRUE(DlogRecordContains("RecordType=65535 OperationType=17 pid=23"));
#endif
    EXPECT_TRUE(DlogRecordContains("start=4294967301"));
    EXPECT_EQ(info.type, UINT16_MAX);
    info.type = PROFILE_RECORD_TYPE_RT_ASYNC_INFO;
    ClearLastDlogRecordLine();
    record.PrintRecord(info);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("RecordType=PROFILE_RECORD_TYPE_RT_ASYNC_INFO(3)"));
#else
    EXPECT_TRUE(DlogRecordContains("RecordType=3 OperationType=17"));
#endif
}

TEST_F(ProfilerTest, DriverRecordTypeLog_PreservesOriginalRecordDomain)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    NpuDriverRecord record(19U);
    rtProfileRecordSyncDrv_t info = {};
    info.type = PROFILE_RECORD_TYPE_RT_CALL_DRV;
    info.drvOpType = 19U;
    info.seqId = 29U;
    info.endStamp = 4294967307ULL;
    ClearLastDlogRecordLine();
    record.PrintRecord(info);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("RecordType=PROFILE_RECORD_TYPE_RT_CALL_DRV(2) OperationType=UNKNOWN(19)"));
#else
    EXPECT_TRUE(DlogRecordContains("RecordType=2 OperationType=19"));
#endif
    EXPECT_TRUE(DlogRecordContains("seq=29 start=0 end=4294967307"));
}

TEST_F(ProfilerTest, TaskTrackLog_Preserves64BitUnknownAndSimtDomain)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    TaskInfo task = {};
    MsprofRuntimeTrack track = {};
    track.taskType = TS_TASK_TYPE_KERNEL_AICORE;
    ClearLastDlogRecordLine();
    ChangeTrackDataTaskType(track, &task);
    EXPECT_EQ(track.taskType, static_cast<uint64_t>(TS_TASK_TYPE_KERNEL_AICORE));
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=KERNEL_AICORE(0)"));
#else
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=0, mixType=0"));
#endif
    track.taskType = 4294967297ULL;
    ClearLastDlogRecordLine();
    ChangeTrackDataTaskType(track, &task);
    EXPECT_EQ(track.taskType, 4294967297ULL);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=UNKNOWN(4294967297)"));
#else
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=4294967297, mixType=0"));
#endif
    // Narrowing this value to uint16_t would produce the known SIMT task ID (600).
    track.taskType = 66136ULL;
    ClearLastDlogRecordLine();
    ChangeTrackDataTaskType(track, &task);
    EXPECT_EQ(track.taskType, 66136ULL);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=UNKNOWN(66136)"));
#else
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=66136, mixType=0"));
#endif
    task.u.aicTaskInfo.simtParamOffset = 100U;
    ClearLastDlogRecordLine();
    ChangeTrackDataTaskType(track, &task);
    EXPECT_EQ(track.taskType, static_cast<uint64_t>(ProfTaskType::PROF_TASK_TYPE_KERNEL_SIMT));
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=PROF_TASK_TYPE_KERNEL_SIMT(600)"));
#else
    EXPECT_TRUE(DlogRecordContains("runtimeTrack.taskType=600, mixType=0"));
#endif
    EXPECT_TRUE(DlogRecordContains("isPureSimtTask=1"));
}
