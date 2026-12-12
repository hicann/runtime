/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "adx_dump_receive.h"
#include "adx_dump_file_name_internal.h"
#include "adx_dump_proto_codec.h"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "mmpa_api.h"
#include "memory_utils.h"
#include "common_utils.h"
#include "securec.h"
#include "adx_dump_process.h"
#include "adx_dump_record.h"
#include "adump_cc_mode.h"
#include "dump_op_cache.h"
#include "dump_memory.h"
#include "dump_datatype.h"
#include "dump_setting.h" // dump_mode 位常量（DUMP_MODE_INPUT/OUTPUT）——branch③落盘前过滤用
#include "dump/adump_device_pub.h"
#include "runtime/dev.h"  // ToUserDeviceId: rtGetUserDevIdByLogicDevId
#include "log/adx_log.h"
#include "proto/dump_task.pb.h"
namespace Adx {
namespace {
// ── 数据回传分支3/4 落盘产物拼装常量（与老 aicpu 文件布局逐字节同构，下游解析零改动）──
// 文件布局：[8B protoSize][DumpData proto][input 数据…][output 数据…]（dump_task.cpp:564-573 同构）；
// 分片上限 128MB（aicpu DUMP_SLICE_SIZE 同值，dump_stream_info.h 先例）。
constexpr uint32_t DUMP_FILE_SLICE_SIZE = 128U * 1024U * 1024U;

// REQ_WITH_ID dataBuf 定长 8B（类型由 flag 承载，无内层 reqType）
constexpr uint32_t REQ_WITH_ID_BUF_LEN = 8U;
// CHECKSUPPORT 请求 dataBuf：8B = dumpAbility(Int64)；兼容历史 12B = reqType(Int32)+
// dumpAbility(Int64)（对端多出的 4B 前缀是类型并入 flag 前的冗余残留）。两种形态
// ability 都在末 8B，按"实际长度-8"取偏移统一解析。
constexpr uint32_t CHECKSUPPORT_BUF_LEN = 8U;
// A2A3 归一流 id
constexpr uint32_t NORMALIZED_STREAM_ID = 65535U;

// 能力位图：bit0=REQ_WITH_ID，bit1=REQ_WITH_OPINFO，其余预留。
// host 编译期支持集：分支3/4 当前都已实现，两位全置。
constexpr uint64_t DUMP_SUPPORT_BIT_REQ_WITH_ID = 1ULL << 0;
constexpr uint64_t DUMP_SUPPORT_BIT_REQ_WITH_OPINFO = 1ULL << 1;

// 会话设备号（驱动/统一编号）换算成登记侧用的用户逻辑设备号。
// 设了 ASCEND_RT_VISIBLE_DEVICES 后两套编号不同（只可见物理卡 2、3 时，用户号 0、1 对应驱动号 2、3），
// 登记用 rtGetDevice 的用户号，回查拿到的是驱动号，直接当键必然 MISS。
// 换算走 rtGetUserDevIdByLogicDevId；该接口已废弃（RT_DEPRECATED_MESSAGE，本目标由
// RT_RUNTIME_DISABLE_DEPRECATED_WARNINGS 抑制告警），且在 arch5162/tiny 上是空桩——
// 换算失败时**原样返回输入值**，不能把有效号变成无效值（空桩产品上两套编号本就相同）。
uint32_t ToUserDeviceId(uint32_t logicDevId)
{
    int32_t userDevId = -1;
    if (logicDevId > static_cast<uint32_t>(INT32_MAX)) {
        return logicDevId;
    }
    if (rtGetUserDevIdByLogicDevId(static_cast<int32_t>(logicDevId), &userDevId) != RT_ERROR_NONE || userDevId < 0) {
        return logicDevId;
    }
    return static_cast<uint32_t>(userDevId);
}

// NOTILING 槽指向的 RuntimeTensorDesc：aicpusd_common.h 同名结构的逐字段镜像（pack(1)、1024B），
// host 只用 dataAddr/dtype/shape/originalShape 重算 size。
static constexpr int64_t DUMP_DESC_MAX_DIM_NUM = 32LL;
static constexpr size_t DUMP_DESC_DIM_ARRAY_LEN = 33U;
#pragma pack(push, 1)
struct DumpRuntimeTensorDesc {
    uint64_t dataAddr;      // 数据地址（解引用终点），0 表示无数据
    int64_t dataOffsetSize; // 不使用
    int64_t dtype;          // ge::DataType 取值空间
    int64_t shape[DUMP_DESC_DIM_ARRAY_LEN];
    int64_t originalShape[DUMP_DESC_DIM_ARRAY_LEN];
    int64_t format;    // 不使用
    int64_t subFormat; // 不使用
    uint64_t dataSize; // 不使用，见上
    uint8_t reserved[448U];
};
#pragma pack(pop)
static_assert(sizeof(DumpRuntimeTensorDesc) == 1024U, "DumpRuntimeTensorDesc must keep 1024 bytes");
static_assert(offsetof(DumpRuntimeTensorDesc, dataAddr) == 0U, "dataAddr offset mismatch");
static_assert(offsetof(DumpRuntimeTensorDesc, dtype) == 16U, "dtype offset mismatch");
static_assert(offsetof(DumpRuntimeTensorDesc, shape) == 24U, "shape offset mismatch");
static_assert(offsetof(DumpRuntimeTensorDesc, originalShape) == 288U, "originalShape offset mismatch");

} // namespace

// 路径分量消毒：opName/opType 文件名段与 modelName/modelId 目录层共用（aicpu ReplaceStringElem
// 同字符集：空格/./斜杠会破坏路径）。'.' 一并替换，路径分隔符与 ".." 均无法成形，目录层即防目录穿越；
// 降级回老路径的算子与新路径落同一目录，同名模型不分裂。
const std::set<char> INVALID_FILE_NAME_CHARS = {' ', '.', '/', '\\'};
constexpr char REPLACE_FILE_NAME_CHAR = '_';

std::string SanitizeName(const std::string& name)
{
    std::string sanitized = name;
    for (char& c : sanitized) {
        if (INVALID_FILE_NAME_CHARS.find(c) != INVALID_FILE_NAME_CHARS.end()) {
            c = REPLACE_FILE_NAME_CHAR;
        }
    }
    return sanitized;
}
// 目录分量超 NAME_MAX 255 时整层放弃 + WARN（截断名同样不可 grep，与缺失无异）。
constexpr size_t MAX_DIR_COMPONENT_LEN = 255U;

// 微秒粒度：与 aicpu 老链路（dump_task.cpp gettimeofday）对齐。落盘是追加写，
// 毫秒粒度下同名两次 dump 会把两段数据追加进同一文件（proto 头与数据段错位）。
uint64_t NowMicrosecond()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
}

// 登记缓存 Entry（登记时的下发侧视角）→ OperatorInfo（分支3/4 合流的数据载体）：字段一一同型直拷。
OperatorInfo CacheEntryToOpInfo(const DumpOpCache::Entry& entry)
{
    OperatorInfo opInfo{};
    opInfo.agingFlag = true;
    opInfo.taskId = entry.taskId;
    opInfo.streamId = entry.streamId;
    opInfo.deviceId = entry.deviceId;
    opInfo.contextId = entry.contextId;
    opInfo.opType = entry.opType;
    opInfo.opName = entry.opName;
    opInfo.tensorInfos = entry.tensorInfos;
    return opInfo;
}

// 读取 Device 数据：调用方是 HDC 回调线程（无 context），须经投递到拷贝 worker。
static bool ReadDeviceBytes(uint64_t devAddr, uint32_t devId, void* dst, size_t len)
{
    void* hostBuf = DumpMemory::CopyTensorData(
        reinterpret_cast<const void*>(static_cast<uintptr_t>(devAddr)), static_cast<uint64_t>(len), devId, true);
    IDE_CTRL_VALUE_FAILED(
        hostBuf != nullptr, return false, "D2H read failed. dev=%u, addr=0x%llx, size=%zu.", devId,
        static_cast<unsigned long long>(devAddr), len);
    HOST_RT_MEMORY_GUARD(hostBuf);
    const errno_t ret = memcpy_s(dst, len, hostBuf, len);
    IDE_CTRL_VALUE_FAILED(
        ret == EOK, return false, "Copy D2H buffer to local failed, ret=%d. dev=%u, addr=0x%llx, size=%zu.",
        static_cast<int32_t>(ret), devId, static_cast<unsigned long long>(devAddr), len);
    return true;
}

static bool ReadDeviceU64(uint64_t devAddr, uint32_t devId, uint64_t& val)
{
    return ReadDeviceBytes(devAddr, devId, &val, sizeof(val));
}

static void LogResolveFail(
    const DumpOpCache::Entry& entry, const TensorInfo& tensor, size_t idx, const char* addrKind, const int64_t* slotPtr,
    const uint64_t* descAddr, const std::string& reason)
{
    const char* reasonStr = reason.c_str();
    if (descAddr == nullptr) {
        IDE_LOGE(
            "args slot resolve failed (%s): %s. op=%s[%s], dev=%u, stream=%u, task=%u, type=%d[%zu], slot=%p. "
            "Resolve aborted, this request will not be dumped.",
            addrKind, reasonStr, entry.opName.c_str(), entry.opType.c_str(), entry.deviceId, entry.streamId,
            entry.taskId, static_cast<int32_t>(tensor.type), idx, slotPtr);
        return;
    }
    IDE_LOGE(
        "args slot resolve failed (%s): %s. op=%s[%s], dev=%u, stream=%u, task=%u, type=%d[%zu], slot=%p, desc=0x%llx. "
        "Resolve aborted, this request will not be dumped.",
        addrKind, reasonStr, entry.opName.c_str(), entry.opType.c_str(), entry.deviceId, entry.streamId, entry.taskId,
        static_cast<int32_t>(tensor.type), idx, slotPtr, static_cast<unsigned long long>(*descAddr));
}

// NOTILING 槽：槽 → 描述符地址 → DumpRuntimeTensorDesc → 数据地址/size/shape。
// 比 aicpu 多读整份描述符，区别是 host 把整个描述符 D2H 回来，然后重新计算数据大小、补齐 shape。
static bool ResolveNoTilingSlot(TensorInfo& tensor, size_t idx, const DumpOpCache::Entry& entry, uint32_t devId)
{
    const int64_t* const slotPtr = tensor.tensorAddr;
    const uint64_t slotAddr = reinterpret_cast<uint64_t>(slotPtr);
    uint64_t descAddr = 0U;
    if (!ReadDeviceU64(slotAddr, devId, descAddr)) {
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, "D2H read of the slot failed");
        return false;
    }
    if (descAddr == 0U) {
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, "slot holds a null descriptor address");
        return false;
    }
    DumpRuntimeTensorDesc desc{};
    if (!ReadDeviceBytes(descAddr, devId, &desc, sizeof(desc))) {
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, "D2H read of the tensor descriptor failed");
        return false;
    }
    if (desc.dataAddr == 0U) {
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, "descriptor holds a null data address");
        return false;
    }
    std::ostringstream reason;
    const GeDataType dtype = static_cast<GeDataType>(desc.dtype);
    if (DumpDataType::GetElementSize(dtype) < 0) {
        reason << "descriptor dtype " << desc.dtype << " has no fixed element size";
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, reason.str());
        return false;
    }
    // 负维数转 size_t 后变大数，同样被上界拦截
    const size_t dimNum = static_cast<size_t>(desc.shape[0U]);
    if (dimNum > static_cast<size_t>(DUMP_DESC_MAX_DIM_NUM)) {
        reason << "descriptor dim num " << dimNum << " exceeds " << DUMP_DESC_MAX_DIM_NUM;
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, reason.str());
        return false;
    }
    uint64_t dataNum = 1U;
    for (size_t i = 0U; i < dimNum; ++i) {
        const uint64_t dim = static_cast<uint64_t>(desc.shape[i + 1U]);
        if (desc.shape[i + 1U] < 0) {
            reason << "descriptor shape dim " << i << " is negative (value " << desc.shape[i + 1U] << ")";
            LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, reason.str());
            return false;
        }
        if ((dim != 0U) && (dataNum > (UINT64_MAX / dim))) {
            reason << "descriptor shape product overflows at dim " << i << " (value " << dim << ")";
            LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, reason.str());
            return false;
        }
        dataNum *= dim;
    }
    // 按元素个数折算字节数：亚字节类型按位进 8 取整，与 GE 的 GetSizeInBytes 一致
    uint64_t totalSize = 0U;
    if (!DumpDataType::GetTensorByteSize(dtype, dataNum, totalSize)) {
        reason << "descriptor byte size overflows (dtype " << desc.dtype << ", element num " << dataNum << ")";
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, reason.str());
        return false;
    }
    if ((tensor.tensorSize != 0U) && (totalSize > tensor.tensorSize)) {
        reason << "descriptor byte size " << totalSize << " exceeds registered size " << tensor.tensorSize;
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, reason.str());
        return false;
    }
    const size_t originDimNum = static_cast<size_t>(desc.originalShape[0U]);
    if (originDimNum > static_cast<size_t>(DUMP_DESC_MAX_DIM_NUM)) {
        reason << "descriptor origin dim num " << originDimNum << " exceeds " << DUMP_DESC_MAX_DIM_NUM;
        LogResolveFail(entry, tensor, idx, "notiling", slotPtr, &descAddr, reason.str());
        return false;
    }
    tensor.tensorAddr = reinterpret_cast<int64_t*>(static_cast<uintptr_t>(desc.dataAddr));
    tensor.tensorSize = static_cast<size_t>(totalSize);
    tensor.shape.assign(desc.shape + 1U, desc.shape + 1U + dimNum);
    tensor.originShape.assign(desc.originalShape + 1U, desc.originalShape + 1U + originDimNum);
    IDE_LOGD(
        "args slot resolved (notiling): type=%d[%zu], slot=%p -> desc=0x%llx -> data=0x%llx, dtype=%lld, "
        "dims=%zu, size=%zu.",
        static_cast<int32_t>(tensor.type), idx, slotPtr, static_cast<unsigned long long>(descAddr),
        static_cast<unsigned long long>(desc.dataAddr), static_cast<long long>(desc.dtype), dimNum, tensor.tensorSize);
    return true;
}

bool ResolveSlotAddress(OperatorInfo& opInfo, const DumpOpCache::Entry& entry, uint32_t devId)
{
    if (!entry.needResolveAddr) {
        return true;
    }
    for (size_t idx = 0U; idx < opInfo.tensorInfos.size(); ++idx) {
        auto& tensor = opInfo.tensorInfos[idx];
        if ((tensor.type != TensorType::INPUT) && (tensor.type != TensorType::OUTPUT)) {
            continue;
        }
        if (tensor.tensorAddr == nullptr) {
            continue;
        }
        if (tensor.addrType == AddressType::NOTILING) {
            // 登记值只作上界：真实 size 由描述符给出，解地址后覆盖；超出上界视为描述符异常
            if (!ResolveNoTilingSlot(tensor, idx, entry, devId)) {
                return false;
            }
            continue;
        }
        if (tensor.tensorSize == 0U) {
            IDE_LOGD(
                "args slot resolve: skipped for the tensor size is zero. type=%d[%zu], addr=%p, size=%zu.",
                static_cast<int32_t>(tensor.type), idx, tensor.tensorAddr, tensor.tensorSize);
            continue;
        }
        if (tensor.addrType == AddressType::RAW) {
            IDE_LOGD(
                "args slot resolve: raw address, copied directly. type=%d[%zu], addr=%p, size=%zu.",
                static_cast<int32_t>(tensor.type), idx, tensor.tensorAddr, tensor.tensorSize);
            continue;
        }
        // 其余按 TRADITIONAL 处理
        const int64_t* const slotPtr = tensor.tensorAddr;
        const uint64_t slotAddr = reinterpret_cast<uint64_t>(slotPtr);
        uint64_t dataAddr = 0U;
        if (!ReadDeviceU64(slotAddr, devId, dataAddr)) {
            LogResolveFail(entry, tensor, idx, "traditional", slotPtr, nullptr, "D2H read of the slot failed");
            return false;
        }
        if (dataAddr == 0U) {
            LogResolveFail(entry, tensor, idx, "traditional", slotPtr, nullptr, "slot holds a null data address");
            return false;
        }

        IDE_LOGD(
            "args slot resolved (traditional): type=%d[%zu], slot=%p -> data=0x%llx, size=%zu.",
            static_cast<int32_t>(tensor.type), idx, slotPtr, static_cast<unsigned long long>(dataAddr),
            tensor.tensorSize);
        tensor.tensorAddr = reinterpret_cast<int64_t*>(static_cast<uintptr_t>(dataAddr));
    }

    IDE_LOGI(
        "args slot resolve done. op=%s[%s], model=%s, dev=%u, stream=%u, task=%u, tensors=%zu.", entry.opName.c_str(),
        entry.opType.c_str(), entry.modelName.c_str(), entry.deviceId, entry.streamId, entry.taskId,
        opInfo.tensorInfos.size());
    return true;
}

// REQ_WITH_OPINFO 载荷 proto → TensorInfo 视图（proto 编解码已收敛至 adx_dump_proto_codec）。

// DumpData proto（文件头）拼装与反序列化见 adx_dump_proto_codec。

// stepId 目录层：dumpNumber = stepId*(iterPerLoop+1)+loopCond（aicpu GetDumpNumber 同公式）。
// 读取失败不加层（fail-open）。
bool TryAppendStepDir(std::string& dirSuffix, uint64_t stepIdAddr, uint64_t iterAddr, uint64_t loopAddr, uint32_t devId)
{
    if (stepIdAddr == 0U) {
        return false;
    }
    uint64_t stepId = 0;
    uint64_t iterPerLoop = 0;
    uint64_t loopCond = 0;
    const bool readOk = ReadDeviceU64(stepIdAddr, devId, stepId) &&
                        ((iterAddr == 0U) || ReadDeviceU64(iterAddr, devId, iterPerLoop)) &&
                        ((loopAddr == 0U) || ReadDeviceU64(loopAddr, devId, loopCond));
    if (!readOk) {
        IDE_LOGW(
            "read stepId addrs failed (dev D2H), skip step dir layer. devId: %u, stepIdAddr: 0x%llx.", devId,
            static_cast<unsigned long long>(stepIdAddr));
        return false;
    }
    const uint64_t dumpNumber = stepId * (iterPerLoop + 1U) + loopCond;
    dirSuffix += std::to_string(dumpNumber) + "/";
    return true;
}

namespace {
// 以下几个小工具只在本文件用（dump_step 解析），放匿名命名空间避免对外暴露符号。
// 十进制字面量转 uint64：只接受纯数字，溢出用回绕检测判非法。
bool StrToU64(const std::string& str, uint64_t& value)
{
    if (str.empty() || (str.size() > 20U)) {
        return false;
    }
    uint64_t parsed = 0U;
    for (const char c : str) {
        if ((c < '0') || (c > '9')) {
            return false;
        }
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        const uint64_t scaled = parsed * 10U;
        if ((scaled / 10U) != parsed) {
            return false;
        }
        const uint64_t sum = scaled + digit;
        if (sum < scaled) {
            return false;
        }
        parsed = sum;
    }
    value = parsed;
    return true;
}

// dump_step 解析小工具：本文件被 adx_hdc_dump_utest 也编译，而该目标源列表不含
// adump/common/str_utils.cpp，因此不复用 StrUtils（否则该目标链接失败）。
bool IsSpaceChar(char c) { return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\n'); }

std::string TrimSpaces(const std::string& str)
{
    size_t begin = 0U;
    while ((begin < str.size()) && IsSpaceChar(str[begin])) {
        ++begin;
    }
    size_t end = str.size();
    while ((end > begin) && IsSpaceChar(str[end - 1U])) {
        --end;
    }
    return str.substr(begin, end - begin);
}

// 按单字符分隔，保留空段（调用方决定空段怎么处理：dump_step 的 '|' 丢空段、'' '-' 判非法）。
std::vector<std::string> SplitByChar(const std::string& str, char delimiter)
{
    std::vector<std::string> out;
    std::string token;
    for (const char c : str) {
        if (c == delimiter) {
            out.emplace_back(token);
            token.clear();
            continue;
        }
        token.push_back(c);
    }
    out.emplace_back(token);
    return out;
}

// dump_step 的单段：纯数字时 start == end（单步），"a-b" 时是闭区间。
struct DumpStepRange {
    uint64_t start = 0U;
    uint64_t end = 0U;
};

// 单段解析：纯数字按单步处理，"a-b" 按闭区间处理（与 aicpu MatchAndInsert 同语法）。
bool ParseStepItem(const std::string& rawItem, DumpStepRange& out)
{
    const std::string item = TrimSpaces(rawItem);
    const std::vector<std::string> parts = SplitByChar(item, '-');
    if (parts.size() > 2U) {
        return false; // "1-2-3" 之类多段写法非法（aicpu 同款只认单步或单区间）
    }
    uint64_t start = 0U;
    if (!StrToU64(TrimSpaces(parts[0U]), start)) {
        return false;
    }
    uint64_t end = start;
    if (parts.size() == 2U) {
        if (!StrToU64(TrimSpaces(parts[1U]), end)) {
            return false;
        }
        if (start > end) {
            const uint64_t tmp = start;
            start = end;
            end = tmp;
        }
    }
    out.start = start;
    out.end = end;
    return true;
}

} // namespace

// 落盘步数过滤（新链路专用；老链路由 aicpu NeedDump 消费同一个 dump_step 字符串），
// 与 aicpu 的判定逐条对齐（dump_task.cpp NeedDump + dump_task_manager.cpp GetDumpStepFromString）：
//   1) 语法非法 → 整串作废、本请求不落盘 + WARN（老链路解析失败是整条登记被拒，同样一个文件都不落）；
//   2) 没有任何有效过滤项（空串 / "1||2" 里的空段被丢弃 / "|"）→ 等同未配置，全部落盘；
//   3) 配了过滤项但拿不到 stepId → 不落盘（NeedDump 首条：hasStepId=false 时只要有过滤项就返回 false）；
//   4) 否则步数落在任一项内才落盘。
// 先整串解析完再匹配：不能前面已命中就提前返回，否则 "1|xx" 会被当成只配了 1。
bool IsStepNeedDump(const std::string& dumpStep, bool hasDumpNumber, uint64_t dumpNumber)
{
    const std::vector<std::string> items = SplitByChar(dumpStep, '|');
    std::vector<DumpStepRange> ranges;
    ranges.reserve(items.size());
    for (const auto& rawItem : items) {
        if (rawItem.empty()) {
            continue; // 纯空段（"1||2"）aicpu DoSplit 直接丢弃；含空白的段不丢，走下面判非法
        }
        DumpStepRange range{};
        if (!ParseStepItem(rawItem, range)) {
            IDE_LOGW(
                "invalid dump_step \"%s\", treat step %llu as filtered out.", dumpStep.c_str(),
                static_cast<unsigned long long>(dumpNumber));
            return false;
        }
        ranges.emplace_back(range);
    }
    if (ranges.empty()) {
        return true; // 无有效过滤项 = 未配置，全部落盘
    }
    if (!hasDumpNumber) {
        IDE_LOGI("dump_step \"%s\" configured but no stepId addr, drop this request.", dumpStep.c_str());
        return false;
    }
    for (const auto& range : ranges) {
        if ((dumpNumber >= range.start) && (dumpNumber <= range.end)) {
            return true;
        }
    }
    return false;
}

// 读登记条目的 stepId 三地址算 dumpNumber（与 aicpu GetDumpNumber 同一公式）；
// 未下发或读取失败返回 false。复用 TryAppendStepDir 的读取与拼层逻辑，两处口径一致。
bool TryComputeDumpNumber(const DumpOpCache::Entry& entry, uint64_t& dumpNumber)
{
    std::string stepDir;
    if (!TryAppendStepDir(stepDir, entry.stepIdAddr, entry.iterPerLoopAddr, entry.loopCondAddr, entry.deviceId)) {
        return false;
    }
    if (!stepDir.empty() && (stepDir.back() == '/')) {
        stepDir.pop_back();
    }
    return StrToU64(stepDir, dumpNumber);
}

// 分支③落盘前的步数判定：先算 dumpNumber（拼名也要用，故出参带回），再按 dump_step 过滤。
// 返回 false 表示本条请求不落盘（调用方应答成功后直接返回）。日志只在这里打一处。
bool ResolveDumpStep(const DumpOpCache::Entry& entry, uint64_t& dumpNumber, bool& hasDumpNumber)
{
    hasDumpNumber = TryComputeDumpNumber(entry, dumpNumber);
    if (IsStepNeedDump(entry.dumpStep, hasDumpNumber, dumpNumber)) {
        return true;
    }
    IDE_LOGI(
        "req_with_id filtered by dump_step, drop request. op %s[%s], streamId: %u, taskId: %u, dump_step: %s.",
        entry.opName.c_str(), entry.opType.c_str(), entry.streamId, entry.taskId, entry.dumpStep.c_str());
    return false;
}

// 落盘文件名：dumpPath/<deviceId>/[<modelName>/][<modelId>/][<dumpNumber>/]<opType>...
// 各目录层有则加（与老链路 OpDumpTask::DumpPath 同款语义），未下发不加层。
// 入参取登记条目：model/step 层的信息都在条目里，直接读字段，不经过 OperatorInfo.additionalInfo 中转。
// —— 与 EP 老链路（aicpu 拼名）逐字段对齐：数字段严格 3 段，序号段不进文件名——
// 测试框架/下游脚本按 3 段数字解析（4 段会整体失配），唯一性靠时间戳（老链路同款）。
std::string BuildDumpFileName(const DumpOpCache::Entry& entry, bool hasDumpNumber, uint64_t dumpNumber)
{
    // 落盘目录必须取**用户配置的 dump_path**（acl.json / SetDumpConfig 下发，由
    // DumpManager::SetDumpConfig 发布到 DumpOpCache）——AdxDumpRecord::GetDumpPath()
    // 是 HDC remote dump record 的临时目录，语义不符。
    std::string dumpPath = DumpOpCache::GetConfiguredDumpPath();
    if (dumpPath.empty()) {
        dumpPath = AdxDumpRecord::Instance().GetDumpPath(); // 兜底：未配置时退回记录临时目录
    }
    if (!dumpPath.empty() && dumpPath.back() != '/') {
        dumpPath.push_back('/');
    }
    std::string modelDir;
    if (!entry.modelName.empty()) {
        const std::string safeModelName = SanitizeName(entry.modelName);
        if (safeModelName.size() > MAX_DIR_COMPONENT_LEN) {
            IDE_LOGW(
                "model_name exceeds dir component limit, drop model layer. len=%zu, max=%zu.", safeModelName.size(),
                MAX_DIR_COMPONENT_LEN);
        } else {
            modelDir = safeModelName + "/";
        }
    }
    // modelId 层：仅 GE 下发过 model_id 才加（proto oneof set-ness 直传的布尔）。
    if (entry.hasModelId) {
        modelDir += SanitizeName(std::to_string(entry.modelId)) + "/";
    }
    // stepId 层：下发了 step_id_addr 才加，落盘请求到达时读值算 dumpNumber（aicpu GetDumpNumber 同公式）。
    if (hasDumpNumber) {
        modelDir += std::to_string(dumpNumber) + "/";
    }
    std::ostringstream oss;
    // modelDir（modelName/modelId/stepId 有则加层）各层经 SanitizeName 消毒，空则原路径
    oss << dumpPath << entry.deviceId << "/" << modelDir << SanitizeName(entry.opType) << "."
        << SanitizeName(entry.opName) << "." << entry.taskId << "." << entry.streamId << "." << NowMicrosecond();
    return oss.str();
}

// 单参形态：stepId 层自行读取（分支④与直测用；分支③用预读重载，避免一次请求两次 D2H）。
std::string BuildDumpFileName(const DumpOpCache::Entry& entry)
{
    uint64_t dumpNumber = 0U;
    const bool hasDumpNumber = TryComputeDumpNumber(entry, dumpNumber);
    return BuildDumpFileName(entry, hasDumpNumber, dumpNumber);
}

namespace {

// SOC 直调线程标记：DispatchDirect 入口置位（RAII 复位），落盘分流用。
// SOC（一体机）内存紧张，新链路分片同步直写磁盘、不入异步队列——异步队列满时
// （cgroup 内存 85% 且积压超阈值）Push 无限阻塞，会把 aicpu 直调线程反压到落盘速度；
// EP 形态内存充裕且收包在 HDC 回调线程（回调内不可写盘），保持异步入队。
thread_local bool g_inSocDirectCall = false;
struct SocDirectCallGuard {
    SocDirectCallGuard() { g_inSocDirectCall = true; }
    ~SocDirectCallGuard() { g_inSocDirectCall = false; }
};

// SOC 同步直写：组一条分片形态的 DumpChunk 后直接落盘（复用现役同步写盘入口，
// 建目录/查盘满/写失败清理齐备）。写盘失败同步折返——aicpu 直调当场拿到错误码。
bool WriteFileChunkSync(const std::string& fileName, const uint8_t* data, uint32_t len)
{
    IDE_CTRL_VALUE_FAILED(
        fileName.size() < MAX_FILE_PATH_LENGTH, return false, "fileName too long: %zu, must be less than %u",
        fileName.size(), MAX_FILE_PATH_LENGTH);
    // DumpChunk 为变长尾部结构（fileName[4096] + 标量字段 + 柔性 dataBuf），按实长栈上构造
    const uint32_t chunkLen = static_cast<uint32_t>(sizeof(DumpChunk) + len);
    std::vector<uint8_t> chunkBuf(chunkLen, 0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(chunkBuf.data());
    IDE_CTRL_VALUE_FAILED(
        strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, fileName.c_str()) == EOK, return false,
        "copy file name failed");
    chunk->bufLen = len;
    chunk->flag = IDE_DUMP_FILE_CHUNK;
    chunk->isLastChunk = 1U;
    chunk->offset = -1; // 追加写
    IDE_CTRL_VALUE_FAILED(memcpy_s(chunk->dataBuf, len, data, len) == EOK, return false, "memcpy failed");
    if (!AdxDumpRecord::Instance().RecordDumpDataToDisk(*chunk)) {
        IDE_LOGE("soc sync write dump chunk failed, file: %s, len: %u.", fileName.c_str(), len);
        return false;
    }
    return true;
}

// 组一条老形态文件分片消息并入落盘队列。offset=-1 追加写，isLastChunk 由调用方标。
// SOC 直调线程改为同步直写（见 WriteFileChunkSync），不占用异步队列内存。
// 组包复用 AdxMsgProto::BuildDumpChunkMsg 单一实现（防止两条路径 DumpChunk 字节布局漂移）。
bool PushFileChunkToQueue(const std::string& fileName, const uint8_t* data, uint32_t len, uint32_t isLastChunk)
{
    if (g_inSocDirectCall) {
        return WriteFileChunkSync(fileName, data, len);
    }
    IdeDumpChunk ideChunk = {};
    ideChunk.fileName = const_cast<char*>(fileName.c_str());
    ideChunk.dataBuf = const_cast<unsigned char*>(data);
    ideChunk.bufLen = len;
    ideChunk.isLastChunk = isLastChunk;
    ideChunk.offset = -1;                // 追加写
    ideChunk.flag = IDE_DUMP_FILE_CHUNK; // 显式老分片形态（消费侧按老路处理）
    SharedPtr<MsgProto> msgPtr;
    IDE_CTRL_VALUE_FAILED(
        AdxMsgProto::BuildDumpChunkMsg(ideChunk, msgPtr) == IDE_DAEMON_NONE_ERROR, return false,
        "build dump chunk msg failed, file: %s, len: %u.", fileName.c_str(), len);
    HostDumpDataInfo info = {msgPtr, msgPtr->sliceLen};
    return AdxDumpRecord::Instance().RecordDumpDataToQueue(info);
}

// 128MB 分片上下文（ChunkContext 同构，dump_stream_info.cpp:330）：offset=当前写入位置。
struct FileChunkContext {
    std::vector<uint8_t> buffer;
    size_t offset;
    std::string fileName;
};

// 冲刷当前分片入队（FlushCurrentChunk 同构）。
bool FlushFileChunk(FileChunkContext& ctx, uint32_t isLastChunk)
{
    if (ctx.offset == 0U) {
        return true;
    }
    const bool ok =
        PushFileChunkToQueue(ctx.fileName, ctx.buffer.data(), static_cast<uint32_t>(ctx.offset), isLastChunk);
    ctx.offset = 0U;
    return ok;
}

// 非法条目（地址空/尺寸 0）的等长零占位：proto 头按原条目声明，跳过不写会让
// 数据段与头部错位——与拷贝失败路径同口径（字节守恒），逐段补零并按需冲刷尾片。
bool AppendZeroPlaceholder(FileChunkContext& ctx, uint64_t totalSize, bool isLastTensor)
{
    uint64_t remainSize = totalSize;
    while (remainSize > 0U) {
        size_t space = ctx.buffer.size() - ctx.offset;
        if (space == 0U) {
            IDE_CTRL_VALUE_FAILED(FlushFileChunk(ctx, 0U), return false, "flush chunk failed");
            space = ctx.buffer.size();
        }
        const size_t zeroSize = std::min(space, static_cast<size_t>(remainSize));
        const int32_t cpyZero = memset_s(ctx.buffer.data() + ctx.offset, space, 0, zeroSize);
        IDE_CTRL_VALUE_FAILED(cpyZero == EOK, return false, "memset zero placeholder failed");
        ctx.offset += zeroSize;
        remainSize -= zeroSize;
    }
    if (isLastTensor && ctx.offset >= ctx.buffer.size()) {
        IDE_CTRL_VALUE_FAILED(FlushFileChunk(ctx, 1U), return false, "flush last chunk failed");
    }
    return true;
}

// 单 tensor 拷入分片缓冲：投递 worker 逐段拷 → 满片冲刷。判向在 worker 侧
// （本线程无 context，判向必踩三连 ERROR；判向结果也不改变拷贝行为）。
// 成功/失败两个分支共用同一段"写入 + 推进 + 按需冲刷"尾段。
bool CopyTensorToFileChunk(const TensorInfo& tensor, FileChunkContext& ctx, bool isLastTensor, uint32_t devId)
{
    size_t remainSize = tensor.tensorSize;
    size_t srcOffset = 0U;
    while (remainSize > 0U) {
        size_t space = ctx.buffer.size() - ctx.offset;
        if (space == 0U) {
            IDE_CTRL_VALUE_FAILED(FlushFileChunk(ctx, 0U), return false, "flush chunk failed");
            space = ctx.buffer.size();
        }
        const size_t copySize = std::min(space, remainSize);
        const uint8_t* srcAddr = reinterpret_cast<const uint8_t*>(tensor.tensorAddr) + srcOffset;
        // 判向下沉到 worker：本处是 HDC 回调线程（无 context），判向查询会调需 ctx 的
        // rt 接口并刷 EE1018/107002 三连 ERROR；且判向结果不改变拷贝行为
        // （worker 内两类源统一按 D2H，见 DoRtCopyToHost），直接投递行为等价。
        void* hostData = DumpMemory::CopyTensorData(srcAddr, copySize, devId, true);
        if (hostData == nullptr) {
            // 字节守恒：跳过不写会让后续 tensor 整体读偏，写等长 0 占位并记 ERROR。
            IDE_LOGE(
                "copy tensor data failed, addr: %p, size: %zu, write zero-filled placeholder.",
                static_cast<const void*>(srcAddr), copySize);
            const int32_t cpyZero = memset_s(ctx.buffer.data() + ctx.offset, space, 0, copySize);
            IDE_CTRL_VALUE_FAILED(cpyZero == EOK, return false, "memset zero placeholder failed");
        } else {
            HOST_RT_MEMORY_GUARD(hostData);
            IDE_CTRL_VALUE_FAILED(
                memcpy_s(ctx.buffer.data() + ctx.offset, space, hostData, copySize) == EOK, return false,
                "memcpy failed");
        }
        ctx.offset += copySize;
        srcOffset += copySize;
        remainSize -= copySize;
        if (ctx.offset >= ctx.buffer.size() && remainSize == 0U && isLastTensor) {
            IDE_CTRL_VALUE_FAILED(FlushFileChunk(ctx, 1U), return false, "flush last chunk failed");
        }
    }
    return true;
}
} // namespace

int32_t AdxDumpReceive::Init()
{
    init_ = true;
    return IDE_DAEMON_OK;
}

// SOC 直调入口：实现为 Dispatch 本体的一薄层适配——
// device 库（libadump.so，aicpu 侧）dlopen("libascend_dump.so", RTLD_NOLOAD) 判 SOC（本进程已加载
// ⇔ 非空）后 dlsym 本符号直调。入参即 wire 形态 IdeDumpChunk（与 IdeDumpData 完全同参，aicpu 零改动），
// Dispatch 吃 MsgProto+Adx::DumpChunk（EP 收包形态）——此处拼一条等价 data 消息后走同一分发。
// SOC 无 hdc 通路：CommHandle 空壳，各分支的应答 Send 失败被 IDE_CTRL_VALUE_WARN 吸收为日志
// （同步语义靠返回值承载，不依赖应答）；落盘照常（AdxDumpRecord 单例同进程共享）。
// 应答收敛（2026-11-17 改造）：Dispatch 只受理并回填 DumpResponse，应答动作统一在调用方完成。
// SOC 与 EP 的差异只有"能不能真发应答"这一点：
//   - EP：Receive 内按 resp.needSend 走 SendResponse 并校验发送结果；
//   - SOC：空壳 CommHandle 无应答通路 → 降为日志，同步语义由返回值承载（aicpu 直调）。
int32_t AdxDumpReceive::DispatchDirect(
    const CommHandle& handle, const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk)
{
    // SOC 直调线程标记：本函数是 SOC 直调唯一入口，置于此处判定零成本且不会误判；
    // RAII 保证任何返回路径（含异常）复位，EP 收包线程不受影响。
    const SocDirectCallGuard socGuard;
    // 默认实例即可：Dispatch 不依赖对象状态（无状态分发），类内访问 protected 成员。
    AdxDumpReceive receiver;
    DumpResponse resp;
    const int32_t dispatchRet = receiver.Dispatch(handle, msgPtr, dumpChunk, resp);
    IDE_CTRL_VALUE_FAILED(
        dispatchRet == IDE_DAEMON_OK, return IDE_DAEMON_ERROR, "soc direct dispatch failed, flag: %d",
        static_cast<int32_t>(dumpChunk.flag));
    if (resp.needSend) {
        // SOC 空壳 handle 写应答必然失败，不发；按业务状态折算返回码（同步语义）
        IDE_LOGI(
            "soc direct dump request done, flag: %d, status: %d.", static_cast<int32_t>(dumpChunk.flag),
            static_cast<int32_t>(resp.status));
        return (resp.status == MsgStatus::MSG_STATUS_NONE_ERROR) ? IDE_DAEMON_NONE_ERROR : IDE_DAEMON_ERROR;
    }
    return IDE_DAEMON_NONE_ERROR; // 分支已自行应答（CHECKSUPPORT 位图走 SendMsgData）
}

namespace {
// AdumpHandleDumpRequest 的入参校验（自函数体拆出，主流程只留「校验 → 组装 → 分发」三步）。
// 分两类，缺一不可：
//   ① 指针/长度合法性——空指针、空负载、零长度、长度溢出（bufLen 逼近 UINT32_MAX 时与
//      sizeof(DumpChunk) 相加会回绕，组装侧宏虽也防，但此处更早拒绝并给出独立错误码）；
//   ② fileName 业务语义——**按 flag 分支**：新链路（CHECKSUPPORT/REQ_WITH_ID/REQ_WITH_OPINFO）
//      fileName 恒为空串，正是"本块是算子信息而非文件分片"的区分标志；只有老文件分片
//      （NONE_FLAG/FILE_CHUNK）才要求非空路径。此前无条件校验非空，导致 SOC 形态下 device
//      直调本入口时所有新 flag 请求都被判 INVALID_PARAM(5)，aicpu 据此判定 host 不支持而
//      回退老逻辑，新链路在 SOC 上形同未启用。
// 长度/终止性校验不在此处重复：与 strcpy_s 边界同源的"是否装得下定长数组"判定统一由
// AdxMsgProto::BuildDumpChunkMsg 负责（单一事实来源）。
int32_t ValidateDumpRequest(const struct ::IdeDumpChunk* dumpChunk)
{
    IDE_CTRL_VALUE_FAILED(dumpChunk != nullptr, return IDE_DAEMON_INVALID_PARAM_ERROR, "dumpChunk is nullptr");
    IDE_CTRL_VALUE_FAILED(dumpChunk->dataBuf != nullptr, return IDE_DAEMON_INVALID_PARAM_ERROR, "dataBuf is null");
    IDE_CTRL_VALUE_FAILED(dumpChunk->bufLen > 0U, return IDE_DAEMON_INVALID_PARAM_ERROR, "bufLen is 0");
    if (UINT32_MAX - sizeof(DumpChunk) <= dumpChunk->bufLen) {
        return IDE_DAEMON_INTERGER_REVERSED_ERROR;
    }
    const bool isLegacyFileChunk = (dumpChunk->flag == IDE_DUMP_NONE_FLAG) || (dumpChunk->flag == IDE_DUMP_FILE_CHUNK);
    if (isLegacyFileChunk) {
        // 先判空再查首字符（顺序不可颠倒）：老 flag 的 fileName 必须是真实路径，
        // 空指针/空串一律按参数错误拒绝。
        IDE_CTRL_VALUE_FAILED(
            (dumpChunk->fileName != nullptr) && (dumpChunk->fileName[0] != '\0'), return IDE_DAEMON_INVALID_PARAM_ERROR,
            "fileName is null or empty");
    }
    return IDE_DAEMON_NONE_ERROR;
}
} // namespace

extern "C" ADX_DUMP_RECEIVE_API int32_t AdumpHandleDumpRequest(const struct ::IdeDumpChunk* dumpChunk)
{
    // ⓪ fileName 空指针→空串兜底：新 flag 的 wire 形态可能无路径（fileName 可空）。
    // 兜底放在本 host 侧入口而非 device/ 入口——IdeDumpData 所在 device/ 目录是 driver
    // 包代码，本仓不涉及。老 flag（文件分片）fileName 必须是真实路径，维持"空指针/
    // 空串按参数错误拒绝"语义。
    IdeDumpChunk safeChunk = {};
    const IdeDumpChunk* effectiveChunk = dumpChunk;
    if ((dumpChunk != nullptr) && (dumpChunk->flag != IDE_DUMP_NONE_FLAG) && (dumpChunk->flag != IDE_DUMP_FILE_CHUNK)) {
        if (dumpChunk->fileName == nullptr) {
            safeChunk = *dumpChunk;
            safeChunk.fileName = const_cast<char*>("");
            effectiveChunk = &safeChunk;
        }
    }
    // ① 入参校验（含 fileName 按 flag 分支的业务语义）
    const int32_t checkRet = ValidateDumpRequest(effectiveChunk);
    IDE_CTRL_VALUE_FAILED(checkRet == IDE_DAEMON_NONE_ERROR, return checkRet, "validate dump request failed");

    // ② 组装 IDE_DUMP_REQ 数据消息——与 device 侧 HDC 发送路径共用同一实现（字节布局单一事实来源）
    SharedPtr<MsgProto> msgPtr;
    const IdeErrorT buildRet = AdxMsgProto::BuildDumpChunkMsg(*effectiveChunk, msgPtr);
    IDE_CTRL_VALUE_FAILED(
        buildRet == IDE_DAEMON_NONE_ERROR, return static_cast<int32_t>(buildRet), "assemble dump chunk failed");

    // ③ 进程内分发：SOC 空壳 handle 无应答通路，同步语义由返回值承载
    CommHandle socHandle{}; // 写应答必然失败走 WARN 分支，落盘不受影响
    return AdxDumpReceive::DispatchDirect(
        socHandle, msgPtr, *reinterpret_cast<DumpChunk*>(msgPtr->data)); // 错误码即返回值（同步语义）
}

int32_t AdxDumpReceive::Process(const CommHandle& handle, const SharedPtr<MsgProto>& proto)
{
    // hand shake control(sent by IdeDumpStart)
    if (proto->msgType == MsgType::MSG_CTRL && proto->status == MsgStatus::MSG_STATUS_HAND_SHAKE) {
        IdeErrorT err = AdxMsgProto::SendResponse(
            handle, (CmdClassT)proto->reqType, proto->devId, MsgStatus::MSG_STATUS_NONE_ERROR);
        if (err != IDE_DAEMON_NONE_ERROR) {
            IDE_LOGE(
                "send dump handshake response failed! device(id:%u,session:%zu), err: %d", proto->devId, handle.session,
                err);
            return err;
        }
    } else {
        IDE_LOGW(
            "receive invalid ctrl msg! device(id:%u,session:%zu), type: %d, status: %d", proto->devId, handle.session,
            proto->msgType, proto->status);
        return IDE_DAEMON_OK;
    }
    // store client session(persistent session. must be closed before close server)
    AdxCommHandle adxHandle = const_cast<AdxCommHandle>(&handle);
    StoreSession(proto->devId, adxHandle);
    // read dump data(sent by IdeDumpData) and end dump control(sent by IdeDumpEnd)
    int32_t ret = Receive(handle, proto);
    ReleaseSession(proto->devId, adxHandle);
    return ret;
}

int32_t AdxDumpReceive::Receive(const CommHandle& handle, const SharedPtr<MsgProto>& proto)
{
    int32_t length = 0;
    uint32_t protoHeaderLen = static_cast<uint32_t>(sizeof(MsgProto));
    uint32_t chunkHeaderLen = static_cast<uint32_t>(sizeof(DumpChunk));
    MsgProto* msg = nullptr;
    while (init_) {
        IDE_LOGI("receiving new dump data from device(id:%u,session:%zu)", proto->devId, handle.session);
        int ret = AdxCommOptManager::Instance().Read(handle, (IdeRecvBuffT)&msg, length, COMM_OPT_BLOCK);
        IDE_CTRL_VALUE_WARN(
            ret == IDE_DAEMON_OK, return ret, "read dump data error. device(id:%u,session:%zu), err:%d", proto->devId,
            handle.session, ret);
        IDE_CTRL_VALUE_WARN(
            msg != nullptr && length >= 0,
            {
                IdeXfree(msg);
                return IDE_DAEMON_ERROR;
            },
            "dump data is invalid. device(id:%u,session:%zu)", proto->devId, handle.session);

        uint32_t protoEntryLen = static_cast<uint32_t>(length);
        IDE_CTRL_VALUE_WARN(
            protoEntryLen >= protoHeaderLen,
            {
                IdeXfree(msg);
                return IDE_DAEMON_ERROR;
            },
            "recvLen(%u) too small for MsgProto header(%u bytes)", protoEntryLen, protoHeaderLen);

        SharedPtr<MsgProto> msgPtr(msg, IdeXfree);
        msg = nullptr;
        if (msgPtr->msgType == MsgType::MSG_CTRL) {
            if (msgPtr->status == MsgStatus::MSG_STATUS_DATA_END) {
                IDE_LOGI(
                    "received dump ctrl msg from device(id:%u,session:%zu), end transfer dump data", proto->devId,
                    handle.session);
                return IDE_DAEMON_OK;
            } else {
                continue;
            }
        }
        uint32_t protoDataLen = protoEntryLen - protoHeaderLen;
        IDE_CTRL_VALUE_WARN(
            msgPtr->sliceLen == protoDataLen, return IDE_DAEMON_ERROR,
            "msg sliceLen(%u) not equal actual msg data buffer size(%u)", msgPtr->sliceLen, protoDataLen);

        IDE_CTRL_VALUE_WARN(
            protoDataLen >= chunkHeaderLen, return IDE_DAEMON_ERROR,
            "msg dataLen(%u) too small for DumpChunk header(%u)", protoDataLen, chunkHeaderLen);

        DumpChunk* dumpChunk = reinterpret_cast<DumpChunk*>(msgPtr->data);
        uint32_t chunkDataLen = protoDataLen - chunkHeaderLen;
        IDE_CTRL_VALUE_WARN(
            dumpChunk->bufLen <= chunkDataLen, return IDE_DAEMON_ERROR,
            "chunk bufLen(%u) exceeds actual chunk data buffer size(%u)", dumpChunk->bufLen, chunkDataLen);
        const size_t fileNameLen = strnlen(dumpChunk->fileName, MAX_FILE_PATH_LENGTH);
        IDE_CTRL_VALUE_WARN(
            fileNameLen < MAX_FILE_PATH_LENGTH, return IDE_DAEMON_INVALID_PATH_ERROR,
            "fileName is too long, len=%zu, no longer than %u length", fileNameLen, MAX_FILE_PATH_LENGTH);

        // 四分支分发（判别器=DumpChunk.flag，外层 reqType 恒 IDE_DUMP_REQ 不参与判定）。
        // 返回契约：OK=已应答（含错误码应答），继续收包；ERROR=通断类失败（发送失败/未知 flag），结束本轮。
        // CC 机密计算限制（master 侧新语义）：仅 HAL_CC_MODE_NORMAL 受限；受限时跳过入队但仍应答——
        // 该门控位于分发之前，对四种 flag 一致生效（与 master 分支2 的老路径行为对齐）。
        if (IsCcDumpRestricted(static_cast<int32_t>(proto->devId))) {
            IdeErrorT restrictedErr =
                AdxMsgProto::SendResponse(handle, proto->reqType, proto->devId, MsgStatus::MSG_STATUS_NONE_ERROR);
            IDE_CTRL_VALUE_FAILED(
                restrictedErr == IDE_DAEMON_NONE_ERROR, return IDE_DAEMON_ERROR,
                "send dump handshake response failed! device(id:%u,session:%zu), err: %d", proto->devId, handle.session,
                restrictedErr);
            continue;
        }
        // 【2026-11-17 改造】统一应答点（对齐 master 原貌的"业务处理 → 统一应答"结构）：
        // Dispatch 只受理并回填 DumpResponse，应答在此一次性发出——避免各 handler 内散落
        // SendResponse（改造前 10 处调用 / 6 处 SOC 空壳样板）。needSend=false 仅用于
        // CHECKSUPPORT（位图应答走 SendMsgData，非 status 应答）。
        DumpResponse resp;
        const int32_t dispatchRet = Dispatch(handle, msgPtr, *dumpChunk, resp);
        ret = dispatchRet;
        IDE_CTRL_VALUE_WARN(
            ret == IDE_DAEMON_OK, return IDE_DAEMON_ERROR,
            "dispatch dump request failed. device(id:%u,session:%zu), flag: %d", proto->devId, handle.session,
            dumpChunk->flag);
        if (resp.needSend) {
            IdeErrorT sendErr = AdxMsgProto::SendResponse(handle, msgPtr->reqType, msgPtr->devId, resp.status);
            IDE_CTRL_VALUE_FAILED(
                sendErr == IDE_DAEMON_NONE_ERROR, return IDE_DAEMON_ERROR,
                "send dump response failed! device(id:%u,session:%zu), flag: %d, status: %d, err: %d", msgPtr->devId,
                handle.session, static_cast<int32_t>(dumpChunk->flag), static_cast<int32_t>(resp.status),
                static_cast<int32_t>(sendErr));
        }
    }
    return IDE_DAEMON_OK;
}

int32_t AdxDumpReceive::Dispatch(
    const CommHandle& handle, const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk, DumpResponse& resp)
{
    // 分支判据（IdeDumpFlag）：
    //  ①flag=CHECKSUPPORT → 能力探测应答（位图在应答 dataBuf，SendMsgData 发送）
    //  ②flag=NONE/FILE_CHUNK → 老文件分片原样（老包零改动前提：aicpu 现役仅填 NONE）
    //  ③flag=REQ_WITH_ID → 8B 反查登记缓存 → 拷贝 → 入队 → 应答
    //  ④flag=REQ_WITH_OPINFO → DumpData proto 解析 → 不反查，拷贝入队复用③
    // 分支命中锚点（INFO 常驻，非临时诊断）：dump 问题定位的第一手信息——对方消息
    // 究竟落到哪个 flag 分支，供上层脚本判定新链路是否真的生效。
    IDE_LOGI(
        "dump request dispatched, flag: %d, bufLen: %u, devId: %u, session: %zu.", static_cast<int32_t>(dumpChunk.flag),
        dumpChunk.bufLen, msgPtr->devId, handle.session);
    // 设备号以连接为准：设备侧组装 dump 数据消息时把包头里的设备号固定填 0，多卡下算子不在 0 号
    // 设备时，按消息里的设备号反查登记会未命中（算子任务报错），拷贝 worker 也会按 0 号设备恢复 context。
    // 连接所属的设备号在握手时按连接登记（StoreSession），取到就用它。
    // 进程内直调（SOC）没有连接可查：其消息由 AdumpHandleDumpRequest 组装，包头设备号同样固定为 0，
    // 此处沿用该值（单 device 形态下 0 恰好正确；多 device 直调形态尚未启用）。
    uint32_t effectiveDevId = msgPtr->devId;
    uint32_t sessionDevId = 0U;
    if (!g_inSocDirectCall && GetSessionDeviceId(handle, sessionDevId)) {
        // 会话号是驱动/统一编号；登记键用的是用户逻辑号，须换算后再当键（见 ToUserDeviceId）。
        // 未设可见设备列表时换算是恒等变换，多卡（不设列表）场景靠这一步与前一步一起纠正为真实设备号。
        effectiveDevId = ToUserDeviceId(sessionDevId);
    }
    if (effectiveDevId != msgPtr->devId) {
        // 按设计必然出现（设备侧每条数据消息都把包头设备号填 0），不是异常：留 DEBUG 级痕迹即可。
        IDE_LOGD(
            "dump msg devId(%u) replaced by the device id of its connection(%u). flag: %d, session: %zu.",
            msgPtr->devId, effectiveDevId, static_cast<int32_t>(dumpChunk.flag), handle.session);
    }
    // 设备号随每次调用按值下传（下面对应的 Handle* 都带 effectiveDevId），拷贝任务自带
    // 该快照、worker 按任务恢复设备绑定——不再写进程级共享提示，多请求线程并发时不会
    // 互相覆盖（后到者的设备号不会影响前一个请求的拷贝）。
    switch (dumpChunk.flag) {
        case IDE_DUMP_CHECKSUPPORT:
            return HandleCheckSupport(handle, dumpChunk.dataBuf, dumpChunk.bufLen, resp);
        case IDE_DUMP_REQ_WITH_ID:
            return HandleDumpReqWithId(effectiveDevId, dumpChunk.dataBuf, dumpChunk.bufLen, resp);
        case IDE_DUMP_REQ_WITH_OPINFO:
            return HandleDumpReqWithOpInfoFallback(effectiveDevId, msgPtr, dumpChunk, resp);
        case IDE_DUMP_NONE_FLAG:
        case IDE_DUMP_FILE_CHUNK:
            return HandleLegacyFileChunk(msgPtr, dumpChunk, resp);
        default:
            // 未知 flag（对端比本包新）：按老分片容错会写坏文件（fileName 语义已不同），也无法构造应答——
            // 记日志结束本轮收包，对端收超时/错误自会回退；不崩溃，等两侧版本对齐。
            IDE_LOGE(
                "unknown dump chunk flag: %d, device(id:%u,session:%zu).", static_cast<int32_t>(dumpChunk.flag),
                msgPtr->devId, handle.session);
            return IDE_DAEMON_ERROR;
    }
    return IDE_DAEMON_OK;
}

// flag=4 分支入口：先按新语义（DumpData proto）解析。
// 老协议撞号的兼容面只到"老 device lib 发的 flag 恰为 4"为止，而那种包的形态是确定的：
//   - fileName 是真实路径（老分片必带文件名），新语义下 fileName 恒为空串；
//   - offset 恒 -1（追加写），isLastChunk 是 0/1。
// 三者同时成立才判为老分片并回落；否则是"新 device lib 发的坏 proto"，显式报错返回，
// 不再静默写成垃圾文件后应答成功（那属于错误被吞掉，坏包场景无可检索痕迹）。
int32_t AdxDumpReceive::HandleDumpReqWithOpInfoFallback(
    uint32_t deviceId, const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk, DumpResponse& resp)
{
    const int32_t newRet = HandleDumpReqWithOpInfo(deviceId, dumpChunk, resp);
    if (newRet == IDE_DAEMON_OK) {
        return newRet;
    }
    const bool looksLikeLegacyChunk = (dumpChunk.fileName != nullptr) && (dumpChunk.fileName[0] != '\0') &&
                                      (dumpChunk.offset == -1) && (dumpChunk.isLastChunk <= 1U);
    if (!looksLikeLegacyChunk) {
        // 坏 proto 且不具备老分片特征：按坏包应答错误，不发落盘、不写垃圾文件。
        IDE_LOGE(
            "req_with_opinfo parse failed and payload is not a legacy chunk, reject. bufLen: %u bytes, offset: %ld, "
            "isLastChunk: %u, fileName: %s.",
            dumpChunk.bufLen, dumpChunk.offset, dumpChunk.isLastChunk,
            (dumpChunk.fileName == nullptr) ? "<null>" : dumpChunk.fileName);
        resp.status = MsgStatus::MSG_STATUS_LOAD_ERROR;
        return IDE_DAEMON_OK;
    }
    IDE_LOGW(
        "req_with_opinfo parse failed, payload matches legacy chunk layout, fall back. bufLen: %u bytes, fileName: %s.",
        dumpChunk.bufLen, dumpChunk.fileName);
    resp.status = MsgStatus::MSG_STATUS_NONE_ERROR; // 回落老路径：状态复位，由老分片重新判定
    return HandleLegacyFileChunk(msgPtr, dumpChunk, resp);
}

// 老文件分片路径（现状代码平移，兼容期 4 年）：分片数据原样入 record 队列，由落盘线程写文件。
// CC 门控已前移到 Receive 入口（IsCcDumpRestricted：仅 NORMAL 受限），此处不再重复判。
// 应答由调用方统一发出（resp.status / resp.needSend）。
int32_t AdxDumpReceive::HandleLegacyFileChunk(
    const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk, DumpResponse& resp)
{
    IDE_LOGI(
        "fileName: %s, bufLen: %u, isLastChunk: %u, offset: %ld, flag: %d", dumpChunk.fileName, dumpChunk.bufLen,
        dumpChunk.isLastChunk, dumpChunk.offset, static_cast<int32_t>(dumpChunk.flag));

    HostDumpDataInfo data = {msgPtr, static_cast<uint32_t>(sizeof(DumpChunk)) + dumpChunk.bufLen};
    if (!AdxDumpRecord::Instance().RecordDumpDataToQueue(data)) {
        resp.status = MsgStatus::MSG_STATUS_CACHE_FULL_ERROR;
    }
    return IDE_DAEMON_OK;
}

// 落盘分片缓冲的尺寸：按本次请求实际要写的内容估算，而不是无条件 128MB。
// vector::resize 会把整块内存写零，而一次请求只写 [8B protoSize][proto][各 tensor 数据]
// 这一段；小算子占 128MB 时既多一次百毫秒级清零，又多占同量瞬时内存，而设备侧要等这次
// 处理完成才收到应答，这段时间直接算进算子时延。
// 上限仍是分片上限：超了就在上限处收住，其余由既有的"满片先冲刷"逻辑分多片写出
// （估算值恒等于实际写入字节数，故只有超过 128MB 的请求才会走到这一步）。
// 边加边夹而不是先累加再 min：tensorSize 是 device 侧声明的值，累加溢出会让缓冲变小、
// 反而导致 memcpy_s 失败。
size_t EstimateDumpBufferSize(const std::string& protoBuf, const std::vector<TensorInfo>& tensorInfos)
{
    size_t estimateSize = sizeof(uint64_t) + protoBuf.size();
    for (const auto& tensor : tensorInfos) {
        if ((tensor.type != TensorType::INPUT) && (tensor.type != TensorType::OUTPUT)) {
            continue;
        }
        if ((tensor.tensorSize >= DUMP_FILE_SLICE_SIZE) ||
            (estimateSize >= DUMP_FILE_SLICE_SIZE - static_cast<size_t>(tensor.tensorSize))) {
            return DUMP_FILE_SLICE_SIZE;
        }
        estimateSize += static_cast<size_t>(tensor.tensorSize);
    }
    return estimateSize;
}

// 回传分支1：CHECKSUPPORT 能力探测应答。
// 请求 dataBuf = dumpAbility(Int64)（aicpu 报所需能力；末 8B 统一取，见 CHECKSUPPORT_BUF_LEN 注）；
// 应答走 data 消息（SendMsgData）：status=MSG_STATUS_DUMP_SUPPORT + dataBuf=uint64 位图（裸 8B），
// 按"请求位 ∩ 编译期支持"回填。data 形态的关键收益：老 host 对数据消息必回应答，
// 新 aicpu 收到非 SUPPORT 形态即判"不支持"回退，不干等。
int32_t AdxDumpReceive::HandleCheckSupport(
    const CommHandle& handle, const uint8_t* dataBuf, uint32_t bufLen, DumpResponse& resp)
{
    // 特例：CHECKSUPPORT 的应答载荷是能力位图（dataBuf），必须走 SendMsgData 而非 status 应答 →
    // 本分支自行发送并置 needSend=false（主流程不再重复应答）。
    // needSend 在入口即置位：任何返回路径（含坏包）都不应由主流程补发 status 应答。
    resp.needSend = false;
    if (bufLen < CHECKSUPPORT_BUF_LEN) {
        IDE_LOGW("checksupport payload too small: %u bytes (expect %u).", bufLen, CHECKSUPPORT_BUF_LEN);
        return IDE_DAEMON_ERROR;
    }
    // 请求位：dumpAbility 只取本包认识的两位，未知位不置（前向兼容：对端新 bit 留待本包升级）
    uint64_t dumpAbility = 0;
    IDE_CTRL_VALUE_FAILED(
        memcpy_s(&dumpAbility, sizeof(dumpAbility), dataBuf + (bufLen - sizeof(dumpAbility)), sizeof(dumpAbility)) ==
            EOK,
        return IDE_DAEMON_ERROR, "read dumpAbility failed");
    const uint64_t supported = DUMP_SUPPORT_BIT_REQ_WITH_ID | DUMP_SUPPORT_BIT_REQ_WITH_OPINFO;
    const uint64_t bitmap = dumpAbility & supported;

    uint64_t respBitmap = bitmap;
    IdeErrorT err = AdxMsgProto::SendMsgData(
        handle, IDE_DUMP_REQ, MsgStatus::MSG_STATUS_DUMP_SUPPORT, reinterpret_cast<IdeSendBuffT>(&respBitmap),
        sizeof(respBitmap));
    IDE_CTRL_VALUE_FAILED(
        err == IDE_DAEMON_NONE_ERROR, return IDE_DAEMON_ERROR,
        "send checksupport bitmap failed, err: %d, requested ability: 0x%llx, reply: 0x%llx.",
        static_cast<int32_t>(err), static_cast<unsigned long long>(dumpAbility),
        static_cast<unsigned long long>(respBitmap));
    IDE_LOGI(
        "checksupport reply bitmap: 0x%llx (requested: 0x%llx).", static_cast<unsigned long long>(respBitmap),
        static_cast<unsigned long long>(dumpAbility));
    return IDE_DAEMON_OK;
}

// 回传分支3：REQ_WITH_ID（8B = streamId + taskId）反查 登记缓存 → 拷贝 → 入队 → 应答。
// MISS（未登记/已回收）记日志回错误码应答后继续收包（会话上还有后续算子），不崩溃。
int32_t AdxDumpReceive::HandleDumpReqWithId(
    uint32_t deviceId, const uint8_t* dataBuf, uint32_t bufLen, DumpResponse& resp)
{
    if (bufLen < REQ_WITH_ID_BUF_LEN) {
        IDE_LOGW("req_with_id payload too small: %u bytes (expect %u).", bufLen, REQ_WITH_ID_BUF_LEN);
        return IDE_DAEMON_ERROR;
    }
    uint32_t streamId = 0;
    uint32_t taskId = 0;
    IDE_CTRL_VALUE_FAILED(
        memcpy_s(&streamId, sizeof(streamId), dataBuf, sizeof(streamId)) == EOK, return IDE_DAEMON_ERROR,
        "read streamId failed");
    IDE_CTRL_VALUE_FAILED(
        memcpy_s(&taskId, sizeof(taskId), dataBuf + sizeof(streamId), sizeof(taskId)) == EOK, return IDE_DAEMON_ERROR,
        "read taskId failed");
    IDE_LOGI("req_with_id received, devId: %u, streamId: %u, taskId: %u.", deviceId, streamId, taskId);

    DumpOpCache::Entry entry{};
    // 反查键含 deviceId：多卡下不同设备可登记相同 (streamId, taskId)，缺设备过滤会
    // 串卡命中错误条目（错误算子描述/tensor 地址落盘）
    const bool hitByStream = DumpOpCache::Instance().Lookup(deviceId, streamId, taskId, entry);
    // deviceId 提示由 Dispatch 入口统一设置（对所有 flag 分支生效），此处不再重复。
    if (!hitByStream) {
        if (streamId != NORMALIZED_STREAM_ID || !DumpOpCache::Instance().LookupByTaskId(deviceId, taskId, entry)) {
            IDE_LOGW("Not find dump operator, streamId: %u, taskId: %u.", streamId, taskId);
            // 已应答错误码：aicpu 侧跳过该算子，会话继续接后续算子（应答由主流程统一发）
            resp.status = MsgStatus::MSG_STATUS_MEMORY_ERROR;
            return IDE_DAEMON_OK;
        }
    }
    IDE_LOGI(
        "req_with_id hit: op %s[%s], streamId: %u, taskId: %u, tensors: %zu.", entry.opName.c_str(),
        entry.opType.c_str(), streamId, taskId, entry.tensorInfos.size());

    // 非 const：下方把过滤后集合 move 回 tensorInfos，免整份深拷。model/step 目录层不在这里传递，拼名直接读 entry。
    OperatorInfo opInfo = CacheEntryToOpInfo(entry);
    // dump_step 过滤（老链路在 aicpu NeedDump 生效，新链路在此补齐）：不在列表内就整条丢弃
    // （应答成功、不落盘）。dumpNumber 顺带预读一次，拼名复用，一次请求只读一遍 device 内存。
    uint64_t dumpNumber = 0U;
    bool hasDumpNumber = false;
    if (!ResolveDumpStep(entry, dumpNumber, hasDumpNumber)) {
        resp.status = MsgStatus::MSG_STATUS_NONE_ERROR;
        return IDE_DAEMON_OK;
    }
    // dump_mode 过滤（老链路在 FillDumpTask 生效，新链路在此补齐）：不匹配 mode 的
    // 整条请求丢弃（应答成功、不落盘）；proto 现拼非透传，过滤后重拼天然一致无错位。
    // mode 未就位（初值 0）不过滤（fail-open）：把"未知"解释成"丢弃一切"会零产物
    // 且无可检索痕迹，比原缺陷更糟。
    const uint32_t dumpMode = DumpOpCache::GetConfiguredDumpMode();
    if (dumpMode != 0U) {
        std::vector<TensorInfo> modeMatched;
        modeMatched.reserve(opInfo.tensorInfos.size());
        for (const auto& t : opInfo.tensorInfos) {
            const bool typeMatch = ((t.type == TensorType::INPUT) && ((dumpMode & DUMP_MODE_INPUT) != 0U)) ||
                                   ((t.type == TensorType::OUTPUT) && ((dumpMode & DUMP_MODE_OUTPUT) != 0U));
            if (typeMatch) {
                modeMatched.emplace_back(t);
            }
        }
        if (modeMatched.empty()) {
            // 全部 tensor 被 mode 排除（典型：input 时机请求在 mode=input 下对 output 请求）：整条丢弃，
            // 应答成功保会话干净（aicpu 不重发、不查错）。
            IDE_LOGI(
                "req_with_id all tensors filtered by dump_mode, drop request. op %s[%s], streamId: %u, "
                "taskId: %u.",
                entry.opName.c_str(), entry.opType.c_str(), streamId, taskId);
            resp.status = MsgStatus::MSG_STATUS_NONE_ERROR;
            return IDE_DAEMON_OK;
        }
        opInfo.tensorInfos = std::move(modeMatched); // 原集合被 move 空，免深拷
    } else {
        IDE_LOGW(
            "dump_mode not published yet, skip mode filter for this request. streamId: %u, taskId: %u.", streamId,
            taskId);
    }
    // args 槽地址 → 真实地址/size/shape。任一 tensor 解失败即放弃本次落盘并回错误码：
    // 半份数据/零填充文件对分析侧是误导，不如显式报错（原因已在解地址处 ERROR 留痕）。
    if (!ResolveSlotAddress(opInfo, entry, deviceId)) {
        resp.status = MsgStatus::MSG_STATUS_MEMORY_ERROR;
        return IDE_DAEMON_OK;
    }
    // ③专属：proto 头现拼（登记条目转 proto），文件名 host 自拼（登记缓存 有四元组）
    const toolkit::dump::DumpData dumpData = BuildDumpDataProto(opInfo);
    const std::string fileName = BuildDumpFileName(entry, hasDumpNumber, dumpNumber);
    if (!CopyTensorsAndEnqueue(dumpData.SerializeAsString(), fileName, opInfo.tensorInfos, deviceId)) {
        resp.status = MsgStatus::MSG_STATUS_CACHE_FULL_ERROR;
        return IDE_DAEMON_OK;
    }
    resp.status = MsgStatus::MSG_STATUS_NONE_ERROR;
    return IDE_DAEMON_OK;
}

// 分支4：REQ_WITH_OPINFO（DumpData proto 序列化字节）。
// 不反查 登记缓存——信息随请求自带（A2A3 整网，A5 主链路"登记反查"的对偶）。
// 载荷协议（与 aicpu 侧 dump_task.cpp DumpTensorWithOpInfo 对齐）：
//   dataBuf = aicpu baseDumpData_（DumpData proto）SerializeToArray 的原始字节；
//   fileName = aicpu 拼好的完整落盘路径（老 Dump() 现成通道，文件名不在 proto 里）。
// proto 的 OpInput/OpOutput 自带 address/size（aicpu 序列化前经 UpdateDumpData 填执行时真实地址），
// host 解出即可直接拷贝；proto 本体直接作为落盘文件头（[8B protoSize][proto][数据段]老布局）——
// 与 A5 分支3 的 BuildDumpDataProto 产物同构，aicpu 已完成 GeDataType→OutputDataType 转换。
// 语义约定（无显式 schema，两侧实现钉死）：
//   - 拷贝顺序 = proto input 条目原序 → output 条目原序（与文件数据段顺序一致）；
//   - args/Workspace/OpBuffer 的落盘范围待定，当前版本仅拷 input/output。
int32_t AdxDumpReceive::HandleDumpReqWithOpInfo(uint32_t deviceId, const DumpChunk& dumpChunk, DumpResponse& resp)
{
    const uint8_t* dataBuf = dumpChunk.dataBuf;
    const uint32_t bufLen = dumpChunk.bufLen;
    const char* fileName = dumpChunk.fileName;
    toolkit::dump::DumpData dumpData;
    IDE_CTRL_VALUE_FAILED(
        ParseDumpDataProto(dataBuf, bufLen, dumpData), return IDE_DAEMON_ERROR,
        "parse DumpData proto failed, bufLen: %u.", bufLen);
    // 文件名来自消息 fileName（发送侧拼好的完整落盘路径）；空串/缺失/过长均按坏包应答
    // （空串会生成空路径文件；分支3 MISS 同款语义，不杀会话）。fileName 为该 flag 的
    // 自拼会掩盖发送侧组装问题、落出格式残缺文件。
    if ((fileName == nullptr) || (fileName[0] == '\0') ||
        (strnlen(fileName, MAX_FILE_PATH_LENGTH) >= MAX_FILE_PATH_LENGTH)) {
        IDE_LOGE(
            "req_with_opinfo fileName empty or invalid, reject. fileName: %s, bufLen: %u.",
            (fileName == nullptr) ? "<null>" : fileName, bufLen);
        resp.status = MsgStatus::MSG_STATUS_LOAD_ERROR;
        return IDE_DAEMON_OK;
    }

    // proto → 拷贝计划（TensorInfo 视图，复用分支3 的 CopyTensorsAndEnqueue 拷贝机）
    // 顺序：input 原序 → output 原序（与老 aicpu 落盘数据段顺序一致，解析侧按序切块）
    std::vector<TensorInfo> tensors;
    tensors.reserve(static_cast<size_t>(dumpData.input_size()) + static_cast<size_t>(dumpData.output_size()));
    for (const auto& in : dumpData.input()) {
        tensors.emplace_back(ProtoInputToTensorInfo(in));
    }
    for (const auto& out : dumpData.output()) {
        tensors.emplace_back(ProtoOutputToTensorInfo(out));
    }
    IDE_LOGI(
        "req_with_opinfo parsed: op %s, inputs: %d, outputs: %d, file: %s.", dumpData.op_name().c_str(),
        dumpData.input_size(), dumpData.output_size(), fileName);

    // ④专属：proto 头 = 对端原产字节原样透传（不重建），文件名 = 消息 fileName
    if (!CopyTensorsAndEnqueue(std::string(dataBuf, dataBuf + bufLen), fileName, tensors, deviceId)) {
        resp.status = MsgStatus::MSG_STATUS_CACHE_FULL_ERROR;
        return IDE_DAEMON_OK;
    }
    resp.status = MsgStatus::MSG_STATUS_NONE_ERROR;
    return IDE_DAEMON_OK;
}

// ③④共用拷贝落盘（protoBuf/fileName/tensors 均由调用侧备好——）：
//  ③ A5 反查（REQ_WITH_ID）：proto 头 = BuildDumpDataProto 现拼（登记条目转 proto），
//     文件名 = host 自拼（BuildDumpFileName，登记缓存 有四元组）；
//  ④ A2A3 带信息（REQ_WITH_OPINFO）：proto 头 = 对端原产 proto 字节原样透传
//     （不可经 BuildDumpDataProto 重建——本包 Build 未覆盖的 proto 字段会被抹掉），
//     文件名 = aicpu 拼好的落盘路径（消息 fileName 通道）。
// 算法：逐 tensor 投递 CopyDeviceToHost（判向下沉 worker）→
//  85% 上限保护（队列满即 RecordDumpDataToQueue false）。
//  产物布局与老 aicpu 文件逐字节同构：[8B protoSize][DumpData proto][input 数据…][output 数据…]，
//  数据段保持 input→output 原序（方向分组只影响拷贝调用，不重排文件内容），下游解析零改动。
bool AdxDumpReceive::CopyTensorsAndEnqueue(
    const std::string& protoBuf, const std::string& fileName, const std::vector<TensorInfo>& tensorInfos,
    uint32_t devId)
{
    // 注意：本函数在 HDC 接收回调线程执行，**不能**在这里调用任何 runtime 接口
    // （rtSetDevice / rtCtxSetCurrent / rtMallocHost 都会在驱动侧重入死锁）。
    // D2H 拷贝统一由 DumpMemory::CopyDeviceToHost 投递到自有 worker 线程执行。
    IDE_CTRL_VALUE_FAILED(
        !protoBuf.empty() && protoBuf.size() < DUMP_FILE_SLICE_SIZE, return false,
        "dump data proto size invalid: %zu, expect non-empty and less than %u bytes.", protoBuf.size(),
        DUMP_FILE_SLICE_SIZE);

    FileChunkContext ctx;
    ctx.buffer.resize(EstimateDumpBufferSize(protoBuf, tensorInfos));
    ctx.offset = 0U;
    ctx.fileName = fileName;

    // 文件头：8B protoSize + proto 字节（老布局首段）
    uint64_t protoSize = static_cast<uint64_t>(protoBuf.size());
    IDE_CTRL_VALUE_FAILED(
        memcpy_s(ctx.buffer.data(), ctx.buffer.size(), &protoSize, sizeof(protoSize)) == EOK, return false,
        "memcpy protoSize failed");
    ctx.offset = sizeof(protoSize);
    IDE_CTRL_VALUE_FAILED(
        memcpy_s(ctx.buffer.data() + ctx.offset, ctx.buffer.size() - ctx.offset, protoBuf.data(), protoBuf.size()) ==
            EOK,
        return false, "memcpy proto failed");
    ctx.offset += protoBuf.size();

    // 数据段：input 原序 → output 原序（与 proto 中声明顺序一致，解析侧按序切块）
    size_t validCount = 0U;
    for (const auto& t : tensorInfos) {
        if (t.type != TensorType::INPUT && t.type != TensorType::OUTPUT) {
            continue;
        }
        ++validCount;
    }
    size_t doneCount = 0U;
    bool allOk = true;
    for (const auto& t : tensorInfos) {
        if (t.type != TensorType::INPUT && t.type != TensorType::OUTPUT) {
            continue;
        }
        ++doneCount;
        if (t.tensorSize == 0U) {
            // 合法空槽位（torchair 可选输出/索引形态）：proto 头已声明、数据段长 0，
            // 不写不占位不打 ERROR，DEBUG 留痕（收尾冲刷由 FlushFileChunk 兜底）。
            IDE_LOGD(
                "empty tensor slot (size 0), no data section. file: %s, addr: %p.", ctx.fileName.c_str(),
                static_cast<const void*>(t.tensorAddr));
            continue;
        }
        if (t.tensorAddr == nullptr) {
            // addr 空 + size>0 才是非法条目：写等长 0 占位保字节守恒（防数据段与
            // 头部错位），ERROR 留可检索失败痕迹。
            IDE_LOGE(
                "tensor addr null (size %llu), write zero-filled placeholder. file: %s.",
                static_cast<unsigned long long>(t.tensorSize), ctx.fileName.c_str());
            if (!AppendZeroPlaceholder(ctx, t.tensorSize, doneCount == validCount)) {
                IDE_LOGE("append zero placeholder failed, file: %s.", ctx.fileName.c_str());
                allOk = false;
            }
            continue;
        }
        if (!CopyTensorToFileChunk(t, ctx, doneCount == validCount, devId)) {
            IDE_LOGE("copy tensor to file chunk failed, file: %s.", ctx.fileName.c_str());
            allOk = false;
        }
    }
    // 尾片冲刷（无有效 tensor 时只有文件头，也成一片）。
    // 收尾不变式：本处是文件结束标记（isLastChunk=1）的最终保证——三种收尾恰好配合成
    // "文件恰好收尾一次"：① tensor/占位写入恰填满缓冲且为最后一条 → 边界处已带 isLast 冲刷；
    // ② 写完仍有半片 → 本处冲刷带 isLast；③ 最后一条是零字节条目（未写过任何数据）→
    // 本处冲出仅含文件头的尾片。修改任何冲刷逻辑时必须保持该不变式：若把边界冲刷改为
    // 不带 isLast（如统一收尾重构），"恰填满"场景的结束标记将随 offset==0 早退而丢失。
    if (!FlushFileChunk(ctx, 1U)) {
        IDE_LOGE("flush final chunk failed, file: %s.", ctx.fileName.c_str());
        allOk = false;
    }
    if (validCount == 0U) {
        IDE_LOGW("no valid tensor, header-only file: %s.", ctx.fileName.c_str());
    }
    return allOk;
}

int32_t AdxDumpReceive::UnInit()
{
    init_ = false;
    return IDE_DAEMON_OK;
}

void AdxDumpReceive::StoreSession(uint32_t deviceId, AdxCommHandle handle)
{
    if (handle != nullptr) {
        std::lock_guard<std::mutex> lock{mutex_};
        handles_[deviceId].push_back(handle);
    }
}

void AdxDumpReceive::ReleaseSession(uint32_t deviceId, AdxCommHandle handle)
{
    if (handle != nullptr) {
        std::lock_guard<std::mutex> lock{mutex_};
        auto map_it = handles_.find(deviceId);
        if (map_it != handles_.end()) {
            auto& vec = map_it->second;
            auto vec_it = std::find(vec.begin(), vec.end(), handle);
            if (vec_it != vec.end()) {
                vec.erase(vec_it);
            }
        }
    }
}

// handles_ 是"设备号 -> 连接列表"，这里反向查：哪个设备的列表里有同一 session 的连接。
// 与 StoreSession / ReleaseSession / Terminate 共用 mutex_，遍历期间表不被并发修改。
bool AdxDumpReceive::GetSessionDeviceId(const CommHandle& handle, uint32_t& deviceId)
{
    deviceId = 0U;
    const std::lock_guard<std::mutex> lock{mutex_};
    for (const auto& mapIt : handles_) {
        for (const auto& stored : mapIt.second) {
            if ((stored != nullptr) && (stored->session == handle.session)) {
                deviceId = mapIt.first;
                return true;
            }
        }
    }
    return false;
}

int32_t AdxDumpReceive::Terminate()
{
    std::lock_guard<std::mutex> lock{mutex_};
    for (auto& map_it : handles_) {
        for (auto& handle : map_it.second) {
            IDE_LOGW("close alive client session. device: %u, session: %zu", map_it.first, handle->session);
            (void)AdxCommOptManager::Instance().Close(*handle);
        }
    }
    handles_.clear();
    return IDE_DAEMON_OK;
}
} // namespace Adx
