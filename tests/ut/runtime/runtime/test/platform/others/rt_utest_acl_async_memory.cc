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
#include "acl/acl_api_error.hpp"
#include "acl_rt_memory_dispatch.h"
#include "capture_model_utils.hpp"
#include "memcpy_c.hpp"

namespace cce::runtime {
TIMESTAMP_EXTERN(aclrtMemcpyAsync);
TIMESTAMP_EXTERN(aclrtMemcpyAsyncWithCondition);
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
    EXPECT_EQ(
        AclApi::Instance()->MemcpyAsyncWithDesc(
            desc, nullptr, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE),
        RT_ERROR_INVALID_VALUE);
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
    MOCKER_CPP_VIRTUAL(target, &Api::MemcpyAsyncPtr)
        .expects(once())
        .with(eq<void*>(desc), eq(maxSize), eq(maxSize), eq(rt_ut::UnwrapOrNull<Stream>(stream_)))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        AclMemcpyAsyncWithDesc(desc, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, stream_),
        ACL_SUCCESS);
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
