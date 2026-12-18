/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// WireTLV: 16-byte common header + `tag:u16 + length:varint + value` records + canonical LEB128 values.
// 本头聚合基础机制（wire_tlv_base.h）与编码器（wire_tlv_encode.h），承载解码器（含记录级 DecodePayload
// 钩子分派）与文档级 helper（公共头写入/校验、顶层记录分派）。schema 与调用方只需包含本文件。
#ifndef AICPU_DUMP_TRANSPORT_WIRE_TLV_H_
#define AICPU_DUMP_TRANSPORT_WIRE_TLV_H_

#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

#include "securec.h"
#include "wire_tlv_base.h"
#include "wire_tlv_encode.h"

namespace aicpu {
namespace wire {
template <typename Schema, typename Record>
WireStatus WireTlvDecodeRecord(const WireByteView& payload, Record& record);

template <typename Schema, typename Record>
WireStatus WireTlvDecodeFrame(const uint16_t tag, const WireByteView& payload, Record& record);

template <typename Schema>
class WireTlvDecoder final {
public:
    WireTlvDecoder(const uint16_t tag, const WireByteView& payload) : tag_(tag), payload_(payload) {}

    bool IsMatched() const { return matched_; }
    WireStatus GetStatus() const { return status_; }

    template <typename T, bool kExplicitPresence>
    void VisitMember(const uint16_t tag, WireTlvField<T, kExplicitPresence>& field)
    {
        if (tag == tag_) {
            matched_ = true;
            status_ = ReadValue(field.value);
            field.present = (status_ == WireStatus::kOk);
        }
    }

    // 嵌套单值记录字段：tag 命中即就地解码进 field.value（经 WireTlvDecodeRecord，含钩子分派）。
    // 就地解码使同 tag 帧重复出现时按帧序合并（单值覆盖、集合追加）；解码后 present 置位
    template <typename T>
    void VisitMember(const uint16_t tag, WireTlvRecordField<T>& field)
    {
        if (tag == tag_) {
            matched_ = true;
            status_ = WireTlvDecodeRecord<Schema>(payload_, field.value);
            if (status_ == WireStatus::kOk) {
                field.present = true;
            }
        }
    }

    template <typename T>
    void VisitMember(const uint16_t tag, std::vector<T>& records)
    {
        if (tag == tag_) {
            matched_ = true;
            T decoded;
            status_ = WireTlvDecodeRecord<Schema>(payload_, decoded);
            if (status_ == WireStatus::kOk) {
                records.push_back(std::move(decoded));
            }
        }
    }

    // map 容器：负载内按帧切分，见到 Entry::kWireMapKeyTag 即开启新条目（该 key 帧随即解入新条目），
    // 其余帧归入当前条目。边界状态按容器帧独立跟踪：同 tag 的第二个容器帧不得借用前一帧已建立的条目，
    // 否则「合法帧后接缺 key 畸形帧」会把畸形负载静默归并进上一帧的条目
    template <typename Entry>
    void VisitMember(const uint16_t tag, WireTlvMap<Entry>& map)
    {
        if (tag != tag_) {
            return;
        }
        matched_ = true;
        bool hasMapKey = false;
        auto handler = [&](const uint16_t innerTag, const WireByteView& innerPayload) {
            if (innerTag == Entry::kWireMapKeyTag) {
                map.entries.emplace_back();
                hasMapKey = true;
            }
            if (!hasMapKey) {
                return WireStatus::kInvalidFormat;
            }
            return WireTlvDecodeFrame<Schema>(innerTag, innerPayload, map.entries.back());
        };
        status_ = ProcessRecords(payload_, handler);
    }

private:
    template <typename T>
    WireStatus ReadValue(T& value) const
    {
        uint64_t raw = 0U;
        size_t consumed = 0U;
        const WireStatus readStatus = ReadVarint(payload_, 0U, raw, consumed);
        if ((readStatus != WireStatus::kOk) || (consumed != payload_.Size())) {
            return WireStatus::kInvalidFormat;
        }
        if constexpr (std::is_enum<T>::value) {
            return Schema::DecodeEnumValue(raw, value);
        } else if constexpr (std::is_signed<T>::value) {
            const int64_t decoded = ZigZagDecode(raw);
            if ((decoded < static_cast<int64_t>(std::numeric_limits<T>::min())) ||
                (decoded > static_cast<int64_t>(std::numeric_limits<T>::max()))) {
                return WireStatus::kInvalidFormat;
            }
            value = static_cast<T>(decoded);
        } else {
            if constexpr (sizeof(T) < sizeof(uint64_t)) {
                if ((raw >> (sizeof(T) * kBitsPerByte)) != 0U) {
                    return WireStatus::kInvalidFormat;
                }
            }
            value = static_cast<T>(raw);
        }
        return WireStatus::kOk;
    }

    WireStatus ReadValue(bool& value) const
    {
        uint8_t encoded = 0U;
        if ((payload_.Size() != kBoolEncodedSize) || (payload_.ReadByte(0U, encoded) != WireStatus::kOk) ||
            (encoded > kBoolTrue)) {
            return WireStatus::kInvalidFormat;
        }
        value = encoded != kBoolFalse;
        return WireStatus::kOk;
    }

    // 浮点定宽：负载宽度不等于类型宽度即非法（定宽编码不存在非规范形式，NaN 多态位模式全部合法且保真）
    WireStatus ReadValue(float& value) const
    {
        if (payload_.Size() != sizeof(float)) {
            return WireStatus::kInvalidFormat;
        }
        return ReadFloatBits(payload_, 0U, value);
    }

    WireStatus ReadValue(double& value) const
    {
        if (payload_.Size() != sizeof(double)) {
            return WireStatus::kInvalidFormat;
        }
        return ReadFloatBits(payload_, 0U, value);
    }

    template <typename T>
    static WireStatus ReadFloatBits(const WireByteView& view, const size_t offset, T& value)
    {
        if constexpr (sizeof(T) == sizeof(uint32_t)) {
            uint32_t bits = 0U;
            if (ReadWireUint32(view, offset, bits) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            if (memcpy_s(&value, sizeof(value), &bits, sizeof(bits)) != EOK) {
                return WireStatus::kInvalidParam;
            }
            return WireStatus::kOk;
        } else {
            uint64_t bits = 0U;
            if (ReadWireUint64(view, offset, bits) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            if (memcpy_s(&value, sizeof(value), &bits, sizeof(bits)) != EOK) {
                return WireStatus::kInvalidParam;
            }
            return WireStatus::kOk;
        }
    }

    WireStatus ReadValue(std::string& value) const
    {
        std::string decoded(payload_.Size(), '\0');
        for (size_t i = 0U; i < payload_.Size(); ++i) {
            uint8_t byte = 0U;
            if (payload_.ReadByte(i, byte) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            decoded[i] = static_cast<char>(byte);
        }
        value.swap(decoded);
        return WireStatus::kOk;
    }

    // 维度数组：与通用打包数组同款「恰好耗尽」循环（无 count），元素按 int64 位模式 zigzag 还原；
    // 解到临时 vector 全部成功后 swap（失败无部分提交；帧重复出现末次替换）
    WireStatus ReadValue(std::vector<uint64_t>& value) const
    {
        std::vector<uint64_t> dims;
        size_t pos = 0U;
        while (pos < payload_.Size()) {
            uint64_t raw = 0U;
            size_t consumed = 0U;
            if (ReadVarint(payload_, pos, raw, consumed) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            pos += consumed;
            dims.push_back(ZigZagDecodeBitPattern(raw));
        }
        value.swap(dims);
        return WireStatus::kOk;
    }

    WireStatus ReadValue(std::vector<int64_t>& value) const
    {
        std::vector<int64_t> items;
        size_t pos = 0U;
        while (pos < payload_.Size()) {
            uint64_t raw = 0U;
            size_t consumed = 0U;
            if (ReadVarint(payload_, pos, raw, consumed) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            pos += consumed;
            items.push_back(ZigZagDecode(raw));
        }
        value.swap(items);
        return WireStatus::kOk;
    }

    WireStatus ReadValue(std::vector<int32_t>& value) const
    {
        std::vector<int32_t> items;
        size_t pos = 0U;
        while (pos < payload_.Size()) {
            uint64_t raw = 0U;
            size_t consumed = 0U;
            if (ReadVarint(payload_, pos, raw, consumed) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            pos += consumed;
            const int64_t decoded = ZigZagDecode(raw);
            if ((decoded < static_cast<int64_t>(std::numeric_limits<int32_t>::min())) ||
                (decoded > static_cast<int64_t>(std::numeric_limits<int32_t>::max()))) {
                return WireStatus::kInvalidFormat;
            }
            items.push_back(static_cast<int32_t>(decoded));
        }
        value.swap(items);
        return WireStatus::kOk;
    }

    WireStatus ReadValue(std::vector<uint32_t>& value) const
    {
        std::vector<uint32_t> items;
        size_t pos = 0U;
        while (pos < payload_.Size()) {
            uint64_t raw = 0U;
            size_t consumed = 0U;
            if (ReadVarint(payload_, pos, raw, consumed) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            pos += consumed;
            if ((raw >> (sizeof(uint32_t) * kBitsPerByte)) != 0U) {
                return WireStatus::kInvalidFormat;
            }
            items.push_back(static_cast<uint32_t>(raw));
        }
        value.swap(items);
        return WireStatus::kOk;
    }

    WireStatus ReadValue(std::vector<bool>& value) const
    {
        std::vector<bool> items;
        items.reserve(payload_.Size()); // 定宽 1B：负载字节数即元素个数
        for (size_t i = 0U; i < payload_.Size(); ++i) {
            uint8_t encoded = 0U;
            if (payload_.ReadByte(i, encoded) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            if (encoded > kBoolTrue) {
                return WireStatus::kInvalidFormat;
            }
            items.push_back(encoded != kBoolFalse);
        }
        value.swap(items);
        return WireStatus::kOk;
    }

    WireStatus ReadValue(std::vector<float>& value) const { return ReadFloatArray(value); }

    WireStatus ReadValue(std::vector<double>& value) const { return ReadFloatArray(value); }

    // 定宽浮点数组：负载长度不整除元素宽度即判非法（帧完整性校验）
    template <typename T>
    WireStatus ReadFloatArray(std::vector<T>& value) const
    {
        if ((payload_.Size() % sizeof(T)) != 0U) {
            return WireStatus::kInvalidFormat;
        }
        std::vector<T> items;
        items.reserve(payload_.Size() / sizeof(T));
        for (size_t pos = 0U; pos < payload_.Size(); pos += sizeof(T)) {
            T item{};
            const WireStatus status = ReadFloatBits(payload_, pos, item);
            if (status != WireStatus::kOk) {
                return status;
            }
            items.push_back(item);
        }
        value.swap(items);
        return WireStatus::kOk;
    }

    WireStatus ReadValue(std::vector<std::string>& value) const
    {
        std::vector<std::string> items;
        size_t pos = 0U;
        while (pos < payload_.Size()) {
            uint64_t length = 0U;
            size_t consumed = 0U;
            if (ReadVarint(payload_, pos, length, consumed) != WireStatus::kOk) {
                return WireStatus::kInvalidFormat;
            }
            pos += consumed;
            if (length > static_cast<uint64_t>(payload_.Size() - pos)) {
                return WireStatus::kInvalidFormat;
            }
            std::string item(static_cast<size_t>(length), '\0');
            for (size_t i = 0U; i < static_cast<size_t>(length); ++i) {
                uint8_t byte = 0U;
                if (payload_.ReadByte(pos + i, byte) != WireStatus::kOk) {
                    return WireStatus::kInvalidFormat;
                }
                item[i] = static_cast<char>(byte);
            }
            items.push_back(std::move(item));
            pos += static_cast<size_t>(length);
        }
        value.swap(items);
        return WireStatus::kOk;
    }

    uint16_t tag_;
    WireByteView payload_;
    bool matched_ = false;
    WireStatus status_ = WireStatus::kOk;
};

// 将单个帧解码进 record：按 tag 匹配 VisitFields 注册表。已知但未匹配（在 Schema tag 全集内、
// 却不在本记录字段表中）= 层次错误判非法；未知 tag 跳过（前向兼容）。
// 普通记录路径与 map 容器路径共用，保证两处 tag 判定语义不漂移
template <typename Schema, typename Record>
WireStatus WireTlvDecodeFrame(const uint16_t tag, const WireByteView& payload, Record& record)
{
    WireTlvDecoder<Schema> decoder(tag, payload);
    record.VisitFields(decoder);
    if (decoder.GetStatus() != WireStatus::kOk) {
        return decoder.GetStatus();
    }
    if (!decoder.IsMatched() && Schema::IsKnownTag(tag)) {
        return WireStatus::kInvalidFormat;
    }
    return WireStatus::kOk;
}

// 解码只还原线上出现的字段（不回填缺省值）：未上线的单值字段保持 absent，集合字段缺省即空集合。
// 就地写入 record、集合逐帧追加，失败即短路，本身不具原子性；需要「失败无部分提交」的调用方
// 应解到临时对象、成功后再交换（参考 DumpTransportInfo::Deserialize）
template <typename Schema, typename Record>
WireStatus WireTlvDecodeRecord(const WireByteView& payload, Record& record)
{
    if constexpr (HasDecodePayloadMember<Record>::value) {
        return record.DecodePayload(payload);
    } else {
        auto handler = [&record](const uint16_t tag, const WireByteView& fieldPayload) {
            return WireTlvDecodeFrame<Schema>(tag, fieldPayload, record);
        };
        return ProcessRecords(payload, handler);
    }
}

template <typename Schema>
void WriteCommonHeader(WireTlvEncoder& encoder, const uint32_t recordCount)
{
    static_assert(kHeaderSize <= static_cast<size_t>(std::numeric_limits<uint16_t>::max()), "header is too large");
    encoder.AppendUint32(Schema::kMagic);
    encoder.AppendUint16(Schema::kVersion);
    encoder.AppendUint16(static_cast<uint16_t>(kHeaderSize));
    encoder.AppendUint32(0U);
    encoder.AppendUint32(recordCount);
}

inline uint32_t GetRecordCountFromHeader(const WireByteView& view)
{
    uint32_t recordCount = 0U;
    if (ReadWireUint32(view, kRecordCountOffset, recordCount) != WireStatus::kOk) {
        return 0U;
    }
    return recordCount;
}

template <typename Schema>
WireStatus CheckWireTlvHeader(const WireByteView& view)
{
    if (view.Size() < kHeaderSize) {
        return WireStatus::kInvalidFormat;
    }
    uint32_t magic = 0U;
    uint16_t version = 0U;
    uint16_t headerSize = 0U;
    uint32_t totalSize = 0U;
    if ((ReadWireUint32(view, kMagicOffset, magic) != WireStatus::kOk) || (magic != Schema::kMagic)) {
        return WireStatus::kInvalidFormat;
    }
    if ((ReadWireUint16(view, kVersionOffset, version) != WireStatus::kOk) || (version != Schema::kVersion)) {
        return WireStatus::kUnsupportedVersion;
    }
    if ((ReadWireUint16(view, kHeaderSizeOffset, headerSize) != WireStatus::kOk) ||
        (headerSize != static_cast<uint16_t>(kHeaderSize)) ||
        (ReadWireUint32(view, kTotalSizeOffset, totalSize) != WireStatus::kOk) || (view.Size() > kMaxWireSize) ||
        (totalSize != static_cast<uint32_t>(view.Size()))) {
        return WireStatus::kInvalidFormat;
    }
    return WireStatus::kOk;
}

template <typename Schema, typename Handler>
WireStatus DecodeWireTlvRecords(const uint8_t* const data, const size_t size, Handler handler)
{
    if (data == nullptr) {
        return WireStatus::kInvalidParam;
    }
    const WireByteView document(data, size);
    const WireStatus headerStatus = CheckWireTlvHeader<Schema>(document);
    if (headerStatus != WireStatus::kOk) {
        return headerStatus;
    }
    WireByteView records;
    if (document.SubView(kHeaderSize, size - kHeaderSize, records) != WireStatus::kOk) {
        return WireStatus::kInvalidFormat;
    }
    return ProcessRecords(records, handler);
}
} // namespace wire
} // namespace aicpu

#endif // AICPU_DUMP_TRANSPORT_WIRE_TLV_H_
