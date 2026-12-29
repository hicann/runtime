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
