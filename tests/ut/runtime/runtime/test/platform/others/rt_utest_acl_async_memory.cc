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
#include "../../common/rt_utest_errmsg_helper.hpp"
#include "../../common/scoped_log_level.hpp"
#include "acl/acl_api_error.hpp"
#include "acl/acl_api_enum_log.hpp"
#include "acl_rt_memory_dispatch.h"
#include "api_ipc_memory.hpp"
#include "inner_thread_local.hpp"
#include "capture_model_utils.hpp"
#include "memcpy_c.hpp"
#include "rt_utest_stub.h"

namespace cce::runtime {
TIMESTAMP_EXTERN(aclrtMemcpyAsync);
TIMESTAMP_EXTERN(aclrtMemcpyAsyncWithCondition);
TIMESTAMP_EXTERN(aclrtMemcpyBatch);
TIMESTAMP_EXTERN(aclrtMemcpyBatchAsync);
TIMESTAMP_EXTERN(aclrtMemsetD32Async);
} // namespace cce::runtime

static void MockAclAsyncMemoryPointerLocations(
    Driver* const driver, const void* const src, const rtMemLocationType srcLocation, const void* const dst,
    const rtMemLocationType dstLocation)
{
    const rtMemLocationType srcRealLocation =
        srcLocation == RT_MEMORY_LOC_UNREGISTERED ? RT_MEMORY_LOC_HOST : srcLocation;
    const rtMemLocationType dstRealLocation =
        dstLocation == RT_MEMORY_LOC_UNREGISTERED ? RT_MEMORY_LOC_HOST : dstLocation;
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation)
        .expects(once())
        .with(eq(src), outBound(srcLocation), outBound(srcRealLocation))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation)
        .expects(once())
        .with(eq(dst), outBound(dstLocation), outBound(dstRealLocation))
        .will(returnValue(RT_ERROR_NONE));
}

TEST_F(ApiTest, acl_async_memory_zero_size_precedes_invalid_handle_and_kind)
{
    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    const auto stream = reinterpret_cast<aclrtStream>(&invalidStream);
    const auto invalidKind = static_cast<aclrtMemcpyKind>(INT32_MAX);
    EXPECT_EQ(AclMemcpyAsync(nullptr, 0U, nullptr, 0U, invalidKind, RT_MEMCPY_RESERVED, stream), ACL_SUCCESS);
    EXPECT_EQ(
        AclMemcpyAsyncEx(nullptr, 0U, nullptr, 0U, invalidKind, RT_MEMCPY_RESERVED, stream, nullptr), ACL_SUCCESS);
    EXPECT_EQ(
        AclMemcpyAsyncWithOffset(nullptr, 0U, 0U, nullptr, 0U, 0U, invalidKind, RT_MEMCPY_KIND_MAX, stream),
        ACL_SUCCESS);
}

TEST_F(ApiTest, acl_async_memory_guard_and_offset_direction_precede_execution)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    const auto stream = reinterpret_cast<aclrtStream>(&invalidStream);
    const auto asyncTime = aclrtMemcpyAsyncTime.load();
    const auto conditionTime = aclrtMemcpyAsyncWithConditionTime.load();
    EXPECT_EQ(
        AclMemcpyAsync(&dst, 4U, &src, 4U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(
        AclMemcpyAsyncEx(&dst, 4U, &src, 4U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream, nullptr),
        ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(aclrtMemcpyAsyncTime.load(), asyncTime);
    EXPECT_EQ(aclrtMemcpyAsyncWithConditionTime.load(), conditionTime);
    EXPECT_EQ(
        AclMemcpyAsyncWithOffset(
            nullptr, 0U, 0U, nullptr, 1U, 0U, ACL_MEMCPY_HOST_TO_HOST, RT_MEMCPY_KIND_HOST_TO_HOST, stream),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_async_memory_counts_dispatched_feature_not_supported)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MOCKER_CPP_VIRTUAL(stream->Device_(), &Device::IsSupportUserMem).stubs().will(returnValue(false));
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync).expects(exactly(2)).will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    const auto asyncCount = aclrtMemcpyAsyncCount.load();
    const auto conditionCount = aclrtMemcpyAsyncWithConditionCount.load();
    EXPECT_EQ(
        AclMemcpyAsync(
            &dst, sizeof(dst), &src, sizeof(src), ACL_MEMCPY_DEVICE_TO_DEVICE, RT_MEMCPY_DEVICE_TO_DEVICE, stream_),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(aclrtMemcpyAsyncCount.load(), asyncCount + 1);
    EXPECT_EQ(
        AclMemcpyAsyncEx(
            &dst, sizeof(dst), &src, sizeof(src), ACL_MEMCPY_DEVICE_TO_DEVICE, RT_MEMCPY_DEVICE_TO_DEVICE, stream_,
            nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(aclrtMemcpyAsyncWithConditionCount.load(), conditionCount + 1);
}

static void ExpectFirstMemcpyErrorIfEnabled(const char* code, const char* parameter)
{
#if !defined(CFG_DEV_PLATFORM_PC) && !defined(WIN32)
    const auto errors = ErrorManager::GetInstance().GetRawErrorMessages();
    ASSERT_FALSE(errors.empty());
    const auto& first = errors.front();
    EXPECT_EQ(first.error_id, code);
    const auto param = first.args_map.find("param");
    ASSERT_NE(param, first.args_map.end());
    EXPECT_EQ(param->second, parameter);
#else
    (void)code;
    (void)parameter;
#endif
}

TEST_F(ApiTest, acl_async_memory_matches_rt_validation_boundaries)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    struct Case {
        void* dst;
        const void* src;
        uint64_t destMax;
        uint64_t count;
        rtMemcpyKind_t kind;
        const char* code;
        const char* param;
    };
    const Case cases[] = {
        {nullptr, &src, 4U, 4U, RT_MEMCPY_DEFAULT, "EE1004", "dst"},
        {&dst, nullptr, 4U, 4U, RT_MEMCPY_DEFAULT, "EE1004", "src"},
        {&dst, &src, 4U, 0U, RT_MEMCPY_DEFAULT, "EE1003", "count"},
        {nullptr, nullptr, 0U, 0U, RT_MEMCPY_RESERVED, "EE1004", "dst"},
        {&dst, nullptr, 0U, 0U, RT_MEMCPY_RESERVED, "EE1004", "src"},
        {&dst, &src, 0U, 0U, RT_MEMCPY_RESERVED, "EE1003", "count"},
        {&dst, &src, 1U, 2U, RT_MEMCPY_DEFAULT, "EE1003", "count"},
        {&dst, &src, 4U, 4U, RT_MEMCPY_RESERVED, "EE1003", "kind"},
        {&dst, &src, UINT64_MAX, MAX_MEMCPY_SIZE_OF_D2D + 1ULL, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, "EE1011", "count"}};
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemcpyAsync).expects(never());
    for (const auto& item : cases) {
        SCOPED_TRACE(item.param);
        const rtError_t expected =
            rtApi.MemcpyAsync(item.dst, item.destMax, item.src, item.count, item.kind, nullptr, nullptr);
        // Discard the reference call's errors before checking the ACL report.
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(
            aclApi.MemcpyAsync(item.dst, item.destMax, item.src, item.count, ACL_MEMCPY_DEFAULT, item.kind, nullptr),
            expected);
        ExpectFirstMemcpyErrorIfEnabled(item.code, item.param);
    }
    struct OffsetCase {
        rtD2DAddrCfgInfo_t config;
        const char* param;
    };
    const OffsetCase offsets[] = {
        {{0U, 0x1000000000000ULL}, "dstDataOffset"},
        {{0x1000000000000ULL, 0U}, "srcDataOffset"},
        {{0U, 64U}, "dstDataOffset"},
        {{0U, 63U}, "count"}};
    for (const auto& item : offsets) {
        SCOPED_TRACE(item.param);
        const rtError_t expected =
            rtApi.MemcpyAsync(&dst, 64U, &src, 2U, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, nullptr, nullptr, &item.config);
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(
            aclApi.MemcpyAsync(
                &dst, 64U, &src, 2U, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, nullptr,
                &item.config),
            expected);
        ExpectFirstMemcpyErrorIfEnabled("EE1003", item.param);
    }
}

static void MockAclAsyncMemoryLocations(
    rtStream_t handle, const void* src, rtMemLocationType srcLocation, const void* dst, rtMemLocationType dstLocation)
{
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(handle);
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportUserMem).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MockAclAsyncMemoryPointerLocations(device->Driver_(), src, srcLocation, dst, dstLocation);
}

TEST_F(ApiTest, acl_async_memory_default_pinned_direction_reaches_current_target)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    constexpr uint64_t size = sizeof(src);
    MockAclAsyncMemoryLocations(stream_, &src, RT_MEMORY_LOC_HOST, &dst, RT_MEMORY_LOC_DEVICE);
    Api* const target = AclApi::Instance()->GetImpl();
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync)
        .expects(once())
        .with(eq<void*>(&dst), eq(size), eq<const void*>(&src), eq(size), eq(RT_MEMCPY_HOST_TO_DEVICE), eq(stream))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(AclMemcpyAsync(&dst, size, &src, size, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_async_memory_pageable_synchronizes_before_copy)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    constexpr uint64_t size = sizeof(src);
    MockAclAsyncMemoryLocations(stream_, &src, RT_MEMORY_LOC_UNREGISTERED, &dst, RT_MEMORY_LOC_DEVICE);
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize)
        .expects(once())
        .with(eq(rt_ut::UnwrapOrNull<Stream>(stream_)), eq(-1))
        .will(returnValue(RT_ERROR_NONE))
        .id("acl_async_memory_wait");
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync)
        .expects(once())
        .with(eq<void*>(&dst), eq(size), eq<const void*>(&src), eq(size), eq(RT_MEMCPY_HOST_TO_DEVICE))
        .after("acl_async_memory_wait")
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(AclMemcpyAsync(&dst, size, &src, size, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_async_memory_sync_timeout_skips_copy)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    MockAclAsyncMemoryLocations(stream_, &src, RT_MEMORY_LOC_DEVICE, &dst, RT_MEMORY_LOC_UNREGISTERED);
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize).expects(once()).will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    EXPECT_EQ(
        AclMemcpyAsync(&dst, 4U, &src, 4U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_),
        ACL_ERROR_RT_STREAM_SYNC_TIMEOUT);
}

TEST_F(ApiTest, acl_async_memory_condition_preserves_pageable_fallback)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    MockAclAsyncMemoryLocations(stream_, &src, RT_MEMORY_LOC_UNREGISTERED, &dst, RT_MEMORY_LOC_DEVICE);
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync)
        .expects(once())
        .after("acl_condition_wait")
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE))
        .id("acl_condition_wait");
    rtMemcpyAttribute_t attr = {};
    attr.id = RT_MEMCPY_ATTRIBUTE_CHECK;
    attr.value.checkBitmap = CHECK_MEMORY_PINNED;
    rtMemcpyConfig_t config = {&attr, 1U};
    EXPECT_EQ(
        AclMemcpyAsyncEx(&dst, 4U, &src, 4U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_, &config), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_async_memory_rejects_invalid_config_attribute)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    rtMemcpyAttribute_t attr = {};
    attr.id = RT_MEMCPY_ATTRIBUTE_MAX;
    rtMemcpyConfig_t config = {&attr, 1U};
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync).expects(never());

    EXPECT_EQ(
        AclMemcpyAsyncEx(&dst, 4U, &src, 4U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_, &config),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_async_memory_condition_requires_driver_pinned_query_support)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MOCKER_CPP_VIRTUAL(stream->Device_(), &Device::IsSupportUserMem).stubs().will(returnValue(false));
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync).expects(never());
    rtMemcpyAttribute_t attr = {};
    attr.id = RT_MEMCPY_ATTRIBUTE_CHECK;
    attr.value.checkBitmap = CHECK_MEMORY_PINNED;
    rtMemcpyConfig_t config = {&attr, 1U};
    EXPECT_EQ(
        AclMemcpyAsyncEx(&dst, 4U, &src, 4U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_, &config),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

namespace {
class AclAsyncRecordingApi final : public ApiDecorator {
public:
    explicit AclAsyncRecordingApi(Api* impl) : ApiDecorator(impl) {}
    rtError_t MemcpyAsync(
        void* dst, uint64_t destMax, const void* src, uint64_t count, rtMemcpyKind_t kind, Stream* stm,
        const rtTaskCfgInfo_t* cfgInfo, const rtD2DAddrCfgInfo_t* addrCfg, bool checkKind,
        const rtMemcpyConfig_t* memcpyConfig, MemcpyCaptureArgs* captureArgs) override
    {
        ++calls;
        receivedDst = dst;
        receivedSrc = src;
        receivedCount = count;
        receivedDestMax = destMax;
        receivedKind = kind;
        receivedStream = stm;
        receivedCheckKind = checkKind;
        EXPECT_EQ(cfgInfo, expectedCfg);
        EXPECT_EQ(memcpyConfig, nullptr);
        EXPECT_NE(captureArgs, nullptr);
        if (expectedCapture != nullptr) {
            EXPECT_EQ(captureArgs, expectedCapture);
        }
        if (addrCfg != nullptr) {
            receivedOffsets = *addrCfg;
        }
        return RT_ERROR_NONE;
    }
    const rtTaskCfgInfo_t* expectedCfg = nullptr;
    MemcpyCaptureArgs* expectedCapture = nullptr;
    uint32_t calls = 0U;
    void* receivedDst = nullptr;
    const void* receivedSrc = nullptr;
    uint64_t receivedCount = 0U;
    uint64_t receivedDestMax = 0U;
    rtMemcpyKind_t receivedKind = RT_MEMCPY_RESERVED;
    Stream* receivedStream = nullptr;
    bool receivedCheckKind = false;
    rtD2DAddrCfgInfo_t receivedOffsets = {};
};

class ScopedAclAsyncTarget final {
public:
    explicit ScopedAclAsyncTarget(Api* target) : api_(AclApi::Instance()), original_(api_->GetImpl())
    {
        api_->SetImpl(target);
    }
    ~ScopedAclAsyncTarget() { api_->SetImpl(original_); }

private:
    AclApi* api_;
    Api* original_;
};
} // namespace

TEST_F(ApiTest, acl_async_memory_unsupported_chip_precedes_offset_stream_guard)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(false));
    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    const void* srcAddr = &src;
    void* dstAddr = &dst;
    EXPECT_EQ(
        AclMemcpyAsyncWithOffset(
            &dstAddr, sizeof(dst), 0U, &srcAddr, sizeof(src), 0U, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE,
            RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, reinterpret_cast<aclrtStream>(&invalidStream)),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_async_memory_offset_forwards_execution_kind_and_offsets)
{
    // Exercise the supported product branch independently of this UT platform's feature catalog.
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    MOCKER(IsUbDmaWithSubModel).stubs().will(returnValue(false));
    uint32_t src = 1U;
    uint32_t dst = 0U;
    void* dstAddr = &dst;
    const void* srcAddr = &src;
    MockAclAsyncMemoryLocations(stream_, &srcAddr, RT_MEMORY_LOC_DEVICE, &dstAddr, RT_MEMORY_LOC_DEVICE);
    AclAsyncRecordingApi target(AclApi::Instance()->GetImpl());
    ScopedAclAsyncTarget scopedTarget(&target);
    EXPECT_EQ(
        AclMemcpyAsyncWithOffset(
            &dstAddr, 64U, 12U, &srcAddr, 4U, 8U, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE,
            RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, stream_),
        ACL_SUCCESS);
    EXPECT_EQ(target.calls, 1U);
    EXPECT_EQ(target.receivedDst, &dstAddr);
    EXPECT_EQ(target.receivedSrc, &srcAddr);
    EXPECT_EQ(target.receivedDestMax, 64U);
    EXPECT_EQ(target.receivedCount, 4U);
    EXPECT_EQ(target.receivedKind, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE);
    EXPECT_EQ(target.receivedStream, rt_ut::UnwrapOrNull<Stream>(stream_));
    EXPECT_TRUE(target.receivedCheckKind);
    EXPECT_EQ(target.receivedOffsets.srcOffset, 8U);
    EXPECT_EQ(target.receivedOffsets.dstOffset, 12U);
}

TEST_F(ApiTest, acl_async_memory_forwards_task_config_check_kind_and_capture_args)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MockAclAsyncMemoryLocations(stream_, &src, RT_MEMORY_LOC_DEVICE, &dst, RT_MEMORY_LOC_HOST);
    rtTaskCfgInfo_t cfg = {};
    cfg.qos = 3U;
    MemcpyCaptureArgs capture = {};
    AclAsyncRecordingApi target(AclApi::Instance()->GetImpl());
    target.expectedCfg = &cfg;
    target.expectedCapture = &capture;
    AclApiErrorDecorator aclApi(&target);
    EXPECT_EQ(
        aclApi.MemcpyAsync(
            &dst, sizeof(dst), &src, sizeof(src), ACL_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_HOST_TO_DEVICE, stream, nullptr,
            nullptr, &cfg, false, &capture),
        RT_ERROR_NONE);
    EXPECT_EQ(target.calls, 1U);
    EXPECT_FALSE(target.receivedCheckKind);
    EXPECT_EQ(target.receivedKind, RT_MEMCPY_HOST_TO_DEVICE);
}

TEST_F(ApiTest, acl_async_memory_without_kind_check_rejects_default_like_rt)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    AclAsyncRecordingApi target(AclApi::Instance()->GetImpl());
    AclApiErrorDecorator aclApi(&target);
    ApiErrorDecorator rtApi(&target);
    const rtError_t rtResult =
        rtApi.MemcpyAsync(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_DEFAULT, nullptr, nullptr, nullptr, false);
    EXPECT_EQ(rtResult, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        aclApi.MemcpyAsync(
            &dst, sizeof(dst), &src, sizeof(src), ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, nullptr, nullptr, nullptr,
            nullptr, false),
        rtResult);
    EXPECT_EQ(target.calls, 0U);
}

TEST_F(ApiTest, acl_async_memory_desc_checks_kind_and_memory_before_backend)
{
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsyncPtr).expects(never());
    EXPECT_EQ(
        AclApi::Instance()->MemcpyAsyncWithDesc(nullptr, nullptr, ACL_MEMCPY_HOST_TO_HOST, RT_MEMCPY_KIND_HOST_TO_HOST),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclApi::Instance()->MemcpyAsyncWithDesc(
            nullptr, nullptr, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE),
        RT_ERROR_INVALID_VALUE);
    alignas(64) uint8_t desc[128] = {};
    rtPtrAttributes_t attributes = {};
    attributes.location.type = RT_MEMORY_LOC_HOST;
    MOCKER(GetPtrAttributes)
        .expects(once())
        .with(eq(static_cast<const void*>(desc)), outBoundP(&attributes, sizeof(attributes)))
        .will(returnValue(RT_ERROR_NONE));
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        AclApi::Instance()->MemcpyAsyncWithDesc(
            desc, nullptr, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE),
        RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"MEMORY_LOC_HOST(0) for parameter desc memory location", "Expected value: MEMORY_LOC_DEVICE(1)"});
#else
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"value 0 for parameter desc memory location", "Expected value: 1."}, {"MEMORY_LOC_"});
#endif
}

TEST_F(ApiTest, acl_async_memory_desc_validates_stream_before_pointer_lookup)
{
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsyncPtr).expects(never());
    constexpr auto aclKind = ACL_MEMCPY_INNER_DEVICE_TO_DEVICE;
    constexpr auto executionKind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    alignas(64) uint8_t desc[128] = {};
    MOCKER(GetPtrAttributes)
        .expects(exactly(2))
        .with(eq(static_cast<const void*>(desc)))
        .will(returnValue(RT_ERROR_DRV_INPUT))
        .then(returnValue(RT_ERROR_CONTEXT_NULL));

    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    EXPECT_EQ(AclMemcpyAsyncWithDesc(desc, aclKind, executionKind, &invalidStream), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(AclMemcpyAsyncWithDesc(desc, aclKind, executionKind, stream_), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclMemcpyAsyncWithDesc(desc, aclKind, executionKind, stream_), ACL_ERROR_RT_CONTEXT_NULL);
}

TEST_F(ApiTest, acl_async_memory_desc_rejects_misalignment_after_pointer_lookup)
{
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsyncPtr).expects(never());
    alignas(64) uint8_t storage[128] = {};
    void* const desc = storage + 1;
    rtPtrAttributes_t attributes = {};
    attributes.location.type = RT_MEMORY_LOC_DEVICE;
    MOCKER(GetPtrAttributes)
        .expects(once())
        .with(eq(static_cast<const void*>(desc)), outBoundP(&attributes, sizeof(attributes)))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        AclApi::Instance()->MemcpyAsyncWithDesc(
            desc, nullptr, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE),
        RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiTest, acl_async_memory_desc_reaches_shared_pointer_backend)
{
    Runtime* const runtime = const_cast<Runtime*>(Runtime::Instance());
    MOCKER_CPP_VIRTUAL(runtime, &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    Api* const target = AclApi::Instance()->GetImpl();
    constexpr uint64_t maxSize = UINT32_MAX;
    alignas(64) uint8_t desc[128] = {};
    rtPtrAttributes_t attributes = {};
    attributes.location.type = RT_MEMORY_LOC_DEVICE;
    MOCKER(GetPtrAttributes)
        .expects(once())
        .with(eq(static_cast<const void*>(desc)), outBoundP(&attributes, sizeof(attributes)))
        .will(returnValue(RT_ERROR_NONE));
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsyncPtr)
        .expects(once())
        .with(eq<void*>(desc), eq(maxSize), eq(maxSize), eq(stream), mockcpp::any(), eq(true))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        AclMemcpyAsyncWithDesc(desc, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, stream_),
        ACL_SUCCESS);
}

TEST_F(ApiTest, acl_async_memory_desc_maps_backend_errors)
{
    constexpr auto aclKind = ACL_MEMCPY_INNER_DEVICE_TO_DEVICE;
    constexpr auto executionKind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    rtPtrAttributes_t attributes = {};
    attributes.location.type = RT_MEMORY_LOC_DEVICE;
    alignas(64) uint8_t desc[128] = {};
    MOCKER(GetPtrAttributes)
        .expects(exactly(2))
        .with(eq(static_cast<const void*>(desc)), outBoundP(&attributes, sizeof(attributes)))
        .will(returnValue(RT_ERROR_NONE));
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsyncPtr)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(AclMemcpyAsyncWithDesc(desc, aclKind, executionKind, stream_), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(AclMemcpyAsyncWithDesc(desc, aclKind, executionKind, stream_), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(DlogRecordContains("AclMemcpyAsyncWithDesc execution failed."));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("desc=%p", static_cast<void*>(desc))));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("stream=%p", static_cast<void*>(rt_ut::UnwrapOrNull<Stream>(stream_)))));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("retCode=%#x", static_cast<uint32_t>(RT_ERROR_INVALID_VALUE))));
    EXPECT_FALSE(DlogRecordContains("count=4294967295"));
    ClearLastDlogRecordLine();
}

TEST_F(ApiTest, acl_async_memory_desc_size_preserves_outputs_on_failure)
{
    Runtime* const runtime = const_cast<Runtime*>(Runtime::Instance());
    MOCKER_CPP_VIRTUAL(runtime, &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    size_t size = 99U;
    EXPECT_EQ(
        AclGetMemcpyDescSize(ACL_MEMCPY_HOST_TO_HOST, RT_MEMCPY_KIND_HOST_TO_HOST, &size),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(size, 99U);
    EXPECT_EQ(
        AclGetMemcpyDescSize(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        ACL_ERROR_RT_PARAM_INVALID);
    DevProperties properties;
    ASSERT_EQ(GET_DEV_PROPERTIES(runtime->GetChipType(), properties), RT_ERROR_NONE);
    EXPECT_EQ(
        AclGetMemcpyDescSize(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, &size),
        ACL_SUCCESS);
    EXPECT_EQ(size, properties.memcpyDescriptorSize);
}

TEST_F(ApiTest, acl_async_memory_desc_size_preserves_output_on_property_error)
{
    Runtime* const runtime = const_cast<Runtime*>(Runtime::Instance());
    MOCKER_CPP_VIRTUAL(runtime, &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    MOCKER_CPP(&DevInfoManage::GetDevProperties).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    size_t size = 99U;
    EXPECT_EQ(
        AclGetMemcpyDescSize(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, &size),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(size, 99U);
}

TEST_F(ApiTest, acl_async_memory_unsupported_chip_precedes_desc_guard)
{
    Runtime* const runtime = const_cast<Runtime*>(Runtime::Instance());
    MOCKER_CPP_VIRTUAL(runtime, &Runtime::ChipIsHaveStars).stubs().will(returnValue(false));
    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    EXPECT_EQ(
        AclMemcpyAsyncWithDesc(
            nullptr, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE,
            reinterpret_cast<aclrtStream>(&invalidStream)),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    size_t size = 99U;
    EXPECT_EQ(
        AclGetMemcpyDescSize(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, &size),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(size, 99U);
}

TEST_F(ApiTest, acl_async_memory_profiling_targets_follow_runtime_switches)
{
    Runtime* const runtime = const_cast<Runtime*>(Runtime::Instance());
    AclApi* const aclApi = AclApi::Instance();
    Api* const originalTarget = aclApi->GetImpl();
    const uint64_t config = UINT64_MAX;
    uint32_t devices[] = {0U};
    EXPECT_EQ(runtime->RuntimeApiProfilerStart(config, 1, devices), RT_ERROR_NONE);
    EXPECT_EQ(aclApi->GetImpl(), runtime->profiler_->GetApiProfileDecorator());
    EXPECT_EQ(runtime->RuntimeApiProfilerStop(config, 1, devices), RT_ERROR_NONE);
    EXPECT_EQ(aclApi->GetImpl(), originalTarget);
    EXPECT_EQ(runtime->RuntimeProfileLogStart(config, 1, devices), RT_ERROR_NONE);
    EXPECT_EQ(aclApi->GetImpl(), runtime->profiler_->GetApiProfileLogDecorator_());
    EXPECT_EQ(runtime->RuntimeProfileLogStop(config, 1, devices), RT_ERROR_NONE);
    EXPECT_EQ(aclApi->GetImpl(), originalTarget);
}

TEST_F(ApiTest, acl_async_memory_pageable_capture_fails_before_sync)
{
    uint32_t src = 1U;
    uint32_t dst = 0U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MockAclAsyncMemoryLocations(stream_, &src, RT_MEMORY_LOC_UNREGISTERED, &dst, RT_MEMORY_LOC_DEVICE);
    Api* const target = AclApi::Instance()->GetImpl();
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsync).expects(never());
    const auto original = stream->captureStatus_;
    stream->SetCaptureStatus(RT_STREAM_CAPTURE_STATUS_ACTIVE);
    EXPECT_EQ(
        AclMemcpyAsync(&dst, 4U, &src, 4U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_), ACL_ERROR_RT_PARAM_INVALID);
    stream->SetCaptureStatus(original);
}

TEST_F(ApiTest, acl_ipc_dispatch_routes_to_existing_module_and_preserves_env)
{
    auto* const target = ApiIpcMemory::Instance();
    ASSERT_NE(target, nullptr);
    int32_t value = 0;
    char key[16] = {};
    constexpr uint64_t size = sizeof(value);
    constexpr uint32_t keyLen = sizeof(key);
    void* importedPtr = nullptr;
    const uint32_t originalFlags = ThreadLocalContainer::GetEnvFlags();
    ThreadLocalContainer::SetEnvFlags(API_ENV_FLAGS_NO_TSD);
    MOCKER_CPP_VIRTUAL(target, &ApiIpcMemory::IpcSetMemoryName)
        .expects(once())
        .with(eq(static_cast<const void*>(&value)), eq(size), eq(static_cast<char*>(key)), eq(keyLen), eq(0UL))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &ApiIpcMemory::IpcOpenMemory).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &ApiIpcMemory::IpcCloseMemoryByName).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).expects(once()).will(returnValue(true));
    EXPECT_EQ(AclIpcMemGetExportKey(&value, size, key, keyLen, 0U), ACL_SUCCESS);
    EXPECT_EQ(AclIpcMemImportByKey(&importedPtr, key, 0U), ACL_SUCCESS);
    EXPECT_EQ(AclIpcMemClose(key), ACL_SUCCESS);
    EXPECT_EQ(ThreadLocalContainer::GetEnvFlags(), API_ENV_FLAGS_NO_TSD);
    ThreadLocalContainer::SetEnvFlags(originalFlags);
}

TEST_F(ApiTest, acl_ipc_dispatch_maps_per_entry_not_supported)
{
    auto* const target = ApiIpcMemory::Instance();
    ASSERT_NE(target, nullptr);
    char key[16] = {};
    int32_t value = 0;
    void* importedPtr = nullptr;
    MOCKER_CPP_VIRTUAL(target, &ApiIpcMemory::IpcSetMemoryName)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(target, &ApiIpcMemory::IpcOpenMemory)
        .expects(once())
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(target, &ApiIpcMemory::IpcCloseMemoryByName).expects(never());
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).expects(once()).will(returnValue(false));
    EXPECT_EQ(AclIpcMemGetExportKey(&value, sizeof(value), key, sizeof(key), 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclIpcMemGetExportKey(&value, sizeof(value), key, sizeof(key), 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclIpcMemImportByKey(&importedPtr, key, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclIpcMemClose(key), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_ipc_dispatch_missing_module_reports_same_internal_error)
{
    char key[16] = {};
    int32_t value = 0;
    void* importedPtr = nullptr;
    MOCKER_CPP(&ApiIpcMemory::Instance).stubs().will(returnValue(static_cast<ApiIpcMemory*>(nullptr)));
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).expects(once()).will(returnValue(true));
    EXPECT_EQ(AclIpcMemGetExportKey(&value, sizeof(value), key, sizeof(key), 0U), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(AclIpcMemImportByKey(&importedPtr, key, 0U), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(AclIpcMemClose(key), ACL_ERROR_RT_INTERNAL_ERROR);
}

TEST_F(ApiTest, acl_bare_tgid_dispatch_uses_current_execution_target)
{
    Api* const target = AclApi::Instance()->GetImpl();
    uint32_t pid = 0U;
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceGetBareTgid).expects(once()).with(eq(&pid)).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(AclDeviceGetBareTgid(nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclDeviceGetBareTgid(&pid), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_wave2_memset_async_zero_and_validation)
{
    uint32_t value = 0;
    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    const aclrtStream stream = &invalidStream;
    EXPECT_EQ(AclMemsetAsync(nullptr, 0U, -1, 0U, stream), ACL_SUCCESS);
    EXPECT_EQ(AclMemsetAsync(&value, 4U, -1, 1U, stream), ACL_ERROR_RT_INVALID_HANDLE);
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemsetAsync).expects(never());
    EXPECT_EQ(
        aclApi.MemsetAsync(nullptr, 0U, -1, 1U, nullptr), rtApi.MemsetAsync(nullptr, 0U, UINT32_MAX, 1U, nullptr));
    ut::ClearErrMsgIfEnabled();
    const rtError_t aclRet = aclApi.MemsetAsync(&value, 1U, -1, 2U, nullptr);
    EXPECT_EQ(aclRet, RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled("EE1003", {"2 B for parameter count", "(0, 1] B"});
    EXPECT_EQ(aclRet, rtApi.MemsetAsync(&value, 1U, UINT32_MAX, 2U, nullptr));
}

TEST_F(ApiTest, acl_wave2_private_pointer_query_preserves_validation)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    aclrtPtrAttributes aclAttributes = {};
    rtPtrAttributes_t rtAttributes = {};
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::PtrGetAttributes).expects(never());
    EXPECT_EQ(aclApi.PtrGetAttributes(nullptr, &aclAttributes), rtApi.PtrGetAttributes(nullptr, &rtAttributes));
    EXPECT_EQ(aclApi.PtrGetAttributes(nullptr, nullptr), rtApi.PtrGetAttributes(nullptr, nullptr));
}

TEST_F(ApiTest, acl_wave2_batch_zero_and_validation)
{
    const auto batchCount = aclrtMemcpyBatchCount.load();
    const auto batchAsyncCount = aclrtMemcpyBatchAsyncCount.load();
    size_t sizes[] = {0U, 0U};
    size_t failIndex = 123U;
    EXPECT_EQ(
        AclMemcpyBatch(nullptr, nullptr, sizes, 2U, nullptr, nullptr, 0U, &failIndex, "aclrtMemcpyBatch"), ACL_SUCCESS);
    EXPECT_EQ(failIndex, 123U);
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            nullptr, nullptr, nullptr, sizes, 2U, nullptr, nullptr, 0U, nullptr, nullptr, "aclrtMemcpyBatchAsyncV2"),
        ACL_SUCCESS);
    EXPECT_EQ(
        AclMemcpyBatch(nullptr, nullptr, nullptr, 1U, nullptr, nullptr, 0U, &failIndex, "aclrtMemcpyBatch"),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(aclrtMemcpyBatchCount.load(), batchCount);
    EXPECT_EQ(aclrtMemcpyBatchAsyncCount.load(), batchAsyncCount);
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    size_t rtFailIndex = 123U;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemcpyBatch).expects(never());
    EXPECT_EQ(
        aclApi.MemcpyBatch(nullptr, nullptr, sizes, 2U, nullptr, nullptr, 0U, &failIndex),
        rtApi.MemcpyBatch(nullptr, nullptr, sizes, 2U, nullptr, nullptr, 0U, &rtFailIndex));
    EXPECT_EQ(failIndex, SIZE_MAX);
    EXPECT_EQ(failIndex, rtFailIndex);
}

TEST_F(ApiTest, acl_wave2_d32_validation)
{
    uint32_t value = 0;
    EXPECT_EQ(AclMemsetD32(nullptr, 0U, 0U, 0U), ACL_SUCCESS);
    EXPECT_EQ(AclMemsetD32Async(nullptr, 0U, 0U, 0U, nullptr), ACL_SUCCESS);
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemsetD32).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemsetD32Async).expects(never());
    EXPECT_EQ(aclApi.MemsetD32(&value, 3U, 2U, 1U), rtApi.MemsetD32(&value, 3U, 2U, 1U));
    EXPECT_EQ(aclApi.MemsetD32Async(&value, 3U, 2U, 1U, nullptr), rtApi.MemsetD32Async(&value, 3U, 2U, 1U, nullptr));
    EXPECT_EQ(value, 0U);
}

TEST_F(ApiTest, acl_wave2_reduce_and_descriptor_validation)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t value = 0;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsync).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsyncV2).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::SetMemcpyDesc).expects(never());
    EXPECT_EQ(
        aclApi.ReduceAsync(
            &value, &value, 0, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, RT_MEMCPY_SDMA_AUTOMATIC_ADD,
            RT_DATA_TYPE_INT32, nullptr),
        rtApi.ReduceAsync(&value, &value, 0, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, nullptr));
    EXPECT_EQ(
        aclApi.ReduceAsyncV2(
            &value, &value, 4, ACL_RT_MEMCPY_SDMA_AUTOMATIC_MAX, ACL_INT32, RT_MEMCPY_SDMA_AUTOMATIC_MAX,
            RT_DATA_TYPE_INT32, nullptr, &value),
        rtApi.ReduceAsyncV2(&value, &value, 4, RT_MEMCPY_SDMA_AUTOMATIC_MAX, RT_DATA_TYPE_INT32, nullptr, &value));
    const rtError_t rtDescError =
        rtApi.SetMemcpyDesc(nullptr, nullptr, nullptr, 0, RT_MEMCPY_KIND_HOST_TO_HOST, nullptr);
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        aclApi.SetMemcpyDesc(
            nullptr, nullptr, nullptr, 0, ACL_MEMCPY_HOST_TO_HOST, RT_MEMCPY_KIND_HOST_TO_HOST, nullptr),
        rtDescError);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("executionRtKind=MEMCPY_KIND_HOST_TO_HOST(0)."));
#else
    EXPECT_TRUE(DlogRecordContains("executionRtKind=0."));
#endif
    ClearLastDlogRecordLine();
}

TEST_F(ApiTest, acl_wave2_reduce_invalid_kind_reports_acl_and_execution_values)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    uint32_t overflow = 0U;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsync).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsyncV2).expects(never());

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        aclApi.ReduceAsync(
            &dst, &src, sizeof(src), static_cast<aclrtReduceKind>(0), ACL_INT32, static_cast<rtRecudeKind_t>(0),
            RT_DATA_TYPE_INT32, nullptr),
        RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"UNKNOWN(0) (executionRtKind=UNKNOWN(0)) for parameter kind",
                   "[RT_MEMCPY_SDMA_AUTOMATIC_SUM(10), RT_MEMCPY_SDMA_AUTOMATIC_EQUAL(13)]"});
#else
    ut::ExpectErrMsgFieldsIfEnabled("EE1003", {"value 0 (executionRtKind=0) for parameter kind", "[10, 13]"});
#endif

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        aclApi.ReduceAsyncV2(
            &dst, &src, sizeof(src), ACL_RT_MEMCPY_SDMA_AUTOMATIC_MAX, ACL_INT32, RT_MEMCPY_SDMA_AUTOMATIC_MAX,
            RT_DATA_TYPE_INT32, nullptr, &overflow),
        RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003",
        {"RT_MEMCPY_SDMA_AUTOMATIC_MAX(11) (executionRtKind=MEMCPY_SDMA_AUTOMATIC_MAX(11)) for parameter kind",
         "Expected value: RT_MEMCPY_SDMA_AUTOMATIC_SUM(10)"});
#else
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"value 11 (executionRtKind=11) for parameter kind", "Expected value: 10."});
#endif
}

TEST_F(ApiTest, acl_wave2_reduce_invalid_execution_type_keeps_acl_input)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    uint32_t overflow = 0U;
    constexpr auto aclKind = ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM;
    constexpr auto rtKind = RT_MEMCPY_SDMA_AUTOMATIC_ADD;
    constexpr auto invalidType = static_cast<rtDataType_t>(12);
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsync).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsyncV2).expects(never());

    // The public wrapper rejects unsupported ACL types before this conversion boundary.
    for (const bool v2 : {false, true}) {
        SCOPED_TRACE(v2);
        ut::ClearErrMsgIfEnabled();
        rtError_t ret = RT_ERROR_NONE;
        if (v2) {
            ret = aclApi.ReduceAsyncV2(
                &dst, &src, sizeof(src), aclKind, ACL_INT32, rtKind, invalidType, nullptr, &overflow);
        } else {
            ret = aclApi.ReduceAsync(&dst, &src, sizeof(src), aclKind, ACL_INT32, rtKind, invalidType, nullptr);
        }
        EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
        ut::ExpectErrMsgFieldsIfEnabled(
            "EE1003", {"INT32(3) (executionRtType=UNKNOWN(12)) for parameter type",
                       "FLOAT(0), FLOAT16(1), INT16(6), INT4(29), INT8(2), INT32(3), BF16(27), UINT8(4), UINT16(7) or "
                       "UINT32(8)"});
#else
        ut::ExpectErrMsgFieldsIfEnabled(
            "EE1003",
            {"value 3 (executionRtType=12) for parameter type", "Expected value: 0, 1, 6, 29, 2, 3, 27, 4, 7 or 8."});
#endif
    }
}

TEST_F(ApiTest, acl_wave2_reduce_sum_limit_reports_full_size)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    constexpr uint64_t count = MAX_MEMCPY_SIZE_OF_D2D + 1U;
    constexpr rtRecudeKind_t kind = RT_MEMCPY_SDMA_AUTOMATIC_ADD;
    constexpr rtDataType_t type = RT_DATA_TYPE_INT32;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsync).expects(never());

    ut::ClearErrMsgIfEnabled();
    const rtError_t aclRet =
        aclApi.ReduceAsync(&dst, &src, count, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, kind, type, nullptr);
    EXPECT_EQ(aclRet, RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    constexpr auto sumCondition = "If parameter kind equals RT_MEMCPY_SDMA_AUTOMATIC_SUM(10),";
#else
    constexpr auto sumCondition = "If parameter kind equals 10,";
#endif
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1011",
        {"4294967297 B for parameter count", sumCondition, "range of parameter count should be (0, 4294967296] B"});

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(rtApi.ReduceAsync(&dst, &src, count, kind, type, nullptr, nullptr), RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1011", {"4294967297 B for parameter cnt", "range of parameter cnt should be (0, 4294967296] B"});
}

TEST_F(ApiTest, acl_wave2_descriptor_and_reduce_v2_report_byte_limits)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    uint32_t overflow = 0U;
    alignas(64) uint8_t desc[128] = {};
    constexpr uint64_t count = MAX_MEMCPY_SIZE_OF_D2D + 1U;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::SetMemcpyDesc).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsyncV2).expects(never());
    MOCKER(GetPtrAttributes).expects(never());

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        aclApi.SetMemcpyDesc(
            desc, &src, &dst, count, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled("EE1003", {"4294967297 B for parameter count", "(0, 4294967296] B"});

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        rtApi.SetMemcpyDesc(desc, &src, &dst, count, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled("EE1003", {"4294967297 B for parameter count", "(0, 4294967296] B"});

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        aclApi.ReduceAsyncV2(
            &dst, &src, count, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, RT_MEMCPY_SDMA_AUTOMATIC_ADD,
            RT_DATA_TYPE_INT32, nullptr, &overflow),
        RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled("EE1003", {"4294967297 B for parameter count", "(0, 4294967296] B"});

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        rtApi.ReduceAsyncV2(&dst, &src, count, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &overflow),
        RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled("EE1003", {"4294967297 B for parameter cnt", "(0, 4294967296] B"});
}

TEST_F(ApiTest, acl_wave2_set_desc_reports_invalid_descriptor_location)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    alignas(64) uint8_t desc[128] = {};
    uint32_t src = 1U;
    uint32_t dst = 0U;
    rtPtrAttributes_t descAttr = {};
    descAttr.location.type = RT_MEMORY_LOC_MAX;
    rtPtrAttributes_t dataAttr = {};
    dataAttr.location.type = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::SetMemcpyDesc).expects(never());
    MOCKER(GetPtrAttributes)
        .expects(once())
        .with(eq(static_cast<const void*>(desc)), outBoundP(&descAttr, sizeof(descAttr)))
        .will(returnValue(RT_ERROR_NONE));
    for (const void* address : {&src, &dst}) {
        MOCKER(GetPtrAttributes)
            .expects(once())
            .with(eq(address), outBoundP(&dataAttr, sizeof(dataAttr)))
            .will(returnValue(RT_ERROR_NONE));
    }

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        aclApi.SetMemcpyDesc(
            desc, &src, &dst, sizeof(src), ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE,
            nullptr),
        RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"UNKNOWN(5) for parameter desc memory location", "Expected value: MEMORY_LOC_DEVICE(1)"});
#else
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"value 5 for parameter desc memory location", "Expected value: 1."}, {"UNKNOWN", "MEMORY_LOC_"});
#endif
}

TEST_F(ApiTest, acl_wave2_descriptor_reports_unsigned_device_ids)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    alignas(64) uint8_t desc[128] = {};
    rtPtrAttributes_t attr = {};
    attr.location.type = RT_MEMORY_LOC_DEVICE;
    attr.location.id = 1U;
    rtPtrAttributes_t dstAttr = attr;
    dstAttr.location.id = UINT32_MAX;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::SetMemcpyDesc).expects(never());
    MOCKER(GetPtrAttributes)
        .expects(exactly(2))
        .with(eq(static_cast<const void*>(desc)), outBoundP(&attr, sizeof(attr)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(GetPtrAttributes)
        .expects(exactly(2))
        .with(eq(static_cast<const void*>(&dst)), outBoundP(&dstAttr, sizeof(dstAttr)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(GetPtrAttributes)
        .expects(exactly(2))
        .with(eq(static_cast<const void*>(&src)), outBoundP(&attr, sizeof(attr)))
        .will(returnValue(RT_ERROR_NONE));
    constexpr auto kind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(
        aclApi.SetMemcpyDesc(desc, &src, &dst, sizeof(src), ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, kind, nullptr),
        RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017", {"kind MEMCPY_INNER_DEVICE_TO_DEVICE(6)", "dstAddr device_id=4294967295", "srcAddr device_id=1",
                   "dstAddr type=MEMORY_LOC_DEVICE(1), srcAddr type=MEMORY_LOC_DEVICE(1)"});
#else
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017", {"kind 6,", "dstAddr device_id=4294967295", "srcAddr device_id=1", "dstAddr type=1, srcAddr type=1"});
#endif
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(rtApi.SetMemcpyDesc(desc, &src, &dst, sizeof(src), kind, nullptr), RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled("EE1017", {"dstAddr device_id=4294967295", "srcAddr device_id=1"});
}

TEST_F(ApiTest, acl_ipc_export_preserves_shared_first_error_and_sets_last_error)
{
    ASSERT_NE(ApiIpcMemory::Instance(), nullptr);
    int32_t value = 0;
    char key[] = "retained";
    const rtError_t oldThreadError = InnerThreadLocalContainer::PeekGlobalErr();
    Context* const currentCtx = InnerThreadLocalContainer::GetCurCtx();
    RefObject<Context*>* const currentRef = InnerThreadLocalContainer::GetCurRef();
    Context* const refCtx = currentRef == nullptr ? nullptr : currentRef->GetVal();
    const rtError_t oldContextError = currentCtx == nullptr ? RT_ERROR_NONE : currentCtx->PeekContextLastErr();
    const rtError_t oldRefError = refCtx == nullptr ? RT_ERROR_NONE : refCtx->PeekContextLastErr();

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(AclIpcMemGetExportKey(&value, 0U, key, 0U, 2U), ACL_ERROR_RT_PARAM_INVALID);
    ExpectFirstMemcpyErrorIfEnabled("EE1003", "byteCount");
    EXPECT_EQ(InnerThreadLocalContainer::PeekGlobalErr(), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_STREQ(key, "retained");

    InnerThreadLocalContainer::SetGlobalErr(oldThreadError);
    if (currentCtx != nullptr) {
        currentCtx->SetContextLastErr(oldContextError);
    }
    if (refCtx != nullptr) {
        refCtx->SetContextLastErr(oldRefError);
    }
    ut::ClearErrMsgIfEnabled();
}

TEST_F(ApiTest, acl_wave2_batch_feature_and_stream_precede_fail_index_initialization)
{
    size_t sizes[] = {1U};
    size_t failIndex = 42U;
    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    const aclrtStream stream = &invalidStream;
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(false));
    EXPECT_EQ(
        AclMemcpyBatch(nullptr, nullptr, sizes, 1U, nullptr, nullptr, 0U, &failIndex, "aclrtMemcpyBatch"),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            nullptr, nullptr, nullptr, sizes, 1U, nullptr, nullptr, 0U, &failIndex, stream, "aclrtMemcpyBatchAsync"),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(failIndex, 42U);
}

namespace {
class Wave2BatchRecordingApi final : public ApiDecorator {
public:
    explicit Wave2BatchRecordingApi(Api* impl) : ApiDecorator(impl) {}
    rtError_t MemcpyBatch(
        void** dsts, void** srcs, size_t* sizes, size_t count, rtMemcpyBatchAttr* attrs, size_t* attrsIndexes,
        size_t numAttrs, size_t* failIndex) override
    {
        ++syncCalls;
        ExpectArgs(dsts, srcs, sizes, count, attrs, attrsIndexes, numAttrs, failIndex);
        return nextError;
    }

    rtError_t MemcpyBatchAsync(
        void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t count,
        const rtMemcpyBatchAttr* attrs, const size_t* attrsIndexes, size_t numAttrs, size_t* failIndex,
        Stream* stream) override
    {
        ++asyncCalls;
        ExpectArgs(dsts, srcs, sizes, count, attrs, attrsIndexes, numAttrs, failIndex);
        EXPECT_EQ(destMaxs, expectedDestMaxs);
        EXPECT_EQ(stream, expectedStream);
        return nextError;
    }

    void ExpectArgs(
        void* const* dsts, void* const* srcs, const size_t* sizes, size_t count, const rtMemcpyBatchAttr* attrs,
        const size_t* attrsIndexes, size_t numAttrs, const size_t* failIndex) const
    {
        EXPECT_EQ(dsts, expectedDsts);
        EXPECT_EQ(srcs, expectedSrcs);
        EXPECT_EQ(sizes, expectedSizes);
        EXPECT_EQ(count, 1U);
        EXPECT_EQ(attrs, expectedAttrs);
        EXPECT_EQ(attrsIndexes, expectedAttrsIndexes);
        EXPECT_EQ(numAttrs, 1U);
        EXPECT_EQ(failIndex, expectedFailIndex);
    }

    void** expectedDsts = nullptr;
    void** expectedSrcs = nullptr;
    const size_t* expectedSizes = nullptr;
    const size_t* expectedDestMaxs = nullptr;
    const rtMemcpyBatchAttr* expectedAttrs = nullptr;
    const size_t* expectedAttrsIndexes = nullptr;
    const size_t* expectedFailIndex = nullptr;
    Stream* expectedStream = nullptr;
    uint32_t syncCalls = 0U;
    uint32_t asyncCalls = 0U;
    rtError_t nextError = RT_ERROR_NONE;
};

class Wave2ReduceRecordingApi final : public ApiDecorator {
public:
    explicit Wave2ReduceRecordingApi(Api* impl) : ApiDecorator(impl) {}
    rtError_t CtxGetOverflowAddr(void** overflow) override
    {
        ++overflowQueries;
        *overflow = overflowAddr;
        return RT_ERROR_NONE;
    }
    rtError_t ReduceAsync(
        void* dst, const void* src, uint64_t count, rtRecudeKind_t kind, rtDataType_t type, Stream* stream,
        const rtTaskCfgInfo_t* cfg) override
    {
        ++regularCalls;
        ExpectArgs(dst, src, count, kind, type, stream);
        if ((cfg == nullptr) || (expectedCfg == nullptr)) {
            EXPECT_EQ(cfg, expectedCfg);
        } else {
            EXPECT_EQ(cfg->qos, expectedCfg->qos);
            EXPECT_EQ(cfg->partId, expectedCfg->partId);
        }
        return RT_ERROR_NONE;
    }
    rtError_t ReduceAsyncV2(
        void* dst, const void* src, uint64_t count, rtRecudeKind_t kind, rtDataType_t type, Stream* stream,
        void* overflow) override
    {
        ++v2Calls;
        ExpectArgs(dst, src, count, kind, type, stream);
        EXPECT_EQ(overflow, overflowAddr);
        return RT_ERROR_NONE;
    }
    void ExpectArgs(
        const void* dst, const void* src, uint64_t count, rtRecudeKind_t kind, rtDataType_t type,
        const Stream* stream) const
    {
        EXPECT_EQ(dst, expected.dst);
        EXPECT_EQ(src, expected.src);
        EXPECT_EQ(count, expected.count);
        EXPECT_EQ(kind, expected.kind);
        EXPECT_EQ(type, expected.type);
        EXPECT_EQ(stream, expectedStream);
    }
    rtReduceInfo_t expected = {};
    const rtTaskCfgInfo_t* expectedCfg = nullptr;
    Stream* expectedStream = nullptr;
    void* overflowAddr = nullptr;
    uint32_t regularCalls = 0U;
    uint32_t v2Calls = 0U;
    uint32_t overflowQueries = 0U;
};

class Wave2SetDescRecordingApi final : public ApiDecorator {
public:
    explicit Wave2SetDescRecordingApi(Api* impl) : ApiDecorator(impl) {}
    rtError_t SetMemcpyDesc(
        rtMemcpyDesc_t desc, const void* srcAddr, const void* dstAddr, size_t count, rtMemcpyKind kind,
        rtMemcpyConfig_t* cfg) override
    {
        ++calls;
        EXPECT_EQ(desc, expectedDesc);
        EXPECT_EQ(srcAddr, expectedSrc);
        EXPECT_EQ(dstAddr, expectedDst);
        EXPECT_EQ(count, expectedCount);
        EXPECT_EQ(kind, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE);
        EXPECT_EQ(cfg, nullptr);
        return nextError;
    }
    rtError_t nextError = RT_ERROR_NONE;
    rtMemcpyDesc_t expectedDesc = nullptr;
    const void* expectedSrc = nullptr;
    const void* expectedDst = nullptr;
    size_t expectedCount = 0U;
    uint32_t calls = 0U;
};
} // namespace

TEST_F(ApiTest, rt_batch_chip_support_precedes_backend_dispatch)
{
    uint32_t source = 1U;
    uint32_t dest = 0U;
    void* srcs[] = {&source};
    void* dsts[] = {&dest};
    size_t sizes[] = {sizeof(source)};
    size_t destMaxs[] = {sizeof(dest)};
    rtMemcpyBatchAttr attr = {};
    size_t indexes[] = {0U};
    size_t failIndex = 42U;
    const auto oldError = InnerThreadLocalContainer::PeekGlobalErr();
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).expects(exactly(2)).will(returnValue(false));
    MOCKER(Api::Instance).expects(never());
    EXPECT_EQ(rtsMemcpyBatch(dsts, srcs, sizes, 1U, &attr, indexes, 1U, &failIndex), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatchAsync(dsts, destMaxs, srcs, sizes, 1U, &attr, indexes, 1U, &failIndex, stream_),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(failIndex, 42U);
    InnerThreadLocalContainer::SetGlobalErr(oldError);
    GlobalMockObject::verify();

    ApiImpl api;
    Api* const target = &api;
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).expects(exactly(2)).will(returnValue(true));
    MOCKER(Api::Instance).stubs().will(returnValue(target));
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyBatch).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyBatchAsync).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(rtsMemcpyBatch(dsts, srcs, sizes, 1U, &attr, indexes, 1U, &failIndex), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtsMemcpyBatchAsync(dsts, destMaxs, srcs, sizes, 1U, &attr, indexes, 1U, &failIndex, stream_), ACL_RT_SUCCESS);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, acl_wave2_batch_dispatch_mapping_and_shared_backend)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    uint32_t source = 1U;
    uint32_t dest = 0U;
    void* srcs[] = {&source};
    void* dsts[] = {&dest};
    size_t sizes[] = {sizeof(source)};
    size_t destMaxs[] = {sizeof(dest)};
    rtMemcpyBatchAttr attr = {};
    size_t attrsIndexes[] = {0U};
    size_t failIndex = 42U;
    Wave2BatchRecordingApi target(AclApi::Instance()->GetImpl());
    target.expectedDsts = dsts;
    target.expectedSrcs = srcs;
    target.expectedSizes = sizes;
    target.expectedDestMaxs = destMaxs;
    target.expectedAttrs = &attr;
    target.expectedAttrsIndexes = attrsIndexes;
    target.expectedFailIndex = &failIndex;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ScopedAclAsyncTarget scope(&target);
    const auto batchCount = aclrtMemcpyBatchCount.load();
    const auto batchAsyncCount = aclrtMemcpyBatchAsyncCount.load();
    EXPECT_EQ(
        AclMemcpyBatch(dsts, srcs, sizes, 1U, &attr, attrsIndexes, 1U, &failIndex, "aclrtMemcpyBatch"), ACL_SUCCESS);
    EXPECT_EQ(failIndex, SIZE_MAX);
    EXPECT_EQ(target.syncCalls, 1U);
    target.nextError = RT_ERROR_DRV_NOT_SUPPORT;
    EXPECT_EQ(
        AclMemcpyBatch(dsts, srcs, sizes, 1U, &attr, attrsIndexes, 1U, &failIndex, "aclrtMemcpyBatch"),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(target.syncCalls, 2U);
    EXPECT_EQ(aclrtMemcpyBatchCount.load(), batchCount + 2);
    EXPECT_EQ(aclrtMemcpyBatchAsyncCount.load(), batchAsyncCount);

    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    failIndex = 42U;
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            dsts, destMaxs, srcs, sizes, 1U, &attr, attrsIndexes, 1U, &failIndex, &invalidStream,
            "aclrtMemcpyBatchAsync"),
        ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(failIndex, 42U);
    EXPECT_EQ(target.asyncCalls, 0U);
    EXPECT_EQ(aclrtMemcpyBatchAsyncCount.load(), batchAsyncCount);
    target.nextError = RT_ERROR_NONE;
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            dsts, destMaxs, srcs, sizes, 1U, &attr, attrsIndexes, 1U, &failIndex, stream_, "aclrtMemcpyBatchAsync"),
        ACL_SUCCESS);
    EXPECT_EQ(failIndex, SIZE_MAX);
    EXPECT_EQ(target.asyncCalls, 1U);
    target.nextError = RT_ERROR_FEATURE_NOT_SUPPORT;
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            dsts, destMaxs, srcs, sizes, 1U, &attr, attrsIndexes, 1U, &failIndex, stream_, "aclrtMemcpyBatchAsync"),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(target.asyncCalls, 2U);
    EXPECT_EQ(aclrtMemcpyBatchAsyncCount.load(), batchAsyncCount + 2);

    target.nextError = RT_ERROR_NONE;
    target.expectedFailIndex = nullptr;
    EXPECT_EQ(
        AclMemcpyBatch(dsts, srcs, sizes, 1U, &attr, attrsIndexes, 1U, nullptr, "aclrtMemcpyBatchV2"), ACL_SUCCESS);
    EXPECT_EQ(target.syncCalls, 3U);
    EXPECT_EQ(aclrtMemcpyBatchCount.load(), batchCount + 3);
    EXPECT_EQ(aclrtMemcpyBatchAsyncCount.load(), batchAsyncCount + 2);
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            dsts, destMaxs, srcs, sizes, 1U, &attr, attrsIndexes, 1U, nullptr, stream_, "aclrtMemcpyBatchAsyncV2"),
        ACL_SUCCESS);
    EXPECT_EQ(target.asyncCalls, 3U);
    EXPECT_EQ(aclrtMemcpyBatchCount.load(), batchCount + 3);
    EXPECT_EQ(aclrtMemcpyBatchAsyncCount.load(), batchAsyncCount + 3);
}

TEST_F(ApiTest, acl_wave2_batch_async_bound_subgraph_matches_rt)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    Runtime* const runtime = Runtime::Instance();
    const bool previous = runtime->GetConnectUbFlag();
    const ScopeGuard restore([runtime, previous]() { runtime->SetConnectUbFlag(previous); });
    uint32_t source = 1U;
    uint32_t dest = 0U;
    void* srcs[] = {&source};
    void* dsts[] = {&dest};
    size_t sizes[] = {sizeof(source)};
    size_t destMaxs[] = {sizeof(dest)};
    rtMemcpyBatchAttr attr = {};
    size_t index = 0U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MOCKER(IsStreamBindWithSubModel).expects(exactly(2)).will(returnValue(true));
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemcpyBatchAsync)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));
    const ut::ScopedLogLevel logLevel(1);
    const auto check = [&dsts, &destMaxs, &srcs, &sizes, &attr, &index, stream](auto& api) {
        size_t failIndex = 42U;
        ClearLastDlogRecordLine();
        EXPECT_EQ(
            api.MemcpyBatchAsync(dsts, destMaxs, srcs, sizes, 1U, &attr, &index, 1U, &failIndex, stream),
            RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(failIndex, SIZE_MAX);
        EXPECT_TRUE(DlogRecordContains("Asynchronous batch memory copy"));
        EXPECT_TRUE(DlogRecordContains("bound to a subgraph when UB is connected"));
        ClearLastDlogRecordLine();
    };
    runtime->SetConnectUbFlag(true);
    check(aclApi);
    check(rtApi);
    runtime->SetConnectUbFlag(false);
    size_t failIndex = 42U;
    EXPECT_EQ(
        rtApi.MemcpyBatchAsync(dsts, destMaxs, srcs, sizes, 1U, &attr, &index, 1U, &failIndex, stream), RT_ERROR_NONE);
    EXPECT_EQ(failIndex, SIZE_MAX);
}

TEST_F(ApiTest, rt_batch_backend_error_preserves_status_and_logs_code)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    uint32_t source = 1U;
    uint32_t dest = 0U;
    void* srcs[] = {&source};
    void* dsts[] = {&dest};
    size_t sizes[] = {sizeof(source)};
    rtMemcpyBatchAttr attr = {};
    size_t index = 0U;
    size_t failIndex = 42U;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemcpyBatch)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_DRV_INPUT))
        .then(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(rtApi.MemcpyBatch(dsts, srcs, sizes, 1U, &attr, &index, 1U, &failIndex), RT_ERROR_DRV_INPUT);
    EXPECT_TRUE(
        DlogRecordContains(RtFmtMsg("MemcpyBatch failed, retCode=%#x", static_cast<uint32_t>(RT_ERROR_DRV_INPUT))));
    ClearLastDlogRecordLine();
    EXPECT_EQ(rtApi.MemcpyBatch(dsts, srcs, sizes, 1U, &attr, &index, 1U, &failIndex), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_FALSE(DlogRecordContains("MemcpyBatch failed"));
    ClearLastDlogRecordLine();
}

TEST_F(ApiTest, acl_wave2_batch_attributes_validation_matches_rt)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t source = 1U;
    uint32_t dest = 0U;
    void* srcs[] = {&source, &source};
    void* dsts[] = {&dest, &dest};
    size_t sizes[] = {sizeof(source), sizeof(source)};
    size_t destMaxs[] = {sizeof(dest), sizeof(dest)};
    rtMemcpyBatchAttr attrs[2] = {};
    size_t attrsIndexes[2] = {};
    constexpr size_t numBatches = 2U;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemcpyBatch).expects(never());
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::MemcpyBatchAsync).expects(never());
    const auto check = [&dsts, &srcs, &sizes, &attrs, &attrsIndexes, &destMaxs](
                           auto& api, size_t numAttrs, const char* code, const char* param) {
        size_t failIndex = 42U;
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(
            api.MemcpyBatch(dsts, srcs, sizes, numBatches, attrs, attrsIndexes, numAttrs, &failIndex),
            RT_ERROR_INVALID_VALUE);
        ExpectFirstMemcpyErrorIfEnabled(code, param);
        EXPECT_EQ(failIndex, SIZE_MAX);

        failIndex = 42U;
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(
            api.MemcpyBatchAsync(
                dsts, destMaxs, srcs, sizes, numBatches, attrs, attrsIndexes, numAttrs, &failIndex, nullptr),
            RT_ERROR_INVALID_VALUE);
        ExpectFirstMemcpyErrorIfEnabled(code, param);
        EXPECT_EQ(failIndex, SIZE_MAX);
    };
    const auto expectError = [&check, &aclApi, &rtApi](
                                 size_t numAttrs, const char* code, const char* aclParam, const char* rtParam) {
        check(aclApi, numAttrs, code, aclParam);
        check(rtApi, numAttrs, code, rtParam);
    };
    expectError(3U, "EE1017", "numAttrs or numBatches", "numAttrs or count");
    attrsIndexes[0] = 1U;
    expectError(2U, "EE1003", "attrsIndexes[0]", "attrsIdxs[0]");
    attrsIndexes[0] = 0U;
    expectError(2U, "EE1017", "attrsIndexes[1] or attrsIndexes[0]", "attrsIdxs[1] or attrsIdxs[0]");
    attrsIndexes[1] = 2U;
    expectError(2U, "EE1017", "attrsIndexes[1] or numBatches", "attrsIdxs[1] or count");
}

TEST_F(ApiTest, acl_wave2_reduce_backend_errors_report_bytes_and_code)
{
    ApiImpl impl;
    ApiErrorDecorator rtApi(&impl);
    AclApiErrorDecorator aclApi(&impl);
    uint32_t source = 1U;
    uint32_t dest = 0U;
    uint32_t overflow = 0U;
    constexpr uint64_t count = sizeof(source);
    constexpr auto kind = RT_MEMCPY_SDMA_AUTOMATIC_ADD;
    constexpr auto type = RT_DATA_TYPE_INT32;
    constexpr auto aclKind = ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM;
    constexpr auto error = RT_ERROR_DRV_INPUT;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsync).expects(exactly(2)).will(returnValue(error));
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl), &Api::ReduceAsyncV2)
        .expects(exactly(3))
        .will(returnValue(error))
        .then(returnValue(error))
        .then(returnValue(RT_ERROR_NONE));
    const ut::ScopedLogLevel logLevel(1);
    const auto expectLog = [](const char* field) {
        EXPECT_TRUE(DlogRecordContains(field));
        EXPECT_TRUE(DlogRecordContains(RtFmtMsg("retCode=%#x", static_cast<uint32_t>(RT_ERROR_DRV_INPUT))));
        ClearLastDlogRecordLine();
    };
    ClearLastDlogRecordLine();
    EXPECT_EQ(aclApi.ReduceAsync(&dest, &source, count, aclKind, ACL_INT32, kind, type, nullptr), error);
    expectLog("Reduce async failed, count=4 bytes, kind=");
    EXPECT_EQ(rtApi.ReduceAsync(&dest, &source, count, kind, type, nullptr, nullptr), error);
    expectLog("Reduce async failed, count=4 bytes, kind=");
    EXPECT_EQ(aclApi.ReduceAsyncV2(&dest, &source, count, aclKind, ACL_INT32, kind, type, nullptr, &overflow), error);
    expectLog("Reduce async v2 failed, count=4 bytes, kind=");
    EXPECT_EQ(rtApi.ReduceAsyncV2(&dest, &source, count, kind, type, nullptr, &overflow), error);
    expectLog("Reduce async v2 failed, count=4 bytes, kind=");
    EXPECT_EQ(rtApi.ReduceAsyncV2(&dest, &source, count, kind, type, nullptr, &overflow), RT_ERROR_NONE);
    EXPECT_FALSE(DlogRecordContains("Reduce async v2 failed"));
    ClearLastDlogRecordLine();
}

TEST_F(ApiTest, acl_wave2_reduce_device_query_failure_matches_rt)
{
    uint32_t source = 1U;
    uint32_t dest = 0U;
    const rtReduceInfo_t info = {&dest, &source, sizeof(source), RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, {}};
    MOCKER_CPP(&DevInfoManage::GetDevProperties).expects(exactly(2)).will(returnValue(RT_ERROR_DRV_INPUT));
    const auto lastError = InnerThreadLocalContainer::PeekGlobalErr();
    EXPECT_EQ(rtsLaunchReduceAsyncTask(&info, stream_, nullptr), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(InnerThreadLocalContainer::PeekGlobalErr(), lastError);
    EXPECT_EQ(
        AclLaunchReduceAsyncTask(&info, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, stream_, nullptr),
        RT_ERROR_DRV_INPUT);
    EXPECT_EQ(InnerThreadLocalContainer::PeekGlobalErr(), lastError);
}

TEST_F(ApiTest, rt_reduce_config_reaches_regular_backend)
{
    uint32_t source = 1U;
    uint32_t dest = 0U;
    const rtReduceInfo_t info = {&dest, &source, sizeof(source), RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, {}};
    rtTaskCfgInfo_t cfg = {};
    cfg.qos = 5U;
    cfg.partId = 0xABU;
    Wave2ReduceRecordingApi target(Api::Instance());
    target.expected = info;
    target.expectedCfg = &cfg;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&target)));

    constexpr uint32_t packedConfig = 0xAB5U;
    EXPECT_EQ(
        rtReduceAsyncWithCfg(&dest, sizeof(dest), &source, info.count, info.kind, info.type, stream_, packedConfig),
        ACL_RT_SUCCESS);
    EXPECT_EQ(target.regularCalls, 1U);
    cfg.qos = 2U;
    cfg.partId = 3U;
    EXPECT_EQ(
        rtReduceAsyncWithCfgV2(&dest, sizeof(dest), &source, info.count, info.kind, info.type, stream_, &cfg),
        ACL_RT_SUCCESS);
    EXPECT_EQ(target.regularCalls, 2U);
    EXPECT_EQ(target.v2Calls, 0U);
    EXPECT_EQ(target.overflowQueries, 0U);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rt_reduce_regular_route_does_not_query_overflow)
{
    uint32_t source = 1U;
    uint32_t dest = 0U;
    const rtReduceInfo_t info = {&dest, &source, sizeof(source), RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, {}};
    DevProperties props = {};
    props.reduceOverflow = ReduceOverflowType::REDUCE_NO_OVERFLOW;
    MOCKER_CPP(&DevInfoManage::GetDevProperties)
        .expects(once())
        .with(mockcpp::any(), outBound(props))
        .will(returnValue(RT_ERROR_NONE));
    Wave2ReduceRecordingApi target(Api::Instance());
    target.expected = info;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&target)));

    EXPECT_EQ(rtsLaunchReduceAsyncTask(&info, stream_, nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(target.regularCalls, 1U);
    EXPECT_EQ(rtReduceAsync(&dest, sizeof(dest), &source, info.count, info.kind, info.type, stream_), ACL_RT_SUCCESS);
    EXPECT_EQ(target.regularCalls, 2U);
    EXPECT_EQ(target.v2Calls, 0U);
    EXPECT_EQ(target.overflowQueries, 0U);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rt_reduce_v2_distinguishes_context_and_explicit_overflow_addresses)
{
    uint32_t source = 1U;
    uint32_t dest = 0U;
    uint32_t contextOverflow = 0U;
    uint32_t explicitOverflow = 0U;
    const rtReduceInfo_t info = {&dest, &source, sizeof(source), RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, {}};
    DevProperties props = {};
    props.reduceOverflow = ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCE_V2_ID;
    MOCKER_CPP(&DevInfoManage::GetDevProperties)
        .expects(exactly(2))
        .with(mockcpp::any(), outBound(props))
        .will(returnValue(RT_ERROR_NONE));
    Wave2ReduceRecordingApi target(Api::Instance());
    target.expected = info;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    target.overflowAddr = &contextOverflow;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&target)));

    EXPECT_EQ(rtsLaunchReduceAsyncTask(&info, stream_, nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(target.overflowQueries, 1U);
    EXPECT_EQ(target.v2Calls, 1U);
    target.overflowAddr = &explicitOverflow;
    EXPECT_EQ(
        rtReduceAsyncV2(&dest, sizeof(dest), &source, info.count, info.kind, info.type, stream_, &explicitOverflow),
        ACL_RT_SUCCESS);
    EXPECT_EQ(target.overflowQueries, 1U);
    EXPECT_EQ(target.v2Calls, 2U);
    EXPECT_EQ(target.regularCalls, 0U);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rt_set_memcpy_desc_forwards_arguments_and_maps_unsupported)
{
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    alignas(64) uint8_t desc[128] = {};
    uint32_t source = 1U;
    uint32_t dest = 0U;
    Wave2SetDescRecordingApi target(Api::Instance());
    target.expectedDesc = desc;
    target.expectedSrc = &source;
    target.expectedDst = &dest;
    target.expectedCount = sizeof(source);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&target)));

    constexpr auto kind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    EXPECT_EQ(rtsSetMemcpyDesc(desc, kind, &source, &dest, sizeof(source), nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(target.calls, 1U);
    target.nextError = RT_ERROR_FEATURE_NOT_SUPPORT;
    EXPECT_EQ(rtsSetMemcpyDesc(desc, kind, &source, &dest, sizeof(source), nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(target.calls, 2U);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, acl_wave2_reduce_regular_route)
{
    uint32_t source = 1U;
    uint32_t dest = 0U;
    rtReduceInfo_t info = {};
    info.dst = &dest;
    info.src = &source;
    info.count = sizeof(source);
    info.kind = RT_MEMCPY_SDMA_AUTOMATIC_ADD;
    info.type = RT_DATA_TYPE_INT32;
    DevProperties props = {};
    props.reduceOverflow = ReduceOverflowType::REDUCE_NO_OVERFLOW;
    MOCKER_CPP(&DevInfoManage::GetDevProperties)
        .expects(once())
        .with(mockcpp::any(), outBound(props))
        .will(returnValue(RT_ERROR_NONE));
    Wave2ReduceRecordingApi target(AclApi::Instance()->GetImpl());
    target.expected = info;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ScopedAclAsyncTarget scope(&target);
    EXPECT_EQ(
        AclLaunchReduceAsyncTask(&info, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, stream_, nullptr), ACL_SUCCESS);
    EXPECT_EQ(target.regularCalls, 1U);
    EXPECT_EQ(target.v2Calls, 0U);
    EXPECT_EQ(target.overflowQueries, 0U);
}

TEST_F(ApiTest, acl_wave2_reduce_v2_overflow_query_precedes_stream_and_calls_old_backend)
{
    uint32_t source = 1U;
    uint32_t dest = 0U;
    uint32_t overflow = 0U;
    rtReduceInfo_t info = {};
    info.dst = &dest;
    info.src = &source;
    info.count = sizeof(source);
    info.kind = RT_MEMCPY_SDMA_AUTOMATIC_ADD;
    info.type = RT_DATA_TYPE_INT32;
    DevProperties props = {};
    props.reduceOverflow = ReduceOverflowType::REDUCE_OVERFLOW_TS_VERSION_REDUCE_V2_ID;
    MOCKER_CPP(&DevInfoManage::GetDevProperties)
        .stubs()
        .with(mockcpp::any(), outBound(props))
        .will(returnValue(RT_ERROR_NONE));
    Wave2ReduceRecordingApi target(AclApi::Instance()->GetImpl());
    target.expected = info;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    target.overflowAddr = &overflow;
    ScopedAclAsyncTarget scope(&target);

    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    EXPECT_EQ(
        AclLaunchReduceAsyncTask(&info, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, &invalidStream, nullptr),
        ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(target.overflowQueries, 1U);
    EXPECT_EQ(target.v2Calls, 0U);
    EXPECT_EQ(
        AclLaunchReduceAsyncTask(&info, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_INT32, stream_, nullptr), ACL_SUCCESS);
    EXPECT_EQ(target.regularCalls, 0U);
    EXPECT_EQ(target.v2Calls, 1U);
    EXPECT_EQ(target.overflowQueries, 2U);
}

TEST_F(ApiTest, acl_wave2_set_desc_feature_precedes_other_validation)
{
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(false));
    EXPECT_EQ(
        AclSetMemcpyDesc(nullptr, ACL_MEMCPY_HOST_TO_HOST, RT_MEMCPY_KIND_HOST_TO_HOST, nullptr, nullptr, 0U, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_wave2_set_desc_queries_three_addresses_and_routes_once)
{
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
    alignas(64) uint8_t desc[128] = {};
    uint32_t source = 1U;
    uint32_t dest = 0U;
    rtPtrAttributes_t attr = {};
    attr.location.type = RT_MEMORY_LOC_DEVICE;
    attr.location.id = 0U;
    MOCKER(GetPtrAttributes)
        .expects(exactly(3))
        .with(eq(static_cast<const void*>(desc)), outBoundP(&attr, sizeof(attr)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(GetPtrAttributes)
        .expects(exactly(3))
        .with(eq(static_cast<const void*>(&dest)), outBoundP(&attr, sizeof(attr)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(GetPtrAttributes)
        .expects(exactly(3))
        .with(eq(static_cast<const void*>(&source)), outBoundP(&attr, sizeof(attr)))
        .will(returnValue(RT_ERROR_NONE));
    Wave2SetDescRecordingApi target(AclApi::Instance()->GetImpl());
    target.expectedDesc = desc;
    target.expectedSrc = &source;
    target.expectedDst = &dest;
    target.expectedCount = sizeof(source);
    ScopedAclAsyncTarget scope(&target);
    EXPECT_EQ(
        AclSetMemcpyDesc(
            desc, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, &source, &dest,
            sizeof(source), nullptr),
        ACL_SUCCESS);
    EXPECT_EQ(target.calls, 1U);

    ApiErrorDecorator rtApi(&target);
    EXPECT_EQ(
        rtApi.SetMemcpyDesc(desc, &source, &dest, sizeof(source), RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        RT_ERROR_NONE);
    EXPECT_EQ(target.calls, 2U);

    target.nextError = RT_ERROR_DRV_INPUT;
    AclApiErrorDecorator decorator(&target);
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    constexpr auto kind = RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE;
    const rtError_t error =
        decorator.SetMemcpyDesc(desc, &source, &dest, sizeof(source), ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, kind, nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    EXPECT_EQ(target.calls, 3U);
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("Failed to set memcpy desc, retCode=%#x.", static_cast<uint32_t>(error))));
    ClearLastDlogRecordLine();
}

namespace {
class Wave2FillRecordingApi final : public ApiDecorator {
public:
    explicit Wave2FillRecordingApi(Api* impl) : ApiDecorator(impl) {}
    rtError_t MemsetAsync(void* ptr, uint64_t max, uint32_t value, uint64_t count, Stream* stream) override
    {
        ++memsetCalls;
        EXPECT_EQ(ptr, expectedPtr);
        EXPECT_EQ(max, expectedSize);
        EXPECT_EQ(value, UINT32_MAX);
        EXPECT_EQ(count, expectedSize);
        EXPECT_EQ(stream, expectedStream);
        return nextError;
    }
    rtError_t PtrGetAttributes(const void* ptr, rtPtrAttributes_t* attrs) override
    {
        ++attributeCalls;
        EXPECT_EQ(ptr, expectedPtr);
        if (nextError == RT_ERROR_NONE) {
            attrs->location.type = RT_MEMORY_LOC_DEVICE;
            attrs->location.id = 3U;
        }
        return nextError;
    }
    rtError_t MemsetD32(void* ptr, uint64_t max, uint32_t value, uint64_t count) override
    {
        ++d32Calls;
        ExpectD32(ptr, max, value, count);
        return nextError;
    }
    rtError_t MemsetD32Async(void* ptr, uint64_t max, uint32_t value, uint64_t count, Stream* stream) override
    {
        ++d32AsyncCalls;
        ExpectD32(ptr, max, value, count);
        EXPECT_EQ(stream, expectedStream);
        return nextError;
    }
    void ExpectD32(const void* ptr, uint64_t max, uint32_t value, uint64_t count) const
    {
        EXPECT_EQ(ptr, expectedPtr);
        EXPECT_EQ(max, expectedSize);
        EXPECT_EQ(value, 0xAABBCCDDU);
        EXPECT_EQ(count, 1U);
    }
    void* expectedPtr = nullptr;
    uint64_t expectedSize = sizeof(uint32_t);
    Stream* expectedStream = nullptr;
    rtError_t nextError = RT_ERROR_NONE;
    uint32_t memsetCalls = 0U;
    uint32_t attributeCalls = 0U;
    uint32_t d32Calls = 0U;
    uint32_t d32AsyncCalls = 0U;
};
} // namespace

TEST_F(ApiTest, acl_wave2_memset_and_pointer_dispatch_success_and_error_mapping)
{
    uint32_t dest = 0U;
    Wave2FillRecordingApi target(AclApi::Instance()->GetImpl());
    target.expectedPtr = &dest;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ScopedAclAsyncTarget scope(&target);
    EXPECT_EQ(AclMemsetAsync(&dest, sizeof(dest), -1, sizeof(dest), stream_), ACL_SUCCESS);
    target.nextError = RT_ERROR_FEATURE_NOT_SUPPORT;
    EXPECT_EQ(AclMemsetAsync(&dest, sizeof(dest), -1, sizeof(dest), stream_), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    target.nextError = RT_ERROR_INVALID_VALUE;
    target.expectedStream = nullptr;
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(AclMemsetAsync(&dest, sizeof(dest), -1, sizeof(dest), nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(DlogRecordContains("AclMemsetAsync execution failed."));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("Memset async failed, devPtr=%p", static_cast<void*>(&dest))));
    EXPECT_TRUE(DlogRecordContains("maxCount=4 bytes, value=-1, count=4 bytes"));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("stream=%p", static_cast<void*>(target.expectedStream))));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("retCode=%#x", static_cast<uint32_t>(RT_ERROR_INVALID_VALUE))));
    EXPECT_EQ(target.memsetCalls, 3U);
    ClearLastDlogRecordLine();

    aclrtPtrAttributes attrs = {};
    target.nextError = RT_ERROR_NONE;
    EXPECT_EQ(AclPointerGetAttributes(&dest, &attrs), ACL_SUCCESS);
    EXPECT_EQ(attrs.location.type, ACL_MEM_LOCATION_TYPE_DEVICE);
    EXPECT_EQ(attrs.location.id, 3U);
    target.nextError = RT_ERROR_INVALID_VALUE;
    attrs.location.id = 42U;
    EXPECT_EQ(AclPointerGetAttributes(&dest, &attrs), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(attrs.location.id, 42U);
    EXPECT_EQ(target.attributeCalls, 2U);
}

TEST_F(ApiTest, acl_wave2_memset_d32_forwards_and_maps_execution_results)
{
    uint32_t dest = 0U;
    Wave2FillRecordingApi target(AclApi::Instance()->GetImpl());
    target.expectedPtr = &dest;
    target.expectedStream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ScopedAclAsyncTarget scope(&target);
    EXPECT_EQ(AclMemsetD32(&dest, sizeof(dest), 0xAABBCCDDU, 1U), ACL_SUCCESS);
    target.nextError = RT_ERROR_INVALID_VALUE;
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(AclMemsetD32(&dest, sizeof(dest), 0xAABBCCDDU, 1U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(DlogRecordContains("AclMemsetD32 execution failed."));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("MemsetD32 sync failed, ptr=%p", static_cast<void*>(&dest))));
    EXPECT_TRUE(DlogRecordContains("memSize=4 bytes, value=0xaabbccdd, N=1,"));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("retCode=%#x", static_cast<uint32_t>(RT_ERROR_INVALID_VALUE))));
    ClearLastDlogRecordLine();
    EXPECT_EQ(target.d32Calls, 2U);
    const auto asyncCount = aclrtMemsetD32AsyncCount.load();
    const auto asyncTime = aclrtMemsetD32AsyncTime.load();
    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    EXPECT_EQ(AclMemsetD32Async(&dest, sizeof(dest), 0xAABBCCDDU, 1U, &invalidStream), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(target.d32AsyncCalls, 0U);
    EXPECT_EQ(aclrtMemsetD32AsyncCount.load(), asyncCount);
    EXPECT_EQ(aclrtMemsetD32AsyncTime.load(), asyncTime);
    target.nextError = RT_ERROR_NONE;
    EXPECT_EQ(AclMemsetD32Async(&dest, sizeof(dest), 0xAABBCCDDU, 1U, stream_), ACL_SUCCESS);
    EXPECT_EQ(aclrtMemsetD32AsyncCount.load(), asyncCount + 1);
    target.nextError = RT_ERROR_FEATURE_NOT_SUPPORT;
    ClearLastDlogRecordLine();
    EXPECT_EQ(AclMemsetD32Async(&dest, sizeof(dest), 0xAABBCCDDU, 1U, stream_), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("MemsetD32 async failed, ptr=%p", static_cast<void*>(&dest))));
    EXPECT_TRUE(DlogRecordContains("memSize=4 bytes, value=0xaabbccdd, N=1,"));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("stream=%p", static_cast<void*>(target.expectedStream))));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg("retCode=%#x", static_cast<uint32_t>(RT_ERROR_FEATURE_NOT_SUPPORT))));
    ClearLastDlogRecordLine();
    EXPECT_EQ(aclrtMemsetD32AsyncCount.load(), asyncCount + 2);
    target.nextError = RT_ERROR_INVALID_VALUE;
    target.expectedStream = nullptr;
    EXPECT_EQ(AclMemsetD32Async(&dest, sizeof(dest), 0xAABBCCDDU, 1U, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(target.d32AsyncCalls, 3U);
}

TEST_F(ApiTest, acl_wave2_batch_dispatch_checks_sizes_and_count)
{
    size_t sizes[] = {1U};
    size_t failIndex = 42U;
    EXPECT_EQ(
        AclMemcpyBatch(nullptr, nullptr, sizes, 0U, nullptr, nullptr, 0U, &failIndex, "aclrtMemcpyBatch"),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            nullptr, nullptr, nullptr, nullptr, 1U, nullptr, nullptr, 0U, &failIndex, nullptr, "aclrtMemcpyBatchAsync"),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        AclMemcpyBatchAsync(
            nullptr, nullptr, nullptr, sizes, 0U, nullptr, nullptr, 0U, &failIndex, nullptr, "aclrtMemcpyBatchAsync"),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(failIndex, 42U);
}

TEST_F(ApiTest, acl_wave2_reduce_dispatch_checks_reserved_param_and_info)
{
    rtReduceInfo_t info = {};
    uint32_t reserved = 0;
    EXPECT_EQ(
        AclLaunchReduceAsyncTask(&info, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_FLOAT, stream_, &reserved),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        AclLaunchReduceAsyncTask(nullptr, ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, ACL_FLOAT, stream_, nullptr),
        ACL_ERROR_RT_PARAM_INVALID);
}

#if RUNTIME_ENABLE_ENUM_LOG_NAMES
TEST_F(ApiTest, acl_wave2_reduce_enum_names_match_public_values)
{
    EXPECT_STREQ(AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM), "RT_MEMCPY_SDMA_AUTOMATIC_SUM");
    EXPECT_STREQ(AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_MAX), "RT_MEMCPY_SDMA_AUTOMATIC_MAX");
    EXPECT_STREQ(AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_MIN), "RT_MEMCPY_SDMA_AUTOMATIC_MIN");
    EXPECT_STREQ(AclApiReduceKindToString(ACL_RT_MEMCPY_SDMA_AUTOMATIC_EQUAL), "RT_MEMCPY_SDMA_AUTOMATIC_EQUAL");
    EXPECT_STREQ(AclApiReduceKindToString(static_cast<aclrtReduceKind>(0)), "UNKNOWN");
    EXPECT_STREQ(AclApiDataTypeToString(ACL_BF16), "BF16");
    EXPECT_STREQ(AclApiDataTypeToString(ACL_INT16), "INT16");
    EXPECT_STREQ(AclApiDataTypeToString(ACL_INT4), "INT4");
    EXPECT_STREQ(AclApiDataTypeToString(static_cast<aclDataType>(5)), "UNKNOWN");
}
#endif
