/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <atomic>
#include <iostream>
#include <unordered_map>
#include <unordered_set>
#include <sstream>
#include <functional>
#include <map>
#include <limits>
#include <inttypes.h>
#include "runtime/mem.h"
#include "runtime/base.h"
#include "runtime/dev.h"
#include "log/hdc_log.h"
#include "fp16_t.h"
#include "bfloat16.h"
#include "hifloat.h"
#include "dump_memory.h"
#include "sys_utils.h"
#include "dump_printf_platform.h"
#include "dump_datatype.h"
#include "dump_printf.h"
#include "dfx_struct.h"
#include "adump_cc_mode.h"
#include "adump_platform_manager.h"

using namespace Adx;
namespace {
constexpr size_t ADX_SIMT_BLOCK_NUM = 72U;
constexpr size_t ADX_PRINT_ARG_LEN = 8U;
constexpr size_t ADX_ASSERT_LEN = 1024U;
constexpr size_t ADX_MAX_STR_LEN = 1024U * 1024U;
constexpr size_t ADX_SIMT_PRINT_LEN = 2U * 1024U;
constexpr size_t ADX_MAX_LOG_LENGTH = 256U;
constexpr uint32_t ADX_OFF_LIMIT_RSV = 7U;
constexpr uint32_t ADX_SIMT_MAX_THREAD_NUM = 2048U;
constexpr size_t ADX_ONE_LINE_NUM = 30U;
constexpr uint16_t ADX_INT16_SIZE = 2U;
constexpr uint16_t ADX_INT32_SIZE = 4U;
constexpr uint16_t ADX_INT64_SIZE = 8U;
constexpr uint64_t ADX_INPUT_NUM_MASK = 0x00000000ffffffff;
constexpr uint64_t ADX_SIZE_MASK = 0x00ffffffffffffff;
constexpr uint64_t ADX_FFTS_ADDR_OFFSET = 32U;
constexpr uint64_t ADX_SIZE_BITS_OFFSET = 56U;
constexpr uint64_t ADX_WORKSPACE_SIZE_FLAG = 4U;
constexpr uint64_t ADX_DYNAMIC_INPUT_FLAG = 2U;
constexpr uint32_t ADX_DUMP_AND_PRINT_MAGIC_NUM = 0x5AA5BCCDU;
constexpr size_t ADX_TIMESTAMP_INFO_LEN = 24U;
static std::atomic<bool> g_adxPrintConfigFlag{false};
constexpr uint32_t TIMEOUT_THRESHOLD = 500U;
} // namespace

template <typename T>
std::string AdxToHex(T num)
{
    std::stringstream stream;
    stream << std::hex << num;
    return stream.str();
}

template <typename T>
std::string AdxToStr(T num)
{
    std::stringstream stream;
    stream << num;
    return stream.str();
}

template <typename T>
inline T AdxParseParam(const uint8_t* beginAddr, const size_t paramIndex)
{
    const T* paramAddr = (const T*)(beginAddr + paramIndex * ADX_PRINT_ARG_LEN);
    return *paramAddr;
}

inline int32_t AdxConvertToStd(uint8_t data) { return static_cast<int32_t>(data); }

inline int32_t AdxConvertToStd(int8_t data) { return static_cast<int32_t>(data); }

template <typename T>
inline T AdxConvertToStd(const T& data)
{
    return data;
}

inline float AdxConvertToStd(Adx::fp16_t data) { return data.toFloat(); }

inline float AdxConvertToStd(Adx::BFloat16 data) { return data.GetValue(); }

inline float AdxConvertToStd(Adx::HiFloat8 data) { return data.GetValue(); }

inline float AdxConvertToStd(Adx::Fp8E5M2 data) { return data.GetValue(); }

inline float AdxConvertToStd(Adx::Fp8E4M3 data) { return data.GetValue(); }

inline float AdxConvertToStd(Adx::Fp8E8M0 data) { return data.GetValue(); }

static void AdxPrintBoolTensor(const void* data, const size_t dataNum)
{
    const uint8_t* nums = static_cast<const uint8_t*>(data);
    std::cout << "[";
    std::string tensorData = "[";
    for (size_t i = 0U; i < dataNum; ++i) {
        if (bool(nums[i])) {
            std::cout << 1;
            tensorData += "1";
        } else {
            std::cout << 0;
            tensorData += "0";
        }
        if (i == dataNum - 1U) { // dataNum一定满足>=1
            std::cout << "]" << std::endl;
            tensorData += "]";
            IDE_LOGI("DumpTensor: %s", tensorData.c_str());
        } else {
            std::cout << ", ";
            tensorData += ", ";
            if ((i != 0U) && (i % ADX_ONE_LINE_NUM == 0U)) {
                std::cout << std::endl;
                IDE_LOGI("DumpTensor: %s", tensorData.c_str());
                tensorData.clear();
            }
        }
    }
}

template <typename T>
void AdxPrintTensor(const void* data, const size_t dataNum)
{
    const T* nums = (const T*)data;
    std::cout << "[";
    std::string tensorData = "[";
    for (size_t i = 0U; i < dataNum; ++i) {
        const auto num = AdxConvertToStd(nums[i]);
        std::cout << std::to_string(num);
        tensorData += std::to_string(num);
        if (i == dataNum - 1U) { // dataNum一定满足>=1
            std::cout << "]" << std::endl;
            tensorData += "]";
            IDE_LOGI("DumpTensor: %s", tensorData.c_str());
        } else {
            std::cout << ", ";
            tensorData += ", ";
            if ((i != 0U) && (i % ADX_ONE_LINE_NUM == 0U)) {
                std::cout << std::endl;
                IDE_LOGI("DumpTensor: %s", tensorData.c_str());
                tensorData.clear();
            }
        }
    }
}

template <typename T>
static size_t AdumpPrintValidElems(
    const void* data, const size_t dataNum, const std::vector<size_t>& tmpShape, std::string& tensorContent,
    const bool flag)
{
    const T* dumpTensor = static_cast<const T*>(data);
    size_t cnt = 0U;
    for (size_t i = 0; i < dataNum; i++) {
        cnt = 0U;
        for (size_t s : tmpShape) {
            if ((i + 1) % s == 0) {
                cnt++;
            }
        }
        tensorContent += std::to_string(AdxConvertToStd(dumpTensor[i]));
        if (cnt > 0U) {
            tensorContent += std::string(cnt, ']');
            if (flag) {
                tensorContent += ",\n";
            }
            if (i != dataNum - 1) {
                if (!flag) {
                    tensorContent += ",\n";
                }
                tensorContent += std::string(cnt, '[');
            }
        } else if (i != dataNum - 1) {
            tensorContent += ",";
        }
    }
    return cnt;
}

static void AdxPrintExtraElems(
    const size_t totalEleNum, const size_t dataNum, size_t& cnt, const std::vector<size_t>& tmpShape,
    std::string& tensorContent)
{
    if (dataNum % tmpShape.back() == 0) {
        tensorContent += std::string(cnt, '[');
    } else {
        tensorContent += ",";
    }
    for (size_t i = dataNum; i < totalEleNum; i++) {
        cnt = 0U;
        for (size_t s : tmpShape) {
            if ((i + 1) % s == 0) {
                cnt++;
            }
        }
        tensorContent += "-";
        if (cnt > 0U) {
            tensorContent += std::string(cnt, ']');
            if (i != totalEleNum - 1) {
                tensorContent += ",\n";
                tensorContent += std::string(cnt, '[');
            }
        } else if (i != totalEleNum - 1) {
            tensorContent += ",";
        }
    }
}

static size_t AdumpPrintValidBoolElems(
    const void* data, const size_t dataNum, const std::vector<size_t>& tmpShape, std::string& tensorContent,
    const bool flag)
{
    const uint8_t* dumpTensor = static_cast<const uint8_t*>(data);
    size_t cnt = 0U;
    for (size_t i = 0; i < dataNum; i++) {
        cnt = 0U;
        for (size_t s : tmpShape) {
            if ((i + 1) % s == 0) {
                cnt++;
            }
        }
        tensorContent += (static_cast<bool>(dumpTensor[i])) ? "1" : "0";
        if (cnt > 0U) {
            tensorContent += std::string(cnt, ']');
            tensorContent += (flag) ? ",\n" : "";
            if (i != dataNum - 1) {
                tensorContent += (!flag) ? ",\n" : "";
                tensorContent += std::string(cnt, '[');
            }
        } else if (i != dataNum - 1) {
            tensorContent += ",";
        }
    }
    return cnt;
}

static std::string AdumpToString(aclDataType dataType)
{
    static std::map<aclDataType, std::string> dtype = {
        {ACL_DT_UNDEFINED, "undefined"},
        {ACL_FLOAT, "float32"},
        {ACL_FLOAT16, "float16"},
        {ACL_INT8, "int8"},
        {ACL_INT32, "int32"},
        {ACL_UINT8, "uint8"},
        {ACL_INT16, "int16"},
        {ACL_UINT16, "uint16"},
        {ACL_UINT32, "uint32"},
        {ACL_INT64, "int64"},
        {ACL_UINT64, "uint64"},
        {ACL_DOUBLE, "double"},
        {ACL_BOOL, "bool"},
        {ACL_STRING, "string"},
        {ACL_COMPLEX64, "complex64"},
        {ACL_COMPLEX128, "complex128"},
        {ACL_BF16, "bfloat16"},
        {ACL_HIFLOAT8, "hifloat8"},
        {ACL_FLOAT8_E5M2, "float8_e5m2"},
        {ACL_FLOAT8_E4M3FN, "float8_e4m3fn"},
        {ACL_FLOAT8_E8M0, "float8_e8m0"}};
    auto iter = dtype.find(dataType);
    if (iter != dtype.end()) {
        return (iter->second).c_str();
    } else {
        return "Unknown aclDataType";
    }
}

#ifdef __cplusplus
extern "C" {
#endif

static std::string AdxGetCoreTypeId(const uint32_t core, const uint8_t coreType)
{
    if (coreType == 1U) { // AIC场景
        const uint32_t offset = static_cast<uint32_t>(AdxGetCoreTypeIDOffset());
        IDE_CTRL_VALUE_WARN(
            core >= offset, return "AIC-" + std::to_string(core),
            "AIC core ID %u is below the expected minimum %u. Printing the raw core ID.", core, offset);
        return "AIC-" + std::to_string(core - offset);
    }
    return "AIV-" + std::to_string(core); // AIV+MIX场景
}

static const std::unordered_map<GeDataType, std::function<void(const void*, const size_t)>> ADX_PRINT_CALLS{
    {GeDataType::DT_UINT8, AdxPrintTensor<uint8_t>},
    {GeDataType::DT_INT8, AdxPrintTensor<int8_t>},
    {GeDataType::DT_INT16, AdxPrintTensor<int16_t>},
    {GeDataType::DT_UINT16, AdxPrintTensor<uint16_t>},
    {GeDataType::DT_INT32, AdxPrintTensor<int32_t>},
    {GeDataType::DT_UINT32, AdxPrintTensor<uint32_t>},
    {GeDataType::DT_INT64, AdxPrintTensor<int64_t>},
    {GeDataType::DT_UINT64, AdxPrintTensor<uint64_t>},
    {GeDataType::DT_FLOAT, AdxPrintTensor<float>},
    {GeDataType::DT_FLOAT16, AdxPrintTensor<Adx::fp16_t>},
    {GeDataType::DT_BF16, AdxPrintTensor<Adx::BFloat16>},
    {GeDataType::DT_HIFLOAT8, AdxPrintTensor<Adx::HiFloat8>},
    {GeDataType::DT_FLOAT8_E5M2, AdxPrintTensor<Adx::Fp8E5M2>},
    {GeDataType::DT_FLOAT8_E4M3FN, AdxPrintTensor<Adx::Fp8E4M3>},
    {GeDataType::DT_FLOAT8_E8M0, AdxPrintTensor<Adx::Fp8E8M0>},
    {GeDataType::DT_BOOL, AdxPrintBoolTensor},
};

static const std::unordered_map<
    GeDataType,
    std::function<size_t(const void*, const size_t, const std::vector<size_t>&, std::string&, const size_t)>>
    ADX_PRINT_BY_SHAPE_CALLS{
        {GeDataType::DT_UINT8, AdumpPrintValidElems<uint8_t>},
        {GeDataType::DT_INT8, AdumpPrintValidElems<int8_t>},
        {GeDataType::DT_INT16, AdumpPrintValidElems<int16_t>},
        {GeDataType::DT_UINT16, AdumpPrintValidElems<uint16_t>},
        {GeDataType::DT_INT32, AdumpPrintValidElems<int32_t>},
        {GeDataType::DT_UINT32, AdumpPrintValidElems<uint32_t>},
        {GeDataType::DT_INT64, AdumpPrintValidElems<int64_t>},
        {GeDataType::DT_UINT64, AdumpPrintValidElems<uint64_t>},
        {GeDataType::DT_FLOAT, AdumpPrintValidElems<float>},
        {GeDataType::DT_FLOAT16, AdumpPrintValidElems<Adx::fp16_t>},
        {GeDataType::DT_BOOL, AdumpPrintValidBoolElems},
        {GeDataType::DT_BF16, AdumpPrintValidElems<Adx::BFloat16>},
        {GeDataType::DT_HIFLOAT8, AdumpPrintValidElems<Adx::HiFloat8>},
        {GeDataType::DT_FLOAT8_E5M2, AdumpPrintValidElems<Adx::Fp8E5M2>},
        {GeDataType::DT_FLOAT8_E4M3FN, AdumpPrintValidElems<Adx::Fp8E4M3>},
        {GeDataType::DT_FLOAT8_E8M0, AdumpPrintValidElems<Adx::Fp8E8M0>}};

static void AdxPrintFormatD(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const int64_t paramInfo = AdxParseParam<int64_t>(paramBegin, paramIndex);
    (void)printf("%lld", (long long)paramInfo);
    printInfo += std::to_string(paramInfo);
}

static void AdxPrintFormatI(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const int64_t paramInfo = AdxParseParam<int64_t>(paramBegin, paramIndex);
    (void)printf("%lli", (long long)paramInfo);
    printInfo += std::to_string(paramInfo);
}

static void AdxPrintFormatF(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const float paramInfo = AdxParseParam<float>(paramBegin, paramIndex);
    (void)printf("%f", paramInfo);
    printInfo += std::to_string(paramInfo);
}

static void AdxPrintFormatFUpper(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const float paramInfo = AdxParseParam<float>(paramBegin, paramIndex);
    (void)printf("%F", paramInfo);
    printInfo += std::to_string(paramInfo);
}

static void AdxPrintFormatU(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const uint64_t paramInfo = AdxParseParam<uint64_t>(paramBegin, paramIndex);
    (void)printf("%llu", (long long unsigned)paramInfo);
    printInfo += std::to_string(paramInfo);
}

static void AdxPrintFormatP(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const void* paramInfo = AdxParseParam<void*>(paramBegin, paramIndex);
    (void)printf("%p", paramInfo);
    printInfo += AdxToStr(paramInfo);
}

static void AdxPrintFormatX(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const int64_t paramInfo = AdxParseParam<int64_t>(paramBegin, paramIndex);
    (void)printf("%llx", (long long unsigned)paramInfo);
    printInfo += AdxToHex(paramInfo);
}

static void AdxPrintFormatXUpper(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    (void)maxLen;
    const int64_t paramInfo = AdxParseParam<int64_t>(paramBegin, paramIndex);
    (void)printf("%llX", (long long unsigned)paramInfo);
    printInfo += AdxToHex(paramInfo);
}

static void AdxPrintFormatS(
    const uint8_t* paramBegin, std::string& printInfo, const size_t paramIndex, const size_t maxLen)
{
    IDE_CTRL_VALUE_WARN(
        maxLen >= ADX_PRINT_ARG_LEN, return,
        "Print info length %zu bytes is too small for string parameter, expected at least %zu bytes.", maxLen,
        ADX_PRINT_ARG_LEN);
    IDE_CTRL_VALUE_WARN(
        paramIndex <= (maxLen - ADX_PRINT_ARG_LEN) / ADX_PRINT_ARG_LEN, return,
        "String parameter index %zu is outside print info length %zu, max allowed is %zu.", paramIndex, maxLen,
        (maxLen - ADX_PRINT_ARG_LEN) / ADX_PRINT_ARG_LEN);

    const size_t slotOffset = paramIndex * ADX_PRINT_ARG_LEN;
    const uint64_t* offsetAddr = (const uint64_t*)(paramBegin + slotOffset);
    const uint64_t strOffset = *offsetAddr;
    const size_t maxStrOffset = maxLen - slotOffset;
    IDE_CTRL_VALUE_WARN(
        (strOffset >= ADX_PRINT_ARG_LEN) && (strOffset < static_cast<uint64_t>(maxStrOffset)), return,
        "String parameter offset %llu is invalid, it must be in range [%zu, %zu).",
        static_cast<unsigned long long>(strOffset), ADX_PRINT_ARG_LEN, maxStrOffset);

    const size_t stringOffset = slotOffset + static_cast<size_t>(strOffset);
    const char* data = (const char*)(paramBegin + stringOffset);
    const size_t maxStrLen = maxLen - stringOffset;
    const size_t dataLen = strnlen(data, maxStrLen);
    IDE_LOGD("Get string param length %zu bytes, max length is %zu bytes.", dataLen, maxStrLen);
    IDE_CTRL_VALUE_WARN(
        dataLen < maxStrLen, return, "String parameter is not terminated within print info length %zu bytes.",
        maxStrLen);

    (void)printf("%s", data);
    printInfo += AdxToStr(data);
}

static const std::unordered_map<
    std::string, std::function<void(const uint8_t*, std::string&, const size_t, const size_t)>>
    ADX_PRINT_FORMAT_CALLS{{"d", AdxPrintFormatD},      {"ld", AdxPrintFormatD},      {"lld", AdxPrintFormatD},
                           {"i", AdxPrintFormatI},      {"li", AdxPrintFormatI},      {"lli", AdxPrintFormatI},
                           {"f", AdxPrintFormatF},      {"F", AdxPrintFormatFUpper},  {"u", AdxPrintFormatU},
                           {"lu", AdxPrintFormatU},     {"llu", AdxPrintFormatU},     {"p", AdxPrintFormatP},
                           {"x", AdxPrintFormatX},      {"lx", AdxPrintFormatX},      {"llx", AdxPrintFormatX},
                           {"X", AdxPrintFormatXUpper}, {"lX", AdxPrintFormatXUpper}, {"llX", AdxPrintFormatXUpper},
                           {"s", AdxPrintFormatS}};

static const std::unordered_map<GeDataType, uint16_t> ADX_DATA_TYPE_SIZE{
    {GeDataType::DT_UINT8, 1U},
    {GeDataType::DT_INT8, 1U},
    {GeDataType::DT_BOOL, 1U},
    {GeDataType::DT_INT16, ADX_INT16_SIZE},
    {GeDataType::DT_UINT16, ADX_INT16_SIZE},
    {GeDataType::DT_INT32, ADX_INT32_SIZE},
    {GeDataType::DT_UINT32, ADX_INT32_SIZE},
    {GeDataType::DT_INT64, ADX_INT64_SIZE},
    {GeDataType::DT_UINT64, ADX_INT64_SIZE},
    {GeDataType::DT_FLOAT, ADX_INT32_SIZE},
    {GeDataType::DT_FLOAT16, ADX_INT16_SIZE},
    {GeDataType::DT_BF16, ADX_INT16_SIZE},
    {GeDataType::DT_HIFLOAT8, 1U},
    {GeDataType::DT_FLOAT8_E5M2, 1U},
    {GeDataType::DT_FLOAT8_E4M3FN, 1U},
    {GeDataType::DT_FLOAT8_E8M0, 1U}};

static void GetDataTypeSize(uint32_t dataType, uint16_t& size)
{
    const auto& iter = ADX_DATA_TYPE_SIZE.find(static_cast<GeDataType>(dataType));
    if (iter != ADX_DATA_TYPE_SIZE.end()) {
        size = iter->second;
    } else {
        const std::string dtype = AdumpToString((aclDataType)dataType);
        IDE_LOGW("Dump tensor doesn't support dtype of %s.", dtype.c_str());
    }
}

static void AdxDumpPrintTensorWithShape(
    const AdxDumpMessageHead* const tensorHead, const std::vector<size_t>& shape, const size_t totalNum,
    const size_t elementsNum)
{
    IDE_CTRL_VALUE_WARN(!shape.empty(), return, "Shape is empty, unable to print tensor with shape.");
    IDE_LOGI("print tensor by shape, totalNum is %zu, elementsNum is %zu.", totalNum, elementsNum);
    const auto& iter = ADX_PRINT_BY_SHAPE_CALLS.find(static_cast<GeDataType>(tensorHead->dataType));
    if (iter != ADX_PRINT_BY_SHAPE_CALLS.end()) {
        const uint8_t* const data = (const uint8_t*)(tensorHead) + sizeof(AdxDumpMessageHead);
        if (totalNum != 0) {
            std::vector<size_t> tmpShape = shape;
            for (size_t i = tmpShape.size(); i > 1U; --i) {
                const size_t currentIndex = i - 2U;
                IDE_CTRL_VALUE_WARN(
                    tmpShape[currentIndex] <= (std::numeric_limits<size_t>::max() / tmpShape[currentIndex + 1U]),
                    return, "Shape product overflows size_t, shape[%zu]=%zu, shape[%zu]=%zu, max allowed is %zu.",
                    currentIndex, tmpShape[currentIndex], currentIndex + 1U, tmpShape[currentIndex + 1U],
                    std::numeric_limits<size_t>::max() / tmpShape[currentIndex + 1U]);
                tmpShape[currentIndex] *= tmpShape[currentIndex + 1U];
            }
            std::string tensorContent = std::string(tmpShape.size(), '[');
            size_t cnt = 0U;
            if (totalNum == elementsNum) {
                cnt = (iter->second)(static_cast<const void*>(data), elementsNum, tmpShape, tensorContent, false);
            } else {
                cnt = (iter->second)(static_cast<const void*>(data), elementsNum, tmpShape, tensorContent, true);
                AdxPrintExtraElems(totalNum, elementsNum, cnt, tmpShape, tensorContent);
            }
            std::cout << tensorContent << std::endl;
            IDE_LOGI("DumpTensor: %s", tensorContent.c_str());
        }
    } else {
        const std::string dtype = AdumpToString(static_cast<aclDataType>(tensorHead->dataType));
        IDE_LOGW("Dump tensor doesn't support dtype of %s.", dtype.c_str());
    }
}

static void AdxDumpJugdeShape(
    const std::vector<size_t>& shape, const size_t actualDataNum, const AdxDumpMessageHead* const tensorHead)
{
    size_t totalNum = 1U;
    std::string shapeStr = "[";
    for (size_t i = 0U; i < shape.size(); i++) {
        IDE_CTRL_VALUE_WARN(shape[i] != 0U, return, "Shape[%zu] is 0, the shape dimension must be greater than 0.", i);
        IDE_CTRL_VALUE_WARN(
            totalNum <= (std::numeric_limits<size_t>::max() / shape[i]), return,
            "Shape product overflows size_t at shape[%zu]=%zu, current product %zu, max allowed is %zu.", i, shape[i],
            totalNum, std::numeric_limits<size_t>::max() / shape[i]);
        totalNum *= shape[i];
        shapeStr += std::to_string(shape[i]);
        if (i + 1 < shape.size()) {
            shapeStr += ", ";
        } else {
            shapeStr += "]";
        }
    }
    if (totalNum < actualDataNum) {
        printf("shape is %s, dumpSize is %zu, dumpSize is greater than shapeSize.\n", shapeStr.c_str(), actualDataNum);
        AdxDumpPrintTensorWithShape(tensorHead, shape, totalNum, totalNum);
    } else if (totalNum > actualDataNum) {
        printf("shape is %s, dumpSize is %zu, data is not enough.\n", shapeStr.c_str(), actualDataNum);
        AdxDumpPrintTensorWithShape(tensorHead, shape, totalNum, actualDataNum);
    } else {
        AdxDumpPrintTensorWithShape(tensorHead, shape, totalNum, actualDataNum);
    }
    return;
}

static void AdxDumpPrintTensorWithoutShape(const AdxDumpMessageHead* const tensorHead, const size_t dataNum)
{
    const auto& iter = ADX_PRINT_CALLS.find(static_cast<GeDataType>(tensorHead->dataType));
    if (iter != ADX_PRINT_CALLS.end()) {
        const uint8_t* const data = (const uint8_t*)(tensorHead) + sizeof(AdxDumpMessageHead);
        (iter->second)(static_cast<const void*>(data), dataNum);
    } else {
        const std::string dtype = AdumpToString((aclDataType)tensorHead->dataType);
        IDE_LOGW("Dump tensor doesn't support dtype of %s.", dtype.c_str());
    }
}

static void AdxPrintTensorInfo(const AdxDumpInfoHead* dumpHead, std::vector<size_t>& shape)
{
    IDE_LOGI("Dump tensor length %u bytes.", dumpHead->infoLen);
    if (static_cast<size_t>(dumpHead->infoLen) < sizeof(AdxDumpMessageHead)) {
        return;
    }

    const AdxDumpMessageHead* const tensorHead = (const AdxDumpMessageHead*)dumpHead->infoMsg;
    const std::string dtype = AdumpToString((aclDataType)tensorHead->dataType);
    const uint32_t actualDumpNum = tensorHead->rsv;
    uint16_t dtypeSize = 0U;
    const uint32_t dataType = tensorHead->dataType;
    GetDataTypeSize(dataType, dtypeSize);
    if (dtypeSize == 0U) {
        IDE_LOGW("Dump tensor doesn't support dtype of %s.", dtype.c_str());
        return;
    }
    const size_t dataLen = static_cast<size_t>(dumpHead->infoLen) - sizeof(AdxDumpMessageHead);
    const size_t maxDataNum = dataLen / dtypeSize;
    const size_t actualDataNum = (actualDumpNum == 0U) ? maxDataNum : static_cast<size_t>(actualDumpNum);
    IDE_CTRL_VALUE_WARN(
        actualDataNum <= maxDataNum, return, "Dump tensor element count %zu exceeds available element count %zu.",
        actualDataNum, maxDataNum);
    const auto& positionIter = POSITION_MAP.find(tensorHead->position);
    const std::string position =
        (positionIter != POSITION_MAP.end()) ? positionIter->second : std::to_string(tensorHead->position);
    const std::string addrToHex = AdxToHex(tensorHead->addr);
    std::cout << "DumpTensor: desc=" << std::dec << tensorHead->desc << ", addr=" << addrToHex;
    std::cout << ", data_type=" << dtype << ", position=" << position << ", dump_size=" << actualDataNum << std::endl;
    IDE_LOGI(
        "DumpTensor: desc=%u, addr=%s, data_type=%s, position=%s, dump_size=%zu.", tensorHead->desc, addrToHex.c_str(),
        dtype.c_str(), position.c_str(), actualDataNum);

    if (!shape.empty()) {
        AdxDumpJugdeShape(shape, actualDataNum, tensorHead);
        shape = {};
    } else {
        AdxDumpPrintTensorWithoutShape(tensorHead, actualDataNum);
    }
}

static void AdxPrintToLog(std::string& printInfo, const bool isAssert)
{
    const size_t strLength = printInfo.size();
    for (size_t i = 0; i < strLength; i += ADX_MAX_LOG_LENGTH) {
        const size_t subInfoLen = (i + ADX_MAX_LOG_LENGTH) > strLength ? (strLength - i) : ADX_MAX_LOG_LENGTH;
        if (isAssert) {
            IDE_LOGE("%s", printInfo.substr(i, subInfoLen).c_str());
        } else {
            IDE_LOGI("PrintInfo: %s", printInfo.substr(i, subInfoLen).c_str());
        }
    }
}

static std::string AdxGetFormat(const char* format)
{
    std::string temp;
    if ((*format) == 'l') {
        temp += std::string(format, 1);
        format++;
        if (((*format) != '\0') && ((*format) == 'l')) {
            temp += std::string(format, 1);
            format++;
            if ((*format) != '\0') {
                temp += std::string(format, 1);
                return temp;
            }
        } else if ((*format) != '\0') {
            temp += std::string(format, 1);
            return temp;
        }
    }
    temp += std::string(format, 1);
    return temp;
}

static void AdxPrint(
    const char* format, const uint8_t* paramBegin, const size_t maxLen, const size_t paramNum, const bool isAssert)
{
    size_t paramIndex = 0U;
    std::string printInfo = "";
    while ((*format) != '\0') {
        if ((*format) == '%') {
            format++;
            if (*format == '\0') {
                std::cout << '%';
                printInfo += '%';
                break;
            }
            const std::string& tempFormat = AdxGetFormat(format);
            const auto& iter = ADX_PRINT_FORMAT_CALLS.find(tempFormat);
            if (iter != ADX_PRINT_FORMAT_CALLS.end()) {
                paramIndex++;
                if (paramIndex >= paramNum) {
                    IDE_LOGW(
                        "Dump print formatting num %zu too much, must be smaller than %zu", paramIndex + 1U, paramNum);
                    break;
                }
                (iter->second)(paramBegin, printInfo, paramIndex, maxLen);
                // if条件进来，ADX_PRINT_FORMAT_CALLS中存在tempFormat，size必不为0
                format += tempFormat.size() - 1;
            } else {
                IDE_LOGW("Dump print format %s is illegal.", tempFormat.c_str());
                (void)printf("%%");
                (void)printf("%s", tempFormat.c_str());
                printInfo += "%" + tempFormat;
            }
        } else {
            std::cout << *format;
            printInfo += *format;
        }
        format++;
    }
    AdxPrintToLog(printInfo, isAssert);
}

static void AdxPrintPrintInfo(const AdxDumpInfoHead* dumpHead, const bool isAssert)
{
    IDE_LOGD("Get dump print data length[%u bytes].", dumpHead->infoLen);
    const size_t infoLen = static_cast<size_t>(dumpHead->infoLen);
    IDE_CTRL_VALUE_WARN(
        infoLen >= ADX_PRINT_ARG_LEN, return,
        "Dump print info length %u bytes is invalid, it must be at least %zu bytes.", dumpHead->infoLen,
        ADX_PRINT_ARG_LEN);

    const size_t strOffset = *((const size_t*)dumpHead->infoMsg);
    IDE_CTRL_VALUE_WARN(
        (strOffset >= ADX_PRINT_ARG_LEN) && (strOffset < infoLen), return,
        "Dump print string offset %zu is invalid, it must be in range [%zu, %zu).", strOffset, ADX_PRINT_ARG_LEN,
        infoLen);

    const size_t argsNum = strOffset / ADX_PRINT_ARG_LEN;
    const char* str = (const char*)(dumpHead->infoMsg + strOffset);
    const size_t maxStrLen = infoLen - strOffset;
    const size_t strLen = strnlen(str, maxStrLen);

    IDE_LOGD("Get print str len[%zu bytes]", strLen);
    IDE_CTRL_VALUE_WARN(
        strLen < maxStrLen, return, "Dump print string is not terminated within info length %zu bytes.", maxStrLen);
    AdxPrint(str, (const uint8_t*)dumpHead->infoMsg, static_cast<size_t>(dumpHead->infoLen), argsNum, isAssert);
}

static void AdxGetShapeInfo(const AdxDumpInfoHead* dumpHead, std::vector<size_t>& shape)
{
    shape = {};
    IDE_CTRL_VALUE_WARN(
        static_cast<size_t>(dumpHead->infoLen) >= sizeof(AdxDumpShapeMessageHead), return,
        "Dump shape length %u bytes is invalid, it must be at least %zu bytes.", dumpHead->infoLen,
        sizeof(AdxDumpShapeMessageHead));

    const AdxDumpShapeMessageHead* const shapeHead = (const AdxDumpShapeMessageHead*)dumpHead->infoMsg;
    IDE_CTRL_VALUE_WARN(
        shapeHead->dim <= cce::runtime::RT_DUMP_SHAPE_MAX_SIZE, return,
        "Dump shape dimension %u is invalid, it must not exceed %u.", shapeHead->dim,
        cce::runtime::RT_DUMP_SHAPE_MAX_SIZE);

    for (size_t i = 0U; i < shapeHead->dim; i++) {
        shape.push_back(shapeHead->shape[i]);
    }
}

static void AdxPrintPrint(const AdxDumpInfoHead* dumpHead, const bool isAssert, std::vector<size_t>& shapeInfo)
{
    if (!isAssert) {
        if (dumpHead->type == AdxDumpType::DUMP_SCALAR) {
            AdxPrintPrintInfo(dumpHead, isAssert);
        } else if (dumpHead->type == AdxDumpType::DUMP_TENSOR) {
            AdxPrintTensorInfo(dumpHead, shapeInfo);
        } else if (dumpHead->type == AdxDumpType::DUMP_SHAPE) {
            AdxGetShapeInfo(dumpHead, shapeInfo);
        }
    } else {
        if (dumpHead->type == AdxDumpType::DUMP_ASSERT) {
            AdxPrintPrintInfo(dumpHead, isAssert);
        }
    }
}

static std::string AdxGetCoreType(const uint8_t coreType, const uint8_t mixFlag)
{
    IDE_LOGD("DumpMeta: coreType is %u, mixFlag is %u.", coreType, mixFlag);
    static const std::map<uint8_t, std::string> CORE_TYPE_MAP{{1, "AIC"}, {2, "AIV"}};
    std::string strCoreType;
    if (mixFlag == 0U) {
        const auto& iter = CORE_TYPE_MAP.find(coreType);
        if (iter != CORE_TYPE_MAP.end()) {
            strCoreType = iter->second;
        }
    } else {
        strCoreType = "MIX";
    }
    return strCoreType;
}

static bool AdxPrintTimeStampInfo(const AdxDumpInfoHead* dumpHead, MsprofAicTimeStampInfo* timeStampInfo)
{
    IDE_CTRL_VALUE_WARN(
        static_cast<size_t>(dumpHead->infoLen) >= ADX_TIMESTAMP_INFO_LEN, return false,
        "Timestamp info length %u bytes is invalid, it must be at least %zu bytes.", dumpHead->infoLen,
        ADX_TIMESTAMP_INFO_LEN);

    const uint8_t* info = (const uint8_t*)(dumpHead->infoMsg);
    timeStampInfo->descId = *(reinterpret_cast<const uint32_t*>(info));
    info += sizeof(uint32_t);
    uint32_t rsv = *(reinterpret_cast<const uint32_t*>(info));
    info += sizeof(uint32_t);
    timeStampInfo->syscyc = *(reinterpret_cast<const uint64_t*>(info));
    info += sizeof(uint64_t);
    timeStampInfo->curPc = *(reinterpret_cast<const uint64_t*>(info));

    if (!g_adxPrintConfigFlag.load(std::memory_order_relaxed)) {
        (void)printf(
            "descId is %u, rsv is %u, timeStamp is %" PRIu64 ", pcPtr is %" PRIu64 ".\n", timeStampInfo->descId, rsv,
            timeStampInfo->syscyc, timeStampInfo->curPc);
    }
    IDE_LOGI(
        "descId is %u, rsv is %u, timeStamp is %" PRIu64 ", pcPtr is %" PRIu64 ".", timeStampInfo->descId, rsv,
        timeStampInfo->syscyc, timeStampInfo->curPc);
    return true;
}

static void AdxPrintHeadInfo(const uint8_t* blockData, const char* opType, const bool isAssert)
{
    const AdxBlockInfo* blockInfo = (const AdxBlockInfo*)(blockData);
    const std::string magicToHex = AdxToHex(blockInfo->magic);
    const AdxDumpMeta* dumpMeta = (const AdxDumpMeta*)(blockData + sizeof(AdxBlockInfo));
    const std::string coreTypeId = AdxGetCoreTypeId(blockInfo->core, dumpMeta->coreType);
    const std::string coreType = AdxGetCoreType(dumpMeta->coreType, dumpMeta->mixFlag);
    if (!isAssert) {
        std::cout << "opType=" << opType << ", ";
        IDE_LOGI("PrintInfo: opType=%s", opType);
    }
    if (blockInfo->rsv == ADX_OFF_LIMIT_RSV) {
        std::cout << "Remain block space is not enough, printing information may be incomplete!" << std::endl;
        IDE_LOGI("PrintInfo: Remain block space is not enough, printing information may be incomplete!");
    }
    std::cout << "DumpHead: " << coreTypeId << ", CoreType=" << coreType << ", block dim=" << dumpMeta->blockDim;
    std::cout << ", total_block_num=" << blockInfo->blockNum;
    std::cout << ", block_remain_len=" << blockInfo->remainLen << ", block_initial_space=" << blockInfo->len;
    std::cout << ", rsv=" << blockInfo->rsv << ", magic=" << magicToHex;
    std::cout << std::endl;
    IDE_LOGI(
        "PrintInfo: DumpHead: %s, CoreType=%s, block dim=%d, "
        "total_block_num=%u, block_remain_len=%u, block_initial_space=%u, rsv=%u, magic=%s",
        coreTypeId.c_str(), coreType.c_str(), dumpMeta->blockDim, blockInfo->blockNum, blockInfo->remainLen,
        blockInfo->len, blockInfo->rsv, magicToHex.c_str());
}

static void AdxPrintSimtHeadInfo(const uint8_t* blockData, const char* opType)
{
    const AdxBlockInfo* blockInfo = Adx::SysUtils::ReinterpretCast<const AdxBlockInfo, const uint8_t>(blockData);
    const std::string magicToHex = AdxToHex(blockInfo->magic);
    const AdxSimtDumpMeta* dumpMeta =
        Adx::SysUtils::ReinterpretCast<const AdxSimtDumpMeta, const uint8_t>(blockData + sizeof(AdxBlockInfo));
    const uint32_t threadId = dumpMeta->threadId;

    std::cout << "opType=" << opType << ", blockId=" << blockInfo->core << ", threadId=" << threadId << std::endl;
    if (threadId == 0) {
        IDE_LOGD(
            "Simt print info: opType=%s, blockId: %d, threadId=%d, "
            "total_block_num=%u, block_remain_len=%u, block_initial_space=%u, rsv=%u, magic=%s",
            opType, blockInfo->core, threadId, blockInfo->blockNum, blockInfo->remainLen, blockInfo->len,
            blockInfo->rsv, magicToHex.c_str());
    }

    if (blockInfo->rsv == ADX_OFF_LIMIT_RSV) {
        std::cout << "Remain block space is not enough, printing information may be incomplete!" << std::endl;
        IDE_LOGI("Simt print info: Remain block space is not enough, printing information may be incomplete!");
    }
}

static void AdxPrintBlockInfo(
    const uint8_t* blockData, size_t blockDataLen, const char* opType, const bool isAssert,
    std::vector<MsprofAicTimeStampInfo>& timeStampInfo)
{
    const AdxBlockInfo* blockInfo = (const AdxBlockInfo*)(blockData);
    const size_t maxDataLen = blockDataLen - sizeof(AdxBlockInfo) - sizeof(AdxDumpMeta);
    if (static_cast<size_t>(blockInfo->remainLen) > maxDataLen) {
        IDE_LOGW(
            "Block info remaining length %u bytes is invalid; it must not exceed %zu bytes.", blockInfo->remainLen,
            maxDataLen);
        return;
    }

    bool flag = false;
    const uint8_t* beginAddr = blockData + sizeof(AdxBlockInfo) + sizeof(AdxDumpMeta);
    const size_t dataLen = maxDataLen - static_cast<size_t>(blockInfo->remainLen);
    size_t offset = 0UL;
    std::vector<size_t> shape;
    while ((offset + sizeof(AdxDumpInfoHead)) <= dataLen) {
        auto dumpHead = (const AdxDumpInfoHead*)(beginAddr + offset);
        if ((!flag) && ((dumpHead->type != AdxDumpType::DUMP_TIMESTAMP) ||
                        (!g_adxPrintConfigFlag.load(std::memory_order_relaxed)))) {
            AdxPrintHeadInfo(blockData, opType, isAssert);
            flag = true;
        }
        offset += sizeof(AdxDumpInfoHead);
        offset += static_cast<size_t>(dumpHead->infoLen); // uint32转为size_t的，大小范围一定不会发生反转
        if (offset > dataLen) {
            IDE_LOGW(
                "Dump data info length %u bytes is illegal, offset %zu exceeds dataLen %zu bytes.", dumpHead->infoLen,
                offset, dataLen);
            return;
        }

        if ((dumpHead->type == AdxDumpType::DUMP_TIMESTAMP) && !isAssert) {
            MsprofAicTimeStampInfo timeInfo{};
            timeInfo.blockId = blockInfo->core;
            if (AdxPrintTimeStampInfo(dumpHead, &timeInfo)) {
                timeStampInfo.push_back(timeInfo);
            }
        } else {
            // 获取到shape信息时, 按照shape打印tensor
            AdxPrintPrint(dumpHead, isAssert, shape);
        }
    }
    return;
}

static void AdxPrintSimtBlockInfo(const uint8_t* blockData, size_t blockDataLen, const char* opType)
{
    const AdxBlockInfo* blockInfo = Adx::SysUtils::ReinterpretCast<const AdxBlockInfo, const uint8_t>(blockData);
    const size_t maxDataLen = blockDataLen - sizeof(AdxBlockInfo) - sizeof(AdxSimtDumpMeta);
    if (static_cast<size_t>(blockInfo->remainLen) > maxDataLen) {
        IDE_LOGW(
            "Block info remaining length %u bytes is invalid; it must not exceed %zu bytes.", blockInfo->remainLen,
            maxDataLen);
        return;
    }

    const uint8_t* beginAddr = blockData + sizeof(AdxBlockInfo) + sizeof(AdxSimtDumpMeta);
    const size_t dataLen = maxDataLen - static_cast<size_t>(blockInfo->remainLen);
    size_t offset = 0UL;

    if ((offset + sizeof(AdxDumpInfoHead)) <= dataLen) {
        AdxPrintSimtHeadInfo(blockData, opType);
    }

    while ((offset + sizeof(AdxDumpInfoHead)) <= dataLen) {
        auto dumpHead = Adx::SysUtils::ReinterpretCast<const AdxDumpInfoHead, const uint8_t>(beginAddr + offset);

        offset += sizeof(AdxDumpInfoHead);
        offset += static_cast<size_t>(dumpHead->infoLen);
        if (offset > dataLen) {
            IDE_LOGW(
                "Dump data info len(%u bytes) is illegal, offset %zu exceeds dataLen %zu bytes.", dumpHead->infoLen,
                offset, dataLen);
            return;
        }

        if (dumpHead->type != AdxDumpType::DUMP_SIMT) {
            IDE_LOGW("Dump type(%u) is not DUMP_SIMT, just skip", dumpHead->type);
            continue;
        }

        AdxPrintPrintInfo(dumpHead, false);
    }
}

static void AdxPrintDumpdata(
    const std::vector<uint8_t>& printData, size_t dumpWorkSpaceSize, const char* opType, const bool isAssert,
    std::vector<MsprofAicTimeStampInfo>& timeStampInfo)
{
    IDE_CTRL_VALUE_WARN(
        dumpWorkSpaceSize >= sizeof(AdxBlockInfo), return,
        "Dump workspace size %zu bytes is too small for block header, expected at least %zu bytes.", dumpWorkSpaceSize,
        sizeof(AdxBlockInfo));
    IDE_CTRL_VALUE_WARN(
        printData.size() >= sizeof(AdxBlockInfo), return,
        "Dump workspace buffer size %zu bytes is too small for block header, expected at least %zu bytes.",
        printData.size(), sizeof(AdxBlockInfo));

    const uint8_t* const addr = printData.data();
    const AdxBlockInfo* blockInfo = (const AdxBlockInfo*)(addr);

    size_t blockDataLen = blockInfo->len;
    IDE_LOGI("dumpWorkSpaceSize is %zu bytes, blockDataLen is %zu bytes.", dumpWorkSpaceSize, blockDataLen);
    if ((blockDataLen == 0U) || ((blockDataLen != ADX_MAX_STR_LEN) && (blockDataLen != ADX_ASSERT_LEN))) {
        const uint32_t* dataAddr = (const uint32_t*)printData.data();
        for (size_t i = 0U; (i + 4) < dumpWorkSpaceSize / sizeof(uint32_t); i++) { // magic和len隔了4个uint32_t
            if (*(dataAddr + i + 4) == ADX_DUMP_AND_PRINT_MAGIC_NUM) {             // magic和len隔了4个uint32_t
                blockDataLen = *(dataAddr + i);
                break;
            }
        }
    }

    IDE_LOGD("printType is %d, 1 is assert, 0 is printf, blockDataLen is %zu.", isAssert, blockDataLen);

    if ((blockDataLen != ADX_MAX_STR_LEN) && (blockDataLen != ADX_ASSERT_LEN)) {
        IDE_LOGE(
            "blockDataLen %zu bytes is illegal, it must be %zu or %zu bytes.", blockDataLen, ADX_MAX_STR_LEN,
            ADX_ASSERT_LEN);
        return;
    }

    size_t blockNum = AdxGetBlockNum();
    IDE_CTRL_VALUE_WARN(
        blockNum <= (dumpWorkSpaceSize / blockDataLen), return,
        "Dump block range is invalid, block count %zu with block length %zu exceeds workspace size %zu.", blockNum,
        blockDataLen, dumpWorkSpaceSize);
    for (size_t i = 0U; i < blockNum; i++) {
        const AdxBlockInfo* info = (const AdxBlockInfo*)(addr + blockDataLen * i);
        if (info->magic != ADX_DUMP_AND_PRINT_MAGIC_NUM) {
            IDE_LOGW(
                "Block info[%zu] is illegal, magic is %u, expected %u.", i, info->magic, ADX_DUMP_AND_PRINT_MAGIC_NUM);
            continue;
        }
        AdxPrintBlockInfo(addr + blockDataLen * i, blockDataLen, opType, isAssert, timeStampInfo);
    }

    if (!AdxEnableSimtDump(dumpWorkSpaceSize)) {
        return;
    }

    const uint8_t* const simtAddr = addr + blockNum * blockDataLen;
    IDE_CTRL_VALUE_WARN(
        dumpWorkSpaceSize - blockNum * blockDataLen >= sizeof(AdxBlockInfo), return,
        "Remaining workspace size %zu bytes is too small for SIMT block header, expected at least %zu bytes.",
        dumpWorkSpaceSize - blockNum * blockDataLen, sizeof(AdxBlockInfo));
    const AdxBlockInfo* simtBlockInfo = Adx::SysUtils::ReinterpretCast<const AdxBlockInfo, const uint8_t>(simtAddr);
    size_t simtBlockDataLen = simtBlockInfo->len;
    if (simtBlockDataLen != ADX_SIMT_PRINT_LEN) {
        IDE_LOGW(
            "Simt block info length %zu bytes is illegal, it must be %zu bytes.", simtBlockDataLen, ADX_SIMT_PRINT_LEN);
        return;
    }

    constexpr size_t ADX_SIMT_TOTAL_BLOCK_NUM = ADX_SIMT_BLOCK_NUM * ADX_SIMT_MAX_THREAD_NUM;
    IDE_CTRL_VALUE_WARN(
        ADX_SIMT_TOTAL_BLOCK_NUM <= ((dumpWorkSpaceSize - blockNum * blockDataLen) / simtBlockDataLen), return,
        "SIMT block range is invalid, block count %zu with block length %zu exceeds remaining workspace size %zu.",
        ADX_SIMT_TOTAL_BLOCK_NUM, simtBlockDataLen, dumpWorkSpaceSize - blockNum * blockDataLen);
    for (size_t i = 0U; i < ADX_SIMT_BLOCK_NUM; i++) {
        for (uint32_t j = 0U; j < ADX_SIMT_MAX_THREAD_NUM; j++) {
            uint32_t threadOffset = i * ADX_SIMT_MAX_THREAD_NUM + j;
            const AdxBlockInfo* info = Adx::SysUtils::ReinterpretCast<const AdxBlockInfo, const uint8_t>(
                simtAddr + simtBlockDataLen * threadOffset);

            if (info->magic != ADX_DUMP_AND_PRINT_MAGIC_NUM) {
                continue;
            }

            AdxPrintSimtBlockInfo(simtAddr + simtBlockDataLen * threadOffset, simtBlockDataLen, opType);
        }
    }
}

static rtError_t AdxGetWorkspaceData(
    void* printData, const void* workSpaceAddr, const size_t dumpWorkSpaceSize, aclrtStream stream,
    bool enableSync = true)
{
    int32_t timeout = GetStreamSynchronizeTimeout();
    if (enableSync) {
        auto rtRet = rtStreamSynchronizeWithTimeout(stream, timeout);
        if (rtRet != RT_ERROR_NONE) {
            IDE_LOGE("Synchronize stream failed, error code is %d.", rtRet);
            printf(
                "ERROR: Synchronize stream failed, error code is %d, please check plog for more information.\n", rtRet);
        }
    }
    auto rtRet = rtMemcpy(printData, dumpWorkSpaceSize, workSpaceAddr, dumpWorkSpaceSize, RT_MEMCPY_DEVICE_TO_HOST);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE(
            "Call rtMemcpy failed, ret: 0x%X, ori[%p], dts[%p], size[%lu bytes]. ", rtRet, workSpaceAddr, printData,
            dumpWorkSpaceSize);
    }
    return rtRet;
}

void AdxPrintWorkSpace(
    const void* workSpaceAddr, const size_t dumpWorkSpaceSize, aclrtStream stream, const char* opType,
    bool enableSync = true)
{
    if (Adx::IsCurrentDeviceCcDumpRestricted()) {
        return;
    }
    std::vector<uint8_t> printData(dumpWorkSpaceSize);
    if (AdxGetWorkspaceData(printData.data(), workSpaceAddr, dumpWorkSpaceSize, stream, enableSync) == RT_ERROR_NONE) {
        std::vector<MsprofAicTimeStampInfo> timeStampInfo;
        AdxPrintDumpdata(printData, dumpWorkSpaceSize, opType, false, timeStampInfo);
    }
}

void AdxPrintSetConfig(const Adx::AdumpPrintConfig& config)
{
    g_adxPrintConfigFlag.store(config.printEnable, std::memory_order_relaxed);
}

void AdxPrintTimeStamp(
    const void* workSpaceAddr, const size_t dumpWorkSpaceSize, aclrtStream stream, const char* opType,
    std::vector<MsprofAicTimeStampInfo>& timeStampInfo)
{
    if (Adx::IsCurrentDeviceCcDumpRestricted()) {
        return;
    }
    std::vector<uint8_t> printData(dumpWorkSpaceSize);
    if (AdxGetWorkspaceData(printData.data(), workSpaceAddr, dumpWorkSpaceSize, stream, true) == RT_ERROR_NONE) {
        AdxPrintDumpdata(printData, dumpWorkSpaceSize, opType, false, timeStampInfo);
    }
}

static bool AdxGetWorkspaceInfoForAssert(
    rtExceptionArgsInfo_t& argsInfo, rtArgsSizeInfo& sizeInfo, void** workSpaceAddr, uint64_t& workSpaceSize)
{
    uint64_t* infoAddr = reinterpret_cast<uint64_t*>(sizeInfo.infoAddr); // atomic
    IDE_LOGD("rtArgsSizeInfo is %p.", infoAddr);
    if (infoAddr == nullptr) {
        IDE_LOGW("Get sizeInfo addr is nullptr, unable to resolve assert info.");
        return false;
    }
    const uint64_t* infoEnd = Adx::g_chunk + Adx::RING_CHUNK_SIZE + Adx::MAX_TENSOR_NUM;
    infoAddr++;
    uint64_t addrNum = *infoAddr;
    bool hasFftsAddr = false;
    hasFftsAddr = (((*infoAddr) >> ADX_FFTS_ADDR_OFFSET) == 1ULL) ? true : false;
    // 标记ffts地址
    if (hasFftsAddr) {
        addrNum &= ADX_INPUT_NUM_MASK;
    }
    infoAddr++;
    uint64_t offset = 0U;
    bool hasWorkSpaceSizeFlag = false;
    for (size_t i = 0; i < addrNum; i++) {
        IDE_CTRL_VALUE_WARN(
            infoAddr < infoEnd, return false, "Assert size info metadata[%p] exceeds the valid range [%p, %p].",
            infoAddr, Adx::g_chunk, infoEnd);
        // 标记workspace
        if (((*infoAddr) >> ADX_SIZE_BITS_OFFSET) == ADX_WORKSPACE_SIZE_FLAG) {
            workSpaceSize = (*infoAddr) & ADX_SIZE_MASK;
            hasWorkSpaceSizeFlag = true;
            break;
        }
        // 标记动态输入个数
        if (((*infoAddr) >> ADX_SIZE_BITS_OFFSET) == ADX_DYNAMIC_INPUT_FLAG) {
            uint64_t dynamicTensorNum = (*infoAddr) & ADX_SIZE_MASK;
            IDE_LOGD("[Assert] Get dynamicTensorNum is %lu.", dynamicTensorNum);
            IDE_CTRL_VALUE_WARN(
                dynamicTensorNum <= static_cast<uint64_t>(infoEnd - infoAddr - 1U), return false,
                "Assert dynamic input count[%lu] exceeds the valid metadata range, max allowed is %lu.",
                dynamicTensorNum, static_cast<uint64_t>(infoEnd - infoAddr - 1U));
            infoAddr += dynamicTensorNum;
        }
        offset += 1;
        ++infoAddr;
    }
    if (!hasWorkSpaceSizeFlag) {
        return false;
    }
    IDE_CTRL_VALUE_WARN(argsInfo.argAddr != nullptr, return false, "Assert argument address is nullptr.");
    const uint64_t argOffset = offset + (hasFftsAddr ? 1U : 0U);
    const uint64_t maxArgOffset = argsInfo.argsize / sizeof(uint64_t);
    IDE_CTRL_VALUE_WARN(
        argOffset < maxArgOffset, return false,
        "Assert workspace argument offset[%lu] exceeds argument size[%u] bytes, valid slot offset must be less than "
        "%lu.",
        argOffset, argsInfo.argsize, maxArgOffset);
    // 获取workspace地址  argsInfo.argAddr args的首地址
    uint64_t* argsAddr = static_cast<uint64_t*>(argsInfo.argAddr) + argOffset;

    auto rtRet = rtMemcpy(workSpaceAddr, sizeof(uint64_t), argsAddr, sizeof(uint64_t), RT_MEMCPY_DEVICE_TO_HOST);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE(
            "Call rtMemcpy failed, ret: 0x%X, ori[%p], dts[%p], size[%lu bytes].", rtRet, argsAddr, workSpaceAddr,
            sizeof(uint64_t));
        return false;
    }
    return true;
}

static void AdxPrintAssert(const void* workSpaceAddr, const size_t dumpWorkSpaceSize)
{
    IDE_LOGD("[Assert] workSpaceAddr[%p], dumpWorkSpaceSize[%llu].", workSpaceAddr, dumpWorkSpaceSize);
    std::vector<uint8_t> printData(dumpWorkSpaceSize);
    auto rtRet =
        rtMemcpy(printData.data(), dumpWorkSpaceSize, workSpaceAddr, dumpWorkSpaceSize, RT_MEMCPY_DEVICE_TO_HOST);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGW("Call rtMemcpy failed, ret: 0x%X", rtRet);
        return;
    }
    std::vector<MsprofAicTimeStampInfo> timeStampInfo;
    AdxPrintDumpdata(printData, dumpWorkSpaceSize, "", true, timeStampInfo);
}

static bool AdxGetFftsWorkspaceInfoForAssert(
    uint16_t contextId, rtExceptionArgsInfo_t& argsInfo, rtArgsSizeInfo& sizeInfos, void** workSpaceAddr,
    uint64_t& workSpaceSize)
{
    constexpr uint32_t contextBeginIndex = 2U; // 2 is atomic + totalSize
    uint64_t* sizeInfo = reinterpret_cast<uint64_t*>(sizeInfos.infoAddr);
    IDE_LOGD("rtArgsSizeInfo is %p.", sizeInfo);
    if (sizeInfo == nullptr) {
        IDE_LOGW("Get sizeInfo addr is nullptr, unable to resolve assert info.");
        return false;
    }
    const uint64_t* infoEnd = Adx::g_chunk + Adx::RING_CHUNK_SIZE + Adx::MAX_TENSOR_NUM;
    const uint64_t totalContextSizeNum = sizeInfo[1];
    IDE_CTRL_VALUE_WARN(
        totalContextSizeNum <= static_cast<uint64_t>(infoEnd - sizeInfo - contextBeginIndex), return false,
        "FFTS+ slot count[%lu] exceeds the valid metadata range, max allowed is %lu.", totalContextSizeNum,
        static_cast<uint64_t>(infoEnd - sizeInfo - contextBeginIndex));

    const uint64_t* currentContext = sizeInfo + contextBeginIndex;
    const uint64_t* recordEnd = currentContext + totalContextSizeNum;
    const uint64_t* contextInputBegin = nullptr;
    const uint64_t* contextEnd = nullptr;
    uint64_t contextArgsSize = 0U;
    while (currentContext < recordEnd) {
        IDE_CTRL_VALUE_WARN(
            recordEnd - currentContext >= 3, return false,
            "FFTS+ context metadata has insufficient header space, remaining %lu slots, expected at least 3.",
            static_cast<uint64_t>(recordEnd - currentContext));
        const uint64_t inputNum = currentContext[2] & ADX_INPUT_NUM_MASK;
        IDE_CTRL_VALUE_WARN(
            inputNum <= static_cast<uint64_t>(recordEnd - currentContext - 3U), return false,
            "FFTS+ input count[%lu] exceeds the valid metadata range, max allowed is %lu.", inputNum,
            static_cast<uint64_t>(recordEnd - currentContext - 3U));
        const uint64_t* currentContextEnd = currentContext + 3U + inputNum;
        if (currentContext[0] == contextId) {
            contextArgsSize = currentContext[1];
            contextInputBegin = currentContext + 3U;
            contextEnd = currentContextEnd;
            break;
        }
        currentContext = currentContextEnd;
    }
    IDE_CTRL_VALUE_WARN(
        contextInputBegin != nullptr, return false, "FFTS+ context[%u] is not found in size info.", contextId);

    uint64_t offset = 0U;
    const uint64_t* infoAddr = contextInputBegin;
    bool hasWorkSpaceSizeFlag = false;
    while (infoAddr < contextEnd) {
        // 标记workspace
        if (((*infoAddr) >> ADX_SIZE_BITS_OFFSET) == ADX_WORKSPACE_SIZE_FLAG) {
            workSpaceSize = (*infoAddr) & ADX_SIZE_MASK;
            hasWorkSpaceSizeFlag = true;
            break;
        }
        // 标记动态输入个数
        if (((*infoAddr) >> ADX_SIZE_BITS_OFFSET) == ADX_DYNAMIC_INPUT_FLAG) {
            uint64_t dynamicTensorNum = (*infoAddr) & ADX_SIZE_MASK;
            IDE_LOGD("[Assert] Get dynamicTensorNum is %lu.", dynamicTensorNum);
            IDE_CTRL_VALUE_WARN(
                dynamicTensorNum <= static_cast<uint64_t>(contextEnd - infoAddr - 1U), return false,
                "FFTS+ dynamic input count[%lu] exceeds the context range, max allowed is %lu.", dynamicTensorNum,
                static_cast<uint64_t>(contextEnd - infoAddr - 1U));
            infoAddr += dynamicTensorNum;
        }
        offset += 1;
        ++infoAddr;
    }
    IDE_LOGD("[Assert] context input offset is %lu, total slot count is %lu.", offset, totalContextSizeNum);
    if (!hasWorkSpaceSizeFlag) {
        IDE_LOGE("[Assert] not find workSpaceSize.");
        return false;
    }

    IDE_CTRL_VALUE_WARN(argsInfo.argAddr != nullptr, return false, "FFTS+ argument address is nullptr.");
    IDE_CTRL_VALUE_WARN(
        offset < contextArgsSize / sizeof(uint64_t), return false,
        "FFTS+ workspace argument offset[%lu] exceeds argument size[%lu] bytes, valid slot offset must be less than "
        "%lu.",
        offset, contextArgsSize, contextArgsSize / sizeof(uint64_t));
    // 获取workspace地址  argsInfo.argAddr args的首地址
    uint64_t* argsAddr = static_cast<uint64_t*>(argsInfo.argAddr) + offset;
    auto rtRet = rtMemcpy(workSpaceAddr, sizeof(uint64_t), argsAddr, sizeof(uint64_t), RT_MEMCPY_DEVICE_TO_HOST);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE(
            "Call rtMemcpy failed, ret: 0x%X, ori[%p], dts[%p], size[%lu].", rtRet, argsAddr, workSpaceAddr,
            sizeof(uint64_t));
        return false;
    }
    return true;
}

bool AdxCheckAtomicIndex(const rtExceptionArgsInfo_t& exceptionArgsInfo)
{
    if (exceptionArgsInfo.sizeInfo.infoAddr == nullptr) {
        IDE_LOGE("infoAddr is null");
        return false;
    }

    uint64_t* sizeInfo = static_cast<uint64_t*>(exceptionArgsInfo.sizeInfo.infoAddr);
    if (sizeInfo < Adx::g_chunk || sizeInfo > (Adx::g_chunk + Adx::RING_CHUNK_SIZE - 1)) {
        IDE_LOGE("[Assert] the size info[%p] address may out of the chunk[%p] address range.", sizeInfo, Adx::g_chunk);
        return false;
    }
    if (sizeInfo[0] != exceptionArgsInfo.sizeInfo.atomicIndex) {
        IDE_LOGE(
            "[Dump][Exception] args exception atomic index between %llu and %llu is different.", sizeInfo[0],
            exceptionArgsInfo.sizeInfo.atomicIndex);
        return false;
    }
    return true;
}

void AdxAssertCallBack(rtExceptionInfo_t* exceptionInfo)
{
    bool fastRecovery = false;
    uint32_t timeout = 0U;
    const auto* plat = Adx::ExceptionDumpManager::Get();
    if ((plat == nullptr) || plat->IsSupportFastRecovery()) {
        rtError_t ret = rtGetOpExecuteTimeoutV2(&timeout);
        if (ret != ACL_RT_SUCCESS) {
            IDE_LOGE("Get operator timeout failed, ret: %d", ret);
        } else {
            IDE_LOGI("Get operator timeout %ums", timeout);
            fastRecovery = (timeout < TIMEOUT_THRESHOLD);
        }
    }

    int32_t deviceId = -1;
    if (exceptionInfo != nullptr) {
        deviceId = static_cast<int32_t>(exceptionInfo->deviceid);
    } else if (!Adx::GetCurrentDeviceId(deviceId)) {
        deviceId = -1;
    }
    if (Adx::IsCcDumpRestricted(deviceId)) {
        return;
    }

    if (fastRecovery) {
        IDE_LOGI(
            "Operator timeout %ums, enable fast recovery, skip parsing printf/assert/DumpTensor content.", timeout);
        return;
    }

    void* workSpaceAddr = nullptr;
    uint64_t dumpWorkSpaceSize = 0U;
    bool res = false;
    if (exceptionInfo != nullptr) {
        rtExceptionExpandType_t exceptionTaskType = exceptionInfo->expandInfo.type;
        rtExceptionArgsInfo_t exceptionArgsInfo{};
        if (exceptionTaskType == RT_EXCEPTION_AICORE) {
            exceptionArgsInfo = exceptionInfo->expandInfo.u.aicoreInfo.exceptionArgs;
        } else if (exceptionTaskType == RT_EXCEPTION_FFTS_PLUS) {
            exceptionArgsInfo = exceptionInfo->expandInfo.u.fftsPlusInfo.exceptionArgs;
        } else if (exceptionTaskType == RT_EXCEPTION_FUSION) {
            exceptionArgsInfo = exceptionInfo->expandInfo.u.fusionInfo.u.aicoreCcuInfo.exceptionArgs;
        } else {
            IDE_LOGW("Exception type[%d] is not supported.", static_cast<int32_t>(exceptionTaskType));
            return;
        }

        if (!AdxCheckAtomicIndex(exceptionArgsInfo)) {
            return;
        }

        if (exceptionTaskType == RT_EXCEPTION_FFTS_PLUS) {
            IDE_LOGD("[Assert] opType is mix fftsplus.");
            res = AdxGetFftsWorkspaceInfoForAssert(
                exceptionInfo->expandInfo.u.fftsPlusInfo.contextId, exceptionArgsInfo, exceptionArgsInfo.sizeInfo,
                &workSpaceAddr, dumpWorkSpaceSize);
        } else {
            res = AdxGetWorkspaceInfoForAssert(
                exceptionArgsInfo, exceptionArgsInfo.sizeInfo, &workSpaceAddr, dumpWorkSpaceSize);
        }
        if (res) {
            AdxPrintAssert(workSpaceAddr, dumpWorkSpaceSize);
            return;
        }
    }
}
#ifdef __cplusplus
}
#endif
