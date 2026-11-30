/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <cstdlib>

#include "rt_utest_api.hpp"

namespace {
void CheckAvailableStreamNum()
{
    ASSERT_EQ(rtSetSocVersion("Ascend910A"), RT_ERROR_NONE);
    Runtime* const runtime = Runtime::Instance();
    runtime->SetIsUserSetSocVersion(false);
    runtime->SetDisableThread(true);
    runtime->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    RawDevice mockDevice(0U);
    MOCKER_CPP_VIRTUAL(&mockDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
    ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);
    (void)rtSetTSDevice(1);

    rtError_t error;
    uint32_t avaliStrCount;

    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    const rtChipType_t type = runtime->GetChipType();
    runtime->SetChipType(CHIP_MINI);
    GlobalContainer::SetRtChipType(CHIP_MINI);
    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    uint32_t avaliEventCount;
    error = rtGetAvailEventNum(&avaliEventCount);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    runtime->SetChipType(type);
    GlobalContainer::SetRtChipType(type);

    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    GlobalContainer::SetRtChipType(type);

    error = rtGetAvailStreamNum(RT_HUGE_STREAM, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetAvailStreamNum(RT_HUGE_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    GlobalContainer::SetRtChipType(type);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halResourceInfoQuery).stubs().will(returnValue(code));
    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtGetAvailStreamNum(RT_NORMAL_STREAM, &avaliStrCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    GlobalContainer::SetRtChipType(type);
}
} // namespace

TEST(ApiStreamTest, rtGetAvailStreamNum)
{
    const std::string originalStyle = GTEST_FLAG_GET(death_test_style);
    const ScopeGuard restoreStyle([&]() { GTEST_FLAG_SET(death_test_style, originalStyle); });
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    // The no-thread queue path must not change the mode of a live engine from an earlier test.
    EXPECT_EXIT(
        {
            CheckAvailableStreamNum();
            GlobalMockObject::verify();
            std::_Exit(HasFailure() ? 1 : 0);
        },
        ExitedWithCode(0), "");
}
