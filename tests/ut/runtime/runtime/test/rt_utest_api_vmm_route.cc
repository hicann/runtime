/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include <functional>
#include "mockcpp/mockcpp.hpp"
#include "runtime/rt.h"
#include "runtime/rts/rts_mem.h"

#define private public
#include "runtime.hpp"
#undef private

#include "api_vmm.hpp"
#include "api_impl_vmm.hpp"
#include "api_impl.hpp"
#include "api_error.hpp"
#include "acl/acl_api_error.hpp"
#include "acl/acl_api_enum_log.hpp"
#include "acl_rt_memory_dispatch.h"
#include "common/rt_utest_errmsg_helper.hpp"
#include "common/scoped_log_level.hpp"
#include "rt_utest_stub.h"

using namespace cce::runtime;
using namespace testing;

namespace {
void* const kVirAddr = reinterpret_cast<void*>(0x1000U);
void* const kVirAddrOut = reinterpret_cast<void*>(0x2000U);
rtDrvMemHandle const kHandle = reinterpret_cast<rtDrvMemHandle>(0x3000U);
constexpr uint64_t kShareableHandle = 0x12345678ULL;
constexpr size_t kGranularity = 4096U;

class ApiVmmRouteStub : public ApiVmm {
public:
    rtError_t ReserveMemAddress(void** devPtr, size_t size, size_t alignment, void* devAddr, uint64_t flags) override
    {
        ++reserveCount_;
        reserveSize_ = size;
        reserveAlignment_ = alignment;
        reserveAddr_ = devAddr;
        reserveFlags_ = flags;
        if (devPtr != nullptr) {
            *devPtr = kVirAddrOut;
        }
        return result_;
    }

    rtError_t ReleaseMemAddress(void* devPtr) override
    {
        ++releaseCount_;
        releasePtr_ = devPtr;
        return result_;
    }

    rtError_t MallocPhysical(rtDrvMemHandle* handle, size_t size, rtDrvMemProp_t* prop, uint64_t flags) override
    {
        ++mallocPhysicalCount_;
        mallocPhysicalSize_ = size;
        mallocPhysicalProp_ = prop;
        mallocPhysicalFlags_ = flags;
        if (handle != nullptr) {
            *handle = kHandle;
        }
        return result_;
    }

    rtError_t FreePhysical(rtDrvMemHandle handle) override
    {
        ++freePhysicalCount_;
        freePhysicalHandle_ = handle;
        return result_;
    }

    rtError_t MapMem(void* devPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags) override
    {
        ++mapCount_;
        mapPtr_ = devPtr;
        mapSize_ = size;
        mapOffset_ = offset;
        mapHandle_ = handle;
        mapFlags_ = flags;
        return result_;
    }

    rtError_t UnmapMem(void* devPtr) override
    {
        ++unmapCount_;
        unmapPtr_ = devPtr;
        return result_;
    }

    rtError_t MemMapNoAccess(void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags) override
    {
        ++mapNoAccessCount_;
        mapNoAccessPtr_ = virPtr;
        mapNoAccessSize_ = size;
        mapNoAccessOffset_ = offset;
        mapNoAccessHandle_ = handle;
        mapNoAccessFlags_ = flags;
        return result_;
    }

    rtError_t MemSetAccess(void* virPtr, size_t size, rtMemAccessDesc* desc, size_t count) override
    {
        ++setAccessCount_;
        setAccessPtr_ = virPtr;
        setAccessSize_ = size;
        setAccessDesc_ = desc;
        setAccessDescCount_ = count;
        return result_;
    }

    rtError_t MemGetAccess(void* virPtr, rtMemLocation* location, uint64_t* flags) override
    {
        ++getAccessCount_;
        getAccessPtr_ = virPtr;
        if (location != nullptr) {
            location->id = 1U;
            location->type = RT_MEMORY_LOC_DEVICE;
        }
        if (flags != nullptr) {
            *flags = RT_MEM_ACCESS_FLAGS_READWRITE;
        }
        return result_;
    }

    rtError_t ExportToShareableHandle(
        rtDrvMemHandle handle, rtDrvMemHandleType handleType, uint64_t flags, uint64_t* shareableHandle) override
    {
        ++exportCount_;
        exportHandle_ = handle;
        exportHandleType_ = handleType;
        exportFlags_ = flags;
        if (shareableHandle != nullptr) {
            *shareableHandle = kShareableHandle;
        }
        return result_;
    }

    rtError_t ExportToShareableHandleV2(
        rtDrvMemHandle handle, rtMemSharedHandleType handleType, uint64_t flags, void* shareableHandle) override
    {
        ++exportV2Count_;
        exportV2Handle_ = handle;
        exportV2HandleType_ = handleType;
        exportV2Flags_ = flags;
        exportV2ShareableHandle_ = shareableHandle;
        return result_;
    }

    rtError_t ImportFromShareableHandle(uint64_t shareableHandle, int32_t devId, rtDrvMemHandle* handle) override
    {
        ++importCount_;
        importShareableHandle_ = shareableHandle;
        importDevId_ = devId;
        if (handle != nullptr) {
            *handle = kHandle;
        }
        return result_;
    }

    rtError_t ImportFromShareableHandleV2(
        const void* shareableHandle, rtMemSharedHandleType handleType, uint64_t flags, int32_t devId,
        rtDrvMemHandle* handle) override
    {
        ++importV2Count_;
        importV2ShareableHandle_ = shareableHandle;
        importV2HandleType_ = handleType;
        importV2Flags_ = flags;
        importV2DevId_ = devId;
        if (handle != nullptr) {
            *handle = kHandle;
        }
        return result_;
    }

    rtError_t SetPidToShareableHandle(uint64_t shareableHandle, int32_t pid[], uint32_t pidNum) override
    {
        ++setPidCount_;
        setPidShareableHandle_ = shareableHandle;
        setPid_ = pid;
        setPidNum_ = pidNum;
        return result_;
    }

    rtError_t SetPidToShareableHandleV2(
        const void* shareableHandle, rtMemSharedHandleType handleType, int32_t pid[], uint32_t pidNum) override
    {
        ++setPidV2Count_;
        setPidV2ShareableHandle_ = shareableHandle;
        setPidV2HandleType_ = handleType;
        setPidV2_ = pid;
        setPidV2Num_ = pidNum;
        return result_;
    }

    rtError_t GetAllocationGranularity(
        rtDrvMemProp_t* prop, rtDrvMemGranularityOptions option, size_t* granularity) override
    {
        ++granularityCount_;
        granularityProp_ = prop;
        granularityOption_ = option;
        if (granularity != nullptr) {
            *granularity = kGranularity;
        }
        return result_;
    }

    rtError_t MemReserveAddress(
        void** virPtr, size_t size, rtMallocPolicy policy, void* expectAddr, rtMallocConfig_t* cfg) override
    {
        ++memReserveCount_;
        memReserveSize_ = size;
        memReservePolicy_ = policy;
        memReserveExpectAddr_ = expectAddr;
        memReserveCfg_ = cfg;
        if (virPtr != nullptr) {
            *virPtr = kVirAddrOut;
        }
        return result_;
    }

    rtError_t MemMallocPhysical(rtMemHandle* handle, size_t size, rtMallocPolicy policy, rtMallocConfig_t* cfg) override
    {
        ++memMallocPhysicalCount_;
        memMallocPhysicalSize_ = size;
        memMallocPhysicalPolicy_ = policy;
        memMallocPhysicalCfg_ = cfg;
        if (handle != nullptr) {
            *handle = kHandle;
        }
        return result_;
    }

    rtError_t MemRetainAllocationHandle(void* virPtr, rtDrvMemHandle* handle) override
    {
        ++retainCount_;
        retainPtr_ = virPtr;
        if (handle != nullptr) {
            *handle = kHandle;
        }
        return result_;
    }

    rtError_t MemGetAllocationPropertiesFromHandle(rtDrvMemHandle handle, rtDrvMemProp_t* prop) override
    {
        ++propertiesCount_;
        propertiesHandle_ = handle;
        propertiesProp_ = prop;
        return result_;
    }

    rtError_t MemGetAddressRange(void* ptr, void** pbase, size_t* psize) override
    {
        ++addressRangeCount_;
        addressRangePtr_ = ptr;
        if (pbase != nullptr) {
            *pbase = kVirAddrOut;
        }
        if (psize != nullptr) {
            *psize = kGranularity;
        }
        return result_;
    }

    rtError_t MemMapSelectedLink(void* virPtrDst, size_t size, void* virPtrSrc, uint32_t linkIdx) override
    {
        ++selectedLinkCount_;
        selectedLinkDst_ = virPtrDst;
        selectedLinkSize_ = size;
        selectedLinkSrc_ = virPtrSrc;
        selectedLinkIdx_ = linkIdx;
        return result_;
    }

    rtError_t MemMapSetLink(rtDrvMemHandle handle, rtMemLinkType adviceLink) override
    {
        ++setLinkCount_;
        setLinkHandle_ = handle;
        setLinkAdvice_ = adviceLink;
        return result_;
    }

    rtError_t result_ = RT_ERROR_NONE;
    uint32_t reserveCount_ = 0U;
    uint32_t releaseCount_ = 0U;
    uint32_t mallocPhysicalCount_ = 0U;
    uint32_t freePhysicalCount_ = 0U;
    uint32_t mapCount_ = 0U;
    uint32_t unmapCount_ = 0U;
    uint32_t mapNoAccessCount_ = 0U;
    uint32_t setAccessCount_ = 0U;
    uint32_t getAccessCount_ = 0U;
    uint32_t exportCount_ = 0U;
    uint32_t exportV2Count_ = 0U;
    uint32_t importCount_ = 0U;
    uint32_t importV2Count_ = 0U;
    uint32_t setPidCount_ = 0U;
    uint32_t setPidV2Count_ = 0U;
    uint32_t granularityCount_ = 0U;
    uint32_t memReserveCount_ = 0U;
    uint32_t memMallocPhysicalCount_ = 0U;
    uint32_t retainCount_ = 0U;
    uint32_t propertiesCount_ = 0U;
    uint32_t addressRangeCount_ = 0U;
    uint32_t selectedLinkCount_ = 0U;
    uint32_t setLinkCount_ = 0U;
    size_t reserveSize_ = 0U;
    size_t reserveAlignment_ = 0U;
    void* reserveAddr_ = nullptr;
    uint64_t reserveFlags_ = 0U;
    void* releasePtr_ = nullptr;
    size_t mallocPhysicalSize_ = 0U;
    rtDrvMemProp_t* mallocPhysicalProp_ = nullptr;
    uint64_t mallocPhysicalFlags_ = 0U;
    rtDrvMemHandle freePhysicalHandle_ = nullptr;
    void* mapPtr_ = nullptr;
    size_t mapSize_ = 0U;
    size_t mapOffset_ = 0U;
    rtDrvMemHandle mapHandle_ = nullptr;
    uint64_t mapFlags_ = 0U;
    void* unmapPtr_ = nullptr;
    void* mapNoAccessPtr_ = nullptr;
    size_t mapNoAccessSize_ = 0U;
    size_t mapNoAccessOffset_ = 0U;
    rtDrvMemHandle mapNoAccessHandle_ = nullptr;
    uint64_t mapNoAccessFlags_ = 0U;
    void* setAccessPtr_ = nullptr;
    size_t setAccessSize_ = 0U;
    rtMemAccessDesc* setAccessDesc_ = nullptr;
    size_t setAccessDescCount_ = 0U;
    void* getAccessPtr_ = nullptr;
    rtDrvMemHandle exportHandle_ = nullptr;
    rtDrvMemHandleType exportHandleType_ = RT_MEM_HANDLE_TYPE_NONE;
    uint64_t exportFlags_ = 0U;
    rtDrvMemHandle exportV2Handle_ = nullptr;
    rtMemSharedHandleType exportV2HandleType_ = RT_MEM_SHARE_HANDLE_TYPE_DEFAULT;
    uint64_t exportV2Flags_ = 0U;
    void* exportV2ShareableHandle_ = nullptr;
    uint64_t importShareableHandle_ = 0U;
    int32_t importDevId_ = 0;
    const void* importV2ShareableHandle_ = nullptr;
    rtMemSharedHandleType importV2HandleType_ = RT_MEM_SHARE_HANDLE_TYPE_DEFAULT;
    uint64_t importV2Flags_ = 0U;
    int32_t importV2DevId_ = 0;
    uint64_t setPidShareableHandle_ = 0U;
    int32_t* setPid_ = nullptr;
    uint32_t setPidNum_ = 0U;
    const void* setPidV2ShareableHandle_ = nullptr;
    rtMemSharedHandleType setPidV2HandleType_ = RT_MEM_SHARE_HANDLE_TYPE_DEFAULT;
    int32_t* setPidV2_ = nullptr;
    uint32_t setPidV2Num_ = 0U;
    rtDrvMemProp_t* granularityProp_ = nullptr;
    rtDrvMemGranularityOptions granularityOption_ = RT_MEM_ALLOC_GRANULARITY_INVALID;
    size_t memReserveSize_ = 0U;
    rtMallocPolicy memReservePolicy_ = RT_MEM_MALLOC_HUGE_FIRST;
    void* memReserveExpectAddr_ = nullptr;
    rtMallocConfig_t* memReserveCfg_ = nullptr;
    size_t memMallocPhysicalSize_ = 0U;
    rtMallocPolicy memMallocPhysicalPolicy_ = RT_MEM_MALLOC_HUGE_FIRST;
    rtMallocConfig_t* memMallocPhysicalCfg_ = nullptr;
    void* retainPtr_ = nullptr;
    rtDrvMemHandle propertiesHandle_ = nullptr;
    rtDrvMemProp_t* propertiesProp_ = nullptr;
    void* addressRangePtr_ = nullptr;
    void* selectedLinkDst_ = nullptr;
    size_t selectedLinkSize_ = 0U;
    void* selectedLinkSrc_ = nullptr;
    uint32_t selectedLinkIdx_ = 0U;
    rtDrvMemHandle setLinkHandle_ = nullptr;
    rtMemLinkType setLinkAdvice_ = RT_MEM_ACCESS_LINK_SIO;
};

class ApiVmmRouteTest : public Test {
protected:
    void SetUp() override
    {
        runtime_ = Runtime::Instance();
        ASSERT_NE(runtime_, nullptr);
        oldApi_ = runtime_->api_;
        oldApiVmm_ = runtime_->apiImplVmm_;
        runtime_->api_ = nullptr;
        runtime_->apiImplVmm_ = &apiVmm_;
    }

    void TearDown() override
    {
        runtime_->api_ = oldApi_;
        runtime_->apiImplVmm_ = oldApiVmm_;
    }

    Runtime* runtime_ = nullptr;
    Api* oldApi_ = nullptr;
    ApiVmm* oldApiVmm_ = nullptr;
    ApiVmmRouteStub apiVmm_;
};
} // namespace

TEST_F(ApiVmmRouteTest, RoutesLegacyVmmApisToApiVmm)
{
    void* devPtr = nullptr;
    rtDrvMemHandle handle = nullptr;
    rtDrvMemProp_t prop = {};
    uint64_t shareableHandle = 0U;
    int32_t pid = 1;
    size_t granularity = 0U;

    EXPECT_EQ(rtReserveMemAddress(&devPtr, 64U, 16U, kVirAddr, 1U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtReleaseMemAddress(kVirAddr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMallocPhysical(&handle, 128U, &prop, 2U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtFreePhysical(kHandle), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMapMem(kVirAddr, 256U, 8U, kHandle, 3U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtUnmapMem(kVirAddr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemMapNoAccess(kVirAddr, 512U, 4U, kHandle, 5U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemExportToShareableHandle(kHandle, RT_MEM_HANDLE_TYPE_POSIX, 1U, &shareableHandle), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemImportFromShareableHandle(kShareableHandle, 7, &handle), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemSetPidToShareableHandle(kShareableHandle, &pid, 1U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity), ACL_RT_SUCCESS);

    EXPECT_EQ(devPtr, kVirAddrOut);
    EXPECT_EQ(handle, kHandle);
    EXPECT_EQ(shareableHandle, kShareableHandle);
    EXPECT_EQ(granularity, kGranularity);
    EXPECT_EQ(apiVmm_.reserveCount_, 1U);
    EXPECT_EQ(apiVmm_.releaseCount_, 1U);
    EXPECT_EQ(apiVmm_.mallocPhysicalCount_, 1U);
    EXPECT_EQ(apiVmm_.freePhysicalCount_, 1U);
    EXPECT_EQ(apiVmm_.mapCount_, 1U);
    EXPECT_EQ(apiVmm_.unmapCount_, 1U);
    EXPECT_EQ(apiVmm_.mapNoAccessCount_, 1U);
    EXPECT_EQ(apiVmm_.exportCount_, 1U);
    EXPECT_EQ(apiVmm_.importCount_, 1U);
    EXPECT_EQ(apiVmm_.setPidCount_, 1U);
    EXPECT_EQ(apiVmm_.granularityCount_, 1U);
    EXPECT_EQ(apiVmm_.reserveSize_, 64U);
    EXPECT_EQ(apiVmm_.reserveAlignment_, 16U);
    EXPECT_EQ(apiVmm_.reserveAddr_, kVirAddr);
    EXPECT_EQ(apiVmm_.mapHandle_, kHandle);
    EXPECT_EQ(apiVmm_.mapOffset_, 8U);
    EXPECT_EQ(apiVmm_.importDevId_, 7);
    EXPECT_EQ(apiVmm_.setPid_, &pid);
}

TEST_F(ApiVmmRouteTest, RoutesRtsAndV2VmmApisToApiVmm)
{
    void* virPtr = nullptr;
    rtMemHandle memHandle = nullptr;
    rtDrvMemHandle drvHandle = nullptr;
    rtDrvMemProp_t prop = {};
    rtMemAccessDesc accessDesc = {};
    rtMemLocation location = {};
    uint64_t flags = 0U;
    uint64_t shareableHandle = 0U;
    rtDrvMemFabricHandle fabricHandle = {};
    int32_t pid = 2;
    size_t granularity = 0U;
    void* base = nullptr;
    size_t baseSize = 0U;

    EXPECT_EQ(rtsMemExportToShareableHandle(kHandle, RT_MEM_HANDLE_TYPE_POSIX, 0U, &shareableHandle), ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemSetPidToShareableHandle(kShareableHandle, &pid, 1U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemImportFromShareableHandle(kShareableHandle, 1, &drvHandle), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtMemExportToShareableHandleV2(kHandle, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, 1U, &fabricHandle), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtMemImportFromShareableHandleV2(&fabricHandle, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, 2, &drvHandle),
        ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemSetPidToShareableHandleV2(&fabricHandle, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, &pid, 1U), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtsMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_RECOMMENDED, &granularity), ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemReserveAddress(&virPtr, 4096U, RT_MEM_MALLOC_HUGE_ONLY, nullptr, nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemFreeAddress(&virPtr), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtsMemMallocPhysical(
            &memHandle, 8192U, static_cast<rtMallocPolicy>(RT_MEM_MALLOC_HUGE_ONLY | RT_MEM_TYPE_HIGH_BAND_WIDTH),
            nullptr),
        ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemFreePhysical(&memHandle), ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemMap(kVirAddr, 1024U, 0U, memHandle, 0U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemUnmap(kVirAddr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemSetAccess(kVirAddr, 2048U, &accessDesc, 1U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemGetAccess(kVirAddr, &location, &flags), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemRetainAllocationHandle(kVirAddr, &drvHandle), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemGetAllocationPropertiesFromHandle(kHandle, &prop), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemGetAddressRange(kVirAddr, &base, &baseSize), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemMapSelectedLink(kVirAddrOut, 4096U, kVirAddr, RT_MEM_LINK_IDX_1), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemMapSetLink(kHandle, RT_MEM_ACCESS_LINK_HCCS), ACL_RT_SUCCESS);

    EXPECT_EQ(apiVmm_.exportCount_, 1U);
    EXPECT_EQ(apiVmm_.setPidCount_, 1U);
    EXPECT_EQ(apiVmm_.importCount_, 1U);
    EXPECT_EQ(apiVmm_.exportV2Count_, 1U);
    EXPECT_EQ(apiVmm_.importV2Count_, 1U);
    EXPECT_EQ(apiVmm_.setPidV2Count_, 1U);
    EXPECT_EQ(apiVmm_.granularityCount_, 1U);
    EXPECT_EQ(apiVmm_.memReserveCount_, 1U);
    EXPECT_EQ(apiVmm_.releaseCount_, 1U);
    EXPECT_EQ(apiVmm_.memMallocPhysicalCount_, 1U);
    EXPECT_EQ(apiVmm_.freePhysicalCount_, 1U);
    EXPECT_EQ(apiVmm_.mapCount_, 1U);
    EXPECT_EQ(apiVmm_.unmapCount_, 1U);
    EXPECT_EQ(apiVmm_.setAccessCount_, 1U);
    EXPECT_EQ(apiVmm_.getAccessCount_, 1U);
    EXPECT_EQ(apiVmm_.retainCount_, 1U);
    EXPECT_EQ(apiVmm_.propertiesCount_, 1U);
    EXPECT_EQ(apiVmm_.addressRangeCount_, 1U);
    EXPECT_EQ(apiVmm_.selectedLinkCount_, 1U);
    EXPECT_EQ(apiVmm_.setLinkCount_, 1U);
    EXPECT_EQ(location.id, 1U);
    EXPECT_EQ(location.type, RT_MEMORY_LOC_DEVICE);
    EXPECT_EQ(flags, RT_MEM_ACCESS_FLAGS_READWRITE);
    EXPECT_EQ(base, kVirAddrOut);
    EXPECT_EQ(baseSize, kGranularity);
    EXPECT_EQ(apiVmm_.setLinkAdvice_, RT_MEM_ACCESS_LINK_HCCS);
}

TEST_F(ApiVmmRouteTest, ConvertsVmmSpecialErrors)
{
    apiVmm_.result_ = RT_ERROR_FEATURE_NOT_SUPPORT;
    EXPECT_EQ(rtMapMem(kVirAddr, 256U, 0U, kHandle, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(apiVmm_.mapCount_, 1U);

    apiVmm_.result_ = RT_ERROR_DRV_LINK_TYPE_NOT_SUPPORTED;
    EXPECT_EQ(rtMemMapSetLink(kHandle, RT_MEM_ACCESS_LINK_HCCS), ACL_ERROR_RT_LINK_TYPE_NOT_SUPPORTED);
    EXPECT_EQ(apiVmm_.setLinkCount_, 1U);
}

TEST_F(ApiVmmRouteTest, MapsDriverNotSupportErrorsWithoutApiFallback)
{
    uint64_t shareableHandle = 0U;
    rtDrvMemFabricHandle fabricHandle = {};
    rtDrvMemHandle drvHandle = nullptr;

    apiVmm_.result_ = RT_ERROR_DRV_NOT_SUPPORT;
    EXPECT_EQ(
        rtMemExportToShareableHandle(kHandle, RT_MEM_HANDLE_TYPE_NONE, 0U, &shareableHandle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtMemExportToShareableHandleV2(kHandle, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, &fabricHandle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtMemImportFromShareableHandleV2(&fabricHandle, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, 0, &drvHandle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    apiVmm_.result_ = RT_ERROR_DRV_LINK_TYPE_NOT_SUPPORTED;
    EXPECT_EQ(
        rtMemMapSelectedLink(kVirAddrOut, 4096U, kVirAddr, RT_MEM_LINK_IDX_1), ACL_ERROR_RT_LINK_TYPE_NOT_SUPPORTED);
}

TEST_F(ApiVmmRouteTest, AclRoutesLegacyVmmApisWithoutApiDecorator)
{
    void* virPtr = nullptr;
    rtDrvMemHandle handle = nullptr;
    rtDrvMemProp_t prop = {};
    size_t granularity = 0U;
    rtMemAccessDesc accessDesc = {};
    rtMemLocation location = {};
    uint64_t flags = 0U;
    void* base = nullptr;
    size_t baseSize = 0U;

    EXPECT_EQ(AclReserveMemAddress(&virPtr, 64U, 16U, kVirAddr, 1U), ACL_SUCCESS);
    EXPECT_EQ(AclReleaseMemAddress(kVirAddr), ACL_SUCCESS);
    EXPECT_EQ(AclMallocPhysical(&handle, 128U, &prop, 2U), ACL_SUCCESS);
    EXPECT_EQ(AclFreePhysical(kHandle), ACL_SUCCESS);
    EXPECT_EQ(AclMapMem(kVirAddr, 256U, 8U, kHandle, 0U), ACL_SUCCESS);
    EXPECT_EQ(AclUnmapMem(kVirAddr), ACL_SUCCESS);
    EXPECT_EQ(AclMemMapNoAccess(kVirAddr, 512U, 4U, kHandle, 0U), ACL_SUCCESS);
    EXPECT_EQ(AclMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity), ACL_SUCCESS);
    EXPECT_EQ(AclMemSetAccess(kVirAddr, 2048U, &accessDesc, 1U), ACL_SUCCESS);
    EXPECT_EQ(AclMemGetAccess(kVirAddr, &location, &flags), ACL_SUCCESS);
    EXPECT_EQ(AclMemRetainAllocationHandle(kVirAddr, &handle), ACL_SUCCESS);
    EXPECT_EQ(AclMemGetAllocationPropertiesFromHandle(kHandle, &prop), ACL_SUCCESS);
    EXPECT_EQ(AclMemGetAddressRange(kVirAddr, &base, &baseSize), ACL_SUCCESS);

    EXPECT_EQ(virPtr, kVirAddrOut);
    EXPECT_EQ(handle, kHandle);
    EXPECT_EQ(granularity, kGranularity);
    EXPECT_EQ(base, kVirAddrOut);
    EXPECT_EQ(baseSize, kGranularity);
    EXPECT_EQ(flags, RT_MEM_ACCESS_FLAGS_READWRITE);
    EXPECT_EQ(apiVmm_.reserveCount_, 1U);
    EXPECT_EQ(apiVmm_.releaseCount_, 1U);
    EXPECT_EQ(apiVmm_.mallocPhysicalCount_, 1U);
    EXPECT_EQ(apiVmm_.freePhysicalCount_, 1U);
    EXPECT_EQ(apiVmm_.mapCount_, 1U);
    EXPECT_EQ(apiVmm_.unmapCount_, 1U);
    EXPECT_EQ(apiVmm_.mapNoAccessCount_, 1U);
    EXPECT_EQ(apiVmm_.granularityCount_, 1U);
    EXPECT_EQ(apiVmm_.setAccessCount_, 1U);
    EXPECT_EQ(apiVmm_.getAccessCount_, 1U);
    EXPECT_EQ(apiVmm_.retainCount_, 1U);
    EXPECT_EQ(apiVmm_.propertiesCount_, 1U);
    EXPECT_EQ(apiVmm_.addressRangeCount_, 1U);
}

TEST_F(ApiVmmRouteTest, AclRoutesShareableHandleAndLinkApisWithoutApiDecorator)
{
    rtDrvMemHandle handle = nullptr;
    uint64_t shareableHandle = 0U;
    rtDrvMemFabricHandle fabricHandle = {};
    int32_t pid = 1;
    EXPECT_EQ(AclMemExportToShareableHandle(kHandle, RT_MEM_HANDLE_TYPE_NONE, 1U, &shareableHandle), ACL_SUCCESS);
    EXPECT_EQ(AclMemImportFromShareableHandle(kShareableHandle, 7, &handle), ACL_SUCCESS);
    EXPECT_EQ(AclMemSetPidToShareableHandle(kShareableHandle, &pid, 1U), ACL_SUCCESS);
    EXPECT_EQ(
        AclMemExportToShareableHandleV2(kHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, 1U, &fabricHandle), ACL_SUCCESS);
    EXPECT_EQ(apiVmm_.exportV2HandleType_, RT_MEM_SHARE_HANDLE_TYPE_FABRIC);
    EXPECT_EQ(
        AclMemImportFromShareableHandleV2(&fabricHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, 2, &handle),
        ACL_SUCCESS);
    EXPECT_EQ(apiVmm_.importV2HandleType_, RT_MEM_SHARE_HANDLE_TYPE_FABRIC);
    EXPECT_EQ(AclMemSetPidToShareableHandleV2(&fabricHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, &pid, 1U), ACL_SUCCESS);
    EXPECT_EQ(apiVmm_.setPidV2HandleType_, RT_MEM_SHARE_HANDLE_TYPE_FABRIC);
    EXPECT_EQ(AclMemMapSelectedLink(kVirAddrOut, 4096U, kVirAddr, RT_MEM_LINK_IDX_1), ACL_SUCCESS);
    EXPECT_EQ(AclMemMapSetLink(kHandle, ACL_RT_MEM_ACCESS_LINK_HCCS), ACL_SUCCESS);
    EXPECT_EQ(apiVmm_.setLinkHandle_, kHandle);

    EXPECT_EQ(shareableHandle, kShareableHandle);
    EXPECT_EQ(handle, kHandle);
    EXPECT_EQ(apiVmm_.exportCount_, 1U);
    EXPECT_EQ(apiVmm_.importCount_, 1U);
    EXPECT_EQ(apiVmm_.setPidCount_, 1U);
    EXPECT_EQ(apiVmm_.exportV2Count_, 1U);
    EXPECT_EQ(apiVmm_.importV2Count_, 1U);
    EXPECT_EQ(apiVmm_.setPidV2Count_, 1U);
    EXPECT_EQ(apiVmm_.selectedLinkCount_, 1U);
    EXPECT_EQ(apiVmm_.setLinkCount_, 1U);
    EXPECT_EQ(apiVmm_.setLinkAdvice_, RT_MEM_ACCESS_LINK_HCCS);
}

TEST_F(ApiVmmRouteTest, AclVmmSpecialErrorsRemainMapped)
{
    uint64_t shareableHandle = 0U;
    rtDrvMemFabricHandle fabricHandle = {};
    rtDrvMemHandle handle = nullptr;
    apiVmm_.result_ = RT_ERROR_FEATURE_NOT_SUPPORT;
    EXPECT_EQ(AclMapMem(kVirAddr, 256U, 0U, kHandle, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    apiVmm_.result_ = RT_ERROR_DRV_NOT_SUPPORT;
    EXPECT_EQ(
        AclMemExportToShareableHandle(kHandle, RT_MEM_HANDLE_TYPE_NONE, 0U, &shareableHandle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemExportToShareableHandleV2(kHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, &fabricHandle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemImportFromShareableHandleV2(&fabricHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, 0, &handle),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    apiVmm_.result_ = RT_ERROR_DRV_LINK_TYPE_NOT_SUPPORTED;
    EXPECT_EQ(AclMemMapSetLink(kHandle, ACL_RT_MEM_ACCESS_LINK_HCCS), ACL_ERROR_RT_LINK_TYPE_NOT_SUPPORTED);
    EXPECT_EQ(
        AclMemMapSelectedLink(kVirAddrOut, 4096U, kVirAddr, RT_MEM_LINK_IDX_1), ACL_ERROR_RT_LINK_TYPE_NOT_SUPPORTED);
}

TEST_F(ApiVmmRouteTest, AclEveryVmmRoutePreservesErrorMapping)
{
    void* virPtr = kVirAddr;
    rtDrvMemHandle handle = kHandle;
    rtDrvMemProp_t prop = {};
    rtMemAccessDesc desc = {};
    rtMemLocation location = {};
    size_t size = 16U;
    size_t granularity = 8U;
    uint64_t shareableHandle = 4U;
    uint64_t flags = 2U;
    rtDrvMemFabricHandle fabricHandle = {};
    int32_t pid = 1;
    const struct {
        const char* name;
        std::function<aclError()> invoke;
        uint32_t ApiVmmRouteStub::*count;
    } routes[] = {
        {"Reserve", [&virPtr] { return AclReserveMemAddress(&virPtr, 4096U, 0U, nullptr, 0U); },
         &ApiVmmRouteStub::reserveCount_},
        {"Release", [] { return AclReleaseMemAddress(kVirAddr); }, &ApiVmmRouteStub::releaseCount_},
        {"Malloc", [&handle, &prop] { return AclMallocPhysical(&handle, 4096U, &prop, 0U); },
         &ApiVmmRouteStub::mallocPhysicalCount_},
        {"Free", [] { return AclFreePhysical(kHandle); }, &ApiVmmRouteStub::freePhysicalCount_},
        {"Map", [] { return AclMapMem(kVirAddr, 4096U, 0U, kHandle, 0U); }, &ApiVmmRouteStub::mapCount_},
        {"Unmap", [] { return AclUnmapMem(kVirAddr); }, &ApiVmmRouteStub::unmapCount_},
        {"MapNoAccess", [] { return AclMemMapNoAccess(kVirAddr, 4096U, 0U, kHandle, 0U); },
         &ApiVmmRouteStub::mapNoAccessCount_},
        {"SetAccess", [&desc] { return AclMemSetAccess(kVirAddr, 4096U, &desc, 1U); },
         &ApiVmmRouteStub::setAccessCount_},
        {"GetAccess", [&location, &flags] { return AclMemGetAccess(kVirAddr, &location, &flags); },
         &ApiVmmRouteStub::getAccessCount_},
        {"Retain", [&handle] { return AclMemRetainAllocationHandle(kVirAddr, &handle); },
         &ApiVmmRouteStub::retainCount_},
        {"GetProperties", [&prop] { return AclMemGetAllocationPropertiesFromHandle(kHandle, &prop); },
         &ApiVmmRouteStub::propertiesCount_},
        {"GetAddressRange", [&virPtr, &size] { return AclMemGetAddressRange(kVirAddr, &virPtr, &size); },
         &ApiVmmRouteStub::addressRangeCount_},
        {"GetGranularity",
         [&prop, &granularity] {
             return AclMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity);
         },
         &ApiVmmRouteStub::granularityCount_},
        {"Export",
         [&shareableHandle] {
             return AclMemExportToShareableHandle(kHandle, RT_MEM_HANDLE_TYPE_NONE, 0U, &shareableHandle);
         },
         &ApiVmmRouteStub::exportCount_},
        {"Import", [&shareableHandle, &handle] { return AclMemImportFromShareableHandle(shareableHandle, 0, &handle); },
         &ApiVmmRouteStub::importCount_},
        {"SetPid", [&shareableHandle, &pid] { return AclMemSetPidToShareableHandle(shareableHandle, &pid, 1U); },
         &ApiVmmRouteStub::setPidCount_},
        {"ExportV2",
         [&fabricHandle] {
             return AclMemExportToShareableHandleV2(kHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, &fabricHandle);
         },
         &ApiVmmRouteStub::exportV2Count_},
        {"ImportV2",
         [&fabricHandle, &handle] {
             return AclMemImportFromShareableHandleV2(&fabricHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, 0, &handle);
         },
         &ApiVmmRouteStub::importV2Count_},
        {"SetPidV2",
         [&fabricHandle, &pid] {
             return AclMemSetPidToShareableHandleV2(&fabricHandle, ACL_MEM_SHARE_HANDLE_TYPE_FABRIC, &pid, 1U);
         },
         &ApiVmmRouteStub::setPidV2Count_},
        {"MapSelectedLink", [] { return AclMemMapSelectedLink(kVirAddrOut, 4096U, kVirAddr, RT_MEM_LINK_IDX_1); },
         &ApiVmmRouteStub::selectedLinkCount_},
        {"MapSetLink", [] { return AclMemMapSetLink(kHandle, ACL_RT_MEM_ACCESS_LINK_HCCS); },
         &ApiVmmRouteStub::setLinkCount_},
    };

    for (const auto& route : routes) {
        SCOPED_TRACE(route.name);
        auto& count = apiVmm_.*route.count;
        apiVmm_.result_ = RT_ERROR_FEATURE_NOT_SUPPORT;
        EXPECT_EQ(route.invoke(), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(count, 1U);
        apiVmm_.result_ = RT_ERROR_INVALID_VALUE;
        EXPECT_EQ(route.invoke(), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(count, 2U);
        runtime_->apiImplVmm_ = nullptr;
        EXPECT_EQ(route.invoke(), ACL_ERROR_RT_INTERNAL_ERROR);
        EXPECT_EQ(count, 2U);
        runtime_->apiImplVmm_ = &apiVmm_;
    }
}

TEST_F(ApiVmmRouteTest, AclReserveReportsOnlyUnhandledErrorsWithDispatchName)
{
    const ut::ScopedLogLevel logLevel(1);
    void* output = nullptr;
    ClearLastDlogRecordLine();
    apiVmm_.result_ = RT_ERROR_FEATURE_NOT_SUPPORT;
    EXPECT_EQ(AclReserveMemAddress(&output, 64U, 0U, nullptr, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_FALSE(DlogRecordContains("FuncErrorReason:"));

    ClearLastDlogRecordLine();
    apiVmm_.result_ = RT_ERROR_INVALID_VALUE;
    EXPECT_EQ(AclReserveMemAddress(&output, 64U, 0U, nullptr, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(DlogRecordContains("AclReserveMemAddress execution failed."));
    EXPECT_FALSE(DlogRecordContains("aclrtReserveMemAddress execution failed."));
    EXPECT_EQ(apiVmm_.reserveCount_, 2U);
    ClearLastDlogRecordLine();
}

TEST_F(ApiVmmRouteTest, AclVmmMissingModuleFailsBeforeBackend)
{
    runtime_->apiImplVmm_ = nullptr;
    void* output = kVirAddrOut;
    EXPECT_EQ(AclReserveMemAddress(&output, 64U, 0U, nullptr, 0U), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(output, kVirAddrOut);
    EXPECT_EQ(AclMemGetAddressRange(kVirAddr, &output, nullptr), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(output, kVirAddrOut);
}

TEST_F(ApiVmmRouteTest, SharedHandleValidationMatchesRt)
{
    ApiImplVmm impl;
    runtime_->apiImplVmm_ = &impl;
    rtDrvMemFabricHandle share = {};
    rtDrvMemHandle output = kHandle;
    int32_t pid = 1;
    constexpr auto invalidType = static_cast<rtMemSharedHandleType>(0);
    constexpr auto invalidShareType = static_cast<aclrtMemSharedHandleType>(0);
    EXPECT_EQ(AclMemExportToShareableHandleV2(kHandle, invalidShareType, 0U, &share), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(impl.ExportToShareableHandleV2(kHandle, invalidType, 0U, &share), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(AclMemImportFromShareableHandleV2(&share, invalidShareType, 0U, 0, &output), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(impl.ImportFromShareableHandleV2(&share, invalidType, 0U, 0, &output), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(AclMemSetPidToShareableHandleV2(&share, invalidShareType, &pid, 1U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(impl.SetPidToShareableHandleV2(&share, invalidType, &pid, 1U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(AclMemMapSetLink(nullptr, ACL_RT_MEM_ACCESS_LINK_HCCS), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(impl.MemMapSetLink(nullptr, RT_MEM_ACCESS_LINK_HCCS), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(impl.MemMapSetLink(kHandle, RT_MEM_ACCESS_LINK_MAX), RT_ERROR_INVALID_VALUE);
    runtime_->apiImplVmm_ = &apiVmm_;
    EXPECT_EQ(output, kHandle);
}

TEST(VmmAclDecoratorTest, UbRegistrationAndRangeValidationMatchesRt)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    EXPECT_EQ(aclApi.MemRegisterUbSegment(nullptr, 0U), rtApi.MemRegisterUbSegment(nullptr, 0U));
    EXPECT_EQ(aclApi.MemRegisterUbSegment(kVirAddr, 0U), rtApi.MemRegisterUbSegment(kVirAddr, 0U));
    int fd = -1;
    const auto rtError = rtApi.MemGetHandleForAddressRange(kVirAddr, 4096U, RT_MEM_RANGE_HANDLE_TYPE_MAX, 0U, &fd);
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        aclApi.MemGetHandleForAddressRange(kVirAddr, 4096U, static_cast<aclrtMemRangeHandleType>(1), 0U, &fd), rtError);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"UNKNOWN(1) for parameter handleType", "Expected value: RT_RANGE_HANDLE_TYPE_DMA_BUF_FD(0)"});
#else
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"value 1 for parameter handleType", "Expected value: 0."}, {"UNKNOWN", "RANGE_HANDLE_TYPE"});
#endif
    EXPECT_EQ(fd, -1);

    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemRegisterUbSegment)
        .expects(once())
        .with(eq(kVirAddr), eq(size_t{4096U}))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    EXPECT_EQ(aclApi.MemRegisterUbSegment(kVirAddr, 4096U), RT_ERROR_FEATURE_NOT_SUPPORT);

    constexpr auto handleType = RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemGetHandleForAddressRange)
        .expects(once())
        .with(eq(kVirAddr), eq(size_t{4096U}), eq(handleType), eq(uint64_t{0U}), eq(static_cast<void*>(&fd)))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    EXPECT_EQ(
        aclApi.MemGetHandleForAddressRange(kVirAddr, 4096U, ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(fd, -1);
    GlobalMockObject::verify();
}

TEST(VmmAclDecoratorTest, QueryDeviceReusesExistingApiMethod)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    EXPECT_EQ(aclApi.GetDevice(nullptr), RT_ERROR_INVALID_VALUE);
    int32_t deviceId = -1;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::GetDevice)
        .expects(once())
        .with(eq(&deviceId))
        .will(returnValue(RT_ERROR_CONTEXT_NULL));
    EXPECT_EQ(aclApi.GetDevice(&deviceId), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(deviceId, -1);
    GlobalMockObject::verify();
}

TEST(VmmAclDecoratorTest, UbRegistrationDispatchMapsBackendErrors)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    MOCKER(AclApi::Instance).stubs().will(returnValue(static_cast<AclApi*>(&aclApi)));
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemRegisterUbSegment)
        .expects(exactly(3))
        .with(eq(kVirAddr), eq(size_t{4096U}))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(AclMemRegisterUbSegment(kVirAddr, 4096U), ACL_SUCCESS);
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(AclMemRegisterUbSegment(kVirAddr, 4096U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_FALSE(DlogRecordContains("Register UB memory segment failed"));
    ClearLastDlogRecordLine();
    EXPECT_EQ(AclMemRegisterUbSegment(kVirAddr, 4096U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(
        DlogRecordContains(RtFmtMsg("size=4096 bytes, retCode=%#x", static_cast<uint32_t>(RT_ERROR_INVALID_VALUE))));
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();
}

TEST(VmmAclDecoratorTest, RangeHandleDispatchMapsBackendErrors)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    int fd = -1;
    MOCKER(AclApi::Instance).stubs().will(returnValue(static_cast<AclApi*>(&aclApi)));
    constexpr auto handleType = RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemGetHandleForAddressRange)
        .expects(exactly(3))
        .with(eq(kVirAddr), eq(size_t{4096U}), eq(handleType), eq(uint64_t{0U}), eq(static_cast<void*>(&fd)))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_DRV_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(
        AclMemGetHandleForAddressRange(kVirAddr, 4096U, ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd), ACL_SUCCESS);
    EXPECT_EQ(
        AclMemGetHandleForAddressRange(kVirAddr, 4096U, ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemGetHandleForAddressRange(kVirAddr, 4096U, ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(fd, -1);
    GlobalMockObject::verify();
}

TEST(VmmAclDecoratorTest, DeviceQueryDispatchPreservesContextNullAndErrors)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    int32_t deviceId = -1;
    MOCKER(AclApi::Instance).stubs().will(returnValue(static_cast<AclApi*>(&aclApi)));
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::GetDevice)
        .expects(exactly(3))
        .with(eq(&deviceId))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_CONTEXT_NULL))
        .then(returnValue(RT_ERROR_INVALID_VALUE));
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(AclGetDevice(&deviceId), ACL_SUCCESS);
    EXPECT_EQ(AclGetDevice(&deviceId), ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_FALSE(DlogRecordContains("FuncErrorReason:"));
    EXPECT_EQ(AclGetDevice(&deviceId), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(DlogRecordContains("AclGetDevice execution failed."));
    ClearLastDlogRecordLine();
    EXPECT_EQ(deviceId, -1);
    GlobalMockObject::verify();
}

TEST(VmmAclDecoratorTest, AclDecoratorMissingBeforeModuleDispatch)
{
    int32_t deviceId = -1;
    int fd = -1;
    MOCKER(AclApi::Instance).expects(exactly(3)).will(returnValue(static_cast<AclApi*>(nullptr)));
    EXPECT_EQ(AclMemRegisterUbSegment(kVirAddr, 4096U), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(
        AclMemGetHandleForAddressRange(kVirAddr, 4096U, ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(AclGetDevice(&deviceId), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(deviceId, -1);
    GlobalMockObject::verify();
}
