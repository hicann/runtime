/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include "mockcpp/mockcpp.hpp"
#include "dump_tensor.h"
#include "dump_datatype.h"
#include <vector>

using namespace Adx;

class GetIrDataTypeUtest : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(GetIrDataTypeUtest, Test_GetIrDataType)
{
    const std::map<GeDataType, ProtoDataType> dtMapping = {
        {GeDataType::DT_COMPLEX32, ProtoDataType::DT_COMPLEX32},
        {GeDataType::DT_HIFLOAT8, ProtoDataType::DT_HIFLOAT8},
        {GeDataType::DT_FLOAT8_E5M2, ProtoDataType::DT_FLOAT8_E5M2},
        {GeDataType::DT_FLOAT8_E4M3FN, ProtoDataType::DT_FLOAT8_E4M3FN},
        {GeDataType::DT_FLOAT8_E8M0, ProtoDataType::DT_FLOAT8_E8M0},
        {GeDataType::DT_FLOAT6_E3M2, ProtoDataType::DT_FLOAT6_E3M2},
        {GeDataType::DT_FLOAT6_E2M3, ProtoDataType::DT_FLOAT6_E2M3},
        {GeDataType::DT_FLOAT4_E2M1, ProtoDataType::DT_FLOAT4_E2M1},
        {GeDataType::DT_FLOAT4_E1M2, ProtoDataType::DT_FLOAT4_E1M2}};
    for (const auto& pair : dtMapping) {
        EXPECT_EQ(DumpDataType::GetIrDataType(pair.first), static_cast<int32_t>(pair.second));
    }
}

TEST_F(GetIrDataTypeUtest, Test_GetIrDataType_Unknown)
{
    // An unknown GeDataType value should return DT_UNDEFINED
    int32_t ret = DumpDataType::GetIrDataType(static_cast<GeDataType>(9999));
    EXPECT_EQ(ret, static_cast<int32_t>(ProtoDataType::DT_UNDEFINED));
}

TEST_F(GetIrDataTypeUtest, Test_GetIrDataType_Common)
{
    // Common types that are in the map
    EXPECT_NE(DumpDataType::GetIrDataType(GeDataType::DT_FLOAT), static_cast<int32_t>(ProtoDataType::DT_UNDEFINED));
    EXPECT_NE(DumpDataType::GetIrDataType(GeDataType::DT_INT32), static_cast<int32_t>(ProtoDataType::DT_UNDEFINED));
}

TEST_F(GetIrDataTypeUtest, Test_FormatToSerialString_Known)
{
    // FORMAT_ND = 2, FORMAT_NCHW = 0 (common formats that should be in the map)
    // Just call with any format value; a known one returns a non-"RESERVED" string
    std::string s = DumpDataType::FormatToSerialString(0); // FORMAT_NCHW
    EXPECT_NE(s, "");                                      // should have some result
}

TEST_F(GetIrDataTypeUtest, Test_FormatToSerialString_Unknown)
{
    // FormatToSerialString masks with 0xFF, so use a large value
    // Result depends on whether the masked byte is in the format map
    std::string s = DumpDataType::FormatToSerialString(9999);
    EXPECT_FALSE(s.empty()); // Should return some string (known format or "RESERVED")
}

TEST_F(GetIrDataTypeUtest, Test_FormatToSerialString_WithSubFormat)
{
    // format with sub-format bits set: bits 8-23 contain sub-format value
    // Format = 0 (NCHW) + sub-format in upper bits = (1 << 8) | 0
    int32_t formatWithSub = (1 << 8) | 0; // FORMAT_NCHW + sub=1
    std::string s = DumpDataType::FormatToSerialString(formatWithSub);
    // Should contain ":" for sub-format
    EXPECT_NE(s.find(":"), std::string::npos);
}

TEST_F(GetIrDataTypeUtest, Test_DataTypeToSerialString_Known)
{
    // DT_FLOAT = 0 should be in map
    std::string s = DumpDataType::DataTypeToSerialString(0);
    EXPECT_NE(s, "");
    EXPECT_NE(s, "UNDEFINED");
}

TEST_F(GetIrDataTypeUtest, Test_DataTypeToSerialString_Unknown)
{
    // Unknown datatype -> "UNDEFINED"
    std::string s = DumpDataType::DataTypeToSerialString(9999);
    EXPECT_EQ(s, "UNDEFINED");
}

TEST_F(GetIrDataTypeUtest, Test_DataTypeToSerialString_Float16)
{
    // DT_FLOAT16 = 1
    std::string s = DumpDataType::DataTypeToSerialString(1);
    EXPECT_NE(s, "UNDEFINED");
}

// GetElementSize：与 ge::GetSizeByDataType 同值（位编码类型为 1000+位数）
TEST_F(GetIrDataTypeUtest, Test_GetElementSize_ByteSized)
{
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_FLOAT), 4);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_FLOAT16), 2);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_BOOL), 1);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_INT64), 8);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_COMPLEX128), 16);
    // 与 GE 表一致：资源/变体按指针宽度，DUAL 用 GE 的约定值
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_RESOURCE), 8);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_VARIANT), 8);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_DUAL), 5);
    // 亚字节类型是位编码，不是字节数
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_UINT1), 1001);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_INT4), 1004);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_HIFLOAT4_SCALE), 4);
    // String 的 16B 只是 StringHead 描述符，字符实体长度可变，不参与整块拷贝
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_STRING), -1);
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_STRING_REF), -1);
    // 未定义类型同样无固定宽度（返回 -1），与上面的 STRING/STRING_REF 同口径
    EXPECT_EQ(DumpDataType::GetElementSize(GeDataType::DT_UNDEFINED), -1);
    EXPECT_EQ(DumpDataType::GetElementSize(static_cast<GeDataType>(9999)), -1);
}

// GetElementSize：全枚举表驱动。漏写 case 或位宽写错时，此用例直接失败——
// 未覆盖的类型会静默落 default 返 -1，而落盘策略是"解不出尺寸即整条请求丢弃"，代价高。
TEST_F(GetIrDataTypeUtest, Test_GetElementSize_AllDtypes)
{
    const std::map<GeDataType, int32_t> expected = {
        {GeDataType::DT_FLOAT, 4},          {GeDataType::DT_FLOAT16, 2},        {GeDataType::DT_INT8, 1},
        {GeDataType::DT_INT32, 4},          {GeDataType::DT_UINT8, 1},          {GeDataType::DT_INT16, 2},
        {GeDataType::DT_UINT16, 2},         {GeDataType::DT_UINT32, 4},         {GeDataType::DT_INT64, 8},
        {GeDataType::DT_UINT64, 8},         {GeDataType::DT_DOUBLE, 8},         {GeDataType::DT_BOOL, 1},
        {GeDataType::DT_STRING, -1},        {GeDataType::DT_DUAL_SUB_INT8, 1},  {GeDataType::DT_DUAL_SUB_UINT8, 1},
        {GeDataType::DT_COMPLEX64, 8},      {GeDataType::DT_COMPLEX128, 16},    {GeDataType::DT_QINT8, 1},
        {GeDataType::DT_QINT16, 2},         {GeDataType::DT_QINT32, 4},         {GeDataType::DT_QUINT8, 1},
        {GeDataType::DT_QUINT16, 2},        {GeDataType::DT_RESOURCE, 8},       {GeDataType::DT_STRING_REF, -1},
        {GeDataType::DT_DUAL, 5},           {GeDataType::DT_VARIANT, 8},        {GeDataType::DT_BF16, 2},
        {GeDataType::DT_UNDEFINED, -1},     {GeDataType::DT_INT4, 1004},        {GeDataType::DT_UINT1, 1001},
        {GeDataType::DT_INT2, 1002},        {GeDataType::DT_UINT2, 1002},       {GeDataType::DT_COMPLEX32, 4},
        {GeDataType::DT_HIFLOAT8, 1},       {GeDataType::DT_FLOAT8_E5M2, 1},    {GeDataType::DT_FLOAT8_E4M3FN, 1},
        {GeDataType::DT_FLOAT8_E8M0, 1},    {GeDataType::DT_FLOAT6_E3M2, 1006}, {GeDataType::DT_FLOAT6_E2M3, 1006},
        {GeDataType::DT_FLOAT4_E2M1, 1004}, {GeDataType::DT_FLOAT4_E1M2, 1004}, {GeDataType::DT_HIFLOAT4, 1004},
        {GeDataType::DT_HIFLOAT4_SCALE, 4}};
    // GeDataType 编号覆盖 0~43，其中 5 为保留项无枚举名，故共 43 个具名成员
    EXPECT_EQ(43U, expected.size());
    for (const auto& pair : expected) {
        EXPECT_EQ(pair.second, DumpDataType::GetElementSize(pair.first))
            << "dtype code " << static_cast<int32_t>(pair.first);
    }
}

// GetTensorByteSize：字节类型直接乘；亚字节类型按位进 8 取整（与 ge::GetSizeInBytes 一致）
TEST_F(GetIrDataTypeUtest, Test_GetTensorByteSize)
{
    uint64_t size = 0U;
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_FLOAT16, 4, size));
    EXPECT_EQ(8U, size);
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_HIFLOAT4_SCALE, 3, size));
    EXPECT_EQ(12U, size);
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_INT4, 1, size));
    EXPECT_EQ(1U, size);
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_INT4, 3, size));
    EXPECT_EQ(2U, size);
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_UINT1, 8, size));
    EXPECT_EQ(1U, size);
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_UINT1, 9, size));
    EXPECT_EQ(2U, size);
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_FLOAT6_E3M2, 4, size));
    EXPECT_EQ(3U, size);
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_FLOAT4_E2M1, 3, size));
    EXPECT_EQ(2U, size);
    // 元素个数为 0 时结果为 0
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_FLOAT, 0, size));
    EXPECT_EQ(0U, size);
    // 全量程：结果可超过 INT64_MAX（(2^62-1)×4B ≈ 2^64-4），不因出参宽度被截断或误判为溢出
    const uint64_t hugeNum = UINT64_MAX / 4U; // 恰为不溢出的最大 float 元素数
    ASSERT_TRUE(DumpDataType::GetTensorByteSize(GeDataType::DT_FLOAT, hugeNum, size));
    EXPECT_EQ(hugeNum * 4U, size);
    EXPECT_GT(size, static_cast<uint64_t>(INT64_MAX));
}

// GetTensorByteSize：不支持的类型与溢出均返回 false，且不改写出参
TEST_F(GetIrDataTypeUtest, Test_GetTensorByteSize_Invalid)
{
    const uint64_t untouched = 0xA5A5A5A5U;
    uint64_t size = untouched;
    EXPECT_FALSE(DumpDataType::GetTensorByteSize(GeDataType::DT_STRING, 4, size));
    EXPECT_EQ(untouched, size);
    EXPECT_FALSE(DumpDataType::GetTensorByteSize(GeDataType::DT_UNDEFINED, 4, size));
    EXPECT_EQ(untouched, size);
    const uint64_t tooLarge = UINT64_MAX;
    EXPECT_FALSE(DumpDataType::GetTensorByteSize(GeDataType::DT_FLOAT, tooLarge, size));
    EXPECT_EQ(untouched, size);
    EXPECT_FALSE(DumpDataType::GetTensorByteSize(GeDataType::DT_UINT1, tooLarge, size));
    EXPECT_EQ(untouched, size);
}
