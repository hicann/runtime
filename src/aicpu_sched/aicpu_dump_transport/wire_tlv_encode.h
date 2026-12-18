/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// WireTLV 编码器。length 为变宽 varint，无法先占位再回填，采用「先数后写」（计数模式与写出模式共用
// 同一份 VisitFields/WriteValue 代码）；计数态直接累加尺寸、不 replay 子树，避免嵌套遍历随深度指数增长。
//
// 值编码约定：
//   标量     = 规范 LEB128 varint，有符号先 zigzag 折叠，枚举按无符号 varint（解码经 DecodeEnumValue 校验）
//   bool     = 定宽 1 字节，只允许 0/1
//   float/double = IEEE 754 位模式小端定宽（4B/8B），NaN/±Inf/-0.0 位级保真
//   string   = 裸字节，长度由所在记录 length 给出
//   vector<uint64_t> = 每元素 zigzag varint 直拼（“维度”语义：元素按 int64 位模式解释）
//   vector<T> 通用打包数组（int64/int32/uint32/bool/float/double/string）= 元素直拼，无 count 前缀：
//              帧 length 界定元素区，varint 元素靠规范编码自终止、定宽元素按宽度切分（不整除判非法）、
//              string 元素自带长度前缀
#ifndef AICPU_DUMP_TRANSPORT_WIRE_TLV_ENCODE_H_
#define AICPU_DUMP_TRANSPORT_WIRE_TLV_ENCODE_H_

#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

#include "securec.h"
#include "wire_tlv_base.h"

namespace aicpu {
namespace wire {
class WireTlvEncoder final {
public:
    WireStatus GetStatus() const { return status_; }
    std::vector<uint8_t> TakeBytes() { return std::move(bytes_); }

    void AppendUint8(const uint8_t value)
    {
        const size_t pos = bytes_.size();
        if (Grow(sizeof(value)) && !inCountMode_) {
            bytes_[pos] = value;
        }
    }

    void AppendUint16(const uint16_t value) { AppendLittleEndian(static_cast<uint64_t>(value), sizeof(value)); }

    void AppendUint32(const uint32_t value) { AppendLittleEndian(static_cast<uint64_t>(value), sizeof(value)); }

    void AppendVarint(uint64_t value)
    {
        while (status_ == WireStatus::kOk) {
            const uint64_t payload = value & static_cast<uint64_t>(kVarintPayloadMask);
            if (payload > static_cast<uint64_t>(std::numeric_limits<uint8_t>::max())) {
                status_ = WireStatus::kLengthOverflow;
                return;
            }
            uint8_t byte = static_cast<uint8_t>(payload);
            value >>= kVarintPayloadBits;
            if (value != 0U) {
                byte = static_cast<uint8_t>(byte | kVarintContinuationMask);
            }
            AppendUint8(byte);
            if (value == 0U) {
                break;
            }
        }
    }

    // length 为变宽 varint，无法先占位再回填，故「先数后写」：先以计数模式量出负载字节数，
    // 再一次性写 tag + varint(length) + 负载。两遍同一份 VisitFields/WriteValue 代码，
    // 长度与实际写出字节数由构造保证一致。计数失败时一个字节都不写（整体成功或无部分提交）
    template <typename T>
    void WriteRecord(const uint16_t tag, T& record)
    {
        const size_t payloadSize = CountRecordSize(record);
        if (status_ != WireStatus::kOk) {
            return;
        }
        if (inCountMode_) {
            // 计数态短路：只需尺寸，直接累加「帧头 + length varint + 已知负载」；不得 replay VisitFields，
            // 否则每层嵌套触发两遍子树遍历，次数随深度按 2^(d+1) 指数增长
            (void)Grow(kRecordTagSize + VarintWidth(payloadSize) + payloadSize);
            return;
        }
        AppendUint16(tag);
        AppendVarint(payloadSize);
        record.VisitFields(*this);
    }

    template <typename T, bool kExplicitPresence>
    void VisitMember(const uint16_t tag, const WireTlvField<T, kExplicitPresence>& field)
    {
        bool needWrite = false;
        if constexpr (kExplicitPresence) {
            needWrite = field.present;
        } else {
            needWrite = !(field.value == T{});
        }
        if (needWrite && (status_ == WireStatus::kOk)) {
            EncodeRecord(tag, field.value);
        }
    }

    // 嵌套单值记录字段：Set 过即写「字段 tag + 记录帧 + 子字段」（空记录也上线，0 长度帧即 presence 信号）
    template <typename T>
    void VisitMember(const uint16_t tag, WireTlvRecordField<T>& field)
    {
        if (field.present) {
            WriteRecord(tag, field.value);
        }
    }

    template <typename T>
    void VisitMember(const uint16_t tag, std::vector<T>& records)
    {
        for (T& record : records) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            WriteRecord(tag, record);
        }
    }

    // map 容器：恰一个容器帧，条目的成员帧直拼进负载（条目不另写帧头）；空容器不上线
    template <typename Entry>
    void VisitMember(const uint16_t tag, WireTlvMap<Entry>& map)
    {
        if (map.entries.empty()) {
            return;
        }
        const size_t payloadSize = CountMapEntriesSize(map);
        if (status_ != WireStatus::kOk) {
            return;
        }
        if (inCountMode_) {
            (void)Grow(kRecordTagSize + VarintWidth(payloadSize) + payloadSize);
            return;
        }
        AppendUint16(tag);
        AppendVarint(payloadSize);
        for (Entry& entry : map.entries) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            entry.VisitFields(*this);
        }
    }

    void FillTotalSize()
    {
        if ((status_ != WireStatus::kOk) || (bytes_.size() < kHeaderSize)) {
            return;
        }
        if (bytes_.size() > kMaxWireSize) {
            status_ = WireStatus::kLengthOverflow;
            return;
        }
        WriteUint32(kTotalSizeOffset, static_cast<uint32_t>(bytes_.size()));
    }

private:
    // 计数模式：inCountMode_ 期间 Append/Grow 只累加 countedSize_ 不写 bytes_；
    // 溢出闸门按「已定稿 + 计数中 + 本次」合并判定，计数/写出两态差异全部收敛在 Grow 一处
    bool Grow(const size_t count)
    {
        if (status_ != WireStatus::kOk) {
            return false;
        }
        if (count > kMaxWireSize - bytes_.size() - countedSize_) {
            status_ = WireStatus::kLengthOverflow;
            return false;
        }
        if (inCountMode_) {
            countedSize_ += count;
            return true;
        }
        bytes_.resize(bytes_.size() + count);
        return true;
    }

    void AppendLittleEndian(const uint64_t value, const size_t width)
    {
        const size_t pos = bytes_.size();
        if (!Grow(width)) {
            return;
        }
        if (inCountMode_) {
            return;
        }
        WriteLittleEndian(pos, value, width);
    }

    void WriteLittleEndian(const size_t offset, const uint64_t value, const size_t width)
    {
        if ((offset > bytes_.size()) || (width > bytes_.size() - offset)) {
            status_ = WireStatus::kInvalidFormat;
            return;
        }
        for (size_t i = 0U; i < width; ++i) {
            const uint64_t shifted = value >> (i * kBitsPerByte);
            const uint64_t byteValue = shifted & static_cast<uint64_t>(std::numeric_limits<uint8_t>::max());
            bytes_[offset + i] = static_cast<uint8_t>(byteValue);
        }
    }

    void WriteUint16(const size_t offset, const uint16_t value)
    {
        WriteLittleEndian(offset, static_cast<uint64_t>(value), sizeof(value));
    }

    void WriteUint32(const size_t offset, const uint32_t value)
    {
        WriteLittleEndian(offset, static_cast<uint64_t>(value), sizeof(value));
    }

    // save/restore 协议：可能在外层计数途中被递归调用，内层结束不得关掉外层计数模式
    template <typename T>
    size_t CountRecordSize(T& record)
    {
        const size_t savedSize = countedSize_;
        const bool savedMode = inCountMode_;
        countedSize_ = 0U;
        inCountMode_ = true;
        record.VisitFields(*this);
        inCountMode_ = savedMode;
        const size_t result = countedSize_;
        countedSize_ = savedSize;
        return result;
    }

    template <typename T>
    size_t CountValueSize(const T& value)
    {
        const size_t savedSize = countedSize_;
        const bool savedMode = inCountMode_;
        countedSize_ = 0U;
        inCountMode_ = true;
        WriteValue(value);
        inCountMode_ = savedMode;
        const size_t result = countedSize_;
        countedSize_ = savedSize;
        return result;
    }

    template <typename Entry>
    size_t CountMapEntriesSize(WireTlvMap<Entry>& map)
    {
        const size_t savedSize = countedSize_;
        const bool savedMode = inCountMode_;
        countedSize_ = 0U;
        inCountMode_ = true;
        for (Entry& entry : map.entries) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            entry.VisitFields(*this);
        }
        inCountMode_ = savedMode;
        const size_t result = countedSize_;
        countedSize_ = savedSize;
        return result;
    }

    // 值记录同样「先数后写」
    template <typename T>
    void EncodeRecord(const uint16_t tag, const T& value)
    {
        const size_t valueSize = CountValueSize(value);
        if (status_ != WireStatus::kOk) {
            return;
        }
        if (inCountMode_) {
            (void)Grow(kRecordTagSize + VarintWidth(valueSize) + valueSize);
            return;
        }
        AppendUint16(tag);
        AppendVarint(valueSize);
        WriteValue(value);
    }

    template <typename T>
    void WriteValue(const T value)
    {
        if constexpr (std::is_signed<T>::value) {
            AppendVarint(ZigZagEncode(static_cast<int64_t>(value)));
        } else {
            AppendVarint(static_cast<uint64_t>(value));
        }
    }

    void WriteValue(const bool value)
    {
        uint8_t encoded = kBoolFalse;
        if (value) {
            encoded = kBoolTrue;
        }
        AppendUint8(encoded);
    }

    // 浮点按 IEEE 754 位模式小端定宽传输：不经数值转换，NaN/±Inf/-0.0 位级保真
    void WriteValue(const float value)
    {
        uint32_t bits = 0U;
        if (memcpy_s(&bits, sizeof(bits), &value, sizeof(value)) != EOK) {
            status_ = WireStatus::kInvalidParam;
            return;
        }
        AppendLittleEndian(bits, sizeof(bits));
    }

    void WriteValue(const double value)
    {
        uint64_t bits = 0U;
        if (memcpy_s(&bits, sizeof(bits), &value, sizeof(value)) != EOK) {
            status_ = WireStatus::kInvalidParam;
            return;
        }
        AppendLittleEndian(bits, sizeof(bits));
    }

    void WriteValue(const std::string& value)
    {
        if (!Grow(value.size())) {
            return;
        }
        if (inCountMode_) {
            return;
        }
        const size_t start = bytes_.size() - value.size();
        for (size_t i = 0U; i < value.size(); ++i) {
            bytes_[start + i] = static_cast<uint8_t>(static_cast<unsigned char>(value[i]));
        }
    }

    // 维度数组（vector<uint64_t> 被维度语义独占）：每元素按 int64 位模式 zigzag varint 直拼，无 count；
    // 需要「裸 varint 的 u64 数组」必须新增值编码并走版本门禁，不得就地修改本重载语义
    void WriteValue(const std::vector<uint64_t>& value)
    {
        for (const uint64_t dim : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            AppendVarint(ZigZagEncodeBitPattern(dim));
        }
    }

    // 通用打包数组：元素编码直拼、无 count 前缀（解码侧按帧 length 界定元素区自同步切分）
    void WriteValue(const std::vector<int64_t>& value)
    {
        for (const int64_t item : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            AppendVarint(ZigZagEncode(item));
        }
    }

    void WriteValue(const std::vector<int32_t>& value)
    {
        for (const int32_t item : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            AppendVarint(ZigZagEncode(static_cast<int64_t>(item)));
        }
    }

    void WriteValue(const std::vector<uint32_t>& value)
    {
        for (const uint32_t item : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            AppendVarint(static_cast<uint64_t>(item));
        }
    }

    void WriteValue(const std::vector<bool>& value)
    {
        for (const bool item : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            AppendUint8(item ? kBoolTrue : kBoolFalse);
        }
    }

    void WriteValue(const std::vector<float>& value)
    {
        for (const float item : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            WriteValue(item);
        }
    }

    void WriteValue(const std::vector<double>& value)
    {
        for (const double item : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            WriteValue(item);
        }
    }

    void WriteValue(const std::vector<std::string>& value)
    {
        for (const std::string& item : value) {
            if (status_ != WireStatus::kOk) {
                break;
            }
            AppendVarint(item.size());
            WriteValue(item);
        }
    }

    std::vector<uint8_t> bytes_;
    WireStatus status_ = WireStatus::kOk;
    bool inCountMode_ = false;
    size_t countedSize_ = 0U;
};
} // namespace wire
} // namespace aicpu

#endif // AICPU_DUMP_TRANSPORT_WIRE_TLV_ENCODE_H_
