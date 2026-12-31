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
#include "api_error.hpp"
#include "api_impl.hpp"
#include "base.hpp"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "runtime/dev.h"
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
