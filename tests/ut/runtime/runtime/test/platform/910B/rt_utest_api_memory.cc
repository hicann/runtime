/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "securec.h"
#include "runtime/rt.h"
#include "runtime/rts/rts.h"
#include "runtime/event.h"
#include "rt_external_mem.h"
#include <thread>
#include <array>
#include <map>
#include <stdexcept>
#include <vector>
#define private public
#define protected public
#include "context.hpp"
#include "runtime.hpp"
#include "api.hpp"
#include "api_host_memory.hpp"
#include "api_impl.hpp"
#include "api_error.hpp"
#include "api_c.h"
#include "api_error.hpp"
#include "raw_device.hpp"
#include "npu_driver.hpp"
#include "register_memory.hpp"
#include "runtime/mem.h"
#include <fstream>
#include <stdio.h>
#include <stdlib.h>
#include <cstring>
#undef protected
#undef private
#include "memory_task.h"
#include "stars_cond_isa_helper.hpp"
#include "inner_thread_local.hpp"
#include "memcpy_c.hpp"
#include "runtime_task_manager.h"
#include "task.hpp"
#include "device.hpp"
#include "stream.hpp"
#include "runtime/rt_model.h"

using namespace testing;
using namespace cce::runtime;

class RtMemoryApiTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
        rtInstance->SetIsUserSetSocVersion(false);
        rtInstance->SetSocVersion("Ascend910B2");
        GlobalContainer::SetRtChipType(CHIP_910_B_93);
        GlobalContainer::SetSocVersion("Ascend910B2");
        GlobalContainer::SetHardwareSocVersion("Ascend910B2");
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
        std::cout << "engine test start" << std::endl;
    }

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        Runtime* rtInstance = const_cast<Runtime*>(Runtime::Instance());
        rtInstance->SetIsUserSetSocVersion(false);
        rtInstance->SetSocVersion("Ascend910B2");
        GlobalContainer::SetRtChipType(CHIP_910_B_93);
        GlobalContainer::SetSocVersion("Ascend910B2");
        GlobalContainer::SetHardwareSocVersion("Ascend910B2");
        EXPECT_EQ(rtSetDevice(0), RT_ERROR_NONE);
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
    }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        (void)rtDeviceReset(0);
    }

private:
    rtChipType_t originType_;
};

TEST_F(RtMemoryApiTest, register_ub_segment_uses_current_device_and_preserves_parameters)
{
    Context* const ctx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    const uint32_t deviceId = ctx->Device_()->Id_();
    MOCKER(halMemRegUbSegment)
        .expects(once())
        .with(eq(deviceId), eq(static_cast<uint64_t>(UINTPTR_MAX)), eq(static_cast<uint64_t>(SIZE_MAX)))
        .will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(rtMemRegisterUbSegment(reinterpret_cast<void*>(UINTPTR_MAX), SIZE_MAX), ACL_RT_SUCCESS);
}

TEST_F(RtMemoryApiTest, register_ub_segment_invalid_arguments_do_not_call_driver)
{
    MOCKER(halMemRegUbSegment).expects(never());
    EXPECT_EQ(rtMemRegisterUbSegment(nullptr, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtMemRegisterUbSegment(nullptr, 4096U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtMemRegisterUbSegment(reinterpret_cast<void*>(uintptr_t{1U}), 0U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, register_ub_segment_driver_invalid_value)
{
    MOCKER(halMemRegUbSegment).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(rtMemRegisterUbSegment(reinterpret_cast<void*>(uintptr_t{1U}), 4096U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, register_ub_segment_driver_not_supported)
{
    MOCKER(halMemRegUbSegment).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    EXPECT_EQ(rtMemRegisterUbSegment(reinterpret_cast<void*>(uintptr_t{1U}), 2U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(RtMemoryApiTest, register_ub_segment_already_registered)
{
    MOCKER(halMemRegUbSegment).expects(once()).will(returnValue(DRV_ERROR_IOCRL_FAIL));
    EXPECT_EQ(
        rtMemRegisterUbSegment(reinterpret_cast<void*>(uintptr_t{1U}), 4096U), ACL_ERROR_UB_MEMORY_ALREADY_REGISTERED);
}

TEST_F(RtMemoryApiTest, rtReserveMemAddress)
{
    void* devPtr = nullptr;
    rtError_t error = rtReserveMemAddress(&devPtr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemAddressReserve).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtReserveMemAddress(&devPtr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtReleaseMemAddress)
{
    rtError_t error = rtReleaseMemAddress(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemAddressFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtReleaseMemAddress(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtMallocPhysical)
{
    rtDrvMemHandle handle = nullptr;
    rtDrvMemProp_t prop = {};
    prop.mem_type = RT_MEMORY_DEFAULT; // HBM 内存，当前只支持申请HBM内存
    prop.pg_type = 1;
    prop.side = 1;
    prop.devid = 0;
    prop.module_id = 0;
    size_t size = 32;

    MOCKER(halMemCreate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error = rtMallocPhysical(&handle, size, &prop, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, testHostNumaAlloc)
{
    rtDrvMemHandle handle = nullptr;
    rtDrvMemProp_t prop = {};
    prop.side = 4;
    prop.devid = 0;
    prop.pg_type = RT_MEMORY_DEFAULT;
    prop.mem_type = 0;
    int32_t deviceId = 0;
    rtError_t error = rtSetDevice(deviceId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER(halMemCreate).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rtMallocPhysical(&handle, 1, &prop, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceReset(deviceId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(RtMemoryApiTest, testGetAllocationGranularity)
{
    rtDrvMemProp_t prop = {};
    prop.side = 1;
    prop.pg_type = 0;
    prop.mem_type = 0;

    MOCKER(halMemGetAllocationGranularity).stubs().will(returnValue(DRV_ERROR_NONE));
    size_t granularity;
    rtError_t error = rtMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity);
    EXPECT_EQ(error, RT_ERROR_NONE);

    int32_t deviceId = 0;
    error = rtSetDevice(deviceId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    prop.side = 4;
    prop.devid = deviceId;
    error = rtMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceReset(deviceId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(RtMemoryApiTest, testMemSetAccess)
{
    std::vector<rtMemAccessDesc> accessDescs;
    rtMemAccessDesc desc;
    int32_t deviceId = 0;
    void* virptr = (void*)10;
    size_t size = 2 * 1024 * 1024;
    desc.location.type = static_cast<rtMemLocationType>(4);
    desc.location.id = deviceId;
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    accessDescs.push_back(desc);

    MOCKER(halMemSetAccess).stubs().will(returnValue(DRV_ERROR_NONE));

    rtError_t error = rtMemSetAccess(virptr, size, accessDescs.data(), accessDescs.size());
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(RtMemoryApiTest, rtFreePhysical)
{
    rtDrvMemHandle handle = nullptr;
    rtError_t error = rtFreePhysical(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemRelease).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtFreePhysical(handle);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtMapMem)
{
    rtError_t error = rtMapMem(nullptr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemMap).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMapMem(nullptr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, NpuDriverMemMapNoAccessPassesAllArgumentsToHal)
{
    uint8_t virPtrToken = 0U;
    void* virPtr = static_cast<void*>(&virPtrToken);
    constexpr size_t size = 0x200000U;
    constexpr size_t offset = 0x1000U;
    uint8_t handleToken = 0U;
    rtDrvMemHandle handle = static_cast<void*>(&handleToken);
    constexpr uint64_t flags = 0U;

    MOCKER(halMemMapNoAccess)
        .expects(once())
        .with(
            mockcpp::eq(virPtr), mockcpp::eq(size), mockcpp::eq(offset),
            mockcpp::eq(reinterpret_cast<drv_mem_handle_t*>(handle)), mockcpp::eq(flags))
        .will(returnValue(DRV_ERROR_NONE));

    const rtError_t error = NpuDriver::MemMapNoAccess(virPtr, size, offset, handle, flags);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(RtMemoryApiTest, NpuDriverMemMapNoAccessReturnsFeatureNotSupport)
{
    uint8_t virPtrToken = 0U;
    uint8_t handleToken = 0U;
    rtDrvMemHandle handle = static_cast<void*>(&handleToken);
    MOCKER(halMemMapNoAccess).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));

    const rtError_t error = NpuDriver::MemMapNoAccess(&virPtrToken, 1U, 0U, handle, 0U);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(RtMemoryApiTest, NpuDriverMemMapNoAccessConvertsDriverError)
{
    uint8_t virPtrToken = 0U;
    uint8_t handleToken = 0U;
    rtDrvMemHandle handle = static_cast<void*>(&handleToken);
    MOCKER(halMemMapNoAccess).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));

    const rtError_t error = NpuDriver::MemMapNoAccess(&virPtrToken, 1U, 0U, handle, 0U);
    EXPECT_EQ(error, RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
}

TEST_F(RtMemoryApiTest, RtMemMapNoAccessPassesAllArgumentsToHal)
{
    uint8_t virPtrToken = 0U;
    void* virPtr = static_cast<void*>(&virPtrToken);
    constexpr size_t size = 0x200000U;
    constexpr size_t offset = 0x1000U;
    uint8_t handleToken = 0U;
    rtDrvMemHandle handle = static_cast<void*>(&handleToken);
    constexpr uint64_t flags = 0U;

    MOCKER(halMemMapNoAccess)
        .expects(once())
        .with(
            mockcpp::eq(virPtr), mockcpp::eq(size), mockcpp::eq(offset),
            mockcpp::eq(reinterpret_cast<drv_mem_handle_t*>(handle)), mockcpp::eq(flags))
        .will(returnValue(DRV_ERROR_NONE));

    const rtError_t error = rtMemMapNoAccess(virPtr, size, offset, handle, flags);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(RtMemoryApiTest, RtMemMapNoAccessConvertsFeatureNotSupport)
{
    uint8_t virPtrToken = 0U;
    uint8_t handleToken = 0U;
    rtDrvMemHandle handle = static_cast<void*>(&handleToken);
    MOCKER(halMemMapNoAccess).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));

    const rtError_t error = rtMemMapNoAccess(&virPtrToken, 1U, 0U, handle, 0U);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(RtMemoryApiTest, RtMemMapNoAccessConvertsDriverError)
{
    uint8_t virPtrToken = 0U;
    uint8_t handleToken = 0U;
    rtDrvMemHandle handle = static_cast<void*>(&handleToken);
    MOCKER(halMemMapNoAccess).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));

    const rtError_t error = rtMemMapNoAccess(&virPtrToken, 1U, 0U, handle, 0U);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtUnmapMem)
{
    rtError_t error = rtUnmapMem(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemUnmap).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtUnmapMem(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtSetIpcMemorySuperPodPid)
{
    rtError_t error;
    int32_t pids[2] = {100, 1000};
    error = rtSetIpcMemorySuperPodPid("test1", 100, pids, sizeof(pids) / sizeof(int32_t));
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halShmemSetPodPid).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtSetIpcMemorySuperPodPid("test1", 100, pids, sizeof(pids) / sizeof(int32_t));
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtBindHostPid)
{
    rtBindHostpidInfo info = {};
    rtError_t error = rtBindHostPid(info);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvBindHostPid).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtBindHostPid(info);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtUnbindHostPid)
{
    rtBindHostpidInfo info = {};
    rtError_t error = rtUnbindHostPid(info);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvUnbindHostPid).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtUnbindHostPid(info);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtQueryProcessHostPid)
{
    rtError_t error;
    error = rtQueryProcessHostPid(0, nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvQueryProcessHostPid).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtQueryProcessHostPid(0, nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtGetServerIDBySDID)
{
    rtError_t error;
    uint32_t sdid1 = 0x66660000U;
    uint32_t srvid = 0;

    error = rtGetServerIDBySDID(sdid1, &srvid);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    MOCKER(halParseSDID).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtGetServerIDBySDID(sdid1, &srvid);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtGetMemUsageInfo)
{
    uint32_t deviceId = 0;
    rtMemUsageInfo_t memUsageInfo[10];
    size_t inputNum = 10;
    size_t outputNum = 10;

    rtError_t error = rtGetMemUsageInfo(deviceId, memUsageInfo, inputNum, &outputNum);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    ApiImpl apiImpl;
    ApiDecorator apiDecorator(&apiImpl);
    error = apiDecorator.GetMemUsageInfo(deviceId, memUsageInfo, inputNum, &outputNum);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    MOCKER(halGetMemUsageInfo).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtGetMemUsageInfo(deviceId, memUsageInfo, inputNum, &outputNum);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, rtsMallocHost_001)
{
    rtError_t error;
    ApiHostMemory* const apiDecorator_ = ApiHostMemory::Instance();
    ASSERT_NE(apiDecorator_, nullptr);
    void* hostPtr = nullptr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = new rtMallocAttribute_t[1];
    malloCfg->numAttrs = 1;

    // 无效cfg校验
    malloCfg->attrs = nullptr;
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 1, malloCfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // 无效hostPtr校验
    malloCfg->attrs = mallocAttrs;
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    mallocAttrs[0].value.moduleId = 1;
    error = apiDecorator_->HostMallocWithCfg(nullptr, 1, malloCfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // 无效size校验
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 0, malloCfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete[] mallocAttrs;
    free(malloCfg);
}

TEST_F(RtMemoryApiTest, rtsMallocHost_002)
{
    rtError_t error;
    ApiHostMemory* const apiDecorator_ = ApiHostMemory::Instance();
    ASSERT_NE(apiDecorator_, nullptr);
    void* hostPtr = nullptr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = new rtMallocAttribute_t[1];
    malloCfg->numAttrs = 1;
    malloCfg->attrs = mallocAttrs;

    // 申请内存的cfg不支持module/uva之外的类型
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_RSV;
    mallocAttrs[0].value.moduleId = 0;
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_DEVICE_ID;
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // 配置moduleId
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    mallocAttrs[0].value.moduleId = 1;
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    if (error == RT_ERROR_NONE) {
        error = apiDecorator_->HostFree(hostPtr);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }

    delete[] mallocAttrs;
    free(malloCfg);
}

TEST_F(RtMemoryApiTest, rtsMallocHost_003)
{
    rtError_t error;
    ApiHostMemory* const apiDecorator_ = ApiHostMemory::Instance();
    ASSERT_NE(apiDecorator_, nullptr);
    void* hostPtr = nullptr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = new rtMallocAttribute_t[1];
    malloCfg->numAttrs = 1;
    malloCfg->attrs = mallocAttrs;

    // UVA类型，但是value为0，默认不启用特性
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_VA_FLAG;
    mallocAttrs[0].value.vaFlag = 0;
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    if (error == RT_ERROR_NONE) {
        error = apiDecorator_->HostFree(hostPtr);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }

    // UVA类型，value设置为1，启用特性
    mallocAttrs[0].value.vaFlag = 1;
    error = apiDecorator_->HostMallocWithCfg(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    if (error == RT_ERROR_NONE) {
        error = apiDecorator_->HostFree(hostPtr);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }

    delete[] mallocAttrs;
    free(malloCfg);
}

namespace {
static UINT32 g_hostRegFlagCapture = 0U;
static uint32_t g_hostRegCallCount = 0U;

drvError_t halHostRegister_capture_stub(void* hostPtr, UINT64 size, UINT32 flag, UINT32 devid, void** devPtr)
{
    g_hostRegFlagCapture = flag;
    g_hostRegCallCount++;
    *devPtr = hostPtr;
    return DRV_ERROR_NONE;
}

drvError_t halHostRegister_first_success_then_fail(void* hostPtr, UINT64 size, UINT32 flag, UINT32 devid, void** devPtr)
{
    g_hostRegCallCount++;
    if (g_hostRegCallCount == 1U) {
        g_hostRegFlagCapture = flag;
        *devPtr = hostPtr;
        return DRV_ERROR_NONE;
    }
    return DRV_ERROR_BUSY;
}

static uint32_t g_hostUnregCallCount = 0U;
static uint32_t g_hostUnregExCallCount = 0U;
drvError_t halHostUnregister_success(void* hostPtr, UINT32 devid)
{
    g_hostUnregCallCount++;
    return DRV_ERROR_NONE;
}

drvError_t halHostUnregisterEx_success(void* srcPtr, UINT32 devid, UINT32 flag)
{
    g_hostUnregExCallCount++;
    return DRV_ERROR_NONE;
}

void checkRegisterStatus(UINT32 expectedFlag, void* ptr, bool mapExists, bool pinExists)
{
    EXPECT_EQ(g_hostRegFlagCapture, expectedFlag);
    if (mapExists) {
        EXPECT_TRUE(IsMappedMemoryBase(ptr));
    } else {
        EXPECT_FALSE(IsMappedMemoryBase(ptr));
    }
    if (pinExists) {
        EXPECT_TRUE(IsPinnedMemoryBase(ptr));
    } else {
        EXPECT_FALSE(IsPinnedMemoryBase(ptr));
    }
}
} // namespace

class RtMemRegisterApiTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        (void)rtSetDevice(0);
        (void)rtSetTSDevice(0);
    }

    static void TearDownTestCase()
    {
        GlobalMockObject::verify();
        rtDeviceReset(0);
    }

    virtual void SetUp()
    {
        GlobalMockObject::verify();
        g_hostRegFlagCapture = 0U;
        g_hostRegCallCount = 0U;
        g_hostUnregCallCount = 0U;
        g_hostUnregExCallCount = 0U;
    }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        g_hostRegFlagCapture = 0U;
        g_hostRegCallCount = 0U;
        g_hostUnregCallCount = 0U;
        g_hostUnregExCallCount = 0U;
    }

    void MockPinRegister(bool value)
    {
        Device* device = Runtime::Instance()->CurrentContext()->Device_();
        MOCKER_CPP_VIRTUAL(device, &Device::IsSupportPinRegister).stubs().will(returnValue(value));
    }
};

// switch on + pin only
TEST_F(RtMemRegisterApiTest, host_register_v2_drv_pin_only)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 1);
    checkRegisterStatus(static_cast<UINT32>(MEM_REGISTER_HOST_PINNED), ptr.get(), false, false);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 1);
    EXPECT_EQ(g_hostUnregExCallCount, 0);

    GlobalMockObject::verify();
}

// switch on + mapped only
TEST_F(RtMemRegisterApiTest, host_register_v2_drv_mapped_only)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_MAPPED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 1);
    checkRegisterStatus(static_cast<UINT32>(HOST_MEM_MAP_DEV_V2), ptr.get(), false, false);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 1);
    EXPECT_EQ(g_hostUnregExCallCount, 0);

    GlobalMockObject::verify();
}

// switch on + pin+map combined, single halHostRegister call
TEST_F(RtMemRegisterApiTest, host_register_v2_drv_pin_mapped_combined)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 1);
    checkRegisterStatus(
        static_cast<UINT32>(MEM_REGISTER_HOST_PINNED) | static_cast<UINT32>(HOST_MEM_MAP_DEV_V2), ptr.get(), false,
        false);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 1);
    EXPECT_EQ(g_hostUnregExCallCount, 0);

    GlobalMockObject::verify();
}

// switch on + duplicate registration: first call success, second returns error
TEST_F(RtMemRegisterApiTest, host_register_v2_drv_already_registered)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);
    g_hostRegCallCount = 0U;

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_first_success_then_fail));
    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

// switch on + driver returns generic error
TEST_F(RtMemRegisterApiTest, host_register_v2_drv_error)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);

    MOCKER(halHostRegister).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    GlobalMockObject::verify();
}

// switch off + pin only, halHostRegister not called
TEST_F(RtMemRegisterApiTest, host_register_v2_sw_pin_only)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 0);
    EXPECT_TRUE(IsPinnedMemoryBase(ptr.get()));
    EXPECT_FALSE(IsMappedMemoryBase(ptr.get()));

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 0);
    EXPECT_EQ(g_hostUnregExCallCount, 0);
    EXPECT_FALSE(IsPinnedMemoryBase(ptr.get()));
    EXPECT_FALSE(IsMappedMemoryBase(ptr.get()));
    GlobalMockObject::verify();
}

// switch off + mapped, software table recorded
TEST_F(RtMemRegisterApiTest, host_register_v2_sw_mapped_only)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_MAPPED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 1);
    checkRegisterStatus(static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH), ptr.get(), true, false);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 0);
    EXPECT_EQ(g_hostUnregExCallCount, 1);
    EXPECT_FALSE(IsPinnedMemoryBase(ptr.get()));
    EXPECT_FALSE(IsMappedMemoryBase(ptr.get()));

    GlobalMockObject::verify();
}

// switch off + pin+map
TEST_F(RtMemRegisterApiTest, host_register_v2_sw_pin_mapped_no_pin_flag)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 1);
    checkRegisterStatus(static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH), ptr.get(), true, true);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 0);
    EXPECT_EQ(g_hostUnregExCallCount, 1);
    EXPECT_FALSE(IsPinnedMemoryBase(ptr.get()));
    EXPECT_FALSE(IsMappedMemoryBase(ptr.get()));

    GlobalMockObject::verify();
}

// switch off + driver call fails, no software table recorded
TEST_F(RtMemRegisterApiTest, host_register_v2_sw_drv_fail)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);

    MOCKER(halHostRegister).stubs().will(returnValue(DRV_ERROR_INNER_ERR));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_MAPPED);
    EXPECT_NE(error, RT_ERROR_NONE);
    EXPECT_FALSE(IsMappedMemoryBase(ptr.get()));

    error = rtsHostUnregister(ptr.get());
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

// switch off + duplicate registration: pin first, then map+pin on same address
TEST_F(RtMemRegisterApiTest, host_register_v2_sw_pin_then_pin_mapped_duplicate)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 0);

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
    EXPECT_EQ(g_hostRegCallCount, 0);

    error = rtHostRegisterV2(
        RtValueToPtr<void*>(RtPtrToValue(ptr.get()) + 1U), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
    EXPECT_EQ(g_hostRegCallCount, 0);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

// switch on + unregister unregistered memory
TEST_F(RtMemRegisterApiTest, host_unregister_v2_drv_unregistered)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);

    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NOT_EXIST));

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, ACL_ERROR_HOST_MEMORY_NOT_REGISTERED);

    GlobalMockObject::verify();
}

// switch off + unregister unregistered memory
TEST_F(RtMemRegisterApiTest, host_unregister_v2_sw_unregistered)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, ACL_ERROR_HOST_MEMORY_NOT_REGISTERED);

    GlobalMockObject::verify();
}

// switch on + rtsHostRegister mapped: flag = HOST_MEM_MAP_DEV_V2
TEST_F(RtMemRegisterApiTest, host_register_mapped_drv)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    void* devPtr = nullptr;

    MockPinRegister(true);
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_MAPPED, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 1);
    checkRegisterStatus(static_cast<UINT32>(HOST_MEM_MAP_DEV_V2), ptr.get(), false, false);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 1);
    EXPECT_EQ(g_hostUnregExCallCount, 0);

    GlobalMockObject::verify();
}

// switch on + rtsHostRegister duplicate: first success, second returns error
TEST_F(RtMemRegisterApiTest, host_register_duplicate_drv)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    void* devPtr = nullptr;

    MockPinRegister(true);
    g_hostRegCallCount = 0U;
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_first_success_then_fail));
    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_MAPPED, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_MAPPED, &devPtr);
    EXPECT_EQ(error, ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

// switch off + rtsHostRegister mapped: InsertMappedMemory recorded
TEST_F(RtMemRegisterApiTest, host_register_mapped_sw)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    void* devPtr = nullptr;

    MockPinRegister(false);
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(invoke(halHostUnregister_success));
    MOCKER(halHostUnregisterEx).stubs().will(invoke(halHostUnregisterEx_success));

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_MAPPED, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostRegCallCount, 1);
    checkRegisterStatus(static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH), ptr.get(), true, false);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_hostUnregCallCount, 0);
    EXPECT_EQ(g_hostUnregExCallCount, 1);
    EXPECT_FALSE(IsPinnedMemoryBase(ptr.get()));

    GlobalMockObject::verify();
}

// switch off + rtsHostRegister mapped twice: no duplicate check in old API
TEST_F(RtMemRegisterApiTest, host_register_duplicate_sw)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    void* devPtr = nullptr;

    MockPinRegister(false);
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_first_success_then_fail));

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_MAPPED, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // old API does not have CheckMemoryRangeRegistered, but driver returns DRV_ERROR_BUSY
    // on duplicate registration, which is mapped to ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED
    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_MAPPED, &devPtr);
    EXPECT_EQ(error, ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED);

    error = rtsHostUnregister(ptr.get());
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

// switch on + IO READONLY PIN combined
TEST_F(RtMemRegisterApiTest, host_register_v2_forall_nopin)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_READONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_V2) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false,
        false);
    (void)rtsHostUnregister(ptr.get());

    error =
        rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_MAPPED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_MAPPED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_V2) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false,
        false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    GlobalMockObject::verify();
}

TEST_F(RtMemRegisterApiTest, host_register_v2_forall_withpin)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(true);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_V2) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY) |
            static_cast<UINT32>(MEM_REGISTER_HOST_PINNED),
        ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_V2) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY) |
            static_cast<UINT32>(MEM_REGISTER_HOST_PINNED),
        ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY |
            RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    GlobalMockObject::verify();
}

// switch off + IO READONLY PIN combined
TEST_F(RtMemRegisterApiTest, host_register_v2_forall_olddrv_nopin)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregisterEx).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_READONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true,
        false);
    (void)rtsHostUnregister(ptr.get());

    error =
        rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_MAPPED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_MAPPED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true,
        false);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    GlobalMockObject::verify();
}

TEST_F(RtMemRegisterApiTest, host_register_v2_forall_olddrv_withpin)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    MockPinRegister(false);

    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregisterEx).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHostRegisterV2(ptr.get(), sizeof(uint32_t), RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true,
        true);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_READONLY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true,
        true);
    (void)rtsHostUnregister(ptr.get());

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHostRegisterV2(
        ptr.get(), sizeof(uint32_t),
        RT_MEM_HOST_REGISTER_MAPPED | RT_MEM_HOST_REGISTER_IOMEMORY | RT_MEM_HOST_REGISTER_READONLY |
            RT_MEM_HOST_REGISTER_PINNED);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    GlobalMockObject::verify();
}

// switch on + rtsHostRegister HOST_IO_MAP_DEV RT_HOST_REGISTER_READONLY
TEST_F(RtMemRegisterApiTest, host_register_forall)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    void* devPtr = nullptr;

    MockPinRegister(true);
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_IOMEMORY, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_READONLY, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_V2) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false,
        false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(RT_HOST_REGISTER_MAPPED | RT_HOST_REGISTER_READONLY), &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_V2) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false,
        false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(RT_HOST_REGISTER_MAPPED | RT_HOST_REGISTER_IOMEMORY), &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(RT_HOST_REGISTER_READONLY | RT_HOST_REGISTER_IOMEMORY), &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(
            RT_HOST_REGISTER_MAPPED | RT_HOST_REGISTER_IOMEMORY | RT_HOST_REGISTER_READONLY),
        &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), false, false);
    (void)rtsHostUnregister(ptr.get());

    GlobalMockObject::verify();
}

TEST_F(RtMemRegisterApiTest, host_register_forall_olddrv)
{
    rtError_t error;
    auto ptr = std::make_unique<uint32_t>();
    void* devPtr = nullptr;

    MockPinRegister(false);
    MOCKER(halHostRegister).stubs().will(invoke(halHostRegister_capture_stub));
    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_IOMEMORY, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(ptr.get(), sizeof(uint32_t), RT_HOST_REGISTER_READONLY, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true,
        false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(RT_HOST_REGISTER_MAPPED | RT_HOST_REGISTER_READONLY), &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_MEM_MAP_DEV_PCIE_TH) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true,
        false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(RT_HOST_REGISTER_MAPPED | RT_HOST_REGISTER_IOMEMORY), &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(static_cast<UINT32>(HOST_IO_MAP_DEV), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(RT_HOST_REGISTER_READONLY | RT_HOST_REGISTER_IOMEMORY), &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    error = rtsHostRegister(
        ptr.get(), sizeof(uint32_t),
        static_cast<rtHostRegisterType>(
            RT_HOST_REGISTER_MAPPED | RT_HOST_REGISTER_IOMEMORY | RT_HOST_REGISTER_READONLY),
        &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    checkRegisterStatus(
        static_cast<UINT32>(HOST_IO_MAP_DEV) | static_cast<UINT32>(MEM_REGISTER_READ_ONLY), ptr.get(), true, false);
    (void)rtsHostUnregister(ptr.get());

    GlobalMockObject::verify();
}

TEST_F(RtMemoryApiTest, HostMallocWithCfgInvalidPagePolicy)
{
    ApiHostMemory* api = ApiHostMemory::Instance();
    ASSERT_NE(api, nullptr);
    void* ptr = nullptr;
    rtMallocAttribute_t attr = {};
    attr.attr = RT_MEM_MALLOC_ATTR_HOST_MEM_MALLOC_POLICY;
    rtMallocConfig_t cfg = {&attr, 1U};
    // Keep this list in sync with rtHostMemMallocPolicy when adding policies.
    // The value between HUGE_2M_ONLY and HUGE_1G_ONLY is currently reserved.
    const int32_t invalidPolicies[] = {
        static_cast<int32_t>(RT_HOST_MEM_MALLOC_NORMAL) - 1, static_cast<int32_t>(RT_HOST_MEM_MALLOC_HUGE_2M_ONLY) + 1,
        static_cast<int32_t>(RT_HOST_MEM_MALLOC_HUGE_1G_ONLY) + 1};
    for (const auto policy : invalidPolicies) {
        attr.value.hostMemMallocPolicy = static_cast<rtHostMemMallocPolicy>(policy);
        EXPECT_EQ(api->HostMallocWithCfg(&ptr, 4096U, &cfg), RT_ERROR_INVALID_VALUE);
    }
}

TEST_F(RtMemoryApiTest, HostMallocWithCfgPagePolicies)
{
    ApiHostMemory* api = ApiHostMemory::Instance();
    ASSERT_NE(api, nullptr);
    rtMallocAttribute_t attrs[2] = {};
    attrs[0].attr = RT_MEM_MALLOC_ATTR_VA_FLAG;
    attrs[1].attr = RT_MEM_MALLOC_ATTR_HOST_MEM_MALLOC_POLICY;
    rtMallocConfig_t cfg = {attrs, 2U};
    const rtHostMemMallocPolicy policies[] = {
        RT_HOST_MEM_MALLOC_NORMAL, RT_HOST_MEM_MALLOC_HUGE_2M_ONLY, RT_HOST_MEM_MALLOC_HUGE_1G_ONLY};
    for (uint32_t vaFlag = 0U; vaFlag <= 1U; ++vaFlag) {
        attrs[0].value.vaFlag = vaFlag;
        for (const auto policy : policies) {
            attrs[1].value.hostMemMallocPolicy = policy;
            void* ptr = nullptr;
            if (vaFlag == 1U && policy == RT_HOST_MEM_MALLOC_NORMAL) {
                EXPECT_EQ(api->HostMallocWithCfg(&ptr, 4096U, &cfg), RT_ERROR_INVALID_VALUE);
                // Attribute order must not affect validation.
                rtMallocAttribute_t reversedAttrs[] = {attrs[1], attrs[0]};
                rtMallocConfig_t reversedCfg = {reversedAttrs, 2U};
                EXPECT_EQ(api->HostMallocWithCfg(&ptr, 4096U, &reversedCfg), RT_ERROR_INVALID_VALUE);
                continue;
            }
            ASSERT_EQ(api->HostMallocWithCfg(&ptr, 4096U, &cfg), RT_ERROR_NONE);
            EXPECT_EQ(api->HostFree(ptr), RT_ERROR_NONE);
        }
    }
}

namespace {
void* g_atuHostPtr = nullptr;
uint64_t g_atuSize = 0U;
uint32_t g_atuFlag = 0U;
uint32_t g_atuDeviceId = 0U;
drvError_t g_atuRegisterResult = DRV_ERROR_NONE;

void* AtuMappedAddress() { return reinterpret_cast<void*>(0x45678000ULL); }

drvError_t CaptureAtuRegister(void* ptr, UINT64 size, UINT32 flag, UINT32 deviceId, void** devPtr)
{
    g_atuHostPtr = ptr;
    g_atuSize = size;
    g_atuFlag = flag;
    g_atuDeviceId = deviceId;
    *devPtr = AtuMappedAddress();
    return g_atuRegisterResult;
}

drvError_t CaptureAtuUnregister(void* ptr, UINT32 deviceId)
{
    g_atuHostPtr = ptr;
    g_atuDeviceId = deviceId;
    return DRV_ERROR_NONE;
}
} // namespace

TEST_F(RtMemoryApiTest, HostRegisterByPciAtu_ForwardsContextDeviceAndUsesZeroDriverFlag)
{
    void* const hostPtr = reinterpret_cast<void*>(0x12340000ULL);
    void* devPtr = nullptr;
    g_atuRegisterResult = DRV_ERROR_NONE;
    MOCKER(halHostRegisterByPcieATU).expects(once()).will(invoke(CaptureAtuRegister));
    const uint32_t expectedDeviceId = Runtime::Instance()->CurrentContext()->Device_()->Id_();
    EXPECT_EQ(rtHostRegisterByPciAtu(hostPtr, 4096U, 0x2U, &devPtr), ACL_RT_SUCCESS);
    EXPECT_EQ(devPtr, AtuMappedAddress());
    EXPECT_EQ(g_atuHostPtr, hostPtr);
    EXPECT_EQ(g_atuSize, 4096U);
    EXPECT_EQ(g_atuFlag, 0U);
    EXPECT_EQ(g_atuDeviceId, expectedDeviceId);

    MOCKER(halHostUnregisterByPcieATU).expects(once()).will(invoke(CaptureAtuUnregister));
    EXPECT_EQ(rtHostUnRegisterByPciAtu(hostPtr), ACL_RT_SUCCESS);
    EXPECT_EQ(g_atuHostPtr, hostPtr);
    EXPECT_EQ(g_atuDeviceId, expectedDeviceId);
}

TEST_F(RtMemoryApiTest, HostRegisterByPciAtu_FailurePreservesOutput)
{
    void* const hostPtr = reinterpret_cast<void*>(0x12340000ULL);
    void* const original = reinterpret_cast<void*>(0x98760000ULL);
    void* devPtr = original;
    g_atuRegisterResult = DRV_ERROR_INVALID_VALUE;
    MOCKER(halHostRegisterByPcieATU).expects(once()).will(invoke(CaptureAtuRegister));
    EXPECT_EQ(rtHostRegisterByPciAtu(hostPtr, 4096U, 0x2U, &devPtr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(g_atuFlag, 0U);
    EXPECT_EQ(devPtr, original);
}

TEST_F(RtMemoryApiTest, HostRegisterByPciAtu_UnsupportedDriver)
{
    void* const hostPtr = reinterpret_cast<void*>(0x12340000ULL);
    void* devPtr = nullptr;
    MOCKER(halHostRegisterByPcieATU).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halHostUnregisterByPcieATU).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    EXPECT_EQ(rtHostRegisterByPciAtu(hostPtr, 4096U, 0U, &devPtr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, nullptr);
    EXPECT_EQ(rtHostUnRegisterByPciAtu(hostPtr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(RtMemoryApiTest, HostRegisterByPciAtu_DuplicateRegistrationPreservesFirstMapping)
{
    void* const hostPtr = reinterpret_cast<void*>(0x12340000ULL);
    void* devPtr = nullptr;
    void* driverOutput = AtuMappedAddress();
    MOCKER(halHostRegisterByPcieATU)
        .expects(exactly(2))
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&driverOutput))
        .will(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_REPEATED_USERD));
    MOCKER(halHostUnregisterByPcieATU).expects(once()).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(rtHostRegisterByPciAtu(hostPtr, 4096U, 0x2U, &devPtr), ACL_RT_SUCCESS);
    EXPECT_EQ(devPtr, AtuMappedAddress());
    void* const original = reinterpret_cast<void*>(0x98760000ULL);
    void* duplicateOutput = original;
    EXPECT_EQ(rtHostRegisterByPciAtu(hostPtr, 4096U, 0x2U, &duplicateOutput), ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
    EXPECT_EQ(duplicateOutput, original);
    EXPECT_EQ(devPtr, AtuMappedAddress());
    EXPECT_EQ(rtHostUnRegisterByPciAtu(hostPtr), ACL_RT_SUCCESS);
}

TEST_F(RtMemoryApiTest, HostUnRegisterByPciAtu_UnregisteredMemoryReturnsSpecificError)
{
    void* const hostPtr = reinterpret_cast<void*>(0x12340000ULL);
    void* devPtr = nullptr;
    g_atuRegisterResult = DRV_ERROR_NONE;
    MOCKER(halHostRegisterByPcieATU).expects(once()).will(invoke(CaptureAtuRegister));
    MOCKER(halHostUnregisterByPcieATU)
        .expects(exactly(3))
        .will(returnValue(DRV_ERROR_NOT_EXIST))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_EXIST));

    EXPECT_EQ(rtHostUnRegisterByPciAtu(hostPtr), ACL_ERROR_HOST_MEMORY_NOT_REGISTERED);
    ASSERT_EQ(rtHostRegisterByPciAtu(hostPtr, 4096U, 0x2U, &devPtr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtHostUnRegisterByPciAtu(hostPtr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtHostUnRegisterByPciAtu(hostPtr), ACL_ERROR_HOST_MEMORY_NOT_REGISTERED);
}

TEST_F(RtMemoryApiTest, HostRegisterByPciAtu_InvalidArgumentsDoNotCallDriver)
{
    void* const hostPtr = reinterpret_cast<void*>(0x12340000ULL);
    void* devPtr = nullptr;
    MOCKER(halHostRegisterByPcieATU).expects(never());
    MOCKER(halHostUnregisterByPcieATU).expects(never());
    EXPECT_EQ(rtHostRegisterByPciAtu(nullptr, 4096U, 0U, &devPtr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtHostRegisterByPciAtu(hostPtr, 4096U, 0U, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtHostRegisterByPciAtu(hostPtr, 0U, 0U, &devPtr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        rtHostRegisterByPciAtu(reinterpret_cast<void*>(UINTPTR_MAX - 2048U), 4096U, 0U, &devPtr),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtHostUnRegisterByPciAtu(nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(RtMemoryApiTest, HostRegisterByPciAtu_NoCurrentContext)
{
    void* const hostPtr = reinterpret_cast<void*>(0x12340000ULL);
    void* devPtr = nullptr;
    MOCKER(halHostRegisterByPcieATU).expects(never());
    MOCKER(halHostUnregisterByPcieATU).expects(never());
    rtError_t registerResult = ACL_RT_SUCCESS;
    rtError_t unregisterResult = ACL_RT_SUCCESS;
    std::thread worker([&]() {
        EXPECT_EQ(Runtime::Instance()->CurrentContext(), nullptr);
        registerResult = rtHostRegisterByPciAtu(hostPtr, 4096U, 0U, &devPtr);
        unregisterResult = rtHostUnRegisterByPciAtu(hostPtr);
        EXPECT_EQ(Runtime::Instance()->CurrentContext(), nullptr);
    });
    worker.join();
    EXPECT_EQ(registerResult, ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(unregisterResult, ACL_ERROR_RT_CONTEXT_NULL);
}

namespace {
void* const timestampRecords = reinterpret_cast<void*>(0x100000000ULL);
void* const timestampCounter = reinterpret_cast<void*>(0x200000000ULL);
const TimestampRegisterInfo timestampRegisters = {0x300001000ULL, 50U};

TEST_F(RtMemoryApiTest, TimestampParametersAndStreamCapture)
{
    for (const uint32_t memSize : {0U, 15U}) {
        EXPECT_EQ(
            rtWriteTimestampAndCountToMem(timestampRecords, memSize, timestampCounter, nullptr, 0U),
            ACL_ERROR_RT_PARAM_INVALID);
    }
    EXPECT_EQ(rtWriteTimestampAndCountToMem(nullptr, 64U, timestampCounter, nullptr, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtWriteTimestampAndCountToMem(timestampRecords, 64U, nullptr, nullptr, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        rtWriteTimestampAndCountToMem(timestampRecords, 64U, timestampCounter, nullptr, 1U),
        ACL_ERROR_RT_PARAM_INVALID);
    rtStream_t stream = nullptr;
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    EXPECT_EQ(rtWriteTimestampAndCountToMem(timestampRecords, 16U, timestampCounter, stream, 0U), RT_ERROR_NONE);
    EXPECT_EQ(rtWriteTimestampAndCountToMem(timestampRecords, 63U, timestampCounter, stream, 0U), RT_ERROR_NONE);
    EXPECT_EQ(rtWriteTimestampAndCountToMem(timestampRecords, 64U, timestampCounter, nullptr, 0U), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    EXPECT_EQ(rtWriteTimestampAndCountToMem(timestampRecords, 64U, timestampCounter, stream, 0U), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    for (uint32_t i = 0U; i < 2U; ++i) {
        EXPECT_EQ(rtModelExecute(model, stream, 0U), RT_ERROR_NONE);
        EXPECT_EQ(rtStreamSynchronize(stream), RT_ERROR_NONE);
    }
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtDeviceSynchronize(), RT_ERROR_NONE);
}

TEST_F(RtMemoryApiTest, TimestampTaskInitializationAndCleanup)
{
    Stream* const stream = Runtime::Instance()->CurrentContext()->DefaultStream_();
    for (const rtError_t result : {RT_ERROR_NONE, RT_ERROR_MEMORY_ALLOCATION, RT_ERROR_INVALID_VALUE}) {
        if (result == RT_ERROR_MEMORY_ALLOCATION) {
            MOCKER_CPP_VIRTUAL(stream->Device_()->Driver_(), &Driver::DevMemAllocWithBackupFlag)
                .stubs()
                .will(returnValue(result));
        } else if (result == RT_ERROR_INVALID_VALUE) {
            MOCKER_CPP_VIRTUAL(stream->Device_()->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(result));
        }
        TaskInfo task = {};
        InitByStream(&task, stream);
        ASSERT_EQ(WriteTimestampTaskInit(&task, timestampRecords, 63U, timestampCounter, timestampRegisters), result);
        if (result == RT_ERROR_NONE) {
            // 63字节只能容纳3条记录，尾部15字节不计入容量，仍使用一般取余程序
            using TimestampFc = RtStarsTimestampFc<RtStarsTimestampGeneralModuloFc, RtStarsTimestampFor50MHzFc>;
            EXPECT_EQ(task.u.writeTimestampTask.funCallMemSize, sizeof(TimestampFc));
            EXPECT_NE(task.u.writeTimestampTask.baseFuncCallSvmMem, nullptr);
            EXPECT_EQ(RtPtrToValue(task.u.writeTimestampTask.funcCallSvmMem) & 255ULL, 0ULL);
            EXPECT_EQ(GetSendSqeNum(&task), 1U);
            rtStarsSqe_t sqe = {};
            ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
            EXPECT_EQ(sqe.fuctionCallSqe.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
            EXPECT_EQ(sqe.fuctionCallSqe.conds_sub_type, CONDS_SUB_TYPE_WRITE_TIMESTAMP);
            EXPECT_EQ(sqe.fuctionCallSqe.sqeHeader.wr_cqe, 0U);
        } else {
            EXPECT_EQ(task.u.writeTimestampTask.baseFuncCallSvmMem, nullptr);
        }
        WriteTimestampTaskUnInit(&task);
        EXPECT_EQ(task.u.writeTimestampTask.baseFuncCallSvmMem, nullptr);
        EXPECT_EQ(task.u.writeTimestampTask.funcCallSvmMem, nullptr);
        WriteTimestampTaskUnInit(&task);
        GlobalMockObject::verify();
    }
}

TEST_F(RtMemoryApiTest, TimestampA2A3RegisterMapping)
{
    auto* const device = static_cast<RawDevice*>(Runtime::Instance()->CurrentContext()->Device_());
    const DevProperties oldProperties = device->GetDevProperties();
    const uint64_t oldBase = device->chipBaseAddr;
    const uint64_t oldChipOffset = device->chipOffset;
    const uint64_t oldDieOffset = device->chipDieOffset;
    const int64_t oldChip = device->phyChipId_;
    const int64_t oldDie = device->phyDieId_;
    ScopeGuard restore([&]() {
        device->RefreshDevProperties(oldProperties);
        device->chipBaseAddr = oldBase;
        device->chipOffset = oldChipOffset;
        device->chipDieOffset = oldDieOffset;
        device->phyChipId_ = oldChip;
        device->phyDieId_ = oldDie;
    });
    struct AddressCase {
        bool flat;
        int64_t chip;
        int64_t die;
        uint64_t syscntAddr;
    };
    const AddressCase cases[] = {
        {false, 0, 0, 0x80021000ULL},
        {false, 7, 1, 0x390080021000ULL},
        {true, 0, 0, 0x200080021000ULL},
        {true, 1, 1, 0x230080021000ULL},
        {true, 15, 1, 0x3F0080021000ULL}};
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetDevInfo).expects(never());
    device->chipDieOffset = RT_DIE_ADDR_OFFSET_1T;
    for (const auto& item : cases) {
        device->chipBaseAddr = item.flat ? RT_CHIP_BASE_ADDR : 0ULL;
        device->chipOffset = item.flat ? RT_HCCS_CHIP_ADDR_OFFSET_2T : RT_CHIP_ADDR_OFFSET_8T;
        device->phyChipId_ = item.chip;
        device->phyDieId_ = item.die;
        TimestampRegisterInfo info = {};
        ASSERT_EQ(GetTimestampRegisterInfo(device, info), RT_ERROR_NONE);
        EXPECT_EQ(info.syscntAddr, item.syscntAddr);
        EXPECT_EQ(info.ticksPerUs, 50U);
    }
    DevProperties properties = oldProperties;
    properties.syscntConfig.ticksPerUs = 0U;
    device->RefreshDevProperties(properties);
    MOCKER(GetTimestampRegisterInfo).expects(never());
    EXPECT_EQ(
        rtWriteTimestampAndCountToMem(timestampRecords, 64U, timestampCounter, nullptr, 0U),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}
} // namespace

namespace {
constexpr uint64_t TIMESTAMP_RECORDS_ADDR = 0x100000000ULL;
constexpr uint64_t TIMESTAMP_COUNTER_ADDR = 0x200000000ULL;
constexpr uint64_t TIMESTAMP_SYSCNT_ADDR = 0x300001000ULL;

// 独立解码并执行生成的指令，以 C++ 除法/求余结果校验写回值；不模拟 NPU 调度
template <typename T>
T DecodeTimestampInstruction(const std::vector<uint32_t>& code, size_t pc)
{
    if (pc + sizeof(T) / sizeof(uint32_t) > code.size()) {
        throw std::runtime_error("truncated instruction");
    }
    T op = {};
    std::memcpy(&op, code.data() + pc, sizeof(T));
    return op;
}

bool RunTimestampCode(
    const std::vector<uint32_t>& code, uint64_t ticks, std::map<uint64_t, uint64_t>& memory,
    std::vector<uint64_t>& reads, std::vector<uint64_t>& stores)
{
    std::array<uint64_t, 6> regs = {};
    uint64_t jump = 0ULL;
    bool physical = false;
    size_t pc = 0U;
    reads.clear();
    stores.clear();
    for (size_t steps = 0U; pc < code.size() && steps < 4096U; ++steps) {
        const auto inst = DecodeTimestampInstruction<RtStarsCondOpImm>(code, pc);
        size_t next = pc + 1U;
        switch (inst.opCode) {
            case RT_STARS_COND_ISA_OP_CODE_LWI:
                if (inst.func3 == RT_STARS_COND_ISA_LWI_FUNC3_LHWI) {
                    const auto op = DecodeTimestampInstruction<RtStarsCondOpLHWI>(code, pc);
                    regs.at(op.rd) = (regs.at(op.rd) & 0x1FFFFFFFFFFFFULL) | (static_cast<uint64_t>(op.immd) << 49U);
                } else {
                    const auto op = DecodeTimestampInstruction<RtStarsCondOpLLWI>(code, pc);
                    regs.at(op.rd) = (regs.at(op.rd) & 0xFFFE000000000000ULL) |
                                     (static_cast<uint64_t>(op.immdHigh) << 32U) | op.immdLow;
                    ++next;
                }
                break;
            case RT_STARS_COND_ISA_OP_CODE_LOAD_IMM: {
                const auto op = DecodeTimestampInstruction<RtStarsCondOpLoadImm>(code, pc);
                const uint64_t addr = (static_cast<uint64_t>(op.immdAddrHigh) << 32U) | op.immdAddrLow;
                reads.push_back(addr);
                if (op.func3 != RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD) {
                    return false;
                }
                if (physical) {
                    if (addr != TIMESTAMP_SYSCNT_ADDR) {
                        return false;
                    }
                    regs.at(op.rd) = ticks;
                } else {
                    regs.at(op.rd) = memory.at(addr);
                }
                ++next;
                break;
            }
            case RT_STARS_COND_ISA_OP_CODE_SYSTEM: {
                const auto op = DecodeTimestampInstruction<RtStarsCondOpSystemCsr>(code, pc);
                if (op.csrReg == RT_STARS_COND_CSR_JUMP_PC_REG) {
                    jump = regs.at(op.rs1) << 4U;
                } else if (op.csrReg == RT_STARS_COND_CSR_AXI_USER_REG) {
                    physical = op.func3 == RT_STARS_COND_ISA_SYSTEM_FUNC3_CSRRC;
                } else {
                    return false;
                }
                break;
            }
            case RT_STARS_COND_ISA_OP_CODE_BRANCH: {
                const auto op = DecodeTimestampInstruction<RtStarsCondOpBranch>(code, pc);
                const uint64_t a = regs.at(op.rs1);
                const uint64_t b = regs.at(op.rs2);
                if ((op.func3 == RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ && a == b) ||
                    (op.func3 == RT_STARS_COND_ISA_BRANCH_FUNC3_BLTU && a < b)) {
                    next = static_cast<size_t>(jump | op.jumpInstrOffset);
                }
                break;
            }
            case RT_STARS_COND_ISA_OP_CODE_OP_IMM: {
                const uint64_t value = regs.at(inst.rs1);
                if (inst.func3 == RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI) {
                    regs.at(inst.rd) = value + (static_cast<int32_t>(inst.immd << 20U) >> 20);
                } else if (inst.func3 == RT_STARS_COND_ISA_OP_IMM_FUNC3_SLLI) {
                    regs.at(inst.rd) = value << (inst.immd & 63U);
                } else if (inst.func3 == RT_STARS_COND_ISA_OP_IMM_FUNC3_SRLI) {
                    regs.at(inst.rd) = value >> (inst.immd & 63U);
                } else {
                    return false;
                }
                break;
            }
            case RT_STARS_COND_ISA_OP_CODE_OP: {
                const auto op = DecodeTimestampInstruction<RtStarsCondOpOp>(code, pc);
                const uint64_t a = regs.at(op.rs1);
                const uint64_t b = regs.at(op.rs2);
                if (op.func3 == RT_STARS_COND_ISA_OP_FUNC3_AND && op.func7 == RT_STARS_COND_ISA_OP_FUNC7_AND) {
                    regs.at(op.rd) = a & b;
                } else if (op.func3 == RT_STARS_COND_ISA_OP_FUNC3_ADD && op.func7 == RT_STARS_COND_ISA_OP_FUNC7_ADD) {
                    regs.at(op.rd) = a + b;
                } else if (op.func3 == RT_STARS_COND_ISA_OP_FUNC3_SUB && op.func7 == RT_STARS_COND_ISA_OP_FUNC7_SUB) {
                    regs.at(op.rd) = a - b;
                } else {
                    return false;
                }
                break;
            }
            case RT_STARS_COND_ISA_OP_CODE_STORE: {
                const auto op = DecodeTimestampInstruction<RtStarsCondOpStore>(code, pc);
                if (physical || op.func3 != RT_STARS_COND_ISA_STORE_FUNC3_SD) {
                    return false;
                }
                const uint64_t addr = regs.at(op.rs1) + ((op.immdHigh << 5U) | op.immdLow);
                memory[addr] = regs.at(op.rs2);
                stores.push_back(addr);
                break;
            }
            default:
                return false;
        }
        regs[0] = 0ULL;
        pc = next;
    }
    return pc == code.size() && !physical;
}

TEST(TimestampProgramTest, DivisionModuloAndRingWrites)
{
    const auto previousChip = InnerThreadLocalContainer::GetCurrentChipType();
    ScopeGuard restore([&]() { InnerThreadLocalContainer::SetCurrentChipType(previousChip); });
    InnerThreadLocalContainer::SetCurrentChipType(CHIP_DAVID);
    RtStarsTimestampTaskFc unsupportedFc = {};
    RtStarsTimestampFcPara fcPara = {};
    fcPara.memAddr = TIMESTAMP_RECORDS_ADDR;
    fcPara.counterAddr = TIMESTAMP_COUNTER_ADDR;
    fcPara.syscntAddr = TIMESTAMP_SYSCNT_ADDR;
    fcPara.recordCapacity = 1U;
    fcPara.ticksPerUs = 100U;
    uint32_t unsupportedSize = 0U;
    EXPECT_EQ(ConstructTimestampTaskFc(unsupportedFc, fcPara, unsupportedSize), RT_ERROR_FEATURE_NOT_SUPPORT);
    const uint64_t values[] = {0ULL,        1ULL,        9ULL,
                               10ULL,       19ULL,       20ULL,
                               49ULL,       50ULL,       51ULL,
                               99ULL,       100ULL,      999ULL,
                               1000ULL,     1001ULL,     (1ULL << 32U) - 1ULL,
                               1ULL << 32U, 1ULL << 63U, UINT64_MAX - 1ULL,
                               UINT64_MAX};
    for (const uint32_t ticksPerUs : {50U, 1000U}) {
        for (const uint32_t capacity : {1U, 3U, 8U, 255U, UINT32_MAX / 16U}) {
            fcPara.recordCapacity = capacity;
            fcPara.ticksPerUs = ticksPerUs;
            RtStarsTimestampTaskFc fc = {};
            uint32_t size = 0U;
            ASSERT_EQ(ConstructTimestampTaskFc(fc, fcPara, size), RT_ERROR_NONE);
            std::vector<uint32_t> code(size / sizeof(uint32_t));
            std::memcpy(code.data(), &fc, size);
            std::map<uint64_t, uint64_t> memory;
            std::vector<uint64_t> reads;
            std::vector<uint64_t> stores;
            const uint64_t tail = TIMESTAMP_RECORDS_ADDR + capacity * 16ULL;
            memory[tail] = 0xA5A5ULL;
            for (const uint64_t ticks : values) {
                for (const uint64_t count : values) {
                    SCOPED_TRACE(testing::Message() << ticksPerUs << "/" << capacity << "/" << ticks << "/" << count);
                    memory[TIMESTAMP_COUNTER_ADDR] = count;
                    ASSERT_TRUE(RunTimestampCode(code, ticks, memory, reads, stores));
                    const uint64_t slot = TIMESTAMP_RECORDS_ADDR + count % capacity * 16ULL;
                    EXPECT_EQ(memory.at(slot), ticks / ticksPerUs);
                    EXPECT_EQ(memory.at(slot + 8ULL), count);
                    EXPECT_EQ(memory.at(TIMESTAMP_COUNTER_ADDR), count + 1ULL);
                    EXPECT_EQ(memory.at(tail), 0xA5A5ULL);
                    EXPECT_EQ(reads, (std::vector<uint64_t>{TIMESTAMP_SYSCNT_ADDR, TIMESTAMP_COUNTER_ADDR}));
                    EXPECT_EQ(stores, (std::vector<uint64_t>{slot, slot + 8ULL, TIMESTAMP_COUNTER_ADDR}));
                }
            }
        }
    }
}
} // namespace
