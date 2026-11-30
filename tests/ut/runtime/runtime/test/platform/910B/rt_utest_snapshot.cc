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
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include <thread>
#include "memcpy_c.hpp"
#define private public
#define protected public
#include "context.hpp"
#include "runtime.hpp"
#include "raw_device.hpp"
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "rts_snapshot.h"
#include "global_state_manager.hpp"
#include "api_decorator.hpp"
#include "snapshot_process_helper.hpp"
#include "device_snapshot.hpp"
#include "npu_driver.hpp"
#include "program.hpp"
#include "binary_loader.hpp"
#include "aicpu_dfx.hpp"
#include "stream.hpp"
#include "arg_loader.hpp"
#include "printf.hpp"
#undef private
#undef protected

using namespace testing;
using namespace cce::runtime;

class SnapshotTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        rtError_t error = rtSetDevice(0);
        ASSERT_EQ(error, RT_ERROR_NONE);

        GlobalStateManager::SnapShotVersionInfo versionInfo;
        versionInfo.runtimeApiVersion = __HAL_API_VERSION;
        versionInfo.driverApiVersion = __HAL_API_VERSION;
        versionInfo.isValid = true;
        GlobalStateManager::GetInstance().SetSnapShotVersionInfo(versionInfo);

        device_ = Runtime::Instance()->GetDevice(0, 0);
        ASSERT_NE(device_, nullptr);
        savedCustomProcess_ = device_->GetHasCustomProcess();

        deviceSnapshot_ = new (std::nothrow) DeviceSnapshot(device_);
        ASSERT_NE(deviceSnapshot_, nullptr);

        eventPool_ = new (std::nothrow) EventExpandingPool(device_);
        ASSERT_NE(eventPool_, nullptr);
    }

    virtual void TearDown()
    {
        // Resource-failure tests leave FAILED; wake background threads before releasing the device.
        GlobalStateManager::GetInstance().ForceUnlocked();
        DELETE_O(deviceSnapshot_);
        DELETE_O(eventPool_);
        if (device_ != nullptr) {
            device_->SetHasCustomProcess(savedCustomProcess_);
        }
        rtDeviceReset(0);
        GlobalStateManager::GetInstance().ClearSnapShotVersionInfo();
        GlobalMockObject::verify();
    }

    bool savedCustomProcess_{false};
    Device* device_{nullptr};
    DeviceSnapshot* deviceSnapshot_{nullptr};
    EventExpandingPool* eventPool_{nullptr};
};

namespace {
void* g_eventPoolAllocAddr = nullptr;
void* g_eventPoolHostAddr = nullptr;
rtMemType_t g_eventPoolExpectedMemType = RT_MEMORY_DEFAULT;
uint32_t g_eventPoolTargetFreeCount = 0U;

rtError_t EventPoolDevMemAllocStub(
    Driver*, void** dptr, uint64_t, rtMemType_t type, uint32_t, DevMemBackupType, const DevMemAllocConfig*)
{
    EXPECT_EQ(type, g_eventPoolExpectedMemType);
    *dptr = g_eventPoolAllocAddr;
    return RT_ERROR_NONE;
}

rtError_t EventPoolPcieHostRegisterStub(Driver*, void*, uint64_t, uint32_t, void*& outAddr)
{
    outAddr = g_eventPoolHostAddr;
    return RT_ERROR_NONE;
}

rtError_t EventPoolDevMemFreeStub(Driver*, void* dptr, uint32_t)
{
    if (dptr == g_eventPoolAllocAddr) {
        g_eventPoolTargetFreeCount++;
    }
    return RT_ERROR_NONE;
}

rtError_t EventPoolMemSetSyncStub(Driver*, const void* devPtr, uint64_t, uint32_t value, uint64_t count)
{
    EXPECT_EQ(value, 0U);
    if (count == sizeof(uint8_t)) {
        *const_cast<uint8_t*>(static_cast<const uint8_t*>(devPtr)) = 0U;
    }
    return RT_ERROR_NONE;
}
} // namespace

class SnapshotRestoreStreamTest : public SnapshotTest, public WithParamInterface<bool> {};

TEST_P(SnapshotRestoreStreamTest, RestoresAllRangesOnDeviceStreamWithoutBusinessContext)
{
    uint8_t first[3] = {};
    uint8_t second[5] = {};
    std::unique_ptr<uint8_t[]> backup(new uint8_t[sizeof(first) + sizeof(second)]{});
    const uint8_t* const host = backup.get();
    deviceSnapshot_->AddOpVirtualAddr(first, sizeof(first));
    deviceSnapshot_->AddOpVirtualAddr(second, sizeof(second));
    deviceSnapshot_->SetOpBackUpAddr(backup);
    Stream controlStream(device_, 0);
    Stream* const primary = device_->PrimaryStream_();
    ASSERT_NE(primary, nullptr);
    Stream* const selected = GetParam() ? primary : &controlStream;
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).expects(once()).with(eq(primary)).will(returnValue(selected));
    MOCKER(MemcopyAsync)
        .expects(once())
        .with(
            eq(static_cast<void*>(first)), eq(static_cast<uint64_t>(sizeof(first))), eq(static_cast<const void*>(host)),
            eq(static_cast<uint64_t>(sizeof(first))), eq(RT_MEMCPY_HOST_TO_DEVICE), eq(selected))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(MemcopyAsync)
        .expects(once())
        .with(
            eq(static_cast<void*>(second)), eq(static_cast<uint64_t>(sizeof(second))),
            eq(static_cast<const void*>(host + sizeof(first))), eq(static_cast<uint64_t>(sizeof(second))),
            eq(RT_MEMCPY_HOST_TO_DEVICE), eq(selected))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(selected, &Stream::Synchronize).expects(once()).will(returnValue(RT_ERROR_NONE));

    rtError_t result = RT_ERROR_INVALID_VALUE;
    std::thread worker([&] {
        EXPECT_EQ(Runtime::Instance()->CurrentContext(), nullptr);
        result = deviceSnapshot_->OpMemoryRestore();
    });
    worker.join();
    EXPECT_EQ(result, RT_ERROR_NONE);
    EXPECT_EQ(deviceSnapshot_->GetOpBackUpAddr().get(), host);
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(ControlAndPrimary, SnapshotRestoreStreamTest, Values(false, true));

TEST_F(SnapshotTest, OpMemoryRestoreEmptySkipsStreamAndCopy)
{
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).expects(never());
    MOCKER(MemcopyAsync).expects(never());
    EXPECT_EQ(deviceSnapshot_->OpMemoryRestore(), RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, OpMemoryRestoreMissingBackupRejectsBeforeSelectingStream)
{
    uint8_t destination = 0U;
    deviceSnapshot_->AddOpVirtualAddr(&destination, sizeof(destination));
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream).expects(never());
    MOCKER(MemcopyAsync).expects(never());
    EXPECT_EQ(deviceSnapshot_->OpMemoryRestore(), RT_ERROR_INVALID_VALUE);
    GlobalMockObject::verify();
}

class SnapshotRestoreFailureTest : public SnapshotTest, public WithParamInterface<int32_t> {};

TEST_P(SnapshotRestoreFailureTest, StreamCopyOrSynchronizeErrorIsPropagated)
{
    uint8_t destination = 0U;
    std::unique_ptr<uint8_t[]> backup(new uint8_t[sizeof(destination)]{});
    deviceSnapshot_->AddOpVirtualAddr(&destination, sizeof(destination));
    deviceSnapshot_->SetOpBackUpAddr(backup);
    Stream* const primary = device_->PrimaryStream_();
    ASSERT_NE(primary, nullptr);
    const int32_t failure = GetParam(); // 0: missing stream; 1: copy; 2: synchronization.
    MOCKER_CPP_VIRTUAL(device_, &Device::GetCtrlSQStream)
        .expects(once())
        .with(eq(primary))
        .will(returnValue(failure == 0 ? static_cast<Stream*>(nullptr) : primary));
    if (failure == 0) {
        MOCKER(MemcopyAsync).expects(never());
    } else {
        MOCKER(MemcopyAsync).expects(once()).will(returnValue(failure == 1 ? RT_ERROR_DRV_ERR : RT_ERROR_NONE));
    }
    if (failure == 2) {
        MOCKER_CPP_VIRTUAL(primary, &Stream::Synchronize)
            .expects(once())
            .will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    } else {
        MOCKER_CPP_VIRTUAL(primary, &Stream::Synchronize).expects(never());
    }
    const rtError_t expected =
        failure == 0 ? RT_ERROR_STREAM_NULL : (failure == 1 ? RT_ERROR_DRV_ERR : RT_ERROR_STREAM_SYNC_TIMEOUT);
    EXPECT_EQ(deviceSnapshot_->OpMemoryRestore(), expected);
    EXPECT_EQ(destination, 0U);
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(Dependencies, SnapshotRestoreFailureTest, Values(0, 1, 2));

TEST_F(SnapshotTest, EventPoolPcieBarSupportedUsesP2pMemory)
{
    uint8_t buffer[16] = {};
    uint32_t capability = RT_CAPABILITY_SUPPORT;
    g_eventPoolAllocAddr = buffer;
    g_eventPoolHostAddr = buffer;
    g_eventPoolExpectedMemType = RT_MEMORY_P2P_HBM;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .expects(once())
        .with(mockcpp::any(), outBound(capability), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    EventExpandingPool pool(device_);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(invoke(EventPoolDevMemAllocStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister)
        .expects(once())
        .will(invoke(EventPoolPcieHostRegisterStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostUnRegister)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemFree).expects(once()).will(returnValue(RT_ERROR_NONE));

    void* const addr = EventExpandingPool::MallocBufferForEvent(sizeof(buffer), &pool);
    EXPECT_EQ(addr, buffer);
    EventExpandingPool::FreeBufferForEvent(addr, &pool);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, EventPoolPcieBarUnsupportedKeepsDdrMemory)
{
    uint8_t buffer[16] = {};
    uint32_t capability = RT_CAPABILITY_NOT_SUPPORT;
    g_eventPoolAllocAddr = buffer;
    g_eventPoolExpectedMemType = RT_MEMORY_DDR;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .expects(once())
        .with(mockcpp::any(), outBound(capability), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    EventExpandingPool pool(device_);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(invoke(EventPoolDevMemAllocStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister).expects(never());
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostUnRegister).expects(never());
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemFree).expects(once()).will(returnValue(RT_ERROR_NONE));

    void* const addr = EventExpandingPool::MallocBufferForEvent(sizeof(buffer), &pool);
    EXPECT_EQ(addr, buffer);
    EventExpandingPool::FreeBufferForEvent(addr, &pool);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, FreeEventIdClearsValueBeforeReturningId)
{
    enum class Case { Bar, Device, ClearFailure, InvalidId };
    for (const Case test : {Case::Bar, Case::Device, Case::ClearFailure, Case::InvalidId}) {
        SCOPED_TRACE(static_cast<int>(test));
        uint8_t buffer[16] = {};
        const bool bar = test == Case::Bar || test == Case::InvalidId;
        const bool retained = test == Case::ClearFailure || test == Case::InvalidId;
        uint32_t capability = bar ? RT_CAPABILITY_SUPPORT : RT_CAPABILITY_NOT_SUPPORT;
        g_eventPoolAllocAddr = buffer;
        g_eventPoolHostAddr = buffer;
        g_eventPoolExpectedMemType = bar ? RT_MEMORY_P2P_HBM : RT_MEMORY_DDR;
        g_eventPoolTargetFreeCount = 0U;
        MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
            .expects(once())
            .with(mockcpp::any(), outBound(capability), eq(false))
            .will(returnValue(RT_ERROR_NONE));
        {
            EventExpandingPool pool(device_);
            MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
                .stubs()
                .will(invoke(EventPoolDevMemAllocStub));
            MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemFree).stubs().will(invoke(EventPoolDevMemFreeStub));
            if (bar) {
                MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister)
                    .expects(once())
                    .will(invoke(EventPoolPcieHostRegisterStub));
                MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostUnRegister)
                    .expects(once())
                    .will(returnValue(RT_ERROR_NONE));
                MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync)
                    .expects(once())
                    .will(returnValue(RT_ERROR_NONE));
            } else {
                MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister).expects(never());
                MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostUnRegister).expects(never());
                if (test == Case::ClearFailure) {
                    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync)
                        .expects(exactly(2))
                        .will(returnValue(RT_ERROR_NONE))
                        .then(returnValue(RT_ERROR_DRV_ERR));
                } else {
                    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync)
                        .expects(exactly(2))
                        .will(invoke(EventPoolMemSetSyncStub));
                }
            }
            void* addr = nullptr;
            int32_t id = INVALID_EVENT_ID;
            ASSERT_EQ(pool.AllocAndInsertEvent(&addr, &id), RT_ERROR_NONE);
            *static_cast<uint8_t*>(addr) = 1U;
            pool.FreeEventId(test == Case::InvalidId ? INT32_MIN : id);
            EXPECT_EQ(*static_cast<uint8_t*>(addr), retained ? 1U : 0U);
            EXPECT_EQ(pool.eventAllocator_[0]->GetItemById(0, false), retained ? addr : nullptr);
            EXPECT_EQ(pool.eventIdCount_, EVENT_INIT_VALUE + (retained ? 1 : 0));
            EXPECT_EQ(g_eventPoolTargetFreeCount, 0U);
        }
        GlobalMockObject::verify();
    }
}

TEST_F(SnapshotTest, EventPoolRejectsDifferentPcieHostAddress)
{
    uint8_t deviceBuffer[16] = {};
    uint8_t hostBuffer[16] = {};
    uint32_t capability = RT_CAPABILITY_SUPPORT;
    g_eventPoolAllocAddr = deviceBuffer;
    g_eventPoolHostAddr = hostBuffer;
    g_eventPoolExpectedMemType = RT_MEMORY_P2P_HBM;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .expects(once())
        .with(mockcpp::any(), outBound(capability), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    EventExpandingPool pool(device_);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(invoke(EventPoolDevMemAllocStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister)
        .expects(once())
        .will(invoke(EventPoolPcieHostRegisterStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync).expects(never());
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostUnRegister)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemFree).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(EventExpandingPool::MallocBufferForEvent(sizeof(deviceBuffer), &pool), nullptr);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, EventPoolPcieAllocationFailureSkipsRegistration)
{
    uint32_t capability = RT_CAPABILITY_SUPPORT;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .expects(once())
        .with(mockcpp::any(), outBound(capability), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    EventExpandingPool pool(device_);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .expects(once())
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister).expects(never());
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemFree).expects(never());

    EXPECT_EQ(EventExpandingPool::MallocBufferForEvent(16U, &pool), nullptr);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, EventPoolPcieRegistrationFailureReleasesMemory)
{
    uint8_t buffer[16] = {};
    uint32_t capability = RT_CAPABILITY_SUPPORT;
    g_eventPoolAllocAddr = buffer;
    g_eventPoolExpectedMemType = RT_MEMORY_P2P_HBM;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .expects(once())
        .with(mockcpp::any(), outBound(capability), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    EventExpandingPool pool(device_);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(invoke(EventPoolDevMemAllocStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister)
        .expects(once())
        .will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostUnRegister).expects(never());
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemFree).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(EventExpandingPool::MallocBufferForEvent(sizeof(buffer), &pool), nullptr);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, EventPoolPcieInitializeFailureReleasesRegistration)
{
    uint8_t buffer[16] = {};
    uint32_t capability = RT_CAPABILITY_SUPPORT;
    g_eventPoolAllocAddr = buffer;
    g_eventPoolHostAddr = buffer;
    g_eventPoolExpectedMemType = RT_MEMORY_P2P_HBM;
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::CheckSupportPcieBarCopy)
        .expects(once())
        .with(mockcpp::any(), outBound(capability), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    EventExpandingPool pool(device_);
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(invoke(EventPoolDevMemAllocStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostRegister)
        .expects(once())
        .will(invoke(EventPoolPcieHostRegisterStub));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::MemSetSync).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::PcieHostUnRegister)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device_->Driver_(), &Driver::DevMemFree).expects(once()).will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(EventExpandingPool::MallocBufferForEvent(sizeof(buffer), &pool), nullptr);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, Lock_Unlock)
{
    rtError_t error = rtSnapShotProcessLock();
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    rtProcessState state;
    error = rtSnapShotProcessGetState(&state);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(state, RT_PROCESS_STATE_LOCKED);
    error = rtSnapShotProcessUnlock();
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtSnapShotProcessGetState(&state);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(state, RT_PROCESS_STATE_RUNNING);
}

TEST_F(SnapshotTest, LockFailed)
{
    rtError_t error = rtSnapShotProcessLock();
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtSnapShotProcessLock();
    EXPECT_EQ(error, ACL_ERROR_SNAPSHOT_LOCK_FAILED);
    error = rtSnapShotProcessUnlock();
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(SnapshotTest, UnlockFailed)
{
    const rtError_t error = rtSnapShotProcessUnlock();
    EXPECT_EQ(error, ACL_ERROR_SNAPSHOT_UNLOCK_FAILED);
}

TEST_F(SnapshotTest, BackUpFailed)
{
    rtSnapShotBackupArgs args = {};
    const rtError_t error = rtSnapShotProcessBackupWithArgs(&args);
    EXPECT_EQ(error, ACL_ERROR_SNAPSHOT_BACKUP_FAILED);
}

TEST_F(SnapshotTest, RestoreFailed)
{
    rtSnapShotRestoreArgs restoreArgs = {};
    const rtError_t error = rtSnapShotProcessRestoreWithArgs(&restoreArgs);
    EXPECT_EQ(error, ACL_ERROR_SNAPSHOT_RESTORE_FAILED);
}

TEST_F(SnapshotTest, StateToString)
{
    EXPECT_STREQ(GlobalStateManager::StateToString(RT_PROCESS_STATE_BACKED_UP), "BACKED_UP");
    EXPECT_STREQ(GlobalStateManager::StateToString(RT_PROCESS_STATE_MAX), "UNKNOWN");
}

TEST_F(SnapshotTest, ForceUnlocked)
{
    GlobalStateManager::GetInstance().ForceUnlocked();
    rtProcessState state;
    const auto error = rtSnapShotProcessGetState(&state);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(state, RT_PROCESS_STATE_RUNNING);
}

TEST_F(SnapshotTest, ForceUnlockedAfterLocked)
{
    rtError_t error = rtSnapShotProcessLock();
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    GlobalStateManager::GetInstance().ForceUnlocked();
    rtProcessState state;
    error = rtSnapShotProcessGetState(&state);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(state, RT_PROCESS_STATE_RUNNING);
}

TEST_F(SnapshotTest, GetStateNull)
{
    rtError_t error = rtSnapShotProcessGetState(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

static uint32_t rtSnapShotCallBackUt(int32_t devId, void* args)
{
    std::cout << "snap shot call back" << std::endl;
    return 0U;
}

static uint32_t rtSnapShotCallBackUtFailed(int32_t devId, void* args)
{
    std::cout << "snap shot call back failed" << std::endl;
    return 1U;
}

TEST_F(SnapshotTest, Chip_Support)
{
    rtSnapShotRestoreArgs restoreArgs = {};
    rtSnapShotBackupArgs args = {};
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    rtError_t error = rtSnapShotProcessLock();
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtProcessState state;
    error = rtSnapShotProcessGetState(&state);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtSnapShotProcessUnlock();
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtSnapShotProcessBackupWithArgs(&args);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtSnapShotProcessRestoreWithArgs(&restoreArgs);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtSnapShotCallbackRegister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtSnapShotCallbackUnregister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldChipType);
    GlobalMockObject::verify();
}

TEST_F(SnapshotTest, SnapShotCallbackUnregisterFailed)
{
    const auto error = rtSnapShotCallbackUnregister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(SnapshotTest, SnapShotCallbackRegister)
{
    rtError_t error = rtSnapShotCallbackRegister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt, nullptr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtSnapShotCallbackRegister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt, nullptr);
    EXPECT_EQ(error, ACL_ERROR_SNAPSHOT_REGISTER_CALLBACK_FAILED);
    error = rtSnapShotCallbackUnregister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtSnapShotCallbackUnregister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(SnapshotTest, SnapShotCallbackFailed)
{
    int32_t devId = 0;
    rtError_t error = rtSetDevice(devId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtSnapShotCallbackRegister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUtFailed, nullptr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtSnapShotProcessLock();
    EXPECT_EQ(error, ACL_ERROR_SNAPSHOT_CALLBACK_FAILED);

    error = rtSnapShotCallbackUnregister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUtFailed);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtDeviceReset(devId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(SnapshotTest, SnapShotCallbackRegisterLock)
{
    rtSnapShotRestoreArgs restoreArgs = {};
    int32_t devId = 0;
    rtSnapShotBackupArgs args = {};
    rtError_t error = rtSetDevice(devId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtSnapShotCallbackRegister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt, nullptr);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtSnapShotProcessLock();
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    MOCKER(SnapShotProcessBackup).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SnapShotProcessRestore).stubs().will(returnValue(RT_ERROR_NONE));

    error = rtSnapShotProcessBackupWithArgs(&args);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtSnapShotProcessRestoreWithArgs(&restoreArgs);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtSnapShotProcessUnlock();
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtSnapShotCallbackUnregister(RT_SNAPSHOT_LOCK_PRE, rtSnapShotCallBackUt);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtDeviceReset(devId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(SnapshotTest, StreamTaskClean)
{
    int32_t devId = 0;
    rtError_t error = rtSetDevice(devId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    rtStream_t stream;
    error = rtStreamCreateWithFlags(&stream, 0U, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Stream* str = rt_ut::UnwrapOrNull<Stream>(stream);
    str->bindFlag_.Set(true);
    error = str->StreamTaskClean();
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtDeviceReset(devId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(SnapshotTest, ResetBufferForEvent_Normal)
{
    void* eventAddr = nullptr;
    int32_t eventId = 0;
    rtError_t ret = eventPool_->AllocAndInsertEvent(&eventAddr, &eventId);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    ASSERT_NE(eventAddr, nullptr);

    ret = eventPool_->ResetBufferForEvent();
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, ResetBufferForEvent_MultiplePools)
{
    void* eventAddr = nullptr;
    int32_t eventId = 0;

    for (int i = 0; i < 4 * 1024 * 1024; ++i) {
        rtError_t ret = eventPool_->AllocAndInsertEvent(&eventAddr, &eventId);
        ASSERT_EQ(ret, RT_ERROR_NONE);
    }

    uint16_t poolIndex = eventPool_->GetPoolIndex();
    EXPECT_GT(poolIndex, 0U);

    rtError_t ret = eventPool_->ResetBufferForEvent();
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, ResetBufferForEvent_MemsetBuffersFailed)
{
    void* eventAddr = nullptr;
    int32_t eventId = 0;
    rtError_t ret = eventPool_->AllocAndInsertEvent(&eventAddr, &eventId);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* drv = dynamic_cast<NpuDriver*>(device_->Driver_());
    EXPECT_NE(drv, nullptr);
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::MemSetSync).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    ret = eventPool_->ResetBufferForEvent();
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, GetPoolIndex_Initial)
{
    uint16_t poolIndex = eventPool_->GetPoolIndex();
    EXPECT_EQ(poolIndex, 0U);
}

TEST_F(SnapshotTest, GetPoolIndex_AfterAlloc)
{
    void* eventAddr = nullptr;
    int32_t eventId = 0;

    rtError_t ret = eventPool_->AllocAndInsertEvent(&eventAddr, &eventId);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    uint16_t poolIndex = eventPool_->GetPoolIndex();
    EXPECT_GE(poolIndex, 0U);
}

TEST_F(SnapshotTest, SaveModuleDataInfoToList)
{
    PlainProgram prog;
    prog.SetKernelRegType(RT_KERNEL_REG_TYPE_CPU);
    Program* programBase = &prog;
    rtBinHandle binHandle = rt_ut::InitAndExportHandle<rtBinHandle>(programBase);
    rtFuncHandle funcHandle = nullptr;
    funcHandle = nullptr;
    auto error = rtsRegisterCpuFunc(binHandle, "RunCpuKernel", "Abs", &funcHandle);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(true, funcHandle != nullptr);
    error = Runtime::Instance()->SaveModuleDataInfoToList(&prog);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessRestore1)
{
    rtContext_t ctx;
    rtError_t error = rtsCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    CaptureModel* captureModel = new CaptureModel();
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;
    captureModel->isSoftwareSqEnable_ = true;
    captureModel->executorFlag_ = EXECUTOR_TS;
    captureModel->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;

    MOCKER_CPP(&SinkTaskMemoryBackup).stubs().will(returnValue(RT_ERROR_NONE));
    error = ModelBackup(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ModelRestore(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessRestore2)
{
    rtDeviceSqCqInfo_t sqCqInfo1 = {};
    rtDeviceSqCqInfo_t sqCqInfo2 = {};
    RawDevice* device = dynamic_cast<RawDevice*>(device_);
    device->deviceSqCqPool_->deviceSqCqFreeList_.push_back(sqCqInfo1);
    device->deviceSqCqPool_->deviceSqCqOccupyList_.push_back(sqCqInfo2);

    MOCKER_CPP(&DeviceSqCqPool::AllocSqCqFromDrv)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(1))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DeviceSqCqPool::AllocSqRegVirtualAddr).stubs().will(returnValue(1)).then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DeviceSqCqPool::FreeSqCqToDrv).stubs().will(returnValue(RT_ERROR_NONE));
    rtError_t error = device->RestoreSqCqPool();
    EXPECT_NE(error, RT_ERROR_NONE);
    error = device->RestoreSqCqPool();
    EXPECT_NE(error, RT_ERROR_NONE);
    error = device->RestoreSqCqPool();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->deviceSqCqPool_->deviceSqCqFreeList_.clear();
    device->deviceSqCqPool_->deviceSqCqOccupyList_.clear();
}

TEST_F(SnapshotTest, SnapShotProcessRestore3)
{
    rtContext_t ctx;
    rtError_t error = rtsCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    CaptureModel* captureModel = new CaptureModel();
    CaptureModel* captureModel1 = new CaptureModel();
    curCtx->models_.push_back(captureModel);
    captureModel->context_ = curCtx;
    captureModel->isSoftwareSqEnable_ = true;
    captureModel->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;
    captureModel->captureModelStatus_ = RtCaptureModelStatus::READY;
    captureModel1->modelType_ = ModelType::RT_MODEL_NORMAL;
    captureModel1->context_ = curCtx;
    curCtx->models_.push_back(captureModel1);

    rtStream_t stream;
    error = rtStreamCreateWithFlags(&stream, 0U, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    stm->sqAddr_ = 1;
    captureModel->ModelPushFrontStream(stm);

    NpuDriver* drv = dynamic_cast<NpuDriver*>(device_->Driver_());
    EXPECT_NE(drv, nullptr);
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::ReAllocResourceId).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::LogicCqAllocate).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::StreamBindLogicCq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SqAddrMemoryOrder::FreeSqAddr).stubs().will(returnValue(RT_ERROR_NONE));

    RawDevice* device = dynamic_cast<RawDevice*>(device_);
    MOCKER_CPP_VIRTUAL(device, &RawDevice::RestoreSqCqPool).stubs().will(returnValue(RT_ERROR_NONE));
    const uint32_t sqId = stm->GetSqId();
    const uint32_t cqId = stm->GetCqId();
    error = SnapShotAclGraphRestore(device);
    EXPECT_EQ(error, RT_ERROR_NONE);
    curCtx->models_.clear();
    captureModel->ModelRemoveStream(stm);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = device_->Driver_()->NormalSqCqFree(device_->Id_(), device_->DevGetTsId(), 0U, sqId, cqId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete captureModel;
    delete captureModel1;
}

TEST_F(SnapshotTest, SnapShotProcessRestore4)
{
    MOCKER_CPP(&SnapShotDeviceRestore)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    MOCKER_CPP(&SnapShotResourceRestore).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_NOT_SUPPORT);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_Success)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);

    MOCKER_CPP(&NpuDriver::CheckIsSupportFeature).expects(never());
    MOCKER_CPP(&SnapShotDeviceRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotResourceRestore).stubs().will(returnValue(RT_ERROR_NONE));

    IDeviceSnapshotOps* deviceSnapshotOps = static_cast<IDeviceSnapshotOps*>(deviceSnapshot_);
    MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::GetDeviceSnapShot).stubs().will(returnValue(deviceSnapshotOps));

    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::OpMemoryRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::ArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::UbArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP(&ModelRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotAclGraphRestore).stubs().will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP(&Runtime::RestoreModule).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessBackup_CompatiblePassesBackupFlags)
{
    constexpr uint32_t backupFlags = 1U;
    rtSnapShotBackupArgs args = {};
    args.backupFlags = backupFlags;

    MOCKER_CPP(&SnapShotPreProcessBackup).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&NpuDriver::QueryDevPid).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    MOCKER_CPP(&NpuDriver::CheckIsSupportFeature).expects(once()).will(returnValue(true));
    MOCKER_CPP(&ModelBackup)
        .expects(once())
        .with(eq(static_cast<int32_t>(device_->Id_())), eq(true))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::SaveModule).expects(never());
    MOCKER_CPP(&NpuDriver::ProcessResBackup).expects(once()).with(eq(backupFlags)).will(returnValue(RT_ERROR_NONE));

    rtError_t error = SnapShotProcessBackup(&args);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessBackup_NullArgsUsesLegacyBackupAndZeroFlags)
{
    MOCKER_CPP(&NpuDriver::CheckIsSupportFeature).expects(never());
    MOCKER_CPP(&SnapShotPreProcessBackup).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&NpuDriver::QueryDevPid).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    MOCKER_CPP(&ModelBackup)
        .expects(once())
        .with(eq(static_cast<int32_t>(device_->Id_())), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::SaveModule).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&NpuDriver::ProcessResBackup).expects(once()).with(eq(0U)).will(returnValue(RT_ERROR_NONE));

    rtError_t error = SnapShotProcessBackup(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessBackup_IncompatibleWithArgsReturnsNotSupport)
{
    rtSnapShotBackupArgs args = {};
    args.backupFlags = 1U;

    MOCKER_CPP(&NpuDriver::CheckIsSupportFeature).expects(once()).will(returnValue(false));
    MOCKER_CPP(&SnapShotPreProcessBackup).expects(never());
    MOCKER_CPP(&ModelBackup).expects(never());
    MOCKER_CPP(&Runtime::SaveModule).expects(never());
    MOCKER_CPP(&NpuDriver::ProcessResBackup).expects(never());

    rtError_t error = SnapShotProcessBackup(&args);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_CompatiblePassesRestoreFlags)
{
    constexpr uint32_t restoreFlags = 1U;
    rtSnapShotRestoreArgs restoreArgs = {};
    restoreArgs.restoreFlags = restoreFlags;
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);

    MOCKER_CPP(&NpuDriver::CheckIsSupportFeature).expects(once()).will(returnValue(true));
    MOCKER_CPP(&SnapShotDeviceRestore).expects(once()).with(eq(restoreFlags)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotResourceRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::RestoreModule).expects(never());
    IDeviceSnapshotOps* deviceSnapshotOps = static_cast<IDeviceSnapshotOps*>(deviceSnapshot_);
    MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::GetDeviceSnapShot).stubs().will(returnValue(deviceSnapshotOps));
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::OpMemoryRestore).expects(never());
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::ArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::UbArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&ModelRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotAclGraphRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->ArgLoader_(), &ArgLoader::RestoreAiCpuKernelInfo).stubs();

    rtError_t error = SnapShotProcessRestore(&restoreArgs);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_NullArgsUsesLegacyRestoreAndZeroFlags)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);

    MOCKER_CPP(&NpuDriver::CheckIsSupportFeature).expects(never());
    MOCKER_CPP(&SnapShotDeviceRestore).expects(once()).with(eq(0U)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotResourceRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::RestoreModule).expects(once()).will(returnValue(RT_ERROR_NONE));
    IDeviceSnapshotOps* deviceSnapshotOps = static_cast<IDeviceSnapshotOps*>(deviceSnapshot_);
    MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::GetDeviceSnapShot).stubs().will(returnValue(deviceSnapshotOps));
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::OpMemoryRestore)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::ArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(deviceSnapshot_, &DeviceSnapshot::UbArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&ModelRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotAclGraphRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->ArgLoader_(), &ArgLoader::RestoreAiCpuKernelInfo).stubs();

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_IncompatibleWithArgsReturnsNotSupport)
{
    rtSnapShotRestoreArgs restoreArgs = {};
    restoreArgs.restoreFlags = 1U;

    MOCKER_CPP(&NpuDriver::CheckIsSupportFeature).expects(once()).will(returnValue(false));
    MOCKER_CPP(&SnapShotDeviceRestore).expects(never());
    MOCKER_CPP(&SnapShotResourceRestore).expects(never());
    MOCKER_CPP(&Runtime::RestoreModule).expects(never());

    rtError_t error = SnapShotProcessRestore(&restoreArgs);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

// ==================== ModelBackup 分支覆盖 ====================

// ModelBackup: AICPU executor 类型 → 返回 RT_ERROR_FEATURE_NOT_SUPPORT
TEST_F(SnapshotTest, ModelBackup_AicpuExecutorNotSupported)
{
    rtContext_t ctx;
    rtError_t error = rtsCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    CaptureModel* mdl = new CaptureModel();
    mdl->context_ = curCtx;
    mdl->executorFlag_ = EXECUTOR_AICPU;
    mdl->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;
    curCtx->models_.push_back(mdl);

    error = ModelBackup(0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    curCtx->models_.remove(mdl);
    delete mdl;
}

// ModelBackup: model 未完成加载 → 返回 RT_ERROR_SNAPSHOT_BACKUP_FAILED
TEST_F(SnapshotTest, ModelBackup_ModelNotComplete)
{
    rtContext_t ctx;
    rtError_t error = rtsCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    CaptureModel* mdl = new CaptureModel();
    mdl->context_ = curCtx;
    mdl->executorFlag_ = EXECUTOR_TS;
    mdl->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;
    mdl->isModelComplete_ = false;
    curCtx->models_.push_back(mdl);

    error = ModelBackup(0);
    EXPECT_EQ(error, RT_ERROR_SNAPSHOT_BACKUP_FAILED);

    curCtx->models_.remove(mdl);
    delete mdl;
}

// ModelBackup: SinkSqTasksBackup 失败 → 返回错误
TEST_F(SnapshotTest, ModelBackup_SinkSqTasksBackupFailed)
{
    rtContext_t ctx;
    rtError_t error = rtsCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    CaptureModel* mdl = new CaptureModel();
    mdl->context_ = curCtx;
    mdl->executorFlag_ = EXECUTOR_TS;
    mdl->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;
    mdl->isModelComplete_ = true;
    curCtx->models_.push_back(mdl);

    MOCKER_CPP(&CaptureModel::SinkSqTasksBackup).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = ModelBackup(0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    curCtx->models_.remove(mdl);
    delete mdl;
    GlobalMockObject::verify();
}

// ==================== ModelRestore 分支覆盖 ====================

// ModelRestore: AICPU executor 类型 → 返回 RT_ERROR_FEATURE_NOT_SUPPORT
TEST_F(SnapshotTest, ModelRestore_AicpuExecutorNotSupported)
{
    rtContext_t ctx;
    rtError_t error = rtsCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    CaptureModel* mdl = new CaptureModel();
    mdl->context_ = curCtx;
    mdl->executorFlag_ = EXECUTOR_AICPU;
    mdl->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;
    curCtx->models_.push_back(mdl);

    error = ModelRestore(0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    curCtx->models_.remove(mdl);
    delete mdl;
}

// ModelRestore: ReBuild 失败 → 返回错误
TEST_F(SnapshotTest, ModelRestore_ReBuildFailed)
{
    rtContext_t ctx;
    rtError_t error = rtsCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Context* curCtx = static_cast<Context*>(ctx);

    CaptureModel* mdl = new CaptureModel();
    mdl->context_ = curCtx;
    mdl->executorFlag_ = EXECUTOR_TS;
    mdl->modelType_ = ModelType::RT_MODEL_CAPTURE_MODEL;
    curCtx->models_.push_back(mdl);

    MOCKER_CPP(&CaptureModel::ReBuild).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = ModelRestore(0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    curCtx->models_.remove(mdl);
    delete mdl;
    GlobalMockObject::verify();
}

// ==================== AICPU Snapshot Restore UT ====================

static void SetupSnapShotRestoreUpstreamMocks(RawDevice* rawDevice, DeviceSnapshot* snap)
{
    MOCKER_CPP(&SnapShotDeviceRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotResourceRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::RestoreModule).stubs().will(returnValue(RT_ERROR_NONE));
    IDeviceSnapshotOps* deviceSnapshotOps = static_cast<IDeviceSnapshotOps*>(snap);
    MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::GetDeviceSnapShot).stubs().will(returnValue(deviceSnapshotOps));
    MOCKER_CPP_VIRTUAL(snap, &DeviceSnapshot::OpMemoryRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(snap, &DeviceSnapshot::ArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(snap, &DeviceSnapshot::UbArgsPoolRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&ModelRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&SnapShotAclGraphRestore).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->ArgLoader_(), &ArgLoader::RestoreAiCpuKernelInfo).stubs();
}

static rtError_t DevMemAllocStub(
    Driver* drv, void** dptr, uint64_t size, rtMemType_t type, uint32_t deviceId, DevMemBackupType backupType,
    const DevMemAllocConfig* const config)
{
    UNUSED(drv);
    UNUSED(size);
    UNUSED(type);
    UNUSED(deviceId);
    UNUSED(backupType);
    UNUSED(config);
    *dptr = reinterpret_cast<void*>(0x1000);
    return RT_ERROR_NONE;
}

static PlainProgram* CreateTestCpuProgram()
{
    uint8_t data[] = {0x01, 0x02, 0x03, 0x04};
    BinaryLoader loader(data, sizeof(data), nullptr);
    PlainProgram* prog = loader.LoadCpuKernelFromData();
    if (prog != nullptr) {
        prog->SetKernelRegType(RT_KERNEL_REG_TYPE_CPU);
        prog->cpuRegMode_ = 2;
        prog->SetSoName("test_cpu_kernel.so");
    }
    return prog;
}

TEST_F(SnapshotTest, SnapShotProcessRestore_NoCustomProcess_SkipBatchLoad)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(false);

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER(LaunchAicpuKernelForCpuSo).expects(never());
    MOCKER(SetupAicpuPrintfDfx).expects(never());

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_HasCustomProcessButNoPrograms)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(true);
    rawDevice->programSet_.clear();

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER(LaunchAicpuKernelForCpuSo).expects(never());

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_BatchLoadCustomAicpuSo_Success)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(true);

    PlainProgram* prog = CreateTestCpuProgram();
    ASSERT_NE(prog, nullptr);
    rawDevice->programSet_.clear();
    rawDevice->programSet_.insert(prog);

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(invoke(DevMemAllocStub));
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(LaunchAicpuKernelForCpuSo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->primaryStream_, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_NONE));
    rawDevice->aicpuDfxSupport_ = false;

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rawDevice->programSet_.clear();
    DELETE_O(prog);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_BatchLoad_DevMemAllocFailed)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(true);

    PlainProgram* prog = CreateTestCpuProgram();
    ASSERT_NE(prog, nullptr);
    rawDevice->programSet_.clear();
    rawDevice->programSet_.insert(prog);

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_ERR));
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    rawDevice->programSet_.clear();
    DELETE_O(prog);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_BatchLoad_LaunchFailed)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(true);

    PlainProgram* prog = CreateTestCpuProgram();
    ASSERT_NE(prog, nullptr);
    rawDevice->programSet_.clear();
    rawDevice->programSet_.insert(prog);

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(invoke(DevMemAllocStub));
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(LaunchAicpuKernelForCpuSo).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    rawDevice->programSet_.clear();
    DELETE_O(prog);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_BatchLoad_StreamSyncFailed)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(true);

    PlainProgram* prog = CreateTestCpuProgram();
    ASSERT_NE(prog, nullptr);
    rawDevice->programSet_.clear();
    rawDevice->programSet_.insert(prog);

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(invoke(DevMemAllocStub));
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->Driver_(), &Driver::DevMemFree).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(LaunchAicpuKernelForCpuSo).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(rawDevice->primaryStream_, &Stream::Synchronize)
        .stubs()
        .will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_STREAM_SYNC_TIMEOUT);

    rawDevice->programSet_.clear();
    DELETE_O(prog);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_SkipNonCpuProgram)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(true);

    PlainProgram* prog = CreateTestCpuProgram();
    ASSERT_NE(prog, nullptr);
    prog->SetKernelRegType(RT_KERNEL_REG_TYPE_NON_CPU);
    rawDevice->programSet_.clear();
    rawDevice->programSet_.insert(prog);

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER(LaunchAicpuKernelForCpuSo).expects(never());

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rawDevice->programSet_.clear();
    DELETE_O(prog);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_SetAicpuDfx_NotSupported)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(false);
    rawDevice->aicpuDfxSupport_ = false;

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER(SetupAicpuPrintfDfx).expects(never());

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(SnapshotTest, SnapShotProcessRestore_SetAicpuDfx_ReInitFailed)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(false);
    rawDevice->aicpuDfxSupport_ = true;
    rawDevice->aicpuDfxSent_ = true;
    rawDevice->aicpuPrintfAddr_ = reinterpret_cast<void*>(0x1000);
    rawDevice->aicpuPrintfMemSize_ = 1024;

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER(InitAicpuPrintf).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    rawDevice->aicpuPrintfAddr_ = nullptr;
}

TEST_F(SnapshotTest, SnapShotProcessRestore_SetAicpuDfx_SetupFailed)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(false);
    rawDevice->aicpuDfxSupport_ = true;
    rawDevice->aicpuDfxSent_ = true;
    rawDevice->aicpuPrintfAddr_ = reinterpret_cast<void*>(0x1000);
    rawDevice->aicpuPrintfMemSize_ = 1024;

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER(InitAicpuPrintf).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SetupAicpuPrintfDfx).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    rawDevice->aicpuPrintfAddr_ = nullptr;
}

TEST_F(SnapshotTest, SnapShotProcessRestore_SetAicpuDfx_Success)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->hasCustomProcess_.Set(false);
    rawDevice->aicpuDfxSupport_ = true;
    rawDevice->aicpuDfxSent_ = true;
    rawDevice->aicpuPrintfAddr_ = reinterpret_cast<void*>(0x1000);
    rawDevice->aicpuPrintfMemSize_ = 1024;

    SetupSnapShotRestoreUpstreamMocks(rawDevice, deviceSnapshot_);
    MOCKER(InitAicpuPrintf).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(SetupAicpuPrintfDfx).stubs().will(returnValue(RT_ERROR_NONE));

    rtError_t error = SnapShotProcessRestore(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rawDevice->aicpuPrintfAddr_ = nullptr;
}

TEST_F(SnapshotTest, HasCustomProcess_DefaultAndSet)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    EXPECT_EQ(rawDevice->GetHasCustomProcess(), false);
    rawDevice->SetHasCustomProcess(true);
    EXPECT_EQ(rawDevice->GetHasCustomProcess(), true);
    rawDevice->SetHasCustomProcess(false);
    EXPECT_EQ(rawDevice->GetHasCustomProcess(), false);
}

TEST_F(SnapshotTest, GetLoadedPrograms_EmptyAndNonEmpty)
{
    RawDevice* rawDevice = dynamic_cast<RawDevice*>(device_);
    ASSERT_NE(rawDevice, nullptr);
    rawDevice->programSet_.clear();
    EXPECT_EQ(rawDevice->GetLoadedPrograms().size(), 0U);

    PlainProgram* prog = CreateTestCpuProgram();
    ASSERT_NE(prog, nullptr);
    rawDevice->programSet_.insert(prog);
    auto programs = rawDevice->GetLoadedPrograms();
    EXPECT_EQ(programs.size(), 1U);

    rawDevice->programSet_.clear();
    DELETE_O(prog);
}
