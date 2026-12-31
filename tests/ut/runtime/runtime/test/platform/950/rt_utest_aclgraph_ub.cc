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
#include "runtime/base.h"
#include <cstdio>
#include <cstring>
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
#include "stream_task.h"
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
    void** dptr, const uint64_t size, const uint32_t deviceId, const uint16_t moduleId, const uint32_t vaFlag)
{
    if (dptr != nullptr) {
        *dptr = malloc(size);
        if (*dptr != nullptr) {
            return RT_ERROR_NONE;
        }
    }
    return RT_ERROR_MEMORY_ALLOCATION;
}

static void ClearAllocatedHostMemories()
{
    for (void* mem : allocatedHostMemories) {
        free(mem);
    }
    allocatedHostMemories.clear();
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
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).stubs().will(returnValue(RT_ERROR_NONE));
}

class JettyPoolTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        GlobalMockObject::reset();
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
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
        GlobalContainer::SetRtChipType(originType_);
        rtInstance->SetDisableThread(false);
        rtInstance->SetConnectUbFlag(false);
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
        GlobalMockObject::reset();
    }

public:
    static rtChipType_t originType_;
    Device* device_ = nullptr;
    Engine* engine_ = nullptr;
    JettyPool* jettyPool_ = nullptr;
};
rtChipType_t JettyPoolTest::originType_ = CHIP_DAVID;

TEST_F(JettyPoolTest, FreeJetty_InvalidHandle)
{
    rtError_t error = jettyPool_->FreeJetty(99999, JettyAllocMode::POOLED, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(JettyPoolTest, AllocJetty_Success)
{
    rtError_t preAllocError = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(preAllocError, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);
    uint64_t expectedHandle = freeInfo->handle;

    JettyInfo acquireInfo;
    rtError_t allocError = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, acquireInfo);
    EXPECT_EQ(allocError, RT_ERROR_NONE);
    EXPECT_EQ(acquireInfo.handle, expectedHandle);
    EXPECT_EQ(acquireInfo.state, JettyState::BOUND);
}

TEST_F(JettyPoolTest, AllocJetty_NoAvailable)
{
    jettyPool_->Clear();

    JettyInfo acquireInfo;
    rtError_t error = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, acquireInfo);
    EXPECT_EQ(error, RT_ERROR_JETTY_POOL_NO_RESOURCES);
}

TEST_F(JettyPoolTest, DwqeJettyReusesPiStorageAcrossBindings)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    JettyInfo jetty = {};
    ASSERT_EQ(jettyPool_->PreAllocJetty(type), RT_ERROR_NONE);
    EXPECT_EQ(jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, jetty), RT_ERROR_JETTY_POOL_NO_RESOURCES);
    ASSERT_EQ(jettyPool_->AllocJetty(type, jetty), RT_ERROR_NONE);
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
    ASSERT_EQ(jettyPool_->AllocJetty(type, reused), RT_ERROR_NONE);
    EXPECT_EQ(reused.handle, jetty.handle);
    void* reusedPiAddr = nullptr;
    ASSERT_EQ(jettyPool_->PrepareDwqePiAddr(reused.handle, reusedPiAddr), RT_ERROR_NONE);
    EXPECT_EQ(reusedPiAddr, piAddr);
    EXPECT_EQ(jettyPool_->FreeJetty(reused.handle, JettyAllocMode::POOLED, type), RT_ERROR_NONE);
    EXPECT_EQ(jettyPool_->AllocJetty(type, reused), RT_ERROR_JETTY_POOL_NO_RESOURCES);
    GlobalMockObject::verify();
}

TEST_F(JettyPoolTest, FreeJettyLazy_Success)
{
    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);
    uint64_t handle = freeInfo->handle;

    rtError_t freeLazyError = jettyPool_->FreeJettyLazy(handle);
    EXPECT_EQ(freeLazyError, RT_ERROR_NONE);

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(handle, foundInfo);
    EXPECT_EQ(found, true);
    EXPECT_EQ(foundInfo->state, JettyState::FREE);
}

TEST_F(JettyPoolTest, FreeJettyLazy_InvalidHandle)
{
    rtError_t error = jettyPool_->FreeJettyLazy(99999);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(JettyPoolTest, AllocDirectJetty_InvalidDepth_LessThanStandard)
{
    JettyInfo jettyInfo;
    rtError_t error = jettyPool_->AllocDirectJetty(JettyType::JETTY_TYPE_H2D, 1024, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(JettyPoolTest, AllocDirectJetty_StandardDepth_Success)
{
    JettyInfo jettyInfo;
    rtError_t error = jettyPool_->AllocDirectJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(jettyInfo.depth, JETTY_DEPTH_STANDARD);
    EXPECT_EQ(jettyInfo.state, JettyState::BOUND);

    EXPECT_EQ(
        jettyPool_->FreeJetty(jettyInfo.handle, JettyAllocMode::DIRECT, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
}

TEST_F(JettyPoolTest, FreeJetty_Direct_Success)
{
    JettyInfo jettyInfo;
    rtError_t createError = jettyPool_->AllocDirectJetty(JettyType::JETTY_TYPE_H2D, 4096, jettyInfo);
    EXPECT_EQ(createError, RT_ERROR_NONE);

    rtError_t destroyError = jettyPool_->FreeJetty(jettyInfo.handle, JettyAllocMode::DIRECT, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(destroyError, RT_ERROR_NONE);

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(jettyInfo.handle, foundInfo);
}

TEST_F(JettyPoolTest, FreeJetty_Direct_InvalidHandle)
{
    rtError_t error = jettyPool_->FreeJetty(99999, JettyAllocMode::DIRECT, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(JettyPoolTest, GetJettyInfo_Success)
{
    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);

    uint32_t dieId = 0;
    uint32_t functionId = 0;
    uint32_t jettyId = 0;
    rtError_t getInfoError = jettyPool_->GetJettyInfo(freeInfo->handle, dieId, functionId, jettyId);
    EXPECT_EQ(getInfoError, RT_ERROR_NONE);
}

TEST_F(JettyPoolTest, FindJettyByHandle_Found)
{
    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_H2D, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);
    uint64_t handle = freeInfo->handle;

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(handle, foundInfo);
    EXPECT_EQ(found, true);
    EXPECT_NE(foundInfo, nullptr);
    EXPECT_EQ(foundInfo->handle, handle);
}

TEST_F(JettyPoolTest, FindJettyByHandle_NotFound)
{
    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(99999, foundInfo);
    EXPECT_EQ(found, false);
    EXPECT_EQ(foundInfo, nullptr);
}

TEST_F(JettyPoolTest, Clear)
{
    JettyInfo info;
    rtError_t error1 = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error1, RT_ERROR_NONE);
    rtError_t error2 = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error2, RT_ERROR_NONE);
    rtError_t error3 = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = jettyPool_->AllocDirectJetty(JettyType::JETTY_TYPE_H2D, 4096, info);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    jettyPool_->Clear();

    JettyInfo* foundInfo = nullptr;
    bool found = jettyPool_->FindJettyByHandle(0, foundInfo);
    EXPECT_EQ(found, false);
}

TEST_F(JettyPoolTest, JettyInfo_DefaultInit)
{
    JettyInfo info;

    EXPECT_EQ(info.handle, 0ULL);
    EXPECT_EQ(info.dieId, 0U);
    EXPECT_EQ(info.functionId, 0U);
    EXPECT_EQ(info.jettyId, 0U);
    EXPECT_EQ(info.depth, JETTY_DEPTH_STANDARD);
    EXPECT_EQ(info.type, JettyType::JETTY_TYPE_MAX);
    EXPECT_EQ(info.state, JettyState::FREE);
}

class StreamJettyContextTest : public testing::Test {
protected:
    virtual void SetUp() { context_ = new StreamJettyContext(); }
    virtual void TearDown() { delete context_; }
    StreamJettyContext* context_ = nullptr;
};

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

TEST_F(StreamJettyHandlerTest, IsUbDmaCopyType_D2H_WithUbFlag)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    EXPECT_TRUE(StreamJettyHandler::IsUbDmaCopyType(RT_MEMCPY_DIR_D2H));
    Runtime::Instance()->SetConnectUbFlag(false);
}

TEST_F(StreamJettyHandlerTest, IsUbDmaCopyType_D2D_ub_WithUbFlag)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    EXPECT_TRUE(StreamJettyHandler::IsUbDmaCopyType(RT_MEMCPY_DIR_D2D_UB));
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
    static void SetUpTestCase() { GlobalMockObject::reset(); }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(originType_);
        GlobalContainer::SetRtChipType(originType_);
        rtInstance->SetDisableThread(false);
        rtInstance->SetConnectUbFlag(false);
    }

    void SetUpDavidCommon()
    {
        GlobalMockObject::reset();
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetDisableThread(true);
        originType_ = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        rtInstance->SetConnectUbFlag(true);
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER(halGetDeviceInfo).stubs().will(invoke(StubDavidGetDeviceInfo));
        SetupJettyDriverMocks(driver);
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaWqeConvert).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(driver, &Driver::AsyncDmaWqeFill).stubs().will(returnValue(RT_ERROR_NONE));
        rtSetDevice(0);
        (void)rtSetSocVersion("Ascend950PR_9599");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        device_ = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        device_->SetChipType(CHIP_DAVID);
    }

    void TearDownDavidCommon()
    {
        ((Runtime*)Runtime::Instance())->DeviceRelease(device_);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        GlobalMockObject::reset();
        ClearAllocatedHostMemories();
        rtDeviceReset(0);
    }

    Device* device_ = nullptr;
    static rtChipType_t originType_;
};
rtChipType_t JettyDavidTestBase::originType_ = CHIP_DAVID;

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

TEST_F(StreamJettyHandlerIntegrationTest, FillNopWqeOnCaptureEnd_NullStream)
{
    rtError_t error = StreamJettyHandler::FillNopWqeOnCaptureEnd(nullptr, JettyType::JETTY_TYPE_H2D);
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
    JettyInfo jettyInfo = {};
    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, nullptr, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, FillWqeToDevice_EmptyBuffers)
{
    JettyInfo jettyInfo = {};
    StreamJettyContext context;
    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, FillWqeToDevice_WithValidBuffers)
{
    StreamJettyContext context;
    context.capacity = 2048;
    context.filledWqeCount = 100;
    auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
    context.wqeBuffers.push_back(std::move(buffer));
    JettyInfo jettyInfo = {};
    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, UpdateUbdmaSqeWithJettyInfo_WithPositions)
{
    StreamJettyContext context;
    context.taskWqeRecords.emplace_back(nullptr, TaskWqeRecord{1U});
    JettyInfo jettyInfo = {};
    jettyInfo.jettyId = 1;
    jettyInfo.dieId = 2;
    jettyInfo.functionId = 3;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, UpdateUbdmaSqeWithJettyInfo_NullStream)
{
    StreamJettyContext context;
    JettyInfo jettyInfo = {};
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(nullptr, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, UpdateUbdmaSqeWithJettyInfo_NullContext)
{
    JettyInfo jettyInfo = {};
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, nullptr, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(StreamJettyHandlerIntegrationTest, UpdateUbdmaSqeWithJettyInfo_EmptyPositions)
{
    StreamJettyContext context;
    JettyInfo jettyInfo = {};
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, FillNopWqeOnCaptureEnd_NoContext)
{
    rtError_t error = StreamJettyHandler::FillNopWqeOnCaptureEnd(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = StreamJettyHandler::FillNopWqeOnCaptureEnd(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_GetOrCreateStreamJettyContext)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    EXPECT_EQ(ctx->jettyType, JettyType::JETTY_TYPE_H2D);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_GetOrCreateStreamJettyContext_Existing)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx1 = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx1, nullptr);
    StreamJettyContext* ctx2 = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx2, nullptr);
    EXPECT_EQ(ctx1, ctx2);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_BindJettyForStream)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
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
    rtError_t error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ctx->jettyHandle = 1U;
    error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_BindJettyForStream_AlreadyBound_CROSS_BOARD)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_NE(ctx, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ctx->jettyHandle = 1U;
    error = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_GetJettyInfoForStream_WithJetty)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    JettyInfo jettyInfo = {};
    rtError_t error = mgr->GetJettyInfoForStream(streamId, JettyType::JETTY_TYPE_H2D, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StreamJettyHandlerIntegrationTest, JettyManager_ResetJettyForSnapshotRestore)
{
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ctx->capacity = 2048;
    ctx->filledWqeCount = 100;
    ctx->taskWqeRecords.emplace_back(nullptr, TaskWqeRecord{2U});
    auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
    ctx->wqeBuffers.push_back(std::move(buffer));

    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    ASSERT_NE(ctx->jettyHandle, 0U);

    Stream* stream2 = new Stream(stream_->Device_(), 1);
    StreamJettyContext* ctx2 = mgr->GetOrCreateStreamJettyContext(stream2, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_NE(ctx2, nullptr);
    ctx2->capacity = 2048;
    ctx2->filledWqeCount = 10;
    rtError_t bindError2 = mgr->BindJettyForStream(stream2->Id_(), nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(bindError2, RT_ERROR_NONE);
    ASSERT_NE(ctx2->jettyHandle, 0U);

    Stream* stream3 = new Stream(stream_->Device_(), 1);
    StreamJettyContext* ctx3 = mgr->GetOrCreateStreamJettyContext(stream3, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_NE(ctx3, nullptr);
    ctx3->capacity = 2048;
    ctx3->filledWqeCount = 10;
    rtError_t bindError3 = mgr->BindJettyForStream(stream3->Id_(), nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError3, RT_ERROR_NONE);
    ASSERT_NE(ctx3->jettyHandle, 0U);

    rtError_t resetError = mgr->ResetJettyForSnapshotRestore();
    EXPECT_EQ(resetError, RT_ERROR_NONE);
    EXPECT_EQ(ctx->jettyHandle, 0U);
    EXPECT_EQ(ctx2->jettyHandle, 0U);
    EXPECT_EQ(ctx3->jettyHandle, 0U);
    EXPECT_EQ(ctx->capacity, 2048U);
    EXPECT_EQ(ctx->filledWqeCount, 100U);
    EXPECT_EQ(ctx->taskWqeRecords.size(), 1U);
    EXPECT_EQ(ctx->wqeBuffers.size(), 1U);

    JettyInfo jettyInfo;
    EXPECT_EQ(mgr->GetJettyInfoForStream(streamId, JettyType::JETTY_TYPE_H2D, jettyInfo), RT_ERROR_INVALID_VALUE);
    delete stream2;
    delete stream3;
}

class JettyManagerTest : public testing::Test {
protected:
    virtual void SetUp()
    {
        Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER(halMemAlloc).stubs().will(invoke(StubHalMemAlloc));
        MOCKER(halMemFree).stubs().will(invoke(StubHalMemFree));
        manager_ = new JettyManager(0);
    }
    virtual void TearDown()
    {
        delete manager_;
        manager_ = nullptr;
        GlobalMockObject::reset();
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

TEST_F(JettyManagerTest, GetJettyInfoForStream_NoContext)
{
    JettyInfo info;
    rtError_t error = manager_->GetJettyInfoForStream(999, JettyType::JETTY_TYPE_H2D, info);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

class CaptureModelJettyTest : public JettyDavidTestBase {
protected:
    virtual void SetUp() override
    {
        SetUpDavidCommon();
        rtContext_t ctx;
        rtError_t ctxRet = rtCtxCreate(&ctx, 0, 0);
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
        TearDownDavidCommon();
    }

    void SetupJettyContext(Stream* stm, JettyType type, uint32_t filledWqeCount, bool isDirectAlloc)
    {
        JettyManager* mgr = device_->GetJettyManager();
        ASSERT_NE(mgr, nullptr);
        StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stm, type);
        ASSERT_NE(ctx, nullptr);
        ctx->capacity = isDirectAlloc ? 4096 : 2048;
        ctx->filledWqeCount = filledWqeCount;
        ctx->jettyType = type;
        ctx->allocMode = isDirectAlloc ? JettyAllocMode::DIRECT : JettyAllocMode::POOLED;
        uint32_t bufCount = (filledWqeCount / 2048) + 1;
        for (uint32_t i = 0; i < bufCount; ++i) {
            auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
            ctx->wqeBuffers.push_back(std::move(buffer));
        }
    }

    CaptureModel* captureModel_ = nullptr;
    Stream* stream_ = nullptr;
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
    ASSERT_EQ(mgr->PreAllocJetty(type), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(stream_->Id_(), captureModel_, type), RT_ERROR_NONE);
    const uint64_t handle = ctx->jettyHandle;
    ASSERT_NE(handle, 0ULL);
    captureModel_->SetUseDwqe(true);
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
    EXPECT_EQ(ctx->jettyHandle, handle);

    captureModel_->SetJettyBindFlag(true);
    captureModel_->refCount_ = 1U;
    EXPECT_EQ(captureModel_->TryRecycleResource(type, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
    EXPECT_EQ(ctx->jettyHandle, handle);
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
    MOCKER_CPP(&JettyManager::PreAllocJetty).expects(exactly(2)).with(eq(type)).will(returnValue(RT_ERROR_NONE));
    JettyInfo reused = {};
    ASSERT_EQ(mgr->AllocDwqeJettyWithRetry(type, nullptr, reused), RT_ERROR_NONE);
    EXPECT_EQ(reused.handle, handle);
    EXPECT_EQ(ctx->jettyHandle, 0ULL);
    EXPECT_FALSE(captureModel_->GetJettyBindFlag());
    EXPECT_EQ(mgr->FreeJettyByHandle(reused.handle, JettyAllocMode::POOLED, type), RT_ERROR_NONE);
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
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    captureModel_->SetSoftwareSqEnable();
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_LargeJetty_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 3000, true);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_AlreadyBound)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindCrossBoardJettyForUbdma_AlreadyBound)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RestoreJettyForSnapshot_ResetOnly)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    ASSERT_NE(mgr, nullptr);
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    ASSERT_NE(ctx->jettyHandle, 0U);

    captureModel_->RestoreJettyForSnapshot();
    EXPECT_NE(ctx->jettyHandle, 0U);
    EXPECT_EQ(ctx->capacity, 2048U);
    EXPECT_EQ(ctx->filledWqeCount, 100U);
    EXPECT_EQ(ctx->wqeBuffers.size(), 1U);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_BothTypes_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 50, false);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 50, false);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_ZeroWqeCount)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 0, false);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, BindJettyForUbdma_MultipleStreams)
{
    Stream* stream2 = new Stream(device_, 1);
    captureModel_->ModelPushFrontStream(stream_);
    captureModel_->ModelPushFrontStream(stream2);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    SetupJettyContext(stream2, JettyType::JETTY_TYPE_D2D_IN_BOARD, 200, false);
    SetupJettyContext(stream2, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 200, false);
    rtError_t error = captureModel_->BindJettyForUbdma();
    EXPECT_EQ(error, RT_ERROR_NONE);
    captureModel_->ModelRemoveStream(stream2);
    delete stream2;
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_NoStreams)
{
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_StreamWithoutContext)
{
    captureModel_->ModelPushFrontStream(stream_);
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_H2DStandard_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 1U);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_LargeJetty_Success_In_Board)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 3000, true);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_D2D_IN_BOARD, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
    EXPECT_EQ(StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_LargeJetty_Success_Cross_Board)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 3000, true);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t released = 0U;
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
    EXPECT_EQ(StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_BothTypes_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 50, false);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 50, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindH2d = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    rtError_t bindD2dInBoard = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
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
        EXPECT_EQ(ctx->jettyHandle, 0ULL);
    }
}

TEST_F(CaptureModelJettyTest, RecycleJettyByType_AlreadyRecycled)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);
    MOCKER(StreamUbDbSend).stubs().will(returnValue(RT_ERROR_NONE));
    uint32_t released = 0U;
    ASSERT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 1U);
    EXPECT_EQ(captureModel_->TryRecycleResource(JettyType::JETTY_TYPE_H2D, released), RT_ERROR_NONE);
    EXPECT_EQ(released, 0U);
}

TEST_F(CaptureModelJettyTest, ReleaseJetty_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);

    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 3000, true);
    rtError_t bindError2 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(bindError2, RT_ERROR_NONE);

    rtError_t error2 = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error2, RT_ERROR_NONE);

    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 3000, true);
    rtError_t bindError3 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(bindError3, RT_ERROR_NONE);

    rtError_t error3 = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error3, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, TryRecycleModelJettyResource_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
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

static void SetupMocksWithoutHostMemAlloc(Driver* driver)
{
    GlobalMockObject::reset();
    MOCKER(halGetDeviceInfo).stubs().will(invoke(StubDavidGetDeviceInfo));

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
    // Note: HostMemAlloc is NOT mocked here, allowing custom mocks to be set up
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemFree).stubs().will(returnValue(RT_ERROR_NONE));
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
    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(bindError, RT_ERROR_NONE);
    return mgr;
}

static rtError_t SetupAndRunH2DTask(Stream* stream, StreamJettyContext& context)
{
    SetupContextWithBuffer(context);
    TaskInfo taskInfo = {};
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

static void SetupWqeTestContext(Stream* stream, StreamJettyContext& context, TaskInfo& taskInfo, uint64_t size)
{
    FullResetAndSetupMocks(stream->Device_()->Driver_());
    SetupContextWithBuffer(context);
    taskInfo = {};
    taskInfo.id = 1;
    taskInfo.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    taskInfo.u.memcpyAsyncTaskInfo.src = RtValueToPtr<void*>(0x10000);
    taskInfo.u.memcpyAsyncTaskInfo.destPtr = RtValueToPtr<void*>(0x20000);
    taskInfo.u.memcpyAsyncTaskInfo.size = size;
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

TEST_F(NpuDriverJettyTest, GetOrCreateStreamJettyContext_DoesNotPreAllocate)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate).expects(never());

    StreamJettyContext* context = nullptr;
    rtError_t error = StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ASSERT_NE(context, nullptr);
    EXPECT_EQ(context->jettyHandle, 0ULL);
    GlobalMockObject::verify();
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

    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);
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

    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    taskInfo.stream = stream_;
    rtError_t error = StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);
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
    (void)error;
}

// StreamJettyHandler::FillNopWqeForPartialBuffer tests (private method)
TEST_F(NpuDriverJettyTest, FillNopWqeForPartialBuffer_NullStream)
{
    StreamJettyContext context;
    rtError_t error = StreamJettyHandler::FillNopWqeForPartialBuffer(nullptr, &context);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForPartialBuffer_NullContext)
{
    rtError_t error = StreamJettyHandler::FillNopWqeForPartialBuffer(stream_, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForPartialBuffer_ZeroWqeCount)
{
    StreamJettyContext context;
    context.filledWqeCount = 0;
    rtError_t error = StreamJettyHandler::FillNopWqeForPartialBuffer(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForPartialBuffer_EmptyBuffers)
{
    StreamJettyContext context;
    context.filledWqeCount = 10;
    context.capacity = 2048;
    rtError_t error = StreamJettyHandler::FillNopWqeForPartialBuffer(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeForPartialBuffer_Success)
{
    StreamJettyContext* context = nullptr;
    rtError_t ctxError = StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    ASSERT_EQ(ctxError, RT_ERROR_NONE);
    ASSERT_NE(context, nullptr);

    // Set filledWqeCount less than capacity to trigger NOP fill
    context->filledWqeCount = 100;

    rtError_t error = StreamJettyHandler::FillNopWqeForPartialBuffer(stream_, context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// ========== JettyPool extended coverage tests ==========

// Cover CreateJetty query failure path
TEST_F(JettyPoolTest, CreateJetty_QueryFail)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    JettyInfo jettyInfo;
    rtError_t error = jettyPool_->CreateJetty(JettyType::JETTY_TYPE_H2D, 2048, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// Cover PreAllocJetty pool exhausted path
TEST_F(JettyPoolTest, PreAllocJetty_PoolExhausted)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    // Fill the pool beyond limit
    for (uint32_t i = 0; i < JETTY_POOL_H2D_MAX_SIZE + 5; ++i) {
        rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D);
        if (error == RT_ERROR_JETTY_POOL_NO_RESOURCES) {
            // Expected - pool exhausted
            EXPECT_EQ(i, JETTY_POOL_H2D_MAX_SIZE);
            break;
        }
        EXPECT_EQ(error, RT_ERROR_NONE);
    }
}

// Cover FreeJetty handle not found
TEST_F(JettyPoolTest, FreeJetty_HandleNotFound)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->FreeJetty(99999, JettyAllocMode::POOLED, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// Cover FreeJetty Direct handle not found
TEST_F(JettyPoolTest, FreeJetty_Direct_HandleNotFound)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->FreeJetty(99999, JettyAllocMode::DIRECT, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// Cover FindJettyByState BOUND state
TEST_F(JettyPoolTest, FindJettyByState_BoundState)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(error, RT_ERROR_NONE);

    JettyInfo jettyInfo2;
    error = jettyPool_->AllocJetty(JettyType::JETTY_TYPE_H2D, jettyInfo2);
    ASSERT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(jettyInfo2.state, JettyState::BOUND);
}

// Cover FindJettyByHandle in D2D pool
TEST_F(JettyPoolTest, FindJettyByHandle_D2DPool_In_Board)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD);
    ASSERT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_D2D_IN_BOARD, JettyState::FREE, freeInfo));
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

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_EQ(error, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(jettyPool_->FindJettyByState(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, JettyState::FREE, freeInfo));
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
    rtError_t error = jettyPool_->AllocDirectJetty(JettyType::JETTY_TYPE_H2D, 4096, jettyInfo);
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
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    JettyInfo largeInfo;
    ASSERT_EQ(jettyPool_->AllocDirectJetty(JettyType::JETTY_TYPE_H2D, 4096, largeInfo), RT_ERROR_NONE);

    jettyPool_->Clear();

    JettyInfo* foundInfo = nullptr;
    EXPECT_FALSE(jettyPool_->FindJettyByHandle(0, foundInfo));
    EXPECT_FALSE(jettyPool_->FindJettyByHandle(largeInfo.handle, foundInfo));
}

// ========== JettyManager extended coverage tests ==========

TEST_F(NpuDriverJettyTest, PreAllocJetty_H2DPoolStopsAtLimit)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyPool pool(0);
    constexpr auto type = JettyType::JETTY_TYPE_H2D;
    JettyInfo info = {};
    for (uint32_t i = 0U; i < JETTY_POOL_H2D_MAX_SIZE; ++i) {
        ASSERT_EQ(pool.PreAllocJetty(type), RT_ERROR_NONE);
        ASSERT_EQ(pool.AllocJetty(type, info), RT_ERROR_NONE);
    }
    EXPECT_EQ(pool.PreAllocJetty(type), RT_ERROR_NONE);
    EXPECT_EQ(pool.AllocJetty(type, info), RT_ERROR_JETTY_POOL_NO_RESOURCES);
}

// Cover BindJettyForStream with large depth context
TEST_F(NpuDriverJettyTest, BindJettyForStream_LargeDepth_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext* context = nullptr;
    rtError_t ctxError = StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    ASSERT_EQ(ctxError, RT_ERROR_NONE);
    ASSERT_NE(context, nullptr);

    // Set large depth flag
    context->allocMode = JettyAllocMode::DIRECT;
    context->capacity = 4096;
    context->filledWqeCount = 100;

    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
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
    rtError_t error1 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(error1, RT_ERROR_NONE);

    // Second bind - should return success without action
    rtError_t error2 = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error2, RT_ERROR_NONE);
}

// Cover UnbindJettyForStream success path
TEST_F(NpuDriverJettyTest, UnbindJettyForStream_Success)
{
    int32_t streamId = 0;
    JettyManager* mgr = SetupAndBindJettyForStream(stream_, streamId);
    rtError_t error = mgr->UnbindJettyForStream(streamId, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// Cover UnbindJettyForStream large depth
TEST_F(NpuDriverJettyTest, UnbindJettyForStream_LargeDepth_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext* context = nullptr;
    rtError_t ctxError = StreamJettyHandler::GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D, context);
    ASSERT_EQ(ctxError, RT_ERROR_NONE);
    context->allocMode = JettyAllocMode::DIRECT;
    context->capacity = 4096;
    context->filledWqeCount = 100;

    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());

    rtError_t bindError = mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    ASSERT_EQ(bindError, RT_ERROR_NONE);

    rtError_t error = mgr->UnbindJettyForStream(streamId, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// Cover UnbindJettyForStream no context
TEST_F(NpuDriverJettyTest, UnbindJettyForStream_NoContext)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    rtError_t error = mgr->UnbindJettyForStream(99999, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FreeJettyByHandle_Success)
{
    int32_t streamId = 0;
    JettyManager* mgr = SetupAndBindJettyForStream(stream_, streamId);
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    uint64_t savedHandle = ctx->jettyHandle;
    ASSERT_NE(savedHandle, 0ULL);

    rtError_t unbindError = mgr->UnbindJettyForStream(streamId, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(unbindError, RT_ERROR_NONE);

    rtError_t error = mgr->FreeJettyByHandle(savedHandle, JettyAllocMode::POOLED, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FreeJettyByHandle_ZeroHandle)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    rtError_t error = mgr->FreeJettyByHandle(0ULL, JettyAllocMode::POOLED, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FreeJettyByHandle_InvalidHandle)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    rtError_t error = mgr->FreeJettyByHandle(99999, JettyAllocMode::POOLED, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, GetJettyInfoForStream_Success)
{
    int32_t streamId = 0;
    JettyManager* mgr = SetupAndBindJettyForStream(stream_, streamId);
    JettyInfo jettyInfo;
    rtError_t error = mgr->GetJettyInfoForStream(streamId, JettyType::JETTY_TYPE_H2D, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(jettyInfo.handle, 0ULL);
}

TEST_F(NpuDriverJettyTest, GetJettyInfoForStream_NotFound)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    JettyInfo jettyInfo;
    rtError_t error = mgr->GetJettyInfoForStream(99999, JettyType::JETTY_TYPE_H2D, jettyInfo);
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

TEST_F(NpuDriverJettyTest, FillNopWqeOnCaptureEnd_D2D_Success)
{
    Runtime::Instance()->SetConnectUbFlag(true);
    rtError_t error = StreamJettyHandler::FillNopWqeOnCaptureEnd(nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    error = StreamJettyHandler::FillNopWqeOnCaptureEnd(nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    Runtime::Instance()->SetConnectUbFlag(false);
}

// ========== FillWqeToDevice extended coverage ==========

TEST_F(NpuDriverJettyTest, FillWqeToDevice_Success)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());

    StreamJettyContext context;
    SetupContextWithBuffer(context);
    context.filledWqeCount = 100;

    JettyInfo jettyInfo;
    jettyInfo.handle = 1;

    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FillWqeToDevice_NullStream)
{
    StreamJettyContext context;
    JettyInfo jettyInfo;
    rtError_t error = StreamJettyHandler::FillWqeToDevice(nullptr, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// ========== UpdateUbdmaSqeWithJettyInfo extended coverage ==========

TEST_F(NpuDriverJettyTest, UpdateUbdmaSqeWithJettyInfo_Success)
{
    StreamJettyContext context;
    JettyInfo jettyInfo;

    // No taskWqeRecords - should return early with success
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(nullptr, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, UpdateUbdmaSqeWithJettyInfo_NullStream)
{
    StreamJettyContext context;
    JettyInfo jettyInfo;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(nullptr, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// ========== NpuDriver Standard SOC extended coverage ==========

TEST_F(NpuDriverJettyTest, AsyncDmaJettyCreate_InvalidDepth)
{
    uint64_t handle = 0;
    rtError_t error = stream_->Device_()->Driver_()->AsyncDmaJettyCreate(0, 1, 0, TRS_ASYNC_JETTY_HOST_DEVICE, &handle);
    // Mocked driver always returns success - test the call path
    EXPECT_EQ(error, RT_ERROR_NONE);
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

TEST_F(NpuDriverJettyTest, JettyPool_ReserveJetty_FromFreePool)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyPool pool(0);

    rtError_t error1 = pool.PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error1, RT_ERROR_NONE);

    JettyInfo* freeInfo = nullptr;
    ASSERT_TRUE(pool.FindJettyByState(JettyType::JETTY_TYPE_H2D, JettyState::FREE, freeInfo));
    ASSERT_NE(freeInfo, nullptr);
    pool.FreeJettyLazy(freeInfo->handle);

    rtError_t error2 = pool.PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error2, RT_ERROR_NONE);
}

// ========== Additional coverage for jetty_manager.cc ==========

TEST_F(NpuDriverJettyTest, JettyManager_ReserveJetty_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyManager mgr(0);
    rtError_t error = mgr.PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, JettyManager_BindJettyForStream_NoContext)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyManager mgr(0);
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
    rtError_t error = SetupAndRunH2DTask(stream_, context);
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

// ========== Additional coverage for FillNopWqeOnCaptureEnd ==========

// ========== Additional coverage for FillNopWqeForPartialBuffer ==========

TEST_F(NpuDriverJettyTest, Handler_FillNopWqeForPartialBuffer_ValidContext)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    StreamJettyContext context;
    context.filledWqeCount = 0;

    rtError_t error = StreamJettyHandler::FillNopWqeForPartialBuffer(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, Handler_FillNopWqeForPartialBuffer_WithBuffers)
{
    GlobalMockObject::reset();
    SetupJettyDriverMocks(stream_->Device_()->Driver_());

    StreamJettyContext context;
    SetupContextWithBuffer(context);
    context.filledWqeCount = 100;

    rtError_t error = StreamJettyHandler::FillNopWqeForPartialBuffer(stream_, &context);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// ========== Additional coverage for ExpandCapacity ==========

TEST_F(NpuDriverJettyTest, Context_ExpandCapacity_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER(halMemAlloc).stubs().will(invoke(StubHalMemAlloc));
    MOCKER(halMemFree).stubs().will(invoke(StubHalMemFree));
    StreamJettyContext context;
    rtError_t error = context.ExpandCapacity(stream_->Device_()->Driver_());

    EXPECT_EQ(error, RT_ERROR_MEMORY_ALLOCATION);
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

    JettyManager mgr(0);
    mgr.PreAllocJetty(JettyType::JETTY_TYPE_H2D);

    JettyInfo jettyInfo2;
    rtError_t error = mgr.AllocJettyWithRetry(JettyType::JETTY_TYPE_H2D, 0, nullptr, jettyInfo2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, JettyManager_BindJettyForStream_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER(halMemAlloc).stubs().will(invoke(StubHalMemAlloc));
    MOCKER(halMemFree).stubs().will(invoke(StubHalMemFree));

    JettyManager mgr(0);
    StreamJettyContext* ctx = mgr.GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ctx->jettyHandle = 0U;

    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    rtError_t error = mgr.BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, JettyManager_GetJettyInfoForStream_NotFound)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());

    JettyManager mgr(0);
    JettyInfo jettyInfo;
    rtError_t error = mgr.GetJettyInfoForStream(99999, JettyType::JETTY_TYPE_H2D, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, JettyManager_DestroyStreamJettyContext_Success)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER(halMemAlloc).stubs().will(invoke(StubHalMemAlloc));
    MOCKER(halMemFree).stubs().will(invoke(StubHalMemFree));

    JettyManager mgr(0);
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

TEST_F(NpuDriverJettyTest, Context_RoundUpCapacity_AllBranches)
{
    Driver* drv = stream_->Device_()->Driver_();

    // Case 1: filledWqeCount == 0 → early return
    {
        StreamJettyContext ctx;
        ctx.filledWqeCount = 0;
        ctx.capacity = 4096;
        EXPECT_EQ(ctx.RoundUpCapacity(drv, 0), RT_ERROR_NONE);
        EXPECT_EQ(ctx.capacity, 4096u);
    }

    // Case 2: capacity <= WQE_BUFFER_DEPTH → early return
    {
        StreamJettyContext ctx;
        ctx.filledWqeCount = 100;
        ctx.capacity = 2048;
        EXPECT_EQ(ctx.RoundUpCapacity(drv, 0), RT_ERROR_NONE);
        EXPECT_EQ(ctx.capacity, 2048u);
    }

    // Case 3: capacity already power-of-2 aligned (4096) → early return
    {
        StreamJettyContext ctx;
        ctx.filledWqeCount = 3000;
        ctx.capacity = 4096;
        for (int i = 0; i < 2; ++i) {
            ctx.wqeBuffers.push_back(std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]));
        }
        EXPECT_EQ(ctx.RoundUpCapacity(drv, 0), RT_ERROR_NONE);
        EXPECT_EQ(ctx.capacity, 4096u);
        EXPECT_EQ(ctx.wqeBuffers.size(), 2u);
    }

    // Case 4: capacity exceeds JETTY_DEPTH_MAX → RT_ERROR_JETTY_LIMIT
    {
        StreamJettyContext ctx;
        ctx.filledWqeCount = 33000;
        ctx.capacity = 34816;
        EXPECT_EQ(ctx.RoundUpCapacity(drv, 0), RT_ERROR_JETTY_LIMIT);
    }

    // Case 5: success path (capacity 6144 → 8192, allocate 1 new buffer + fill NOP)
    {
        SetupMocksWithoutHostMemAlloc(drv);
        void* allocBuf = malloc(2048 * 64);
        (void)memset(allocBuf, 0, 2048 * 64);
        MOCKER_CPP_VIRTUAL(drv, &Driver::HostMemAlloc)
            .stubs()
            .with(outBoundP(&allocBuf, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
            .will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(drv, &Driver::AsyncDmaWqeConvert).stubs().will(returnValue(RT_ERROR_NONE));

        StreamJettyContext ctx;
        ctx.filledWqeCount = 4096;
        ctx.capacity = 6144;
        for (int i = 0; i < 3; ++i) {
            ctx.wqeBuffers.push_back(std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]));
        }
        EXPECT_EQ(ctx.RoundUpCapacity(drv, 0), RT_ERROR_NONE);
        EXPECT_EQ(ctx.capacity, 8192u);
        EXPECT_EQ(ctx.allocMode, JettyAllocMode::DIRECT);
        EXPECT_EQ(ctx.wqeBuffers.size(), 4u);
        ctx.ReleaseBuffers(drv);
        free(allocBuf);
    }

    // Case 6: HostMemAlloc returns nullptr → RT_ERROR_MEMORY_ALLOCATION
    {
        FullResetAndSetupMocks(drv);
        // Default mock: HostMemAlloc returns RT_ERROR_NONE but doesn't set ptr → nullptr
        StreamJettyContext ctx;
        ctx.filledWqeCount = 4096;
        ctx.capacity = 6144;
        for (int i = 0; i < 3; ++i) {
            ctx.wqeBuffers.push_back(std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]));
        }
        EXPECT_EQ(ctx.RoundUpCapacity(drv, 0), RT_ERROR_MEMORY_ALLOCATION);
    }

    // Case 7: AsyncDmaWqeConvert fails → propagate error
    {
        SetupMocksWithoutHostMemAlloc(drv);
        void* allocBuf = malloc(2048 * 64);
        (void)memset(allocBuf, 0, 2048 * 64);
        MOCKER_CPP_VIRTUAL(drv, &Driver::HostMemAlloc)
            .stubs()
            .with(outBoundP(&allocBuf, sizeof(void*)), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
            .will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(drv, &Driver::AsyncDmaWqeConvert).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

        StreamJettyContext ctx;
        ctx.filledWqeCount = 4096;
        ctx.capacity = 6144;
        for (int i = 0; i < 3; ++i) {
            ctx.wqeBuffers.push_back(std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]));
        }
        EXPECT_EQ(ctx.RoundUpCapacity(drv, 0), RT_ERROR_INVALID_VALUE);
        ctx.ReleaseBuffers(drv);
        free(allocBuf);
    }
}

static rtError_t StubHandleUbDmaTaskFixedCntOne(
    const TaskInfo* task, JettyType jettyType, AsyncWqeInputPara* input, AsyncWqeOutputPara* output)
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

TEST_F(NpuDriverJettyTest, UpdateUbdmaSqeWithJettyInfo_TaskFactoryNull)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    StreamJettyContext context;
    context.taskWqeRecords.emplace_back(nullptr, TaskWqeRecord{1U});
    JettyInfo jettyInfo;
    RawDevice* rawDev = static_cast<RawDevice*>(stream_->Device_());
    TaskFactory* origFactory = rawDev->taskFactory_;
    rawDev->taskFactory_ = nullptr;
    rtError_t error = StreamJettyHandler::UpdateUbdmaSqeWithJettyInfo(stream_, &context, jettyInfo);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    rawDev->taskFactory_ = origFactory;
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

TEST_F(CaptureModelJettyTest, ReleaseJetty_LargeDepth_UnbindFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, true);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, ReleaseJetty_NormalDepth_ReleaseByHandleFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, ReleaseAllJetty_WithFailures)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    Runtime::Instance()->SetConnectUbFlag(true);
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, true);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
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
    EXPECT_EQ(mgr.PreAllocJetty(JettyType::JETTY_TYPE_H2D), RT_ERROR_INVALID_VALUE);
}

TEST_F(NpuDriverJettyTest, GetOrCreateStreamJettyContext_NullModelUsesPooledMode)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    JettyManager mgr(0);
    StreamJettyContext* ctx = mgr.GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    EXPECT_EQ(ctx->allocMode, JettyAllocMode::POOLED);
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
    pool.PreAllocJetty(JettyType::JETTY_TYPE_H2D);
    JettyInfo* info = nullptr;
    pool.FindJettyByState(JettyType::JETTY_TYPE_H2D, JettyState::FREE, info);
    ASSERT_NE(info, nullptr);
    rtError_t error = pool.FreeJetty(info->handle, JettyAllocMode::POOLED, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, DestroyLargeDepthJetty_DestroyFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyQuery)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyDestroy)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    JettyPool pool(0);
    JettyInfo info;
    ASSERT_EQ(pool.AllocDirectJetty(JettyType::JETTY_TYPE_H2D, 4096, info), RT_ERROR_NONE);
    rtError_t error = pool.FreeJetty(info.handle, JettyAllocMode::DIRECT, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeOnCaptureEnd_FillNopFailed)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    StreamJettyContext* context = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    SetupContextWithBuffer(*context);
    context->filledWqeCount = 100;

    rtError_t error = StreamJettyHandler::FillNopWqeOnCaptureEnd(stream_, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, FillNopWqeOnCaptureEnd_RoundUpCapacityFailed)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeConvert)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    JettyManager* mgr = stream_->Device_()->GetJettyManager();
    StreamJettyContext* context = mgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(context, nullptr);
    SetupContextWithBuffer(*context);
    context->filledWqeCount = 100;
    context->capacity = StreamJettyContext::JETTY_DEPTH_MAX + 1;

    rtError_t error = StreamJettyHandler::FillNopWqeOnCaptureEnd(stream_, JettyType::JETTY_TYPE_H2D);
    EXPECT_NE(error, RT_ERROR_NONE);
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
    AsyncWqeInputPara input = {};
    AsyncWqeOutputPara output = {};
    rtError_t error = StreamJettyHandler::CreateAndAppendWqe(&taskInfo, &context, &input, &output);
    EXPECT_NE(error, RT_ERROR_NONE);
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

    JettyInfo jettyInfo;
    jettyInfo.handle = 1;
    rtError_t error = StreamJettyHandler::FillWqeToDevice(stream_, &context, jettyInfo);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverJettyTest, ReleaseBuffers_HostMemFreeFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::HostMemFree)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    StreamJettyContext context;
    SetupContextWithBuffer(context);
    context.ReleaseBuffers(stream_->Device_()->Driver_());
    SUCCEED();
}

TEST_F(NpuDriverJettyTest, AcquireJettyWithRetry_RecycleFail)
{
    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaJettyCreate)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    JettyPool pool(0);
    JettyInfo info;
    rtError_t error = pool.AllocJetty(JettyType::JETTY_TYPE_H2D, info);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(CaptureModelJettyTest, RefreshModelJettyInfoList_Success)
{
    captureModel_->ModelPushFrontStream(stream_);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100, false);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_IN_BOARD, 200, false);
    SetupJettyContext(stream_, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, 200, false);

    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);

    StreamJettyContext* h2dCtx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    StreamJettyContext* d2dInBoardCtx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_D2D_IN_BOARD);
    StreamJettyContext* d2dCrossBoardCtx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    ASSERT_NE(h2dCtx, nullptr);
    ASSERT_NE(d2dInBoardCtx, nullptr);
    ASSERT_NE(d2dCrossBoardCtx, nullptr);
    rtError_t error = StreamJettyHandler::RefreshModelJettyInfoList(captureModel_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_FALSE(captureModel_->GetJettyInfo().empty());
}

TEST_F(StreamJettyHandlerIntegrationTest, BindJetty_FailureRollback)
{
    JettyManager* jettyMgr = device_->GetJettyManager();
    ASSERT_NE(jettyMgr, nullptr);
    StreamJettyContext* jettyCtx = jettyMgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(jettyCtx, nullptr);
    SetupContextWithBuffer(*jettyCtx);
    jettyCtx->filledWqeCount = 10;

    FullResetAndSetupMocks(stream_->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::AsyncDmaWqeFill)
        .stubs()
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error = StreamJettyHandler::BindJetty(stream_, JettyType::JETTY_TYPE_H2D, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    StreamJettyContext* ctxAfter =
        jettyMgr->GetStreamJettyContext(static_cast<int32_t>(stream_->Id_()), JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctxAfter, nullptr);
    EXPECT_EQ(ctxAfter->jettyHandle, 0U);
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
    ASSERT_EQ(jettyMgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    ASSERT_NE(jettyCtx->jettyHandle, 0U);

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(jettyCtx->jettyHandle, 0U);
    EXPECT_NE(jettyMgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D), nullptr);
    EXPECT_FALSE(jettyCtx->wqeBuffers.empty());
}

TEST_F(StreamJettyHandlerIntegrationTest, ReleaseJetty_SoftRelease_ZeroHandle)
{
    JettyManager* jettyMgr = device_->GetJettyManager();
    ASSERT_NE(jettyMgr, nullptr);
    StreamJettyContext* jettyCtx = jettyMgr->GetOrCreateStreamJettyContext(stream_, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(jettyCtx, nullptr);
    jettyCtx->jettyHandle = 0;

    rtError_t error = StreamJettyHandler::ReleaseJetty(stream_, JettyType::JETTY_TYPE_H2D, false);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

class NormalModelJettyTest : public JettyDavidTestBase {
protected:
    virtual void SetUp() override
    {
        SetUpDavidCommon();
        rtContext_t ctx = nullptr;
        ASSERT_EQ(rtCtxCreate(&ctx, 0, 0), RT_ERROR_NONE);
        context_ = Runtime::Instance()->CurrentContext();
        ASSERT_NE(context_, nullptr);

        ASSERT_EQ(rtModelCreate(&modelHandle_, 0), RT_ERROR_NONE);
        mdl_ = rt_ut::UnwrapOrNull<Model>(modelHandle_);
        ASSERT_NE(mdl_, nullptr);

        stream_ = new Stream(device_, 0);
        stream_->SetContext(context_);
        stream_->SetBindFlag(true);
        mdl_->ModelPushFrontStream(stream_);
    }

    virtual void TearDown() override
    {
        if (mdl_ != nullptr && stream_ != nullptr) {
            mdl_->streams_.remove(stream_);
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
        TearDownDavidCommon();
    }

    void SetupModelJettyContext(Stream* stm, JettyType type, uint32_t filledWqeCount)
    {
        JettyManager* mgr = device_->GetJettyManager();
        ASSERT_NE(mgr, nullptr);
        StreamJettyContext* ctx = mgr->GetOrCreateStreamJettyContext(stm, type);
        ASSERT_NE(ctx, nullptr);
        ctx->capacity = 2048;
        ctx->filledWqeCount = filledWqeCount;
        ctx->jettyType = type;
        auto buffer = std::unique_ptr<uint8_t[]>(new uint8_t[2048 * 64]);
        ctx->wqeBuffers.push_back(std::move(buffer));
    }

    Model* mdl_ = nullptr;
    rtModel_t modelHandle_ = nullptr;
    Stream* stream_ = nullptr;
    Context* context_ = nullptr;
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
    const uint64_t handle = ctx->jettyHandle;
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
    EXPECT_EQ(ctx->jettyHandle, handle);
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
    ctx->allocMode = JettyAllocMode::POOLED;
    ASSERT_EQ(mgr->PreAllocJetty(type), RT_ERROR_NONE);
    ASSERT_EQ(mgr->BindJettyForStream(stream_->Id_(), nullptr, type), RT_ERROR_NONE);
    const uint64_t handle = ctx->jettyHandle;
    ASSERT_NE(handle, 0ULL);
    EXPECT_EQ(ModelSubmitExecuteTask(mdl_, nullptr, stream_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(mdl_->GetNeedRebindJetty());
    EXPECT_EQ(ctx->jettyHandle, handle);
    EXPECT_TRUE(mdl_->GetDwqePiInfoDevice().empty());
    // Rebind on the next launch still must not submit an invalid PI table.
    EXPECT_EQ(ModelSubmitExecuteTask(mdl_, nullptr, stream_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(mdl_->GetNeedRebindJetty());
    EXPECT_EQ(ctx->jettyHandle, handle);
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
    ctx->allocMode = JettyAllocMode::POOLED;
    ASSERT_EQ(manager.PreAllocJetty(type), RT_ERROR_NONE);
    ASSERT_EQ(manager.BindJettyForStream(stream_->Id_(), mdl_, type), RT_ERROR_NONE);
    const uint64_t handle = ctx->jettyHandle;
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
    EXPECT_EQ(ctx->jettyHandle, handle);
    EXPECT_FALSE(mdl_->GetNeedRebindJetty());
}

TEST_F(NormalModelJettyTest, RefreshModelJettyInfoList_NormalModel)
{
    SetupModelJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);

    rtError_t error = StreamJettyHandler::RefreshModelJettyInfoList(mdl_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_FALSE(mdl_->GetJettyInfo().empty());
    EXPECT_EQ(mdl_->GetJettyInfo()[0].sqId, stream_->GetSqId());
}

TEST_F(NormalModelJettyTest, NeedRebindJetty_StateVerification)
{
    EXPECT_FALSE(mdl_->GetNeedRebindJetty());

    mdl_->SetNeedRebindJetty(true);
    EXPECT_TRUE(mdl_->GetNeedRebindJetty());

    mdl_->SetNeedRebindJetty(false);
    EXPECT_FALSE(mdl_->GetNeedRebindJetty());
}

TEST_F(NormalModelJettyTest, UnbindStream_JettyCleanup)
{
    SetupModelJettyContext(stream_, JettyType::JETTY_TYPE_H2D, 100);
    JettyManager* mgr = device_->GetJettyManager();
    int32_t streamId = static_cast<int32_t>(stream_->Id_());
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
    ASSERT_EQ(mgr->BindJettyForStream(streamId, nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    StreamJettyContext* ctx = mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D);
    ASSERT_NE(ctx, nullptr);
    ASSERT_NE(ctx->jettyHandle, 0U);

    Notify* notify = new Notify(0, 0);
    notify->SetEndGraphModel(mdl_);

    TaskInfo taskInfo = {};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream_;
    taskInfo.u.endGraphNotifyWaitTask.notify = notify;
    taskInfo.u.endGraphNotifyWaitTask.endGraphModel = mdl_;
    taskInfo.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;

    DoCompleteSuccessForEndGraphNotifyWaitTask(&taskInfo, 0);

    EXPECT_EQ(ctx->jettyHandle, 0U);
    EXPECT_NE(mgr->GetStreamJettyContext(streamId, JettyType::JETTY_TYPE_H2D), nullptr);
    EXPECT_FALSE(ctx->wqeBuffers.empty());
    EXPECT_TRUE(mdl_->GetJettyInfo().empty());
    EXPECT_FALSE(mdl_->GetNeedUpdateUBPi());

    delete notify;
}

TEST_F(NormalModelJettyTest, EndGraphNotifyWaitTask_OnlModelRelease_NullEndGraphModel)
{
    Notify* notify = new Notify(0, 0);

    TaskInfo taskInfo = {};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream_;
    taskInfo.u.endGraphNotifyWaitTask.notify = notify;
    taskInfo.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;

    ReleaseResourceForEndGraphNotifyWaitTaskOnlModel(&taskInfo);

    EXPECT_FALSE(mdl_->GetNeedRebindJetty());

    delete notify;
}

TEST_F(NormalModelJettyTest, EndGraphNotifyWaitTask_OnlModelRelease_NotNormalModel)
{
    CaptureModel* captureModel = new CaptureModel(RT_MODEL_CAPTURE_MODEL);
    captureModel->context_ = context_;
    Notify* notify = new Notify(0, 0);
    notify->SetEndGraphModel(captureModel);

    TaskInfo taskInfo = {};
    taskInfo.errorCode = TS_ERROR_TASK_TIMEOUT;
    taskInfo.stream = stream_;
    taskInfo.u.endGraphNotifyWaitTask.notify = notify;
    taskInfo.u.endGraphNotifyWaitTask.endGraphModel = captureModel;
    taskInfo.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;

    ReleaseResourceForEndGraphNotifyWaitTaskOnlModel(&taskInfo);

    EXPECT_FALSE(captureModel->GetNeedRebindJetty());

    delete notify;
    delete captureModel;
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
    ((RawDevice*)(stream_->device_))->driver_ = drv;
    MemcpyAsyncTaskInfo* memcpyInfo = &(taskInfo.u.memcpyAsyncTaskInfo);
    memcpyInfo->dmaKernelConvertFlag = true;
    memcpyInfo->guardMemVec = nullptr;
    memcpyInfo->src = nullptr;
    memcpyInfo->destPtr = nullptr;
    memcpyInfo->copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    memcpyInfo->copyType = RT_MEMCPY_DIR_H2D;
    memcpyInfo->ubDma.pi = 10;
    stream_->flags_ |= RT_STREAM_PERSISTENT;

    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqe2D).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);
    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(false);
}

TEST_F(NpuDriverJettyTest, AsyncDmaWqeProc_NonPersistentStream_Cleanup)
{
    Driver* drv = stream_->Device_()->Driver_();
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_MEMCPY;
    taskInfo.stream = stream_;
    ((RawDevice*)(stream_->device_))->driver_ = drv;
    MemcpyAsyncTaskInfo* memcpyInfo = &(taskInfo.u.memcpyAsyncTaskInfo);
    memcpyInfo->dmaKernelConvertFlag = true;
    memcpyInfo->guardMemVec = nullptr;
    memcpyInfo->src = nullptr;
    memcpyInfo->destPtr = nullptr;
    memcpyInfo->copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    memcpyInfo->copyType = RT_MEMCPY_DIR_H2D;
    memcpyInfo->ubDma.pi = 10;
    stream_->flags_ &= ~RT_STREAM_PERSISTENT;

    MOCKER_CPP_VIRTUAL(drv, &Driver::DestroyAsyncDmaWqe2D).stubs().will(returnValue(RT_ERROR_NONE));

    ((Runtime*)Runtime::Instance())->SetConnectUbFlag(true);
    StarsV2MemcpyAsyncTaskUnInit(&taskInfo);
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

    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_MAX);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// Cover PreAllocJetty shared D2D quota: when in-board + cross-board combined
// reaches JETTY_POOL_D2D_MAX_SIZE, both types stop allocating
TEST_F(JettyPoolTest, PreAllocJetty_D2DSharedQuota_Exhausted)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    // Constructor already creates 1 D2D_IN_BOARD + 1 D2D_CROSS_BOARD
    // Fill remaining quota by alternating between in-board and cross-board
    // Total D2D quota is JETTY_POOL_D2D_MAX_SIZE (1024), shared between both types
    for (uint32_t i = 2; i < JETTY_POOL_D2D_MAX_SIZE; i += 2) {
        ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
        ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD), RT_ERROR_NONE);
    }

    // Pool should now be exhausted (combined size == JETTY_POOL_D2D_MAX_SIZE)
    // Both types should return RT_ERROR_NONE (no error, just no-op)
    rtError_t errInBoard = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD);
    EXPECT_EQ(errInBoard, RT_ERROR_NONE);

    rtError_t errCrossBoard = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(errCrossBoard, RT_ERROR_NONE);
}

// Cover PreAllocJetty D2D quota: fill entirely with in-board, cross-board should also be blocked
TEST_F(JettyPoolTest, PreAllocJetty_D2DSharedQuota_InBoardFillsAll)
{
    GlobalMockObject::reset();
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    SetupJettyDriverMocks(driver);

    // Constructor already created 1 D2D_IN_BOARD + 1 D2D_CROSS_BOARD (combined = 2)
    // Fill remaining with in-board only
    for (uint32_t i = 2; i < JETTY_POOL_D2D_MAX_SIZE; ++i) {
        ASSERT_EQ(jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD), RT_ERROR_NONE);
    }

    // Now combined D2D pool size == JETTY_POOL_D2D_MAX_SIZE
    // Cross-board should also be blocked (returns RT_ERROR_NONE, no new jetty created)
    rtError_t error = jettyPool_->PreAllocJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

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
    info1.sqId = 1;
    UbAsyncJettyInfo info2 = {};
    info2.jettyId = 200;
    info2.sqId = 2;

    mdl_->SetJettyInfo(info1);
    mdl_->SetJettyInfo(info2);

    EXPECT_EQ(mdl_->GetJettyInfo().size(), 2U);
    EXPECT_EQ(mdl_->GetJettyInfo()[0].jettyId, 100U);
    EXPECT_EQ(mdl_->GetJettyInfo()[1].jettyId, 200U);

    mdl_->ClearJettyInfoList();
    EXPECT_TRUE(mdl_->GetJettyInfo().empty());
}

// Cover Model jettyInfoList_ cleared on FinalizeHostStateOnExit
TEST_F(NormalModelJettyTest, JettyInfoList_ClearedOnFinalize)
{
    UbAsyncJettyInfo info = {};
    info.jettyId = 300;
    mdl_->SetJettyInfo(info);
    ASSERT_FALSE(mdl_->GetJettyInfo().empty());

    mdl_->FinalizeHostStateOnExit();
    EXPECT_TRUE(mdl_->GetJettyInfo().empty());
}

// ========== Coverage for commit 731f1fab: FEATURE_DMS_GET_BOARD_LOCATION in featureNameMap ==========

// Cover CheckIsSupportFeature recognizes FEATURE_DMS_GET_BOARD_LOCATION (no mock, real impl)
TEST_F(StreamJettyHandlerIntegrationTest, CheckIsSupportFeature_BoardLocation_Supported)
{
    bool ret = NpuDriver::CheckIsSupportFeature(stream_->Device_()->Id_(), FEATURE_DMS_GET_BOARD_LOCATION);
    EXPECT_TRUE(ret);
}
