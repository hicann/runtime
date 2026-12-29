/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "npu_driver.hpp"
#include "runtime/rt.h"
#include "rts/rts.h"
#include "runtime.hpp"
#include "rt_external_mem.h"
#include "api_impl.hpp"
#include "api_decorator.hpp"
#include "api_error.hpp"
#include "memory_c.hpp"
#include "api_host_memory.hpp"
#include "base_info.hpp"
#include "rt_error_codes.h"
#include "context.hpp"
#include "raw_device.hpp"
#include "acl/acl_api.hpp"
#include "acl/acl_api_error.hpp"
#include "acl_rt_memory_dispatch.h"
#include "thread_local_container.hpp"

using namespace cce::runtime;

class Arch5162MemTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "Arch5162MemTest test start" << std::endl; }

    static void TearDownTestCase() { std::cout << "Arch5162MemTest test end" << std::endl; }

    virtual void SetUp() {}

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }
};

TEST_F(Arch5162MemTest, AclSyncMemoryUsesRealFrontend)
{
    uint32_t src = 0U;
    uint32_t dst = 0U;
    const rtChipType_t originalChipType = GlobalContainer::GetRtChipType();
    GlobalContainer::SetRtChipType(CHIP_5162A);
    AclApi* const aclApi = AclApi::Instance();
    GlobalContainer::SetRtChipType(originalChipType);
    ASSERT_NE(aclApi, nullptr);
    EXPECT_EQ(
        cce::runtime::AclMemcpy(&dst, 1U, &src, 2U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclMemcpy(&dst, 1U, &dst, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT), ACL_SUCCESS);
    EXPECT_EQ(cce::runtime::AclMemset(nullptr, 1U, -1, 1U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMalloc(nullptr, 64U, ACL_MEM_MALLOC_NORMAL_ONLY, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclPointerGetAttributes(&src, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclFree(nullptr), ACL_ERROR_RT_PARAM_INVALID);
    size_t freeSize = 1U;
    size_t totalSize = 2U;
    EXPECT_EQ(
        cce::runtime::AclMemGetInfoEx(
            static_cast<aclrtMemAttr>(ACL_MEM_P2P_HUGE1G + 1),
            static_cast<rtMemInfoType_t>(RT_MEMORYINFO_P2P_HUGE1G + 1), &freeSize, &totalSize),
        ACL_ERROR_RT_INVALID_MEMORY_TYPE);
    EXPECT_EQ(freeSize, 1U);
    EXPECT_EQ(totalSize, 2U);
    EXPECT_EQ(
        aclApi->MemCopy2DSync(&dst, 1U, &src, 1U, 1U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162MemTest, AclMemcpyAsyncUsesRealFrontend)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    const rtChipType_t originalChipType = GlobalContainer::GetRtChipType();
    GlobalContainer::SetRtChipType(CHIP_5162A);
    const aclError result =
        AclMemcpyAsync(&dst, 1U, &src, sizeof(src), ACL_MEMCPY_DEVICE_TO_DEVICE, RT_MEMCPY_DEVICE_TO_DEVICE, nullptr);
    GlobalContainer::SetRtChipType(originalChipType);
    EXPECT_EQ(result, ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(dst, 0U);
}

TEST_F(Arch5162MemTest, AclMemsetAsyncUsesRealFrontend)
{
    uint32_t data = 17U;
    const rtChipType_t originalChipType = GlobalContainer::GetRtChipType();
    GlobalContainer::SetRtChipType(CHIP_5162A);
    EXPECT_EQ(AclMemsetAsync(nullptr, 0U, -1, 0U, nullptr), ACL_SUCCESS);
    EXPECT_EQ(AclMemsetAsync(&data, 1U, -1, sizeof(data), nullptr), ACL_ERROR_RT_PARAM_INVALID);
    GlobalContainer::SetRtChipType(originalChipType);
    EXPECT_EQ(data, 17U);
}

TEST_F(Arch5162MemTest, AclIpcAndBareTgidUnsupportedDispatchPreservesOutputs)
{
    uint32_t pid = 17U;
    int32_t value = 0;
    void* devPtr = &value;
    char key[] = "retained";
    EXPECT_EQ(AclDeviceGetBareTgid(&pid), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclIpcMemGetExportKey(devPtr, sizeof(value), key, sizeof(key), 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclIpcMemImportByKey(&devPtr, key, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclIpcMemClose(key), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pid, 17U);
    EXPECT_EQ(devPtr, &value);
    EXPECT_STREQ(key, "retained");
}

TEST_F(Arch5162MemTest, AclMemcpyAsyncWithOffsetUnsupportedDispatch)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    const void* srcAddr = &src;
    void* dstAddr = &dst;
    EXPECT_EQ(
        AclMemcpyAsyncWithOffset(
            &dstAddr, sizeof(dst), 0U, &srcAddr, sizeof(src), 0U, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE,
            RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(dst, 0U);
}

TEST_F(Arch5162MemTest, AclAsyncMemoryUnsupportedEntriesPreserveOutputs)
{
    constexpr auto kind = ACL_MEMCPY_INNER_DEVICE_TO_DEVICE;
    uint32_t src = 1U;
    uint32_t dst = 0U;
    const void* srcAddr = &src;
    void* dstAddr = &dst;
    size_t descSize = sizeof(dst);
    EXPECT_EQ(
        aclrtMemcpyAsyncWithCondition(&dst, sizeof(dst), &src, sizeof(src), ACL_MEMCPY_DEVICE_TO_DEVICE, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(aclrtGetMemcpyDescSize(kind, &descSize), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(descSize, sizeof(dst));
    EXPECT_EQ(aclrtMemcpyAsyncWithDesc(&dst, kind, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        aclrtMemcpyAsyncWithOffset(&dstAddr, sizeof(dst), 0U, &srcAddr, sizeof(src), 0U, kind, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(dst, 0U);
}

TEST_F(Arch5162MemTest, DevMemAllocCached_Success)
{
    NpuDriver drv;
    void* devPtr = nullptr;
    rtError_t error = drv.DevMemAllocCached(&devPtr, 1024, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(devPtr, nullptr);

    error = drv.DevMemFree(devPtr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(Arch5162MemTest, DevMemAllocCached_NonDefaultPolicy_NotSupport)
{
    NpuDriver drv;
    void* devPtr = nullptr;
    rtError_t error = drv.DevMemAllocCached(&devPtr, 1024, RT_MEMORY_POLICY_HUGE_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    error = drv.DevMemAllocCached(&devPtr, 1024, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162MemTest, DevMemAllocCached_HalMemAllocFail)
{
    NpuDriver drv;
    void* devPtr = nullptr;
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error = drv.DevMemAllocCached(&devPtr, 1024, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(Arch5162MemTest, DevMemFlushCache_Success)
{
    NpuDriver drv;
    rtError_t error = drv.DevMemFlushCache(0x1000, 256);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(Arch5162MemTest, DevMemInvalidCache_Success)
{
    NpuDriver drv;
    rtError_t error = drv.DevMemInvalidCache(0x1000, 256);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(Arch5162MemTest, FlushCache_BaseZero_InvalidValue)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.FlushCache(0U, 256U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(Arch5162MemTest, FlushCache_LenZero_InvalidValue)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.FlushCache(0x1000U, 0U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(Arch5162MemTest, InvalidCache_BaseZero_InvalidValue)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.InvalidCache(0U, 256U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(Arch5162MemTest, InvalidCache_LenZero_InvalidValue)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.InvalidCache(0x1000U, 0U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(Arch5162MemTest, DevMallocCached_NullPtr_InvalidValue)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.DevMallocCached(nullptr, 1024, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(Arch5162MemTest, DevMallocCached_SizeTooLarge_InvalidValue)
{
    ApiImpl apiImpl;
    void* devPtr = nullptr;
    rtError_t error = apiImpl.DevMallocCached(&devPtr, MAX_ALLOC_SIZE + 1, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(Arch5162MemTest, CommonCopySetApiImpls_UseRealImplementations)
{
    ApiImpl apiImpl;

    EXPECT_EQ(apiImpl.MemCopySync(nullptr, 0U, nullptr, 0U, RT_MEMCPY_HOST_TO_HOST), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(
        apiImpl.MemcpyAsync(nullptr, 0U, nullptr, 0U, RT_MEMCPY_HOST_TO_HOST, nullptr, nullptr, nullptr, true, nullptr),
        RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.MemSetSync(nullptr, 0U, 0U, 0U), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(apiImpl.MemsetAsync(nullptr, 0U, 0U, 0U, nullptr), RT_ERROR_CONTEXT_NULL);
}

TEST_F(Arch5162MemTest, ManagedMemAllocApiImpl_ReturnNotSupport)
{
    ApiImpl apiImpl;
    EXPECT_EQ(apiImpl.ManagedMemAlloc(nullptr, 0U, 0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162MemTest, UnsupportedMemoryCopyApiImpls_ReturnNotSupport)
{
    ApiImpl apiImpl;
    ApiDecorator api(&apiImpl);
    ApiErrorDecorator errorApi(&apiImpl);
    EXPECT_EQ(api.MemWriteTimestamp(nullptr, 0U, nullptr, nullptr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(errorApi.MemWriteTimestamp(nullptr, 0U, nullptr, nullptr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(MemWriteTimestamp(nullptr, 0U, nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);

    EXPECT_EQ(apiImpl.MemCopySyncEx(nullptr, 0U, nullptr, 0U, RT_MEMCPY_HOST_TO_HOST), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.RtsMemcpyAsync(nullptr, 0U, nullptr, 0U, static_cast<rtMemcpyKind>(0), nullptr, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.RtsMemcpy(nullptr, 0U, nullptr, 0U, static_cast<rtMemcpyKind>(0), nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.SetMemcpyDesc(nullptr, nullptr, nullptr, 0U, static_cast<rtMemcpyKind>(0), nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.MemcpyAsyncWithDesc(nullptr, nullptr, static_cast<rtMemcpyKind>(0), nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.MemcpyAsyncPtr(nullptr, 0U, 0U, nullptr, nullptr, false), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.ReduceAsync(
            nullptr, nullptr, 0U, static_cast<rtRecudeKind_t>(0), static_cast<rtDataType_t>(0), nullptr, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.ReduceAsyncV2(
            nullptr, nullptr, 0U, static_cast<rtRecudeKind_t>(0), static_cast<rtDataType_t>(0), nullptr, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.MemCopy2DSync(nullptr, 0U, nullptr, 0U, 0U, 0U, RT_MEMCPY_HOST_TO_HOST, static_cast<rtMemcpyKind>(0)),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.MemCopy2DAsync(
            nullptr, 0U, nullptr, 0U, 0U, 0U, nullptr, RT_MEMCPY_HOST_TO_HOST, static_cast<rtMemcpyKind>(0)),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.MemcpyHostTask(nullptr, 0U, nullptr, 0U, RT_MEMCPY_HOST_TO_HOST, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.MemcpyBatch(nullptr, nullptr, nullptr, 0U, nullptr, nullptr, 0U, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        apiImpl.MemcpyBatchAsync(nullptr, nullptr, nullptr, nullptr, 0U, nullptr, nullptr, 0U, nullptr, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.MemWaitValue(nullptr, 0U, 0U, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.StreamBatchMemOp(nullptr, 0U, 0U, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162MemTest, DevMallocApiImpl_ReturnNotSupport)
{
    ApiImpl apiImpl;

    EXPECT_EQ(
        apiImpl.DevMalloc(nullptr, 0U, static_cast<rtMallocPolicy>(0), static_cast<rtMallocAdvise>(0), nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162MemTest, OnlyBuiltApiModulesAreRegistered)
{
    Runtime rt;
    ASSERT_EQ(rt.InitApiImplies(), RT_ERROR_NONE);
    rt.RegisterApiModules();
    EXPECT_EQ(rt.ApiMbuf_(), nullptr);
    EXPECT_EQ(rt.ApiKernelFunc_(), nullptr);
    EXPECT_EQ(rt.ApiEsched_(), nullptr);
    EXPECT_EQ(rt.ApiSnapshot_(), nullptr);
    EXPECT_EQ(rt.ApiRtConfig_(), nullptr);
    EXPECT_EQ(rt.ApiDeviceTopology_(), nullptr);
    EXPECT_EQ(rt.ApiKernelArgs_(), nullptr);
    EXPECT_EQ(rt.ApiIpcMemory_(), nullptr);
    EXPECT_EQ(rt.ApiHostMemory_(), nullptr);
    EXPECT_EQ(rt.ApiVmm_(), nullptr);
    EXPECT_EQ(rt.ApiSoma_(), nullptr);
    EXPECT_EQ(rt.ApiXpu_(), nullptr);
    EXPECT_NE(rt.ApiEvent_(), nullptr);
}

TEST_F(Arch5162MemTest, UnsupportedMemoryQueryApiImpls_ReturnNotSupport)
{
    ApiImpl apiImpl;

    EXPECT_EQ(apiImpl.CheckMemType(nullptr, 0U, 0U, nullptr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.GetMemUsageInfo(0U, nullptr, 0U, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiImpl.MemPrefetchToDevice(nullptr, 0U, 0), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162MemTest, MemGetInfoEx_Success)
{
    NpuDriver drv;
    size_t freeSize = 0U;
    size_t totalSize = 0U;
    struct MemInfo halInfo = {};
    MOCKER(halMemGetInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&halInfo, sizeof(halInfo)))
        .will(returnValue(DRV_ERROR_NONE));
    const rtError_t error = drv.MemGetInfoEx(0U, RT_MEMORYINFO_DDR, &freeSize, &totalSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(freeSize, 0U);
    EXPECT_EQ(totalSize, 0U);
}

TEST_F(Arch5162MemTest, MemGetInfoEx_InvalidType_ReturnInvalidMemoryType)
{
    NpuDriver drv;
    const DevProperties props = {};
    drv.RefreshDevProperties(props);
    size_t freeSize = 0U;
    size_t totalSize = 0U;
    const rtError_t error = drv.MemGetInfoEx(0U, static_cast<rtMemInfoType_t>(-1), &freeSize, &totalSize);
    EXPECT_EQ(error, RT_ERROR_INVALID_MEMORY_TYPE);
}

TEST_F(Arch5162MemTest, ApiImplMemGetInfoEx_MissingContext_ReturnContextNull)
{
    ApiImpl api;
    size_t freeSize = 17U;
    size_t totalSize = 29U;
    MOCKER_CPP(&ApiImpl::CurrentContext)
        .expects(once())
        .with(eq(true), eq(DEFAULT_DEVICE_ID))
        .will(returnValue(static_cast<Context*>(nullptr)));

    EXPECT_EQ(api.MemGetInfoEx(RT_MEMORYINFO_DDR, &freeSize, &totalSize), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(freeSize, 17U);
    EXPECT_EQ(totalSize, 29U);
}

TEST_F(Arch5162MemTest, ApiImplMemGetInfoEx_QueriesNormalDdrAndReturnsOutputs)
{
    ApiImpl api;
    NpuDriver driver;
    RawDevice device(3U);
    Context context(&device, false);
    size_t freeSize = 0U;
    size_t totalSize = 0U;
    // outBoundP must infer size_t* to match the driver's output parameters.
    size_t fSize = 4096U;
    size_t tSize = 8192U;
    MOCKER_CPP(&ApiImpl::CurrentContext).expects(once()).will(returnValue(&context));
    // Isolate API delegation from context registration and device initialization.
    MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(&device, &RawDevice::Driver_).stubs().will(returnValue(static_cast<Driver*>(&driver)));
    MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::MemGetInfoEx)
        .expects(once())
        .with(eq(3U), eq(RT_MEMORYINFO_DDR_NORMAL), outBoundP(&fSize, sizeof(fSize)), outBoundP(&tSize, sizeof(tSize)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(api.MemGetInfoEx(RT_MEMORYINFO_DDR, &freeSize, &totalSize), RT_ERROR_NONE);
    EXPECT_EQ(freeSize, fSize);
    EXPECT_EQ(totalSize, tSize);
}

TEST_F(Arch5162MemTest, ApiImplMemGetInfoEx_PropagatesDriverFailure)
{
    ApiImpl api;
    NpuDriver driver;
    RawDevice device(3U);
    Context context(&device, false);
    size_t freeSize = 17U;
    size_t totalSize = 29U;
    MOCKER_CPP(&ApiImpl::CurrentContext).expects(once()).will(returnValue(&context));
    MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(&device, &RawDevice::Driver_).stubs().will(returnValue(static_cast<Driver*>(&driver)));
    MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::MemGetInfoEx)
        .expects(once())
        .with(eq(3U), eq(RT_MEMORYINFO_DDR_NORMAL), eq(&freeSize), eq(&totalSize))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(api.MemGetInfoEx(RT_MEMORYINFO_DDR, &freeSize, &totalSize), RT_ERROR_DRV_ERR);
    EXPECT_EQ(freeSize, 17U);
    EXPECT_EQ(totalSize, 29U);
}

class Arch5162RtMemTest : public testing::Test {
protected:
    virtual void SetUp()
    {
        const rtChipType_t originalChipType = GlobalContainer::GetRtChipType();
        GlobalContainer::SetRtChipType(CHIP_5162A);
        AclApi* const aclApi = AclApi::Instance();
        GlobalContainer::SetRtChipType(originalChipType);
        ASSERT_NE(aclApi, nullptr);
    }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }
};

TEST_F(Arch5162RtMemTest, UnsupportedAllocEntriesDoNotTouchOutput)
{
    uint32_t memory = 0U;
    void* ptr = &memory;
    EXPECT_EQ(
        rtMallocCached(&ptr, 1024U, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, DEFAULT_MODULEID),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclMallocHost(&ptr, 1U, DEFAULT_MODULEID), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclMallocHostWithCfg(&ptr, 1U, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        cce::runtime::AclMemAlloc(&ptr, 1U, ACL_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        cce::runtime::AclMemAlloc(&ptr, 1U, ACL_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_TS, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ptr, &memory);
}

TEST_F(Arch5162RtMemTest, AclMallocCached_NullPtr_InvalidValue)
{
    EXPECT_EQ(
        cce::runtime::AclMallocCached(
            nullptr, 1024U, ACL_MEM_MALLOC_NORMAL_ONLY, 1024U, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, DEFAULT_MODULEID),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(Arch5162RtMemTest, AclMallocCached_SizeZero_InvalidValue)
{
    void* devPtr = nullptr;
    const aclError error = cce::runtime::AclMallocCached(
        &devPtr, 0U, ACL_MEM_MALLOC_NORMAL_ONLY, 0U, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, DEFAULT_MODULEID);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(Arch5162RtMemTest, AclMallocCached_NoContext_ContextNull)
{
    void* devPtr = nullptr;
    const aclError error = cce::runtime::AclMallocCached(
        &devPtr, 1024U, ACL_MEM_MALLOC_NORMAL_ONLY, 1024U, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, DEFAULT_MODULEID);
    EXPECT_EQ(error, ACL_ERROR_RT_CONTEXT_NULL);
}

TEST_F(Arch5162RtMemTest, DevMallocCached_NoContext_ContextNull)
{
    ApiImpl apiImpl;
    void* devPtr = nullptr;
    rtError_t error = apiImpl.DevMallocCached(&devPtr, 1024, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_CONTEXT_NULL);
}

TEST_F(Arch5162RtMemTest, AclMallocCached_NonDefaultPolicy_NoContext_ContextNull)
{
    void* devPtr = nullptr;
    const aclError error = cce::runtime::AclMallocCached(
        &devPtr, 1024U, ACL_MEM_MALLOC_HUGE_ONLY, 1024U, RT_MEMORY_POLICY_HUGE_PAGE_ONLY, DEFAULT_MODULEID);
    EXPECT_EQ(error, ACL_ERROR_RT_CONTEXT_NULL);
}

TEST_F(Arch5162RtMemTest, UnsupportedHostEntriesDoNotTouchOutputs)
{
    uint32_t count = 3U;
    void* devPtr = &count;
    aclrtHostMemMapCapability capabilities = ACL_RT_HOST_MEM_MAP_SUPPORTED;
    EXPECT_EQ(
        cce::runtime::AclHostRegister(&count, 4U, ACL_HOST_REGISTER_MAPPED, &devPtr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclHostRegisterV2(&count, 4U, ACL_HOST_REG_MAPPED), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclHostGetDevicePointer(&count, &devPtr, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclHostGetDevicePointerAddrRange(nullptr, &count), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclHostUnregister(&count), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        cce::runtime::AclHostMemMapCapabilities(0U, ACL_RT_HAC_TYPE_AIC, &capabilities),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, &count);
    EXPECT_EQ(count, 3U);
    EXPECT_EQ(capabilities, ACL_RT_HOST_MEM_MAP_SUPPORTED);
}

TEST_F(Arch5162RtMemTest, AclFlushCache_BaseZero_InvalidValue)
{
    EXPECT_EQ(cce::runtime::AclFlushCache(nullptr, 256U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(Arch5162RtMemTest, AclFlushCache_LenZero_InvalidValue)
{
    EXPECT_EQ(cce::runtime::AclFlushCache(RtValueToPtr<void*>(0x1000U), 0U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(Arch5162RtMemTest, AclFlushCache_NoContext_ContextNull)
{
    EXPECT_EQ(cce::runtime::AclFlushCache(RtValueToPtr<void*>(0x1000U), 256U), ACL_ERROR_RT_CONTEXT_NULL);
}

TEST_F(Arch5162RtMemTest, AclInvalidCache_BaseZero_InvalidValue)
{
    EXPECT_EQ(cce::runtime::AclInvalidCache(nullptr, 256U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(Arch5162RtMemTest, AclInvalidCache_LenZero_InvalidValue)
{
    EXPECT_EQ(cce::runtime::AclInvalidCache(RtValueToPtr<void*>(0x1000U), 0U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(Arch5162RtMemTest, AclInvalidCache_NoContext_ContextNull)
{
    EXPECT_EQ(cce::runtime::AclInvalidCache(RtValueToPtr<void*>(0x1000U), 256U), ACL_ERROR_RT_CONTEXT_NULL);
}

TEST_F(Arch5162MemTest, AclVmmUnsupportedDispatchPreservesOutputs)
{
    void* virPtr = reinterpret_cast<void*>(0x1000U);
    rtDrvMemHandle handle = reinterpret_cast<rtDrvMemHandle>(0x2000U);
    rtDrvMemProp_t prop = {};
    rtMemAccessDesc desc = {};
    rtMemLocation location = {};
    size_t granularity = 8U;
    uint64_t shareableHandle = 4U;
    uint64_t flags = 2U;
    int32_t pid = 1;
    int fd = -1;
    size_t size = 16U;
    void* base = virPtr;
    EXPECT_EQ(AclReserveMemAddress(&virPtr, size, 0U, nullptr, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclReleaseMemAddress(virPtr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMallocPhysical(&handle, size, &prop, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclFreePhysical(handle), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMapMem(virPtr, size, 0U, handle, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclUnmapMem(virPtr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemMapNoAccess(virPtr, size, 0U, handle, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemSetAccess(virPtr, size, &desc, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemGetAccess(virPtr, &location, &flags), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemRetainAllocationHandle(virPtr, &handle), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemGetAllocationPropertiesFromHandle(handle, &prop), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemGetAddressRange(virPtr, &base, &size), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemExportToShareableHandle(handle, RT_MEM_HANDLE_TYPE_NONE, 0U, &shareableHandle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemExportToShareableHandleV2(handle, ACL_MEM_SHARE_HANDLE_TYPE_DEFAULT, 0U, &shareableHandle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemImportFromShareableHandle(shareableHandle, 0, &handle), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemImportFromShareableHandleV2(&shareableHandle, ACL_MEM_SHARE_HANDLE_TYPE_DEFAULT, 0U, 0, &handle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemSetPidToShareableHandle(shareableHandle, &pid, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemSetPidToShareableHandleV2(&shareableHandle, ACL_MEM_SHARE_HANDLE_TYPE_DEFAULT, &pid, 1U),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemMapSelectedLink(virPtr, size, virPtr, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemMapSetLink(handle, ACL_RT_MEM_ACCESS_LINK_SIO), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemRegisterUbSegment(virPtr, size), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemGetHandleForAddressRange(virPtr, size, ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(virPtr, reinterpret_cast<void*>(0x1000U));
    EXPECT_EQ(handle, reinterpret_cast<rtDrvMemHandle>(0x2000U));
    EXPECT_EQ(base, virPtr);
    EXPECT_EQ(granularity, 8U);
    EXPECT_EQ(shareableHandle, 4U);
    EXPECT_EQ(flags, 2U);
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(size, 16U);
}

TEST_F(Arch5162MemTest, AclWave2UnsupportedDispatchPreservesOutputs)
{
    size_t failIndex = 123U;
    uint32_t value = 42U;
    size_t size = sizeof(value);
    EXPECT_EQ(
        AclMemcpyBatch(nullptr, nullptr, &size, 1U, nullptr, nullptr, 0U, &failIndex, "aclrtMemcpyBatch"),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            nullptr, nullptr, nullptr, &size, 1U, nullptr, nullptr, 0U, &failIndex, nullptr, "aclrtMemcpyBatchAsyncV2"),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemsetD32(&value, sizeof(value), 0U, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclMemsetD32Async(&value, sizeof(value), 0U, 1U, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclLaunchReduceAsyncTask(nullptr, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, nullptr, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclSetMemcpyDesc(
            &value, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, &value, &value,
            sizeof(value), nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(failIndex, 123U);
    EXPECT_EQ(value, 42U);
}

TEST_F(Arch5162MemTest, AclWave2DecoratorStubsKeepOutputsUnchanged)
{
    AclApiErrorDecorator aclApi(nullptr);
    size_t failIndex = 42U;
    uint32_t data = 123U;
    void* overflowAddr = &data;
    size_t size = sizeof(data);
    EXPECT_EQ(
        aclApi.MemcpyBatch(nullptr, nullptr, &size, 1U, nullptr, nullptr, 0U, &failIndex),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        aclApi.MemcpyBatchAsync(nullptr, nullptr, nullptr, &size, 1U, nullptr, nullptr, 0U, &failIndex, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(aclApi.MemsetD32(&data, sizeof(data), 0U, 1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(aclApi.MemsetD32Async(&data, sizeof(data), 0U, 1U, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        aclApi.SetMemcpyDesc(
            &data, &data, &data, sizeof(data), ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE,
            nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        aclApi.ReduceAsync(
            &data, &data, sizeof(data), ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, RT_MEMCPY_SDMA_AUTOMATIC_ADD,
            RT_DATA_TYPE_INT32, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        aclApi.ReduceAsyncV2(
            &data, &data, sizeof(data), ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, RT_MEMCPY_SDMA_AUTOMATIC_ADD,
            RT_DATA_TYPE_INT32, nullptr, &data),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(aclApi.CtxGetOverflowAddr(&overflowAddr), RT_ERROR_FEATURE_NOT_SUPPORT);
    uint32_t pid = 17U;
    int32_t rangeHandle = 23;
    EXPECT_EQ(aclApi.DeviceGetBareTgid(&pid), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(aclApi.MemRegisterUbSegment(&data, sizeof(data)), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        aclApi.MemGetHandleForAddressRange(&data, sizeof(data), ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &rangeHandle),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pid, 17U);
    EXPECT_EQ(rangeHandle, 23);
    EXPECT_EQ(data, 123U);
    EXPECT_EQ(failIndex, 42U);
    EXPECT_EQ(overflowAddr, &data);
}

TEST_F(Arch5162MemTest, RtMemoryFrontendsAndDecoratorsAreUnsupported)
{
    uint32_t data = 17U;
    size_t size = sizeof(data);
    size_t zero = 0U;
    size_t attrsIndex = 0U;
    size_t failIndex = 23U;
    rtMemcpyBatchAttr attrs{};
    void* buffer = &data;
    int32_t fd = 31;
    alignas(64) uint32_t desc[16]{};
    rtReduceInfo_t reduceInfo{};
    rtTaskCfgInfo_t cfg{};

    EXPECT_EQ(rtsMemsetAsync(nullptr, 0, 0, 0, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtMemsetD32(&data, size, 0, 1), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtMemsetD32Async(nullptr, 0, 0, 0, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatch(&buffer, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatch(&buffer, &buffer, &zero, 1, &attrs, &attrsIndex, 1, &failIndex),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatchAsync(&buffer, &size, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatchAsync(&buffer, &size, &buffer, &zero, 1, &attrs, &attrsIndex, 1, &failIndex, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsSetMemcpyDesc(desc, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, &data, &data, size, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtMemRegisterUbSegment(&data, size), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsLaunchReduceAsyncTask(&reduceInfo, nullptr, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsync(&data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsyncWithCfg(&data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, 0),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsyncWithCfgV2(
            &data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &cfg),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsyncV2(&data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &data),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtMemGetHandleForAddressRange(&data, size, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0, &fd),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    ApiErrorDecorator api(nullptr);
    EXPECT_EQ(
        api.SetMemcpyDesc(desc, &data, &data, size, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.MemcpyBatch(&buffer, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.MemcpyBatchAsync(&buffer, &size, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.ReduceAsync(&data, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &cfg),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.ReduceAsyncV2(&data, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &data),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(data, 17U);
    EXPECT_EQ(failIndex, 23U);
    EXPECT_EQ(fd, 31);
    EXPECT_EQ(desc[0], 0U);
}
