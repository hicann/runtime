/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <thread>

#include "../../rt_utest_api.hpp"
#include "platform_manager_v2.h"
#include "rt_unwrap.h"
#include "aicpu_timeout_control.h"

rtError_t LaunchHostFuncNormalStub(
    cce::runtime::ApiImpl* impl, Stream* const stm, const rtCallback_t callBackFunc, void* const fnData,
    const bool isBlock)
{
    if (callBackFunc == nullptr) {
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    (void)callBackFunc(fnData);
    return RT_ERROR_NONE;
}

rtError_t LaunchHostFuncFailStub(
    cce::runtime::ApiImpl* impl, Stream* const stm, const rtCallback_t callBackFunc, void* const fnData,
    const bool isBlock)
{
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

class ApiTestSoma950 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        RawDevice* rawDevice = new RawDevice(0);
        delete rawDevice;
        std::cout << "engine test start" << std::endl;
    }

    virtual void SetUp()
    {
        MOCKER(AicpuTimeoutControl::CheckKernelSupported).stubs().will(returnValue(RT_ERROR_NONE));
        (void)rtSetDevice(0);
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        MOCKER_CPP(&ApiImplSoma::SomaAicpuKernelLaunch).stubs().will(returnValue(RT_ERROR_NONE));
        delete rawDevice;
    }

    virtual void TearDown()
    {
        (void)rtDeviceReset(0);
        GlobalMockObject::verify();
    }
};

TEST_F(ApiTestSoma950, MemPoolApisWithoutCurrentContext)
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
    uint64_t fakeVa = (1ULL << 32);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(fakeVa))
        .will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(rtMemPoolCreate(&memPool, &poolProps), RT_ERROR_NONE);

    rtError_t createRet = RT_ERROR_NONE;
    rtError_t destroyRet = RT_ERROR_NONE;
    rtError_t setAttrRet = RT_ERROR_NONE;
    rtError_t getAttrRet = RT_ERROR_NONE;
    rtError_t trimRet = RT_ERROR_NONE;
    bool hasNoCurrentContext = false;
    std::thread worker([&]() {
        hasNoCurrentContext = (Runtime::Instance()->CurrentContext() == nullptr);
        rtMemPool_t workerMemPool = nullptr;
        uint64_t releaseThreshold = 0;
        createRet = rtMemPoolCreate(&workerMemPool, &poolProps);
        destroyRet = rtMemPoolDestroy(memPool);
        setAttrRet = rtMemPoolSetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
        getAttrRet = rtMemPoolGetAttr(memPool, rtMemPoolAttrReleaseThreshold, &releaseThreshold);
        trimRet = rtMemPoolTrimTo(memPool, 0);
    });
    worker.join();

    EXPECT_TRUE(hasNoCurrentContext);
    EXPECT_EQ(createRet, ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(destroyRet, ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(setAttrRet, ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(getAttrRet, ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(trimRet, ACL_ERROR_RT_CONTEXT_NULL);

    EXPECT_EQ(rtMemPoolDestroy(memPool), RT_ERROR_NONE);
    delete device;
}

TEST_F(ApiTestSoma950, MallocFromPoolAsyncSuccess)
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
    uint64_t fakeVa = (1ULL << 32);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(fakeVa))
        .will(returnValue(RT_ERROR_NONE));
    error = rtMemPoolCreate(&memPoolId, &poolProps);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t size = 1;
    void* devPtr = nullptr;
    rtMemType_t asyncpolicy = RT_MEMORY_DEFAULT;
    rtError_t ret = rtMemPoolMallocAsync(&devPtr, size, memPoolId, streamId);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolFreeAsync(devPtr, streamId);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(ApiTestSoma950, rt_free_from_mempool_normal)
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
    uint64_t fakeVa = (1ULL << 32);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(fakeVa))
        .will(returnValue(RT_ERROR_NONE));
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
    delete device;
}

TEST_F(ApiTestSoma950, rt_free_from_mempool_invaild_ptr)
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
    uint64_t fakeVa = (1ULL << 32);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(fakeVa))
        .will(returnValue(RT_ERROR_NONE));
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

    delete device;
}

TEST_F(ApiTestSoma950, rt_free_from_mempool_nullptr_stm)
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
    uint64_t fakeVa = (1ULL << 32);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(fakeVa))
        .will(returnValue(RT_ERROR_NONE));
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

TEST_F(ApiTestSoma950, rt_sync_alloc_and_async_free)
{
    ApiImpl* apiImplObj = static_cast<ApiImpl*>(Runtime::Instance()->ApiImpl_());
    MOCKER_CPP_VIRTUAL(*apiImplObj, &ApiImpl::LaunchHostFunc).stubs().will(invoke(LaunchHostFuncNormalStub));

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

    delete device;
}

TEST_F(ApiTestSoma950, rt_sync_alloc_and_async_free_failed)
{
    ApiImpl* apiImplObj = static_cast<ApiImpl*>(Runtime::Instance()->ApiImpl_());
    MOCKER_CPP_VIRTUAL(*apiImplObj, &ApiImpl::LaunchHostFunc).stubs().will(invoke(LaunchHostFuncFailStub));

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

    delete device;
}

drvError_t halMemPoolFreeSyncNormalStub(void* pp)
{
    RT_LOG(RT_LOG_DEBUG, "halMemPoolFreeSync Normal ptr=%" PRIx64 ".", RtPtrToValue(pp));
    return DRV_ERROR_NONE;
}

TEST_F(ApiTestSoma950, rt_async_alloc_and_sync_free)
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
    uint64_t fakeVa = (1ULL << 32);
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::StreamMemPoolCreate)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(fakeVa))
        .will(returnValue(RT_ERROR_NONE));
    ret = rtMemPoolCreate(&memPoolId, &poolProps);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    size_t size = (1UL << 30);
    void* ptr = nullptr;
    ret = rtMemPoolMallocAsync(&ptr, size, memPoolId, streamId);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    // Allocate without freeing: no cached candidates, so implicit trim does not call the driver.
    rtStreamSynchronize(streamId);

    MOCKER_CPP(&halMemPoolFreeSync)
        .stubs()
        .will(returnValue(DRV_ERROR_NONE))
        .then(invoke(halMemPoolFreeSyncNormalStub));

    ret = rtFree(ptr);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemPoolDestroy(memPoolId);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    delete device;
}

// ---- SetAccess/GetAccess fixture (same environment as ApiTestSoma950, only the SetUp/TearDown needed here) ----
class ApiTestSomaAccess950 : public testing::Test {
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
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
    }

    virtual void TearDown()
    {
        (void)rtDeviceReset(0);
        GlobalMockObject::verify();
    }
};

// ---- MemPoolSetAccess / MemPoolGetAccess (rt layer of aclrtMemPoolSetAccess/GetAccess,
// ---- ported from 910B to the A5/950 platform) ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessSuccess)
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

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;

    // Device count check relies on a successful GetDeviceCount mock with devCnt >= 1
    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // Peer pre-check goes through NpuDriver::DeviceCanAccessPeer; hal stub defaults treat devices as accessible
    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemPoolSetAccess(memPool, &desc, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// flags=NONE is valid: it clears that device access right and should reach the driver successfully
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessNoneFlags)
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

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_NONE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemPoolSetAccess(memPool, &desc, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessInvalid)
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

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;

    // Null pool
    EXPECT_NE(rtMemPoolSetAccess(nullptr, &desc, 1), RT_ERROR_NONE);
    // Null desc
    EXPECT_NE(rtMemPoolSetAccess(memPool, nullptr, 1), RT_ERROR_NONE);

    // Non-DEVICE location type (HOST)
    rtMemAccessDesc hostDesc = desc;
    hostDesc.location.type = RT_MEMORY_LOC_HOST;
    EXPECT_NE(rtMemPoolSetAccess(memPool, &hostDesc, 1), RT_ERROR_NONE);

    // Invalid flags (neither READ nor READWRITE)
    rtMemAccessDesc badFlags = desc;
    badFlags.flags = static_cast<rtMemAccessFlags>(0x2);
    EXPECT_NE(rtMemPoolSetAccess(memPool, &badFlags, 1), RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

TEST_F(ApiTestSomaAccess950, rtMemPoolGetAccessSuccess)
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

    rtMemLocation loc = {};
    loc.type = RT_MEMORY_LOC_DEVICE;
    loc.id = 0;
    uint64_t flags = 0;

    // Device count check relies on a successful GetDeviceCount mock with devCnt >= 1
    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER(halMemPoolGetAccess).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemPoolGetAccess(memPool, &loc, &flags);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // Null pool / null pointer
    EXPECT_NE(rtMemPoolGetAccess(nullptr, &loc, &flags), RT_ERROR_NONE);
    EXPECT_NE(rtMemPoolGetAccess(memPool, nullptr, &flags), RT_ERROR_NONE);
    EXPECT_NE(rtMemPoolGetAccess(memPool, &loc, nullptr), RT_ERROR_NONE);

    // Non-DEVICE location type
    rtMemLocation hostLoc = {};
    hostLoc.type = RT_MEMORY_LOC_HOST;
    EXPECT_NE(rtMemPoolGetAccess(memPool, &hostLoc, &flags), RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// End to end: Set READWRITE then Get asserts flags, guarding against a stub default faking the read-back
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessAndGetAccessEndToEnd)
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

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // Peer pre-check uses NpuDriver::DeviceCanAccessPeer, whose hal stub default reports devices accessible
    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemPoolSetAccess(memPool, &desc, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // The GetAccess mock writes READWRITE and the test asserts the read-back value
    uint64_t getFlags = RT_MEM_ACCESS_FLAGS_READWRITE;
    MOCKER(halMemPoolGetAccess)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&getFlags, sizeof(getFlags)))
        .will(returnValue(DRV_ERROR_NONE));
    uint64_t flags = RT_MEM_ACCESS_FLAGS_NONE;
    error = rtMemPoolGetAccess(memPool, &desc.location, &flags);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(flags, RT_MEM_ACCESS_FLAGS_READWRITE); // key: assert the flags value

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// Driver reports MEM_ACCESS_TYPE_MAX when the location holds no grant; it must not leak to users
TEST_F(ApiTestSomaAccess950, rtMemPoolGetAccessInvalidFlags)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    uint64_t getFlags = MEM_ACCESS_TYPE_MAX;
    MOCKER(halMemPoolGetAccess)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&getFlags, sizeof(getFlags)))
        .will(returnValue(DRV_ERROR_NONE));

    rtMemLocation loc = {};
    loc.type = RT_MEMORY_LOC_DEVICE;
    loc.id = 1;
    uint64_t flags = RT_MEM_ACCESS_FLAGS_NONE;
    EXPECT_EQ(rtMemPoolGetAccess(memPool, &loc, &flags), ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// devMaxCnt boundary: location.id equal to the device count is rejected with EE1011 (same for Set/Get)
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessDeviceIdOutOfRange)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // id == devCnt (just out of range) with other fields valid: rejected by SomaApi before reaching the driver
    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 8;
    EXPECT_NE(rtMemPoolSetAccess(memPool, &desc, 1), RT_ERROR_NONE);

    rtMemLocation loc = {};
    loc.type = RT_MEMORY_LOC_DEVICE;
    loc.id = 8;
    uint64_t flags = 0;
    EXPECT_NE(rtMemPoolGetAccess(memPool, &loc, &flags), RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- SomaApi duty: rsv must be all zero (defensive contract, non-zero is rejected) ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessNonZeroRsv)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // Non-zero rsv[0] with other fields valid: rejected by SomaApi before reaching the driver
    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;
    desc.rsv[0] = 1;
    // The rt C API converts the internal code to the public code (107000) via ERROR_RETURN_WITH_EXT_ERRCODE
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- SomaApi duty: self-grant (desc.location.id == owning device) is rejected with EE1011 before the driver ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessSelfDeviceRejected)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // The driver stub returns success: a leaked self-grant desc would make the API succeed and expose the leak
    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_NONE));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 0; // same as the owning device devId=0
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- SomaApi duty: unknown pool (unregistered handle) is rejected with EE1017 ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessPoolNotExist)
{
    RawDevice* device = new RawDevice(0);
    device->Init();

    // Wild handle absent from PoolRegistry: QueryMemPool fails the lookup without dereferencing
    rtMemPool_t fakePool = reinterpret_cast<rtMemPool_t>(0xdeadbeefULL);
    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 0;
    EXPECT_EQ(rtMemPoolSetAccess(fakePool, &desc, 1), ACL_ERROR_RT_PARAM_INVALID);

    rtMemLocation loc = {};
    loc.type = RT_MEMORY_LOC_DEVICE;
    loc.id = 0;
    uint64_t flags = 0;
    EXPECT_EQ(rtMemPoolGetAccess(fakePool, &loc, &flags), ACL_ERROR_RT_PARAM_INVALID);

    delete device;
}

// ---- SomaApi duty: a GetDeviceCount failure makes the devMaxCnt check impossible, so reject ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessGetDeviceCountFail)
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

    int32_t devCnt = 0;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 0;
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- NpuDriver duty: peer pre-check failure (canAccessPeer=0) is rejected ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessPeerNotAccessible)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // Peer pre-check: canAccessPeer=0 (devices not connected); even with all other checks
    // passing, NpuDriver rejects it (EE1011); the out param must be written explicitly
    int32_t canAccessPeer = 0;
    MOCKER_CPP(&NpuDriver::DeviceCanAccessPeer)
        .stubs()
        .with(outBoundP(&canAccessPeer, sizeof(canAccessPeer)), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- Peer pre-check: halDeviceCanAccessPeer failure is propagated, not treated as accessible ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessCanAccessPeerFailed)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // The driver cannot tell whether the peer is reachable: the query result must not be trusted
    int32_t canAccessPeer = 0;
    MOCKER_CPP(&NpuDriver::DeviceCanAccessPeer)
        .stubs()
        .with(outBoundP(&canAccessPeer, sizeof(canAccessPeer)), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- Revoking access (NONE) must skip the peer check so topology errors cannot block revocation ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessRevokeSkipsPeerCheck)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP(&NpuDriver::DeviceCanAccessPeer).expects(never());
    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_NONE));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_NONE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- NpuDriver + rt C API duties: HAL returns NOT_SUPPORT -> end-to-end FEATURE_NOT_SUPPORT fallback ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessHalNotSupport)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // After the peer pre-check with hal_stub defaults (accessible), the HAL symbol exists
    // but lacks the feature (e.g. an old driver):
    // NpuDriver falls back to NOT_SUPPORT and the rt C API maps it to the unified public code
    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- NpuDriver duty: a generic HAL error is converted and passed through ----
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessHalError)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // Peer pre-check uses hal_stub defaults (accessible): halDeviceCanAccessPeer is a
    // strong symbol that MOCKER cannot hook
    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;
    EXPECT_NE(rtMemPoolSetAccess(memPool, &desc, 1), RT_ERROR_NONE);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- NpuDriver duty: access rights are immutable; HAL returns DRV_ERROR_BUSY
// ---- (type switch rejected or lock contention) ----
// BUSY takes the dedicated WARN branch that logs the reason; the return code matches the
// generic driver error path (drvErrMap_ has no entry for 13, so RT_ERROR_DRV_ERR is used
// and the C API normalizes it to ACL_ERROR_RT_DRV_INTERNAL_ERROR)
TEST_F(ApiTestSomaAccess950, rtMemPoolSetAccessBusy)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    // Peer pre-check uses hal_stub defaults (accessible): halDeviceCanAccessPeer is a
    // strong symbol that MOCKER cannot hook
    MOCKER(halMemPoolSetAccess).stubs().will(returnValue(DRV_ERROR_BUSY));

    rtMemAccessDesc desc = {};
    desc.flags = RT_MEM_ACCESS_FLAGS_READWRITE;
    desc.location.type = RT_MEMORY_LOC_DEVICE;
    desc.location.id = 1;
    EXPECT_EQ(rtMemPoolSetAccess(memPool, &desc, 1), ACL_ERROR_RT_DRV_INTERNAL_ERROR);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}

// ---- NpuDriver + rt C API duties: HAL NOT_SUPPORT fallback for GetAccess ----
TEST_F(ApiTestSomaAccess950, rtMemPoolGetAccessHalNotSupport)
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

    int32_t devCnt = 8;
    MOCKER_CPP_VIRTUAL(*device->driver_, &Driver::GetDeviceCount)
        .stubs()
        .with(outBoundP(&devCnt, sizeof(devCnt)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER(halMemPoolGetAccess).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    rtMemLocation loc = {};
    loc.type = RT_MEMORY_LOC_DEVICE;
    loc.id = 0;
    uint64_t flags = 0;
    EXPECT_EQ(rtMemPoolGetAccess(memPool, &loc, &flags), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtMemPoolDestroy(memPool);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete device;
}
