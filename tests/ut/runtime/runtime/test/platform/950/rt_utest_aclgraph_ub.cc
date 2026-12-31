/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the " License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "common/enum_log.hpp"
#include "common/errcode_manage.hpp"
#include "runtime/base.h"
#include <cstdio>
#include <cstring>
#include <new>
#include <stdlib.h>
#include <iostream>
#include <unistd.h>

#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "runtime.hpp"
#include "raw_device.hpp"
#include "aicpu_timeout_control.h"
#include "npu_driver.hpp"
#include "jetty_pool.h"
#include "jetty_manager.h"
#include "stream_jetty_context.h"
#include "stream_jetty_handler.h"
#include "task_info.hpp"
#include "task_base.hpp"
#include "task.hpp"
#include "task_david.hpp"
#include "stream_task.h"
#include "stream_task_c.hpp"
#include "task_recycle.hpp"
#include "drv/driver_types.hpp"
#include "thread_local_container.hpp"
#include "memory_task.h"
#include "stars_cond_isa_helper.hpp"
#include "stars_david.hpp"
#include "stream_c.hpp"
#include "osal.hpp"
#include "../../common/scoped_log_level.hpp"
#include "../../rt_utest_config_define.hpp"

#define private public
#define protected public
#include "capture_model.hpp"
#include "runtime/feature/aclgraph/capture_session.hpp"
#include "capture_model_utils.hpp"
#include "capture_adapt.hpp"
#include "cond_handle.hpp"
#include "memcpy_c.hpp"
#include "stream.hpp"
#include "context.hpp"
#include "notify.hpp"
#include "model_c.hpp"
#include "event_c.hpp"
#include "event_david.hpp"
#include "notify_task.h"
#undef private
#undef protected
#include "rt_unwrap.h"

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

using namespace testing;
using namespace cce::runtime;

// The HAL dependency must return a distinct handle for each real pool entry.
static std::vector<std::unique_ptr<halAsyncJettyHandle>> allocatedJettyHandles;
static std::vector<AsyncWqeFillInfo> recordedWqeFills;

static drvError_t StubHalAsyncDmaJettyCreateUnique(
    uint32_t, halAsyncDmaJettyCreateIn*, halAsyncDmaJettyCreateOut* output)
{
    auto handle = std::make_unique<halAsyncJettyHandle>();
    output->jettyHandle = handle.get();
    allocatedJettyHandles.push_back(std::move(handle));
    return DRV_ERROR_NONE;
}

static uint32_t reservedJettyCreateCallCountForTest = 0U;

static drvError_t StubHalAsyncDmaJettyCreateFailSecond(
    uint32_t deviceId, halAsyncDmaJettyCreateIn* input, halAsyncDmaJettyCreateOut* output)
{
    ++reservedJettyCreateCallCountForTest;
    if (reservedJettyCreateCallCountForTest == 2U) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return StubHalAsyncDmaJettyCreateUnique(deviceId, input, output);
}

static rtError_t RecordWqeFillForTest(Driver*, uint32_t, AsyncWqeFillInfo* info)
{
    recordedWqeFills.push_back(*info);
    return RT_ERROR_NONE;
}

static bool CheckTailNopWqeInput(AsyncWqeInputPara* input)
{
    return input->wqeType == DRV_ASYNC_DMA_TYPE_NOP && input->nop.nopCnt == 63U && input->size == 63U * 64U;
}

static TaskWqeRecord MakeTaskWqeRecordForTest(uint32_t count, uint64_t handle = 1ULL)
{
    TaskWqeRecord record;
    record.wqeCount = count;
    TaskJettySlice slice;
    slice.jettyHandle = handle;
    slice.wqeCount = count;
    record.jettySlices.push_back(slice);
    return record;
}

static uint64_t GetBoundJettyHandleForTest(JettyManager* manager, int32_t streamId, JettyType type)
{
    StreamJettyContext* context = manager->GetStreamJettyContext(streamId, type);
    return context == nullptr || context->jettyHandleList.empty() ? 0ULL : context->jettyHandleList.front().second;
}

// Binding-only UTs supply Capture End's output; the orchestration algorithm is not under test here.
static rtError_t PrepareJettyPlanForTest(
    JettyManager* manager, StreamJettyContext* context, const std::vector<uint32_t>& depths)
{
    context->jettyHandleList.clear();
    for (uint32_t depth : depths) {
        context->jettyHandleList.emplace_back(depth, 0ULL);
    }
    return manager->PreAllocJetty(context->jettyType, depths);
}

static rtError_t EnsureJettyPlanForBindingTest(JettyManager* manager, int32_t streamId, JettyType type)
{
    StreamJettyContext* context = manager->GetStreamJettyContext(streamId, type);
    if (context == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    if (!context->jettyHandleList.empty()) {
        return RT_ERROR_NONE;
    }
    const uint32_t depth = context->capacity == 0U ? JETTY_DEPTH_STANDARD : context->capacity;
    return PrepareJettyPlanForTest(manager, context, {depth});
}

static std::vector<void*> allocatedHostMemories;
static drvError_t StubHalMemAlloc(void** dptr, uint64_t size, uint64_t flag)
{
    if (dptr != nullptr) {
        void* mem = malloc(size);
        if (mem != nullptr) {
            allocatedHostMemories.push_back(mem);
            *dptr = mem;
            return DRV_ERROR_NONE;
        }
        return DRV_ERROR_OUT_OF_MEMORY;
    }
    return DRV_ERROR_INVALID_VALUE;
}

static drvError_t StubHalMemFree(void* dptr)
{
    for (auto it = allocatedHostMemories.begin(); it != allocatedHostMemories.end(); ++it) {
        if (*it == dptr) {
            free(dptr);
            allocatedHostMemories.erase(it);
            break;
        }
    }
    return DRV_ERROR_NONE;
}

static rtError_t StubHostMemAlloc_Success(
    Driver*, void** dptr, const uint64_t size, const uint32_t, const uint16_t, const uint32_t, const uint32_t)
{
    if (dptr != nullptr) {
        *dptr = new (std::nothrow) uint8_t[size];
        if (*dptr != nullptr) {
            return RT_ERROR_NONE;
        }
    }
    return RT_ERROR_MEMORY_ALLOCATION;
}

static rtError_t StubHostMemFree_Success(Driver*, void* ptr)
{
    delete[] static_cast<uint8_t*>(ptr);
    return RT_ERROR_NONE;
}

static void ClearAllocatedHostMemories()
{
    for (void* mem : allocatedHostMemories) {
        free(mem);
    }
    allocatedHostMemories.clear();
    allocatedJettyHandles.clear();
    recordedWqeFills.clear();
}

static drvError_t StubDavidGetDeviceInfo(uint32_t devId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    if (value) {
        if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_VERSION) {
            *value = PLATFORMCONFIG_DAVID_950PR_9599;
        } else {
            *value = 0;
        }
    }
    return DRV_ERROR_NONE;
}

static void SetupJettyDriverMocks(Driver* driver)
{
    MOCKER(halAsyncDmaJettyCreate).defaults().will(invoke(StubHalAsyncDmaJettyCreateUnique));
    MOCKER(AicpuTimeoutControl::CheckKernelSupported).stubs().will(returnValue(RT_ERROR_NONE));
    int64_t hardwareVersion = ((ARCH_V100 << 16) | (CHIP_DAVID << 8) | (VER_NA));
    char* socVer = "Ascend950PR_9599";

    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hardwareVersion, sizeof(hardwareVersion)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(halGetSocVersion)
        .stubs()
        .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::StreamUnBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetSqEnable)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::EnableSq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).defaults().will(invoke(StubHostMemAlloc_Success));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).defaults().will(invoke(StubHostMemFree_Success));
}

class JettyPoolTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        GlobalMockObject::reset();
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        originDisableThread_ = rtInstance->GetDisableThread();
        originConnectUb_ = rtInstance->GetConnectUbFlag();
        originGlobalType_ = GlobalContainer::GetRtChipType();
        rtInstance->SetDisableThread(true);
        originType_ = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtInstance->SetConnectUbFlag(true);
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(originType_);
        GlobalContainer::SetRtChipType(originGlobalType_);
        rtInstance->SetDisableThread(originDisableThread_);
        rtInstance->SetConnectUbFlag(originConnectUb_);
    }

    virtual void SetUp()
    {
        GlobalMockObject::reset();
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        SetupJettyDriverMocks(driver);

        rtSetDevice(0);

        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);

        device_->SetChipType(CHIP_DAVID);
        engine_ = ((RawDevice*)device_)->engine_;
        jettyPool_ = new JettyPool(0);
        EXPECT_TRUE(jettyPool_->h2dJettyPool_.empty());
        EXPECT_TRUE(jettyPool_->d2dInBoardJettyPool_.empty());
        EXPECT_TRUE(jettyPool_->d2dCrossBoardJettyPool_.empty());
    }

    virtual void TearDown()
    {
        engine_ = nullptr;
        delete jettyPool_;
        jettyPool_ = nullptr;
        ((Runtime*)Runtime::Instance())->DeviceRelease(device_);

        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);

        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode).stubs().will(returnValue((uint32_t)RT_RUN_MODE_OFFLINE));
        rtDeviceReset(0);
        GlobalMockObject::verify();
        ClearAllocatedHostMemories();
    }

public:
    static rtChipType_t originType_;
    static rtChipType_t originGlobalType_;
    static bool originDisableThread_;
    static bool originConnectUb_;
    Device* device_ = nullptr;
    Engine* engine_ = nullptr;
    JettyPool* jettyPool_ = nullptr;
};
rtChipType_t JettyPoolTest::originType_ = CHIP_DAVID;
rtChipType_t JettyPoolTest::originGlobalType_ = CHIP_DAVID;
bool JettyPoolTest::originDisableThread_ = false;
bool JettyPoolTest::originConnectUb_ = false;

TEST_F(JettyPoolTest, FreeJetty_InvalidHandle)
{
    uint64_t handle = 99999ULL;
    rtError_t error = jettyPool_->FreeJetty(handle, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(handle, 99999ULL);
}

TEST_F(JettyPoolTest, FreeJetty_ReservedQuotaIsReleasedWithoutImmediateRecreation)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    ASSERT_EQ(
        jettyPool_->PreAllocJetty(
            type, std::vector<uint32_t>(JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE, JETTY_DEPTH_STANDARD)),
        RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    JettyInfo info = {};
    ASSERT_EQ(jettyPool_->AllocJetty(type, 64U, info), RT_ERROR_NONE);
    const uint64_t oldHandle = info.handle;
    ASSERT_EQ(jettyPool_->FreeJetty(info.handle, type), RT_ERROR_NONE);
    EXPECT_EQ(info.handle, oldHandle);
    EXPECT_FALSE(jettyPool_->GetReservedJettyStatus(type, 64U)->created);
    EXPECT_EQ(jettyPool_->GetJettyCount(type, 64U), 0U);
    EXPECT_EQ(jettyPool_->GetNormalNonReservedJettyCount(), JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->AllocJetty(type, 64U, info), RT_ERROR_NONE);
    EXPECT_NE(info.handle, oldHandle);
    EXPECT_TRUE(jettyPool_->GetReservedJettyStatus(type, 64U)->created);
}

TEST_F(JettyPoolTest, FreeJetty_ReservedDestroyFailureRetainsHandle)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    ASSERT_EQ(
        jettyPool_->PreAllocJetty(
            type, std::vector<uint32_t>(JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE, JETTY_DEPTH_STANDARD)),
        RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    JettyInfo info = {};
    ASSERT_EQ(jettyPool_->AllocJetty(type, 64U, info), RT_ERROR_NONE);
    const uint64_t oldHandle = info.handle;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaJettyCreate).expects(never());
    EXPECT_EQ(jettyPool_->FreeJetty(info.handle, type), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(info.handle, oldHandle);
    EXPECT_EQ(jettyPool_->GetJettyInfoByHandle(oldHandle, info), RT_ERROR_NONE);
    EXPECT_EQ(info.state, JettyState::BOUND);
    EXPECT_TRUE(jettyPool_->GetReservedJettyStatus(type, 64U)->created);
    EXPECT_EQ(jettyPool_->GetReservedJettyStatus(type, 64U)->state, JettyState::BOUND);
}

TEST_F(JettyPoolTest, PreAllocJetty_ReservedCreateFailureDoesNotConsumeQuota)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    ASSERT_EQ(
        jettyPool_->PreAllocJetty(
            type, std::vector<uint32_t>(JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE, JETTY_DEPTH_STANDARD)),
        RT_ERROR_NONE);
    MOCKER(halAsyncDmaJettyCreate)
        .expects(exactly(2))
        .will(returnValue(DRV_ERROR_NO_RESOURCES))
        .then(invoke(StubHalAsyncDmaJettyCreateUnique));
    EXPECT_EQ(jettyPool_->PreAllocJetty(type, {64U}), RT_GET_DRV_ERRCODE(DRV_ERROR_NO_RESOURCES));
    EXPECT_FALSE(jettyPool_->GetReservedJettyStatus(type, 64U)->created);
    EXPECT_EQ(jettyPool_->GetJettyCount(type, 64U), 0U);
    JettyInfo info = {};
    EXPECT_EQ(jettyPool_->AllocJetty(type, 64U, info), RT_ERROR_JETTY_POOL_NO_RESOURCES);
    EXPECT_EQ(info.handle, 0ULL);
    ASSERT_EQ(jettyPool_->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->AllocJetty(type, 64U, info), RT_ERROR_NONE);
    EXPECT_NE(info.handle, 0ULL);
    EXPECT_EQ(info.state, JettyState::BOUND);
    EXPECT_TRUE(jettyPool_->GetReservedJettyStatus(type, 64U)->created);
}

TEST_F(JettyPoolTest, AllocJetty_Success)
{
    rtError_t preAllocError = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(preAllocError, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(
        jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);
    uint64_t expectedHandle = freeInfo->handle;

    JettyInfo acquireInfo;
    rtError_t allocError = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, acquireInfo);
    EXPECT_EQ(allocError, RT_ERROR_NONE);
    EXPECT_EQ(acquireInfo.handle, expectedHandle);
    EXPECT_EQ(acquireInfo.state, JettyState::BOUND);
}

TEST_F(JettyPoolTest, AllocJetty_NoAvailable)
{
    jettyPool_->Clear();

    JettyInfo acquireInfo;
    rtError_t error = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, acquireInfo);
    EXPECT_EQ(error, RT_ERROR_JETTY_POOL_NO_RESOURCES);
}

TEST_F(JettyPoolTest, DwqeJettyReusesPiStorageAcrossBindings)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    JettyInfo jetty = {};
    ASSERT_EQ(jettyPool_->PreAllocJetty(type, {JETTY_DEPTH_DWQE}), RT_ERROR_NONE);
    EXPECT_EQ(
        jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, jetty),
        RT_ERROR_JETTY_POOL_NO_RESOURCES);
    ASSERT_EQ(jettyPool_->AllocJetty(type, JETTY_DEPTH_DWQE, jetty), RT_ERROR_NONE);
    EXPECT_EQ(jetty.depth, JETTY_DEPTH_DWQE);
    EXPECT_EQ(jetty.state, JettyState::BOUND);

    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync)
        .expects(once())
        .with(mockcpp::any(), eq(sizeof(uint64_t)), eq(0U), eq(sizeof(uint64_t)))
        .will(returnValue(RT_ERROR_NONE));
    void* piAddr = nullptr;
    ASSERT_EQ(jettyPool_->PrepareDwqePiAddr(jetty.handle, piAddr), RT_ERROR_NONE);
    ASSERT_NE(piAddr, nullptr);
    ASSERT_EQ(jettyPool_->FreeJettyLazy(jetty.handle), RT_ERROR_NONE);

    JettyInfo reused = {};
    ASSERT_EQ(jettyPool_->AllocJetty(type, JETTY_DEPTH_DWQE, reused), RT_ERROR_NONE);
    EXPECT_EQ(reused.handle, jetty.handle);
    void* reusedPiAddr = nullptr;
    ASSERT_EQ(jettyPool_->PrepareDwqePiAddr(reused.handle, reusedPiAddr), RT_ERROR_NONE);
    EXPECT_EQ(reusedPiAddr, piAddr);
    EXPECT_EQ(jettyPool_->FreeJetty(reused.handle, type), RT_ERROR_NONE);
    EXPECT_EQ(jettyPool_->AllocJetty(type, JETTY_DEPTH_DWQE, reused), RT_ERROR_JETTY_POOL_NO_RESOURCES);
    GlobalMockObject::verify();
}

TEST_F(JettyPoolTest, PreAllocJetty_CreatesAllRequestedDepths)
{
    jettyPool_->Clear();

    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {64U, 128U, 256U}), RT_ERROR_NONE);
    EXPECT_EQ(jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_H2D, 64U), 1U);
    EXPECT_EQ(jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_H2D, 128U), 1U);
    EXPECT_EQ(jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_H2D, 256U), 1U);
}

TEST_F(JettyPoolTest, PreAllocJetty_DwqePoolExhausted)
{
    jettyPool_->dwqeJettyPool_.resize(JETTY_POOL_DWQE_MAX_SIZE);
    const size_t poolSize = jettyPool_->dwqeJettyPool_.size();
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaJettyCreate).expects(never());

    EXPECT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D_DWQE, {JETTY_DEPTH_DWQE}), RT_ERROR_NONE);
    EXPECT_EQ(jettyPool_->dwqeJettyPool_.size(), poolSize);
}

TEST_F(JettyPoolTest, PreAllocJetty_DwqeCreateFailure)
{
    MOCKER(halAsyncDmaJettyCreate).expects(once()).will(returnValue(DRV_ERROR_NO_RESOURCES));

    EXPECT_EQ(
        jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D_DWQE, {JETTY_DEPTH_DWQE}),
        RT_GET_DRV_ERRCODE(DRV_ERROR_NO_RESOURCES));
    EXPECT_TRUE(jettyPool_->dwqeJettyPool_.empty());
}

TEST_F(JettyPoolTest, FreeJettyLazy_Success)
{
    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(
        jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);
    uint64_t handle = freeInfo->handle;

    JettyInfo boundInfo;
    ASSERT_EQ(jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, boundInfo), RT_ERROR_NONE);
    ASSERT_EQ(boundInfo.state, JettyState::BOUND);
    rtError_t freeLazyError = jettyPool_->FreeJettyLazy(handle);
    EXPECT_EQ(freeLazyError, RT_ERROR_NONE);

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(handle, foundInfo);
    ASSERT_TRUE(found);
    ASSERT_NE(foundInfo, nullptr);
    EXPECT_EQ(foundInfo->state, JettyState::FREE);
}

TEST_F(JettyPoolTest, FreeJettyLazy_InvalidHandle)
{
    rtError_t error = jettyPool_->FreeJettyLazy(99999);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(JettyPoolTest, GetJettyInfo_Success)
{
    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(
        jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);

    uint32_t dieId = 0;
    uint32_t functionId = 0;
    uint32_t jettyId = 0;
    rtError_t getInfoError = jettyPool_->GetJettyInfo(freeInfo->handle, dieId, functionId, jettyId);
    EXPECT_EQ(getInfoError, RT_ERROR_NONE);
}

TEST_F(JettyPoolTest, FindJettyByHandle_Found)
{
    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(
        jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);
    uint64_t handle = freeInfo->handle;

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(handle, foundInfo);
    EXPECT_EQ(found, true);
    EXPECT_NE(foundInfo, nullptr);
    EXPECT_EQ(foundInfo->handle, handle);
}

TEST_F(JettyPoolTest, Clear)
{
    JettyInfo info;
    rtError_t error1 = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error1, RT_ERROR_NONE);
    rtError_t error2 = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error2, RT_ERROR_NONE);
    rtError_t error3 = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error3, RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {4096U}), RT_ERROR_NONE);
    rtError_t error4 = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, 4096U, info);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    jettyPool_->Clear();

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(0, foundInfo);
    EXPECT_EQ(found, false);
}

TEST_F(JettyPoolTest, CrossBoardCreationCanRetryAfterFailureAndClear)
{
    jettyPool_->Clear();
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaJettyCreate)
        .expects(exactly(3))
        .will(returnValue(RT_ERROR_INVALID_VALUE))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaJettyQuery).stubs().will(returnValue(RT_ERROR_NONE));
    jettyPool_->CreateCrossBoardJetty();
    EXPECT_FALSE(jettyPool_->ifHasCrossBoardJetty_);
    jettyPool_->CreateCrossBoardJetty();
    ASSERT_TRUE(jettyPool_->ifHasCrossBoardJetty_);
    jettyPool_->CreateCrossBoardJetty();
    jettyPool_->Clear();
    EXPECT_FALSE(jettyPool_->ifHasCrossBoardJetty_);
    jettyPool_->CreateCrossBoardJetty();
    EXPECT_TRUE(jettyPool_->ifHasCrossBoardJetty_);
    GlobalMockObject::verify();
}

class StreamJettyContextTest : public testing::Test {
protected:
    void SetUp() override { context_ = new StreamJettyContext(); }
    void TearDown() override { delete context_; }
    StreamJettyContext* context_ = nullptr;
};

TEST_F(StreamJettyContextTest, HasBoundJettyChecksForAnyNonzeroHandle)
{
    EXPECT_FALSE(context_->HasBoundJetty());
    context_->jettyHandleList = {{128U, 0ULL}, {64U, 0ULL}};
    EXPECT_FALSE(context_->HasBoundJetty());
    context_->jettyHandleList.back().second = 1ULL;
    EXPECT_TRUE(context_->HasBoundJetty());
    context_->jettyHandleList.front().second = 2ULL;
    EXPECT_TRUE(context_->HasBoundJetty());
}

struct JettyDepthPlanCase {
    uint32_t wqeCount;
    std::vector<uint32_t> depths;
};

class JettyDepthPlanTest : public StreamJettyContextTest, public testing::WithParamInterface<JettyDepthPlanCase> {};

TEST_P(JettyDepthPlanTest, CoversValidWqesWithOnlyTailPadding)
{
    const JettyDepthPlanCase& params = GetParam();
    context_->filledWqeCount = params.wqeCount;
    std::vector<uint32_t> depths;
    ASSERT_EQ(context_->OrchestrateJetty(depths), RT_ERROR_NONE);
    EXPECT_EQ(depths, params.depths);
    EXPECT_EQ(context_->filledWqeCount, params.wqeCount);
    uint32_t totalDepth = 0U;
    for (const uint32_t depth : depths) {
        totalDepth += depth;
    }
    EXPECT_GE(totalDepth, params.wqeCount);
    EXPECT_LE(totalDepth - params.wqeCount, JETTY_QUEUE_NOP_MAX_NUM);
}

INSTANTIATE_TEST_SUITE_P(
    JettyDepthBoundaries, JettyDepthPlanTest,
    testing::Values(
        JettyDepthPlanCase{1U, {64U}}, JettyDepthPlanCase{64U, {64U}}, JettyDepthPlanCase{129U, {128U, 64U}},
        JettyDepthPlanCase{157U, {256U}}, JettyDepthPlanCase{669U, {512U, 256U}}, JettyDepthPlanCase{1984U, {2048U}},
        JettyDepthPlanCase{2945U, {2048U, 512U, 256U, 128U, 64U}}, JettyDepthPlanCase{32768U, {32768U}}));

TEST_F(StreamJettyContextTest, OrchestrateJetty_LogsDepthsInOrder)
{
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    std::vector<uint32_t> depths;
    EXPECT_EQ(StreamJettyContext::OrchestrateJetty(2945U, depths), RT_ERROR_NONE);
    EXPECT_TRUE(
        DlogRecordContains("Finish jetty orchestration, wqe_count=2945, jetty_count=5, depths=[2048,512,256,128,64]."));
    ClearLastDlogRecordLine();
}

TEST_F(StreamJettyContextTest, OrchestrateJetty_RejectsOverflowAndClearsOldPlan)
{
    context_->filledWqeCount = StreamJettyContext::JETTY_DEPTH_MAX + 1U;
    std::vector<uint32_t> depths{64U};
    EXPECT_EQ(context_->OrchestrateJetty(depths), RT_ERROR_JETTY_LIMIT);
    EXPECT_TRUE(depths.empty());
}

TEST_F(StreamJettyContextTest, GetNextWqeBuffer_Success)
{
    context_->capacity = 10;
    context_->filledWqeCount = 0;
    auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[10 * 64]);
    buffer[0] = 0xAB;
    context_->wqeBuffers.push_back(std::move(buffer));

    uint8_t* ptr = context_->GetNextWqeBuffer();
    EXPECT_NE(ptr, nullptr);
    EXPECT_EQ(ptr[0], 0xAB);
}

TEST_F(StreamJettyContextTest, GetNextWqeBuffer_IndexExceed)
{
    context_->capacity = 10;
    context_->filledWqeCount = 15;
    context_->wqeBuffers.push_back(std::unique_ptr<uint8_t[]>(new uint8_t[10 * 64]));

    uint8_t* ptr = context_->GetNextWqeBuffer();
    EXPECT_EQ(ptr, nullptr);
}

TEST_F(StreamJettyContextTest, GetNextWqeBuffer_EmptyBuffer)
{
    context_->filledWqeCount = 0;
    uint8_t* ptr = context_->GetNextWqeBuffer();
    EXPECT_EQ(ptr, nullptr);
}

class StreamJettyHandlerTest : public testing::Test {
protected:
    void TearDown() override { Runtime::Instance()->SetConnectUbFlag(false); }
};

TEST_F(StreamJettyHandlerTest, IsUbDmaCopyType_H2D_WithUbFlag)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    EXPECT_TRUE(StreamJettyHandler::IsUbDmaCopyType(RT_MEMCPY_DIR_H2D));
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(StreamJettyHandlerTest, IsUbDmaCopyType_WithoutUbFlag)
{
    Runtime::Instance()->SetConnectUbFlag(false);
    EXPECT_FALSE(StreamJettyHandler::IsUbDmaCopyType(RT_MEMCPY_DIR_H2D));
    EXPECT_FALSE(StreamJettyHandler::IsUbDmaCopyType(RT_MEMCPY_DIR_D2H));
    EXPECT_FALSE(StreamJettyHandler::IsUbDmaCopyType(RT_MEMCPY_DIR_D2D_UB));
}

TEST_F(StreamJettyHandlerTest, IsUbDmaTaskType_WithUbFlag)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    EXPECT_TRUE(StreamJettyHandler::IsUbDmaTaskType(TS_TASK_TYPE_MEMCPY));
    EXPECT_FALSE(StreamJettyHandler::IsUbDmaTaskType(TS_TASK_TYPE_KERNEL_AICORE));
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(StreamJettyHandlerTest, IsUbDmaTaskType_WithoutUbFlag)
{
    Runtime::Instance()->SetConnectUbFlag(false);
    EXPECT_FALSE(StreamJettyHandler::IsUbDmaTaskType(TS_TASK_TYPE_MEMCPY));
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(StreamJettyHandlerTest, ConvertCopyTypeToJettyType_H2DAndD2H)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    EXPECT_EQ(StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_H2D, false), JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_D2H, false), JettyType::JETTY_TYPE_H2D);
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(StreamJettyHandlerTest, ConvertCopyTypeToJettyType_D2D)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    EXPECT_EQ(
        StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_D2D_UB, false),
        JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(
        StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_D2D_UB, true),
        JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(StreamJettyHandlerTest, GetJettyTypeFromTask_NullTask)
{
    JettyType result = StreamJettyHandler::GetJettyTypeFromTask(nullptr);
    EXPECT_EQ(result, JettyType::JETTY_TYPE_MAX);
}

TEST_F(StreamJettyHandlerTest, GetJettyTypeFromTask_ValidTask)
{
    TaskInfo taskInfo = {};
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    JettyType result = StreamJettyHandler::GetJettyTypeFromTask(&taskInfo);
    EXPECT_EQ(result, JettyType::JETTY_TYPE_H2D);
}

class JettyDavidTestBase : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        GlobalMockObject::reset();
        Runtime* const runtime = Runtime::Instance();
        originType_ = runtime->GetChipType();
        originGlobalType_ = GlobalContainer::GetRtChipType();
        originDisableThread_ = runtime->GetDisableThread();
        originConnectUb_ = runtime->GetConnectUbFlag();
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(originType_);
        GlobalContainer::SetRtChipType(originGlobalType_);
        rtInstance->SetDisableThread(originDisableThread_);
        rtInstance->SetConnectUbFlag(originConnectUb_);
    }

    void SetUpDavidCommon()
    {
        GlobalMockObject::reset();
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(true);
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtInstance->SetConnectUbFlag(true);
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER(halGetDeviceInfo).stubs().will(invoke(StubDavidGetDeviceInfo));
        SetupJettyDriverMocks(driver);
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaWqeConvert).defaults().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaWqeFill).defaults().will(returnValue(RT_ERROR_NONE));
        rtSetDevice(0);
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        device_->SetChipType(CHIP_DAVID);
    }

    void TearDownDavidCommon()
    {
        if (device_->GetJettyManager() != nullptr) {
            device_->GetJettyManager()->Clear();
        }
        ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        rtDeviceReset(0);
        GlobalMockObject::verify();
        ClearAllocatedHostMemories();
    }

    Device* device_ = nullptr;
    static rtChipType_t originType_;
    static rtChipType_t originGlobalType_;
    static bool originDisableThread_;
    static bool originConnectUb_;
};
rtChipType_t JettyDavidTestBase::originType_ = CHIP_DAVID;
rtChipType_t JettyDavidTestBase::originGlobalType_ = CHIP_DAVID;
bool JettyDavidTestBase::originDisableThread_ = false;
bool JettyDavidTestBase::originConnectUb_ = false;

class StreamJettyHandlerIntegrationTest : public JettyDavidTestBase {
protected:
    virtual void SetUp() override
    {
        SetUpDavidCommon();
        stream_ = new Stream(device_, 0);
    }

    virtual void TearDown() override
    {
        delete stream_;
        stream_ = nullptr;
        TearDownDavidCommon();
    }

    Stream* stream_ = nullptr;
};

TEST_F(StreamJettyHandlerIntegrationTest, PrepareModelMemcpyWqeUsesActiveGeSlaveAndResetsOnSplit)
{
    Stream slave(device_, 0);
    AutoSplitSqContext masterCtx;
    AutoSplitSqContext slaveCtx;
    const int32_t oldId = slave.Id_();
    slave.streamId_ = stream_->Id_() + 1;
    masterCtx.slaveStreams.push_back(&slave);
    stream_->SetBindFlag(true);
    stream_->SetAutoSplitSq(true);
    stream_->SetAutoSplitCtx(&masterCtx);
    slave.SetAutoSplitSq(true);
    slave.SetAutoSplitCtx(&slaveCtx);
    ScopeGuard restore([&]() {
        slave.SetAutoSplitCtx(nullptr);
        slave.SetAutoSplitSq(false);
        slave.streamId_ = oldId;
        stream_->SetAutoSplitCtx(nullptr);
        stream_->SetAutoSplitSq(false);
        stream_->SetBindFlag(false);
    });
    auto* ctx = device_->GetJettyManager()->GetOrCreateStreamJettyContext(&slave, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ctx->filledWqeCount = 127U;
    AsyncWqeOutputPara converted = {};
    converted.wqeCnt = 2U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert)
        .expects(exactly(3))
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&converted, sizeof(converted)))
        .will(returnValue(RT_ERROR_NONE));
    const uint32_t limit =
        HOST_SQ_MAX_COUNT - MODEL_STREAM_RESERVED_SQE_NUM - device_->GetDevProperties().expandStreamRsvTaskNum;
    for (uint32_t remaining : {3U, 2U, 1U}) {
        slaveCtx.curStreamSqeCount = limit - remaining;
        PreparedMemcpyWqe wqe = {};
        wqe.copyType = RT_MEMCPY_DIR_H2D;
        uint32_t sqeNum = 0U;
        ScopeGuard release([&]() { (void)device_->Driver_()->HostMemFree(wqe.input.wqeBuffer); });
        ASSERT_EQ(StreamJettyHandler::PrepareModelMemcpyWqe(stream_, wqe, sqeNum), RT_ERROR_NONE);
        EXPECT_EQ(sqeNum, remaining == 1U ? 1U : 2U);
        EXPECT_EQ(ctx->filledWqeCount, 127U);
    }
}

TEST_F(StreamJettyHandlerIntegrationTest, PrepareModelMemcpyWqe_ConvertFailureDoesNotCommit)
{
    stream_->UpdateCaptureStream(stream_);
    ScopeGuard restoreCapture([&]() { stream_->UpdateCaptureStream(nullptr); });
    MOCKER(NeedCascadeExpandStream).stubs().will(returnValue(false));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert)
        .expects(once())
        .will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    PreparedMemcpyWqe wqe = {};
    wqe.copyType = RT_MEMCPY_DIR_H2D;
    uint32_t sqeNum = 1U;
    ScopeGuard releaseWqe([&]() {
        if (wqe.input.wqeBuffer != nullptr) {
            (void)device_->Driver_()->HostMemFree(wqe.input.wqeBuffer);
        }
    });
    EXPECT_EQ(StreamJettyHandler::PrepareModelMemcpyWqe(stream_, wqe, sqeNum), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(device_->GetJettyManager()->GetStreamJettyContext(stream_->Id_(), JettyType::JETTY_TYPE_H2D), nullptr);
    EXPECT_NE(wqe.input.wqeBuffer, nullptr);
}

TEST_F(StreamJettyHandlerIntegrationTest, PrepareModelMemcpyWqe_SkipsNonUbCopy)
{
    stream_->SetBindFlag(true);
    ScopeGuard restoreBind([&]() { stream_->SetBindFlag(false); });
    PreparedMemcpyWqe wqe = {};
    wqe.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    wqe.jettyType = JettyType::JETTY_TYPE_MAX;
    uint32_t sqeNum = 1U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert).expects(never());

    EXPECT_EQ(StreamJettyHandler::PrepareModelMemcpyWqe(stream_, wqe, sqeNum), RT_ERROR_NONE);
    EXPECT_EQ(wqe.jettyType, JettyType::JETTY_TYPE_MAX);
    EXPECT_EQ(wqe.input.wqeBuffer, nullptr);
    EXPECT_EQ(sqeNum, 1U);
}

TEST_F(StreamJettyHandlerIntegrationTest, PrepareModelMemcpyWqe_UsesCrossBoardJettyPosition)
{
    stream_->SetBindFlag(true);
    ScopeGuard restoreBind([&]() { stream_->SetBindFlag(false); });
    // 新契约下 PrepareModelMemcpyWqe 仅服务采集流或自动切分模型流，本用例走自动切分分支（slave 为空时用 stm）。
    AutoSplitSqContext splitCtx = {};
    stream_->SetAutoSplitCtx(&splitCtx);
    stream_->SetAutoSplitSq(true);
    ScopeGuard restoreSplit([&]() {
        stream_->SetAutoSplitSq(false);
        stream_->SetAutoSplitCtx(nullptr);
    });
    auto* const ctx =
        device_->GetJettyManager()->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_NE(ctx, nullptr);
    ctx->filledWqeCount = 127U;
    AsyncWqeOutputPara converted = {};
    converted.wqeCnt = 2U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&converted, sizeof(converted)))
        .will(returnValue(RT_ERROR_NONE));
    PreparedMemcpyWqe wqe = {};
    wqe.copyType = RT_MEMCPY_DIR_D2D_UB;
    wqe.isD2dCross8P = true;
    ScopeGuard releaseWqe([&]() {
        if (wqe.input.wqeBuffer != nullptr) {
            (void)device_->Driver_()->HostMemFree(wqe.input.wqeBuffer);
        }
    });
    uint32_t sqeNum = 1U;
    ASSERT_EQ(StreamJettyHandler::PrepareModelMemcpyWqe(stream_, wqe, sqeNum), RT_ERROR_NONE);
    EXPECT_EQ(wqe.jettyType, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(sqeNum, 2U);
    EXPECT_EQ(ctx->filledWqeCount, 127U);
}

TEST_F(StreamJettyHandlerIntegrationTest, CallbackAssociationRecordsInternalNotifyWait)
{
    TaskInfo callback = {};
    callback.stream = stream_;
    ASSERT_EQ(CallbackLaunchTaskInit(&callback, nullptr, nullptr, true, 17), RT_ERROR_NONE);
    TaskInfo wait = {};
    wait.type = TS_TASK_TYPE_NOTIFY_WAIT;
    wait.stream = stream_;
    wait.sqeNum = 1U;
    wait.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    wait.u.notifywaitTask.notifyId = 17U;
    EXPECT_EQ(AttachCapturedCallbackTask(nullptr, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(AttachCapturedCallbackTask(&callback, nullptr), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(AttachCapturedCallbackTask(&callback, &wait), RT_ERROR_NONE);
    EXPECT_EQ(callback.u.callbackLaunchTask.waitTask, &wait);
    EXPECT_EQ(callback.u.callbackLaunchTask.resetTask, nullptr);
    ASSERT_EQ(CallbackLaunchTaskInit(&callback, nullptr, nullptr, false, 17), RT_ERROR_NONE);
    EXPECT_EQ(callback.u.callbackLaunchTask.waitTask, nullptr);
}

TEST_F(StreamJettyHandlerIntegrationTest, HandleUbDmaTask_NullStream)
{
    TaskInfo taskInfo = {};
    taskInfo.stream = nullptr;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::HandleUbDmaTask(&taskInfo, JettyType::JETTY_TYPE_H2D, &input, &output);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, HandleUbDmaTask_NonUbType)
{
    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    Runtime::Instance()->SetConnectUbFlag(false);
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::HandleUbDmaTask(&taskInfo, JettyType::JETTY_TYPE_H2D, &input, &output);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    Runtime::Instance()->SetConnectUbFlag(true);
}

TEST_F(StreamJettyHandlerIntegrationTest, PrepareJettyOnModelEnd_NullStream)
{
    rtError_t error = StreamJettyHandler::PrepareJettyOnModelEnd(nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, HandleUbDmaTask_NullTask)
{
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::HandleUbDmaTask(nullptr, JettyType::JETTY_TYPE_H2D, &input, &output);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, FillWqeToDevice_NullContext)
{
    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, FillWqeToDevice_EmptyBuffers)
{
    StreamJettyContext context;
    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, FillWqeToDevice_WithValidBuffers)
{
    StreamJettyContext context;
    context.capacity = 2048;
    context.filledWqeCount = 100;
    context.jettyHandleList.emplace_back(128U, 1ULL);
    auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
    context.wqeBuffers.push_back(std::move(buffer));
    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, UpdateUbdmaSqeWithJettyInfo_WithPositions)
{
    StreamJettyContext context;
    context.taskWqeRecords.push_back({nullptr, MakeTaskWqeRecordForTest(1U)});
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, UpdateUbdmaSqeWithJettyInfo_NullStream)
{
    StreamJettyContext context;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(nullptr, &context);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, UpdateUbdmaSqeWithJettyInfo_EmptyPositions)
{
    StreamJettyContext context;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, PrepareJettyOnModelEnd_NoContext)
{
    rtError_t error = StreamJettyHandler::PrepareJettyOnModelEnd(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = StreamJettyHandler::PrepareJettyOnModelEnd(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_GetOrCreateStreamJettyContext)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    EXPECT_EQ(ctx->jettyType, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(ctx->modelType, ModelType::RT_MODEL_CAPTURE_MODEL);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_BindJettyForStream)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_BindJettyForStream_AlreadyBound_IN_BOARD)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_NE(ctx, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    rtError_t error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const uint64_t originalHandle = ctx->jettyHandleList.front().second;
    ASSERT_NE(originalHandle, 0ULL);
    error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_GetJettyInfoByHandle_WithJetty)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    JettyInfo jettyInfo = {};
    rtError_t error =
        mgr->GetJettyInfoByHandle(GetBoundJettyHandleForTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

class ReleaseJettySharedResourceTest : public StreamJettyHandlerIntegrationTest,
                                       public testing::WithParamInterface<bool> {};

TEST_P(ReleaseJettySharedResourceTest, CleansUpAccordingToDeleteContext)
{
    const bool deleteContext = GetParam();
    JettyManager* const mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    ASSERT_EQ(
        mgr->PreAllocJetty(type, std::vector<uint32_t>(JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE, JETTY_DEPTH_STANDARD)),
        RT_ERROR_NONE);
    ASSERT_EQ(mgr->PreAllocJetty(type, {64U}), RT_ERROR_NONE);
    JettyInfo reserved = {};
    ASSERT_EQ(mgr->jettyPool_->AllocJetty(type, 64U, reserved), RT_ERROR_NONE);
    const uint64_t oldHandle = reserved.handle;
    StreamJettyContext* const ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ASSERT_EQ(ctx->ExpandCapacity(stream_->Device_()->Driver_()), RT_ERROR_NONE);
    ASSERT_FALSE(ctx->wqeBuffers.empty());
    uint8_t* const wqeBuffer = ctx->wqeBuffers.front().get();
    ctx->jettyHandleList = {{reserved.depth, oldHandle}};
    ctx->filledWqeCount = 1U;
    TaskInfo task = {};
    task.stream = stream_;
    ctx->taskWqeRecords.push_back({&task, MakeTaskWqeRecordForTest(1U, oldHandle)});
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate).expects(never());

    EXPECT_EQ(StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D, deleteContext), RT_ERROR_NONE);
    if (deleteContext) {
        EXPECT_EQ(mgr->GetStreamJettyContext(stream_->Id_(), JettyType::JETTY_TYPE_H2D), nullptr);
    } else {
        ASSERT_EQ(mgr->GetStreamJettyContext(stream_->Id_(), JettyType::JETTY_TYPE_H2D), ctx);
        ASSERT_EQ(ctx->jettyHandleList.size(), 1U);
        EXPECT_EQ(ctx->jettyHandleList.front().second, 0ULL);
        ASSERT_EQ(ctx->taskWqeRecords.size(), 1U);
        EXPECT_EQ(ctx->taskWqeRecords.front().first, &task);
        EXPECT_TRUE(ctx->taskWqeRecords.front().second.jettySlices.empty());
        EXPECT_EQ(ctx->filledWqeCount, 1U);
        ASSERT_EQ(ctx->wqeBuffers.size(), 1U);
        EXPECT_EQ(ctx->wqeBuffers.front().get(), wqeBuffer);
    }
    JettyInfo info = {};
    EXPECT_EQ(mgr->GetJettyInfoByHandle(oldHandle, info), RT_ERROR_INVALID_VALUE);
}

INSTANTIATE_TEST_SUITE_P(DeleteContextModes, ReleaseJettySharedResourceTest, testing::Bool());

TEST_F(StreamJettyHandlerIntegrationTest, SnapshotRestore_DoesNotRecreateReservedJetty)
{
    JettyManager* const mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    ASSERT_EQ(mgr->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {64U}), RT_ERROR_NONE);
    JettyInfo reserved = {};
    ASSERT_EQ(mgr->jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, 64U, reserved), RT_ERROR_NONE);
    StreamJettyContext* const ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ctx->jettyHandleList = {{reserved.depth, reserved.handle}};
    ctx->filledWqeCount = 1U;
    ctx->taskWqeRecords.push_back({nullptr, MakeTaskWqeRecordForTest(1U, reserved.handle)});
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate).expects(never());

    EXPECT_EQ(mgr->ResetJettyForSnapshotRestore(), RT_ERROR_NONE);
    EXPECT_EQ(ctx->jettyHandleList.front().second, 0ULL);
    EXPECT_EQ(ctx->filledWqeCount, 1U);
    EXPECT_TRUE(ctx->taskWqeRecords.front().second.jettySlices.empty());
    EXPECT_TRUE(mgr->jettyPool_->h2dJettyPool_.empty());
    EXPECT_TRUE(mgr->jettyPool_->d2dInBoardJettyPool_.empty());
    EXPECT_TRUE(mgr->jettyPool_->d2dCrossBoardJettyPool_.empty());
    JettyInfo info = {};
    EXPECT_EQ(mgr->GetJettyInfoByHandle(reserved.handle, info), RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_ResetJettyForSnapshotRestore)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ctx->capacity = 2048;
    ctx->filledWqeCount = 100;
    ctx->taskWqeRecords.push_back({nullptr, MakeTaskWqeRecordForTest(2U)});
    auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
    ctx->wqeBuffers.push_back(std::move(buffer));

    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    ASSERT_NE(ctx->jettyHandleList.front().second, 0U);
    const uint64_t h2dHandle = ctx->jettyHandleList.front().second;

    Stream* stream2 = new Stream(stream_->Device_(), 1);
    ScopeGuard releaseStream2([&]() {
        stream2->streamId_ = -1;
        delete stream2;
    });
    stream2->streamId_ = 1;
    StreamJettyContext* ctx2 = mgr->GetOrCreateStreamJettyContext(stream2, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_NE(ctx2, nullptr);
    ctx2->capacity = 2048;
    ctx2->filledWqeCount = 10;
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, stream2->Id_(), JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    rtError_t bindError2 = mgr->BindJettyForStream(stream2->Id_(), nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(bindError2, RT_ERROR_NONE);
    ASSERT_NE(ctx2->jettyHandleList.front().second, 0U);
    const uint64_t inBoardHandle = ctx2->jettyHandleList.front().second;

    Stream* stream3 = new Stream(stream_->Device_(), 1);
    ScopeGuard releaseStream3([&]() {
        stream3->streamId_ = -1;
        delete stream3;
    });
    stream3->streamId_ = 2;
    StreamJettyContext* ctx3 = mgr->GetOrCreateStreamJettyContext(stream3, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_NE(ctx3, nullptr);
    ctx3->capacity = 2048;
    ctx3->filledWqeCount = 10;
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, stream3->Id_(), JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    rtError_t bindError3 = mgr->BindJettyForStream(stream3->Id_(), nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError3, RT_ERROR_NONE);
    ASSERT_NE(ctx3->jettyHandleList.front().second, 0U);
    const uint64_t crossBoardHandle = ctx3->jettyHandleList.front().second;

    rtError_t resetError = mgr->ResetJettyForSnapshotRestore();
    EXPECT_EQ(resetError, RT_ERROR_NONE);
    EXPECT_EQ(ctx->jettyHandleList.front().second, 0U);
    EXPECT_EQ(ctx2->jettyHandleList.front().second, 0U);
    EXPECT_EQ(ctx3->jettyHandleList.front().second, 0U);
    EXPECT_EQ(ctx->capacity, 2048U);
    EXPECT_EQ(ctx->filledWqeCount, 100U);
    EXPECT_EQ(ctx->taskWqeRecords.size(), 1U);
    EXPECT_EQ(ctx->wqeBuffers.size(), 1U);
    EXPECT_TRUE(ctx->taskWqeRecords.front().second.jettySlices.empty());
    constexpr JettyType jettyTypes[] = {
        JettyType::JETTY_TYPE_H2D, JettyType::JETTY_TYPE_D2D_IN_BOARD, JettyType::JETTY_TYPE_D2D_CROSS_BOARD};
    for (const JettyType type : jettyTypes) {
        EXPECT_TRUE(mgr->jettyPool_->GetJettyPool(type)->empty());
        for (const uint32_t depth : JettyPool::RESERVED_JETTY_DEPTHS) {
            EXPECT_FALSE(mgr->jettyPool_->GetReservedJettyStatus(type, depth)->created);
        }
    }

    JettyInfo jettyInfo;
    for (const uint64_t handle : {h2dHandle, inBoardHandle, crossBoardHandle}) {
        EXPECT_EQ(mgr->GetJettyInfoByHandle(handle, jettyInfo), RT_ERROR_INVALID_VALUE);
    }
}

class JettyManagerTest : public testing::Test {
protected:
    virtual void SetUp()
    {
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER(halMemAlloc).stubs().will(invoke(StubHalMemAlloc));
        MOCKER(halMemFree).stubs().will(invoke(StubHalMemFree));
        SetupJettyDriverMocks(driver);
        manager_ = new JettyManager(0U);
    }
    virtual void TearDown()
    {
        delete manager_;
        manager_ = nullptr;
        GlobalMockObject::verify();
        ClearAllocatedHostMemories();
    }
    JettyManager* manager_ = nullptr;
};

TEST_F(JettyManagerTest, GetStreamJettyContext_NotFound)
{
    StreamJettyContext* ctx = manager_->GetStreamJettyContext(999, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(ctx, nullptr);
}

TEST_F(JettyManagerTest, DestroyStreamJettyContext_NotExist)
{
    manager_->DeleteStreamJettyContext(999, JettyType::JETTY_TYPE_H2D);
    StreamJettyContext* ctx = manager_->GetStreamJettyContext(999, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(ctx, nullptr);
}

TEST_F(JettyManagerTest, GetJettyInfoByHandle_InvalidHandle)
{
    JettyInfo info;
    rtError_t error = manager_->GetJettyInfoByHandle(0ULL, info);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

class CaptureModelJettyTest : public JettyDavidTestBase {
protected:
    virtual void SetUp() override
    {
        SetUpDavidCommon();
        rtError_t ctxRet = rtCtxCreate(&contextHandle_, 0, 0);
        ASSERT_EQ(ctxRet, RT_ERROR_NONE);
        Context* currentCtx = Runtime::Instance()->CurrentContext();
        ASSERT_NE(currentCtx, nullptr);
        captureModel_ = new CaptureModel(RT_MODEL_CAPTURE_MODEL);
        captureModel_->context_ = currentCtx;
        captureModel_->SetSoftwareSqEnable();
        stream_ = new Stream(device_, 0);
        stream_->SetContext(currentCtx);
    }

    virtual void TearDown() override
    {
        captureModel_->ModelRemoveStream(stream_);
        delete captureModel_;
        captureModel_ = nullptr;
        if (device_ != nullptr && device_->GetJettyManager() != nullptr) {
            device_->GetJettyManager()->Clear();
        }
        delete stream_;
        stream_ = nullptr;
        if (contextHandle_ != nullptr) {
            EXPECT_EQ(rtCtxDestroy(contextHandle_), RT_ERROR_NONE);
            contextHandle_ = nullptr;
        }
        TearDownDavidCommon();
    }

    void SetupJettyContext(Stream* stm, JettyType type, uint32_t filledWqeCount, const std::vector<uint32_t>& depths)
    {
        JettyManager* mgr = device_->GetJettyManager();
        ASSERT_NE(mgr, nullptr);
        StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stm, type);
        ASSERT_NE(ctx, nullptr);
        ASSERT_EQ(ctx->modelType, ModelType::RT_MODEL_CAPTURE_MODEL);
        ctx->capacity = ((filledWqeCount + 2047U) / 2048U) * 2048U;
        ctx->filledWqeCount = filledWqeCount;
        ctx->jettyType = type;
        ASSERT_EQ(PrepareJettyPlanForTest(mgr, ctx, depths), RT_ERROR_NONE);
        const uint32_t bufCount = (ctx->capacity + 2047U) / 2048U;
        for (uint32_t i = 0; i < bufCount; ++i) {
            auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
            ctx->wqeBuffers.push_back(std::move(buffer));
        }
    }

    CaptureModel* captureModel_ = nullptr;
    Stream* stream_ = nullptr;
    rtContext_t contextHandle_ = nullptr;
};

TEST_F(CaptureModelJettyTest, ExecuteRejectsForeignContextBeforePreprocessing)
{
    rtContext_t originalContext = nullptr;
    rtContext_t foreignContext = nullptr;
    ASSERT_EQ(rtCtxGetCurrent(&originalContext), RT_ERROR_NONE);
    ASSERT_EQ(rtCtxCreate(&foreignContext, 0, 0), RT_ERROR_NONE);
    Context* const foreign = Runtime::Instance()->CurrentContext();
    ASSERT_EQ(rtCtxSetCurrent(originalContext), RT_ERROR_NONE);
    Stream foreignStream(device_, 0);
    foreignStream.SetContext(foreign);
    MOCKER_CPP(&CaptureModel::CheckExecuteReady).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::PreModelExecute).expects(never()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(captureModel_->Execute(&foreignStream, -1), RT_ERROR_STREAM_CONTEXT);
    EXPECT_EQ(captureModel_->ExecuteAsync(&foreignStream), RT_ERROR_STREAM_CONTEXT);
    EXPECT_EQ(captureModel_->streamSyncEvent_, nullptr);
    EXPECT_EQ(captureModel_->GetExeStream(), nullptr);
    GlobalMockObject::verify();
    foreignStream.SetContext(nullptr);
    EXPECT_EQ(rtCtxDestroy(foreignContext), RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, CaptureJoinRejectsMissingOrWrongModelBeforeAllocation)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    Stream original(device_, 0);
    Stream capture(device_, 0);
    Model normalModel;
    original.UpdateCaptureStream(&capture);
    MOCKER(CreateCaptureSyncEvent).expects(never()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(CaptureStreamRecordWait(context, &original, &original), RT_ERROR_MODEL_NULL);
    capture.SetModel(&normalModel);
    EXPECT_EQ(CaptureStreamRecordWait(context, &original, &original), RT_ERROR_MODEL_NULL);
    capture.SetModel(nullptr);
    original.UpdateCaptureStream(nullptr);
    GlobalMockObject::verify();
}

class DavidAddedStreamEventModeTest : public CaptureModelJettyTest, public testing::WithParamInterface<bool> {};

TEST_P(DavidAddedStreamEventModeTest, AddedStreamCaptureUsesEvents)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(GetParam()));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SOFTWARE_SQ_ENABLE))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(false));
    rtStream_t stream = nullptr;
    rtStream_t addedStream = nullptr;
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&addedStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamAddToModel(addedStream, model), RT_ERROR_NONE);
    MOCKER_CPP(&Context::CreateNotify).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    auto* captureModel = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    EXPECT_FALSE(captureModel->GetCaptureEvent().empty());
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(addedStream), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
}

INSTANTIATE_TEST_SUITE_P(AddedStreamEvents, DavidAddedStreamEventModeTest, testing::Values(true, false));

class DavidAddedStreamFailureTest : public CaptureModelJettyTest, public testing::WithParamInterface<int> {};

TEST_P(DavidAddedStreamFailureTest, CaptureRecordOrWaitFailure)
{
    const bool hardware = GetParam() < 2;
    const bool failRecord = (GetParam() % 2) == 0;
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(hardware));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SOFTWARE_SQ_ENABLE))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(false));
    rtStream_t stream = nullptr;
    rtStream_t added = nullptr;
    rtModel_t model = nullptr;
    rtStreamCaptureStatus status;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&added, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamGetCaptureInfo(stream, &status, &model), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamAddToModel(added, model), RT_ERROR_NONE);
    if (hardware && failRecord) {
        MOCKER(EvtRecord).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    } else if (hardware) {
        MOCKER(EvtWait).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    } else if (failRecord) {
        MOCKER(EvtRecordSoftwareMode).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    } else {
        MOCKER(EvtWaitSoftwareMode).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    }
    EXPECT_EQ(rtStreamEndCapture(stream, &model), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(model, nullptr);
    EXPECT_EQ(rtStreamDestroy(added), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(AddedStreamEvents, DavidAddedStreamFailureTest, testing::Values(0, 1, 2, 3));

TEST_P(DavidAddedStreamEventModeTest, ReplayEventDirectionsAndReuse)
{
    MOCKER(IsUseHardwareEvent).expects(once()).will(returnValue(GetParam()));
    rtStream_t addedHandle = nullptr;
    rtStream_t executeHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&addedHandle, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&executeHandle, 0), RT_ERROR_NONE);
    Stream* const added = rt_ut::UnwrapOrNull<Stream>(addedHandle);
    Stream* const execute = rt_ut::UnwrapOrNull<Stream>(executeHandle);
    captureModel_->SetAddStreamMap(added, stream_);
    if (GetParam()) {
        MOCKER(EvtRecordSoftwareMode).expects(never());
        MOCKER(EvtWaitSoftwareMode).expects(never());
        MOCKER(EvtRecord).expects(exactly(2)).with(mockcpp::any(), eq(added)).will(returnValue(RT_ERROR_NONE));
        MOCKER(EvtRecord).expects(exactly(2)).with(mockcpp::any(), eq(execute)).will(returnValue(RT_ERROR_NONE));
        MOCKER(EvtWait)
            .expects(exactly(2))
            .with(mockcpp::any(), eq(execute), eq(MAX_UINT32_NUM))
            .will(returnValue(RT_ERROR_NONE));
        MOCKER(EvtWait)
            .expects(exactly(2))
            .with(mockcpp::any(), eq(added), eq(MAX_UINT32_NUM))
            .will(returnValue(RT_ERROR_NONE));
    } else {
        MOCKER(EvtRecord).expects(never());
        MOCKER(EvtWait).expects(never());
        MOCKER(EvtRecordSoftwareMode)
            .expects(exactly(2))
            .with(mockcpp::any(), eq(added))
            .will(returnValue(RT_ERROR_NONE));
        MOCKER(EvtWaitSoftwareMode)
            .expects(exactly(2))
            .with(mockcpp::any(), eq(execute))
            .will(returnValue(RT_ERROR_NONE));
        MOCKER(EvtRecordSoftwareMode)
            .expects(exactly(2))
            .with(mockcpp::any(), eq(execute))
            .will(returnValue(RT_ERROR_NONE));
        MOCKER(EvtWaitSoftwareMode)
            .expects(exactly(2))
            .with(mockcpp::any(), eq(added))
            .will(returnValue(RT_ERROR_NONE));
    }
    ASSERT_EQ(captureModel_->SetEventBeforeExecute(execute, captureModel_), RT_ERROR_NONE);
    Event* const event = captureModel_->streamSyncEvent_;
    ASSERT_NE(event, nullptr);
    EXPECT_NE(dynamic_cast<DavidEvent*>(event), nullptr);
    EXPECT_EQ(event->IsHardwareMode(), GetParam());
    EXPECT_TRUE(event->IsNewMode());
    EXPECT_EQ(event->GetEventFlag(), RT_EVENT_DEFAULT);
    EXPECT_EQ(event->GetCaptureStream(), nullptr);
    EXPECT_EQ(captureModel_->SetEventAfterExecute(execute, captureModel_), RT_ERROR_NONE);
    EXPECT_EQ(captureModel_->SetEventBeforeExecute(execute, captureModel_), RT_ERROR_NONE);
    EXPECT_EQ(captureModel_->SetEventAfterExecute(execute, captureModel_), RT_ERROR_NONE);
    EXPECT_EQ(captureModel_->streamSyncEvent_, event);
    GlobalMockObject::verify();
    captureModel_->addStreamMap_.clear();
    EXPECT_EQ(rtStreamDestroy(executeHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(addedHandle), RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, AddedStreamReplaySoftwareTasksRetainRecordResources)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(false));
    rtStream_t addedHandle = nullptr;
    rtStream_t executeHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&addedHandle, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&executeHandle, 0), RT_ERROR_NONE);
    Stream* const added = rt_ut::UnwrapOrNull<Stream>(addedHandle);
    Stream* const execute = rt_ut::UnwrapOrNull<Stream>(executeHandle);
    captureModel_->SetAddStreamMap(added, stream_);
    TaskInfo tasks[8] = {};
    for (uint16_t i = 0U; i < 8U; ++i) {
        tasks[i].id = i;
        tasks[i].stream = ((i % 4U == 0U) || (i % 4U == 3U)) ? added : execute;
    }
    // Isolate transport/CQ completion: the Jetty stub repeats the same CQ report.
    // Keep software record/wait initialization and resource ownership real.
    MOCKER_CPP(static_cast<TaskInfo* (Stream::*)(TaskInfo*, tsTaskType_t, rtError_t&, uint32_t, UpdateTaskFlag)>(
                   &Stream::AllocTask))
        .stubs()
        .will(returnValue(&tasks[0]))
        .then(returnValue(&tasks[1]))
        .then(returnValue(&tasks[2]))
        .then(returnValue(&tasks[3]))
        .then(returnValue(&tasks[4]))
        .then(returnValue(&tasks[5]))
        .then(returnValue(&tasks[6]))
        .then(returnValue(&tasks[7]));
    MOCKER(DavidSendTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SubmitTaskPostProc).stubs().will(returnValue(RT_ERROR_NONE));
    for (uint32_t i = 0U; i < 2U; ++i) {
        ASSERT_EQ(captureModel_->SetEventBeforeExecute(execute, captureModel_), RT_ERROR_NONE);
        ASSERT_EQ(captureModel_->SetEventAfterExecute(execute, captureModel_), RT_ERROR_NONE);
    }
    Event* const event = captureModel_->streamSyncEvent_;
    ASSERT_NE(event, nullptr);
    EXPECT_FALSE(event->IsHardwareMode());
    EXPECT_EQ(event->idMap_.size(), 4U);
    for (uint32_t i = 0U; i < 8U; i += 2U) {
        const auto& record = tasks[i].u.memWriteValueTask;
        const auto& wait = tasks[i + 1U].u.memWaitValueTask;
        EXPECT_EQ(tasks[i].type, TS_TASK_TYPE_MEM_WRITE_VALUE);
        EXPECT_EQ(tasks[i + 1U].type, TS_TASK_TYPE_MEM_WAIT_VALUE);
        EXPECT_EQ(record.devAddr, wait.devAddr);
        EXPECT_EQ(record.ownedEventId, wait.ownedEventId);
        EXPECT_EQ(event->idMap_[record.ownedEventId], 2U);
    }
    // Reclaim record tasks first: each outstanding wait must still retain its slot.
    for (uint32_t i = 0U; i < 8U; i += 2U) {
        TaskUnInitProc(&tasks[i]);
        EXPECT_EQ(event->idMap_[tasks[i + 1U].u.memWaitValueTask.ownedEventId], 1U);
    }
    for (uint32_t i = 1U; i < 8U; i += 2U) {
        TaskUnInitProc(&tasks[i]);
    }
    EXPECT_TRUE(event->idMap_.empty());
    GlobalMockObject::verify();
    captureModel_->addStreamMap_.clear();
    EXPECT_EQ(rtStreamDestroy(executeHandle), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(addedHandle), RT_ERROR_NONE);
}

class DavidReplaySoftwareEventFailureTest : public CaptureModelJettyTest, public testing::WithParamInterface<bool> {};

TEST_P(DavidReplaySoftwareEventFailureTest, RecordOrWaitFailureIsReturned)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(false));
    rtStream_t addedHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&addedHandle, 0), RT_ERROR_NONE);
    Stream* const added = rt_ut::UnwrapOrNull<Stream>(addedHandle);
    captureModel_->SetAddStreamMap(added, stream_);
    MOCKER(EvtRecordSoftwareMode).stubs().will(returnValue(GetParam() ? RT_ERROR_INVALID_VALUE : RT_ERROR_NONE));
    if (GetParam()) {
        MOCKER(EvtWaitSoftwareMode).expects(never());
    } else {
        MOCKER(EvtWaitSoftwareMode).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    }
    EXPECT_EQ(captureModel_->SetEventBeforeExecute(stream_, captureModel_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(captureModel_->SetEventAfterExecute(stream_, captureModel_), RT_ERROR_INVALID_VALUE);
    captureModel_->addStreamMap_.clear();
    EXPECT_EQ(rtStreamDestroy(addedHandle), RT_ERROR_NONE);
}

INSTANTIATE_TEST_SUITE_P(AddedStreamEvents, DavidReplaySoftwareEventFailureTest, testing::Values(true, false));

TEST_F(CaptureModelJettyTest, AddedStreamHardwareEventAllocationFailure)
{
    Event* event = nullptr;
    DavidEvent prototype(device_, RT_EVENT_DEFAULT, Runtime::Instance()->CurrentContext());
    Event* const base = &prototype;
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(base, &Event::GenEventId).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(CreateCaptureSyncEvent(Runtime::Instance()->CurrentContext(), &event), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(event, nullptr);
    GlobalMockObject::verify();
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_NoStreams)
{
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, DwqePoolRecyclesIdleCaptureModel)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    JettyManager* const mgr = device_->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    captureModel_->ModelPushFrontStream(stream_);
    auto* const ctx = mgr->GetOrCreateStreamJettyContext(stream_, type);
    ASSERT_NE(ctx, nullptr);
    ASSERT_EQ(PrepareJettyPlanForTest(mgr, ctx, {JETTY_DEPTH_DWQE}), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(stream_->Id_(), captureModel_, type), RT_ERROR_NONE);
    const uint64_t handle = GetBoundJettyHandleForTest(mgr, stream_->Id_(), type);
    ASSERT_NE(handle, 0ULL);
    captureModel_->SetUseDwqe(true);
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
    EXPECT_EQ(GetBoundJettyHandleForTest(mgr, stream_->Id_(), type), handle);

    captureModel_->SetJettyBindFlag(true);
    captureModel_->refCount_ = 1U;
    EXPECT_EQ(captureModel_->TryRecycleResource(type, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
    EXPECT_EQ(GetBoundJettyHandleForTest(mgr, stream_->Id_(), type), handle);
    captureModel_->refCount_ = 0U;

    Context* const curCtx = captureModel_->Context_();
    Model normalModel;
    curCtx->models_.push_front(&normalModel);
    curCtx->models_.push_back(captureModel_);
    const ScopeGuard removeModel([&]() {
        curCtx->models_.remove(captureModel_);
        curCtx->models_.remove(&normalModel);
    });
    // Simulate a full pool so retry has to recycle the idle model's Jetty.
    MOCKER_CPP(&JettyManager::PreAllocJetty)
        .expects(exactly(2))
        .with(eq(type), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    JettyInfo reused = {};
    ASSERT_EQ(mgr->AllocDwqeJettyWithRetry(type, nullptr, reused), RT_ERROR_NONE);
    EXPECT_EQ(reused.handle, handle);
    EXPECT_FALSE(ctx->HasBoundJetty());
    EXPECT_FALSE(captureModel_->GetJettyBindFlag());
    EXPECT_EQ(mgr->FreeJettyByHandle(reused.handle, type), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(CaptureModelJettyTest, DwqeCaptureEndFallsBackForEmptyGraph)
{
    captureModel_->SetUseDwqe(true);
    captureModel_->ModelPushFrontStream(stream_);
    EXPECT_EQ(captureModel_->PrepareDwqeJetty(), RT_ERROR_NONE);
    EXPECT_FALSE(captureModel_->IsUseDwqe());
}

TEST_F(CaptureModelJettyTest, DwqeFirstLaunchStopsWhenPiTablePreparationFails)
{
    captureModel_->SetUseDwqe(true);
    captureModel_->SetJettyBindFlag(true);
    MOCKER_CPP(&CaptureModel::BindSqCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::RebuildAllExternalTaskSqes).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(PrepareDwqePiInfo)
        .expects(once())
        .with(eq(static_cast<Model*>(captureModel_)))
        .will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP(&Model::SendSqe).expects(never());
    EXPECT_EQ(captureModel_->BindSqCqAndSendSqe(), RT_ERROR_DRV_ERR);
    EXPECT_FALSE(captureModel_->GetJettyBindFlag());
    GlobalMockObject::verify();
}

TEST_F(CaptureModelJettyTest, DwqeRebindRefreshesPiTable)
{
    captureModel_->SetUseDwqe(true);
    captureModel_->SetIsSendSqe(true);
    captureModel_->SetJettyBindFlag(false);
    MOCKER(PrepareDwqePiInfo)
        .expects(exactly(2))
        .with(eq(static_cast<Model*>(captureModel_)))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(captureModel_->BindJettyForUbdma(), RT_ERROR_NONE);
    EXPECT_TRUE(captureModel_->GetJettyBindFlag());
    EXPECT_FALSE(captureModel_->GetNeedUpdateUBPi());
    captureModel_->SetJettyBindFlag(false);
    EXPECT_EQ(captureModel_->BindJettyForUbdma(), RT_ERROR_DRV_ERR);
    EXPECT_FALSE(captureModel_->GetJettyBindFlag());
    GlobalMockObject::verify();
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_StreamWithoutContext)
{
    captureModel_->ModelPushFrontStream(stream_);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_H2DStandard_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    stream_->SetModel(captureModel_);
    ScopeGuard resetModel([&]() { stream_->SetModel(nullptr); });
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    captureModel_->SetSoftwareSqEnable();
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_LargeJetty_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 3000, {2048U, 512U, 256U, 128U, 64U});
    rtError_t error = captureModel_->BindJettyForUbdma();
    ASSERT_EQ(error, RT_ERROR_NONE);
    ASSERT_EQ(captureModel_->GetJettyInfo().size(), 1U);
    EXPECT_EQ(captureModel_->GetJettyInfo().front().piValue, 8U);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_AlreadyBound)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindCrossBoardJettyForUbdma_AlreadyBound)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RestoreJettyForSnapshot_ResetOnly)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    ASSERT_NE(ctx->jettyHandleList.front().second, 0U);

    captureModel_->RestoreJettyForSnapshot();
    EXPECT_NE(ctx->jettyHandleList.front().second, 0U);
    EXPECT_EQ(ctx->capacity, 2048U);
    EXPECT_EQ(ctx->filledWqeCount, 100U);
    EXPECT_EQ(ctx->wqeBuffers.size(), 1U);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_BothTypes_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 50, {64U});
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 50, {64U});
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_ZeroWqeCount)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 0, {});
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_MultipleStreams)
{
    Stream* stream2 = new Stream(device_, 1);
    ScopeGuard releaseStream2([&]() {
        captureModel_->ModelRemoveStream(stream2);
        stream2->streamId_ = -1;
        delete stream2;
    });
    stream2->streamId_ = 1;
    captureModel_->ModelPushFrontStream(stream_);
    captureModel_->ModelPushFrontStream(stream2);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    SetupJettyContext(stream2, JettyType::JETTY_TYPE_D2D_IN_BOARD, 200, {256U});
    SetupJettyContext(stream2, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 200, {256U});
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_NoStreams)
{
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_H2DStandard_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 1U);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_LargeJetty_Success_Cross_Board)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 3000, {2048U, 512U, 256U, 128U, 64U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t released = 0U;
    rtError_t error = captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, released);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(released, 5U);
    error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_BothTypes_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 50, {64U});
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 50, {64U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindH2d = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    rtError_t bindD2dInBoard = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    rtError_t bindD2dCrossBoard = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindH2d, RT_ERROR_NONE);
    ASSERT_EQ(bindD2dInBoard, RT_ERROR_NONE);
    ASSERT_EQ(bindD2dCrossBoard, RT_ERROR_NONE);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 1U);
    constexpr JettyType normalJettyTypes[] = {
        JettyType::JETTY_TYPE_H2D,
        JettyType::JETTY_TYPE_D2D_IN_BOARD,
        JettyType::JETTY_TYPE_D2D_CROSS_BOARD,
    };
    for (const JettyType type : normalJettyTypes) {
        const auto* const ctx = mgr->GetStreamJettyContext(streamId, type);
        ASSERT_NE(ctx, nullptr);
        EXPECT_FALSE(ctx->HasBoundJetty());
    }
}

TEST_F(CaptureModelJettyTest, ReleaseJetty_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);

    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 3000, {2048U, 512U, 256U, 128U, 64U});
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    rtError_t bindError2 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(bindError2, RT_ERROR_NONE);

    rtError_t error2 = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error2, RT_ERROR_NONE);

    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 3000, {2048U, 512U, 256U, 128U, 64U});
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    rtError_t bindError3 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError3, RT_ERROR_NONE);

    rtError_t error3 = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error3, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, TryRecycleModelJettyResource_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);

    Context* currentCtx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(currentCtx, nullptr);
    currentCtx->models_.push_back(captureModel_);

    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = currentCtx->TryRecycleModelJettyResource(nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);

    currentCtx->models_.remove(captureModel_);
}

TEST_F(CaptureModelJettyTest, UpdateEndGraphTask_NullTask)
{
    Context* currentCtx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(currentCtx, nullptr);
    Stream* exeStream = new Stream(device_, 0);
    Notify ntf(0, 0);

    CaptureSession* captureSession = GetCaptureSession(currentCtx);
    ASSERT_NE(captureSession, nullptr);
    rtError_t error = captureSession->UpdateEndGraphTask(stream_, exeStream, &ntf);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete exeStream;
}

TEST_F(CaptureModelJettyTest, UpdateEndGraphTaskLogsStreamAndDeviceIds)
{
    constexpr uint32_t TEST_DEVICE_ID = 1U;
    Context* const ctx = captureModel_->Context_();
    CaptureSession* const session = GetCaptureSession(ctx);
    ASSERT_NE(session, nullptr);

    constexpr int32_t targetStreamId = 7;
    constexpr int32_t executeStreamId = 9;
    constexpr uint16_t taskId = 11U;
    constexpr uint32_t taskPos = 3U;
    Stream executeStream(device_, 0U);
    const int32_t originalStreamId = stream_->Id_();
    const int32_t originalExecuteStreamId = executeStream.Id_();
    const uint32_t originalLastTaskId = stream_->GetLastTaskId();
    const ScopeGuard restoreStreamState([&]() {
        stream_->streamId_ = originalStreamId;
        stream_->SetLastTaskId(originalLastTaskId);
        executeStream.streamId_ = originalExecuteStreamId;
    });
    stream_->streamId_ = targetStreamId;
    executeStream.streamId_ = executeStreamId;
    stream_->SetLastTaskId(taskId);

    TaskInfo record = {};
    record.type = TS_TASK_TYPE_NOTIFY_RECORD;
    record.id = taskId;
    record.pos = taskPos;
    record.stream = stream_;
    Notify notify(TEST_DEVICE_ID, 0U);
    notify.SetNotifyInfo(0U, "", 17U, 0U);
    uint8_t targetSqe[RT_STARS_SQE_LEN] = {};
    void* const sqeAddr = targetSqe;
    constexpr uint64_t SQE_SIZE = sizeof(targetSqe);
    constexpr rtMemcpyKind_t COPY_KIND = RT_MEMCPY_HOST_TO_DEVICE_EX;

    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&record));
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(sqeAddr));
    MOCKER_CPP_VIRTUAL(device_, &Device::Id_).stubs().will(returnValue(TEST_DEVICE_ID));
    MOCKER(MemcopyAsync)
        .expects(once())
        .with(eq(sqeAddr), eq(GetTaskSqeBytes(1U)), mockcpp::any(), eq(SQE_SIZE), eq(COPY_KIND), eq(&executeStream))
        .will(returnValue(RT_ERROR_NONE));

    const std::string expectedLog = RtFmtMsg(
        "exec stream_id=%d, target stream_id=%d, pos=%u, device_id=%u.", executeStreamId, targetStreamId, taskPos,
        TEST_DEVICE_ID);
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(session->UpdateEndGraphTask(stream_, &executeStream, &notify), RT_ERROR_NONE);
    EXPECT_EQ(record.u.notifyrecordTask.notifyId, notify.GetNotifyId());
    EXPECT_TRUE(DlogRecordContains(expectedLog));
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();
}

TEST_F(CaptureModelJettyTest, StoreCondHandleTaskInfoLogsDeviceIdOnDuplicate)
{
    constexpr uint32_t TEST_DEVICE_ID = 1U;
    constexpr int32_t streamId = 7;
    constexpr uint16_t taskId = 11U;
    CondHandle original(captureModel_, RT_COND_HANDLE_ASSIGN_DEFAULT);
    CondHandle duplicate(captureModel_, RT_COND_HANDLE_ASSIGN_DEFAULT);
    const ScopeGuard clearTaskMap([this]() { captureModel_->condHandleTaskMap_.clear(); });
    ASSERT_EQ(captureModel_->StoreCondHandleTaskInfo(streamId, taskId, &original), RT_ERROR_NONE);

    const std::string expectedLog = RtFmtMsg(
        "Repeat store stream_id=%d, task_Id=%u, capture model_id=%u, device_id=%u.", streamId,
        static_cast<uint32_t>(taskId), captureModel_->Id_(), TEST_DEVICE_ID);
    MOCKER_CPP_VIRTUAL(device_, &Device::Id_).stubs().will(returnValue(TEST_DEVICE_ID));
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(captureModel_->StoreCondHandleTaskInfo(streamId, taskId, &duplicate), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(DlogRecordContains(expectedLog));
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();

    const auto& taskMap = captureModel_->GetCondHandleTaskMap();
    const auto it = taskMap.find(std::make_tuple(streamId, taskId));
    ASSERT_NE(it, taskMap.end());
    EXPECT_EQ(it->second, &original);
}

static void SetupContextWithBuffer(StreamJettyContext& context)
{
    context.capacity += StreamJettyContext::WQE_BUFFER_DEPTH;
    const uint64_t bufSize = static_cast<uint64_t>(StreamJettyContext::WQE_BUFFER_DEPTH) * StreamJettyContext::WQE_SIZE;
    auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[bufSize]);
    (void)memset_s(buffer.get(), bufSize, 0, bufSize);
    context.wqeBuffers.push_back(std::move(buffer));
}

static void FullResetAndSetupMocks(Driver* driver)
{
    GlobalMockObject::reset();
    MOCKER(halGetDeviceInfo).stubs().will(invoke(StubDavidGetDeviceInfo));
    SetupJettyDriverMocks(driver);
}

static JettyManager* SetupAndBindJettyForStream(Stream* stream, int32_t& streamId)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream->Device_()->Driver_());
    streamId = static_cast<int32_t>(stream->Id_());
    StreamJettyContext* context = nullptr;
    StreamJettyHandler::GetOrCreateStreamJettyContext(stream, JettyType::JETTY_TYPE_H2D, context);
    EXPECT_NE(context, nullptr);
    JettyManager* mgr = stream->Device_()->GetJettyManager();
    const rtError_t prepareError = EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(prepareError, RT_ERROR_NONE);
    if (prepareError != RT_ERROR_NONE) {
        return nullptr;
    }
    const rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(bindError, RT_ERROR_NONE);
    return bindError == RT_ERROR_NONE ? mgr : nullptr;
}

static rtError_t SetupAndRunH2DTask(Stream* stream, StreamJettyContext& context, TaskInfo& taskInfo)
{
    SetupContextWithBuffer(context);
    taskInfo = {};
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.src = reinterpret_cast<void*>(0x10000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = reinterpret_cast<void*>(0x20000);
    taskInfo.u.memcpyAsyncTaskInfo.size = 1024;
    taskInfo.id = 1;
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    taskInfo.stream = stream;
    return StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
}

class NpuDriverJettyTest : public JettyDavidTestBase {
protected:
    virtual void SetUp() override
    {
        SetUpDavidCommon();
        stream_ = new Stream(device_, 0);
    }

    virtual void TearDown() override
    {
        delete stream_;
        stream_ = nullptr;
        TearDownDavidCommon();
    }

    Stream* stream_ = nullptr;
};

TEST_F(NpuDriverJettyTest, GetOrCreateStreamJettyContext_DoesNotAllocateJetty)
{
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate).expects(never());
    StreamJettyContext* context = nullptr;
    ASSERT_EQ(
        StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context), RT_ERROR_NONE);
    ASSERT_NE(context, nullptr);
    EXPECT_EQ(context->jettyType, JettyType::JETTY_TYPE_H2D);
    EXPECT_TRUE(context->jettyHandleList.empty());
}

TEST_F(NpuDriverJettyTest, ExternalRefreshUsesHostToDeviceExForUbDma)
{
    constexpr uint64_t refreshSize = 16U;
    ExternalEventRefreshInfo refreshInfo;
    refreshInfo.hostRefresh.reset(new uint8_t[refreshSize], std::default_delete<uint8_t[]>());
    uint8_t deviceTable[refreshSize] = {};
    // 此处验证 UB 场景的 External refresh 选择 RT_MEMCPY_HOST_TO_DEVICE_EX 类型。
    MOCKER(MemcopyAsync)
        .stubs()
        .with(
            eq(static_cast<void*>(deviceTable)), eq(refreshSize),
            eq(static_cast<const void*>(refreshInfo.hostRefresh.get())), eq(refreshSize),
            eq(RT_MEMCPY_HOST_TO_DEVICE_EX), eq(stream_), mockcpp::any(), mockcpp::any(), mockcpp::any(),
            mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(SubmitExternalEventRefreshInfo(stream_, &refreshInfo, deviceTable, refreshSize, 1U), RT_ERROR_NONE);
}

// NpuDriver::AsyncDmaJettyCreate tests
TEST_F(NpuDriverJettyTest, AsyncDmaJettyCreate_Success)
{
    uint64_t handle = 0;
    rtError_t error =
        stream_->Device_()->Driver_()->AsyncDmaJettyCreate(0, 1, 2048, TRS_ASYNC_JETTY_HOST_DEVICE, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(handle, 0ULL);
}

TEST_F(NpuDriverJettyTest, AsyncDmaJettyCreate_D2D_Success)
{
    uint64_t handle = 0;
    rtError_t error =
        stream_->Device_()->Driver_()->AsyncDmaJettyCreate(0, 1, 2048, TRS_ASYNC_JETTY_DEVICE_TO_DEVICE, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(handle, 0ULL);
}

// NpuDriver::AsyncDmaJettyDestroy tests
TEST_F(NpuDriverJettyTest, AsyncDmaJettyDestroy_Success)
{
    uint64_t handle = 1;
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaJettyDestroy(0, handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// NpuDriver::AsyncDmaJettyQuery tests
TEST_F(NpuDriverJettyTest, AsyncDmaJettyQuery_Success)
{
    uint64_t handle = 1;
    uint32_t dieId = 0;
    uint32_t functionId = 0;
    uint32_t jettyId = 0;
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaJettyQuery(0, handle, dieId, functionId, jettyId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// NpuDriver::AsyncDmaWqeConvert tests
TEST_F(NpuDriverJettyTest, AsyncDmaWqeConvert_Normal_Success)
{
    // Setup mock for AsyncDmaWqeConvert to return success
    AsyncWqeInputPara input = {};
    input.wqeType = DRV_ASYNC_DMA_TYPE_NORMAL;
    input.size = 64;
    uint8_t buffer[64] = {0};
    input.wqeBuffer = buffer;
    input.normal.src = buffer;
    input.normal.dst = buffer;
    input.normal.len = 1024;

    AsyncWqeOutputPara output = {};
    // Call through Driver interface which is already mocked
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaWqeConvert(0, &input, &output);
    // The mock returns RT_ERROR_NONE but actual conversion may not happen
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, AsyncDmaWqeConvert_Batch_Success)
{
    GlobalMockObject::reset();
    AsyncWqeInputPara input = {};
    input.wqeType = DRV_ASYNC_DMA_TYPE_BATCH;
    input.size = 64;
    uint8_t buffer[64] = {0};
    input.wqeBuffer = buffer;
    uint64_t srcArr[2] = {0x1000, 0x2000};
    uint64_t dstArr[2] = {0x3000, 0x4000};
    uint64_t lenArr[2] = {1024, 2048};
    input.batch.src = srcArr;
    input.batch.dst = dstArr;
    input.batch.len = lenArr;
    input.batch.count = 2;

    AsyncWqeOutputPara output = {};
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaWqeConvert(0, &input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, AsyncDmaWqeConvert_2D_Success)
{
    GlobalMockObject::reset();
    AsyncWqeInputPara input = {};
    input.wqeType = DRV_ASYNC_DMA_TYPE_2D;
    input.size = 64;
    uint8_t buffer[64] = {0};
    input.wqeBuffer = buffer;
    uint64_t srcAddr = 0x1000;
    uint64_t dstAddr = 0x2000;
    input.matrix2d.src = &srcAddr;
    input.matrix2d.dst = &dstAddr;
    input.matrix2d.spitch = 1024;
    input.matrix2d.dpitch = 1024;
    input.matrix2d.width = 256;
    input.matrix2d.height = 256;
    input.matrix2d.fixedSize = 0;

    AsyncWqeOutputPara output = {};
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaWqeConvert(0, &input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// NpuDriver::AsyncDmaWqeFill tests
TEST_F(NpuDriverJettyTest, AsyncDmaWqeFill_Success)
{
    AsyncWqeFillInfo fillInfo = {};
    fillInfo.jettyHandle.handle = 1;
    fillInfo.offset = 0;
    uint8_t wqeBuffer[64] = {0};
    fillInfo.srcWqe = wqeBuffer;
    fillInfo.size = 64;

    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaWqeFill(0, &fillInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// StreamJettyHandler::GetOrCreateStreamJettyContext tests
TEST_F(NpuDriverJettyTest, GetOrCreateStreamJettyContext_NullStream)
{
    StreamJettyContext* context = nullptr;
    rtError_t error = StreamJettyHandler::GetOrCreateStreamJettyContext(nullptr, JettyType::JETTY_TYPE_H2D, context);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(context, nullptr);
}

TEST_F(NpuDriverJettyTest, GetOrCreateStreamJettyContext_Success)
{
    StreamJettyContext* context = nullptr;
    rtError_t error = StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(context, nullptr);
}

static void SetupCreateAndAppendWqeTest(
    StreamJettyContext& context, TaskInfo& taskInfo, void* src, void* dst, uint64_t size, uint32_t id)
{
    SetupContextWithBuffer(context);

    taskInfo = {};
    taskInfo.u.memcpyAsyncTaskInfo.src = src;
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = dst;
    taskInfo.u.memcpyAsyncTaskInfo.size = size;
    taskInfo.id = id;
}

// StreamJettyHandler::CreateAndAppendWqe tests (private method accessed via #define)
TEST_F(NpuDriverJettyTest, CreateAndAppendWqe_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext context;
    TaskInfo taskInfo;
    SetupCreateAndAppendWqeTest(
        context, taskInfo, reinterpret_cast<void*>(0x10000), reinterpret_cast<void*>(0x20000), 1024, 1);
    taskInfo.stream = stream_;

    AsyncWqeOutputPara converted = {};
    converted.wqeCnt = 3U;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&converted, sizeof(converted)))
        .will(returnValue(RT_ERROR_NONE));
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
    ASSERT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(context.filledWqeCount, 3U);
    ASSERT_EQ(context.taskWqeRecords.size(), 1U);
    EXPECT_EQ(context.taskWqeRecords[0].first, &taskInfo);
    EXPECT_EQ(context.taskWqeRecords[0].second.hostWqeBufferFirstPos, 0U);
    EXPECT_EQ(context.taskWqeRecords[0].second.wqeCount, 3U);
    EXPECT_TRUE(context.taskWqeRecords[0].second.jettySlices.empty());
}

TEST_F(NpuDriverJettyTest, CreateAndAppendWqe_LargeSize)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext context;
    SetupContextWithBuffer(context);

    TaskInfo taskInfo = {};
    taskInfo.u.memcpyAsyncTaskInfo.src = reinterpret_cast<void*>(0x10000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = reinterpret_cast<void*>(0x20000);
    taskInfo.u.memcpyAsyncTaskInfo.size = 300 * 1024 * 1024;
    taskInfo.id = 1;

    AsyncWqeOutputPara converted = {};
    converted.wqeCnt = 5U;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&converted, sizeof(converted)))
        .will(returnValue(RT_ERROR_NONE));
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    taskInfo.stream = stream_;
    rtError_t error = StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
    ASSERT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(context.filledWqeCount, 5U);
    ASSERT_EQ(context.taskWqeRecords.size(), 1U);
    EXPECT_EQ(context.taskWqeRecords[0].first, &taskInfo);
    EXPECT_EQ(context.taskWqeRecords[0].second.hostWqeBufferFirstPos, 0U);
    EXPECT_EQ(context.taskWqeRecords[0].second.wqeCount, 5U);
    EXPECT_TRUE(context.taskWqeRecords[0].second.jettySlices.empty());
}

TEST_F(NpuDriverJettyTest, CreateAndAppendWqe_ConvertFail)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    StreamJettyContext context;
    TaskInfo taskInfo;
    SetupCreateAndAppendWqeTest(
        context, taskInfo, reinterpret_cast<void*>(0x10000), reinterpret_cast<void*>(0x20000), 1024, 1);
    taskInfo.stream = stream_;

    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(context.filledWqeCount, 0U);
    EXPECT_TRUE(context.taskWqeRecords.empty());
}

TEST_F(NpuDriverJettyTest, PreparedMemcpyWqe_AppendsToTaskStreamWithoutConvertingAgain)
{
    StreamJettyContext* const context =
        device_->GetJettyManager()->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    SetupContextWithBuffer(*context);
    context->filledWqeCount = 7U;
    uint8_t preparedWqe[3U * StreamJettyContext::WQE_SIZE] = {};
    (void)memset_s(preparedWqe, sizeof(preparedWqe), 0x5A, sizeof(preparedWqe));
    AsyncWqeInputPara input = {};
    input.wqeBuffer = preparedWqe;
    input.size = sizeof(preparedWqe);
    AsyncWqeOutputPara output = {};
    output.wqeCnt = 3U;
    TaskInfo task = {};
    task.stream = stream_;
    task.sqeNum = 1U;
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert).expects(never());

    ASSERT_EQ(StreamJettyHandler::HandleUbDmaTask(&task, JettyType::JETTY_TYPE_H2D, &input, &output), RT_ERROR_NONE);
    EXPECT_EQ(context->filledWqeCount, 10U);
    ASSERT_EQ(context->taskWqeRecords.size(), 1U);
    EXPECT_EQ(context->taskWqeRecords.front().first, &task);
    EXPECT_EQ(context->taskWqeRecords.front().second.hostWqeBufferFirstPos, 7U);
    EXPECT_EQ(context->taskWqeRecords.front().second.wqeCount, 3U);
    EXPECT_EQ(memcmp(context->GetWqeBufferByPos(7U), preparedWqe, sizeof(preparedWqe)), 0);
    EXPECT_EQ(input.wqeBuffer, preparedWqe);
}

TEST_F(NpuDriverJettyTest, PreparedMemcpyWqe_RejectsOversizedResultWithoutRecordingTask)
{
    StreamJettyContext context;
    SetupContextWithBuffer(context);
    context.filledWqeCount = 2047U;
    uint8_t preparedWqe[2U * StreamJettyContext::WQE_SIZE] = {};
    AsyncWqeInputPara input = {};
    input.wqeBuffer = preparedWqe;
    input.size = sizeof(preparedWqe);
    AsyncWqeOutputPara output = {};
    output.wqeCnt = 2U;
    TaskInfo task = {};
    task.stream = stream_;
    EXPECT_EQ(StreamJettyHandler::CreateAndAppendWqe(&task, &context, &input, &output), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(context.filledWqeCount, 2047U);
    EXPECT_TRUE(context.taskWqeRecords.empty());
}

TEST_F(NpuDriverJettyTest, PreparedMemcpyWqe_2DPreservesPartialProgress)
{
    stream_->SetSoftWareSqEnable();
    stream_->SetBindFlag(true);
    ScopeGuard restoreBind([&]() { stream_->SetBindFlag(false); });
    uint8_t preparedWqe[StreamJettyContext::WQE_SIZE] = {};
    PreparedMemcpyWqe wqe = {};
    wqe.copyType = RT_MEMCPY_DIR_H2D;
    wqe.jettyType = JettyType::JETTY_TYPE_H2D;
    wqe.input.wqeBuffer = preparedWqe;
    wqe.input.size = sizeof(preparedWqe);
    wqe.output.wqeCnt = 1U;
    wqe.output.fixedSize = 32U;
    TaskInfo matrixTask = {};
    matrixTask.stream = stream_;
    matrixTask.sqeNum = 1U;
    ScopeGuard releaseTask([&]() {
        if (matrixTask.type == TS_TASK_TYPE_MEMCPY) {
            TaskUnInitProc(&matrixTask);
        }
    });
    MOCKER(ConvertCpyType).expects(never());
    MOCKER_CPP(&StreamJettyHandler::GetJettyTypeFromTask).expects(never());
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert).expects(never());
    ASSERT_EQ(
        MemcpyAsyncTaskInitV2(
            &matrixTask, reinterpret_cast<void*>(0x30000), 64U, reinterpret_cast<void*>(0x40000), 64U, 64U, 2U,
            RT_MEMCPY_HOST_TO_DEVICE, 0U, &wqe),
        RT_ERROR_NONE);
    EXPECT_EQ(matrixTask.u.memcpyAsyncTaskInfo.size, 32U);
    EXPECT_EQ(matrixTask.u.memcpyAsyncTaskInfo.ubDma.fixedSize, 32U);
    StreamJettyContext* const context =
        device_->GetJettyManager()->GetStreamJettyContext(stream_->Id_(), JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    EXPECT_EQ(context->filledWqeCount, 1U);
    ASSERT_EQ(context->taskWqeRecords.size(), 1U);
    EXPECT_EQ(context->taskWqeRecords.front().first, &matrixTask);
    EXPECT_EQ(context->taskWqeRecords.front().second.wqeCount, 1U);
    EXPECT_EQ(wqe.input.wqeBuffer, preparedWqe);
    EXPECT_EQ(wqe.output.fixedSize, 32U);
}

TEST_F(NpuDriverJettyTest, PreparedMemcpyWqe_2DReusesCrossBoardJetty)
{
    stream_->SetSoftWareSqEnable();
    stream_->SetBindFlag(true);
    ScopeGuard restoreBind([&]() { stream_->SetBindFlag(false); });
    uint8_t buffer[StreamJettyContext::WQE_SIZE] = {};
    PreparedMemcpyWqe wqe = {};
    wqe.copyType = RT_MEMCPY_DIR_D2D_UB;
    wqe.isD2dCross8P = true;
    wqe.jettyType = JettyType::JETTY_TYPE_D2D_CROSS_BOARD;
    wqe.input.wqeBuffer = buffer;
    wqe.input.size = sizeof(buffer);
    wqe.output.wqeCnt = 1U;
    wqe.output.fixedCnt = 1U;
    TaskInfo task = {};
    task.stream = stream_;
    task.sqeNum = 1U;
    ScopeGuard releaseTask([&]() {
        if (task.type == TS_TASK_TYPE_MEMCPY) {
            TaskUnInitProc(&task);
        }
    });
    MOCKER(ConvertCpyType).expects(never());
    MOCKER_CPP(&StreamJettyHandler::ConvertCopyTypeToJettyType).expects(never());
    ASSERT_EQ(
        MemcpyAsyncTaskInitV2(
            &task, reinterpret_cast<void*>(0x30000), 64U, reinterpret_cast<void*>(0x40000), 64U, 64U, 2U,
            RT_MEMCPY_DEVICE_TO_DEVICE, 0U, &wqe),
        RT_ERROR_NONE);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.copyType, RT_MEMCPY_DIR_D2D_UB);
    EXPECT_TRUE(task.u.memcpyAsyncTaskInfo.isD2dCross8P);
    EXPECT_TRUE(task.u.memcpyAsyncTaskInfo.dmaKernelConvertFlag);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.size, 128U);
    StreamJettyContext* const context =
        device_->GetJettyManager()->GetStreamJettyContext(stream_->Id_(), wqe.jettyType);
    ASSERT_NE(context, nullptr);
    ASSERT_EQ(context->taskWqeRecords.size(), 1U);
    EXPECT_EQ(context->taskWqeRecords.front().first, &task);
}

TEST_F(NpuDriverJettyTest, MemcpyAsyncTaskInitV3_AppendsSingleWqeAtBufferBoundary)
{
    stream_->SetSoftWareSqEnable();
    stream_->SetBindFlag(true);
    ScopeGuard restoreBind([&]() { stream_->SetBindFlag(false); });
    StreamJettyContext* const context =
        device_->GetJettyManager()->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    SetupContextWithBuffer(*context);
    context->filledWqeCount = StreamJettyContext::WQE_BUFFER_DEPTH - 1U;
    TaskInfo task = {};
    task.stream = stream_;
    task.sqeNum = GetSqeNumForMemcopyAsync(RT_MEMCPY_HOST_TO_DEVICE, true, UINT32_MAX, UINT32_MAX, stream_);
    ScopeGuard releaseTask([&]() {
        if (task.type == TS_TASK_TYPE_MEMCPY) {
            TaskUnInitProc(&task);
        }
    });
    AsyncWqeOutputPara converted = {};
    converted.wqeCnt = 1U;
    converted.fixedCnt = 1U;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&converted, sizeof(converted)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::HostMemAlloc).expects(never());
    ASSERT_EQ(
        MemcpyAsyncTaskInitV3(
            &task, RT_MEMCPY_HOST_TO_DEVICE, reinterpret_cast<void*>(0x10000), reinterpret_cast<void*>(0x20000),
            256U * 1024U * 1024U, nullptr, nullptr),
        RT_ERROR_NONE);
    EXPECT_EQ(task.sqeNum, 1U);
    EXPECT_TRUE(task.needPostProc);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.size, 256U * 1024U * 1024U);
    EXPECT_EQ(context->filledWqeCount, StreamJettyContext::WQE_BUFFER_DEPTH);
    ASSERT_EQ(context->taskWqeRecords.size(), 1U);
    EXPECT_EQ(context->taskWqeRecords.front().first, &task);
    EXPECT_EQ(context->taskWqeRecords.front().second.wqeCount, 1U);
    EXPECT_EQ(context->taskWqeRecords.front().second.hostWqeBufferFirstPos, StreamJettyContext::WQE_BUFFER_DEPTH - 1U);
}

TEST_F(NpuDriverJettyTest, PreparedMemcpyWqe_BatchUsesShiftedArraysOnce)
{
    stream_->SetSoftWareSqEnable();
    stream_->SetBindFlag(true);
    ScopeGuard restoreBind([&]() { stream_->SetBindFlag(false); });
    uint8_t sources[3U][16U] = {};
    uint8_t destinations[3U][16U] = {};
    void* srcs[] = {sources[0], sources[1], sources[2]};
    void* dsts[] = {destinations[0], destinations[1], destinations[2]};
    uint64_t sizes[] = {16U, 16U, 16U};
    void* originalSrcs[] = {sources[0], sources[1], sources[2]};
    void* originalDsts[] = {destinations[0], destinations[1], destinations[2]};
    const size_t originalSizes[] = {16U, 16U, 16U};
    const MemcpyBatchTaskParamsInput params = {originalDsts, originalSizes, originalSrcs, originalSizes,
                                               3U,           nullptr,       nullptr,      0U};
    AsyncDmaBatchInfo batch = {dsts, srcs, sizes, 2U, 1U, 4U};
    uint8_t preparedWqe[2U * StreamJettyContext::WQE_SIZE] = {};
    PreparedMemcpyWqe wqe = {};
    ASSERT_EQ(FillMemcpyBatchWqeInput(batch, wqe.input), RT_ERROR_NONE);
    wqe.jettyType = JettyType::JETTY_TYPE_H2D;
    wqe.input.wqeBuffer = preparedWqe;
    wqe.input.size = sizeof(preparedWqe);
    wqe.output.wqeCnt = 2U;
    wqe.output.fixedCnt = 1U;
    wqe.output.fixedSize = 8U;
    TaskInfo task = {};
    task.stream = stream_;
    task.sqeNum = 1U;
    ScopeGuard releaseTask([&]() {
        if (task.type == TS_TASK_TYPE_MEMCPY) {
            TaskUnInitProc(&task);
        }
    });
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeConvert).expects(never());
    MOCKER_CPP(&StreamJettyHandler::GetJettyTypeFromTask).expects(never());
    ASSERT_EQ(MemcpyAsyncBatchTaskInit(&task, batch, &params, &wqe), RT_ERROR_NONE);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.size, 1U);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.ubDma.fixedCnt, 1U);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.ubDma.fixedSize, 8U);
    EXPECT_EQ(batch.srcs[0], sources[1] + 4U);
    EXPECT_EQ(batch.dsts[0], destinations[1] + 4U);
    EXPECT_EQ(batch.sizes[0], 12U);
    ASSERT_NE(task.u.memcpyAsyncTaskInfo.batchParams, nullptr);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.batchParams->numBatches, 2U);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.batchParams->sizes[0], 12U);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.batchParams->sizes[1], 8U);
    StreamJettyContext* const context =
        device_->GetJettyManager()->GetStreamJettyContext(stream_->Id_(), JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    EXPECT_EQ(context->filledWqeCount, 2U);
    ASSERT_EQ(context->taskWqeRecords.size(), 1U);
    EXPECT_EQ(context->taskWqeRecords.front().first, &task);
    EXPECT_EQ(context->taskWqeRecords.front().second.wqeCount, 2U);
}

TEST_F(NpuDriverJettyTest, CapturedMemcpy_ConstructsAndReportsAllReservedSqes)
{
    stream_->SetSoftWareSqEnable();
    stream_->SetBindFlag(true);
    ScopeGuard restoreBind([&]() { stream_->SetBindFlag(false); });
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_MEMCPY;
    task.taskSn = 123U;
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    const TaskSqeInfo sqeInfo = {0ULL, 0ULL};
    for (uint32_t count = 1U; count <= SQE_NUM_PER_DAVID_TASK_MAX; ++count) {
        task.sqeNum = static_cast<uint8_t>(count);
        rtDavidSqe_t sqes[SQE_NUM_PER_DAVID_TASK_MAX] = {};
        ConstructDavidSqeForMemcpyAsyncTask(&task, sqes, sqeInfo);
        EXPECT_EQ(GetSendDavidSqeNum(&task), count);
        for (uint32_t i = 0U; i < count; ++i) {
            const auto expectedType = i == 0U ? RT_DAVID_SQE_TYPE_UBDMA : RT_DAVID_SQE_TYPE_PLACE_HOLDER;
            EXPECT_EQ(sqes[i].commonSqe.sqeHeader.type, expectedType);
            EXPECT_EQ(sqes[i].commonSqe.sqeHeader.taskId, task.taskSn);
            EXPECT_EQ(sqes[i].commonSqe.sqeHeader.headUpdate, 0U);
        }
        EXPECT_EQ(task.type, TS_TASK_TYPE_MEMCPY);
    }
}

// StreamJettyHandler::FillNopWqeForWqeBuffer tests (private method)
TEST_F(NpuDriverJettyTest, FillNopWqeForWqeBuffer_NullStream)
{
    StreamJettyContext context;
    rtError_t error = StreamJettyHandler::FillNopWqeForWqeBuffer(nullptr, &context, 28U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForWqeBuffer_NullContext)
{
    rtError_t error = StreamJettyHandler::FillNopWqeForWqeBuffer(stream_, nullptr, 28U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForWqeBuffer_ZeroWqeCount)
{
    StreamJettyContext context;
    context.filledWqeCount = 0;
    rtError_t error = StreamJettyHandler::FillNopWqeForWqeBuffer(stream_, &context, 28U);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForWqeBuffer_EmptyBuffers)
{
    StreamJettyContext context;
    context.filledWqeCount = 10;
    context.capacity = 2048;
    rtError_t error = StreamJettyHandler::FillNopWqeForWqeBuffer(stream_, &context, 28U);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForWqeBuffer_Success)
{
    StreamJettyContext context;
    SetupContextWithBuffer(context);
    context.filledWqeCount = 65U;
    // Check the driver arguments at the dependency boundary.
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .expects(once())
        .with(mockcpp::any(), checkWith(CheckTailNopWqeInput), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(StreamJettyHandler::FillNopWqeForWqeBuffer(stream_, &context, 63U), RT_ERROR_NONE);
    EXPECT_EQ(context.filledWqeCount, 65U);
    GlobalMockObject::verify();
}

// ========== JettyPool extended coverage tests ==========

// Cover CreateJetty query failure path
TEST_F(JettyPoolTest, CreateJetty_QueryFail)
{
    Driver* driver = device_->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaJettyQuery).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaJettyDestroy).expects(once()).will(returnValue(RT_ERROR_NONE));
    JettyInfo info;
    EXPECT_EQ(jettyPool_->CreateJetty(JettyType::JETTY_TYPE_H2D, 2048U, info), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(info.handle, 0ULL);
    EXPECT_EQ(jettyPool_->GetNormalNonReservedJettyCount(), 0U);
    GlobalMockObject::verify();
}

// Cover PreAllocJetty pool exhausted path
TEST_F(JettyPoolTest, PreAllocJetty_PoolExhausted)
{
    for (uint32_t i = 0U; i < JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE; ++i) {
        ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {2048U}), RT_ERROR_NONE);
    }
    const std::vector<uint32_t> depths = {64U, 128U, 256U, 512U, 1024U, 2048U, 4096U, 8192U, 16384U, 32768U};
    constexpr JettyType jettyTypes[] = {
        JettyType::JETTY_TYPE_H2D, JettyType::JETTY_TYPE_D2D_IN_BOARD, JettyType::JETTY_TYPE_D2D_CROSS_BOARD};
    for (const JettyType type : jettyTypes) {
        ASSERT_EQ(jettyPool_->PreAllocJetty(type, depths), RT_ERROR_NONE);
    }
    const size_t before = jettyPool_->h2dJettyPool_.size() + jettyPool_->d2dInBoardJettyPool_.size() +
                          jettyPool_->d2dCrossBoardJettyPool_.size();
    ASSERT_EQ(before, JETTY_POOL_H2D_AND_D2D_MAX_SIZE);
    EXPECT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {64U, 128U}), RT_ERROR_NONE);
    EXPECT_EQ(
        jettyPool_->h2dJettyPool_.size() + jettyPool_->d2dInBoardJettyPool_.size() +
            jettyPool_->d2dCrossBoardJettyPool_.size(),
        before);
    EXPECT_EQ(jettyPool_->GetNormalNonReservedJettyCount(), JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE);
}

// A removed resource cannot be destroyed a second time.
TEST_F(JettyPoolTest, FreeJetty_AlreadyDestroyed)
{
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {4096U}), RT_ERROR_NONE);
    JettyInfo info;
    ASSERT_EQ(jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, 4096U, info), RT_ERROR_NONE);
    uint64_t oldHandle = info.handle;
    ASSERT_EQ(jettyPool_->FreeJetty(info.handle, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    EXPECT_EQ(info.handle, oldHandle);
    EXPECT_EQ(jettyPool_->FreeJetty(oldHandle, JettyType::JETTY_TYPE_H2D), RT_ERROR_INVALID_VALUE);
}

// Cover FindJettyByState BOUND state
TEST_F(JettyPoolTest, FindJettyByState_BoundState)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    ASSERT_EQ(error, RT_ERROR_NONE);

    JettyInfo jettyInfo2;
    error = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, jettyInfo2);
    ASSERT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(jettyInfo2.state, JettyState::BOUND);
}

// Cover FindJettyByHandle in D2D pool
TEST_F(JettyPoolTest, FindJettyByHandle_D2DPool_In_Board)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD, {JETTY_DEPTH_STANDARD});
    ASSERT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(
        JettyType::JETTY_TYPE_D2D_IN_BOARD, JETTY_DEPTH_STANDARD, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(freeInfo->handle, foundInfo);
    EXPECT_TRUE(found);
    EXPECT_NE(foundInfo, nullptr);
}

TEST_F(JettyPoolTest, FindJettyByHandle_D2DPool_Cross_Board)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, {JETTY_DEPTH_STANDARD});
    ASSERT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(
        JettyType::JETTY_TYPE_D2D_CROSS_BOARD, JETTY_DEPTH_STANDARD, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(freeInfo->handle, foundInfo);
    EXPECT_TRUE(found);
    EXPECT_NE(foundInfo, nullptr);
}

// Cover FindJettyByHandle in large jetty pool
TEST_F(JettyPoolTest, FindJettyByHandle_LargePool)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    JettyInfo jettyInfo;
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {4096U}), RT_ERROR_NONE);
    rtError_t error = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, 4096U, jettyInfo);
    ASSERT_EQ(error, RT_ERROR_NONE);

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(jettyInfo.handle, foundInfo);
    EXPECT_TRUE(found);
    EXPECT_NE(foundInfo, nullptr);
}

// Cover Clear with all pools having jets
TEST_F(JettyPoolTest, Clear_AllPools)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    // Add jets to all pools
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD}), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD, {JETTY_DEPTH_STANDARD}), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, {JETTY_DEPTH_STANDARD}), RT_ERROR_NONE);
    JettyInfo largeInfo;
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {4096U}), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, 4096U, largeInfo), RT_ERROR_NONE);

    jettyPool_->Clear();

    JettyInfo* foundInfo = nullptr;
    EXPECT_FALSE(jettyPool_->FindJettyByHandle(0, foundInfo));
    EXPECT_FALSE(jettyPool_->FindJettyByHandle(largeInfo.handle, foundInfo));
}

// ========== JettyManager extended coverage tests ==========

TEST_F(NpuDriverJettyTest, PreAllocJetty_H2DPoolStopsAtOrdinaryAndReservedQuota)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyPool pool(0);
    constexpr auto type = JettyType::JETTY_TYPE_H2D;
    JettyInfo info = {};
    for (uint32_t i = 0U; i < JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE + 1U; ++i) {
        ASSERT_EQ(pool.PreAllocJetty(type, {JETTY_DEPTH_STANDARD}), RT_ERROR_NONE);
        ASSERT_EQ(pool.AllocJetty(type, JETTY_DEPTH_STANDARD, info), RT_ERROR_NONE);
    }
    EXPECT_EQ(pool.PreAllocJetty(type, {JETTY_DEPTH_STANDARD}), RT_ERROR_NONE);
    EXPECT_EQ(pool.AllocJetty(type, JETTY_DEPTH_STANDARD, info), RT_ERROR_JETTY_POOL_NO_RESOURCES);
}

// Context lookup reuses the stream's existing context without allocating Jettys.
TEST_F(NpuDriverJettyTest, GetOrCreateStreamJettyContext_ReusesExisting)
{
    StreamJettyContext* first = nullptr;
    StreamJettyContext* second = nullptr;
    ASSERT_EQ(
        StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, first), RT_ERROR_NONE);
    ASSERT_EQ(
        StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, second), RT_ERROR_NONE);
    EXPECT_EQ(first, second);
    ASSERT_NE(first, nullptr);
    EXPECT_TRUE(first->jettyHandleList.empty());
}

// Cover BindJettyForStream with large depth context
TEST_F(NpuDriverJettyTest, BindJettyForStream_LargeDepth_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext* context = nullptr;
    rtError_t ctxError = StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    ASSERT_EQ(ctxError, RT_ERROR_NONE);
    ASSERT_NE(context, nullptr);

    context->capacity = 4096;
    context->filledWqeCount = 100;

    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// Cover BindJettyForStream already bound
TEST_F(NpuDriverJettyTest, BindJettyForStream_AlreadyBound)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());

    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    StreamJettyContext* context = nullptr;
    StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    ASSERT_NE(context, nullptr);

    JettyManager* mgr = stream_->Device_()->GetJettyManager();

    // First bind
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t error1 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(error1, RT_ERROR_NONE);

    // Second bind - should return success without action
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t error2 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error2, RT_ERROR_NONE);
}

// Cover UnbindJettyForStream success path
TEST_F(NpuDriverJettyTest, UnbindJettyForStream_Success)
{
    int32_t streamId = 0;
    JettyManager* mgr = SetupAndBindJettyForStream(stream_, streamId);
    ASSERT_NE(mgr, nullptr);
    auto& entry = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D)->jettyHandleList.front();
    const uint64_t handle = entry.second;
    rtError_t error = mgr->UnbindJettyForStream(streamId, JettyType::JETTY_TYPE_H2D, entry);
    ASSERT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(entry.second, 0ULL);
    JettyInfo info;
    ASSERT_EQ(mgr->GetJettyInfoByHandle(handle, info), RT_ERROR_NONE);
    EXPECT_EQ(info.state, JettyState::FREE);
}

// Cover UnbindJettyForStream large depth
TEST_F(NpuDriverJettyTest, UnbindJettyForStream_LargeDepth_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext* context = nullptr;
    rtError_t ctxError = StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    ASSERT_EQ(ctxError, RT_ERROR_NONE);

    context->capacity = 4096;
    context->filledWqeCount = 100;

    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());

    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);

    rtError_t error = mgr->UnbindJettyForStream(
        streamId, JettyType::JETTY_TYPE_H2D,
        mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D)->jettyHandleList.front());
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// An already cleared handle requires no pool operation.
TEST_F(NpuDriverJettyTest, UnbindJettyForStream_ZeroHandleIsNoOp)
{
    JettyManager* const mgr = stream_->Device_()->GetJettyManager();
    std::pair<uint32_t, uint64_t> jettyHandleInfo{64U, 0ULL};
    MOCKER_CPP(&JettyPool::FreeJettyLazy).expects(never());
    EXPECT_EQ(mgr->UnbindJettyForStream(99999, JettyType::JETTY_TYPE_H2D, jettyHandleInfo), RT_ERROR_NONE);
    EXPECT_EQ(jettyHandleInfo.first, 64U);
    EXPECT_EQ(jettyHandleInfo.second, 0ULL);
}

TEST_F(NpuDriverJettyTest, FreeJettyByHandle_Success)
{
    int32_t streamId = 0;
    JettyManager* mgr = SetupAndBindJettyForStream(stream_, streamId);
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    uint64_t savedHandle = ctx->jettyHandleList.front().second;
    ASSERT_NE(savedHandle, 0ULL);

    rtError_t unbindError = mgr->UnbindJettyForStream(
        streamId, JettyType::JETTY_TYPE_H2D,
        mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D)->jettyHandleList.front());
    EXPECT_EQ(unbindError, RT_ERROR_NONE);

    const uint64_t expectedHandle = savedHandle;
    rtError_t error = mgr->FreeJettyByHandle(savedHandle, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(savedHandle, expectedHandle);
    JettyInfo info = {};
    EXPECT_EQ(mgr->GetJettyInfoByHandle(expectedHandle, info), RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, FreeJettyByHandle_InvalidHandle)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    uint64_t handle = 99999ULL;
    rtError_t error = mgr->FreeJettyByHandle(handle, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
    EXPECT_EQ(handle, 99999ULL);
}

TEST_F(NpuDriverJettyTest, GetJettyInfoByHandle_Success)
{
    int32_t streamId = 0;
    JettyManager* mgr = SetupAndBindJettyForStream(stream_, streamId);
    JettyInfo jettyInfo;
    rtError_t error =
        mgr->GetJettyInfoByHandle(GetBoundJettyHandleForTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(jettyInfo.handle, 0ULL);
}

TEST_F(NpuDriverJettyTest, GetJettyInfoByHandle_NotFound)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    JettyInfo jettyInfo;
    rtError_t error = mgr->GetJettyInfoByHandle(99999ULL, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, StreamJettyContext_ReleaseBuffers_NullDriver)
{
    StreamJettyContext context;
    context.ReleaseBuffers(nullptr);
    EXPECT_EQ(context.wqeBuffers.size(), 0U);
}

TEST_F(NpuDriverJettyTest, StreamJettyContext_ReleaseBuffers)
{
    StreamJettyContext context;
    context.ReleaseBuffers(stream_->Device_()->Driver_());
    EXPECT_EQ(context.wqeBuffers.size(), 0U);
}

// ========== HandleUbDmaTask/End extended coverage ==========

TEST_F(NpuDriverJettyTest, HandleUbDmaTask_InvalidCopyType)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    Runtime::Instance()->SetConnectUbFlag(true);

    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA; // Not UB type for H2D/D2H

    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::HandleUbDmaTask(&taskInfo, JettyType::JETTY_TYPE_H2D, &input, &output);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Runtime::Instance()->SetConnectUbFlag(false);
}

// ========== FillWqeToDevice extended coverage ==========

TEST_F(NpuDriverJettyTest, FillWqeToDevice_LargeAndSmallSegments)
{
    recordedWqeFills.clear();
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeFill)
        .stubs()
        .will(invoke(RecordWqeFillForTest));
    StreamJettyContext context;
    for (uint32_t i = 0U; i < 3U; ++i) {
        SetupContextWithBuffer(context);
    }
    context.filledWqeCount = 4225U;
    context.jettyHandleList = {{4096U, 1ULL}, {128U, 2ULL}, {64U, 3ULL}};
    ASSERT_EQ(StreamJettyHandler::FillWqeToDevice(stream_, &context), RT_ERROR_NONE);
    ASSERT_EQ(recordedWqeFills.size(), 4U);
    const uint64_t handles[] = {1ULL, 1ULL, 2ULL, 3ULL};
    const uint32_t offsets[] = {0U, 131072U, 0U, 0U};
    const uint32_t sizes[] = {131072U, 131072U, 8192U, 4096U};
    uint8_t* sources[] = {
        context.wqeBuffers[0].get(), context.wqeBuffers[1].get(), context.wqeBuffers[2].get(),
        context.wqeBuffers[2].get() + 128U * 64U};
    for (size_t i = 0U; i < recordedWqeFills.size(); ++i) {
        EXPECT_EQ(recordedWqeFills[i].jettyHandle.handle, handles[i]);
        EXPECT_EQ(recordedWqeFills[i].offset, offsets[i]);
        EXPECT_EQ(recordedWqeFills[i].size, sizes[i]);
        EXPECT_EQ(recordedWqeFills[i].srcWqe, sources[i]);
    }
}

// ========== UpdateUbdmaSqeWithJettyInfo extended coverage ==========

TEST_F(NpuDriverJettyTest, UpdateUbdmaSqeWithJettyInfo_Success)
{
    StreamJettyContext context;

    // A valid stream with no recorded tasks requires no SQE update.
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_TRUE(context.taskWqeRecords.empty());
}

TEST_F(NpuDriverJettyTest, UpdateUbdmaSqeWithJettyInfo_NullStream)
{
    StreamJettyContext context;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(nullptr, &context);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// ========== NpuDriver Standard SOC extended coverage ==========

TEST_F(NpuDriverJettyTest, AsyncDmaJettyCreate_InvalidDepth)
{
    MOCKER(halAsyncDmaJettyCreate).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    uint64_t handle = 0;
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaJettyCreate(0, 1, 0, TRS_ASYNC_JETTY_HOST_DEVICE, &handle);
    EXPECT_EQ(error, RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(handle, 0ULL);
    GlobalMockObject::verify();
}

// ========== Additional coverage for jetty_pool.cc ==========

TEST_F(NpuDriverJettyTest, JettyPool_CreateJetty_H2D_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyPool pool(0);
    JettyInfo jettyInfo;
    rtError_t error = pool.CreateJetty(JettyType::JETTY_TYPE_H2D, 2048, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(jettyInfo.type, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(jettyInfo.depth, 2048U);
    EXPECT_EQ(jettyInfo.state, JettyState::FREE);
}

TEST_F(NpuDriverJettyTest, PreAllocJetty_CreatesDespiteExistingFreeResource)
{
    JettyPool pool(0);
    ASSERT_EQ(pool.PreAllocJetty(JettyType::JETTY_TYPE_H2D, {64U}), RT_ERROR_NONE);
    JettyInfo first;
    ASSERT_EQ(pool.AllocJetty(JettyType::JETTY_TYPE_H2D, 64U, first), RT_ERROR_NONE);
    ASSERT_EQ(pool.FreeJettyLazy(first.handle), RT_ERROR_NONE);
    ASSERT_EQ(pool.PreAllocJetty(JettyType::JETTY_TYPE_H2D, {64U}), RT_ERROR_NONE);
    EXPECT_EQ(pool.GetNormalNonReservedJettyCount(), 2U);
    JettyInfo rebound;
    JettyInfo second;
    ASSERT_EQ(pool.AllocJetty(JettyType::JETTY_TYPE_H2D, 64U, rebound), RT_ERROR_NONE);
    ASSERT_EQ(pool.AllocJetty(JettyType::JETTY_TYPE_H2D, 64U, second), RT_ERROR_NONE);
    EXPECT_EQ(rebound.handle, first.handle);
    EXPECT_NE(second.handle, first.handle);
}

// ========== Additional coverage for jetty_manager.cc ==========

TEST_F(NpuDriverJettyTest, JettyManager_ReserveJetty_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyManager mgr(0U);
    rtError_t error = mgr.PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, JettyManager_BindJettyForStream_NoContext)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyManager mgr(0U);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t error = mgr.BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// ========== Additional coverage for stream_jetty_handler.cc ==========

TEST_F(NpuDriverJettyTest, Handler_GetDriverAndDeviceId_Success)
{
    Driver* driver = nullptr;
    uint32_t deviceId = 0;
    rtError_t error = StreamJettyHandler::GetDriverAndDeviceId(stream_, driver, deviceId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(driver, nullptr);
}

TEST_F(NpuDriverJettyTest, Handler_GetDriverAndDeviceId_NullStream)
{
    Driver* driver = nullptr;
    uint32_t deviceId = 0;
    rtError_t error = StreamJettyHandler::GetDriverAndDeviceId(nullptr, driver, deviceId);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, Handler_HandleUbDmaTask_H2D_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    Runtime::Instance()->SetConnectUbFlag(true);
    StreamJettyContext context;
    TaskInfo firstTask = {};
    rtError_t error = SetupAndRunH2DTask(stream_, context, firstTask);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.id = 2;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.src = RtValueToPtr<void*>(0x30000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = RtValueToPtr<void*>(0x40000);
    taskInfo.u.memcpyAsyncTaskInfo.size = 1024;
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error2 = StreamJettyHandler::HandleUbDmaTask(&taskInfo, JettyType::JETTY_TYPE_H2D, &input, &output);
    EXPECT_EQ(error2, RT_ERROR_NONE);

    Runtime::Instance()->SetConnectUbFlag(false);
}

// ========== Additional coverage for npu_driver_standard_soc.cc ==========

TEST_F(NpuDriverJettyTest, Driver_AsyncDmaJettyQuery_Success)
{
    uint64_t handle = 0;
    stream_->Device_()->Driver_()->AsyncDmaJettyCreate(0, 1, 2048, TRS_ASYNC_JETTY_HOST_DEVICE, &handle);

    uint32_t dieId = 0, functionId = 0, jettyId = 0;
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaJettyQuery(0, handle, dieId, functionId, jettyId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, Driver_AsyncDmaWqeConvert_NOP)
{
    AsyncWqeInputPara input = {};
    input.wqeType = DRV_ASYNC_DMA_TYPE_NOP;
    input.wqeBuffer = reinterpret_cast<uint8_t*>(0x10000);
    input.size = 64;
    input.nop.nopCnt = 5;

    AsyncWqeOutputPara output = {};
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaWqeConvert(0, &input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
TEST_F(NpuDriverJettyTest, Handler_IsUbDmaCopyType_NonUB)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    bool result = StreamJettyHandler::IsUbDmaCopyType(RT_MEMCPY_DIR_D2D_SDMA);
    EXPECT_FALSE(result);
    Runtime::Instance()->SetConnectUbFlag(false);
}

// ========== Additional coverage for FillNopWqeForWqeBuffer ==========

TEST_F(NpuDriverJettyTest, Handler_FillNopWqeForWqeBuffer_ValidContext)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext context;
    context.filledWqeCount = 0;

    rtError_t error = StreamJettyHandler::FillNopWqeForWqeBuffer(stream_, &context, 28U);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, Context_ExpandCapacity_Success)
{
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::HostMemAlloc)
        .stubs()
        .will(invoke(StubHostMemAlloc_Success));
    StreamJettyContext context;
    ASSERT_EQ(context.ExpandCapacity(stream_->Device_()->Driver_()), RT_ERROR_NONE);
    EXPECT_EQ(context.capacity, StreamJettyContext::WQE_BUFFER_DEPTH);
    EXPECT_EQ(context.filledWqeCount, 0U);
    ASSERT_EQ(context.wqeBuffers.size(), 1U);
    ASSERT_NE(context.wqeBuffers[0], nullptr);
    EXPECT_EQ(context.wqeBuffers[0][0], 0U);
    context.ReleaseBuffers(stream_->Device_()->Driver_());
    EXPECT_TRUE(context.wqeBuffers.empty());
}

TEST_F(NpuDriverJettyTest, Context_ExpandCapacity_ExceedsMaxDepth)
{
    StreamJettyContext context;
    context.capacity = StreamJettyContext::JETTY_DEPTH_MAX;
    rtError_t error = context.ExpandCapacity(stream_->Device_()->Driver_());
    EXPECT_EQ(error, RT_ERROR_JETTY_LIMIT);
}
// ========== Additional coverage for JettyManager functions ==========

TEST_F(NpuDriverJettyTest, JettyManager_AllocJettyWithRetry_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyManager mgr(0U);
    mgr.PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});

    JettyInfo jettyInfo2;
    rtError_t error = mgr.AllocJettyWithRetry(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, 0, nullptr, jettyInfo2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, JettyManager_BindJettyForStream_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER(halMemAlloc).stubs().will(invoke(StubHalMemAlloc));
    MOCKER(halMemFree).stubs().will(invoke(StubHalMemFree));

    JettyManager mgr(0U);
    StreamJettyContext* ctx = mgr.GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ASSERT_TRUE(ctx->jettyHandleList.empty());

    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(&mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    rtError_t error = mgr.BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, JettyManager_DestroyStreamJettyContext_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER(halMemAlloc).stubs().will(invoke(StubHalMemAlloc));
    MOCKER(halMemFree).stubs().will(invoke(StubHalMemFree));

    JettyManager mgr(0U);
    mgr.GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);

    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    mgr.DeleteStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);

    StreamJettyContext* ctx = mgr.GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(ctx, nullptr);
}

static rtError_t StubCreateAsyncDmaWqeSuccess(
    Driver* drv, uint32_t devId, const AsyncDmaWqeInputInfo& input, AsyncDmaWqeOutputInfo* output, bool isUbMode,
    bool isSqeUpdate)
{
    if (output != nullptr) {
        output->dieId = 1;
        output->functionId = 10;
        output->jettyId = 12;
        output->wqeLen = 0;
        output->pi = 1;
    }
    return RT_ERROR_NONE;
}

static rtError_t StubMemConvertAddrSuccess(
    Driver* drv, uint64_t src, uint64_t dst, uint64_t len, struct DMA_ADDR* dmaAddr)
{
    if (dmaAddr != nullptr) {
        dmaAddr->fixed_size = static_cast<unsigned int>(len);
    }
    return RT_ERROR_NONE;
}

TEST_F(NpuDriverJettyTest, ConvertAsyncDma_SoftwareSqUb_Success)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeFill)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    stream_->SetSoftWareSqEnable();
    uint8_t* sqBuf = reinterpret_cast<uint8_t*>(malloc(sizeof(rtDavidSqe_t) * 4));
    stream_->SetSqBaseAddr(reinterpret_cast<uint64_t>(sqBuf));

    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.u.memcpyAsyncTaskInfo.src = reinterpret_cast<void*>(0x10000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = reinterpret_cast<void*>(0x20000);
    taskInfo.u.memcpyAsyncTaskInfo.size = 1024;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;

    rtError_t error = ConvertAsyncDma(&taskInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(sqBuf);
}

TEST_F(NpuDriverJettyTest, ConvertAsyncDmaForTaskUpdate_SoftwareSqUb_NonPersistent_Success)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());

    stream_->SetSoftWareSqEnable();
    uint8_t* sqBuf = reinterpret_cast<uint8_t*>(malloc(sizeof(rtDavidSqe_t) * 4));
    stream_->SetSqBaseAddr(reinterpret_cast<uint64_t>(sqBuf));
    stream_->flags_ = RT_STREAM_DEFAULT;

    Stream* updateStream = new Stream(device_, 0);
    updateStream->SetSoftWareSqEnable();
    uint8_t* updateSqBuf = reinterpret_cast<uint8_t*>(malloc(sizeof(rtDavidSqe_t) * 4));
    updateStream->SetSqBaseAddr(reinterpret_cast<uint64_t>(updateSqBuf));

    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::CreateAsyncDmaWqe)
        .stubs()
        .will(invoke(StubCreateAsyncDmaWqeSuccess));

    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.u.memcpyAsyncTaskInfo.src = reinterpret_cast<void*>(0x10000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = reinterpret_cast<void*>(0x20000);
    taskInfo.u.memcpyAsyncTaskInfo.size = 1024;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;

    TaskInfo updateTaskInfo = {};
    updateTaskInfo.stream = updateStream;
    updateTaskInfo.pos = 0;

    rtError_t error = ConvertAsyncDmaForTaskUpdate(&taskInfo, &updateTaskInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(updateSqBuf);
    delete updateStream;
    free(sqBuf);
}

TEST_F(NpuDriverJettyTest, ConvertAsyncDmaForTaskUpdate_SoftwareSqUb_Persistent_Success)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeFill)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    stream_->SetSoftWareSqEnable();
    uint8_t* sqBuf = reinterpret_cast<uint8_t*>(malloc(sizeof(rtDavidSqe_t) * 4));
    stream_->SetSqBaseAddr(reinterpret_cast<uint64_t>(sqBuf));
    stream_->flags_ = RT_STREAM_PERSISTENT;

    Stream* updateStream = new Stream(device_, 0);
    updateStream->SetSoftWareSqEnable();
    uint8_t* updateSqBuf = reinterpret_cast<uint8_t*>(malloc(sizeof(rtDavidSqe_t) * 4));
    updateStream->SetSqBaseAddr(reinterpret_cast<uint64_t>(updateSqBuf));

    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.u.memcpyAsyncTaskInfo.src = reinterpret_cast<void*>(0x10000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = reinterpret_cast<void*>(0x20000);
    taskInfo.u.memcpyAsyncTaskInfo.size = 1024;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;

    TaskInfo updateTaskInfo = {};
    updateTaskInfo.stream = updateStream;
    updateTaskInfo.pos = 0;

    rtError_t error = ConvertAsyncDmaForTaskUpdate(&taskInfo, &updateTaskInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(updateSqBuf);
    delete updateStream;
    free(sqBuf);
}

TEST_F(NpuDriverJettyTest, ConvertAsyncDmaForTaskUpdate_SoftwareSqPcie_Success)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());
    Runtime::Instance()->SetConnectUbFlag(false);

    Stream* updateStream = new Stream(device_, 0);
    updateStream->SetSoftWareSqEnable();
    uint8_t* updateSqBuf = reinterpret_cast<uint8_t*>(malloc(sizeof(rtDavidSqe_t) * 4));
    updateStream->SetSqBaseAddr(reinterpret_cast<uint64_t>(updateSqBuf));

    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemConvertAddr)
        .stubs()
        .will(invoke(StubMemConvertAddrSuccess));

    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.u.memcpyAsyncTaskInfo.src = reinterpret_cast<void*>(0x10000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = reinterpret_cast<void*>(0x20000);
    taskInfo.u.memcpyAsyncTaskInfo.size = 1024;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;

    TaskInfo updateTaskInfo = {};
    updateTaskInfo.stream = updateStream;
    updateTaskInfo.pos = 0;

    rtError_t error = ConvertAsyncDmaForTaskUpdate(&taskInfo, &updateTaskInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(
        taskInfo.u.memcpyAsyncTaskInfo.size, static_cast<uint64_t>(taskInfo.u.memcpyAsyncTaskInfo.dmaAddr.fixed_size));

    Runtime::Instance()->SetConnectUbFlag(true);
    free(updateSqBuf);
    delete updateStream;
}

static rtError_t StubHandleUbDmaTaskFixedCntOne(
    TaskInfo* task, JettyType jettyType, AsyncWqeInputPara* input, AsyncWqeOutputPara* output)
{
    (void)task;
    (void)jettyType;
    (void)input;
    if (output != nullptr) {
        output->fixedCnt = 1U;
        output->fixedSize = 0U;
    }
    return RT_ERROR_NONE;
}

TEST_F(NpuDriverJettyTest, ConvertAsyncDma2D_SoftwareSq_FixedCntOne)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    Runtime::Instance()->SetConnectUbFlag(true);
    stream_->SetSoftWareSqEnable();

    MOCKER_CPP(&StreamJettyHandler::HandleUbDmaTask).stubs().will(invoke(StubHandleUbDmaTaskFixedCntOne));

    const uint64_t width = 256U;
    const uint64_t height = 128U;
    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;

    rtError_t error = ConvertAsyncDma2D(
        &taskInfo, reinterpret_cast<void*>(0x20000), width, reinterpret_cast<void*>(0x10000), width, width, height, 0U);

    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.size, width * height);
    EXPECT_EQ(taskInfo.u.memcpyAsyncTaskInfo.ubDma.fixedSize, width * height);

    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(CaptureModelJettyTest, UpdateEndGraphTask_TaskTypeMismatch)
{
    Context* currentCtx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(currentCtx, nullptr);
    Stream* exeStream = new Stream(device_, 0);
    Notify ntf(0, 0);

    CaptureSession* captureSession = GetCaptureSession(currentCtx);
    ASSERT_NE(captureSession, nullptr);
    rtError_t error = captureSession->UpdateEndGraphTask(stream_, exeStream, &ntf);
    EXPECT_EQ(error, RT_ERROR_STREAM_CAPTURED);

    delete exeStream;
}

TEST_F(CaptureModelJettyTest, ReleaseJetty_DestroyFailureRetainsContext)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);

    StreamJettyContext* const context = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    const uint64_t handle = context->jettyHandleList.front().second;
    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D), context);
    EXPECT_EQ(context->jettyHandleList.front().second, handle);
    EXPECT_FALSE(context->wqeBuffers.empty());
}

TEST_F(CaptureModelJettyTest, ReleaseAllJetty_WithFailures)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    Runtime::Instance()->SetConnectUbFlag(true);
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);

    rtError_t error = captureModel_->ReleaseAllJetty();
    EXPECT_NE(error, RT_ERROR_NONE);
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(NpuDriverJettyTest, PreAllocJetty_ReturnsCreateError)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    JettyManager mgr(0);
    EXPECT_EQ(mgr.PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD}), RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, CreateJetty_QueryFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyQuery)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    JettyPool pool(0);
    JettyInfo info;
    rtError_t error = pool.CreateJetty(JettyType::JETTY_TYPE_H2D, 2048, info);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, ReleaseJetty_DestroyFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    JettyPool pool(0);
    pool.PreAllocJetty(JettyType::JETTY_TYPE_H2D, {JETTY_DEPTH_STANDARD});
    JettyInfo* info = nullptr;
    pool.FindJettyByState(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, JettyState::FREE, info);
    ASSERT_NE(info, nullptr);
    rtError_t error = pool.FreeJetty(info->handle, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FreeJetty_LargeDepth_DestroyFailPreservesResource)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyPool pool(0);
    ASSERT_EQ(pool.PreAllocJetty(JettyType::JETTY_TYPE_H2D, {4096U}), RT_ERROR_NONE);
    JettyInfo info;
    ASSERT_EQ(pool.AllocJetty(JettyType::JETTY_TYPE_H2D, 4096U, info), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(pool.FreeJetty(info.handle, JettyType::JETTY_TYPE_H2D), RT_ERROR_INVALID_VALUE);
    JettyInfo retained;
    ASSERT_EQ(pool.GetJettyInfoByHandle(info.handle, retained), RT_ERROR_NONE);
    EXPECT_EQ(retained.handle, info.handle);
    EXPECT_EQ(retained.state, JettyState::BOUND);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForWqeBuffer_ConvertFail)
{
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    StreamJettyContext context;
    SetupContextWithBuffer(context);
    context.filledWqeCount = 65U;
    EXPECT_EQ(StreamJettyHandler::FillNopWqeForWqeBuffer(stream_, &context, 63U), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(context.filledWqeCount, 65U);
}

TEST_F(NpuDriverJettyTest, PrepareJettyOnModelEnd_OrchestrateFail)
{
    JettyManager* manager = stream_->Device_()->GetJettyManager();
    StreamJettyContext* context = manager->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    SetupContextWithBuffer(*context);
    context->filledWqeCount = 100U;
    using OrchestrateFunc = rtError_t (StreamJettyContext::*)(std::vector<uint32_t>&);
    MOCKER_CPP(static_cast<OrchestrateFunc>(&StreamJettyContext::OrchestrateJetty))
        .stubs()
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    EXPECT_EQ(
        StreamJettyHandler::PrepareJettyOnModelEnd(stream_, JettyType::JETTY_TYPE_H2D), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_TRUE(context->jettyHandleList.empty());
}

TEST_F(NpuDriverJettyTest, CreateAndAppendWqe_GrowBufferFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::HostMemAlloc)
        .stubs()
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION));

    StreamJettyContext context;
    context.capacity = StreamJettyContext::JETTY_DEPTH_MAX;
    context.filledWqeCount = StreamJettyContext::JETTY_DEPTH_MAX;

    TaskInfo taskInfo = {};
    taskInfo.stream = stream_;
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
    EXPECT_EQ(error, RT_ERROR_JETTY_LIMIT);
    EXPECT_TRUE(context.taskWqeRecords.empty());
}

TEST_F(NpuDriverJettyTest, FillWqeToDevice_AsyncDmaWqeFillFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeFill)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    StreamJettyContext context;
    SetupContextWithBuffer(context);
    context.filledWqeCount = 100;
    context.jettyHandleList.emplace_back(128U, 1ULL);

    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, &context);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, ReleaseBuffers_HostMemFreeFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::HostMemFree)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE))
        .then(invoke(StubHostMemFree_Success));

    StreamJettyContext context;
    SetupContextWithBuffer(context);
    uint8_t* const hostBuffer = context.wqeBuffers.front().get();
    context.ReleaseBuffers(stream_->Device_()->Driver_());
    EXPECT_TRUE(context.wqeBuffers.empty());
    EXPECT_EQ(context.capacity, 0U);
    EXPECT_EQ(context.filledWqeCount, 0U);
    delete[] hostBuffer;
}

TEST_F(NpuDriverJettyTest, JettyPool_AllocJetty_EmptyPool)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyPool pool(0);
    JettyInfo info;
    rtError_t error = pool.AllocJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, info);
    EXPECT_EQ(error, RT_ERROR_JETTY_POOL_NO_RESOURCES);
    EXPECT_EQ(info.handle, 0ULL);
    EXPECT_EQ(pool.GetNormalNonReservedJettyCount(), 0U);
}

TEST_F(CaptureModelJettyTest, CheckJettyResourcesForCaptureModel_CountsBoundAndFreeResourcesAcrossStreams)
{
    Stream secondStream(device_, 0U);
    // These streams isolate resource bookkeeping and do not allocate hardware IDs.
    const int32_t originalStreamId = secondStream.Id_();
    secondStream.streamId_ = 1;
    captureModel_->ModelPushFrontStream(stream_);
    captureModel_->ModelPushFrontStream(&secondStream);
    ScopeGuard removeStream([&]() {
        captureModel_->ModelRemoveStream(&secondStream);
        secondStream.streamId_ = originalStreamId;
    });
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 1U, {64U});
    SetupJettyContext(&secondStream, JettyType::JETTY_TYPE_H2D, 1U, {64U});
    JettyManager* const manager = device_->GetJettyManager();
    ASSERT_EQ(manager->BindJettyForStream(stream_->Id_(), nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);

    EXPECT_EQ(manager->CheckJettyResourcesForCaptureModel(captureModel_), RT_ERROR_NONE);
    EXPECT_EQ(manager->jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_H2D, 64U), 2U);
    JettyInfo info;
    ASSERT_EQ(
        manager->GetJettyInfoByHandle(
            GetBoundJettyHandleForTest(manager, stream_->Id_(), JettyType::JETTY_TYPE_H2D), info),
        RT_ERROR_NONE);
    EXPECT_EQ(info.state, JettyState::BOUND);
}

TEST_F(CaptureModelJettyTest, CheckJettyResourcesForCaptureModel_DifferentDirectionCannotSatisfyDemand)
{
    Stream secondStream(device_, 0U);
    const int32_t originalStreamId = secondStream.Id_();
    secondStream.streamId_ = 1;
    captureModel_->ModelPushFrontStream(stream_);
    captureModel_->ModelPushFrontStream(&secondStream);
    ScopeGuard removeStream([&]() {
        captureModel_->ModelRemoveStream(&secondStream);
        secondStream.streamId_ = originalStreamId;
    });
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 1U, {64U});
    JettyManager* const manager = device_->GetJettyManager();
    StreamJettyContext* const secondContext =
        manager->GetOrCreateStreamJettyContext(&secondStream, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(secondContext, nullptr);
    secondContext->filledWqeCount = 65U;
    secondContext->jettyHandleList.emplace_back(64U, 0ULL);
    secondContext->jettyHandleList.emplace_back(64U, 0ULL);
    ASSERT_EQ(manager->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD, {64U}), RT_ERROR_NONE);

    EXPECT_EQ(manager->CheckJettyResourcesForCaptureModel(captureModel_), RT_ERROR_JETTY_POOL_NO_RESOURCES);
    EXPECT_EQ(manager->jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_H2D, 64U), 1U);
    ASSERT_EQ(manager->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {64U, 64U}), RT_ERROR_NONE);
    EXPECT_EQ(manager->CheckJettyResourcesForCaptureModel(captureModel_), RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RefreshModelJettyInfoList_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, {128U});
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 200, {256U});
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 200, {256U});

    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);

    StreamJettyContext* h2dCtx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    StreamJettyContext* d2dInBoardCtx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    StreamJettyContext* d2dCrossBoardCtx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_NE(h2dCtx, nullptr);
    ASSERT_NE(d2dInBoardCtx, nullptr);
    ASSERT_NE(d2dCrossBoardCtx, nullptr);
    rtError_t error = StreamJettyHandler::RefreshModelJettyInfoList(captureModel_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ASSERT_EQ(captureModel_->GetJettyInfo().size(), 3U);
    uint32_t totalNopCount = 0U;
    for (const UbAsyncJettyInfo& info : captureModel_->GetJettyInfo()) {
        EXPECT_LE(info.piValue, 63U);
        totalNopCount += info.piValue;
    }
    EXPECT_EQ(totalNopCount, 140U);
}

TEST_F(StreamJettyHandlerIntegrationTest, BindJetty_FailureRollback)
{
    JettyManager* jettyMgr = device_->GetJettyManager();
    ASSERT_NE(jettyMgr, nullptr);
    StreamJettyContext* jettyCtx = jettyMgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(jettyCtx, nullptr);
    SetupContextWithBuffer(*jettyCtx);
    jettyCtx->filledWqeCount = 10;
    ASSERT_EQ(PrepareJettyPlanForTest(jettyMgr, jettyCtx, {64U}), RT_ERROR_NONE);

    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeFill)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error = StreamJettyHandler::BindJetty(stream_, JettyType::JETTY_TYPE_H2D, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    StreamJettyContext* ctxAfter =
        jettyMgr->GetStreamJettyContext(static_cast<int32_t>(stream_->Id_()), JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctxAfter, nullptr);
    EXPECT_EQ(ctxAfter->jettyHandleList.front().second, 0U);
}

TEST_F(StreamJettyHandlerIntegrationTest, BindJetty_InsufficientReservedSqesRollsBack)
{
    JettyManager* const manager = device_->GetJettyManager();
    StreamJettyContext* const context = manager->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    SetupContextWithBuffer(*context);
    SetupContextWithBuffer(*context);
    context->filledWqeCount = 2945U;
    ASSERT_EQ(PrepareJettyPlanForTest(manager, context, {2048U, 512U, 256U, 128U, 64U}), RT_ERROR_NONE);
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_MEMCPY;
    task.sqeNum = 2U;
    TaskWqeRecord record;
    record.hostWqeBufferFirstPos = 2815U;
    record.wqeCount = 130U;
    context->taskWqeRecords.emplace_back(&task, record);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::AsyncDmaWqeFill).expects(never());

    EXPECT_EQ(StreamJettyHandler::BindJetty(stream_, JettyType::JETTY_TYPE_H2D, nullptr), RT_ERROR_INVALID_VALUE);

    const std::vector<TaskJettySlice>& slices = context->taskWqeRecords.front().second.jettySlices;
    ASSERT_EQ(slices.size(), 3U);
    EXPECT_EQ(slices[0].wqeCount, 1U);
    EXPECT_EQ(slices[1].wqeCount, 128U);
    EXPECT_EQ(slices[2].wqeCount, 1U);
    for (const auto& entry : context->jettyHandleList) {
        EXPECT_EQ(entry.second, 0ULL);
    }
    for (const TaskJettySlice& slice : slices) {
        JettyInfo info;
        ASSERT_EQ(manager->GetJettyInfoByHandle(slice.jettyHandle, info), RT_ERROR_NONE);
        EXPECT_EQ(info.state, JettyState::FREE);
    }
    EXPECT_EQ(task.type, TS_TASK_TYPE_MEMCPY);
    EXPECT_EQ(task.sqeNum, 2U);
}

TEST_F(StreamJettyHandlerIntegrationTest, ReleaseJetty_SoftRelease)
{
    JettyManager* jettyMgr = device_->GetJettyManager();
    ASSERT_NE(jettyMgr, nullptr);
    StreamJettyContext* jettyCtx = jettyMgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(jettyCtx, nullptr);
    SetupContextWithBuffer(*jettyCtx);
    jettyCtx->filledWqeCount = 10;

    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(jettyMgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(jettyMgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_NE(jettyCtx->jettyHandleList.front().second, 0U);

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(jettyCtx->jettyHandleList.front().second, 0U);
    EXPECT_NE(jettyMgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D), nullptr);
    EXPECT_FALSE(jettyCtx->wqeBuffers.empty());
}

TEST_F(StreamJettyHandlerIntegrationTest, ReleaseJetty_SoftRelease_ZeroHandle)
{
    JettyManager* jettyMgr = device_->GetJettyManager();
    ASSERT_NE(jettyMgr, nullptr);
    StreamJettyContext* jettyCtx = jettyMgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(jettyCtx, nullptr);
    jettyCtx->jettyHandleList.emplace_back(128U, 0ULL);

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

class NormalModelJettyTest : public JettyDavidTestBase {
protected:
    virtual void SetUp() override
    {
        SetUpDavidCommon();
        ASSERT_EQ(rtCtxCreate(&contextHandle_, 0, 0), RT_ERROR_NONE);
        context_ = Runtime::Instance()->CurrentContext();
        ASSERT_NE(context_, nullptr);

        ASSERT_EQ(rtModelCreate(&modelHandle_, 0), RT_ERROR_NONE);
        mdl_ = rt_ut::UnwrapOrNull<Model>(modelHandle_);
        ASSERT_NE(mdl_, nullptr);

        stream_ = new Stream(device_, 0);
        stream_->SetContext(context_);
        stream_->SetBindFlag(true);
        stream_->SetModel(mdl_);
        mdl_->ModelPushFrontStream(stream_);
    }

    virtual void TearDown() override
    {
        if (mdl_ != nullptr && stream_ != nullptr) {
            mdl_->streams_.remove(stream_);
            stream_->SetModel(nullptr);
        }
        if (device_ != nullptr && device_->GetJettyManager() != nullptr) {
            device_->GetJettyManager()->Clear();
        }
        if (modelHandle_ != nullptr) {
            (void)rtModelDestroy(modelHandle_);
            modelHandle_ = nullptr;
        }
        if (stream_ != nullptr) {
            delete stream_;
            stream_ = nullptr;
        }
        if (contextHandle_ != nullptr) {
            EXPECT_EQ(rtCtxDestroy(contextHandle_), RT_ERROR_NONE);
            contextHandle_ = nullptr;
        }
        TearDownDavidCommon();
    }

    void SetupModelJettyContext(Stream* stm, JettyType type, uint32_t filledWqeCount)
    {
        JettyManager* mgr = device_->GetJettyManager();
        ASSERT_NE(mgr, nullptr);
        StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stm, type);
        ASSERT_NE(ctx, nullptr);
        ASSERT_EQ(ctx->modelType, ModelType::RT_MODEL_NORMAL);
        ctx->capacity = 2048;
        ctx->filledWqeCount = filledWqeCount;
        ctx->jettyType = type;
        ASSERT_EQ(PrepareJettyPlanForTest(mgr, ctx, {2048U}), RT_ERROR_NONE);
        auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
        ctx->wqeBuffers.push_back(std::move(buffer));
    }

    Model* mdl_ = nullptr;
    rtModel_t modelHandle_ = nullptr;
    Stream* stream_ = nullptr;
    Context* context_ = nullptr;
    rtContext_t contextHandle_ = nullptr;
};

TEST_F(NormalModelJettyTest, CreateAndAppendWqe_RecordsSplitCopy)
{
    stream_->SetModel(mdl_);
    stream_->SetAutoSplitSq(true);
    const ScopeGuard restoreStream([this]() {
        stream_->SetAutoSplitSq(false);
        stream_->SetModel(nullptr);
    });
    mdl_->SetUseDwqe(false);

    StreamJettyContext ctx;
    SetupContextWithBuffer(ctx);
    TaskInfo copy = {};
    copy.stream = stream_;
    copy.sqeNum = 1U;
    AsyncWqeInputPara input = {};
    input.wqeType = static_cast<uint32_t>(DRV_ASYNC_DMA_TYPE_NORMAL);
    // The fixture's conversion stub leaves the driver output intact.
    AsyncWqeOutputPara output = {};
    output.wqeCnt = 2U;
    output.fixedCnt = 1U;

    ASSERT_EQ(StreamJettyHandler::CreateAndAppendWqe(&copy, &ctx, &input, &output), RT_ERROR_NONE);
    EXPECT_FALSE(mdl_->IsUseDwqe());
    EXPECT_EQ(ctx.filledWqeCount, 2U);
    ASSERT_EQ(ctx.taskWqeRecords.size(), 1U);
    EXPECT_EQ(ctx.taskWqeRecords.front().first, &copy);
    EXPECT_EQ(ctx.taskWqeRecords.front().second.wqeCount, 2U);
}

TEST_F(NormalModelJettyTest, DwqeBindEmbedsWqeAndBuildsDevicePiTable)
{
    constexpr auto normalType = JettyType::JETTY_TYPE_H2D;
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    rtDavidSqe_t hostSqes[2] = {};
    rtDavidSqe_t deviceSqes[2] = {};
    hostSqes[1].phSqe.header.type = RT_DAVID_SQE_TYPE_PLACE_HOLDER;
    const int32_t oldStreamId = stream_->Id_();
    stream_->streamId_ = 7;
    stream_->SetModel(mdl_);
    stream_->SetAutoSplitSq(true);
    stream_->SetSqeBuffer(RtPtrToPtr<uint8_t*>(hostSqes));
    stream_->SetSqeBufferSize(sizeof(hostSqes));
    stream_->SetSqBaseAddr(RtPtrToValue(deviceSqes));
    const uint32_t oldSqDepth = stream_->GetSqDepth();
    stream_->SetSqDepth(2U);
    const ScopeGuard restoreStream([this, oldSqDepth, oldStreamId]() {
        mdl_->SetIsSendSqe(false);
        stream_->streamId_ = oldStreamId;
        stream_->SetModel(nullptr);
        stream_->SetAutoSplitSq(false);
        stream_->SetSqeBuffer(nullptr);
        stream_->SetSqeBufferSize(0U);
        stream_->SetSqBaseAddr(0ULL);
        stream_->SetSqDepth(oldSqDepth);
    });
    mdl_->SetUseDwqe(true);

    JettyManager* const manager = device_->GetJettyManager();
    ASSERT_NE(manager, nullptr);
    auto* const ctx = manager->GetOrCreateStreamJettyContext(stream_, normalType);
    ASSERT_NE(ctx, nullptr);
    SetupContextWithBuffer(*ctx);
    ctx->filledWqeCount = 1U;
    uint8_t* const hostWqe = ctx->wqeBuffers.front().get();
    hostWqe[0] = 0x5AU;
    TaskInfo copy = {};
    copy.stream = stream_;
    copy.sqeNum = 2U;
    ctx->taskWqeRecords.emplace_back(&copy, TaskWqeRecord{1U});

    ASSERT_EQ(StreamJettyHandler::PrepareDwqeJetty(mdl_), RT_ERROR_NONE);
    EXPECT_EQ(manager->GetStreamJettyContext(stream_->Id_(), normalType), nullptr);
    EXPECT_EQ(manager->GetStreamJettyContext(stream_->Id_(), type), ctx);
    EXPECT_EQ(hostSqes[1].phSqe.header.type, RT_DAVID_SQE_TYPE_PLACE_HOLDER);
    ASSERT_EQ(StreamJettyHandler::BindJetty(stream_, type, nullptr), RT_ERROR_NONE);
    const uint64_t handle = GetBoundJettyHandleForTest(manager, stream_->Id_(), type);
    ASSERT_NE(handle, 0ULL);
    EXPECT_EQ(std::memcmp(hostSqes + 1U, hostWqe, SQE_SIZE_UNIT), 0);

    uint64_t copiedBytes = 0U;
    auto recordCopySize = [&copiedBytes](uint64_t size) mutable {
        copiedBytes = size;
        return true;
    };
    using mockcpp::any;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemCopySync)
        .expects(exactly(3))
        .with(any(), any(), any(), checkWith(recordCopySize), any(), any(), any())
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(PrepareDwqePiInfo(mdl_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(GetBoundJettyHandleForTest(manager, stream_->Id_(), type), handle);
    EXPECT_TRUE(mdl_->GetDwqePiInfoDevice().empty());

    ASSERT_EQ(PrepareDwqePiInfo(mdl_), RT_ERROR_NONE);
    ASSERT_EQ(mdl_->GetDwqePiInfoDevice().size(), 1U);
    ASSERT_NE(mdl_->GetDwqePiInfoDevice().front(), nullptr);

    mdl_->SetIsSendSqe(true);
    JettyInfo newJetty = {};
    newJetty.jettyId = 10U;
    EXPECT_EQ(StreamJettyHandler::UpdateDwqeSqeWithJettyInfo(stream_, ctx, newJetty), RT_ERROR_NONE);
    EXPECT_EQ(hostSqes[0].davidAsyncDmaDirectSqe.jettyId, newJetty.jettyId);
    EXPECT_EQ(copiedBytes, sizeof(deviceSqes));

    mdl_->ResetFuncCallMem(device_);
    EXPECT_TRUE(mdl_->GetDwqePiInfoDevice().empty());
    GlobalMockObject::verify();
}

TEST_F(NormalModelJettyTest, PrepareDwqePiInfo_RejectsCopyCountExceedingLimit)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    auto* const ctx = device_->GetJettyManager()->GetOrCreateStreamJettyContext(stream_, type);
    ASSERT_NE(ctx, nullptr);
    TaskInfo copy = {};
    ctx->taskWqeRecords.resize(MAX_DWQE_MEMCPY_TASK_NUM + 1U, std::make_pair(&copy, TaskWqeRecord{1U}));
    EXPECT_EQ(PrepareDwqePiInfo(mdl_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(mdl_->GetDwqePiInfoDevice().empty());
}

TEST_F(NormalModelJettyTest, DwqeExecuteRejectsEmptyPiRecords)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    mdl_->SetAutoSplitSq(true);
    mdl_->SetUseDwqe(true);
    mdl_->SetIsSendSqe(true);
    stream_->SetModel(mdl_);
    const ScopeGuard clearModel([&]() { stream_->SetModel(nullptr); });
    auto* const mgr = device_->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    auto* const ctx = mgr->GetOrCreateStreamJettyContext(stream_, type);
    ASSERT_NE(ctx, nullptr);
    ASSERT_EQ(PrepareJettyPlanForTest(mgr, ctx, {JETTY_DEPTH_DWQE}), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(stream_->Id_(), nullptr, type), RT_ERROR_NONE);
    const uint64_t handle = GetBoundJettyHandleForTest(mgr, stream_->Id_(), type);
    ASSERT_NE(handle, 0ULL);
    EXPECT_EQ(ModelSubmitExecuteTask(mdl_, nullptr, stream_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(mdl_->GetNeedRebindJetty());
    EXPECT_EQ(GetBoundJettyHandleForTest(mgr, stream_->Id_(), type), handle);
    EXPECT_TRUE(mdl_->GetDwqePiInfoDevice().empty());
    // Rebind on the next launch still must not submit an invalid PI table.
    EXPECT_EQ(ModelSubmitExecuteTask(mdl_, nullptr, stream_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(mdl_->GetNeedRebindJetty());
    EXPECT_EQ(GetBoundJettyHandleForTest(mgr, stream_->Id_(), type), handle);
}

TEST_F(NormalModelJettyTest, DwqeGeJettyStaysBoundAfterEndGraphWaitCompletes)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    JettyManager manager(device_->Id_());
    mdl_->SetAutoSplitSq(true);
    mdl_->SetUseDwqe(true);
    mdl_->SetModelLoadComplete(true);
    stream_->SetModel(mdl_);
    const ScopeGuard restore([&]() {
        GlobalMockObject::reset();
        stream_->SetModel(nullptr);
    });
    MOCKER_CPP_VIRTUAL(context_->Device_(), &Device::GetJettyManager).stubs().will(returnValue(&manager));
    auto* const ctx = manager.GetOrCreateStreamJettyContext(stream_, type);
    ASSERT_NE(ctx, nullptr);
    ASSERT_EQ(PrepareJettyPlanForTest(&manager, ctx, {JETTY_DEPTH_DWQE}), RT_ERROR_NONE);
    ASSERT_EQ(manager.BindJettyForStream(stream_->Id_(), mdl_, type), RT_ERROR_NONE);
    const uint64_t handle = GetBoundJettyHandleForTest(&manager, stream_->Id_(), type);
    ASSERT_NE(handle, 0ULL);

    Notify notify(device_->Id_(), device_->DevGetTsId());
    notify.SetEndGraphModel(mdl_);
    TaskInfo waitTask = {};
    waitTask.stream = stream_;
    ASSERT_EQ(EndGraphNotifyWaitTaskInit(&waitTask, notify.GetNotifyId(), MAX_UINT32_NUM, &notify), RT_ERROR_NONE);
    const ScopeGuard uninit([&]() { EndGraphNotifyWaitTaskUnInit(&waitTask); });
    DoCompleteSuccessForEndGraphNotifyWaitTask(&waitTask, device_->Id_());

    uint32_t released = 1U;
    EXPECT_EQ(mdl_->TryRecycleResource(type, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
    EXPECT_EQ(GetBoundJettyHandleForTest(&manager, stream_->Id_(), type), handle);
    EXPECT_FALSE(mdl_->GetNeedRebindJetty());
}

TEST_F(NormalModelJettyTest, RefreshModelJettyInfoList_NormalModel)
{
    SetupModelJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 2020U);
    MOCKER_CPP(&JettyManager::AllocJettyWithRetry).expects(never());
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, mdl_, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);

    rtError_t error = StreamJettyHandler::RefreshModelJettyInfoList(mdl_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ASSERT_EQ(mdl_->GetJettyInfo().size(), 1U);
    EXPECT_EQ(mdl_->GetJettyInfo().front().piValue, 28U);
}

TEST_F(NormalModelJettyTest, RefreshModelJettyInfoListQueriesOnlyPaddedTail)
{
    JettyManager* const mgr = device_->GetJettyManager();
    auto* const ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ctx->jettyHandleList = {{512U, 1ULL}, {256U, 2ULL}, {128U, 3ULL}};
    ctx->filledWqeCount = 850U;
    JettyInfo tail = {};
    tail.jettyId = 42U;
    MOCKER_CPP(&JettyManager::GetJettyInfoByHandle)
        .expects(once())
        .with(eq(ctx->jettyHandleList.back().second), outBound(tail))
        .will(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(StreamJettyHandler::RefreshModelJettyInfoList(mdl_), RT_ERROR_NONE);
    const auto infos = mdl_->GetJettyInfo();
    ASSERT_EQ(infos.size(), 1U);
    EXPECT_EQ(infos.front().jettyId, tail.jettyId);
    EXPECT_EQ(infos.front().piValue, 46U);

    ctx->filledWqeCount = 896U;
    EXPECT_EQ(StreamJettyHandler::RefreshModelJettyInfoList(mdl_), RT_ERROR_NONE);
    EXPECT_TRUE(mdl_->GetJettyInfo().empty());
}

TEST_F(NormalModelJettyTest, RefreshModelJettyInfoListPropagatesTailLookupFailure)
{
    auto* const ctx = device_->GetJettyManager()->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ctx->jettyHandleList = {{128U, 1ULL}, {64U, 2ULL}};
    ctx->filledWqeCount = 129U;
    MOCKER_CPP(&JettyManager::GetJettyInfoByHandle)
        .expects(once())
        .with(eq(ctx->jettyHandleList.back().second), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    EXPECT_EQ(StreamJettyHandler::RefreshModelJettyInfoList(mdl_), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_TRUE(mdl_->GetJettyInfo().empty());
}

TEST_F(CaptureModelJettyTest, RefreshModelJettyInfoListRejectsInconsistentDepthsAndClearsPartialList)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100U, {128U});
    JettyManager* const mgr = device_->GetJettyManager();
    ASSERT_EQ(mgr->BindJettyForStream(stream_->Id_(), nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 129U, {128U, 64U});
    ASSERT_EQ(mgr->BindJettyForStream(stream_->Id_(), nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    auto* const ctx = mgr->GetStreamJettyContext(stream_->Id_(), JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_NE(ctx, nullptr);
    for (uint32_t count : {127U, 193U}) {
        ctx->filledWqeCount = count;
        EXPECT_EQ(StreamJettyHandler::RefreshModelJettyInfoList(captureModel_), RT_ERROR_INVALID_VALUE);
        EXPECT_TRUE(captureModel_->GetJettyInfo().empty());
    }
}

TEST_F(NormalModelJettyTest, UnbindStream_JettyCleanup)
{
    SetupModelJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);

    rtError_t ret = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D, true);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D), nullptr);
}

TEST_F(NormalModelJettyTest, NotifyWaitTask_HwFailureSoftRelease)
{
    SetupModelJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(EnsureJettyPlanForBindingTest(mgr, streamId, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, mdl_, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ASSERT_NE(ctx->jettyHandleList.front().second, 0U);

    const uint64_t handle = ctx->jettyHandleList.front().second;
    ASSERT_FALSE(ctx->wqeBuffers.empty());
    const auto* buffer = ctx->wqeBuffers.front().get();
    mdl_->SetNeedUpdateUBPi(true);
    mdl_->SetJettyInfo({1U, 2U, 3U, 28U});
    Notify notify(0, 0);
    notify.SetEndGraphModel(mdl_);
    TaskInfo taskInfo = {};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream_;
    taskInfo.u.endGraphNotifyWaitTask.notify = &notify;
    taskInfo.u.endGraphNotifyWaitTask.endGraphModel = mdl_;
    taskInfo.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;

    DoCompleteSuccessForEndGraphNotifyWaitTask(&taskInfo, 0);

    ASSERT_EQ(mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D), ctx);
    EXPECT_EQ(ctx->jettyHandleList.front().second, 0ULL);
    ASSERT_FALSE(ctx->wqeBuffers.empty());
    EXPECT_EQ(ctx->wqeBuffers.front().get(), buffer);
    EXPECT_TRUE(mdl_->GetJettyInfo().empty());
    EXPECT_FALSE(mdl_->GetNeedUpdateUBPi());
    EXPECT_TRUE(mdl_->GetNeedRebindJetty());
    JettyInfo info = {};
    EXPECT_NE(mgr->GetJettyInfoByHandle(handle, info), RT_ERROR_NONE);
}

TEST_F(NormalModelJettyTest, EndGraphNotifyWaitTask_OnlModelRelease_NullStreamInList)
{
    Notify* notify = new Notify(0, 0);
    notify->SetEndGraphModel(mdl_);

    TaskInfo taskInfo = {};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream_;
    taskInfo.u.endGraphNotifyWaitTask.notify = notify;
    taskInfo.u.endGraphNotifyWaitTask.endGraphModel = mdl_;
    taskInfo.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;

    mdl_->streams_.push_back(nullptr);
    ReleaseResourceForEndGraphNotifyWaitTaskOnlModel(&taskInfo);
    mdl_->streams_.remove(nullptr);

    EXPECT_TRUE(mdl_->GetNeedRebindJetty());
    EXPECT_FALSE(mdl_->GetNeedUpdateUBPi());

    delete notify;
}

TEST_F(NpuDriverJettyTest, AsyncDmaWqeProc_PersistentStream_Skip)
{
    Driver* drv = stream_->Device_()->Driver_();
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.stream = stream_;
    MemcpyAsyncTaskInfo* memcpyInfo = &(taskInfo.u.memcpyAsyncTaskInfo);
    memcpyInfo->dmaKernelConvertFlag = true;
    memcpyInfo->guardMemVec = nullptr;
    memcpyInfo->src = nullptr;
    memcpyInfo->destPtr = nullptr;
    memcpyInfo->copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    memcpyInfo->copyType = RT_MEMCPY_DIR_H2D;
    memcpyInfo->ubDma.pi = 10;
    stream_->flags_ |= RT_STREAM_PERSISTENT;

    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqe2D).expects(never());

    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);
    EXPECT_EQ(memcpyInfo->guardMemVec, nullptr);
    EXPECT_EQ(memcpyInfo->batchParams, nullptr);
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(false);
}

TEST_F(NpuDriverJettyTest, AsyncDmaWqeProc_NonPersistentStream_Cleanup)
{
    Driver* drv = stream_->Device_()->Driver_();
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.stream = stream_;
    MemcpyAsyncTaskInfo* memcpyInfo = &(taskInfo.u.memcpyAsyncTaskInfo);
    memcpyInfo->dmaKernelConvertFlag = true;
    memcpyInfo->guardMemVec = nullptr;
    memcpyInfo->src = nullptr;
    memcpyInfo->destPtr = nullptr;
    memcpyInfo->copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    memcpyInfo->copyType = RT_MEMCPY_DIR_H2D;
    memcpyInfo->ubDma.pi = 10;
    stream_->flags_ &= ~RT_STREAM_PERSISTENT;

    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqe2D)
        .expects(once())
        .with(eq(stream_->Device_()->Id_()), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);
    EXPECT_EQ(memcpyInfo->guardMemVec, nullptr);
    EXPECT_EQ(memcpyInfo->batchParams, nullptr);
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(false);
}

// ========== Coverage for commit f643ba9: JETTY_TYPE_D2D split ==========

extern int32_t drv_trans_type;

static drvError_t StubPairDevInfo_CrossBoard(uint32_t d1, uint32_t d2, int32_t t, int64_t* v)
{
    if (v != nullptr) {
        *v = 1;
    }
    return DRV_ERROR_NONE;
}

static drvError_t StubPairDevInfo_Fail(uint32_t d1, uint32_t d2, int32_t t, int64_t* v)
{
    return DRV_ERROR_INVALID_VALUE;
}

// Cover PreAllocJetty invalid type returns RT_ERROR_INVALID_VALUE
TEST_F(JettyPoolTest, PreAllocJetty_InvalidType)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_MAX, {JETTY_DEPTH_STANDARD});
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(JettyPoolTest, GetReservedJettyStatus_InvalidType)
{
    EXPECT_EQ(jettyPool_->GetReservedJettyStatus(JettyType::JETTY_TYPE_MAX, 64U), nullptr);
}

TEST_F(JettyPoolTest, AllocJetty_SharedSpecificationTracksRemainingFreeQueues)
{
    constexpr JettyType type = JettyType::JETTY_TYPE_H2D;
    ASSERT_EQ(
        jettyPool_->PreAllocJetty(type, std::vector<uint32_t>(JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE + 1U, 64U)),
        RT_ERROR_NONE);
    ReservedJettyStatus* const status = jettyPool_->GetReservedJettyStatus(type, 64U);
    ASSERT_TRUE(status->created);
    JettyInfo info = {};
    ASSERT_EQ(jettyPool_->AllocJetty(type, 64U, info), RT_ERROR_NONE);
    const uint64_t firstHandle = info.handle;
    EXPECT_EQ(status->state, JettyState::FREE);
    for (uint32_t i = 0U; i < JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE; ++i) {
        ASSERT_EQ(jettyPool_->AllocJetty(type, 64U, info), RT_ERROR_NONE);
    }
    EXPECT_EQ(status->state, JettyState::BOUND);
    EXPECT_EQ(jettyPool_->GetJettyCount(type, 64U), JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE + 1U);
    ASSERT_EQ(jettyPool_->FreeJettyLazy(firstHandle), RT_ERROR_NONE);
    EXPECT_EQ(status->state, JettyState::FREE);
    EXPECT_EQ(jettyPool_->GetJettyCount(type, 64U), JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE + 1U);
}

// All three directions draw from the same ordinary quota.
TEST_F(JettyPoolTest, PreAllocJetty_OrdinaryQuotaSharedByAllTypes)
{
    for (uint32_t i = 0U; i < JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE; ++i) {
        ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D, {2048U}), RT_ERROR_NONE);
    }
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD, {64U}), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, {128U}), RT_ERROR_NONE);
    EXPECT_EQ(jettyPool_->GetNormalNonReservedJettyCount(), JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE);
    EXPECT_EQ(jettyPool_->d2dInBoardJettyPool_.size(), 1U);
    EXPECT_EQ(jettyPool_->d2dCrossBoardJettyPool_.size(), 1U);
    EXPECT_EQ(jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_D2D_IN_BOARD, 64U), 1U);
    EXPECT_EQ(jettyPool_->GetJettyCount(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 128U), 1U);
}

// A previously created reserve is not created again.

// Cover ConvertCopyTypeToJettyType fallthrough for non-UB D2D types
TEST_F(StreamJettyHandlerTest, ConvertCopyTypeToJettyType_NonUBFallback)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    // Non-UB D2D types (SDMA, PCIe, HCCs) should fall through to CROSS_BOARD
    EXPECT_EQ(
        StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_D2D_SDMA, false),
        JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(
        StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_D2D_PCIe, false),
        JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(
        StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_D2D_HCCs, false),
        JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    // isD2dCross should not matter for non-UB types (always CROSS_BOARD)
    EXPECT_EQ(
        StreamJettyHandler::ConvertCopyTypeToJettyType(RT_MEMCPY_DIR_D2D_SDMA, true),
        JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    Runtime::Instance()->SetConnectUbFlag(false);
}

// Cover ConvertD2DCpyType with UB channel type (in-board path)
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_UB_InBoard)
{
    drv_trans_type = RT_MEMCPY_CHANNEL_TYPE_UB;

    uint32_t cpyType = 0;
    bool isD2dCross = true;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), &isD2dCross);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(cpyType, RT_MEMCPY_DIR_D2D_UB);
    EXPECT_FALSE(isD2dCross);
    drv_trans_type = 0;
}

// Cover ConvertD2DCpyType with UB channel type (cross-board path)
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_UB_CrossBoard)
{
    drv_trans_type = RT_MEMCPY_CHANNEL_TYPE_UB;
    MOCKER(halGetPairDevicesInfo).stubs().will(invoke(StubPairDevInfo_CrossBoard));

    uint32_t cpyType = 0;
    bool isD2dCross = false;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), &isD2dCross);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(cpyType, RT_MEMCPY_DIR_D2D_UB);
    EXPECT_TRUE(isD2dCross);
    drv_trans_type = 0;
}

// Cover ConvertD2DCpyType with UB channel type and isD2dCross == nullptr
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_UB_NullIsD2dCross)
{
    drv_trans_type = RT_MEMCPY_CHANNEL_TYPE_UB;

    uint32_t cpyType = 0;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(cpyType, RT_MEMCPY_DIR_D2D_UB);
    drv_trans_type = 0;
}

// Cover ConvertD2DCpyType with PCIe channel type
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_PCIe)
{
    drv_trans_type = RT_MEMCPY_CHANNEL_TYPE_PCIe;

    uint32_t cpyType = 0;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(cpyType, RT_MEMCPY_DIR_D2D_PCIe);
    drv_trans_type = 0;
}

// Cover ConvertD2DCpyType with HCCs channel type
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_HCCs)
{
    drv_trans_type = RT_MEMCPY_CHANNEL_TYPE_HCCs;

    uint32_t cpyType = 0;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(cpyType, RT_MEMCPY_DIR_D2D_HCCs);
    drv_trans_type = 0;
}

// Cover ConvertD2DCpyType with default channel type (SDMA)
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_DefaultSDMA)
{
    drv_trans_type = 99;

    uint32_t cpyType = 0;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(cpyType, RT_MEMCPY_DIR_D2D_SDMA);
    drv_trans_type = 0;
}

// Cover ConvertD2DCpyType GetTransWayByAddr failure
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_GetTransWayFail)
{
    Driver* drv = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(drv, &Driver::GetTransWayByAddr).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    uint32_t cpyType = 0;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);
}

// Cover ConvertD2DCpyType UB channel with PtrGetAttributes failure
TEST_F(StreamJettyHandlerIntegrationTest, ConvertD2DCpyType_UB_PtrGetAttrFail)
{
    drv_trans_type = RT_MEMCPY_CHANNEL_TYPE_UB;
    Driver* drv = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(drv, &Driver::PtrGetAttributes).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    uint32_t cpyType = 0;
    bool isD2dCross = false;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(true));
    rtError_t error = ConvertD2DCpyType(
        stream_, cpyType, reinterpret_cast<const void*>(0x1000), reinterpret_cast<void*>(0x2000), &isD2dCross);
    EXPECT_NE(error, RT_ERROR_NONE);
    drv_trans_type = 0;
}

// ========== Coverage for commit 1f10998: GetD2dCrossType platform isolation ==========

// Cover GetD2dCrossType in-board path (locationType stays 0 = LOCATION_IN_BOARD)
TEST_F(StreamJettyHandlerIntegrationTest, GetD2dCrossType_InBoard)
{
    Driver* drv = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(drv, &Driver::PtrGetAttributes).stubs().will(returnValue(RT_ERROR_NONE));

    bool isD2dCross = true;
    rtError_t error = GetD2dCrossType(
        stream_, reinterpret_cast<const void*>(0x1000), reinterpret_cast<const void*>(0x2000), &isD2dCross);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_FALSE(isD2dCross);
}

// Cover GetD2dCrossType cross-board path (locationType = LOCATION_CROSS_BOARD)
TEST_F(StreamJettyHandlerIntegrationTest, GetD2dCrossType_CrossBoard)
{
    Driver* drv = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(drv, &Driver::PtrGetAttributes).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(halGetPairDevicesInfo).stubs().will(invoke(StubPairDevInfo_CrossBoard));

    bool isD2dCross = false;
    rtError_t error = GetD2dCrossType(
        stream_, reinterpret_cast<const void*>(0x1000), reinterpret_cast<const void*>(0x2000), &isD2dCross);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_TRUE(isD2dCross);
}

// Cover GetD2dCrossType src PtrGetAttributes failure
TEST_F(StreamJettyHandlerIntegrationTest, GetD2dCrossType_SrcPtrGetAttrFail)
{
    Driver* drv = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(drv, &Driver::PtrGetAttributes).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    bool isD2dCross = false;
    rtError_t error = GetD2dCrossType(
        stream_, reinterpret_cast<const void*>(0x1000), reinterpret_cast<const void*>(0x2000), &isD2dCross);
    EXPECT_NE(error, RT_ERROR_NONE);
    EXPECT_FALSE(isD2dCross);
}

// Cover GetD2dCrossType GetPairDevicesInfo failure
TEST_F(StreamJettyHandlerIntegrationTest, GetD2dCrossType_GetPairDevInfoFail)
{
    Driver* drv = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(drv, &Driver::PtrGetAttributes).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(halGetPairDevicesInfo).stubs().will(invoke(StubPairDevInfo_Fail));

    bool isD2dCross = false;
    rtError_t error = GetD2dCrossType(
        stream_, reinterpret_cast<const void*>(0x1000), reinterpret_cast<const void*>(0x2000), &isD2dCross);
    EXPECT_NE(error, RT_ERROR_NONE);
}

// ========== Coverage for isD2dCross8P field ==========

// Cover GetJettyTypeFromTask uses isD2dCross8P for D2D_UB type (in-board)
TEST_F(StreamJettyHandlerTest, GetJettyTypeFromTask_D2DUB_InBoard)
{
    TaskInfo taskInfo = {};
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    taskInfo.u.memcpyAsyncTaskInfo.isD2dCross8P = false;
    JettyType result = StreamJettyHandler::GetJettyTypeFromTask(&taskInfo);
    EXPECT_EQ(result, JettyType::JETTY_TYPE_D2D_IN_BOARD);
}

// Cover GetJettyTypeFromTask uses isD2dCross8P for D2D_UB type (cross-board)
TEST_F(StreamJettyHandlerTest, GetJettyTypeFromTask_D2DUB_CrossBoard)
{
    TaskInfo taskInfo = {};
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    taskInfo.u.memcpyAsyncTaskInfo.isD2dCross8P = true;
    JettyType result = StreamJettyHandler::GetJettyTypeFromTask(&taskInfo);
    EXPECT_EQ(result, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
}

// Cover GetJettyTypeFromTask with non-UB D2D type (should be CROSS_BOARD regardless of isD2dCross8P)
TEST_F(StreamJettyHandlerTest, GetJettyTypeFromTask_D2DSdma_CrossBoard)
{
    TaskInfo taskInfo = {};
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    taskInfo.u.memcpyAsyncTaskInfo.isD2dCross8P = false;
    JettyType result = StreamJettyHandler::GetJettyTypeFromTask(&taskInfo);
    EXPECT_EQ(result, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
}

// ========== Coverage for unified jettyInfoList_ ==========

// Cover Model SetJettyInfo / GetJettyInfo / ClearJettyInfoList unified list
TEST_F(NormalModelJettyTest, JettyInfoList_UnifiedOperations)
{
    UbAsyncJettyInfo info1 = {};
    info1.jettyId = 100;
    UbAsyncJettyInfo info2 = {};
    info2.jettyId = 200;

    mdl_->SetJettyInfo(info1);
    mdl_->SetJettyInfo(info2);

    EXPECT_EQ(mdl_->GetJettyInfo().size(), 2U);
    EXPECT_EQ(mdl_->GetJettyInfo()[0].jettyId, 100U);
    EXPECT_EQ(mdl_->GetJettyInfo()[1].jettyId, 200U);

    mdl_->ClearJettyInfoList();
    EXPECT_TRUE(mdl_->GetJettyInfo().empty());
}

// Cover Model jettyInfoList_ cleared on FinalizeHostStateOnExit
TEST(JettyHostStateTest, JettyInfoList_ClearedOnFinalize)
{
    Model model;
    UbAsyncJettyInfo info = {};
    info.jettyId = 300;
    model.SetJettyInfo(info);
    ASSERT_FALSE(model.GetJettyInfo().empty());

    model.FinalizeHostStateOnExit();
    EXPECT_TRUE(model.GetJettyInfo().empty());
}

// ========== Coverage for commit 731f1fab: FEATURE_DMS_GET_BOARD_LOCATION in featureNameMap ==========

// Cover CheckIsSupportFeature recognizes FEATURE_DMS_GET_BOARD_LOCATION (no mock, real impl)
TEST_F(StreamJettyHandlerIntegrationTest, CheckIsSupportFeature_BoardLocation_Supported)
{
    bool ret = NpuDriver::CheckIsSupportFeature(stream_->Device_()->Id_(), FEATURE_DMS_GET_BOARD_LOCATION);
    EXPECT_TRUE(ret);
}
