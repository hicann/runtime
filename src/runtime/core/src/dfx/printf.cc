/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "common/enum_log.hpp"
#include "common/driver_enum_desc.hpp"
#include "runtime/base.h"
#include "printf.hpp"
#include "prof_ctrl_callback_manager.hpp"
#include "kernel_dfx_info.hpp"

#include <sstream>
#include <string>
#include <unordered_map>

#include "context.hpp"
#include "runtime.hpp"
#include "fp16_t.h"
#include "bfloat16.h"
#include "runtime_hifloat.h"
#include "runtime/rt_inner_dfx.h"
#include "npu_driver.hpp"
#include "device.hpp"
#include "parse_kernel_dfx_info.hpp"

namespace cce {
namespace runtime {
namespace {
constexpr uint16_t MAGIC_NUM = 0xAE86U;
constexpr uint32_t PRINT_ARG_LEN = 8U;
constexpr uint32_t RESV_LEN = 8U;
constexpr uint32_t RESV_LEN_SIMT = 40U;
constexpr uint32_t PRINT_MSG_LEN_OFFSET = 12U;
constexpr uint32_t SIMT_PRINT_MSG_LEN_OFFSET = 44U;
constexpr size_t MAX_LOG_LENGTH = 256U;
constexpr uint16_t INT16_SIZE = 2U;
constexpr uint16_t INT32_SIZE = 4U;
constexpr uint16_t INT64_SIZE = 8U;
constexpr size_t ONE_LINE_NUM = 30U;
constexpr uint32_t CORE_NUMBER_MAX = 1024U;

constexpr uint32_t GE_DT_FLOAT = 0U;
constexpr uint32_t GE_DT_FLOAT16 = 1U;
constexpr uint32_t GE_DT_INT8 = 2U;
constexpr uint32_t GE_DT_INT32 = 3U;
constexpr uint32_t GE_DT_UINT8 = 4U;
constexpr uint32_t GE_DT_INT16 = 6U;
constexpr uint32_t GE_DT_UINT16 = 7U;
constexpr uint32_t GE_DT_UINT32 = 8U;
constexpr uint32_t GE_DT_INT64 = 9U;
constexpr uint32_t GE_DT_UINT64 = 10U;
constexpr uint32_t GE_DT_DOUBLE = 11U;
constexpr uint32_t GE_DT_BOOL = 12U;
constexpr uint32_t GE_DT_STRING = 13U;
constexpr uint32_t GE_DT_COMPLEX64 = 16U;
constexpr uint32_t GE_DT_COMPLEX128 = 17U;
constexpr uint32_t GE_DT_BF16 = 27U;
constexpr uint32_t GE_DT_HIFLOAT8 = 34U;
constexpr uint32_t GE_DT_FLOAT8_E5M2 = 35U;
constexpr uint32_t GE_DT_FLOAT8_E4M3FN = 36U;
constexpr uint32_t GE_DT_FLOAT8_E8M0 = 37U;

bool IsDumpSimdBlockInfo[CORE_NUMBER_MAX]{false};
bool IsDumpSimtBlockInfo = false;
bool IsDumpAicpuBlockInfo = false;

template <typename T>
std::string ToHex(T num)
{
    std::stringstream stream;
    stream << std::hex << num;
    return stream.str();
}

inline int32_t ConvertToStd(uint8_t data) { return static_cast<int32_t>(data); }

inline int32_t ConvertToStd(int8_t data) { return static_cast<int32_t>(data); }

template <typename T>
inline T ConvertToStd(const T& data)
{
    return data;
}

inline float ConvertToStd(const cce::runtime::fp16_t& data) { return data.toFloat(); }

inline float ConvertToStd(cce::runtime::BFloat16 data) { return data.GetValue(); }

inline float ConvertToStd(cce::runtime::HiFloat8 data) { return data.GetValue(); }

inline float ConvertToStd(cce::runtime::Fp8E5M2 data) { return data.GetValue(); }

inline float ConvertToStd(cce::runtime::Fp8E4M3 data) { return data.GetValue(); }

inline float ConvertToStd(cce::runtime::Fp8E8M0 data) { return data.GetValue(); }

enum class DumpTensorPosition : uint16_t { GM = 0, UB, L1, L0A, L0B, L0C, BIAS, FIXBUF, REG, MAX };

const std::unordered_map<uint16_t, std::string> POSITION_MAP = {
    {static_cast<uint16_t>(DumpTensorPosition::GM), "GM"},
    {static_cast<uint16_t>(DumpTensorPosition::UB), "UB"},
    {static_cast<uint16_t>(DumpTensorPosition::L1), "L1"},
    {static_cast<uint16_t>(DumpTensorPosition::L0A), "L0A"},
    {static_cast<uint16_t>(DumpTensorPosition::L0B), "L0B"},
    {static_cast<uint16_t>(DumpTensorPosition::L0C), "L0C"},
    {static_cast<uint16_t>(DumpTensorPosition::BIAS), "BIAS"},
    {static_cast<uint16_t>(DumpTensorPosition::FIXBUF), "FIXBUF"},
    {static_cast<uint16_t>(DumpTensorPosition::REG), "REG"},
};

template <typename T>
std::string ToUpperHex(T num)
{
    std::stringstream stream;
    stream << std::uppercase << std::hex << num;
    return stream.str();
}

template <typename T>
inline T ParseParam(const uint8_t* beginAddr, const uint32_t paramIndex)
{
    const T* paramAddr = RtPtrToPtr<const T*>(beginAddr + paramIndex * PRINT_ARG_LEN);
    return *paramAddr;
}

static void PrintFormatD(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const int64_t paramInfo = ParseParam<int64_t>(paramBegin, paramIndex);
    printInfo += std::to_string(paramInfo);
}

static void PrintFormatI(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const int64_t paramInfo = ParseParam<int64_t>(paramBegin, paramIndex);
    printInfo += std::to_string(paramInfo);
}

static void PrintFormatF(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const float paramInfo = ParseParam<float>(paramBegin, paramIndex);
    printInfo += std::to_string(paramInfo);
}

static void PrintFormatFUpper(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const float paramInfo = ParseParam<float>(paramBegin, paramIndex);
    printInfo += std::to_string(paramInfo);
}

static void PrintFormatU(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const uint64_t paramInfo = ParseParam<uint64_t>(paramBegin, paramIndex);
    printInfo += std::to_string(paramInfo);
}

static void PrintFormatP(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const void* paramInfo = ParseParam<void*>(paramBegin, paramIndex);
    std::stringstream stream;
    stream << paramInfo;
    printInfo += stream.str();
}

static void PrintFormatX(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const int64_t paramInfo = ParseParam<int64_t>(paramBegin, paramIndex);
    printInfo += ToHex(paramInfo);
}

static void PrintFormatXUpper(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const int64_t paramInfo = ParseParam<int64_t>(paramBegin, paramIndex);
    printInfo += ToUpperHex(paramInfo);
}

static void PrintFormatS(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const uint64_t* offsetAddr = RtPtrToPtr<const uint64_t*>(paramBegin + paramIndex * PRINT_ARG_LEN);
    const char* data = (RtPtrToPtr<const char*>(offsetAddr)) + (*offsetAddr);
    // DumpInfoHead 中infoMsg前面就是当前dump块的Len，占4字节,infoMsg前面是8字节的预留字段
    const size_t maxLen = static_cast<size_t>(*(RtPtrToPtr<const uint32_t*>(paramBegin - PRINT_MSG_LEN_OFFSET)));
    const size_t dataLen = strnlen(data, maxLen);
    RT_LOG(RT_LOG_DEBUG, "Get string param length[%zu bytes], max length[%zu bytes].", dataLen, maxLen);
    COND_RETURN_VOID(
        dataLen == maxLen,
        "String param scan length(%zu bytes) reached max length[%zu bytes], no null terminator found within this "
        "limit.",
        dataLen, maxLen);

    std::stringstream stream;
    stream << data;
    printInfo += stream.str();
}

static void SimtPrintFormatS(const uint8_t* paramBegin, std::string& printInfo, const uint32_t paramIndex)
{
    const uint64_t* offsetAddr = RtPtrToPtr<const uint64_t*>(paramBegin + paramIndex * PRINT_ARG_LEN);
    const char* data = (RtPtrToPtr<const char*>(offsetAddr)) + (*offsetAddr);
    // DumpInfoHead 中infoMsg前面就是当前dump块的Len，占4字节,infoMsg前面是40字节的预留字段
    const size_t maxLen = static_cast<size_t>(*(RtPtrToPtr<const uint32_t*>(paramBegin - SIMT_PRINT_MSG_LEN_OFFSET)));
    const size_t dataLen = strnlen(data, maxLen);
    RT_LOG(RT_LOG_DEBUG, "Get string param length[%zu bytes], max length[%zu bytes].", dataLen, maxLen);
    COND_RETURN_VOID(
        dataLen == maxLen,
        "String param scan length(%zu bytes) reached max length[%zu bytes], no null terminator found within this "
        "limit.",
        dataLen, maxLen);

    std::stringstream stream;
    stream << data;
    printInfo += stream.str();
}

const std::unordered_map<std::string, std::function<void(const uint8_t*, std::string&, const uint32_t)>>
    SIMT_PRINT_FORMAT_CALLS{
        {"d", &PrintFormatD},       {"ld", &PrintFormatD},       {"lld", &PrintFormatD},  {"i", &PrintFormatI},
        {"li", &PrintFormatI},      {"lli", &PrintFormatI},      {"f", &PrintFormatF},    {"F", &PrintFormatFUpper},
        {"u", &PrintFormatU},       {"lu", &PrintFormatU},       {"llu", &PrintFormatU},  {"p", &PrintFormatP},
        {"x", &PrintFormatX},       {"lx", &PrintFormatX},       {"llx", &PrintFormatX},  {"X", &PrintFormatXUpper},
        {"lX", &PrintFormatXUpper}, {"llX", &PrintFormatXUpper}, {"s", &SimtPrintFormatS}};

const std::unordered_map<std::string, std::function<void(const uint8_t*, std::string&, const uint32_t)>>
    SIMD_PRINT_FORMAT_CALLS{
        {"d", &PrintFormatD},       {"ld", &PrintFormatD},       {"lld", &PrintFormatD}, {"i", &PrintFormatI},
        {"li", &PrintFormatI},      {"lli", &PrintFormatI},      {"f", &PrintFormatF},   {"F", &PrintFormatFUpper},
        {"u", &PrintFormatU},       {"lu", &PrintFormatU},       {"llu", &PrintFormatU}, {"p", &PrintFormatP},
        {"x", &PrintFormatX},       {"lx", &PrintFormatX},       {"llx", &PrintFormatX}, {"X", &PrintFormatXUpper},
        {"lX", &PrintFormatXUpper}, {"llX", &PrintFormatXUpper}, {"s", &PrintFormatS}};

std::string ParseFormat(const char* format)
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
        } else {
            // no op
        }
    }
    temp += std::string(format, 1);
    return temp;
}

void PrintStringToLog(const std::string& printInfo, const bool isAssert)
{
    const size_t infoLen = printInfo.size();
    for (size_t curIdx = 0; curIdx < infoLen; curIdx += MAX_LOG_LENGTH) {
        const size_t curLen = (curIdx + MAX_LOG_LENGTH) > infoLen ? (infoLen - curIdx) : MAX_LOG_LENGTH;
        (void)printf("%s", printInfo.substr(curIdx, curLen).c_str());
        if (isAssert) {
            RT_LOG(RT_LOG_ERROR, "%s", printInfo.substr(curIdx, curLen).c_str());
        } else {
            RT_LOG(RT_LOG_INFO, "PrintInfo: %s", printInfo.substr(curIdx, curLen).c_str());
        }
    }
}

void ParsePrintToLog(
    const char* format, const uint8_t* paramBegin, const uint32_t paramNum, const bool isAssert, uint32_t flag)
{
    const auto& formatMap = (flag == PRINT_SIMT) ? SIMT_PRINT_FORMAT_CALLS : SIMD_PRINT_FORMAT_CALLS;
    uint32_t paramIndex = 0U;
    std::string printInfo = "";
    while ((*format) != '\0') {
        if ((*format) != '%') {
            printInfo += *format;
            format++;
            continue;
        }

        format++;
        const std::string& tempFormat = ParseFormat(format);
        const auto& iter = formatMap.find(tempFormat);
        if (iter == formatMap.end()) {
            printInfo += "%";
            if (tempFormat[0] == '%') { // 支持 %% 打印
                format++;
                continue;
            }
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "The print format [%%%s] is illegal.", tempFormat.c_str());
            if (tempFormat[0] != '\0') { // 正文末尾不是%的处理
                printInfo += tempFormat;
                format += tempFormat.size();
            }
            break;
        }

        paramIndex++;
        if (paramIndex > paramNum) {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "There are too many placeholders (>=%u). The actual number of parameters is %u.",
                paramIndex, paramNum);
            break;
        }
        (iter->second)(paramBegin, printInfo, paramIndex);
        format += tempFormat.size();
    }

    PrintStringToLog(printInfo, isAssert);
}

void PrintDumpBase(const DumpInfoHead* dumpHead, uint32_t flag)
{
    const uint32_t resvOffset = (flag == PRINT_SIMT) ? RESV_LEN_SIMT : RESV_LEN;
    RT_LOG(RT_LOG_DEBUG, "Get dump print dataLen[%u bytes], flag[%u].", dumpHead->infoLen, flag);
    // 预留8字节, strOffset占位8字节
    COND_RETURN_VOID(
        dumpHead->infoLen < (PRINT_ARG_LEN + resvOffset),
        "dumpHead infoLen(%u bytes) is too small, must be at least %u bytes, flag=%u.", dumpHead->infoLen,
        PRINT_ARG_LEN + resvOffset, flag);

    const uint64_t strOffset = *(RtPtrToPtr<const uint64_t*>(dumpHead->infoMsg + resvOffset));
    // 第一个位置填的是offset，所以通过-1得到的实际参数个数
    const uint32_t argsNum = static_cast<uint32_t>(strOffset) / PRINT_ARG_LEN - 1U;
    const char* str = RtPtrToPtr<const char*>(dumpHead->infoMsg + strOffset + resvOffset);
    const size_t strLen = strnlen(str, static_cast<size_t>(dumpHead->infoLen));
    RT_LOG(RT_LOG_DEBUG, "Get print str len[%zu bytes]", strLen);
    COND_RETURN_VOID(
        strLen == static_cast<size_t>(dumpHead->infoLen), "Print string is not terminated within infoLen(%u bytes).",
        dumpHead->infoLen);

    const bool isAssert = (dumpHead->type == DumpType::DUMP_ASSERT || dumpHead->type == DumpType::DUMP_SIMT_ASSERT);
    ParsePrintToLog(str, RtPtrToPtr<const uint8_t*>(dumpHead->infoMsg + resvOffset), argsNum, isAssert, flag);
}

void PrintDump(const DumpInfoHead* dumpHead) { PrintDumpBase(dumpHead, PRINT_SIMD); }

void PrintSimtDump(const DumpInfoHead* dumpHead) { PrintDumpBase(dumpHead, PRINT_SIMT); }

void PrintAicpuDump(const DumpInfoHead* dumpHead)
{
    constexpr uint64_t minInfoLen = static_cast<uint64_t>(RESV_LEN) + PRINT_ARG_LEN + 1U;
    RT_LOG(RT_LOG_DEBUG, "Get aicpu dump print dataLen[%u bytes].", dumpHead->infoLen);
    COND_RETURN_VOID(
        static_cast<uint64_t>(dumpHead->infoLen) < minInfoLen,
        "Aicpu dumpHead infoLen(%u bytes) is too small, must be at least %" PRIu64 " bytes.", dumpHead->infoLen,
        minInfoLen);

    const uint64_t strOffset = *(RtPtrToPtr<const uint64_t*>(dumpHead->infoMsg + RESV_LEN));
    COND_RETURN_VOID(
        strOffset != PRINT_ARG_LEN, "Aicpu dumpHead strOffset(%llu bytes) is invalid, expected %u bytes.",
        static_cast<unsigned long long>(strOffset), PRINT_ARG_LEN);

    const uint64_t stringOffset = static_cast<uint64_t>(RESV_LEN) + strOffset;
    const size_t maxStrLen = static_cast<size_t>(static_cast<uint64_t>(dumpHead->infoLen) - stringOffset);
    const char* str = RtPtrToPtr<const char*>(dumpHead->infoMsg + stringOffset);
    const size_t strLen = strnlen(str, maxStrLen);
    COND_RETURN_VOID(strLen == maxStrLen, "Aicpu print string is not terminated within infoLen(%u)", dumpHead->infoLen);

    PrintStringToLog(std::string(str, strLen), false);
}

void PrintDumpTimestamp(
    const DumpInfoHead* dumpHead, const uint32_t blockId, std::vector<MsprofAicTimeStampInfo>& timeStampInfo)
{
    COND_RETURN_VOID_AND_MSG_INNER(
        dumpHead->infoLen < sizeof(DumpTimeStampInfoMsg),
        "The value of dumpHead->infoLen %u must be greater than or equal to that of DumpTimeStampInfoMsg %zu.",
        dumpHead->infoLen, sizeof(DumpTimeStampInfoMsg));

    MsprofAicTimeStampInfo timeInfo;

    const DumpTimeStampInfoMsg* dumpInfoMsg = RtPtrToPtr<const DumpTimeStampInfoMsg*>(dumpHead->infoMsg);
    timeInfo.blockId = dumpInfoMsg->blockIdx;
    timeInfo.blockId &= 0xFFFFU;                          // 低16位记录逻辑block dim
    timeInfo.blockId |= ((blockId << 16U) & 0xFFFF0000U); // 高16位记录物理block dim
    timeInfo.descId = dumpInfoMsg->descId;
    const uint32_t rsv = dumpInfoMsg->rsv;
    timeInfo.syscyc = dumpInfoMsg->syscyc;
    timeInfo.curPc = dumpInfoMsg->curPc;
    timeStampInfo.push_back(timeInfo);

    const bool timeStampFlag =
        static_cast<bool>(ProfCtrlCallbackManager::Instance().GetSwitchData() & PROF_OP_TIMESTAMP_MASK);
    if (!timeStampFlag) {
        (void)printf(
            "descId is %u, rsv is %u, timeStamp is %" PRIu64 " system cycles, pcPtr is %" PRIu64 ", entry is %" PRIu64
            " system cycles.\n",
            timeInfo.descId, rsv, timeInfo.syscyc, timeInfo.curPc, dumpInfoMsg->entry);
    }
    RT_LOG(
        RT_LOG_INFO,
        "descId is %u, rsv is %u, timeStamp is %" PRIu64 " system cycles, pcPtr is %" PRIu64 ", entry is %" PRIu64
        " system cycles.",
        timeInfo.descId, rsv, timeInfo.syscyc, timeInfo.curPc, dumpInfoMsg->entry);
}

void ReportTimeStampInfo(const std::vector<MsprofAicTimeStampInfo>& timeStampInfo)
{
    const bool timeStampFlag =
        static_cast<bool>(ProfCtrlCallbackManager::Instance().GetSwitchData() & PROF_OP_TIMESTAMP_MASK);
    if (!timeStampFlag || timeStampInfo.empty()) {
        return;
    }
    constexpr size_t batchSize = static_cast<size_t> MSPROF_ADDTIONAL_INFO_DATA_LENGTH / sizeof(MsprofAicTimeStampInfo);
    const size_t timeStampInfoLen = timeStampInfo.size();
    for (size_t i = 0U; i < timeStampInfoLen; i += batchSize) {
        const size_t batchEnd = std::min(i + batchSize, timeStampInfo.size());     // 防止越界
        const size_t sizeToCopy = (batchEnd - i) * sizeof(MsprofAicTimeStampInfo); // 计算每次拷贝的字节数
        MsprofAdditionalInfo additionInfo{};
        const uint64_t timeStamp = MsprofSysCycleTime();
        additionInfo.level = MSPROF_REPORT_AIC_LEVEL;
        additionInfo.type = MSPROF_REPORT_AIC_TIMESTAMP_TYPE;
        additionInfo.threadId = static_cast<uint32_t>(mmGetTid());
        additionInfo.timeStamp = timeStamp;
        additionInfo.dataLen = static_cast<uint32_t>(sizeToCopy);
        const errno_t err = memcpy_s(
            additionInfo.data, static_cast<size_t> MSPROF_ADDTIONAL_INFO_DATA_LENGTH, &timeStampInfo[i], sizeToCopy);
        COND_RETURN_VOID_AND_MSG_INNER(
            err != EOK,
            "Failed to call memcpy_s to copy timeStampInfo[%zu],"
            " src=%p, dest=%p, dest_max=%d, count=%u, retCode=%#x.",
            i, &timeStampInfo[i], additionInfo.data, MSPROF_ADDTIONAL_INFO_DATA_LENGTH, additionInfo.dataLen, err);
        RT_LOG(RT_LOG_INFO, "Report dataLen is %u.", additionInfo.dataLen);
        (void)MsprofReportAdditionalInfo(
            static_cast<uint32_t>(true), &additionInfo, static_cast<uint32_t>(sizeof(MsprofAdditionalInfo)));
    }
}

void PrintBoolTensor(const void* data, const size_t dataNum)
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
            RT_LOG(RT_LOG_INFO, "DumpTensor: %s", tensorData.c_str());
        } else {
            std::cout << ", ";
            tensorData += ", ";
            if ((i != 0U) && (i % ONE_LINE_NUM == 0U)) {
                std::cout << std::endl;
                RT_LOG(RT_LOG_INFO, "DumpTensor: %s", tensorData.c_str());
                tensorData.clear();
            }
        }
    }
}

template <typename T>
void PrintTensor(const void* data, const size_t dataNum)
{
    const T* nums = RtPtrToPtr<const T*>(data);
    std::cout << "[";
    std::string tensorData = "[";
    for (size_t i = 0U; i < dataNum; ++i) {
        const auto num = ConvertToStd(nums[i]);
        std::cout << std::to_string(num);
        tensorData += std::to_string(num);
        if (i == dataNum - 1U) { // dataNum一定满足>=1
            std::cout << "]" << std::endl;
            tensorData += "]";
            RT_LOG(RT_LOG_INFO, "DumpTensor: %s", tensorData.c_str());
        } else {
            std::cout << ", ";
            tensorData += ", ";
            if ((i != 0U) && (i % ONE_LINE_NUM == 0U)) {
                std::cout << std::endl;
                RT_LOG(RT_LOG_INFO, "DumpTensor: %s", tensorData.c_str());
                tensorData.clear();
            }
        }
    }
}

const std::unordered_map<uint32_t, std::function<void(const void*, const size_t)>> PRINT_TENSOR_CALLS{
    {GE_DT_UINT8, &PrintTensor<uint8_t>},
    {GE_DT_INT8, &PrintTensor<int8_t>},
    {GE_DT_INT16, &PrintTensor<int16_t>},
    {GE_DT_UINT16, &PrintTensor<uint16_t>},
    {GE_DT_INT32, &PrintTensor<int32_t>},
    {GE_DT_UINT32, &PrintTensor<uint32_t>},
    {GE_DT_INT64, &PrintTensor<int64_t>},
    {GE_DT_UINT64, &PrintTensor<uint64_t>},
    {GE_DT_FLOAT, &PrintTensor<float>},
    {GE_DT_FLOAT16, &PrintTensor<cce::runtime::fp16_t>},
    {GE_DT_BF16, &PrintTensor<cce::runtime::BFloat16>},
    {GE_DT_HIFLOAT8, &PrintTensor<cce::runtime::HiFloat8>},
    {GE_DT_FLOAT8_E5M2, &PrintTensor<cce::runtime::Fp8E5M2>},
    {GE_DT_FLOAT8_E4M3FN, &PrintTensor<cce::runtime::Fp8E4M3>},
    {GE_DT_FLOAT8_E8M0, &PrintTensor<cce::runtime::Fp8E8M0>},
    {GE_DT_BOOL, &PrintBoolTensor},
};

static void AppendBracketsAndNewlines(
    std::string& tensorContent, const size_t cnt, const bool flag, const size_t index, const size_t dataNum)
{
    tensorContent += std::string(cnt, ']');
    if (flag) {
        tensorContent += ",\n";
    }
    if (index != dataNum - 1U) {
        if (!flag) {
            tensorContent += ",\n";
        }
        tensorContent += std::string(cnt, '[');
    }
}

static void FormatTensorContent(
    std::string& tensorContent, const size_t cnt, const bool flag, const size_t index, const size_t dataNum)
{
    if (cnt > 0U) {
        AppendBracketsAndNewlines(tensorContent, cnt, flag, index, dataNum);
        return;
    }
    if (index != dataNum - 1U) {
        tensorContent += ",";
    }
}

template <typename T>
static size_t PrintValidTensorData(
    const void* data, const size_t dataNum, const std::vector<size_t>& tmpShape, std::string& tensorContent,
    const bool flag)
{
    const T* dumpTensor = static_cast<const T*>(data);
    size_t cnt = 0U;
    for (size_t i = 0; i < dataNum; i++) {
        cnt = 0U;
        for (const size_t s : tmpShape) {
            if ((i + 1U) % s == 0) {
                cnt++;
            }
        }
        tensorContent += std::to_string(ConvertToStd(dumpTensor[i]));
        FormatTensorContent(tensorContent, cnt, flag, i, dataNum);
    }
    return cnt;
}

size_t PrintValidTensorBoolData(
    const void* data, const size_t dataNum, const std::vector<size_t>& tmpShape, std::string& tensorContent,
    const bool flag)
{
    const uint8_t* dumpTensor = static_cast<const uint8_t*>(data);
    size_t cnt = 0U;
    for (size_t i = 0; i < dataNum; i++) {
        cnt = 0U;
        for (const size_t s : tmpShape) {
            if ((i + 1U) % s == 0) {
                cnt++;
            }
        }
        std::string value = (static_cast<bool>(dumpTensor[i])) ? "1" : "0";
        tensorContent += value;
        FormatTensorContent(tensorContent, cnt, flag, i, dataNum);
    }
    return cnt;
}

const std::unordered_map<uint32_t, uint16_t> SUPPORT_DATA_TYPE_SIZE{
    {GE_DT_UINT8, 1U},
    {GE_DT_INT8, 1U},
    {GE_DT_BOOL, 1U},
    {GE_DT_INT16, INT16_SIZE},
    {GE_DT_UINT16, INT16_SIZE},
    {GE_DT_INT32, INT32_SIZE},
    {GE_DT_UINT32, INT32_SIZE},
    {GE_DT_INT64, INT64_SIZE},
    {GE_DT_UINT64, INT64_SIZE},
    {GE_DT_FLOAT, INT32_SIZE},
    {GE_DT_FLOAT16, INT16_SIZE},
    {GE_DT_BF16, INT16_SIZE},
    {GE_DT_HIFLOAT8, 1U},
    {GE_DT_FLOAT8_E5M2, 1U},
    {GE_DT_FLOAT8_E4M3FN, 1U},
    {GE_DT_FLOAT8_E8M0, 1U}};

bool GetDataTypeSize(uint32_t dataType, uint16_t& size)
{
    const auto& iter = SUPPORT_DATA_TYPE_SIZE.find(dataType);
    if (iter != SUPPORT_DATA_TYPE_SIZE.end()) {
        size = iter->second;
        return true;
    }
    return false;
}

static std::string DataTypeToString(uint32_t dataType)
{
    static std::map<uint32_t, std::string> dtype = {
        {GE_DT_FLOAT, "float32"},
        {GE_DT_FLOAT16, "float16"},
        {GE_DT_INT8, "int8"},
        {GE_DT_INT32, "int32"},
        {GE_DT_UINT8, "uint8"},
        {GE_DT_INT16, "int16"},
        {GE_DT_UINT16, "uint16"},
        {GE_DT_UINT32, "uint32"},
        {GE_DT_INT64, "int64"},
        {GE_DT_UINT64, "uint64"},
        {GE_DT_DOUBLE, "double"},
        {GE_DT_BOOL, "bool"},
        {GE_DT_STRING, "string"},
        {GE_DT_COMPLEX64, "complex64"},
        {GE_DT_COMPLEX128, "complex128"},
        {GE_DT_BF16, "bfloat16"},
        {GE_DT_HIFLOAT8, "hifloat8"},
        {GE_DT_FLOAT8_E5M2, "float8_e5m2"},
        {GE_DT_FLOAT8_E4M3FN, "float8_e4m3fn"},
        {GE_DT_FLOAT8_E8M0, "float8_e8m0"}};
    auto iter = dtype.find(dataType);
    if (iter != dtype.end()) {
        return (iter->second).c_str();
    } else {
        return "Unknown dumpDataType";
    }
}

const std::unordered_map<
    uint32_t, std::function<size_t(const void*, const size_t, const std::vector<size_t>&, std::string&, const size_t)>>
    PRINT_BY_SHAPE_CALLS{
        {GE_DT_UINT8, &PrintValidTensorData<uint8_t>},
        {GE_DT_INT8, &PrintValidTensorData<int8_t>},
        {GE_DT_INT16, &PrintValidTensorData<int16_t>},
        {GE_DT_UINT16, &PrintValidTensorData<uint16_t>},
        {GE_DT_INT32, &PrintValidTensorData<int32_t>},
        {GE_DT_UINT32, &PrintValidTensorData<uint32_t>},
        {GE_DT_INT64, &PrintValidTensorData<int64_t>},
        {GE_DT_UINT64, &PrintValidTensorData<uint64_t>},
        {GE_DT_FLOAT, &PrintValidTensorData<float>},
        {GE_DT_FLOAT16, &PrintValidTensorData<cce::runtime::fp16_t>},
        {GE_DT_BOOL, &PrintValidTensorBoolData},
        {GE_DT_BF16, &PrintValidTensorData<cce::runtime::BFloat16>},
        {GE_DT_HIFLOAT8, &PrintValidTensorData<cce::runtime::HiFloat8>},
        {GE_DT_FLOAT8_E5M2, &PrintValidTensorData<cce::runtime::Fp8E5M2>},
        {GE_DT_FLOAT8_E4M3FN, &PrintValidTensorData<cce::runtime::Fp8E4M3>},
        {GE_DT_FLOAT8_E8M0, &PrintValidTensorData<cce::runtime::Fp8E8M0>}};

void GetDumpShape(const DumpInfoHead* dumpHead, std::vector<size_t>& shape)
{
    shape = {};
    COND_RETURN_VOID_AND_MSG_INNER(
        static_cast<size_t>(dumpHead->infoLen) < sizeof(DumpShapeInfo),
        "The value of dumpHead->infoLen %u must be greater than or equal to that of DumpShapeInfo %zu.",
        dumpHead->infoLen, sizeof(DumpShapeInfo));
    const DumpShapeInfo* const shapeHead = RtPtrToPtr<const DumpShapeInfo*>(dumpHead->infoMsg);
    if (shapeHead->dim > RT_DUMP_SHAPE_MAX_SIZE) {
        RT_LOG(
            RT_LOG_WARNING, "The dim of DumpShape is %u, which exceeds the maximum limit of %u.", shapeHead->dim,
            RT_DUMP_SHAPE_MAX_SIZE);
        (void)printf(
            "The dim of DumpShape is %u, which exceeds the maximum limit of %u.\n", shapeHead->dim,
            RT_DUMP_SHAPE_MAX_SIZE);
        return;
    }

    for (uint32_t i = 0U; i < shapeHead->dim; i++) {
        shape.push_back(shapeHead->shape[i]);
    }
}

void GetDumpTensorShape(const DumpTensorInfo* tensorHead, std::vector<size_t>& shape)
{
    // if DumpTensor's shape dim exceeds the maximum limit of shape, discard shape info.
    if (tensorHead->dim > RT_DUMP_SHAPE_MAX_SIZE) {
        RT_LOG(
            RT_LOG_WARNING, "The dim of DumpTensor is %u, which exceeds the maximum limit of %u.", tensorHead->dim,
            RT_DUMP_SHAPE_MAX_SIZE);
        (void)printf(
            "The dim of DumpTensor is %u, which exceeds the maximum limit of %u.\n", tensorHead->dim,
            RT_DUMP_SHAPE_MAX_SIZE);
        shape = {};
        return;
    }

    // if DumpTensor's shape dim is zero, use DumpShape to print.
    if (tensorHead->dim == 0U) {
        RT_LOG(RT_LOG_DEBUG, "The dim of DumpTensor is %u.", tensorHead->dim);
        return;
    }
    shape = {};
    for (uint32_t i = 0U; i < tensorHead->dim; i++) {
        shape.push_back(tensorHead->shape[i]);
    }
}

void PrintExtraElems(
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
        for (const size_t s : tmpShape) {
            if ((i + 1U) % s == 0) {
                cnt++;
            }
        }
        tensorContent += "-";
        if (cnt > 0U) {
            tensorContent += std::string(cnt, ']');
            if (i != totalEleNum - 1U) {
                tensorContent += ",\n";
                tensorContent += std::string(cnt, '[');
            }
            continue;
        }
        if (i != totalEleNum - 1U) {
            tensorContent += ",";
        }
    }
}

void PrintTensorContent(const std::string& tensorContent)
{
    constexpr size_t maxLogLength = 800U;
    const size_t contentLength = tensorContent.length();
    if (contentLength <= maxLogLength) {
        RT_LOG(RT_LOG_INFO, "DumpTensor: %s", tensorContent.c_str());
        return;
    }

    const size_t numChunks = (contentLength + maxLogLength - 1U) / maxLogLength;
    for (size_t i = 0; i < numChunks; ++i) {
        const size_t pos = i * maxLogLength;
        const size_t length = std::min(maxLogLength, contentLength - pos);
        const std::string chunk = tensorContent.substr(pos, length);
        RT_LOG(RT_LOG_INFO, "DumpTensor (Part%u):%s", i + 1U, chunk.c_str());
    }
}

void PrintTensorByShape(
    const DumpTensorInfo* const tensorHead, const std::vector<size_t>& shape, const size_t totalNum,
    const size_t elementsNum)
{
    RT_LOG(RT_LOG_INFO, "print tensor by shape, totalNum is %zu, elementsNum is %zu.", totalNum, elementsNum);
    const auto& iter = PRINT_BY_SHAPE_CALLS.find(tensorHead->dataType);
    if (iter != PRINT_BY_SHAPE_CALLS.end()) {
        if (totalNum != 0) {
            std::vector<size_t> tmpShape = shape;
            for (int32_t i = static_cast<int32_t>(tmpShape.size() - 2U); i >= 0 && shape.size() >= 2U; i--) {
                tmpShape[i] *= tmpShape[i + 1];
            }
            std::string tensorContent = std::string(tmpShape.size(), '[');
            size_t cnt = 0U;
            const uint8_t* const data = RtPtrToPtr<const uint8_t*>(tensorHead) + sizeof(DumpTensorInfo);
            if (totalNum == elementsNum) {
                cnt = (iter->second)(static_cast<const void*>(data), elementsNum, tmpShape, tensorContent, false);
            } else {
                cnt = (iter->second)(static_cast<const void*>(data), elementsNum, tmpShape, tensorContent, true);
                PrintExtraElems(totalNum, elementsNum, cnt, tmpShape, tensorContent);
            }
            std::cout << tensorContent << std::endl;
            PrintTensorContent(tensorContent);
        }
    }
}

void PrintTensorWithShape(
    const std::vector<size_t>& shape, const size_t actualDataNum, const DumpTensorInfo* const tensorHead)
{
    size_t totalNum = 1U;
    std::string shapeStr = "[";
    for (size_t i = 0U; i < shape.size(); i++) {
        COND_RETURN_VOID_AND_MSG_INNER(
            shape[i] == 0, "Value 0 for parameter shape[%zu] is invalid. Expected value: not equal to 0.", i);
        COND_RETURN_VOID_AND_MSG_INNER(
            totalNum > (std::numeric_limits<size_t>::max() / shape[i]),
            "Multiplying accumulated element count %zu by shape[%zu]=%zu would exceed the maximum value %zu of size_t.",
            totalNum, i, shape[i], std::numeric_limits<size_t>::max());
        totalNum *= shape[i];
        shapeStr += std::to_string(shape[i]);
        if (i + 1U < shape.size()) {
            shapeStr += ", ";
        } else {
            shapeStr += "]";
        }
    }
    if (totalNum < actualDataNum) {
        (void)printf(
            "shape is %s, dumpSize is %zu, dumpSize is greater than shapeSize.\n", shapeStr.c_str(), actualDataNum);
        PrintTensorByShape(tensorHead, shape, totalNum, totalNum);
    } else if (totalNum > actualDataNum) {
        (void)printf("shape is %s, dumpSize is %zu, data is not enough.\n", shapeStr.c_str(), actualDataNum);
        PrintTensorByShape(tensorHead, shape, totalNum, actualDataNum);
    } else {
        PrintTensorByShape(tensorHead, shape, totalNum, actualDataNum);
    }
    return;
}

void PrintTensorWithoutShape(const DumpTensorInfo* const tensorHead, const size_t dataNum)
{
    const auto& iter = PRINT_TENSOR_CALLS.find(tensorHead->dataType);
    if (iter != PRINT_TENSOR_CALLS.end()) {
        const uint8_t* const data = RtPtrToPtr<const uint8_t*>(tensorHead) + sizeof(DumpTensorInfo);
        (iter->second)(static_cast<const void*>(data), dataNum);
    }
}

void PrintDumpTensor(const DumpInfoHead* dumpHead, const uint32_t coreType, std::vector<size_t>& shape)
{
    RT_LOG(RT_LOG_INFO, "Dump tensor length %u bytes.", dumpHead->infoLen);
    COND_RETURN_VOID_AND_MSG_INNER(
        static_cast<size_t>(dumpHead->infoLen) < sizeof(DumpTensorInfo),
        "The value of dumpHead->infoLen %u must be greater than or equal to that of DumpTensorInfo %zu.",
        dumpHead->infoLen, sizeof(DumpTensorInfo));
    const DumpTensorInfo* const tensorHead = RtPtrToPtr<const DumpTensorInfo*>(dumpHead->infoMsg);
    uint16_t dataTypeSize = 0U;
    const uint32_t dataType = tensorHead->dataType;
    const std::string dtype = DataTypeToString(dataType);
    COND_RETURN_VOID_AND_MSG_INNER(
        !GetDataTypeSize(dataType, dataTypeSize), "The %s data type does not support the dump tensor.", dtype.c_str());

    const std::string addrToHex = ToHex(tensorHead->addr);
    const auto& positionIter = POSITION_MAP.find(tensorHead->position);
    const std::string position = (positionIter != POSITION_MAP.end()) ?
                                     positionIter->second :
                                     std::to_string(static_cast<uint32_t>(tensorHead->position));
    const uint32_t dumpDataSize = tensorHead->dumpSize;
    const size_t actualDataNum = (dumpDataSize == 0U) ?
                                     (static_cast<size_t>(dumpHead->infoLen) - sizeof(DumpTensorInfo)) / dataTypeSize :
                                     static_cast<size_t>(dumpDataSize) / dataTypeSize;

    // shape priority: tensorShape > dumpShape
    GetDumpTensorShape(tensorHead, shape);

    std::string blockInfo = "[";
    blockInfo += (coreType == 0U) ? "AIC " : "AIV ";
    blockInfo += "Block " + std::to_string(tensorHead->blockIdx) + "]";
    std::cout << blockInfo.c_str() << " DumpTensor: desc=" << std::dec << tensorHead->desc << ", addr=0x" << addrToHex;
    std::cout << ", data_type=" << dtype << ", position=" << position << ", dump_size=" << actualDataNum << std::endl;
    RT_LOG(
        RT_LOG_INFO, "%s DumpTensor: desc=%u, addr=0x%s, data_type=%s, position=%s, dump_size=%zu.", blockInfo.c_str(),
        tensorHead->desc, addrToHex.c_str(), dtype.c_str(), position.c_str(), actualDataNum);

    if (!shape.empty()) {
        PrintTensorWithShape(shape, actualDataNum, tensorHead);
        shape = {};
    } else {
        PrintTensorWithoutShape(tensorHead, actualDataNum);
    }
}

static rtKernelDfxInfoType GetrtKernelDfxInfoType(const DumpType type)
{
    switch (type) {
        case DumpType::DUMP_SCALAR:
        case DumpType::DUMP_SIMT_PRINTF:
        case DumpType::DUMP_AICPU:
            return RT_KERNEL_DFX_INFO_PRINTF;
        case DumpType::DUMP_ASSERT:
        case DumpType::DUMP_SIMT_ASSERT:
            return RT_KERNEL_DFX_INFO_ASSERT;
        case DumpType::DUMP_TENSOR:
        case DumpType::DUMP_SHAPE:
            return RT_KERNEL_DFX_INFO_TENSOR;
        case DumpType::DUMP_TIMESTAMP:
            return RT_KERNEL_DFX_INFO_TIME_STAMP;
        default:
            return RT_KERNEL_DFX_INFO_INVALID;
    }
}

static void DumpBlockInfo(
    KernelDfxInfo* kernelDfxInfoInstance, const uint8_t* blockAddr, uint32_t coreType, uint32_t coreId)
{
    auto dumpInfo = [&kernelDfxInfoInstance, &coreType, &coreId, &blockAddr]() -> void {
        const rtKernelDfxInfoType type = kernelDfxInfoInstance->GetValidBlockInfoType();
        if (type != RT_KERNEL_DFX_INFO_INVALID) {
            RT_LOG(
                RT_LOG_INFO,
                "Dump BlockInfo, rtKernelDfxInfoType=" RT_ENUM_LOG_FORMAT(
                    "%d") ", coreType=%u, coreId=%u, blockAddr=%p, blockInfoSize=%zu",
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), KernelDfxInfoTypeName(type)), coreType, coreId, blockAddr,
                sizeof(BlockInfo));
            (void)kernelDfxInfoInstance->ExecuteKernelDfxInfoFunc(type, coreType, coreId, blockAddr, sizeof(BlockInfo));
        }
    };
    if (coreType == RT_KERNEL_DFX_INFO_CORE_TYPE_AICPU) {
        if (!IsDumpAicpuBlockInfo) {
            dumpInfo();
            IsDumpAicpuBlockInfo = true;
        }
        return;
    }
    if (!IsDumpSimdBlockInfo[coreId] && coreType != RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT) {
        dumpInfo();
        IsDumpSimdBlockInfo[coreId] = true;
    }
    if (!IsDumpSimtBlockInfo && coreType == RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT) {
        dumpInfo();
        IsDumpSimtBlockInfo = true;
    }
}

rtError_t ExecuteKernelDfxInfoFunc(
    const uint8_t* blockAddr, const uint8_t* dumpReadStartAddr, uint64_t totalReadBufLen, uint32_t coreType,
    uint32_t coreId)
{
    rtKernelDfxInfoType type = RT_KERNEL_DFX_INFO_INVALID;
    KernelDfxInfo* kernelDfxInfoInstance = KernelDfxInfo::Instance();
    NULL_PTR_RETURN(kernelDfxInfoInstance, RT_ERROR_INSTANCE_NULL);

    DumpBlockInfo(kernelDfxInfoInstance, blockAddr, coreType, coreId);
    if (kernelDfxInfoInstance->isSupportAllKernelDfxInfo()) {
        type = RT_KERNEL_DFX_INFO_DEFAULT;
        RT_LOG(
            RT_LOG_INFO,
            "rtKernelDfxInfoType=" RT_ENUM_LOG_FORMAT(
                "%d") ", coreType=%u, coreId=%u, dumpReadStartAddr=%p, totalReadBufLen=%llu",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), KernelDfxInfoTypeName(type)), coreType, coreId,
            dumpReadStartAddr, totalReadBufLen);
        (void)kernelDfxInfoInstance->ExecuteKernelDfxInfoFunc(
            type, coreType, coreId, dumpReadStartAddr, totalReadBufLen);
        return RT_ERROR_NONE;
    }
    uint64_t dataLen = 0U;
    uint64_t dumpInfoLen = 0U;
    while (dataLen < totalReadBufLen) {
        const DumpInfoHead* dumpHead = RtPtrToPtr<const DumpInfoHead*>(dumpReadStartAddr + dataLen);
        dumpInfoLen = sizeof(DumpInfoHead) + static_cast<uint64_t>(dumpHead->infoLen);
        dataLen += dumpInfoLen;
        type = GetrtKernelDfxInfoType(dumpHead->type);
        if (type != RT_KERNEL_DFX_INFO_INVALID) {
            RT_LOG(
                RT_LOG_INFO,
                "rtKernelDfxInfoType=" RT_ENUM_LOG_FORMAT(
                    "%d") ", coreType=%u, coreId=%u, dumpReadStartAddr=%p, totalReadBufLen=%llu",
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), KernelDfxInfoTypeName(type)), coreType, coreId,
                dumpReadStartAddr, totalReadBufLen);
            (void)kernelDfxInfoInstance->ExecuteKernelDfxInfoFunc(
                type, coreType, coreId, RtPtrToPtr<const uint8_t*>(dumpHead), dumpInfoLen);
        }
    }

    return RT_ERROR_NONE;
}

rtError_t GetReadLenAndAddr(
    const uint8_t* blockAddr, const size_t blockSize, uint64_t& totalReadBufLen, const uint8_t*& dumpReadStartAddr,
    std::vector<uint8_t>& dumpInfoVec)
{
    const BlockInfo* blockInfo = RtPtrToPtr<const BlockInfo*>(blockAddr);
    const BlockReadInfo* readInfo = RtPtrToPtr<const BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
    const BlockWriteInfo* writeInfo = RtPtrToPtr<const BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
    const uint8_t* dumpStartAddr = blockAddr + sizeof(BlockInfo) + sizeof(BlockReadInfo);

    COND_RETURN_AND_MSG_INNER(
        (blockInfo->remainLen == 0U), RT_ERROR_INVALID_VALUE, "remainLen is 0, invalid block configuration.");
    const uint64_t readIdx = readInfo->readIdx % blockInfo->remainLen;

    // SIMD 索引是物理偏移，回绕时写索引可小于读索引，先判断顺序以避免无符号下溢。
    // 索引有序且差值至少为环容量时读取整环，包含恰好满环的情况。
    // 其余情况按有效区间读取：回绕时拼接环尾和环首，未回绕时直接读取线性区间。
    if ((writeInfo->writeIdx >= readInfo->readIdx) &&
        (writeInfo->writeIdx - readInfo->readIdx >= blockInfo->remainLen)) {
        totalReadBufLen = blockInfo->remainLen;
        dumpInfoVec.resize(totalReadBufLen, 0);
        (void)memcpy_s(
            dumpInfoVec.data(), blockInfo->remainLen - readIdx, dumpStartAddr + readIdx,
            blockInfo->remainLen - readIdx);
        (void)memcpy_s(dumpInfoVec.data() + blockInfo->remainLen - readIdx, readIdx, dumpStartAddr, readIdx);
        dumpReadStartAddr = dumpInfoVec.data();
    } else {
        const uint64_t writeIdx = writeInfo->writeIdx % blockInfo->remainLen;
        if (readIdx > writeIdx) {
            totalReadBufLen = blockInfo->remainLen - readIdx + writeIdx;
            dumpInfoVec.resize(totalReadBufLen, 0);
            (void)memcpy_s(
                dumpInfoVec.data(), blockInfo->remainLen - readIdx, dumpStartAddr + readIdx,
                blockInfo->remainLen - readIdx);
            (void)memcpy_s(dumpInfoVec.data() + blockInfo->remainLen - readIdx, writeIdx, dumpStartAddr, writeIdx);
            dumpReadStartAddr = dumpInfoVec.data();
        } else {
            totalReadBufLen = writeIdx - readIdx;
            dumpReadStartAddr = dumpStartAddr + readIdx;
        }
    }
    return RT_ERROR_NONE;
}

uint64_t CollectCommittedAicpuDumpInfo(
    const uint8_t* dumpReadStartAddr, const uint64_t totalReadBufLen, const uint64_t packIdx, const uint64_t tlvCnt,
    std::vector<const DumpInfoHead*>& dumpInfoHeads)
{
    dumpInfoHeads.clear();
    uint64_t processedLen = 0U;
    while (processedLen < totalReadBufLen) {
        const uint64_t currentTlvCnt = tlvCnt + static_cast<uint64_t>(dumpInfoHeads.size());
        if (currentTlvCnt >= packIdx) {
            RT_LOG(
                RT_LOG_DEBUG, "aicpu collect dump info break, packIdx=%" PRIu64 ", tlvCnt=%" PRIu64, packIdx,
                currentTlvCnt);
            break;
        }
        const uint64_t remainingLen = totalReadBufLen - processedLen;
        if (remainingLen < sizeof(DumpInfoHead)) {
            RT_LOG(
                RT_LOG_WARNING, "aicpu dump info header is truncated, remainingLen=%" PRIu64 ", headerLen=%zu.",
                remainingLen, sizeof(DumpInfoHead));
            break;
        }
        const DumpInfoHead* const dumpHead = RtPtrToPtr<const DumpInfoHead*>(dumpReadStartAddr + processedLen);
        if (dumpHead->type != DumpType::DUMP_AICPU) {
            RT_LOG(
                RT_LOG_DEBUG,
                "aicpu collect dump info break, packIdx=%" PRIu64 ", tlvCnt=%" PRIu64
                ", type=" RT_ENUM_LOG_FORMAT("%u"),
                packIdx, currentTlvCnt,
                RT_ENUM_LOG_VALUE(static_cast<uint32_t>(dumpHead->type), DumpTypeToString(dumpHead->type)));
            break;
        }
        if (static_cast<uint64_t>(dumpHead->infoLen) > remainingLen - sizeof(DumpInfoHead)) {
            RT_LOG(
                RT_LOG_WARNING, "aicpu dump info payload is truncated, infoLen=%u, remainingLen=%" PRIu64 ".",
                dumpHead->infoLen, remainingLen - sizeof(DumpInfoHead));
            break;
        }
        processedLen += sizeof(DumpInfoHead) + static_cast<uint64_t>(dumpHead->infoLen);
        dumpInfoHeads.emplace_back(dumpHead);
    }
    return processedLen;
}

rtError_t ClearDumpData(
    Driver* curDrv, const uint64_t dumpAddr, const uint64_t remainLen, const uint64_t readIdx, const uint64_t clearLen)
{
    COND_RETURN_AND_MSG_INNER(
        (remainLen == 0U), RT_ERROR_INVALID_VALUE, "remainLen is 0, invalid block configuration.");
    if (clearLen == 0U) {
        return RT_ERROR_NONE;
    }
    const uint64_t readIdxMod = readIdx % remainLen;
    const void* const clearBufAddr = RtValueToPtr<const void*>(dumpAddr + readIdxMod);
    if (readIdxMod + clearLen > remainLen) {
        const uint64_t firstClearLen = remainLen - readIdxMod;
        rtError_t ret = curDrv->MemSetSync(clearBufAddr, firstClearLen, 0U, firstClearLen);
        COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemSetSync proc step1 failed, ret=%u", ret);
        ret = curDrv->MemSetSync(RtValueToPtr<void*>(dumpAddr), clearLen - firstClearLen, 0U, clearLen - firstClearLen);
        COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemSetSync proc step2 failed, ret=%u", ret);
    } else {
        const rtError_t ret = curDrv->MemSetSync(clearBufAddr, clearLen, 0U, clearLen);
        COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemSetSync proc failed, ret=%u", ret);
    }
    return RT_ERROR_NONE;
}

void PrintDumpInfo(
    const DumpInfoHead* dumpHead, const uint32_t blockId, const uint32_t coreType, std::vector<size_t>& shapeInfo,
    std::vector<MsprofAicTimeStampInfo>& timeStampInfo)
{
    switch (dumpHead->type) {
        case DumpType::DUMP_SCALAR:
        case DumpType::DUMP_ASSERT:
            PrintDump(dumpHead);
            break;
        case DumpType::DUMP_SHAPE:
            GetDumpShape(dumpHead, shapeInfo);
            break;
        case DumpType::DUMP_TENSOR:
            PrintDumpTensor(dumpHead, coreType, shapeInfo);
            break;
        case DumpType::DUMP_TIMESTAMP:
            PrintDumpTimestamp(dumpHead, blockId, timeStampInfo);
            break;
        case DumpType::DUMP_SKIP:
            RT_LOG(RT_LOG_INFO, "Skip this dump info for the type.");
            break;
        default:
            RT_LOG(RT_LOG_WARNING, "Invalid dump type %u.", static_cast<uint32_t>(dumpHead->type));
            break;
    }
}

void PrintSimtDumpInfo(const DumpInfoHead* dumpHead)
{
    switch (dumpHead->type) {
        case DumpType::DUMP_SIMT_ASSERT:
        case DumpType::DUMP_SIMT_PRINTF:
            PrintSimtDump(dumpHead);
            break;
        case DumpType::DUMP_WAIT:
            RT_LOG(RT_LOG_INFO, "Wait this dump info for the type.");
            break;
        default:
            RT_LOG(RT_LOG_WARNING, "Invalid dump type %u.", static_cast<uint32_t>(dumpHead->type));
            break;
    }
}

void PrintAicpuDumpInfo(const DumpInfoHead* dumpHead)
{
    switch (dumpHead->type) {
        case DumpType::DUMP_AICPU:
            PrintAicpuDump(dumpHead);
            break;
        default:
            RT_LOG(RT_LOG_WARNING, "Invalid aicpu dump type %u.", static_cast<uint32_t>(dumpHead->type));
            break;
    }
}

// 回绕场景
// | blockInfo | readInfo | tlv3 | ... ... | tlv1 | tlv2 | writeInfo |
//                               |         |
//                           writeIdx   readIdx
// 普通场景
// | blockInfo | readInfo | ... | tlv1 | tlv2  tlv3 | ... | writeInfo |
//                              |                   |
//                           readIdx             writeIdx
void PrintBlockInfo(
    const uint8_t* blockData, const uint32_t blockId, const uint32_t coreType, uint64_t readIdx,
    const uint64_t writeIdx, std::vector<MsprofAicTimeStampInfo>& timeStampInfo)
{
    std::vector<size_t> shape;
    const BlockInfo* blockInfo = RtPtrToPtr<const BlockInfo*>(blockData);
    const uint8_t* addrAddr = blockData + sizeof(BlockInfo) + sizeof(BlockReadInfo);

    uint64_t totalLen = 0U;
    if (writeIdx > readIdx) {
        totalLen = writeIdx - readIdx;
    } else {
        totalLen = blockInfo->remainLen - readIdx + writeIdx;
    }
    uint64_t dataLen = 0U;
    while (dataLen < totalLen) {
        const DumpInfoHead* dumpHead = RtPtrToPtr<const DumpInfoHead*>(addrAddr + readIdx);
        PrintDumpInfo(dumpHead, blockId, coreType, shape, timeStampInfo);

        readIdx += sizeof(DumpInfoHead) + static_cast<uint64_t>(dumpHead->infoLen); // 不可能出现溢出的情况
        dataLen += sizeof(DumpInfoHead) + static_cast<uint64_t>(dumpHead->infoLen);
        if (readIdx > blockInfo->remainLen - sizeof(DumpInfoHead)) {
            dataLen += blockInfo->remainLen - readIdx;
            readIdx = 0U;
        }
    }
}
} // namespace

static uint64_t GetDebugAddrForCore(uint32_t deviceId, uint16_t coreId)
{
    if (&halGetMaxResMapType == nullptr) {
        RT_LOG(RT_LOG_WARNING, "[drv api] halGetMaxResMapType does not exist, device_id=%u.", deviceId);
        return 0;
    }

    uint32_t const maxResMapType = halGetMaxResMapType();
    if (maxResMapType < RES_DBG_ADDR) {
        RT_LOG(
            RT_LOG_WARNING, "[drv api] halGetMaxResMapType returned %u, less than RES_DBG_ADDR(0x10), device_id=%u.",
            maxResMapType, deviceId);
        return 0;
    }

    struct res_map_info resInfo;
    resInfo.target_proc_type = PROCESS_CP1;
    resInfo.res_type = RES_DBG_ADDR;
    resInfo.res_id = static_cast<uint32_t>(coreId);
    resInfo.flag = 0U;
    resInfo.rsv[0] = 0U;

    uint64_t dbgVa = 0;
    uint32_t dbgLen = 0;
    const drvError_t drvRet = halResMap(deviceId, &resInfo, &dbgVa, &dbgLen);
    if (drvRet != DRV_ERROR_NONE) {
        RT_LOG(
            RT_LOG_WARNING, "halResMap failed for core %u, device_id=%u, drvRetCode=%d", coreId, deviceId,
            static_cast<int32_t>(drvRet));
        return 0;
    }
    RT_LOG(
        RT_LOG_INFO, "halResMap success for core %u, device_id=%u, va=0x%llx, len=%u", coreId, deviceId, dbgVa, dbgLen);
    return dbgVa;
}

rtError_t InitPrintf(void* addr, const size_t blockSize, const Device* const dev)
{
    NULL_PTR_RETURN(dev, RT_ERROR_DRV_NULL);
    Driver* const curDrv = dev->Driver_();
    uint32_t const deviceId = dev->Id_();
    auto props = curDrv->GetDevProperties();
    const uint64_t totalCoreNum = static_cast<uint64_t>(props.aicNum) + static_cast<uint64_t>(props.aivNum);
    const uint64_t totalLen = blockSize * totalCoreNum;
    std::vector<uint8_t> hostData(totalLen, 0);

    for (size_t i = 0U; i < totalCoreNum; i++) {
        uint8_t* blockAddr = hostData.data() + blockSize * i;
        BlockInfo* blockInfo = RtPtrToPtr<BlockInfo*>(blockAddr);
        blockInfo->length = static_cast<uint32_t>(blockSize);
        blockInfo->coreId = i;
        blockInfo->blockNum = totalCoreNum;
        blockInfo->remainLen =
            static_cast<uint32_t>(blockSize - sizeof(BlockInfo) - sizeof(BlockReadInfo) - sizeof(BlockWriteInfo));
        blockInfo->magic = MAGIC_NUM;
        blockInfo->dumpAddr = RtPtrToValue(addr) + blockSize * i + sizeof(BlockInfo) + sizeof(BlockReadInfo);

        blockInfo->dbgAddr = GetDebugAddrForCore(deviceId, static_cast<uint16_t>(i));

        BlockReadInfo* readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
        readInfo->dumpType = DumpType::DUMP_BUFO;
        readInfo->length = static_cast<uint32_t>(sizeof(uint64_t) + sizeof(uint64_t)); // readIdx 和 resv 的大小相加
        readInfo->readIdx = 0U;

        BlockWriteInfo* writeInfo = RtPtrToPtr<BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
        writeInfo->dumpType = DumpType::DUMP_BUFI;
        writeInfo->length =
            static_cast<uint32_t>(sizeof(uint64_t) + sizeof(uint64_t)); // writeIdx 和 packIdx 的大小相加
        writeInfo->writeIdx = readInfo->readIdx;                        // 初始化和readIdx一致
    }

    const rtError_t ret =
        curDrv->MemCopySync(addr, totalLen, hostData.data(), totalLen, RT_MEMCPY_HOST_TO_DEVICE, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u", ret);
    return RT_ERROR_NONE;
}

rtError_t InitSimtPrintf(void* addr, const size_t blockSize, Driver* curDrv)
{
    const uint64_t totalLen = blockSize;
    std::vector<uint8_t> hostData(totalLen, 0);

    uint8_t* blockAddr = hostData.data();
    BlockInfo* blockInfo = RtPtrToPtr<BlockInfo*>(blockAddr);
    blockInfo->length = static_cast<uint32_t>(blockSize);
    blockInfo->remainLen =
        static_cast<uint32_t>(blockSize - sizeof(BlockInfo) - sizeof(BlockReadInfo) - sizeof(BlockWriteInfo));
    blockInfo->magic = MAGIC_NUM;
    blockInfo->flag = PRINT_SIMT;
    blockInfo->dumpAddr = RtPtrToValue(addr) + sizeof(BlockInfo) + sizeof(BlockReadInfo);

    BlockReadInfo* readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
    readInfo->dumpType = DumpType::DUMP_BUFO;
    readInfo->length = static_cast<uint32_t>(sizeof(uint64_t) + sizeof(uint64_t)); // readIdx 和 resv 的大小相加
    readInfo->readIdx = 0U;

    BlockWriteInfo* writeInfo = RtPtrToPtr<BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
    writeInfo->dumpType = DumpType::DUMP_BUFI;
    writeInfo->length = sizeof(uint64_t) + sizeof(uint64_t); // writeIdx 和 packIdx 的大小相加
    writeInfo->writeIdx = readInfo->readIdx;                 // 初始化和readIdx一致

    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    const rtError_t ret =
        curDrv->MemCopySync(addr, totalLen, hostData.data(), totalLen, RT_MEMCPY_HOST_TO_DEVICE, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u", ret);
    return RT_ERROR_NONE;
}

rtError_t ParsePrintf(void* addr, const size_t blockSize, Driver* curDrv)
{
    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    auto props = curDrv->GetDevProperties();
    const uint64_t totalCoreNum = static_cast<uint64_t>(props.aicNum + props.aivNum);
    const uint64_t totalLen = blockSize * totalCoreNum;
    std::vector<uint8_t> hostData(totalLen, 0);
    rtError_t ret = curDrv->MemCopySync(hostData.data(), totalLen, addr, totalLen, RT_MEMCPY_DEVICE_TO_HOST, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync d2h failed, ret=%u", ret);

    std::vector<MsprofAicTimeStampInfo> timeStampInfo;

    for (size_t i = 0U; i < totalCoreNum; i++) {
        uint8_t* blockAddr = hostData.data() + blockSize * i;
        BlockReadInfo* readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
        const BlockWriteInfo* writeInfo =
            RtPtrToPtr<const BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));

        // 校验readIdx和writeIdx在合法的范围内
        const BlockInfo* blockInfo = RtPtrToPtr<const BlockInfo*>(blockAddr);
        COND_RETURN_AND_MSG_INNER(
            (readInfo->readIdx > blockInfo->remainLen), RT_ERROR_INVALID_VALUE,
            "Read idx %" PRIu64 " is invalid. The value of readIdx must be less than or equal to that of remainLen %u.",
            readInfo->readIdx, blockInfo->remainLen);
        COND_RETURN_AND_MSG_INNER(
            (writeInfo->writeIdx > blockInfo->remainLen), RT_ERROR_INVALID_VALUE,
            "Write idx %" PRIu64
            " is invalid. The value of writeIdx must be less than or equal to that of remainLen %u.",
            writeInfo->writeIdx, blockInfo->remainLen);
        if (readInfo->readIdx == writeInfo->writeIdx) { // 表示没有信息更新
            RT_LOG(RT_LOG_DEBUG, "Block info[%zu] writeIdx %" PRIu64 " has no info updates.", i, writeInfo->writeIdx);
            continue;
        }

        // 如果涉及回绕，直接申请成连续的内存;
        uint64_t totalReadBufLen = 0U;
        const uint8_t* dumpReadStartAddr;
        std::vector<uint8_t> dumpInfoVec;
        ret = GetReadLenAndAddr(blockAddr, blockSize, totalReadBufLen, dumpReadStartAddr, dumpInfoVec);
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "Get read buffer len and addr failed, ret=%u", ret);

        // 更新读指针
        const uint64_t readIdx = readInfo->readIdx;
        readInfo->readIdx = writeInfo->writeIdx;
        void* deviceAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + blockSize * i + sizeof(BlockInfo));
        ret = curDrv->MemCopySync(
            deviceAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE, false);
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u", ret);

        const uint32_t coreType = blockInfo->flag;
        PrintBlockInfo(blockAddr, static_cast<uint32_t>(i), coreType, readIdx, writeInfo->writeIdx, timeStampInfo);
        ret = ExecuteKernelDfxInfoFunc(blockAddr, dumpReadStartAddr, totalReadBufLen, coreType, blockInfo->coreId);
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "Execute kernel dfx info func failed, ret=%u", ret);
    }
    ReportTimeStampInfo(timeStampInfo);
    return RT_ERROR_NONE;
}

static rtError_t CollectDumpInfoFromBuffer(
    const uint8_t* dumpReadStartAddr, uint64_t totalReadBufLen, std::vector<const DumpInfoHead*>& dumpInfoHolds,
    uint64_t& processedLen, const uint64_t packIdx, const Device* const device)
{
    processedLen = 0U;
    uint64_t dumpInfoLen = 0U;

    while (processedLen < totalReadBufLen) {
        const DumpInfoHead* dumpHead = RtPtrToPtr<const DumpInfoHead*>(dumpReadStartAddr + processedLen);
        // packIdx和tlvCnt相等表示数据已经处理结束，只处理 asset 和 print 类型，其他均视为无效类型
        if ((packIdx == device->GetSimtPrintTlvCnt()) ||
            (dumpHead->type != DumpType::DUMP_SIMT_ASSERT && dumpHead->type != DumpType::DUMP_SIMT_PRINTF)) {
            RT_LOG(
                RT_LOG_DEBUG, "collect dump info break, packIdx=%llu, tlvCnt=%llu, type " RT_ENUM_LOG_FORMAT("%u"),
                packIdx, device->GetSimtPrintTlvCnt(),
                RT_ENUM_LOG_VALUE(static_cast<uint32_t>(dumpHead->type), DumpTypeToString(dumpHead->type)));
            break;
        }

        dumpInfoLen = sizeof(DumpInfoHead) + static_cast<uint64_t>(dumpHead->infoLen);
        (void)dumpInfoHolds.emplace_back(dumpHead);
        processedLen += dumpInfoLen;
        device->AddSimtPrintTlvCnt(1U);
    }
    return RT_ERROR_NONE;
}

rtError_t ParseSimtPrintf(void* addr, const size_t blockSize, Driver* curDrv, const Device* const dev)
{
    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    // D2H拷贝
    std::vector<uint8_t> hostData(blockSize, 0);
    rtError_t ret = curDrv->MemCopySync(hostData.data(), blockSize, addr, blockSize, RT_MEMCPY_DEVICE_TO_HOST, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync d2h failed, ret=%u", ret);

    // 解析头部信息
    uint8_t* blockAddr = hostData.data();
    BlockReadInfo* readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
    const BlockWriteInfo* writeInfo = RtPtrToPtr<const BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
    // 校验readIdx和writeIdx在合法的范围内
    COND_RETURN_AND_MSG_INNER(
        (readInfo->readIdx > writeInfo->writeIdx), RT_ERROR_INVALID_VALUE,
        "The value of readIdx %" PRIu64 " must be less than or equal to that of writeIdx %" PRIu64 ".",
        readInfo->readIdx, writeInfo->writeIdx);
    // 表示没有信息更新
    if (readInfo->readIdx == writeInfo->writeIdx) {
        RT_LOG(RT_LOG_DEBUG, "Block info writeIdx %" PRIu64 " has no info updates.", writeInfo->writeIdx);
        return RT_ERROR_NONE;
    }

    uint64_t totalReadBufLen = 0U;
    const uint8_t* dumpReadStartAddr;
    std::vector<uint8_t> dumpInfoVec;
    // 如果涉及回绕，直接申请成连续的内存;
    ret = GetReadLenAndAddr(blockAddr, blockSize, totalReadBufLen, dumpReadStartAddr, dumpInfoVec);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "Get read buffer len and addr failed, ret=%u", ret);

    uint64_t processedLen = 0ULL;
    std::vector<const DumpInfoHead*> dumpInfoHolds;
    ret = CollectDumpInfoFromBuffer(
        dumpReadStartAddr, totalReadBufLen, dumpInfoHolds, processedLen, writeInfo->packIdx, dev);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "collect dump info failed, ret=%u", ret);
    COND_RETURN_DEBUG((processedLen == 0ULL), RT_ERROR_NONE, "No data can be processed.");

    /* clear readed field */
    const BlockInfo* blockInfo = RtPtrToPtr<const BlockInfo*>(blockAddr);
    const uint64_t readIdx = readInfo->readIdx % blockInfo->remainLen;
    const void* clearBufAddr = RtValueToPtr<const void*>(blockInfo->dumpAddr + readIdx);
    if (readIdx + processedLen > blockInfo->remainLen) {
        const uint64_t clearLen = blockInfo->remainLen - readIdx;
        ret = curDrv->MemSetSync(clearBufAddr, clearLen, 0U, clearLen);
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemSetSync proc step1 failed, ret=%u", ret);
        ret = curDrv->MemSetSync(
            RtValueToPtr<void*>(blockInfo->dumpAddr), processedLen - clearLen, 0U, processedLen - clearLen);
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemSetSync proc step2 failed, ret=%u", ret);
    } else {
        ret = curDrv->MemSetSync(clearBufAddr, processedLen, 0U, processedLen);
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemSetSync proc failed, ret=%u", ret);
    }

    // 更新读指针
    readInfo->readIdx = readInfo->readIdx + processedLen;
    void* deviceAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + sizeof(BlockInfo));
    ret = curDrv->MemCopySync(
        deviceAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u", ret);

    for (const DumpInfoHead* dumpHead : dumpInfoHolds) {
        PrintSimtDumpInfo(dumpHead);
    }
    ret = ExecuteKernelDfxInfoFunc(blockAddr, dumpReadStartAddr, totalReadBufLen, RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT, 0);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "Execute kernel dfx info func failed, ret=%u", ret);

    return RT_ERROR_NONE;
}

rtError_t ParsePrintfV2(void* addr, const size_t blockSize, Driver* curDrv, uint32_t userDeviceId)
{
    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    auto props = curDrv->GetDevProperties();
    const uint64_t totalCoreNum = static_cast<uint64_t>(props.aicNum + props.aivNum);
    // blockSize 最大 64MB(2^26) × totalCoreNum 最大 1024(2^10) = 64GB(2^36)，不会溢出 uint64_t
    const uint64_t totalLen = blockSize * totalCoreNum;
    std::vector<uint8_t> hostData(totalLen, 0);
    rtError_t ret = curDrv->MemCopySync(hostData.data(), totalLen, addr, totalLen, RT_MEMCPY_DEVICE_TO_HOST, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync d2h failed, ret=%u, deviceId=%u", ret, userDeviceId);

    for (size_t i = 0U; i < totalCoreNum; i++) {
        uint8_t* blockAddr = hostData.data() + blockSize * i;
        BlockReadInfo* readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
        const BlockWriteInfo* writeInfo =
            RtPtrToPtr<const BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
        const BlockInfo* blockInfo = RtPtrToPtr<const BlockInfo*>(blockAddr);

        // 校验readIdx和writeIdx在合法的范围内
        COND_RETURN_AND_MSG_INNER(
            (readInfo->readIdx > blockInfo->remainLen), RT_ERROR_INVALID_VALUE,
            "Read idx %" PRIu64 " is invalid. The value of readIdx must be less than or equal to that of remainLen %u.",
            readInfo->readIdx, blockInfo->remainLen);
        COND_RETURN_AND_MSG_INNER(
            (writeInfo->writeIdx > blockInfo->remainLen), RT_ERROR_INVALID_VALUE,
            "Write idx %" PRIu64
            " is invalid. The value of writeIdx must be less than or equal to that of remainLen %u.",
            writeInfo->writeIdx, blockInfo->remainLen);
        // 表示没有信息更新
        if (readInfo->readIdx == writeInfo->writeIdx) {
            RT_LOG(
                RT_LOG_DEBUG,
                "block[%zu] no data updates, readIdx=%" PRIu64 ", writeIdx=%" PRIu64
                ", coreType=%u, coreId=%u, deviceId=%u",
                i, readInfo->readIdx, writeInfo->writeIdx, blockInfo->flag, blockInfo->coreId, userDeviceId);
            continue;
        }

        const uint64_t readIdx = readInfo->readIdx;
        // SIMD 全量消费：readIdx 无条件对齐 writeIdx，先推进 + H2D 回写，后调 cb。
        // 原因：SIMD 单核独占 block，kernel 侧 check_ringbuf_space 要求 reader 全量消费（w==r），
        // 若部分消费（readIdx 停在中间）会导致 kernel 等待超时丢数据。
        // consumedLen 仅用于日志记录 cb 处理情况，不参与控制流。
        readInfo->readIdx = writeInfo->writeIdx;
        void* deviceAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + blockSize * i + sizeof(BlockInfo));
        ret = curDrv->MemCopySync(
            deviceAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE, false);
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u, deviceId=%u", ret, userDeviceId);

        rtParseDfxInfoFunc const cb = GetParseDfxInfoFunc();
        if (cb != nullptr) {
            uint64_t consumedLen = 0U;
            rtDfxParseParam param = {blockAddr,       static_cast<uint64_t>(blockSize),
                                     readIdx,         writeInfo->writeIdx,
                                     blockInfo->flag, blockInfo->coreId,
                                     userDeviceId};
            // 调用回调将整个block交付给adump，adump自行遍历DumpInfoHead并解析打印，返回实际消费的字节数consumedLen
            cb(&param, &consumedLen);
            RT_LOG(
                RT_LOG_DEBUG,
                "block[%zu] callback consumedLen=%" PRIu64 ", readIdx=%" PRIu64 ", writeIdx=%" PRIu64
                ", coreType=%u, coreId=%u, deviceId=%u",
                i, consumedLen, readIdx, writeInfo->writeIdx, blockInfo->flag, blockInfo->coreId, userDeviceId);
        } else {
            RT_LOG(
                RT_LOG_WARNING,
                "block[%zu] no callback registered, readIdx=%" PRIu64 ", writeIdx=%" PRIu64 ", deviceId=%u", i, readIdx,
                writeInfo->writeIdx, userDeviceId);
        }
    }
    return RT_ERROR_NONE;
}

rtError_t ParseSimtPrintfV2(void* addr, const size_t blockSize, Driver* curDrv, uint32_t userDeviceId)
{
    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    // D2H拷贝
    std::vector<uint8_t> hostData(blockSize, 0);
    rtError_t ret = curDrv->MemCopySync(hostData.data(), blockSize, addr, blockSize, RT_MEMCPY_DEVICE_TO_HOST, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync d2h failed, ret=%u, deviceId=%u", ret, userDeviceId);

    // 解析头部信息
    uint8_t* blockAddr = hostData.data();
    BlockReadInfo* readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
    const BlockWriteInfo* writeInfo = RtPtrToPtr<const BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
    const BlockInfo* blockInfo = RtPtrToPtr<const BlockInfo*>(blockAddr);
    // 校验readIdx和writeIdx在合法的范围内
    COND_RETURN_AND_MSG_INNER(
        (readInfo->readIdx > writeInfo->writeIdx), RT_ERROR_INVALID_VALUE,
        "The value of readIdx %" PRIu64 " must be less than or equal to that of writeIdx %" PRIu64 ".",
        readInfo->readIdx, writeInfo->writeIdx);
    // 校验remainLen合法性（防止后续取模除0）
    COND_RETURN_AND_MSG_INNER(
        (blockInfo->remainLen == 0U), RT_ERROR_INVALID_VALUE, "remainLen is 0, invalid block configuration.");
    // 表示没有信息更新
    if (readInfo->readIdx == writeInfo->writeIdx) {
        RT_LOG(
            RT_LOG_DEBUG,
            "no data updates, readIdx=%" PRIu64 ", writeIdx=%" PRIu64 ", coreType=%u, coreId=%u, deviceId=%u",
            readInfo->readIdx, writeInfo->writeIdx, RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT, 0U, userDeviceId);
        return RT_ERROR_NONE;
    }

    const uint64_t readIdx = readInfo->readIdx;
    rtParseDfxInfoFunc const cb = GetParseDfxInfoFunc();
    if (cb != nullptr) {
        uint64_t consumedLen = 0U;
        rtDfxParseParam param = {blockAddr,           static_cast<uint64_t>(blockSize),  readIdx,
                                 writeInfo->writeIdx, RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT, 0U,
                                 userDeviceId};
        // 调用回调将整个block交付给adump，adump自行线性化+pack
        // walk+遍历DumpInfoHead并解析打印，返回实际消费的字节数consumedLen
        // runtime根据consumedLen清零已读区并推进readIdx，未消费的数据（半包）留存待下一轮
        cb(&param, &consumedLen);
        if (consumedLen == 0U) {
            // 无完整TLV可消费（写端尚未完成），保留现场等待下一轮；readIdx 不推进，
            // 避免跳变到 writeIdx 释放全部阻塞写端导致排队数据被跳过
            RT_LOG(
                RT_LOG_DEBUG,
                "consumedLen=0, readIdx=%" PRIu64 ", writeIdx=%" PRIu64 ", data retained for next round, deviceId=%u",
                readIdx, writeInfo->writeIdx, userDeviceId);
            return RT_ERROR_NONE;
        }
        // SIMT: writeIdx 为写端预留计数（atomicAdd 先行，写满后写端自旋等待 readIdx 释放），
        // writeIdx - readIdx >= remainLen 表示写端在排队等待，并非环溢出；ring 内实际未读数据至多一个环容量
        const uint64_t readIdxMod = readIdx % blockInfo->remainLen;
        uint64_t availableData;
        if (writeInfo->writeIdx - readIdx >= blockInfo->remainLen) {
            availableData = blockInfo->remainLen;
            RT_LOG(
                RT_LOG_WARNING,
                "simt printf writers queued, readIdx=%" PRIu64 ", writeIdx=%" PRIu64
                ", remainLen=%u, availableData=%" PRIu64 ", deviceId=%u",
                readIdx, writeInfo->writeIdx, blockInfo->remainLen, availableData, userDeviceId);
        } else {
            const uint64_t writeIdxMod = writeInfo->writeIdx % blockInfo->remainLen;
            if (readIdxMod > writeIdxMod) {
                availableData = blockInfo->remainLen - readIdxMod + writeIdxMod;
            } else {
                availableData = writeIdxMod - readIdxMod;
            }
        }
        if (consumedLen > availableData) {
            RT_LOG(
                RT_LOG_WARNING, "consumedLen=%" PRIu64 " exceeds availableData=%" PRIu64 ", fallback to availableData.",
                consumedLen, availableData);
            consumedLen = availableData;
        }

        RT_LOG(
            RT_LOG_DEBUG,
            "callback consumedLen=%" PRIu64 ", readIdx=%" PRIu64 ", writeIdx=%" PRIu64
            ", coreType=%u, coreId=%u, deviceId=%u",
            consumedLen, readIdx, writeInfo->writeIdx, RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT, 0U, userDeviceId);

        /* clear readed field */
        const void* clearBufAddr = RtValueToPtr<const void*>(blockInfo->dumpAddr + readIdxMod);
        if (readIdxMod + consumedLen > blockInfo->remainLen) {
            const uint64_t clearLen = blockInfo->remainLen - readIdxMod;
            ret = curDrv->MemSetSync(clearBufAddr, clearLen, 0U, clearLen);
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret, "MemSetSync proc step1 failed, ret=%u, deviceId=%u", ret, userDeviceId);
            ret = curDrv->MemSetSync(
                RtValueToPtr<void*>(blockInfo->dumpAddr), consumedLen - clearLen, 0U, consumedLen - clearLen);
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret, "MemSetSync proc step2 failed, ret=%u, deviceId=%u", ret, userDeviceId);
        } else {
            ret = curDrv->MemSetSync(clearBufAddr, consumedLen, 0U, consumedLen);
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret, "MemSetSync proc failed, ret=%u, deviceId=%u", ret, userDeviceId);
        }

        RT_LOG(
            RT_LOG_DEBUG,
            "cleared consumedLen=%" PRIu64 " bytes, readIdx=%" PRIu64 ", writeIdx=%" PRIu64
            ", coreType=%u, coreId=%u, deviceId=%u",
            consumedLen, readIdx, writeInfo->writeIdx, RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT, 0U, userDeviceId);

        // 预留协议下写端永不覆盖未消费数据（满环时自旋等待 readIdx 释放），
        // readIdx 始终按实际消费推进，排队写端数据逐轮释放，不会丢失
        readInfo->readIdx = readIdx + consumedLen;
    } else {
        RT_LOG(
            RT_LOG_WARNING,
            "no callback registered, readIdx=%" PRIu64 ", writeIdx=%" PRIu64 ", coreType=%u, coreId=%u, deviceId=%u",
            readIdx, writeInfo->writeIdx, RT_KERNEL_DFX_INFO_CORE_TYPE_SIMT, 0U, userDeviceId);
        // 更新读指针
        readInfo->readIdx = writeInfo->writeIdx;
    }
    void* deviceAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + sizeof(BlockInfo));
    ret = curDrv->MemCopySync(
        deviceAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE, false);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u, deviceId=%u", ret, userDeviceId);

    return RT_ERROR_NONE;
}

rtError_t InitAicpuPrintf(void* addr, const size_t blockSize, Driver* curDrv)
{
    IsDumpAicpuBlockInfo = false;
    const uint64_t totalLen = blockSize;
    std::vector<uint8_t> hostData(totalLen, 0);

    uint8_t* const blockAddr = hostData.data();
    BlockInfo* const blockInfo = RtPtrToPtr<BlockInfo*>(blockAddr);
    blockInfo->length = static_cast<uint32_t>(blockSize);
    blockInfo->coreId = 0U;
    blockInfo->blockNum = 1U;
    blockInfo->remainLen =
        static_cast<uint32_t>(blockSize - sizeof(BlockInfo) - sizeof(BlockReadInfo) - sizeof(BlockWriteInfo));
    blockInfo->magic = MAGIC_NUM;
    blockInfo->flag = static_cast<uint16_t>(RT_KERNEL_DFX_INFO_CORE_TYPE_AICPU);
    blockInfo->dumpAddr = RtPtrToValue(addr) + sizeof(BlockInfo) + sizeof(BlockReadInfo);

    BlockReadInfo* const readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
    readInfo->dumpType = DumpType::DUMP_BUFO;
    readInfo->length = static_cast<uint32_t>(sizeof(uint64_t) + sizeof(uint64_t));
    readInfo->readIdx = 0U;

    BlockWriteInfo* const writeInfo = RtPtrToPtr<BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
    writeInfo->dumpType = DumpType::DUMP_BUFI;
    writeInfo->length = sizeof(uint64_t) + sizeof(uint64_t);
    writeInfo->writeIdx = readInfo->readIdx;

    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    const rtError_t ret =
        curDrv->MemCopySync(addr, totalLen, hostData.data(), totalLen, RT_MEMCPY_HOST_TO_DEVICE, false);
    COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u", ret);
    return RT_ERROR_NONE;
}

rtError_t ParseAicpuPrintf(void* addr, const size_t blockSize, Driver* curDrv, const Device* const dev)
{
    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    std::vector<uint8_t> hostData(blockSize, 0);
    rtError_t ret = curDrv->MemCopySync(hostData.data(), blockSize, addr, blockSize, RT_MEMCPY_DEVICE_TO_HOST, false);
    COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemCopySync d2h failed, ret=%u", ret);

    uint8_t* const blockAddr = hostData.data();
    BlockReadInfo* const readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
    const BlockWriteInfo* const writeInfo =
        RtPtrToPtr<const BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
    COND_RETURN_AND_MSG_INNER(
        (readInfo->readIdx > writeInfo->writeIdx), RT_ERROR_INVALID_VALUE,
        "The value of readIdx %" PRIu64 " must be less than or equal to that of writeIdx %" PRIu64 ".",
        readInfo->readIdx, writeInfo->writeIdx);
    if (readInfo->readIdx == writeInfo->writeIdx) {
        return RT_ERROR_NONE;
    }

    uint64_t totalReadBufLen = 0U;
    const uint8_t* dumpReadStartAddr;
    std::vector<uint8_t> dumpInfoVec;
    ret = GetReadLenAndAddr(blockAddr, blockSize, totalReadBufLen, dumpReadStartAddr, dumpInfoVec);
    COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "Get read buffer len and addr failed, ret=%u", ret);

    std::vector<const DumpInfoHead*> dumpInfoHeads;
    const uint64_t packIdx = writeInfo->packIdx;
    const uint64_t tlvCnt = dev->GetAicpuPrintTlvCnt();
    const uint64_t processedLen =
        CollectCommittedAicpuDumpInfo(dumpReadStartAddr, totalReadBufLen, packIdx, tlvCnt, dumpInfoHeads);
    dev->AddAicpuPrintTlvCnt(static_cast<uint64_t>(dumpInfoHeads.size()));
    const BlockInfo* const blockInfo = RtPtrToPtr<const BlockInfo*>(blockAddr);
    if (processedLen == 0U) {
        if (writeInfo->writeIdx - readInfo->readIdx > blockInfo->remainLen) {
            RT_LOG(
                RT_LOG_WARNING,
                "Aicpu printf buffer overflow, readIdx=%" PRIu64 ", writeIdx=%" PRIu64
                ", remainLen=%u. Reset readIdx to writeIdx to skip overwritten data.",
                readInfo->readIdx, writeInfo->writeIdx, blockInfo->remainLen);
            readInfo->readIdx = writeInfo->writeIdx;
            void* const deviceReadAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + sizeof(BlockInfo));
            (void)curDrv->MemCopySync(
                deviceReadAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE,
                false);
        }
        return RT_ERROR_NONE;
    }
    ret = ClearDumpData(curDrv, blockInfo->dumpAddr, blockInfo->remainLen, readInfo->readIdx, processedLen);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }

    if (writeInfo->writeIdx - readInfo->readIdx > blockInfo->remainLen) {
        readInfo->readIdx = writeInfo->writeIdx;
    } else {
        readInfo->readIdx = readInfo->readIdx + processedLen;
    }
    void* const deviceAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + sizeof(BlockInfo));
    ret = curDrv->MemCopySync(
        deviceAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE, false);
    COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u", ret);

    for (const DumpInfoHead* const dumpHead : dumpInfoHeads) {
        PrintAicpuDumpInfo(dumpHead);
    }
    ret =
        ExecuteKernelDfxInfoFunc(blockAddr, dumpReadStartAddr, totalReadBufLen, RT_KERNEL_DFX_INFO_CORE_TYPE_AICPU, 0);
    COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "Execute kernel dfx info func failed, ret=%u", ret);

    return RT_ERROR_NONE;
}

rtError_t ParseAicpuPrintfV2(void* addr, const size_t blockSize, Driver* curDrv, uint32_t userDeviceId)
{
    NULL_PTR_RETURN(curDrv, RT_ERROR_DRV_NULL);
    std::vector<uint8_t> hostData(blockSize, 0);
    rtError_t ret = curDrv->MemCopySync(hostData.data(), blockSize, addr, blockSize, RT_MEMCPY_DEVICE_TO_HOST, false);
    COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemCopySync d2h failed, ret=%u, deviceId=%u", ret, userDeviceId);

    uint8_t* const blockAddr = hostData.data();
    const BlockInfo* const blockInfo = RtPtrToPtr<const BlockInfo*>(blockAddr);
    BlockReadInfo* const readInfo = RtPtrToPtr<BlockReadInfo*>(blockAddr + sizeof(BlockInfo));
    const BlockWriteInfo* const writeInfo =
        RtPtrToPtr<const BlockWriteInfo*>(blockAddr + blockSize - sizeof(BlockWriteInfo));
    COND_RETURN_AND_MSG_INNER(
        (readInfo->readIdx > writeInfo->writeIdx), RT_ERROR_INVALID_VALUE,
        "The value of readIdx %" PRIu64 " must be less than or equal to that of writeIdx %" PRIu64 ".",
        readInfo->readIdx, writeInfo->writeIdx);
    COND_RETURN_AND_MSG_INNER(
        (blockInfo->remainLen == 0U), RT_ERROR_INVALID_VALUE, "remainLen is 0, invalid block configuration.");
    if (readInfo->readIdx == writeInfo->writeIdx) {
        RT_LOG(
            RT_LOG_DEBUG, "Aicpu block info writeIdx %" PRIu64 " has no info updates, deviceId=%u.",
            writeInfo->writeIdx, userDeviceId);
        return RT_ERROR_NONE;
    }

    const uint64_t readIdx = readInfo->readIdx;
    rtParseDfxInfoFunc const cb = GetParseDfxInfoFunc();
    if (cb != nullptr) {
        uint64_t consumedLen = 0U;
        rtDfxParseParam param = {blockAddr,           static_cast<uint64_t>(blockSize),   readIdx,
                                 writeInfo->writeIdx, RT_KERNEL_DFX_INFO_CORE_TYPE_AICPU, 0U,
                                 userDeviceId};
        cb(&param, &consumedLen);
        if (consumedLen == 0U) {
            if (writeInfo->writeIdx - readIdx >= blockInfo->remainLen) {
                readInfo->readIdx = writeInfo->writeIdx;
                void* const deviceReadAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + sizeof(BlockInfo));
                ret = curDrv->MemCopySync(
                    deviceReadAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE,
                    false);
                COND_RETURN_WARN(
                    (ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u, deviceId=%u", ret, userDeviceId);
            }
            RT_LOG(
                RT_LOG_DEBUG,
                "consumedLen=0, readIdx=%" PRIu64 ", writeIdx=%" PRIu64 ", data retained for next round, deviceId=%u",
                readIdx, writeInfo->writeIdx, userDeviceId);
            return RT_ERROR_NONE;
        }
        COND_RETURN_DEBUG(
            (consumedLen == 0U), RT_ERROR_NONE,
            "consumedLen=0, readIdx=%" PRIu64 ", writeIdx=%" PRIu64 ", data retained for next round, deviceId=%u",
            readIdx, writeInfo->writeIdx, userDeviceId);

        const uint64_t pendingLen = writeInfo->writeIdx - readIdx;
        const uint64_t availableData = pendingLen > blockInfo->remainLen ? blockInfo->remainLen : pendingLen;
        if (consumedLen > availableData) {
            RT_LOG(
                RT_LOG_WARNING, "consumedLen=%" PRIu64 " exceeds availableData=%" PRIu64 ", fallback to availableData.",
                consumedLen, availableData);
            consumedLen = availableData;
        }

        ret = ClearDumpData(curDrv, blockInfo->dumpAddr, blockInfo->remainLen, readIdx, consumedLen);
        if (ret != RT_ERROR_NONE) {
            return ret;
        }
        if (writeInfo->writeIdx - readIdx > blockInfo->remainLen) {
            readInfo->readIdx = writeInfo->writeIdx;
        } else {
            readInfo->readIdx = readIdx + consumedLen;
        }
    } else {
        RT_LOG(
            RT_LOG_WARNING,
            "no callback registered, readIdx=%" PRIu64 ", writeIdx=%" PRIu64 ", coreType=%u, coreId=%u, deviceId=%u",
            readIdx, writeInfo->writeIdx, RT_KERNEL_DFX_INFO_CORE_TYPE_AICPU, 0U, userDeviceId);
        readInfo->readIdx = writeInfo->writeIdx;
    }

    void* const deviceAddr = RtValueToPtr<void*>(RtPtrToValue(addr) + sizeof(BlockInfo));
    ret = curDrv->MemCopySync(
        deviceAddr, sizeof(BlockReadInfo), readInfo, sizeof(BlockReadInfo), RT_MEMCPY_HOST_TO_DEVICE, false);
    COND_RETURN_WARN((ret != RT_ERROR_NONE), ret, "MemCopySync h2d failed, ret=%u, deviceId=%u", ret, userDeviceId);

    return RT_ERROR_NONE;
}
} // namespace runtime
} // namespace cce
