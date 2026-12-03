/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <cstdint>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "error_codes/rt_error_codes.h"
#include "common/error_message_manage.hpp"
#include "api_impl.hpp"
#include "api_error.hpp"
#include "api_decorator.hpp"
#include "runtime.hpp"
#include "npu_driver.hpp"
#include "runtime/rt_inner_mem.h"

using namespace testing;
using namespace cce::runtime;

namespace {
constexpr size_t kRangeSize = 4096U;

class MemRangeHandleTest : public testing::Test {
protected:
    void TearDown() override { GlobalMockObject::verify(); }
};

struct InvalidRangeInput {
    const char* name;
    uintptr_t address;
    size_t size;
    uint64_t flags;
    bool nullOutput;
};

class MemRangeHandleInvalidInputTest : public MemRangeHandleTest,
                                       public testing::WithParamInterface<InvalidRangeInput> {};

struct MemRangeHandleDriverErrorCase {
    drvError_t driverError;
    rtError_t runtimeError;
};

class MemRangeHandleDriverErrorTest : public MemRangeHandleTest,
                                      public testing::WithParamInterface<MemRangeHandleDriverErrorCase> {};

struct MemRangeHandleOutputCase {
    int fd;
    size_t rangeCount;
};

class MemRangeHandleOutputTest : public MemRangeHandleTest,
                                 public testing::WithParamInterface<MemRangeHandleOutputCase> {};

drvError_t ExportRangeFd(void*, size_t, enum svmMemRangeHandleType, uint64_t, void* handle)
{
    *static_cast<int*>(handle) = MemRangeHandleOutputTest::GetParam().fd;
    return DRV_ERROR_NONE;
}
} // namespace

TEST_F(MemRangeHandleTest, DriverAdapterPassesInvalidInputs)
{
    void* const ptr = nullptr;
    void* const handle = nullptr;
    const auto handleType = SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD;
    const uint64_t flags = 1ULL << 32U;
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(size_t{0}), eq(handleType), eq(flags), eq(handle))
        .will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(
        NpuDriver::MemGetHandleForAddressRange(ptr, 0U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, flags, handle),
        RT_ERROR_INVALID_VALUE);
}

TEST_F(MemRangeHandleTest, RejectsNullRuntimeBeforeValidation)
{
    ASSERT_NE(Runtime::Instance(), nullptr);
    int fd = -1;
    MOCKER(Runtime::Instance).stubs().will(returnValue(static_cast<Runtime*>(nullptr)));
    MOCKER(halMemGetHandleForAddressRange).expects(never());

    EXPECT_EQ(
        rtMemGetHandleForAddressRange(nullptr, 0U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(fd, -1);
}

TEST_F(MemRangeHandleTest, RejectsNullApiBeforeDispatch)
{
    int fd = -1;
    MOCKER(Api::Instance).expects(once()).will(returnValue(static_cast<Api*>(nullptr)));
    MOCKER(Runtime::Instance).expects(never());
    MOCKER(halMemGetHandleForAddressRange).expects(never());

    EXPECT_EQ(
        rtMemGetHandleForAddressRange(nullptr, 0U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(fd, -1);
}

TEST_F(MemRangeHandleTest, RejectsInvalidHandleTypeBeforeDriver)
{
    void* const ptr = reinterpret_cast<void*>(kRangeSize);
    int fd = -1;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER(halMemGetHandleForAddressRange).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemGetHandleForAddressRange).expects(never());

    EXPECT_EQ(
        api.MemGetHandleForAddressRange(ptr, kRangeSize, RT_MEM_RANGE_HANDLE_TYPE_MAX, 0U, &fd),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(fd, -1);
}

TEST_P(MemRangeHandleInvalidInputTest, ForwardsInvalidInputsToHal)
{
    const auto& input = GetParam();
    SCOPED_TRACE(input.name);
    void* const ptr = reinterpret_cast<void*>(input.address);
    int fd = -1;
    void* const handle = input.nullOutput ? nullptr : &fd;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&api)));
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(input.size), eq(SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD), eq(input.flags), eq(handle))
        .will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(
        rtMemGetHandleForAddressRange(ptr, input.size, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, input.flags, handle),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(fd, -1);
}

INSTANTIATE_TEST_SUITE_P(
    InvalidInputs, MemRangeHandleInvalidInputTest,
    testing::Values(
        InvalidRangeInput{"null address", 0U, kRangeSize, 0U, false},
        InvalidRangeInput{"null output", kRangeSize, kRangeSize, 0U, true},
        InvalidRangeInput{"zero size", kRangeSize, 0U, 0U, false},
        InvalidRangeInput{"unaligned address", kRangeSize + 1U, kRangeSize, 0U, false},
        InvalidRangeInput{"unaligned size", kRangeSize, kRangeSize + 1U, 0U, false},
        InvalidRangeInput{"high flags", kRangeSize, kRangeSize, 1ULL << 32U, false}));

TEST_F(MemRangeHandleTest, InvokesRuntimeFallbackForHalParameterError)
{
    void* const ptr = reinterpret_cast<void*>(kRangeSize);
    int fd = -1;
    const auto handleType = SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(RT_ERROR_INVALID_VALUE), mockcpp::any());
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&api)));
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(kRangeSize), eq(handleType), eq(uint64_t{0}), eq(static_cast<void*>(&fd)))
        .will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(
        rtMemGetHandleForAddressRange(ptr, kRangeSize, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(fd, -1);
}

TEST_F(MemRangeHandleTest, SkipsRuntimeFallbackWhenHalDoesNotSupportExport)
{
    void* const ptr = reinterpret_cast<void*>(kRangeSize);
    int fd = -1;
    const auto handleType = SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&api)));
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(kRangeSize), eq(handleType), eq(uint64_t{0}), eq(static_cast<void*>(&fd)))
        .will(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(
        rtMemGetHandleForAddressRange(ptr, kRangeSize, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(fd, -1);
}

TEST_F(MemRangeHandleTest, ForwardsAlignedOverflowingRangeAndMapsDriverError)
{
    const auto handleType = SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD;
    void* const ptr = reinterpret_cast<void*>(UINTPTR_MAX - (kRangeSize - 1U));
    int fd = -1;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(kRangeSize), eq(handleType), eq(uint64_t{0}), eq(static_cast<void*>(&fd)))
        .will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(
        api.MemGetHandleForAddressRange(ptr, kRangeSize, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(fd, -1);
}

TEST_P(MemRangeHandleDriverErrorTest, MapsDriverErrorAndPreservesOutput)
{
    const auto& input = GetParam();
    SCOPED_TRACE(input.driverError);
    const auto handleType = SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD;
    void* const ptr = reinterpret_cast<void*>(kRangeSize);
    int fd = -1;
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(kRangeSize), eq(handleType), eq(uint64_t{0}), eq(static_cast<void*>(&fd)))
        .will(returnValue(input.driverError));

    EXPECT_EQ(
        NpuDriver::MemGetHandleForAddressRange(ptr, kRangeSize, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        input.runtimeError);
    EXPECT_EQ(fd, -1);
}

INSTANTIATE_TEST_SUITE_P(
    DriverErrors, MemRangeHandleDriverErrorTest,
    testing::Values(
        MemRangeHandleDriverErrorCase{DRV_ERROR_NO_RESOURCES, RT_ERROR_DRV_NO_RESOURCES},
        MemRangeHandleDriverErrorCase{DRV_ERROR_NOT_SUPPORT, RT_ERROR_DRV_NOT_SUPPORT},
        MemRangeHandleDriverErrorCase{DRV_ERROR_INVALID_VALUE, RT_ERROR_INVALID_VALUE},
        MemRangeHandleDriverErrorCase{DRV_ERROR_PARA_ERROR, RT_ERROR_DRV_ERR}));

TEST_F(MemRangeHandleTest, ConvertsHalResourceErrorToPublicError)
{
    const auto handleType = SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD;
    void* const ptr = reinterpret_cast<void*>(kRangeSize);
    int fd = -1;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&api)));
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(kRangeSize), eq(handleType), eq(uint64_t{0}), eq(static_cast<void*>(&fd)))
        .will(returnValue(DRV_ERROR_NO_RESOURCES));

    EXPECT_EQ(
        rtMemGetHandleForAddressRange(ptr, kRangeSize, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_RESOURCE_ALLOC_FAIL);
    EXPECT_EQ(fd, -1);
}

TEST_P(MemRangeHandleOutputTest, PassesOriginalOutputAddress)
{
    const auto& input = GetParam();
    const size_t size = input.rangeCount * kRangeSize;
    const auto handleType = SVM_MEM_RANGE_HANDLE_TYPE_DMABUF_FD;
    void* const ptr = reinterpret_cast<void*>(kRangeSize);
    int fd = -1;
    MOCKER(halMemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(size), eq(handleType), eq(uint64_t{0}), eq(static_cast<void*>(&fd)))
        .will(invoke(ExportRangeFd));
    ApiImpl impl;
    ApiDecorator decorator(&impl);
    ApiErrorDecorator api(&decorator);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&api)));
    EXPECT_EQ(rtMemGetHandleForAddressRange(ptr, size, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd), ACL_RT_SUCCESS);
    EXPECT_EQ(fd, input.fd);
}

INSTANTIATE_TEST_SUITE_P(
    FileDescriptors, MemRangeHandleOutputTest,
    testing::Values(MemRangeHandleOutputCase{0, 1U}, MemRangeHandleOutputCase{1, 2U}));
