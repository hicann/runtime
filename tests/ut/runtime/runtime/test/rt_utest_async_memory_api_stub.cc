/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <array>
#include <cstdint>
#include "gtest/gtest.h"
#include "runtime/rt.h"
#include "runtime/rts/rts.h"
#include "acl/acl_api_error.hpp"
#include "acl_rt_memory_dispatch.h"
#include "api_error.hpp"
#include "api_impl.hpp"
#include "rt_error_codes.h"

using namespace cce::runtime;

TEST(RetiredAsyncMemcpyApiStubTest, UnsupportedBeforeParameterValidation)
{
    constexpr auto expected = ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
    EXPECT_EQ(rtMemcpyAsync(nullptr, 0U, nullptr, 0U, RT_MEMCPY_RESERVED, nullptr), expected);
    EXPECT_EQ(rtMemcpyAsyncEx(nullptr, 0U, nullptr, 0U, RT_MEMCPY_RESERVED, nullptr, nullptr), expected);
    EXPECT_EQ(rtMemcpyAsyncWithOffset(nullptr, 0U, 0U, nullptr, 0U, 0U, RT_MEMCPY_KIND_MAX, nullptr), expected);
    EXPECT_EQ(rtMemcpyD2DAddrAsync(nullptr, 0U, 0U, nullptr, 0U, 0U, nullptr), expected);
    EXPECT_EQ(rtsMemcpyAsyncWithDesc(nullptr, RT_MEMCPY_KIND_MAX, nullptr, nullptr), expected);
    EXPECT_EQ(rtsGetMemcpyDescSize(RT_MEMCPY_KIND_MAX, nullptr), expected);
    EXPECT_EQ(rtsMemcpyAsyncWithDesc(nullptr, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr, nullptr), expected);
    EXPECT_EQ(rtsGetMemcpyDescSize(RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr), expected);
}

TEST(RetiredAsyncMemcpyApiStubTest, UnsupportedPreservesInputsAndOutputs)
{
    constexpr auto expected = ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
    constexpr auto kind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    constexpr uint32_t originalSrc = 1U;
    constexpr uint32_t originalDst = 0x12345678U;
    uint32_t src = originalSrc;
    uint32_t dst = originalDst;
    const void* srcAddr = &src;
    void* dstAddr = &dst;
    size_t descSize = 64U;
    alignas(64) std::array<uint32_t, 16> desc = {0x1234U};
    const auto originalDesc = desc;

    EXPECT_EQ(rtMemcpyAsync(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_HOST_TO_HOST, nullptr), expected);
    EXPECT_EQ(
        rtMemcpyAsyncEx(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_HOST_TO_HOST, nullptr, nullptr), expected);
    EXPECT_EQ(rtMemcpyAsyncWithOffset(&dstAddr, sizeof(dst), 0U, &srcAddr, sizeof(src), 0U, kind, nullptr), expected);
    EXPECT_EQ(rtMemcpyD2DAddrAsync(&dstAddr, sizeof(dst), 0U, &srcAddr, sizeof(src), 0U, nullptr), expected);
    EXPECT_EQ(rtsMemcpyAsyncWithDesc(desc.data(), kind, nullptr, nullptr), expected);
    EXPECT_EQ(rtsGetMemcpyDescSize(kind, &descSize), expected);
    EXPECT_EQ(src, originalSrc);
    EXPECT_EQ(dst, originalDst);
    EXPECT_EQ(srcAddr, &src);
    EXPECT_EQ(dstAddr, &dst);
    EXPECT_EQ(desc, originalDesc);
    EXPECT_EQ(descSize, 64U);
}

TEST(RetiredAsyncMemcpyApiStubTest, LegacyDescriptorDecoratorIsUnsupported)
{
    ApiImpl impl;
    ApiErrorDecorator decorator(&impl);
    Api* const api = &decorator;
    constexpr auto kind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    alignas(64) std::array<uint32_t, 16> desc = {0x1234U};
    const auto originalDesc = desc;

    EXPECT_EQ(api->MemcpyAsyncWithDesc(nullptr, nullptr, kind, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api->MemcpyAsyncWithDesc(desc.data(), nullptr, kind, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(desc, originalDesc);
}

TEST(AclAsyncMemcpyApiStubTest, DescriptorDispatchAndDecoratorReturnBeforeValidation)
{
    constexpr auto aclKind = ACL_MEMCPY_INNER_DEVICE_TO_DEVICE;
    constexpr auto executionKind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    ApiImpl impl;
    AclApiErrorDecorator decorator(&impl);
    EXPECT_EQ(AclMemcpyAsyncWithDesc(nullptr, aclKind, executionKind, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.MemcpyAsyncWithDesc(nullptr, nullptr, aclKind, executionKind), RT_ERROR_FEATURE_NOT_SUPPORT);

    alignas(64) std::array<uint32_t, 16> desc = {0x1234U};
    const auto originalDesc = desc;
    EXPECT_EQ(AclMemcpyAsyncWithDesc(desc.data(), aclKind, executionKind, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(desc, originalDesc);
    EXPECT_EQ(
        decorator.MemcpyAsyncWithDesc(desc.data(), nullptr, aclKind, executionKind), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(desc, originalDesc);
}

TEST(AsyncMemsetApiTest, ZeroLengthReturnsBeforeValidation)
{
    EXPECT_EQ(rtMemsetAsync(nullptr, 0U, 0U, 0U, nullptr), ACL_RT_SUCCESS);
}

TEST(AsyncMemsetApiTest, AclAndRtValidateSizeAndReachTheSharedBackend)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t data = 17U;
    constexpr size_t size = sizeof(data);
    EXPECT_EQ(rtApi.MemsetAsync(&data, 1U, UINT32_MAX, size, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(aclApi.MemsetAsync(&data, 1U, -1, size, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(rtApi.MemsetAsync(&data, size, UINT32_MAX, size, nullptr), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(aclApi.MemsetAsync(&data, size, -1, size, nullptr), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(data, 17U);
}

TEST(RetiredMemoryApiStubTest, VmmAndDeviceAliasesReturnBeforeValidation)
{
    constexpr auto expected = ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
    uint32_t storage = 17U;
    void* address = &storage;
    rtMemHandle handle = &storage;
    int32_t deviceId = -1;

    EXPECT_EQ(rtReleaseMemAddress(address), expected);
    EXPECT_EQ(rtFreePhysical(nullptr), expected);
    EXPECT_EQ(rtMapMem(address, sizeof(storage), 0U, nullptr, 0U), expected);
    EXPECT_EQ(rtUnmapMem(address), expected);
    EXPECT_EQ(rtsMemFreeAddress(&address), expected);
    EXPECT_EQ(rtsMemFreePhysical(&handle), expected);
    EXPECT_EQ(rtsMemMap(address, sizeof(storage), 0U, handle, 0U), expected);
    EXPECT_EQ(rtsMemUnmap(address), expected);
    EXPECT_EQ(rtsGetDevice(&deviceId), expected);
    EXPECT_EQ(deviceId, -1);
    EXPECT_EQ(address, &storage);
    EXPECT_EQ(handle, &storage);
    EXPECT_EQ(storage, 17U);
}
