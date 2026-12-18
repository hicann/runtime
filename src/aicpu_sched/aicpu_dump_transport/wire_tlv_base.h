/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// WireTLV 基础机制：错误码、公共头/帧头布局常量、成员类型声明（WireTlvField / WireTlvRecordField /
// WireTlvMap）、字段与条目访问器、WireByteView、小端/varint/zigzag 原语与帧切分器。
// 编码器在 wire_tlv_encode.h，解码器与文档级 helper 在 wire_tlv.h；schema 与调用方只需包含 wire_tlv.h。
#ifndef AICPU_DUMP_TRANSPORT_WIRE_TLV_BASE_H_
#define AICPU_DUMP_TRANSPORT_WIRE_TLV_BASE_H_

#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

namespace aicpu {
namespace wire {
enum class WireStatus : uint32_t {
    kOk = 0,
    kInvalidParam,
    kInvalidFormat,
    kUnsupportedVersion,
    kLengthOverflow,
    kNoMemory
};

constexpr size_t kBitsPerByte = 8U;
constexpr size_t kMagicSize = sizeof(uint32_t);
constexpr size_t kVersionSize = sizeof(uint16_t);
constexpr size_t kHeaderSizeFieldSize = sizeof(uint16_t);
constexpr size_t kTotalSizeFieldSize = sizeof(uint32_t);
constexpr size_t kRecordCountFieldSize = sizeof(uint32_t);
constexpr size_t kMagicOffset = 0U;
constexpr size_t kVersionOffset = kMagicOffset + kMagicSize;
constexpr size_t kHeaderSizeOffset = kVersionOffset + kVersionSize;
constexpr size_t kTotalSizeOffset = kHeaderSizeOffset + kHeaderSizeFieldSize;
constexpr size_t kRecordCountOffset = kTotalSizeOffset + kTotalSizeFieldSize;
constexpr size_t kHeaderSize = kRecordCountOffset + kRecordCountFieldSize;
constexpr size_t kRecordTagSize = sizeof(uint16_t);
// 帧头 = tag:u16 定宽 + length 规范 LEB128 varint（变宽），只保证最小宽度；length 值域与公共头
// total_size:u32 对齐（最大 kMaxU32VarintLen 字节），更宽的 varint 一律判非法
constexpr size_t kRecordMinHeaderSize = kRecordTagSize + sizeof(uint8_t);
constexpr size_t kVarintPayloadBits = 7U;
constexpr size_t kUint32BitCount = sizeof(uint32_t) * kBitsPerByte;
constexpr size_t kMaxU32VarintLen = (kUint32BitCount + kVarintPayloadBits - 1U) / kVarintPayloadBits;
constexpr size_t kUint64BitCount = sizeof(uint64_t) * kBitsPerByte;
constexpr size_t kUint64TopBitShift = kUint64BitCount - 1U;
constexpr size_t kMaxVarintLen = (kUint64BitCount + kVarintPayloadBits - 1U) / kVarintPayloadBits;
constexpr uint8_t kVarintPayloadMask = 0x7FU;
constexpr uint8_t kVarintContinuationMask = 0x80U;
constexpr size_t kBoolEncodedSize = sizeof(uint8_t);
constexpr uint8_t kBoolFalse = 0U;
constexpr uint8_t kBoolTrue = 1U;
constexpr size_t kMaxWireSize = static_cast<size_t>(std::numeric_limits<uint32_t>::max());

// 单值字段：kExplicitPresence=true 表示显式 presence（Set 过即上线，默认值也写，消费端可用 Has*）；
// false 对齐 proto3 plain 标量（值等于类型默认值不上线）。已知坑：implicit 浮点以 value == T{} 判缺省，
// -0.0 == 0.0 比较相等会丢失符号位——需要保真 -0.0 的浮点字段必须声明为 explicit
template <typename T, bool kExplicitPresence = false>
struct WireTlvField {
    bool present = false;
    T value{};
};

// 嵌套单值记录字段（对齐 protobuf singular message 字段）：天然显式 presence——Set 过即上线，
// 空记录也写（tag + 0 长度帧即 presence 信号），消费端用 Has* 判“是否下发”
template <typename T>
struct WireTlvRecordField {
    bool present = false;
    T value{};
};

// map 容器成员（schema 按声明启用）：线格式 = 恰一个容器帧（容器 tag + varint(length) + 各条目成员帧
// 直拼，条目不另写帧头），条目以「必现 key tag 再现」为边界。Entry 约定：
//   1. 提供 static constexpr uint16_t kWireMapKeyTag，key 字段为显式 presence（空串也上线）
//      且在 VisitFields 注册顺序中排第一——key 必现且打头是条目边界成立的前提；
//   2. Entry 的直接成员 tag 相互唯一（嵌套子记录的 tag 不受此约束）；
//   3. 仅 map 语义集合可用；无必现边界字段的 repeated message 必须用 std::vector<T> 逐元素帧编码。
// 解码结果与 vector<Entry> 同语义：同 key 多条目按线序保留，upsert 属 schema 消费侧语义
template <typename Entry>
struct WireTlvMap {
    std::vector<Entry> entries;
};

template <typename T, bool kExplicitPresence>
inline void SetWireTlvField(WireTlvField<T, kExplicitPresence>& field, T value)
{
    field.value = std::move(value);
    field.present = true;
}

template <typename T, bool kExplicitPresence>
auto GetWireTlvField(const WireTlvField<T, kExplicitPresence>& field) -> const T&
{
    return field.value;
}

template <typename T>
inline bool HasWireTlvField(const WireTlvField<T, true>& field)
{
    return field.present;
}

template <typename T>
inline void SetWireTlvRecordField(WireTlvRecordField<T>& field, T value)
{
    field.value = std::move(value);
    field.present = true;
}

template <typename T>
auto GetWireTlvRecordField(const WireTlvRecordField<T>& field) -> const T&
{
    return field.value;
}

template <typename T>
inline bool HasWireTlvRecordField(const WireTlvRecordField<T>& field)
{
    return field.present;
}

template <typename T>
inline T& AddWireTlvItem(std::vector<T>& items)
{
    items.emplace_back();
    return items.back();
}

template <typename T>
inline size_t GetWireTlvItemCount(const std::vector<T>& items)
{
    return items.size();
}

template <typename T>
inline WireStatus GetWireTlvItem(const std::vector<T>& items, const size_t index, const T*& value)
{
    if (index >= items.size()) {
        return WireStatus::kInvalidParam;
    }
    value = &items[index];
    return WireStatus::kOk;
}

// map 容器条目访问器：与 std::vector 版同名同语义，schema 切换成员类型后 Add*/Get* 代码不变
template <typename T>
inline T& AddWireTlvItem(WireTlvMap<T>& map)
{
    map.entries.emplace_back();
    return map.entries.back();
}

template <typename T>
inline size_t GetWireTlvItemCount(const WireTlvMap<T>& map)
{
    return map.entries.size();
}

template <typename T>
inline WireStatus GetWireTlvItem(const WireTlvMap<T>& map, const size_t index, const T*& value)
{
    if (index >= map.entries.size()) {
        return WireStatus::kInvalidParam;
    }
    value = &map.entries[index];
    return WireStatus::kOk;
}

class WireByteView final {
public:
    WireByteView() = default;
    WireByteView(const uint8_t* const data, const size_t size) : data_(data), size_(size) {}

    size_t Size() const { return size_; }

    WireStatus ReadByte(const size_t offset, uint8_t& value) const
    {
        if ((data_ == nullptr) || (offset >= size_)) {
            return WireStatus::kInvalidFormat;
        }
        value = data_[begin_ + offset];
        return WireStatus::kOk;
    }

    WireStatus SubView(const size_t offset, const size_t length, WireByteView& view) const
    {
        if ((data_ == nullptr) || (offset > size_) || (length > size_ - offset)) {
            return WireStatus::kInvalidFormat;
        }
        view = WireByteView(data_, begin_ + offset, length);
        return WireStatus::kOk;
    }

private:
    WireByteView(const uint8_t* const data, const size_t begin, const size_t size)
        : data_(data), begin_(begin), size_(size)
    {}

    const uint8_t* data_ = nullptr;
    size_t begin_ = 0U;
    size_t size_ = 0U;
};

inline WireStatus ReadWireUint16(const WireByteView& view, const size_t offset, uint16_t& value)
{
    uint8_t low = 0U;
    uint8_t high = 0U;
    if ((view.ReadByte(offset, low) != WireStatus::kOk) ||
        (view.ReadByte(offset + sizeof(uint8_t), high) != WireStatus::kOk)) {
        return WireStatus::kInvalidFormat;
    }
    const uint16_t lowPart = static_cast<uint16_t>(low);
    const uint16_t highPart = static_cast<uint16_t>(high);
    value = static_cast<uint16_t>(lowPart | static_cast<uint16_t>(highPart << kBitsPerByte));
    return WireStatus::kOk;
}

inline WireStatus ReadWireUint32(const WireByteView& view, const size_t offset, uint32_t& value)
{
    uint32_t result = 0U;
    for (size_t i = 0U; i < sizeof(uint32_t); ++i) {
        uint8_t byte = 0U;
        if (view.ReadByte(offset + i, byte) != WireStatus::kOk) {
            return WireStatus::kInvalidFormat;
        }
        result |= static_cast<uint32_t>(byte) << (i * kBitsPerByte);
    }
    value = result;
    return WireStatus::kOk;
}

inline WireStatus ReadWireUint32(const uint8_t* const data, const size_t size, uint32_t& value)
{
    return ReadWireUint32(WireByteView(data, size), 0U, value);
}

inline WireStatus ReadWireUint64(const WireByteView& view, const size_t offset, uint64_t& value)
{
    uint64_t result = 0U;
    for (size_t i = 0U; i < sizeof(uint64_t); ++i) {
        uint8_t byte = 0U;
        if (view.ReadByte(offset + i, byte) != WireStatus::kOk) {
            return WireStatus::kInvalidFormat;
        }
        result |= static_cast<uint64_t>(byte) << (i * kBitsPerByte);
    }
    value = result;
    return WireStatus::kOk;
}

inline uint64_t ZigZagEncodeBitPattern(const uint64_t value)
{
    const uint64_t signMask = 0U - (value >> kUint64TopBitShift);
    return (value << 1U) ^ signMask;
}

inline uint64_t ZigZagEncode(const int64_t value) { return ZigZagEncodeBitPattern(static_cast<uint64_t>(value)); }

inline uint64_t ZigZagDecodeBitPattern(const uint64_t value)
{
    constexpr uint64_t kLowBitMask = 1U;
    const uint64_t signMask = 0U - (value & kLowBitMask);
    return (value >> 1U) ^ signMask;
}

inline int64_t ZigZagDecode(const uint64_t value)
{
    const uint64_t bitPattern = ZigZagDecodeBitPattern(value);
    if (bitPattern <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return static_cast<int64_t>(bitPattern);
    }
    const uint64_t negativeMagnitude = std::numeric_limits<uint64_t>::max() - bitPattern;
    if (negativeMagnitude == static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return std::numeric_limits<int64_t>::min();
    }
    return -static_cast<int64_t>(negativeMagnitude) - 1;
}

inline WireStatus ReadVarint(const WireByteView& view, const size_t offset, uint64_t& value, size_t& consumed)
{
    if (offset > view.Size()) {
        return WireStatus::kInvalidFormat;
    }
    uint64_t result = 0U;
    const size_t available = view.Size() - offset;
    for (size_t i = 0U; i < available; ++i) {
        if (i >= kMaxVarintLen) {
            return WireStatus::kInvalidFormat;
        }
        uint8_t byte = 0U;
        if (view.ReadByte(offset + i, byte) != WireStatus::kOk) {
            return WireStatus::kInvalidFormat;
        }
        const uint8_t payloadByte = static_cast<uint8_t>(byte & kVarintPayloadMask);
        const uint64_t payload = static_cast<uint64_t>(payloadByte);
        const size_t shift = i * kVarintPayloadBits;
        if ((shift == kUint64TopBitShift) && (payload > 1U)) {
            return WireStatus::kInvalidFormat;
        }
        result |= payload << shift;
        const uint8_t continuation = static_cast<uint8_t>(byte & kVarintContinuationMask);
        if (continuation == 0U) {
            if ((i > 0U) && (payload == 0U)) {
                return WireStatus::kInvalidFormat;
            }
            value = result;
            consumed = i + 1U;
            return WireStatus::kOk;
        }
    }
    return WireStatus::kInvalidFormat;
}

// 规范 LEB128 varint 的编码字节宽度（只算不写）：与 AppendVarint 的逐字节循环严格同式，
// 供计数态直接累加帧头尺寸
inline size_t VarintWidth(const uint64_t value)
{
    uint64_t rest = value;
    size_t width = 1U;
    while (rest >= (1ULL << kVarintPayloadBits)) {
        rest >>= kVarintPayloadBits;
        ++width;
    }
    return width;
}

// 记录级解码钩子探测：记录类型实现 public `WireStatus DecodePayload(const WireByteView&)` 时，
// WireTlvDecodeRecord 改为调用钩子、由 schema 层接管该记录载荷的整个解码
// （oneof 分支互斥清空、map 同 key upsert、退役 tag 拒绝门禁等语义）。
// 钩子内不得再对同一类型调用 WireTlvDecodeRecord（无限递归），解码子记录请对相应子对象调用
template <typename T, typename = void>
struct HasDecodePayloadMember : std::false_type {};

template <typename T>
struct HasDecodePayloadMember<
    T, std::void_t<decltype(std::declval<T&>().DecodePayload(std::declval<const WireByteView&>()))>> : std::true_type {
};

// 帧切分器：只做「读帧头 + 边界校验 + 回调 + 按声明长度前进」，不解释 tag 语义。同一函数既用于
// 顶层文档也用于记录内部（嵌套由此递归形成）。帧头 = tag:u16 定宽 + length 规范 varint（变宽），
// length 截断/非规范由 ReadVarint 判定，声称超出 u32 值域判非法（与公共头 total_size 对齐）
template <typename Handler>
WireStatus ProcessRecords(const WireByteView& view, Handler handler)
{
    size_t pos = 0U;
    while (pos < view.Size()) {
        if (view.Size() - pos < kRecordMinHeaderSize) {
            return WireStatus::kInvalidFormat;
        }
        uint16_t tag = 0U;
        if (ReadWireUint16(view, pos, tag) != WireStatus::kOk) {
            return WireStatus::kInvalidFormat;
        }
        uint64_t length = 0U;
        size_t lengthBytes = 0U;
        if (ReadVarint(view, pos + kRecordTagSize, length, lengthBytes) != WireStatus::kOk) {
            return WireStatus::kInvalidFormat;
        }
        if (length > static_cast<uint64_t>(kMaxWireSize)) {
            return WireStatus::kInvalidFormat;
        }
        pos += kRecordTagSize + lengthBytes;
        if (length > static_cast<uint64_t>(view.Size() - pos)) {
            return WireStatus::kInvalidFormat;
        }
        WireByteView payload;
        if (view.SubView(pos, static_cast<size_t>(length), payload) != WireStatus::kOk) {
            return WireStatus::kInvalidFormat;
        }
        const WireStatus status = handler(tag, payload);
        if (status != WireStatus::kOk) {
            return status;
        }
        pos += static_cast<size_t>(length);
    }
    return WireStatus::kOk;
}
} // namespace wire
} // namespace aicpu

#endif // AICPU_DUMP_TRANSPORT_WIRE_TLV_BASE_H_
