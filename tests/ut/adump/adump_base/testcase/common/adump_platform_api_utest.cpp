/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include "adump_platform_api.h"
#include "adump_platform_manager.h"
#include "platform_info_stub.h"

using namespace Adx;

class AdumpPlatformApiUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        ResetStubPlatformInfo();
        ResetAllPlatformManagers();
    }
    virtual void TearDown()
    {
        ResetStubPlatformInfo();
        ResetAllPlatformManagers();
    }
};

namespace {
constexpr uint64_t L0A_SIZE = 100;
constexpr uint64_t L0B_SIZE = 200;
constexpr uint64_t L0C_SIZE = 300;
constexpr uint64_t L1_SIZE = 400;
constexpr uint64_t UB_SIZE = 500;

void InitSentinelBuffer(BufferSize& buffer)
{
    buffer.l0aSize = 0x1111U;
    buffer.l0bSize = 0x2222U;
    buffer.l0cSize = 0x3333U;
    buffer.l1Size = 0x4444U;
    buffer.ubSize = 0x5555U;
}

void ExpectSentinelBuffer(const BufferSize& buffer)
{
    EXPECT_EQ(buffer.l0aSize, 0x1111U);
    EXPECT_EQ(buffer.l0bSize, 0x2222U);
    EXPECT_EQ(buffer.l0cSize, 0x3333U);
    EXPECT_EQ(buffer.l1Size, 0x4444U);
    EXPECT_EQ(buffer.ubSize, 0x5555U);
}
} // namespace

TEST_F(AdumpPlatformApiUtest, Test_GetUBSizeAndCoreNumAndAicoreSizeInfo)
{
    PlatformData data{0, 0, 0};
    BufferSize buffer{0, 0, 0, 0, 0};
    // V4 平台在 adump_base 中已注册，IsUbFromAiCore=true 取 ai_core_spec.ub_size
    EXPECT_EQ(AdumpPlatformApi::GetUBSizeAndCoreNum("", PlatformType::CHIP_CLOUD_V4, data), true);
    EXPECT_EQ(data.ubSize, UB_SIZE);
    EXPECT_EQ(data.aiCoreCnt, 8U);
    EXPECT_EQ(data.vectCoreCnt, 7U);
    EXPECT_EQ(AdumpPlatformApi::GetAicoreSizeInfo("", buffer), true);
    EXPECT_EQ(buffer.l0aSize, L0A_SIZE);
    EXPECT_EQ(buffer.l0bSize, L0B_SIZE);
    EXPECT_EQ(buffer.l0cSize, L0C_SIZE);
    EXPECT_EQ(buffer.l1Size, L1_SIZE);
    EXPECT_EQ(buffer.ubSize, UB_SIZE);
}

TEST_F(AdumpPlatformApiUtest, Test_GetUBSizeAndCoreNumUnregisteredPlatformFailed)
{
    PlatformData data{0, 0, 0};
    EXPECT_FALSE(AdumpPlatformApi::GetUBSizeAndCoreNum("", static_cast<PlatformType>(255U), data));
}

TEST_F(AdumpPlatformApiUtest, Test_GetAicoreSizeInfoReturnsValuesFromPlatformInfo)
{
    SetStubPlatformInfoAicoreSize(1024U, 2048U, 4096U, 8192U, 16384U);
    BufferSize buffer{0, 0, 0, 0, 0};
    EXPECT_EQ(AdumpPlatformApi::GetAicoreSizeInfo("TestSoc", buffer), true);
    EXPECT_EQ(buffer.l0aSize, 1024U);
    EXPECT_EQ(buffer.l0bSize, 2048U);
    EXPECT_EQ(buffer.l0cSize, 4096U);
    EXPECT_EQ(buffer.l1Size, 8192U);
    EXPECT_EQ(buffer.ubSize, 16384U);
}

TEST_F(AdumpPlatformApiUtest, Test_GetAicoreSizeInfoInitPlatformInfoFailed)
{
    SetStubPlatformInfoInitRet(1U);
    BufferSize buffer{};
    InitSentinelBuffer(buffer);

    testing::internal::CaptureStdout();
    const bool ret = AdumpPlatformApi::GetAicoreSizeInfo("TestSoc", buffer);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_FALSE(ret);
    ExpectSentinelBuffer(buffer);
    EXPECT_NE(output.find("WARING"), std::string::npos);
    EXPECT_NE(output.find("Init platform info failed"), std::string::npos);
    EXPECT_NE(output.find("TestSoc"), std::string::npos);
    EXPECT_NE(output.find("ret: 1"), std::string::npos);
}

TEST_F(AdumpPlatformApiUtest, Test_GetAicoreSizeInfoGetPlatformInfoFailed)
{
    SetStubPlatformInfoRet(2U);
    BufferSize buffer{};
    InitSentinelBuffer(buffer);

    testing::internal::CaptureStdout();
    const bool ret = AdumpPlatformApi::GetAicoreSizeInfo("TestSoc", buffer);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_FALSE(ret);
    ExpectSentinelBuffer(buffer);
    EXPECT_NE(output.find("WARING"), std::string::npos);
    EXPECT_NE(output.find("Failed to get platform info"), std::string::npos);
    EXPECT_NE(output.find("TestSoc"), std::string::npos);
    EXPECT_NE(output.find("ret: 2"), std::string::npos);
}

TEST_F(AdumpPlatformApiUtest, Test_GetAicoreSizeInfoZeroSizePassthrough)
{
    const uint64_t defaultSizes[5] = {L0A_SIZE, L0B_SIZE, L0C_SIZE, L1_SIZE, UB_SIZE};
    for (uint32_t i = 0U; i < 5U; ++i) {
        uint64_t sizes[5] = {defaultSizes[0], defaultSizes[1], defaultSizes[2], defaultSizes[3], defaultSizes[4]};
        sizes[i] = 0U;
        SetStubPlatformInfoAicoreSize(sizes[0], sizes[1], sizes[2], sizes[3], sizes[4]);
        BufferSize buffer{};
        InitSentinelBuffer(buffer);

        EXPECT_TRUE(AdumpPlatformApi::GetAicoreSizeInfo("TestSoc", buffer));
        EXPECT_EQ(buffer.l0aSize, sizes[0]);
        EXPECT_EQ(buffer.l0bSize, sizes[1]);
        EXPECT_EQ(buffer.l0cSize, sizes[2]);
        EXPECT_EQ(buffer.l1Size, sizes[3]);
        EXPECT_EQ(buffer.ubSize, sizes[4]);
    }
}
