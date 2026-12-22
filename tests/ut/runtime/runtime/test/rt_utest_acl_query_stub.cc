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
#include "base.hpp"
#include "gtest/gtest.h"
#include "runtime/dev.h"
#include "runtime/stream.h"
#include "runtime/rts/rts_device.h"
#include "runtime/rts/rts_event.h"
#include "runtime/rts/rts_stream.h"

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

TEST(AclQueryStubTest, DecoratorPreservesOutputsWithoutBackend)
{
    cce::runtime::AclApiErrorDecorator decorator(nullptr);
    cce::runtime::AclApi* const api = &decorator;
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
