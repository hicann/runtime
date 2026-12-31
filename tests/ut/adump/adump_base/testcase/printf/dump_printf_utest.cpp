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
#include <algorithm>
#include <iostream>
#include <limits>
#include "mockcpp/mockcpp.hpp"
#include "adump_pub.h"
#include "dump_printf.h"
#include "adump_dsmi.h"
#include "adump_platform_manager.h"
#include "dfx_struct.h"
#include "dump_datatype.h"
#include "fp16_t.h"
#include "bfloat16.h"
#include "runtime/mem.h"

#define protected public
#define private public

using namespace Adx;

namespace {
class DpAssertNoFastRecoveryTestException : public ExceptionDumpInterface {
public:
    bool IsSupportFastRecovery() const override { return false; }
};
ADUMP_PLATFORM_REGISTER(ExceptionDumpInterface, static_cast<PlatformType>(101U), DpAssertNoFastRecoveryTestException);
} // namespace

class ADX_DUMP_PRINTF_UTEST : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
};

template <typename T>
unsigned char* DumpInfoAppendByte(unsigned char* buf, T src)
{
    T* dst = (T*)buf;
    *dst = src;
    return buf + sizeof(T);
}

template <typename T>
unsigned char* DumpInfoAppend1Byte(unsigned char* buf, T src)
{
    T* dst = (T*)buf;
    *dst = src;
    return buf + 1;
}

template <typename T>
unsigned char* DumpInfoAppend4Byte(unsigned char* buf, T src)
{
    T* dst = (T*)buf;
    *dst = src;
    return buf + 4;
}

template <typename T>
unsigned char* DumpInfoAppend8Byte(unsigned char* buf, T src)
{
    T* dst = (T*)buf;
    *dst = src;
    return buf + 8;
}

template <typename T>
unsigned char* DumpInfoAppendArray(unsigned char* buf, T src[], const size_t len)
{
    T* dst = (T*)buf;
    for (size_t i = 0U; i < len; ++i) {
        dst[i] = src[i];
    }
    return buf + sizeof(T) * len;
}

template <typename T>
static unsigned char* AddTensorInfo(unsigned char* data, uint32_t dataType, T num[], const size_t len)
{
    AdxDumpInfoHead tensorHead{};
    tensorHead.type = 2U;
    tensorHead.infoLen = sizeof(AdxDumpMessageHead) + sizeof(T) * len;
    data = DumpInfoAppendByte(data, tensorHead);

    AdxDumpMessageHead messageHead{};
    messageHead.addr = 0x400;
    messageHead.dataType = dataType;
    messageHead.desc = 716;
    messageHead.position = 1;
    data = DumpInfoAppendByte(data, messageHead);
    data = DumpInfoAppendArray(data, num, len);
    return data;
}

static unsigned char* AddShapeInfo(unsigned char* data, uint32_t num[], const size_t len)
{
    AdxDumpInfoHead shapeHead{};
    shapeHead.type = 3U;
    shapeHead.infoLen = sizeof(AdxDumpShapeMessageHead);
    data = DumpInfoAppendByte(data, shapeHead);

    AdxDumpShapeMessageHead messageHead{};
    messageHead.dim = len; // uint32_t
    for (size_t i = 0; i < len; i++) {
        messageHead.shape[i] = num[i];
    }
    data = DumpInfoAppendByte(data, messageHead);
    return data;
}

void AddBlockInfo1(unsigned char* data)
{
    size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpShapeMessageHead) +
                     sizeof(AdxDumpInfoHead) * 18 +
                     sizeof(AdxDumpMessageHead) * 17; // an ampty info no AdxDumpMessageHead
    uint8_t num1[40];
    for (uint8_t i = 0U; i < 40U; ++i) {
        num1[i] = i;
    }
    uint32_t shape[] = {4, 2, 5};

    int8_t num2[] = {-3, -2, -1, 0, 1, 2, 3, 4};
    uint16_t num3[] = {0, 1, 2, 3};
    int16_t num4[] = {-2, -1, 2}; // 非8字节对齐场景
    uint32_t num5[] = {0, 1};
    int32_t num6[] = {-2, 1};
    uint64_t num7[] = {235};
    int64_t num8[] = {20};
    float num9[] = {1.223, -9.3};
    Adx::fp16_t num10[] = {23.32, 3214.2, -23.2, -93.1};
    double num11[] = {2.331}; // not support
    // 1, -2, −infinity, 0.333984375, nan, -0, 3.140625, infinity
    uint16_t num12[] = {16256, 49152, 65408, 16043, 65409, 32768, 16457, 32640};
    uint8_t num13[] = {0, 3, 138, 20, 62, 67, 97, 200};
    bool boolNums[8];
    for (uint8_t i = 0U; i < 8U; ++i) {
        boolNums[i] = (i % 2U == 0U);
    }
    dataLen += sizeof(num1);
    dataLen += sizeof(num2);
    dataLen += sizeof(num3);
    dataLen += sizeof(num5);
    dataLen += sizeof(num6);
    dataLen += sizeof(num7);
    dataLen += sizeof(num8);
    dataLen += sizeof(num9);
    dataLen += sizeof(num10);
    dataLen += sizeof(num11);
    dataLen += sizeof(num12);
    dataLen += (sizeof(num13) * 4);
    dataLen += (sizeof(boolNums));

    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 7;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    dumpMeta.coreType = 1;
    dumpMeta.mixFlag = 0;
    dumpMeta.blockDim = 16;
    data = DumpInfoAppendByte(data, dumpMeta);
    // 添加shape信息
    data = AddShapeInfo(data, shape, 3);
    data = AddTensorInfo(data, 4, num1, 40);
    data = AddTensorInfo(data, 2, num2, 8);
    data = AddTensorInfo(data, 7, num3, 4);
    data = AddTensorInfo(data, 8, num5, 2);
    data = AddTensorInfo(data, 3, num6, 2);
    data = AddTensorInfo(data, 10, num7, 1);
    data = AddTensorInfo(data, 9, num8, 1);
    data = AddTensorInfo(data, 0, num9, 2);
    data = AddTensorInfo(data, 1, num10, 4);
    data = AddTensorInfo(data, 27, num12, 8);
    data = AddTensorInfo(data, 34, num13, 8);
    data = AddTensorInfo(data, 35, num13, 8);
    data = AddTensorInfo(data, 36, num13, 8);
    data = AddTensorInfo(data, 37, num13, 8);
    data = AddTensorInfo(data, 12, boolNums, 8);
    data = AddTensorInfo(data, 11, num11, 1); // no support dtype

    AdxDumpInfoHead tensorHead{};             // invalid info
    data = DumpInfoAppendByte(data, tensorHead);
}

static inline unsigned char* DumpInfoAppendString(unsigned char* buf, std::string& str)
{
    for (size_t i = 0U; i < str.size(); ++i) {
        buf[i] = (unsigned char)str[i];
    }
    buf[str.size()] = '\0';
    return buf + str.size() + 1;
}

// One format offset followed by 34 argument slots, including the %s offset.
constexpr size_t PRINT_INFO_ARGS_SIZE = 35U * sizeof(uint64_t);

static unsigned char* AddPrintInfo(unsigned char* data, std::string& str, std::string& printStr, size_t strLen)
{
    AdxDumpInfoHead dumpHead{};
    dumpHead.type = 1U;
    dumpHead.infoLen = strLen;
    data = DumpInfoAppendByte(data, dumpHead);

    size_t offset1 = PRINT_INFO_ARGS_SIZE;
    size_t offset2 = sizeof(uint64_t) + str.size() + 1U;
    data = DumpInfoAppend8Byte(data, offset1);

    // 负数场景
    int8_t data1 = -1;
    int16_t data2 = -1;
    int32_t data3 = 123;
    // 超出int32数据范围
    int64_t data4 = 9223372036854775807;

    uint8_t data5 = 1;
    uint16_t data6 = 2;
    uint32_t data7 = 3;
    // 超出uint32数据范围
    uint64_t data8 = 18446744073709551615;

    // 十六进制打印 %x %X
    uint64_t data9 = 0xffffffffffffffff;
    uint64_t data10 = 0xffffffffffffffff;

    // float类型打印
    float data11 = 1.253;
    fp16_t data12 = 1.253;

    // %i格式化打印
    int8_t data13 = -1;
    int16_t data14 = -1;
    int64_t data15 = 9223372036854775807;

    data = DumpInfoAppend8Byte(data, (int64_t)data1);
    data = DumpInfoAppend8Byte(data, (int64_t)data2);
    data = DumpInfoAppend8Byte(data, (int64_t)data3);
    data = DumpInfoAppend8Byte(data, (int64_t)data4);
    data = DumpInfoAppend8Byte(data, (uint64_t)data5);
    data = DumpInfoAppend8Byte(data, (uint64_t)data6);
    data = DumpInfoAppend8Byte(data, (uint64_t)data7);
    data = DumpInfoAppend8Byte(data, (uint64_t)data8);
    data = DumpInfoAppend8Byte(data, (uint64_t)data9);
    data = DumpInfoAppend8Byte(data, (uint64_t)data10);
    data = DumpInfoAppend8Byte(data, data11);
    data = DumpInfoAppend8Byte(data, data12.toFloat());
    data = DumpInfoAppend8Byte(data, (int64_t)data13);
    data = DumpInfoAppend8Byte(data, (int64_t)data14);
    data = DumpInfoAppend8Byte(data, (int64_t)data15);

    // %ld %lld %li %lli %lu %llu %lx %llx %lX %llX
    data = DumpInfoAppend8Byte(data, (int64_t)data4);
    data = DumpInfoAppend8Byte(data, (int64_t)data4);
    data = DumpInfoAppend8Byte(data, (int64_t)data4);
    data = DumpInfoAppend8Byte(data, (int64_t)data4);
    data = DumpInfoAppend8Byte(data, (uint64_t)data8);
    data = DumpInfoAppend8Byte(data, (uint64_t)data8);
    data = DumpInfoAppend8Byte(data, (uint64_t)data10);
    data = DumpInfoAppend8Byte(data, (uint64_t)data10);
    data = DumpInfoAppend8Byte(data, (uint64_t)data10);
    data = DumpInfoAppend8Byte(data, (uint64_t)data10);

    data = DumpInfoAppend8Byte(data, 29);
    data = DumpInfoAppend8Byte(data, -20);
    data = DumpInfoAppend8Byte(data, (float)2.3214);
    data = DumpInfoAppend8Byte(data, (float)-12.14);
    data = DumpInfoAppend8Byte(data, 30);
    data = DumpInfoAppend8Byte(data, &offset1);
    data = DumpInfoAppend8Byte(data, 0x993adf);
    data = DumpInfoAppend8Byte(data, 0x993adf);
    data = DumpInfoAppend8Byte(data, offset2);
    data = DumpInfoAppendString(data, str);
    data = DumpInfoAppendString(data, printStr);
    return data;
}

static void AddInvalidPrintStringOffsetBlockInfo(unsigned char* data)
{
    constexpr uint32_t blockLen = 1024U;
    constexpr uint32_t blockNum = 2U;
    constexpr uint32_t printInfoLen = sizeof(size_t);
    const size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpInfoHead) + printInfoLen;
    AdxBlockInfo blockInfo{};
    blockInfo.len = blockLen;
    blockInfo.blockNum = blockNum;
    blockInfo.remainLen = blockLen - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    data = DumpInfoAppendByte(data, dumpMeta);

    AdxDumpInfoHead printHead{};
    printHead.type = DUMP_SCALAR;
    printHead.infoLen = printInfoLen;
    data = DumpInfoAppendByte(data, printHead);

    const size_t invalidStrOffset = printInfoLen + 1U;
    data = DumpInfoAppend8Byte(data, invalidStrOffset);

    // 在非法偏移绕过校验后将读取的位置放置标记串，用于验证解析已提前终止
    std::string marker = "INVALID_STR_OFFSET_SHOULD_NOT_PRINT";
    (void)DumpInfoAppendString(data + 1U, marker);
}

static void AddInvalidPrintStringParamOffsetBlockInfo(unsigned char* data)
{
    constexpr uint32_t blockLen = 1024U;
    constexpr uint32_t blockNum = 2U;
    constexpr size_t printArgLen = sizeof(uint64_t);
    constexpr uint32_t printInfoLen = printArgLen * 4U;
    const size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpInfoHead) + printInfoLen;
    AdxBlockInfo blockInfo{};
    blockInfo.len = blockLen;
    blockInfo.blockNum = blockNum;
    blockInfo.remainLen = blockLen - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    data = DumpInfoAppendByte(data, dumpMeta);

    AdxDumpInfoHead printHead{};
    printHead.type = DUMP_SCALAR;
    printHead.infoLen = printInfoLen;
    data = DumpInfoAppendByte(data, printHead);

    const size_t formatOffset = printArgLen * 2U;
    data = DumpInfoAppend8Byte(data, formatOffset);
    const size_t invalidStringOffset = printInfoLen;
    data = DumpInfoAppend8Byte(data, invalidStringOffset);
    std::string format = "%s";
    data = DumpInfoAppendString(data, format);

    // 在非法偏移绕过校验后将读取的位置放置标记串，用于验证解析已提前终止
    const size_t uncheckedOffset = printArgLen + invalidStringOffset;
    const size_t currentOffset = printArgLen * 2U + format.size() + 1U;
    std::string marker = "INVALID_PARAM_OFFSET_SHOULD_NOT_PRINT";
    (void)DumpInfoAppendString(data + (uncheckedOffset - currentOffset), marker);
}

static void AddFloatTensorBlockInfo(unsigned char* data, uint32_t elementCount)
{
    constexpr uint32_t blockLen = 1024U;
    constexpr uint32_t blockNum = 2U;
    float tensorData[] = {1.0F, 2.0F, 3.0F, 4.0F};
    const size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpInfoHead) +
                           sizeof(AdxDumpMessageHead) + sizeof(tensorData);
    AdxBlockInfo blockInfo{};
    blockInfo.len = blockLen;
    blockInfo.blockNum = blockNum;
    blockInfo.remainLen = blockLen - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    data = DumpInfoAppendByte(data, dumpMeta);

    AdxDumpInfoHead tensorHead{};
    tensorHead.type = DUMP_TENSOR;
    tensorHead.infoLen = sizeof(AdxDumpMessageHead) + sizeof(tensorData);
    data = DumpInfoAppendByte(data, tensorHead);

    AdxDumpMessageHead messageHead{};
    messageHead.dataType = static_cast<uint32_t>(GeDataType::DT_FLOAT);
    messageHead.rsv = elementCount;
    data = DumpInfoAppendByte(data, messageHead);
    DumpInfoAppendArray(data, tensorData, sizeof(tensorData) / sizeof(tensorData[0]));
}

void AddBlockInfo2(unsigned char* data)
{
    std::string str = "int8_d %d, int16_d %d, int32_d %d, int64_d %d, uint8_u %u, uint16_u %u, uint32_u %u, uint64_u "
                      "%u, int64_x %x, int64_X %X, float32_f %f, float16_f %f,\n"
                      " int8_i %i, int16_i %i, int64_i %i\n";

    std::string str1 = "int64_ld %ld, int64_lld %lld, int64_li %li, int64_lli %lli, uint64_lu %lu, uint64_llu %llu, "
                       "int64_lx %lx, int64_llx %llx, int64_lX %lX, int64_llX %llX, \n";
    str += str1;
    std::string str2 =
        "int_i %i, int_d %d, float_f %f, float_F %F, uint_u %u, addr_p %p, int_x %x, int_X %X, char_s %s\n";
    str += str2;
    str += "error_format %a unexpected_format %d\n";
    std::string printStr = "hello world!";
    const size_t payloadLen = PRINT_INFO_ARGS_SIZE + str.size() + 1U + printStr.size() + 1U;
    const size_t strLen = (payloadLen + sizeof(uint64_t) - 1U) / sizeof(uint64_t) * sizeof(uint64_t);

    size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpInfoHead);
    dataLen += strLen;

    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 1U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 7;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    dumpMeta.coreType = 0;
    dumpMeta.mixFlag = 1;
    dumpMeta.blockDim = 16;
    data = DumpInfoAppendByte(data, dumpMeta);

    data = AddPrintInfo(data, str, printStr, strLen);
}

void AddInvalidRemainLenBlockInfo(unsigned char* data)
{
    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U; // invalid remainLen
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 7;
    data = DumpInfoAppendByte(data, blockInfo);
}

void AddInvalidInfoLenBlockInfo(unsigned char* data)
{
    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U - 128U;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 7;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpInfoHead dumpHead{};
    dumpHead.type = 1U;
    dumpHead.infoLen = 1024U * 1024U; // Invalid InfoLen
    data = DumpInfoAppendByte(data, dumpHead);
}

void AddBlockInfo3(unsigned char* data)
{
    size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpShapeMessageHead) * 5 +
                     sizeof(AdxDumpInfoHead) * 9 +
                     sizeof(AdxDumpMessageHead) * 5; // an ampty info no AdxDumpMessageHead
    uint8_t num1[40];
    for (uint8_t i = 0U; i < 40U; ++i) {
        num1[i] = i;
    }
    bool boolNums[24];
    for (uint8_t i = 0U; i < 24U; ++i) {
        boolNums[i] = (i % 2U == 0U);
    }

    double num2[] = {2.331}; // not support
    dataLen += sizeof(boolNums);
    dataLen += sizeof(num1);
    dataLen += sizeof(num1);
    dataLen += sizeof(num1);
    dataLen += sizeof(boolNums);
    dataLen += sizeof(num2);

    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 7;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    dumpMeta.coreType = 1;
    dumpMeta.mixFlag = 0;
    dumpMeta.blockDim = 16;
    data = DumpInfoAppendByte(data, dumpMeta);
    // 添加shape信息
    uint32_t shape1[] = {3, 2, 4};
    data = AddShapeInfo(data, shape1, 3);
    data = AddTensorInfo(data, 4, num1, 40); // 数据超过shape
    uint32_t shape2[] = {5, 8};
    data = AddShapeInfo(data, shape2, 2);
    data = AddTensorInfo(data, 4, num1, 16); // 数据不足
    uint32_t shape3[] = {2, 7};
    data = AddShapeInfo(data, shape3, 2);
    data = AddTensorInfo(data, 4, num1, 8);       // 数据不足
    data = AddShapeInfo(data, shape1, 3);
    data = AddTensorInfo(data, 12, boolNums, 16); // 数据不足
    data = AddShapeInfo(data, shape3, 1);
    data = AddTensorInfo(data, 11, num2, 1);      // 不支持的数据类型
}

static void AddShapeValidationBlockInfo(unsigned char* data, const std::vector<uint32_t>& shape)
{
    const size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpInfoHead) +
                           sizeof(AdxDumpShapeMessageHead) + sizeof(AdxDumpInfoHead) + sizeof(AdxDumpMessageHead) +
                           sizeof(uint8_t);
    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 7;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    data = DumpInfoAppendByte(data, dumpMeta);

    AdxDumpInfoHead shapeHead{};
    shapeHead.type = DUMP_SHAPE;
    shapeHead.infoLen = sizeof(AdxDumpShapeMessageHead);
    data = DumpInfoAppendByte(data, shapeHead);

    AdxDumpShapeMessageHead shapeInfo{};
    shapeInfo.dim = shape.size();
    for (size_t i = 0U; (i < shape.size()) && (i < cce::runtime::RT_DUMP_SHAPE_MAX_SIZE); ++i) {
        shapeInfo.shape[i] = shape[i];
    }
    data = DumpInfoAppendByte(data, shapeInfo);

    uint8_t tensorData[] = {1U};
    data = AddTensorInfo(data, 4U, tensorData, 1U);
}

void AddInvalidShapeBlockInfo(unsigned char* data)
{
    constexpr uint32_t invalidShapeDim = cce::runtime::RT_DUMP_SHAPE_MAX_SIZE + 1U;
    AddShapeValidationBlockInfo(data, std::vector<uint32_t>(invalidShapeDim, 1U));
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_WITHOUT_ZERO_BLOCK)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    memset(workSpaceAddr, 0, 1024 * 75);
    AdxBlockInfo* dataAddr = (AdxBlockInfo*)((uint8_t*)workSpaceAddr + 1024);
    dataAddr->len = 1024;
    dataAddr->core = 1;
    dataAddr->blockNum = 8;
    dataAddr->remainLen = 976;
    dataAddr->magic = 0x5AA5BCCDU;
    dataAddr->rsv = 0;
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    AdumpPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    AdumpPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_WITH_ILLEGAL_BLOCKLEN)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    memset(workSpaceAddr, 0, 1024 * 75);
    AdxBlockInfo* dataAddr = (AdxBlockInfo*)((uint8_t*)workSpaceAddr + 1024);
    dataAddr->len = 1000;
    dataAddr->magic = 0x5AA5BCCDU;
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_Normal_BlockInfo)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    AddBlockInfo1((unsigned char*)addr);
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_Abnormal_BlockInfo)
{
    std::vector<unsigned char> workspace(1024U * 75U);
    AddBlockInfo2(workspace.data());
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workspace.data(), workspace.size(), nullptr, "test", true);
    const std::string output = testing::internal::GetCapturedStdout();
    EXPECT_NE(output.find("char_s hello world!"), std::string::npos);
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_TrailingPercent)
{
    constexpr uint32_t blockLen = 1024U;
    constexpr size_t blockCount = 75U;
    constexpr char format[] = "123456%";
    std::vector<uint8_t> workspace(blockLen * blockCount);
    AdxDumpInfoHead printHead{};
    printHead.type = DUMP_SCALAR;
    printHead.infoLen = sizeof(uint64_t) + sizeof(format);
    AdxBlockInfo blockInfo{};
    blockInfo.len = blockLen;
    blockInfo.blockNum = 1U;
    blockInfo.magic = 0x5AA5BCCDU;
    blockInfo.remainLen = blockLen - sizeof(blockInfo) - sizeof(AdxDumpMeta) - sizeof(printHead) - printHead.infoLen;
    auto* data = DumpInfoAppendByte(workspace.data(), blockInfo);
    AdxDumpMeta meta{};
    data = DumpInfoAppendByte(data, meta);
    data = DumpInfoAppendByte(data, printHead);
    data = DumpInfoAppend8Byte(data, sizeof(uint64_t));
    std::string text = format;
    data = DumpInfoAppendString(data, text);
    *data = 'X'; // 标记消息边界，检测是否继续读取终止符之后的数据

    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workspace.data(), workspace.size(), nullptr, "test", true);
    const std::string output = testing::internal::GetCapturedStdout();
    EXPECT_NE(output.find(format), std::string::npos);
    EXPECT_EQ(output.find("123456%X"), std::string::npos);
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_InvalidPrintStringOffset)
{
    int* addr = new int[1024 * 75]();
    void* workSpaceAddr = (void*)addr;
    AddInvalidPrintStringOffsetBlockInfo(reinterpret_cast<unsigned char*>(addr));

    const size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, false);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_NE(output.find("Dump print string offset 9 is invalid, it must be in range [8, 8)."), std::string::npos);
    EXPECT_EQ(output.find("INVALID_STR_OFFSET_SHOULD_NOT_PRINT"), std::string::npos);
    EXPECT_EQ(output.find("Dump print string is not terminated"), std::string::npos);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_InvalidPrintStringParamOffset)
{
    int* addr = new int[1024 * 75]();
    void* workSpaceAddr = (void*)addr;
    AddInvalidPrintStringParamOffsetBlockInfo(reinterpret_cast<unsigned char*>(addr));

    const size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, false);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_NE(output.find("String parameter offset 32 is invalid, it must be in range [8, 24)."), std::string::npos);
    EXPECT_EQ(output.find("INVALID_PARAM_OFFSET_SHOULD_NOT_PRINT"), std::string::npos);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_TensorElementCount)
{
    std::vector<unsigned char> workspace(1024U * 75U);
    AddFloatTensorBlockInfo(workspace.data(), 3U);
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workspace.data(), workspace.size(), nullptr, "test", false);
    const std::string output = testing::internal::GetCapturedStdout();
    EXPECT_NE(output.find("[1.000000, 2.000000, 3.000000]"), std::string::npos);
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_InvalidTensorDataSize)
{
    std::vector<unsigned char> workspace(1024U * 75U);
    AddFloatTensorBlockInfo(workspace.data(), 5U);
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workspace.data(), workspace.size(), nullptr, "test", false);
    const std::string output = testing::internal::GetCapturedStdout();
    EXPECT_EQ(output.find("DumpTensor: desc="), std::string::npos);
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_InvalidRemainLen)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    AddInvalidRemainLenBlockInfo((unsigned char*)addr);
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_InvalidInfoLen)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    AddInvalidInfoLenBlockInfo((unsigned char*)addr);
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_error)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    AddInvalidInfoLenBlockInfo((unsigned char*)addr);
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream = (rtStream_t)0x5F;
    const char* opType = "test";
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_rtMemcpy_error)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    AddInvalidInfoLenBlockInfo((unsigned char*)addr);
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream = (rtStream_t)0x5F;
    const char* opType = "test";
    MOCKER(rtMemcpy).stubs().will(returnValue(1));
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_AbNormal_Data_BlockInfo)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    AddBlockInfo3((unsigned char*)addr);
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_InvalidShapeDimension)
{
    int* addr = new int[1024 * 75]();
    void* workSpaceAddr = (void*)addr;
    AddInvalidShapeBlockInfo(reinterpret_cast<unsigned char*>(addr));

    const size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_NE(output.find("[1]"), std::string::npos);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_ZeroShapeDimension)
{
    int* addr = new int[1024 * 75]();
    void* workSpaceAddr = (void*)addr;
    AddShapeValidationBlockInfo(reinterpret_cast<unsigned char*>(addr), {0U});

    const size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, false);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_NE(output.find("DumpTensor: desc=716"), std::string::npos);
    EXPECT_NE(output.find("Shape[0] is 0, the shape dimension must be greater than 0."), std::string::npos);
    EXPECT_EQ(output.find("shape is [0]"), std::string::npos);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_ShapeProductOverflow)
{
    int* addr = new int[1024 * 75]();
    void* workSpaceAddr = (void*)addr;
    const uint32_t maxShapeDimension = std::numeric_limits<uint32_t>::max();
    AddShapeValidationBlockInfo(reinterpret_cast<unsigned char*>(addr), {maxShapeDimension, maxShapeDimension, 2U});

    const size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, false);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_NE(output.find("DumpTensor: desc=716"), std::string::npos);
    EXPECT_NE(
        output.find("Shape product overflows size_t at shape[2]=2, current product 18446744065119617025, max allowed "
                    "is 9223372036854775807."),
        std::string::npos);
    EXPECT_EQ(output.find("shape is ["), std::string::npos);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_WorkspaceTooSmallForBlockHeader)
{
    constexpr size_t insufficientWorkspaceSize = sizeof(AdxBlockInfo) - 1U;
    uint8_t* addr = new uint8_t[insufficientWorkspaceSize]();
    void* workSpaceAddr = (void*)addr;

    const size_t debugBufSize = insufficientWorkspaceSize;
    aclrtStream stream;
    const char* opType = "test";
    testing::internal::CaptureStdout();
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, false);
    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_NE(
        output.find("Dump workspace size 31 bytes is too small for block header, expected at least 32 bytes."),
        std::string::npos);
    EXPECT_EQ(output.find("DumpHead"), std::string::npos);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, AdxDumpPrintf_BlockRangeExceedsWorkspace)
{
    MOCKER_CPP(&AdumpDsmi::DrvGetPlatformType).stubs().will(returnValue(false));
    DataDumpManager::Reset();

    constexpr size_t blockDataLen = 1024U * 1024U;
    uint8_t* addr = new uint8_t[blockDataLen]();
    void* workSpaceAddr = (void*)addr;
    AdxBlockInfo blockInfo{};
    blockInfo.len = blockDataLen;
    blockInfo.magic = 0x5aa5bccdU;
    DumpInfoAppendByte(addr, blockInfo);

    const size_t debugBufSize = blockDataLen;
    aclrtStream stream;
    const char* opType = "test";
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, false);

    EXPECT_NE(workSpaceAddr, nullptr);
    delete[] addr;
}

TEST_F(ADX_DUMP_PRINTF_UTEST, HIFLOAT8_AdxDumptensor)
{
    float val = std::numeric_limits<float>::infinity();
    uint8_t data1 = 111;
    HiFloat8 hif81(data1);
    EXPECT_EQ(hif81.GetValue(), val);

    uint8_t data2 = 128;
    HiFloat8 hif82(data2);
    val = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(std::isnan(hif82.GetValue()), true);

    uint8_t data3 = 239;
    HiFloat8 hif83(data3);
    val = -std::numeric_limits<float>::infinity();
    EXPECT_EQ(hif83.GetValue(), val);

    uint8_t data4 = 83;
    HiFloat8 hif84(data4);
    val = 0.109375;
    EXPECT_EQ(std::abs(hif84.GetValue() - val) < std::numeric_limits<float>::epsilon(), true);
}

TEST_F(ADX_DUMP_PRINTF_UTEST, FLOAT8_E5M2_AdxDumptensor)
{
    float val = 0.000106812;
    uint8_t data1 = 7;
    Fp8E5M2 fp81(data1);
    EXPECT_EQ(std::abs(fp81.GetValue() - val) < std::numeric_limits<float>::epsilon(), true);

    uint8_t data2 = 252;
    Fp8E5M2 fp82(data2);
    val = -std::numeric_limits<float>::infinity();
    EXPECT_EQ(fp82.GetValue(), val);

    uint8_t data3 = 253;
    Fp8E5M2 fp83(data3);
    val = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(std::isnan(fp83.GetValue()), true);

    uint8_t data4 = 2;
    Fp8E5M2 fp84(data4);
    val = 3.05176e-05;
    EXPECT_EQ(std::abs(fp84.GetValue() - val) < std::numeric_limits<float>::epsilon(), true);
}

TEST_F(ADX_DUMP_PRINTF_UTEST, FLOAT8_E4M3_AdxDumptensor)
{
    float val = std::numeric_limits<float>::quiet_NaN();
    uint8_t data1 = 127;
    Fp8E4M3 fp81(data1);
    EXPECT_EQ(std::isnan(fp81.GetValue()), true);

    uint8_t data2 = 6;
    Fp8E4M3 fp82(data2);
    val = 0.01171875;
    EXPECT_EQ(std::abs(fp82.GetValue() - val) < std::numeric_limits<float>::epsilon(), true);

    uint8_t data3 = 122;
    Fp8E4M3 fp83(data3);
    val = 320.0;
    EXPECT_EQ(std::abs(fp83.GetValue() - val) < std::numeric_limits<float>::epsilon(), true);
}

TEST_F(ADX_DUMP_PRINTF_UTEST, FLOAT8_E8M0_AdxDumptensor)
{
    float val = std::numeric_limits<float>::quiet_NaN();
    uint8_t data1 = 255;
    Fp8E8M0 fp81(data1);
    EXPECT_EQ(std::isnan(fp81.GetValue()), true);

    uint8_t data2 = 109;
    Fp8E8M0 fp82(data2);
    val = 3.8147e-06;
    EXPECT_EQ(std::abs(fp82.GetValue() - val) < std::numeric_limits<float>::epsilon(), true);
}

class ADX_DUMP_ASSERT_UTEST : public testing::Test {
protected:
    virtual void SetUp() { ResetAllPlatformManagers(); }
    virtual void TearDown()
    {
        ResetAllPlatformManagers();
        GlobalMockObject::verify();
    }
};

template <typename T>
void* AppendByte(void* buf, T src)
{
    T* dst = (T*)buf;
    *dst = src;
    return buf + sizeof(T);
}

void SetSizeInfo(rtArgsSizeInfo* sizeInfo, bool hasCtrlAddr, size_t worksapceSize, bool isDynamic, bool isAssert)
{
    uint64_t* sizeInfoAddr = reinterpret_cast<uint64_t*>(sizeInfo->infoAddr);
    *sizeInfoAddr = static_cast<uint64_t>(sizeInfo->atomicIndex);
    sizeInfoAddr++;
    const uint64_t addrNum = 5; // input + output + workspace
    *sizeInfoAddr = addrNum;
    if (hasCtrlAddr) {
        // 高32表示首个输入是否是CtrlAddr(mix is 1, other is 0)
        constexpr uint64_t inputOffset = (1ULL << 32ULL);
        *sizeInfoAddr |= inputOffset;
    }
    sizeInfoAddr++;
    // size for input + output
    *sizeInfoAddr = 8U;
    sizeInfoAddr++;
    *sizeInfoAddr = 8U;
    sizeInfoAddr++;

    if (isDynamic) {
        // 三个动态输入
        constexpr uint64_t dynamicMode = (2ULL << 56ULL);
        *sizeInfoAddr = dynamicMode | 3;
        sizeInfoAddr++;
        for (size_t i = 0; i < 3; i++) {
            *sizeInfoAddr = 8;
            sizeInfoAddr++;
        }
    }
    *sizeInfoAddr = 8U;
    sizeInfoAddr++;
    *sizeInfoAddr = worksapceSize;
    // 高八位写4
    if (isAssert) {
        constexpr uint64_t workspaceOffset = (4ULL << 56ULL);
        *sizeInfoAddr |= workspaceOffset;
    }
}

void SetSizeInfoForFftsPlus(rtArgsSizeInfo* sizeInfo, size_t worksapceSize, bool isDynamic, bool isAssert)
{
    // sizeinfo: atomicIndex | totalNum | contextId | argsize | sizeNum | inputs...
    // sizeNum 为输入段物理槽位总数（包含动态输入标记槽及其数据槽，以及 workspace 槽）
    const uint64_t inputNum = isDynamic ? 8U : 4U;
    uint64_t* sizeInfoAddr = reinterpret_cast<uint64_t*>(sizeInfo->infoAddr);
    *sizeInfoAddr = static_cast<uint64_t>(sizeInfo->atomicIndex);
    sizeInfoAddr++;

    *sizeInfoAddr = 3U + inputNum;
    sizeInfoAddr++;

    const uint64_t contextId = 0;
    *sizeInfoAddr = contextId;
    sizeInfoAddr++;

    const uint64_t argsize = 20 * 8;
    *sizeInfoAddr = argsize;
    sizeInfoAddr++;

    *sizeInfoAddr = inputNum;
    sizeInfoAddr++;
    // size for input + output
    *sizeInfoAddr = 8U;
    sizeInfoAddr++;
    *sizeInfoAddr = 8U;
    sizeInfoAddr++;

    if (isDynamic) {
        // 三个动态输入
        constexpr uint64_t dynamicMode = (2ULL << 56ULL);
        *sizeInfoAddr = dynamicMode | 3;
        sizeInfoAddr++;
        for (size_t i = 0; i < 3; i++) {
            *sizeInfoAddr = 8;
            sizeInfoAddr++;
        }
    }
    *sizeInfoAddr = 8U;
    sizeInfoAddr++;
    *sizeInfoAddr = worksapceSize;
    // 高八位写4
    if (isAssert) {
        constexpr uint64_t workspaceOffset = (4ULL << 56ULL);
        *sizeInfoAddr |= workspaceOffset;
    }
}

TEST_F(ADX_DUMP_ASSERT_UTEST, AdxDumpAssert_Failed)
{
    rtExceptionInfo_t exceptionInfo;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_FUSION;
    rtExceptionArgsInfo_t* argsInfo = &exceptionInfo.expandInfo.u.fusionInfo.u.aicoreCcuInfo.exceptionArgs;
    char* argsAddr = new char[1024];
    argsInfo->argAddr = (void*)argsAddr;
    argsInfo->argsize = 1024;
    // SetArgsInfo
    uint64_t input0 = 1;
    uint64_t input1 = 2;
    uint64_t input2 = 3;
    void* argAddr = argsInfo->argAddr;
    argAddr = AppendByte<uint64_t>(argAddr, input0);
    argAddr = AppendByte<uint64_t>(argAddr, input1);
    argAddr = AppendByte<uint64_t>(argAddr, input2);

    // 动态输入
    uint64_t input3 = 4;
    argAddr = AppendByte<uint64_t>(argAddr, input3);

    char* workspace = new char[1024 * 75];
    AddBlockInfo1((unsigned char*)(workspace));
    argAddr = AppendByte<void*>(argAddr, workspace);

    // test infoAddr is nullptr
    rtArgsSizeInfo* sizeInfo = &argsInfo->sizeInfo;
    sizeInfo->infoAddr = nullptr;
    AdxAssertCallBack(&exceptionInfo);

    // test exception type is not support
    exceptionInfo.expandInfo.type = RT_EXCEPTION_INVALID;
    AdxAssertCallBack(&exceptionInfo);
    EXPECT_EQ(exceptionInfo.expandInfo.type, RT_EXCEPTION_INVALID);

    delete[] argsAddr;
    delete[] workspace;
}

TEST_F(ADX_DUMP_ASSERT_UTEST, AdxDumpAssert_Assert)
{
    rtExceptionInfo_t exceptionInfo;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    rtExceptionArgsInfo_t* argsInfo = &exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs;
    char* argsAddr = new char[1024];
    argsInfo->argAddr = (void*)argsAddr;
    argsInfo->argsize = 1024;
    // SetArgsInfo
    uint64_t input0 = 1;
    uint64_t input1 = 2;
    uint64_t input2 = 3;
    void* argAddr = argsInfo->argAddr;
    argAddr = AppendByte<uint64_t>(argAddr, input0);
    argAddr = AppendByte<uint64_t>(argAddr, input1);
    argAddr = AppendByte<uint64_t>(argAddr, input2);

    // 动态输入
    uint64_t input3 = 4;
    argAddr = AppendByte<uint64_t>(argAddr, input3);

    char* workspace = new char[1024 * 75];
    AddBlockInfo1((unsigned char*)(workspace));
    argAddr = AppendByte<void*>(argAddr, workspace);

    rtArgsSizeInfo* sizeInfo = &argsInfo->sizeInfo;
    uint32_t atomicIndex = 0;
    void* infoAddr = AdumpGetSizeInfoAddr(512, atomicIndex);
    sizeInfo->infoAddr = infoAddr;
    sizeInfo->atomicIndex = atomicIndex;
    SetSizeInfo(sizeInfo, false, 1024 * 75, true, true);
    MOCKER(rtMemcpy).stubs().will(returnValue(1)).then(returnValue(0));
    AdxAssertCallBack(&exceptionInfo);
    EXPECT_NE(sizeInfo->infoAddr, nullptr);

    // 非assert场景
    SetSizeInfo(sizeInfo, false, 1024 * 75, true, false);

    delete[] argsAddr;
    delete[] workspace;
}

TEST_F(ADX_DUMP_ASSERT_UTEST, AdxDumpAssert_WithFfts)
{
    rtExceptionInfo_t exceptionInfo;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    rtExceptionArgsInfo_t* argsInfo = &exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs;
    char* argsAddr = new char[1024];
    argsInfo->argAddr = (void*)argsAddr;
    argsInfo->argsize = 1024;
    // SetArgsInfo
    uint64_t input0 = 1;
    uint64_t input1 = 2;
    uint64_t input2 = 3;
    void* argAddr = argsInfo->argAddr;

    // ffts地址
    uint64_t fftsAddr = 0;
    argAddr = AppendByte<uint64_t>(argAddr, fftsAddr);

    argAddr = AppendByte<uint64_t>(argAddr, input0);
    argAddr = AppendByte<uint64_t>(argAddr, input1);
    argAddr = AppendByte<uint64_t>(argAddr, input2);

    char* workspace = new char[1024 * 75];
    AddBlockInfo1((unsigned char*)(workspace));
    argAddr = AppendByte<void*>(argAddr, workspace);

    rtArgsSizeInfo* sizeInfo = &argsInfo->sizeInfo;
    uint32_t atomicIndex = 0;
    void* infoAddr = AdumpGetSizeInfoAddr(512, atomicIndex);
    sizeInfo->infoAddr = infoAddr;
    sizeInfo->atomicIndex = atomicIndex;
    SetSizeInfo(sizeInfo, true, 1024 * 75, false, true);
    EXPECT_NE(sizeInfo->infoAddr, nullptr);
    AdxAssertCallBack(&exceptionInfo);

    delete[] argsAddr;
    delete[] workspace;
}

TEST_F(ADX_DUMP_ASSERT_UTEST, AdxDumpAssert_NoFastRecovery_SkipsTimeoutCheck)
{
    constexpr uint32_t noFastRecoveryType = 101U;
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(noFastRecoveryType)).will(returnValue(true));

    rtExceptionInfo_t exceptionInfo{};
    exceptionInfo.deviceid = 0U;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    auto& argsInfo = exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs;
    argsInfo.sizeInfo.infoAddr = nullptr;

    (void)rtSetOpExecuteTimeOutWithMs(300U);
    MOCKER(rtGetOpExecuteTimeoutV2).expects(never());
    MOCKER(rtMemcpy).expects(never());
    AdxAssertCallBack(&exceptionInfo);
    (void)rtSetOpExecuteTimeOutWithMs(18U * 60U * 1000U);
}

TEST_F(ADX_DUMP_ASSERT_UTEST, AdxDumpAssert_Check_DumpType)
{
    EXPECT_EQ(DUMP_SCALAR, 1);
    EXPECT_EQ(DUMP_TENSOR, 2);
    EXPECT_EQ(DUMP_SHAPE, 3);
    EXPECT_EQ(DUMP_ASSERT, 4);
}

class ADX_DUMP_FP16_UTEST : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(ADX_DUMP_FP16_UTEST, FP16_AdxDumptensor)
{
    float data1 = 1.234;
    Adx::fp16_t num1[] = {data1};
    double data2 = 2.456;
    Adx::fp16_t num2[] = {data2};
    int8_t data3 = 2;
    Adx::fp16_t num3[] = {data3};
    uint8_t data4 = 2;
    Adx::fp16_t num4[] = {data4};
    int16_t data5 = 2;
    Adx::fp16_t num5[] = {data5};
    uint16_t data6 = 2;
    Adx::fp16_t num6[] = {data6};
    int32_t data7 = 2;
    Adx::fp16_t num7[] = {data7};
    uint32_t data8 = 2;
    Adx::fp16_t num8[] = {data8};
    uint64_t data9 = 2;
    Adx::fp16_t num9[] = {data9};
    int64_t data10 = 2;
    Adx::fp16_t num10[] = {data10};
    EXPECT_EQ(num10[0].toFloat(), float(data10));
}

TEST_F(ADX_DUMP_FP16_UTEST, AdxDumpFP16_Mid)
{
    float data1 = 35500;
    Adx::fp16_t num1[] = {data1};
    double data2 = 35500;
    Adx::fp16_t num2[] = {data2};
    int8_t data3 = 35500;
    Adx::fp16_t num3[] = {data3};
    uint8_t data4 = 35500;
    Adx::fp16_t num4[] = {data4};
    int16_t data5 = 35500;
    Adx::fp16_t num5[] = {data5};
    uint16_t data6 = 35500;
    Adx::fp16_t num6[] = {data6};
    int32_t data7 = 35500;
    Adx::fp16_t num7[] = {data7};
    uint32_t data8 = 35500;
    Adx::fp16_t num8[] = {data8};
    uint64_t data9 = 35500;
    Adx::fp16_t num9[] = {data9};
    int64_t data10 = 35500;
    Adx::fp16_t num10[] = {data10};
    EXPECT_EQ(num10[0].toFloat(), 35488.0);
}

TEST_F(ADX_DUMP_FP16_UTEST, AdxDumpFP16_Large)
{
    float data1 = 65500;
    Adx::fp16_t num1[] = {data1};
    double data2 = 65500;
    Adx::fp16_t num2[] = {data2};
    int8_t data3 = 65500;
    Adx::fp16_t num3[] = {data3};
    uint8_t data4 = 65500;
    Adx::fp16_t num4[] = {data4};
    int16_t data5 = 65500;
    Adx::fp16_t num5[] = {data5};
    uint16_t data6 = 65500;
    Adx::fp16_t num6[] = {data6};
    int32_t data7 = 65500;
    Adx::fp16_t num7[] = {data7};
    uint32_t data8 = 65500;
    Adx::fp16_t num8[] = {data8};
    uint64_t data9 = 65500;
    Adx::fp16_t num9[] = {data9};
    int64_t data10 = 65500;
    Adx::fp16_t num10[] = {data10};
    EXPECT_EQ(num10[0].toFloat(), 65504.0);
}

TEST_F(ADX_DUMP_FP16_UTEST, AdxDumpFP16_InfAndNan)
{
    // +Infinity
    Adx::fp16_t posInf(static_cast<uint16_t>(0x7C00));
    EXPECT_TRUE(std::isinf(posInf.toFloat()));
    EXPECT_GT(posInf.toFloat(), 0.0f);

    // -Infinity
    Adx::fp16_t negInf(static_cast<uint16_t>(0xFC00));
    EXPECT_TRUE(std::isinf(negInf.toFloat()));
    EXPECT_LT(negInf.toFloat(), 0.0f);

    // NaN
    Adx::fp16_t nanVal(static_cast<uint16_t>(0x7C01));
    EXPECT_TRUE(std::isnan(nanVal.toFloat()));

    // NaN
    Adx::fp16_t nanVal2(static_cast<uint16_t>(0x7FFF));
    EXPECT_TRUE(std::isnan(nanVal2.toFloat()));
}

class FftsContextBoundsTest : public ADX_DUMP_ASSERT_UTEST, public testing::WithParamInterface<uint64_t> {};

TEST_P(FftsContextBoundsTest, ReadWorkspaceOnlyWithinDeclaredSlots)
{
    constexpr uint64_t workspace = (4ULL << 56U) | 1024U;
    uint64_t args[2]{};
    rtExceptionInfo_t exception{};
    exception.expandInfo.type = RT_EXCEPTION_FFTS_PLUS;
    auto& ffts = exception.expandInfo.u.fftsPlusInfo;
    ffts.contextId = 2U;
    ffts.exceptionArgs.argAddr = args;
    auto& sizeInfo = ffts.exceptionArgs.sizeInfo;
    // Keep a complete second context in storage even when the declared record ends earlier.
    const uint64_t contexts[] = {1U, sizeof(uint64_t), 1U, 32U, 2U, sizeof(args), 2U, 64U, workspace};
    constexpr uint32_t slots = sizeof(contexts) / sizeof(contexts[0]);
    sizeInfo.infoAddr = AdumpGetSizeInfoAddr(ADUMP_ARGS_EXCEPTION_HEAD + slots, sizeInfo.atomicIndex);
    ASSERT_NE(sizeInfo.infoAddr, nullptr);
    auto* record = static_cast<uint64_t*>(sizeInfo.infoAddr);
    record[0] = sizeInfo.atomicIndex;
    record[1] = GetParam();
    std::copy_n(contexts, slots, record + ADUMP_ARGS_EXCEPTION_HEAD);

    if (GetParam() == slots) {
        MOCKER(rtMemcpy)
            .expects(once())
            .with(
                any(), any(), eq(static_cast<const void*>(&args[1])), eq(sizeof(uint64_t)),
                eq(RT_MEMCPY_DEVICE_TO_HOST))
            .will(returnValue(1));
    } else {
        MOCKER(rtMemcpy).expects(never());
    }
    AdxAssertCallBack(&exception);
}

// Empty, first context only, partial header, partial inputs, exact fit, oversized record.
INSTANTIATE_TEST_SUITE_P(
    AdxDumpAssert, FftsContextBoundsTest,
    testing::Values(0ULL, 4ULL, 6ULL, 8ULL, 9ULL, std::numeric_limits<uint64_t>::max()));

TEST_F(ADX_DUMP_ASSERT_UTEST, AdxDumpAssert_MixFftsPlus)
{
    rtExceptionInfo_t exceptionInfo;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_FFTS_PLUS;
    exceptionInfo.expandInfo.u.fftsPlusInfo.contextId = 0;

    rtExceptionArgsInfo_t* argsInfo = &exceptionInfo.expandInfo.u.fftsPlusInfo.exceptionArgs;
    char* argsAddr = new char[1024];
    argsInfo->argAddr = (void*)argsAddr;
    argsInfo->argsize = 1024;
    // SetArgsInfo
    uint64_t input0 = 1;
    uint64_t input1 = 2;
    uint64_t input2 = 3;
    void* argAddr = argsInfo->argAddr;

    // args: fftsAddr input0 input1 input2 worksapceaddr -> offset=4->workspaceaddr
    // ffts地址
    uint64_t fftsAddr = 0;
    argAddr = AppendByte<uint64_t>(argAddr, fftsAddr);

    argAddr = AppendByte<uint64_t>(argAddr, input0);
    argAddr = AppendByte<uint64_t>(argAddr, input1);
    argAddr = AppendByte<uint64_t>(argAddr, input2);

    char* workspace = new char[1024 * 75];
    AddBlockInfo1((unsigned char*)(workspace));
    argAddr = AppendByte<void*>(argAddr, workspace);

    rtArgsSizeInfo* sizeInfo = &argsInfo->sizeInfo;
    uint32_t atomicIndex = 0;
    void* infoAddr = AdumpGetSizeInfoAddr(512, atomicIndex);
    sizeInfo->infoAddr = infoAddr;
    sizeInfo->atomicIndex = atomicIndex;
    SetSizeInfoForFftsPlus(sizeInfo, 1024 * 75, true, true);
    EXPECT_NE(sizeInfo->infoAddr, nullptr);
    testing::internal::CaptureStdout();
    AdxAssertCallBack(&exceptionInfo);
    std::string output = testing::internal::GetCapturedStdout();
    EXPECT_EQ(output.find("not find workSpaceSize"), std::string::npos);
    EXPECT_EQ(output.find("exceeds the context range"), std::string::npos);
    EXPECT_EQ(output.find("not terminated"), std::string::npos);
    EXPECT_NE(output.find("DumpHead"), std::string::npos);

    // 无workspacesize
    SetSizeInfoForFftsPlus(sizeInfo, 1024 * 75, true, false);
    EXPECT_NE(sizeInfo->infoAddr, nullptr);
    testing::internal::CaptureStdout();
    AdxAssertCallBack(&exceptionInfo);
    output = testing::internal::GetCapturedStdout();
    EXPECT_NE(output.find("[Assert] not find workSpaceSize."), std::string::npos);

    // atomicIndex 校验失败
    sizeInfo->atomicIndex = 0;
    testing::internal::CaptureStdout();
    AdxAssertCallBack(&exceptionInfo);
    output = testing::internal::GetCapturedStdout();
    EXPECT_NE(output.find("args exception atomic index"), std::string::npos);

    // 空指针场景
    AdxAssertCallBack(nullptr);
    // sizeinfo 空指针场景
    sizeInfo->infoAddr = nullptr;
    AdxAssertCallBack(&exceptionInfo);
    sizeInfo->infoAddr = (void*)0x01;
    AdxAssertCallBack(&exceptionInfo);

    delete[] argsAddr;
    delete[] workspace;
}

static unsigned char* AddTimeStampInfo(unsigned char* data)
{
    void* ptr = (void*)(data);
    size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpInfoHead) + 24U;
    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 0U;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    dumpMeta.typeId = 5;
    data = DumpInfoAppendByte(data, dumpMeta);

    uint32_t type = 6U;
    uint32_t infoLen = 24U;
    uint32_t descId = 10U;
    uint32_t rsv = 0U;
    uint64_t timeStamp = 8662162037790U;
    uint64_t pcPtr = 20619064410912U;
    data = DumpInfoAppend4Byte(data, type);
    data = DumpInfoAppend4Byte(data, infoLen);
    data = DumpInfoAppend4Byte(data, descId);
    data = DumpInfoAppend4Byte(data, rsv);
    data = DumpInfoAppend8Byte(data, timeStamp);
    data = DumpInfoAppend8Byte(data, pcPtr);

    return data;
}

static unsigned char* AddInvalidTimeStampInfo(unsigned char* data, uint32_t infoLen)
{
    size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta) + sizeof(AdxDumpInfoHead) + infoLen;
    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 2U;
    blockInfo.remainLen = 1024U - dataLen;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 0U;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxDumpMeta dumpMeta{};
    dumpMeta.typeId = 5;
    data = DumpInfoAppendByte(data, dumpMeta);

    uint32_t type = 6U;
    data = DumpInfoAppend4Byte(data, type);
    data = DumpInfoAppend4Byte(data, infoLen);

    return data;
}

class ADX_DUMP_TIMESTAMP_UTEST : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(ADX_DUMP_TIMESTAMP_UTEST, AdxDumpTimestamp)
{
    int* addr = new int[1024 * 75];
    void* workSpaceAddr = (void*)addr;
    EXPECT_NE(workSpaceAddr, nullptr);
    AddTimeStampInfo((unsigned char*)addr);
    size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    AdumpPrintConfig config = {false};
    AdumpPrintSetConfig(config);
    std::vector<MsprofAicTimeStampInfo> timeStampInfo;
    AdumpPrintAndGetTimeStampInfo(workSpaceAddr, debugBufSize, stream, opType, timeStampInfo);
    EXPECT_EQ(timeStampInfo.size(), 1U);
    EXPECT_EQ(timeStampInfo[0].syscyc, 8662162037790U);
    EXPECT_EQ(timeStampInfo[0].blockId, 0U);
    EXPECT_EQ(timeStampInfo[0].descId, 10U);
    EXPECT_EQ(timeStampInfo[0].curPc, 20619064410912U);
    delete[] addr;
}

TEST_F(ADX_DUMP_TIMESTAMP_UTEST, AdxDumpTimestampWithInsufficientInfoLength)
{
    int* addr = new int[1024 * 75]();
    void* workSpaceAddr = (void*)addr;
    EXPECT_NE(workSpaceAddr, nullptr);
    constexpr uint32_t invalidInfoLen = 8U;
    AddInvalidTimeStampInfo(reinterpret_cast<unsigned char*>(addr), invalidInfoLen);

    const size_t debugBufSize = 1024 * 75;
    aclrtStream stream;
    const char* opType = "test";
    std::vector<MsprofAicTimeStampInfo> timeStampInfo;

    AdumpPrintAndGetTimeStampInfo(workSpaceAddr, debugBufSize, stream, opType, timeStampInfo);

    EXPECT_TRUE(timeStampInfo.empty());
    delete[] addr;
}

class ADX_SIMT_PRINTF_UTEST : public testing::Test {
protected:
    virtual void SetUp() { setenv("ADX_LLT_SOC_VERSION", "Ascend950PR_9599", 1); }
    virtual void TearDown()
    {
        setenv("ADX_LLT_SOC_VERSION", "", 1);
        GlobalMockObject::verify();
    }
};

void AddSimtBlockInfo(uint8_t* data)
{
    size_t dataLen = sizeof(AdxBlockInfo) + sizeof(AdxSimtDumpMeta) + sizeof(AdxDumpInfoHead);
    AdxBlockInfo blockInfo{};
    blockInfo.len = 2047U;
    blockInfo.core = 0U;
    blockInfo.blockNum = 1U;
    blockInfo.remainLen = 2048U - dataLen - 14;
    blockInfo.magic = 0x5aa5bccdU;
    blockInfo.rsv = 7;
    data = DumpInfoAppendByte(data, blockInfo);

    AdxSimtDumpMeta dumpMeta{};
    data = DumpInfoAppendByte(data, dumpMeta);

    AdxDumpInfoHead dumpHead{};
    dumpHead.type = 7U;
    dumpHead.infoLen = 14;
    data = DumpInfoAppendByte(data, dumpHead);

    data = DumpInfoAppend8Byte(data, 0);
    std::string fmtStr = "hello";
    data = DumpInfoAppendString(data, fmtStr);
}

// simt blockInfo.len != ADX_SIMT_PRINT_LEN(2048)：覆盖 Simt 非法长度日志分支
TEST_F(ADX_SIMT_PRINTF_UTEST, AdxSimtPrintf_IllegalBlockLen)
{
    uint32_t v4Type = static_cast<uint32_t>(PlatformType::CHIP_CLOUD_V4);
    MOCKER_CPP(&AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(v4Type)).will(returnValue(true));
    DataDumpManager::Reset();
    uint8_t* addr = new uint8_t[1024 * 1024 * 109 + 2048 * 4];
    void* workSpaceAddr = (void*)addr;
    EXPECT_NE(workSpaceAddr, nullptr);

    // 普通打印块：blockDataLen = 1MB（合法），保证流程走到 Simt 解析
    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U * 1024U;
    DumpInfoAppendByte(addr, blockInfo);

    // simt blockInfo.len = 100（非法，应为 2048）
    AdxBlockInfo simtBlockInfo{};
    simtBlockInfo.len = 100U;
    DumpInfoAppendByte(addr + 1024U * 1024U * 109U, simtBlockInfo);

    size_t debugBufSize = 1024 * 1024 * 109 + 2048 * 4;
    aclrtStream stream;
    const char* opType = "test";
    AdumpPrintConfig config = {false};
    AdumpPrintSetConfig(config);
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    delete[] addr;
    DataDumpManager::Reset();
}

TEST_F(ADX_SIMT_PRINTF_UTEST, AdxSimtPrintf)
{
    uint8_t* addr = new uint8_t[1024 * 1024 * 108 + 2048 * 2048 * 72];
    void* workSpaceAddr = (void*)addr;
    EXPECT_NE(workSpaceAddr, nullptr);

    // add first simd blockInfo
    AdxBlockInfo blockInfo{};
    blockInfo.len = 1024U * 1024U;
    DumpInfoAppendByte(addr, blockInfo);

    // add first simt blockInfo
    AddSimtBlockInfo((unsigned char*)addr + 1024 * 1024 * 108);

    // add second blockInfo with bad remainLen
    AdxBlockInfo blockInfo1{};
    blockInfo1.len = 2048U;
    blockInfo1.magic = 0x5aa5bccdU;
    blockInfo1.remainLen = 2048U;
    DumpInfoAppendByte((unsigned char*)addr + 1024 * 1024 * 108 + 2048, blockInfo1);

    // add third blockInfo with bad remainLen
    AdxBlockInfo blockInfo2{};
    blockInfo2.len = 2048U;
    blockInfo2.magic = 0x5aa5bccdU;
    blockInfo2.remainLen = 2048U - 56U;
    unsigned char* data = DumpInfoAppendByte((unsigned char*)addr + 1024 * 1024 * 108 + 2048 * 2, blockInfo2);
    AdxSimtDumpMeta dumpMeta{};
    data = DumpInfoAppendByte(data, dumpMeta);
    AdxDumpInfoHead dumpHead{};
    dumpHead.type = 7U;
    dumpHead.infoLen = 14;
    data = DumpInfoAppendByte(data, dumpHead);

    // add third blockInfo with bad remainLen
    AdxBlockInfo blockInfo3{};
    blockInfo3.len = 2048U;
    blockInfo3.magic = 0x5aa5bccdU;
    blockInfo3.remainLen = 2048U - 60U;
    DumpInfoAppendByte((unsigned char*)addr + 1024 * 1024 * 108 + 2048 * 3, blockInfo3);

    size_t debugBufSize = 1024 * 1024 * 108 + 2048 * 2048 * 72;
    aclrtStream stream;
    const char* opType = "test";
    AdumpPrintConfig config = {false};
    AdumpPrintSetConfig(config);
    AdxPrintWorkSpace(workSpaceAddr, debugBufSize, stream, opType, true);
    delete[] addr;
}
