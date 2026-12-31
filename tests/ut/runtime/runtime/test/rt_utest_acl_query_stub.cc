/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl/acl_api_error.hpp"
#include "acl_rt_device_dispatch.h"
#include "api_error.hpp"
#include "api_impl.hpp"
#include "base.hpp"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "runtime/dev.h"
#include "runtime/event.h"
#include "runtime/stream.h"
#include "runtime/rts/rts_device.h"
#include "runtime/rts/rts_event.h"
#include "runtime/rts/rts_stream.h"

using cce::runtime::Api;
using cce::runtime::RT_ERROR_FEATURE_NOT_SUPPORT;

TEST(RtQueryStubTest, FrontendsPreserveOutputsWithoutRuntime)
{
    uint32_t eventCount = 123U;
    uint32_t streamCount = 456U;
    int32_t leastPriority = -1;
    int32_t greatestPriority = -2;

    EXPECT_EQ(rtGetAvailEventNum(&eventCount), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsEventGetAvailNum(&eventCount), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsStreamGetAvailableNum(&streamCount), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceGetStreamPriorityRange(&leastPriority, &greatestPriority), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsDeviceGetStreamPriorityRange(&leastPriority, &greatestPriority), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(eventCount, 123U);
    EXPECT_EQ(streamCount, 456U);
    EXPECT_EQ(leastPriority, -1);
    EXPECT_EQ(greatestPriority, -2);
    EXPECT_EQ(rtGetAvailEventNum(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsEventGetAvailNum(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsStreamGetAvailableNum(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceGetStreamPriorityRange(nullptr, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsDeviceGetStreamPriorityRange(nullptr, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST(RtQueryStubTest, DecoratorPreservesOutputsWithoutBackend)
{
    cce::runtime::ApiErrorDecorator decorator(nullptr);
    cce::runtime::Api* const api = &decorator;
    uint32_t eventCount = 123U;
    uint32_t streamCount = 456U;
    int32_t leastPriority = -1;
    int32_t greatestPriority = -2;

    EXPECT_EQ(api->GetAvailEventNum(&eventCount), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api->GetFreeStreamNum(&streamCount), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api->DeviceGetStreamPriorityRange(&leastPriority, &greatestPriority), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(eventCount, 123U);
    EXPECT_EQ(streamCount, 456U);
    EXPECT_EQ(leastPriority, -1);
    EXPECT_EQ(greatestPriority, -2);
    EXPECT_EQ(api->GetAvailEventNum(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api->GetFreeStreamNum(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api->DeviceGetStreamPriorityRange(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST(AclQueryTest, ResourceCountsReachBackendDespiteRtStubs)
{
    cce::runtime::ApiImpl backend;
    Api* const target = &backend;
    cce::runtime::AclApiErrorDecorator api(target);
    uint32_t expectedEvents = 123U;
    uint32_t expectedStreams = 456U;
    uint32_t eventCount = 0U;
    uint32_t streamCount = 0U;

    MOCKER_CPP_VIRTUAL(target, &Api::GetAvailEventNum)
        .expects(once())
        .with(outBoundP(&expectedEvents, sizeof(expectedEvents)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::GetFreeStreamNum)
        .expects(once())
        .with(outBoundP(&expectedStreams, sizeof(expectedStreams)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(api.GetAvailEventNum(&eventCount), RT_ERROR_NONE);
    EXPECT_EQ(api.GetFreeStreamNum(&streamCount), RT_ERROR_NONE);
    EXPECT_EQ(eventCount, expectedEvents);
    EXPECT_EQ(streamCount, expectedStreams);
    GlobalMockObject::verify();
}

TEST(AclQueryTest, ResourceCountsValidateOutputsAndPropagateBackendErrors)
{
    cce::runtime::ApiImpl backend;
    Api* const target = &backend;
    cce::runtime::AclApiErrorDecorator api(target);
    uint32_t eventCount = 0U;
    uint32_t streamCount = 0U;

    MOCKER_CPP_VIRTUAL(target, &Api::GetAvailEventNum)
        .expects(once())
        .with(eq(&eventCount))
        .will(returnValue(cce::runtime::RT_ERROR_CONTEXT_NULL));
    MOCKER_CPP_VIRTUAL(target, &Api::GetFreeStreamNum)
        .expects(once())
        .with(eq(&streamCount))
        .will(returnValue(cce::runtime::RT_ERROR_CONTEXT_NULL));

    EXPECT_EQ(api.GetAvailEventNum(nullptr), cce::runtime::RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.GetFreeStreamNum(nullptr), cce::runtime::RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.GetAvailEventNum(&eventCount), cce::runtime::RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(api.GetFreeStreamNum(&streamCount), cce::runtime::RT_ERROR_CONTEXT_NULL);
    GlobalMockObject::verify();
}

TEST(AclQueryTest, StreamPriorityRangeAllowsOptionalOutputs)
{
    cce::runtime::ApiImpl backend;
    cce::runtime::AclApiErrorDecorator api(&backend);
    int32_t leastPriority = -1;
    int32_t greatestPriority = -1;

    EXPECT_EQ(api.DeviceGetStreamPriorityRange(&leastPriority, &greatestPriority), RT_ERROR_NONE);
    EXPECT_EQ(leastPriority, cce::runtime::RT_STREAM_LEAST_PRIORITY);
    EXPECT_EQ(greatestPriority, cce::runtime::RT_STREAM_GREATEST_PRIORITY);

    leastPriority = -1;
    greatestPriority = -1;
    EXPECT_EQ(api.DeviceGetStreamPriorityRange(&leastPriority, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(leastPriority, cce::runtime::RT_STREAM_LEAST_PRIORITY);
    EXPECT_EQ(api.DeviceGetStreamPriorityRange(nullptr, &greatestPriority), RT_ERROR_NONE);
    EXPECT_EQ(greatestPriority, cce::runtime::RT_STREAM_GREATEST_PRIORITY);
    EXPECT_EQ(api.DeviceGetStreamPriorityRange(nullptr, nullptr), RT_ERROR_NONE);
}

TEST(AclRemainingStubTest, Batch01DeviceConfiguration)
{
    cce::runtime::AclApiErrorDecorator decorator(nullptr);
    uint32_t value = 271U;
    rtDeviceSuspendConfig config{};
    config.taskInterval = 19U;
    EXPECT_EQ(
        decorator.DeviceGetLimit(ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, &value),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        decorator.DeviceSetLimit(0, ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 1U),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.DeviceGetSuspendConfig(0, &config), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        decorator.DeviceSetSuspendConfig(0, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, &config), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(value, 271U);
    EXPECT_EQ(config.taskInterval, 19U);
    EXPECT_EQ(rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &value), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceGetSuspendConfig(0, &config), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceSetSuspendConfig(0, &config), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(value, 271U);
    EXPECT_EQ(config.taskInterval, 19U);
}

TEST(AclRemainingStubTest, Batch02DeviceExecution)
{
    cce::runtime::AclApiErrorDecorator decorator(nullptr);
    EXPECT_EQ(decorator.DeviceL2CacheFlush(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.DeviceResumeExecution(0, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.DeviceSuspendExecution(0, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.DeviceTaskAbort(0, 1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceResumeExecution(0, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceSuspendExecution(0, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDeviceTaskAbort(0, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST(AclDeviceDispatchStubTest, ConfigurationPreservesOutputsWithoutRuntime)
{
    uint32_t value = 271U;
    rtDeviceSuspendConfig config{};
    config.taskInterval = 19U;

    EXPECT_EQ(
        cce::runtime::AclDeviceGetLimit(ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, &value),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        cce::runtime::AclDeviceSetLimit(-1, ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 1U),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclDeviceGetSuspendConfig(-1, &config), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        cce::runtime::AclDeviceSetSuspendConfig(-1, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, &config),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(value, 271U);
    EXPECT_EQ(config.taskInterval, 19U);
    EXPECT_EQ(
        cce::runtime::AclDeviceGetLimit(ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclDeviceGetSuspendConfig(-1, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        cce::runtime::AclDeviceSetSuspendConfig(-1, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST(AclDeviceDispatchStubTest, ExecutionDoesNotAccessRuntime)
{
    uint32_t reserved = 123U;
    EXPECT_EQ(cce::runtime::AclDeviceL2CacheFlush(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclDeviceL2CacheFlush(&reserved), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclDeviceResumeExecution(-1, UINT32_MAX), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclDeviceSuspendExecution(-1, UINT32_MAX), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclDeviceTaskAbort(-1, UINT32_MAX), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(reserved, 123U);
}

TEST(RtRemainingStubTest, DeviceLimitDecoratorsPreserveOutputWithoutBackend)
{
    cce::runtime::ApiErrorDecorator decorator(nullptr);
    uint32_t value = 271U;
    EXPECT_EQ(decorator.DeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &value), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.DeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.DeviceSetLimit(-1, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(value, 271U);
}

TEST(RtRemainingStubTest, EventFrontendsPreserveOutputsWithoutRuntime)
{
    uint32_t token = 123U;
    rtEvent_t event = &token;
    float elapsed = 7.5F;
    uint64_t timestamp = 456U;
    EXPECT_EQ(rtEventCreate(&event), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtEventCreateWithFlag(&event, UINT32_MAX), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtEventCreateExWithFlag(&event, UINT32_MAX), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsEventCreate(&event, UINT64_MAX), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsEventCreateEx(&event, UINT64_MAX), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(event, &token);
    EXPECT_EQ(rtEventCreate(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtEventDestroy(event), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsEventDestroy(event), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtEventElapsedTime(&elapsed, event, event), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsEventElapsedTime(&elapsed, event, event), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtEventGetTimeStamp(&timestamp, event), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsEventGetTimeStamp(&timestamp, event), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_FLOAT_EQ(elapsed, 7.5F);
    EXPECT_EQ(timestamp, 456U);
    EXPECT_EQ(token, 123U);
}

TEST(RtRemainingStubTest, EventDecoratorsDoNotAccessBackend)
{
    cce::runtime::ApiErrorDecorator decorator(nullptr);
    uint32_t token = 123U;
    auto* const sentinel = reinterpret_cast<cce::runtime::Event*>(&token);
    auto* event = sentinel;
    EXPECT_EQ(decorator.EventCreate(&event, UINT64_MAX), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.EventCreateEx(&event, UINT64_MAX), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(decorator.EventDestroy(event), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(event, sentinel);
    EXPECT_EQ(token, 123U);
}
