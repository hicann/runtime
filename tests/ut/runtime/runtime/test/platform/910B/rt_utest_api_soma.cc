/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "../../rt_utest_api.hpp"
#include "platform_manager_v2.h"
#include "rt_unwrap.h"
#include "runtime_task_manager.h"
#include "soma_driver.hpp"

namespace {
drvError_t (*const g_memPoolTrimLegacy)(soma_mem_pool_t, uint64_t*, uint64_t, uint64_t) =
    static_cast<drvError_t (*)(soma_mem_pool_t, uint64_t*, uint64_t, uint64_t)>(&halMemPoolTrim);
drvError_t (*const g_memPoolTrimNew)(soma_mem_pool_t, mem_pool_trim_arg_t*) = &halMemPoolTrimV2;
} // namespace

class CloudV2ApiTestSOMA : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        RawDevice* rawDevice = new RawDevice(0);
        delete rawDevice;
        std::cout << "engine test start" << std::endl;
    }

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        (void)rtSetDevice(0);
        oldChipType = Runtime::Instance()->GetChipType();
        Runtime::Instance()->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
    }

    virtual void TearDown()
    {
        (void)rtDeviceReset(0);
        Runtime::Instance()->SetChipType(oldChipType);
        GlobalContainer::SetRtChipType(oldChipType);
        RefreshTaskFuncPointer(oldChipType);
        GlobalMockObject::verify();
    }

private:
    rtChipType_t oldChipType;
};

TEST_F(CloudV2ApiTestSOMA, rtMemPoolCreate)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    auto memPool1 = memPool;
    EXPECT_EQ(error, RT_ERROR_NONE);
    poolProps.maxSize = (5UL * 1024 * 1024 * 1024);
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolCreateAndDestroy)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (3UL << 39), .reserve = 0};
    size_t totalSize = (2ULL << 40);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtMemPool_t memPool1 = memPool;

    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION))
        .then(returnValue(RT_ERROR_NONE));

    poolProps.maxSize = (2UL << 39);
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolDestroy)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolSetAttr)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t waterMark = (2UL << 30);
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, (void*)&waterMark);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolGetAttr)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t waterMark = (2UL << 30);
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReleaseThreshold, (void*)&waterMark);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(waterMark, 0);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolSetAttrInvalidPool)
{
    rtMemPool_t invalidPool = reinterpret_cast<rtMemPool_t>(0xDEADBEEF);
    uint64_t value = 100;
    rtError_t error = rtMemPoolSetAttr(invalidPool, rtMemPoolAttrReleaseThreshold, &value);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolGetAttrInvalidPool)
{
    rtMemPool_t invalidPool = reinterpret_cast<rtMemPool_t>(0xDEADBEEF);
    uint64_t value = 0;
    rtError_t error = rtMemPoolGetAttr(invalidPool, rtMemPoolAttrReleaseThreshold, &value);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolFreeAsyncKeepsAllocationWhenLaunchFails)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    ASSERT_EQ(error, RT_ERROR_NONE);

    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);

    void* ptr = nullptr;
    constexpr uint64_t allocationSize = 2UL * 1024UL * 1024UL;

    // Succeed the allocation launch, fail the first free launch, then allow the retry.
    MOCKER_CPP(&ApiImplSoma::SomaAicpuKernelLaunch)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE))
        .then(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(rtMemPoolMallocAsync(&ptr, allocationSize, memPool, stream), RT_ERROR_NONE);

    EXPECT_EQ(rtMemPoolFreeAsync(ptr, stream), ACL_ERROR_RT_PARAM_INVALID);
    uint64_t usedSize = 0;
    EXPECT_EQ(rtMemPoolGetAttr(memPool, rtMemPoolAttrUsedMemCurrent, &usedSize), RT_ERROR_NONE);
    EXPECT_EQ(usedSize, allocationSize);
    EXPECT_EQ(SomaApi::GetAllocSize(ptr), allocationSize);

    EXPECT_EQ(rtMemPoolFreeAsync(ptr, stream), RT_ERROR_NONE);
    EXPECT_EQ(rtMemPoolGetAttr(memPool, rtMemPoolAttrUsedMemCurrent, &usedSize), RT_ERROR_NONE);
    EXPECT_EQ(usedSize, 0U);
    EXPECT_EQ(SomaApi::GetAllocSize(ptr), 0U);

    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtMemPoolDestroy(memPool), RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolSetAttrReusePolicy)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t reuseValue = 1;
    error = rtMemPoolSetAttr(memPool, rtMemPoolReuseFollowEventDependencies, &reuseValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolSetAttr(memPool, rtMemPoolReuseAllowOpportunistic, &reuseValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolSetAttr(memPool, rtMemPoolReuseAllowInternalDependencies, &reuseValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolGetAttrReusePolicy)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t reuseValue = 1;
    error = rtMemPoolSetAttr(memPool, rtMemPoolReuseFollowEventDependencies, &reuseValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t getValue = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolReuseFollowEventDependencies, &getValue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(getValue, 1);

    error = rtMemPoolGetAttr(memPool, rtMemPoolReuseAllowOpportunistic, &getValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolGetAttr(memPool, rtMemPoolReuseAllowInternalDependencies, &getValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolSetAttrReservedMemHigh)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t resetValue = 0;
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReservedMemHigh, &resetValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t invalidValue = 100;
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReservedMemHigh, &invalidValue);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolSetAttrUsedMemHighSuccess)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t resetValue = 0;
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrUsedMemHigh, &resetValue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolGetAttrInvalidAttr)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t value = 0;
    rtMemPoolAttr invalidAttr = static_cast<rtMemPoolAttr>(0xFF);
    error = rtMemPoolGetAttr(memPool, invalidAttr, &value);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolSetAttrInvalidAttr)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t value = 100;
    rtMemPoolAttr invalidAttr = static_cast<rtMemPoolAttr>(0xFF);
    error = rtMemPoolSetAttr(memPool, invalidAttr, &value);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolSetAttrReadOnlyAttr)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t value = 100;
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &value);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrUsedMemCurrent, &value);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, MallocFromPoolAsyncRejectsCaptureThenSucceeds)
{
    rtError_t error;
    rtStream_t streamId;
    error = rtStreamCreate(&streamId, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = 1;
    void* devPtr = nullptr;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamId);
    ASSERT_NE(stream, nullptr);
    stream->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    EXPECT_EQ(rtMemPoolMallocAsync(&devPtr, size, memPoolId, streamId), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, nullptr);
    stream->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_INVALIDATED);
    EXPECT_EQ(rtMemPoolMallocAsync(&devPtr, size, memPoolId, streamId), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, nullptr);
    stream->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_NONE);

    rtError_t ret = rtMemPoolMallocAsync(&devPtr, size, memPoolId, streamId);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(devPtr, streamId);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_free_from_mempool_normal)
{
    rtError_t error;
    rtStream_t stream1;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = (2UL * 1024 * 1024);
    void* ptr = nullptr;
    const int32_t stmId = 0;
    rtError_t ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    size = (16UL * 1024 * 1024);
    ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    size = (10UL * 1024 * 1024 * 1024) - (16UL * 1024 * 1024) - (2UL * 1024 * 1024);
    ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_free_from_mempool_invaild_ptr)
{
    rtError_t error;
    rtStream_t stream1;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    void* ptr = nullptr;
    rtError_t ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_NE(ret, RT_ERROR_NONE);

    size_t size = (6ULL << 10);
    const int32_t stmId = 0;
    ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_free_from_mempool_nullptr_stm)
{
    rtError_t error;
    rtStream_t stream1 = nullptr;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = 32;
    void* ptr = nullptr;
    const int32_t stmId = 0;
    rtError_t ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_NE(ret, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimToSuccess)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024),
        .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t minKeepSize = (5UL * 1024 * 1024 * 1024);
    error = rtMemPoolTrimTo(memPool, minKeepSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    minKeepSize = (1UL * 1024 * 1024 * 1024);
    error = rtMemPoolTrimTo(memPool, minKeepSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimToFailed)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtError_t error = rtMemPoolTrimTo(nullptr, (5UL * 1024 * 1024 * 1024));
    EXPECT_NE(error, RT_ERROR_NONE);

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (5UL * 1024 * 1024 * 1024),
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Allocate and free to build candidates; the driver may have partially trimmed, so the host reconciles.
    rtStream_t stream1 = nullptr;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    void* ptr = nullptr;
    error = rtMemPoolMallocAsync(&ptr, (2UL * 1024 * 1024 * 1024), memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP(g_memPoolTrimNew).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemPoolTrimTo(memPool, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // The driver wrote no results back: candidates stay cached and reserved is unchanged.
    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, (2UL * 1024 * 1024 * 1024));

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimToLegacyDriver)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (5UL * 1024 * 1024 * 1024),
        .reserve = 0};
    rtError_t error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStream_t stream1 = nullptr;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    void* ptr = nullptr;
    error = rtMemPoolMallocAsync(&ptr, (2UL * 1024 * 1024 * 1024), memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // A2/A3 (non-A5) uses the legacy four-parameter trim protocol and writes back reserved=0.
    Runtime::Instance()->SetChipType(CHIP_910_B_93);
    GlobalContainer::SetRtChipType(CHIP_910_B_93);
    uint64_t actualReserved = 0;
    MOCKER_CPP(g_memPoolTrimLegacy)
        .stubs()
        .with(mockcpp::any(), outBoundP(&actualReserved, sizeof(actualReserved)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));

    error = rtMemPoolTrimTo(memPool, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, 0U);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_StreamSync_Threshold0G)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t releaseThreshold = 0UL;
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;

    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Driver decision: only the 3GB size2 candidate is released; reserved becomes busy (2GB).
    uint8_t trimArgBuf[sizeof(mem_pool_trim_arg_t) + sizeof(mem_pool_trim_item_t)] = {0};
    mem_pool_trim_arg_t* trimArg = reinterpret_cast<mem_pool_trim_arg_t*>(trimArgBuf);
    trimArg->actualReserved = size1; // actual reserved after trim (= busy size) for host reconciliation
    trimArg->items[0].result = SOMA_TRIM_RESULT_TRIM_SUCCESS;
    trimArg->items[0].size = size2;
    MOCKER_CPP(g_memPoolTrimNew)
        .stubs()
        .with(mockcpp::any(), outBoundP(trimArg, sizeof(trimArgBuf)))
        .will(returnValue(DRV_ERROR_NONE));

    error = rtStreamSynchronize(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Stream sync triggers implicit trim: target watermark 0, reserved shrinks from 5GB to 2GB.
    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, size1);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_EventSync_Threshold1G)
{
    rtStream_t stream1;
    rtEvent_t event;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t releaseThreshold = (1UL * 1024 * 1024 * 1024);
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;

    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Driver decision: target 1GB is below busy (2GB); size2 is released and reserved becomes busy.
    uint8_t trimArgBuf[sizeof(mem_pool_trim_arg_t) + sizeof(mem_pool_trim_item_t)] = {0};
    mem_pool_trim_arg_t* trimArg = reinterpret_cast<mem_pool_trim_arg_t*>(trimArgBuf);
    trimArg->actualReserved = size1; // actual reserved after trim (= busy size) for host reconciliation
    trimArg->items[0].result = SOMA_TRIM_RESULT_TRIM_SUCCESS;
    trimArg->items[0].size = size2;
    MOCKER_CPP(g_memPoolTrimNew)
        .stubs()
        .with(mockcpp::any(), outBoundP(trimArg, sizeof(trimArgBuf)))
        .will(returnValue(DRV_ERROR_NONE));

    error = rtEventSynchronize(event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Event sync triggers implicit trim: target watermark 1GB, reserved shrinks from 5GB to 2GB.
    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, size1);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_DeviceSync_Threshold3G)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t releaseThreshold = (3UL * 1024 * 1024 * 1024);
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;

    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Driver decision: watermark 3GB, the whole candidate is released; reserved shrinks to busy.
    uint8_t trimArgBuf[sizeof(mem_pool_trim_arg_t) + sizeof(mem_pool_trim_item_t)] = {0};
    mem_pool_trim_arg_t* trimArg = reinterpret_cast<mem_pool_trim_arg_t*>(trimArgBuf);
    trimArg->actualReserved = size1;
    trimArg->items[0].result = SOMA_TRIM_RESULT_TRIM_SUCCESS;
    trimArg->items[0].size = size2;
    MOCKER_CPP(g_memPoolTrimNew)
        .stubs()
        .with(mockcpp::any(), outBoundP(trimArg, sizeof(trimArgBuf)))
        .will(returnValue(DRV_ERROR_NONE));

    error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Device sync triggers implicit trim: target watermark 3GB; reserved shrinks to busy (2GB).
    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, size1);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_Malloc)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::DevMemAllocWithFlag)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Set a non-zero watermark; a failed sync allocation must walk all pools and trim to 0 ignoring it.
    uint64_t releaseThreshold = (3UL * 1024 * 1024 * 1024);
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;
    void* ptr3 = nullptr;

    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // This case does not stub the trim driver call: the default stub returns success without writing results,
    // so all candidates stay SKIP_INVALID and the host skips them; reserved stays 5GB.
    size_t mallocSize = (1024UL * 1024 * 1024 * 1024);
    rtMalloc(&ptr3, mallocSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);

    // Failed sync allocation triggers implicit trim ignoring the watermark (target 0); reserved stays 5GB.
    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, size1 + size2);

    rtFree(ptr3);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_MallocRetryOnTrimFailed)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;
    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Simulate a driver trim failure, so implicit trim returns an error.
    MOCKER_CPP(g_memPoolTrimNew).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    // A trim failure does not block the original retry logic: DevMemAlloc is still called twice.
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::DevMemAllocWithFlag)
        .expects(mockcpp::exactly(2))
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    size_t mallocSize = (1024UL * 1024 * 1024 * 1024);
    void* ptr3 = nullptr;
    error = rtMalloc(&ptr3, mallocSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_MallocRetryOnTrimSuccess)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;
    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Driver decision: the size2 candidate is released as a whole and host TrimTo succeeds.
    uint8_t trimArgBuf[sizeof(mem_pool_trim_arg_t) + sizeof(mem_pool_trim_item_t)] = {0};
    mem_pool_trim_arg_t* trimArg = reinterpret_cast<mem_pool_trim_arg_t*>(trimArgBuf);
    trimArg->actualReserved = size1; // actual reserved after trim (= busy size) for host reconciliation
    trimArg->items[0].result = SOMA_TRIM_RESULT_TRIM_SUCCESS;
    trimArg->items[0].size = size2;
    MOCKER_CPP(g_memPoolTrimNew)
        .stubs()
        .with(mockcpp::any(), outBoundP(trimArg, sizeof(trimArgBuf)))
        .will(returnValue(DRV_ERROR_NONE));

    // After a successful implicit trim the allocation is retried, so DevMemAlloc is called twice.
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::DevMemAllocWithFlag)
        .expects(mockcpp::exactly(2))
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    size_t mallocSize = (1024UL * 1024 * 1024 * 1024);
    void* ptr3 = nullptr;
    error = rtMalloc(&ptr3, mallocSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_MultiPool)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (32UL * 1024 * 1024 * 1024); // 32GB total device memory, enough for two 10GB pools
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    // Stub a distinct VA per pool; the default stub returns the same VA for all pools and overlaps.
    uint64_t poolVaA = 0x1000000000UL;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(poolVaA))
        .will(returnValue(RT_ERROR_NONE));

    rtMemPool_t memPoolA = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPoolA, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint64_t releaseThreshold = 0UL;
    error = rtMemPoolSetAttr(memPoolA, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;
    error = rtMemPoolMallocAsync(&ptr1, size1, memPoolA, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPoolA, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Re-stub the second segment VA so the two pools do not overlap.
    GlobalMockObject::reset();
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));
    uint64_t poolVaB = 0x1400000000UL; // 16GB apart from pool A
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(poolVaB))
        .will(returnValue(RT_ERROR_NONE));

    rtMemPool_t memPoolB = nullptr;
    error = rtMemPoolCreate(&memPoolB, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolSetAttr(memPoolB, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr1, size1, memPoolB, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPoolB, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Driver decision: both watermarks are 0, each pool's size2 is released, reserved becomes busy.
    uint8_t trimArgBuf[sizeof(mem_pool_trim_arg_t) + sizeof(mem_pool_trim_item_t)] = {0};
    mem_pool_trim_arg_t* trimArg = reinterpret_cast<mem_pool_trim_arg_t*>(trimArgBuf);
    trimArg->actualReserved = size1; // actual reserved after trim (= busy size) for host reconciliation
    trimArg->items[0].result = SOMA_TRIM_RESULT_TRIM_SUCCESS;
    trimArg->items[0].size = size2;
    MOCKER_CPP(g_memPoolTrimNew)
        .stubs()
        .with(mockcpp::any(), outBoundP(trimArg, sizeof(trimArgBuf)))
        .will(returnValue(DRV_ERROR_NONE));

    error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Device sync walks both pools: watermarks are 0 and both reservations shrink from 5GB to 2GB.
    uint64_t reservedA = 0;
    uint64_t reservedB = 0;
    error = rtMemPoolGetAttr(memPoolA, rtMemPoolAttrReservedMemCurrent, &reservedA);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolGetAttr(memPoolB, rtMemPoolAttrReservedMemCurrent, &reservedB);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(reservedA, size1);
    EXPECT_EQ(reservedB, size1);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPoolA);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPoolB);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_NoFreeMemory)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Allocate without freeing so busy == reserved (no free memory to trim).
    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    void* ptr1 = nullptr;
    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Allocate without freeing: no cached candidates, so the driver trim is not called.
    MOCKER_CPP(g_memPoolTrimNew).expects(mockcpp::never());

    error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);

    // With reserved == busy there is nothing to trim, so reserved stays 2GB.
    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, size1);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_EmptyPoolRegistry)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    // No pool is created: the registry is empty, the loop runs 0 times and device sync still succeeds.
    MOCKER_CPP(g_memPoolTrimNew).expects(mockcpp::never());

    rtError_t error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_DriverTrimFailed)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint64_t releaseThreshold = (3UL * 1024 * 1024 * 1024); // 3GB
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;
    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Simulate a driver trim failure: no output is written back and an error is returned.
    MOCKER_CPP(g_memPoolTrimNew).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Driver trim failed and released nothing; the host keeps the reservation, so reserved stays 5GB.
    uint64_t poolReservedMem = 0;
    error = rtMemPoolGetAttr(memPool, rtMemPoolAttrReservedMemCurrent, &poolReservedMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(poolReservedMem, size1 + size2);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rtMemPoolTrimImplicit_WatermarkGetAttrFailed)
{
    rtStream_t stream1;
    rtError_t error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024); // 16GB total device memory
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPool = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1,
        .devId = 0,
        .handleType = RT_MEM_HANDLE_TYPE_POSIX,
        .maxSize = (10UL * 1024 * 1024 * 1024), // 10GB memory pool
        .reserve = 0};
    error = rtMemPoolCreate(&memPool, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint64_t releaseThreshold = 0UL;
    error = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size1 = (2UL * 1024 * 1024 * 1024); // 2GB
    size_t size2 = (3UL * 1024 * 1024 * 1024); // 3GB
    void* ptr1 = nullptr;
    void* ptr2 = nullptr;
    error = rtMemPoolMallocAsync(&ptr1, size1, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolMallocAsync(&ptr2, size2, memPool, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolFreeAsync(ptr2, stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Watermark query returns a real error (not NOT_SUPPORT): this pool is skipped before the driver trim.
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolGetAttr)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::eq(rtMemPoolAttrReleaseThreshold), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    // Skipping the pool on watermark failure: no driver trim (TrimTo is also skipped) and sync succeeds.
    MOCKER_CPP(g_memPoolTrimNew).expects(mockcpp::never());

    error = rtDeviceSynchronize();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_sync_alloc_and_async_free)
{
    ApiImpl apiImpl_;
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LaunchHostFunc).stubs().will(invoke(LaunchHostFuncNormalStub));

    RawDevice* device = new RawDevice(0);
    device->Init();
    rtStream_t streamId;
    rtError_t ret = rtStreamCreate(&streamId, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    size_t size = (1UL << 30);
    void* ptr;
    ret = rtMalloc(&ptr, size, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, streamId);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    rtStreamSynchronize(streamId);

    ret = rtStreamDestroy(streamId);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_sync_alloc_and_async_free_failed)
{
    ApiImpl apiImpl_;
    MOCKER_CPP_VIRTUAL(apiImpl_, &ApiImpl::LaunchHostFunc).stubs().will(invoke(LaunchHostFuncFailStub));

    RawDevice* device = new RawDevice(0);
    device->Init();
    rtStream_t streamId;
    rtError_t ret = rtStreamCreate(&streamId, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    size_t size = (1UL << 30);
    void* ptr;
    ret = rtMalloc(&ptr, size, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, streamId);
    ASSERT_NE(ret, RT_ERROR_NONE);

    rtStreamSynchronize(streamId);

    ret = rtFree(ptr);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(streamId);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

drvError_t halMemFreeNormalStub(void* pp)
{
    RT_LOG(RT_LOG_DEBUG, "halMemFree Normal ptr=%" PRIx64 ".", RtPtrToValue(pp));
    free(pp);
    return DRV_ERROR_NONE;
}

TEST_F(CloudV2ApiTestSOMA, rt_async_alloc_and_sync_free)
{
    RawDevice* device = new RawDevice(0);
    device->Init();
    rtStream_t streamId;
    rtError_t ret = rtStreamCreate(&streamId, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    size_t totalSize = (16UL << 30);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (1UL << 30), .reserve = 0};
    ret = rtMemPoolCreate(&memPoolId, &poolProps);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    size_t size = (1UL << 30);
    void* ptr = nullptr;
    ret = rtMemPoolMallocAsync(&ptr, size, memPoolId, streamId);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    // Allocate without freeing: no cached candidates, so implicit trim does not call the driver.
    rtStreamSynchronize(streamId);

    MOCKER_CPP(&halMemFree).stubs().will(returnValue(DRV_ERROR_NONE)).then(invoke(halMemFreeNormalStub));

    ret = rtFree(ptr);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(streamId);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_malloc_from_mempool_by_single_reuse)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const int32_t stmId1 = rt_ut::UnwrapOrNull<Stream>(stream1)->Id_();
    const int32_t stmId2 = rt_ut::UnwrapOrNull<Stream>(stream2)->Id_();

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t val = 0;
    rtMemPoolAttr attr = rtMemPoolReuseFollowEventDependencies;
    error = rtMemPoolSetAttr(memPoolId, attr, &val);
    EXPECT_EQ(error, RT_ERROR_NONE);
    attr = rtMemPoolReuseAllowOpportunistic;
    error = rtMemPoolSetAttr(memPoolId, attr, &val);
    EXPECT_EQ(error, RT_ERROR_NONE);
    attr = rtMemPoolReuseAllowInternalDependencies;
    error = rtMemPoolSetAttr(memPoolId, attr, &val);
    EXPECT_EQ(error, RT_ERROR_NONE);
    size_t size = 32;
    void* ptr = nullptr;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    rtError_t ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId1, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    void* ptrReuse = nullptr;
    ret = SomaApi::AllocFromMemPool(&ptrReuse, size, memPoolId, stmId2, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_NE(ptrReuse, ptr);
    EXPECT_EQ(flag, ReuseFlag::REUSE_FLAG_NONE);

    ret = SomaApi::AllocFromMemPool(&ptrReuse, size, memPoolId, stmId1, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(ptrReuse, ptr);
    EXPECT_EQ(flag, ReuseFlag::REUSE_FLAG_STANDARD);

    ret = rtStreamDestroy(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_malloc_from_mempool_by_event_reuse)
{
    // The fixture forces CHIP_DAVID to cover the A5 two-parameter trim protocol, which also selects the v200 task
    // function table. The event dependency reuse cases below use plain v100 events whose latest record is updated
    // by the v100 event task path, so switch back to 910B for them.
    Runtime::Instance()->SetChipType(CHIP_910_B_93);
    GlobalContainer::SetRtChipType(CHIP_910_B_93);
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    rtEvent_t event;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const int32_t stmId1 = rt_ut::UnwrapOrNull<Stream>(stream1)->Id_();
    const int32_t stmId2 = rt_ut::UnwrapOrNull<Stream>(stream2)->Id_();

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = 32;
    void* ptr = nullptr;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    rtError_t ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId1, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtEventRecord(event, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamWaitEvent(stream2, event);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    void* ptrReuse = nullptr;
    uint32_t val = 1;
    rtMemPoolAttr attr = rtMemPoolReuseFollowEventDependencies;
    error = rtMemPoolSetAttr(memPoolId, attr, &val);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ret = SomaApi::AllocFromMemPool(&ptrReuse, size, memPoolId, stmId2, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(ptrReuse, ptr);
    EXPECT_EQ(flag, ReuseFlag::REUSE_FLAG_STANDARD);
    ret = rtStreamSynchronize(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamSynchronize(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtEventDestroy(event);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_malloc_from_mempool_by_opport_reuse)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const int32_t stmId1 = rt_ut::UnwrapOrNull<Stream>(stream1)->Id_();
    const int32_t stmId2 = rt_ut::UnwrapOrNull<Stream>(stream2)->Id_();

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t val = 1;
    rtMemPoolAttr attr = rtMemPoolReuseAllowOpportunistic;
    error = rtMemPoolSetAttr(memPoolId, attr, &val);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = 32;
    void* ptr = nullptr;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    rtError_t ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId1, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    void* ptrReuse = nullptr;
    ret = SomaApi::AllocFromMemPool(&ptrReuse, size, memPoolId, stmId2, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(ptrReuse, ptr);
    EXPECT_EQ(flag, ReuseFlag::REUSE_FLAG_STANDARD);

    ret = rtStreamDestroy(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_malloc_from_mempool_by_internal_reuse)
{
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const int32_t stmId1 = rt_ut::UnwrapOrNull<Stream>(stream1)->Id_();
    const int32_t stmId2 = rt_ut::UnwrapOrNull<Stream>(stream2)->Id_();

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t val = 1;
    rtMemPoolAttr attr = rtMemPoolReuseAllowInternalDependencies;
    error = rtMemPoolSetAttr(memPoolId, attr, &val);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = 32;
    void* ptr = nullptr;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    rtError_t ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId1, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    void* ptrReuse = nullptr;
    ret = SomaApi::AllocFromMemPool(&ptrReuse, size, memPoolId, stmId2, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(ptrReuse, ptr);
    EXPECT_EQ(flag, ReuseFlag::REUSE_FLAG_INTERNAL);

    ret = rtStreamDestroy(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_malloc_from_mempool_by_event_reuse_fail)
{
    // See rt_malloc_from_mempool_by_event_reuse: keep the v100 event task path for plain events.
    Runtime::Instance()->SetChipType(CHIP_910_B_93);
    GlobalContainer::SetRtChipType(CHIP_910_B_93);
    rtError_t error;
    rtStream_t stream1;
    rtStream_t stream2;
    rtEvent_t event;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);
    const int32_t stmId1 = rt_ut::UnwrapOrNull<Stream>(stream1)->Id_();
    const int32_t stmId2 = rt_ut::UnwrapOrNull<Stream>(stream2)->Id_();

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = 32;
    void* ptr = nullptr;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    rtError_t ret = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId1, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtEventRecord(event, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamWaitEvent(stream2, event);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(ptr, stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    void* ptrReuse = nullptr;
    ret = SomaApi::AllocFromMemPool(&ptrReuse, size, memPoolId, stmId2, flag);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_NE(ptrReuse, ptr);
    EXPECT_EQ(flag, ReuseFlag::REUSE_FLAG_NONE);
    ret = rtStreamSynchronize(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamSynchronize(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtEventDestroy(event);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_free_soma_ptr_sync_free_success)
{
    rtError_t error;
    rtStream_t stream1 = nullptr;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    const size_t size = (2UL * 1024 * 1024);
    void* ptr = nullptr;
    const int32_t stmId = 0;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    error = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(SomaApi::GetAllocSize(ptr), 0UL);

    error = rtFree(ptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(SomaApi::GetAllocSize(ptr), 0UL);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_free_soma_ptr_sync_free_driver_fail)
{
    rtError_t error;
    rtStream_t stream1 = nullptr;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    const size_t size = (2UL * 1024 * 1024);
    void* ptr = nullptr;
    const int32_t stmId = 0;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    error = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolFreeSync)
        .stubs()
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION));

    error = rtFree(ptr);
    EXPECT_NE(error, RT_ERROR_NONE);
    EXPECT_NE(SomaApi::GetAllocSize(ptr), 0UL);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, rt_free_soma_ptr_sync_free_hal_fail)
{
    rtError_t error;
    rtStream_t stream1 = nullptr;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    const size_t size = (2UL * 1024 * 1024);
    void* ptr = nullptr;
    const int32_t stmId = 0;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    error = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP(&halMemPoolFreeSync).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtFree(ptr);
    EXPECT_NE(error, RT_ERROR_NONE);
    EXPECT_NE(SomaApi::GetAllocSize(ptr), 0UL);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(CloudV2ApiTestSOMA, soma_mem_pool_free_sync_null_ptr)
{
    // Make the hal call fail so an unexpected call would change the result.
    MOCKER_CPP(&halMemPoolFreeSync).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error = SomaApi::MemPoolFreeSync(nullptr);
    EXPECT_EQ(error, RT_ERROR_MEM_POOL_NULL);
}

TEST_F(CloudV2ApiTestSOMA, soma_mem_pool_free_sync_ptr_not_in_pool)
{
    // Make the hal call fail so an unexpected call would change the result.
    MOCKER_CPP(&halMemPoolFreeSync).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    void* ptr = reinterpret_cast<void*>(0x1234UL);
    rtError_t error = SomaApi::MemPoolFreeSync(ptr);
    EXPECT_EQ(error, RT_ERROR_POOL_PTR_NOTFOUND);
}

TEST_F(CloudV2ApiTestSOMA, soma_mem_pool_free_sync_no_ledger_skip_hal)
{
    rtError_t error;
    rtStream_t stream1 = nullptr;
    error = rtStreamCreate(&stream1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* device = new RawDevice(0);
    device->Init();
    size_t totalSize = (16UL * 1024 * 1024 * 1024);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::MemGetInfoEx)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&totalSize, sizeof(totalSize)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP_VIRTUAL(*device, &RawDevice::CheckFeatureSupport).stubs().with(mockcpp::any()).will(returnValue(true));

    rtMemPool_t memPoolId = nullptr;
    rtMemPoolProps poolProps = {
        .side = 1, .devId = 0, .handleType = RT_MEM_HANDLE_TYPE_POSIX, .maxSize = (10UL << 30), .reserve = 0};
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    const size_t size = (2UL * 1024 * 1024);
    void* ptr = nullptr;
    const int32_t stmId = 0;
    ReuseFlag flag = ReuseFlag::REUSE_FLAG_NONE;
    error = SomaApi::AllocFromMemPool(&ptr, size, memPoolId, stmId, flag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(ptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(SomaApi::GetAllocSize(ptr), 0UL);

    // Make the hal call fail so an unexpected call would change the result.
    MOCKER_CPP(&halMemPoolFreeSync).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = SomaApi::MemPoolFreeSync(ptr);
    EXPECT_EQ(error, RT_ERROR_POOL_PTR_NOTFOUND);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}
