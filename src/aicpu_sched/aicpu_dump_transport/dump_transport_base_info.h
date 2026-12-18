/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// OM2 dump 载荷的 DumpWire v1 schema 与基础记录定义。线格式机制（帧切分、小端/varint/zigzag 原语、
// presence 语义与编解码器、公共头 helper）在 `wire_tlv.h` 中。
#ifndef AICPU_DUMP_TRANSPORT_BASE_INFO_H_
#define AICPU_DUMP_TRANSPORT_BASE_INFO_H_

#include <cstdint>
#include <string>
#include <vector>

#include "wire_tlv.h"

namespace aicpu {
namespace dump {
// 错误码沿用通用框架定义；保留 DumpTransStatus 别名以兼容既有调用点与用例
using DumpTransStatus = wire::WireStatus;

enum class DumpTransDumpData : uint32_t { kTensor = 0, kStats = 1 };
enum class DumpTransTaskType : uint32_t { kAiCore = 0, kAiCpu = 1, kDebug = 2, kSdma = 3, kFftsPlus = 4, kDsa = 5 };
enum class DumpTransAddressType : uint32_t {
    kTraditional = 0,
    kNoTiling = 1,
    kRaw = 2,
    kNanoIo = 3,
    kNanoWeight = 4,
    kNanoWork = 5
};
enum class DumpTransWorkspaceType : uint32_t { kLog = 0 };
enum class DumpTransBufferType : uint32_t { kL1 = 0 };

enum class DumpTransTag : uint16_t {
    kModel = 0x0001U,
    kTask = 0x0002U,
    kInput = 0x0010U,
    kOutput = 0x0011U,
    kWorkspace = 0x0012U,
    kBuffer = 0x0013U,
    kAttr = 0x0014U,
    kContext = 0x0015U,
    kContextInput = 0x0016U,
    kContextOutput = 0x0017U,
    kDimRange = 0x0018U,
    kDumpPath = 0x0101U,
    kModelName = 0x0102U,
    kModelId = 0x0103U,
    kStepIdAddr = 0x0104U,
    kIterationsPerLoopAddr = 0x0105U,
    kLoopCondAddr = 0x0106U,
    kFlag = 0x0107U,
    kDumpStep = 0x0108U,
    kDumpData = 0x0109U,
    kDumpSwitchAddr = 0x010AU,
    kTaskId = 0x0201U,
    kStreamId = 0x0202U,
    kOpName = 0x0203U,
    kOpType = 0x0204U,
    kEndGraph = 0x0205U,
    kTaskType = 0x0206U,
    kTaskContextId = 0x0207U,
    kTaskThreadId = 0x0208U,
    kInputDataType = 0x1001U,
    kInputFormat = 0x1002U,
    kInputShape = 0x1003U,
    kInputAddress = 0x1004U,
    kInputSize = 0x1005U,
    kInputOriginShape = 0x1006U,
    kInputAddrType = 0x1007U,
    kInputOffset = 0x1008U,
    kOutputDataType = 0x1101U,
    kOutputFormat = 0x1102U,
    kOutputShape = 0x1103U,
    kOutputAddress = 0x1104U,
    kOriginalName = 0x1105U,
    kOriginalOutputIndex = 0x1106U,
    kOriginalOutputDataType = 0x1107U,
    kOriginalOutputFormat = 0x1108U,
    kOutputSize = 0x1109U,
    kOutputOriginShape = 0x110AU,
    kOutputAddrType = 0x110BU,
    kOutputOffset = 0x110CU,
    kWorkspaceType = 0x1201U,
    kWorkspaceDataAddr = 0x1202U,
    kWorkspaceSize = 0x1203U,
    kBufferType = 0x1301U,
    kBufferAddress = 0x1302U,
    kBufferSize = 0x1303U,
    kAttrName = 0x1401U,
    kAttrValue = 0x1402U,
    kContextId = 0x1501U,
    kThreadId = 0x1502U,
    kContextAddress = 0x1601U,
    kContextSize = 0x1602U,
    kDimStart = 0x1801U,
    kDimEnd = 0x1802U
};

constexpr uint16_t ToTag(const DumpTransTag tag) { return static_cast<uint16_t>(tag); }

// DumpWire v1 的 schema 策略：向通用框架注入协议身份与 tag 全集（编译期，零运行开销）
class DumpWireSchema final {
public:
    static constexpr uint32_t kMagic = 0x564C5401U;
    static constexpr uint16_t kVersion = 1U;

    static bool IsKnownTag(const uint16_t tag)
    {
        for (const uint16_t knownTag : kKnownTags) {
            if (tag == knownTag) {
                return true;
            }
        }
        return false;
    }

    static DumpTransStatus DecodeEnumValue(const uint64_t raw, DumpTransDumpData& value)
    {
        if (raw == 0U) {
            value = DumpTransDumpData::kTensor;
        } else if (raw == 1U) {
            value = DumpTransDumpData::kStats;
        } else {
            return DumpTransStatus::kInvalidFormat;
        }
        return DumpTransStatus::kOk;
    }

    static DumpTransStatus DecodeEnumValue(const uint64_t raw, DumpTransTaskType& value)
    {
        DumpTransStatus status = DumpTransStatus::kOk;
        switch (raw) {
            case 0U:
                value = DumpTransTaskType::kAiCore;
                break;
            case 1U:
                value = DumpTransTaskType::kAiCpu;
                break;
            case 2U:
                value = DumpTransTaskType::kDebug;
                break;
            case 3U:
                value = DumpTransTaskType::kSdma;
                break;
            case 4U:
                value = DumpTransTaskType::kFftsPlus;
                break;
            case 5U:
                value = DumpTransTaskType::kDsa;
                break;
            default:
                status = DumpTransStatus::kInvalidFormat;
                break;
        }
        return status;
    }

    static DumpTransStatus DecodeEnumValue(const uint64_t raw, DumpTransAddressType& value)
    {
        DumpTransStatus status = DumpTransStatus::kOk;
        switch (raw) {
            case 0U:
                value = DumpTransAddressType::kTraditional;
                break;
            case 1U:
                value = DumpTransAddressType::kNoTiling;
                break;
            case 2U:
                value = DumpTransAddressType::kRaw;
                break;
            case 3U:
                value = DumpTransAddressType::kNanoIo;
                break;
            case 4U:
                value = DumpTransAddressType::kNanoWeight;
                break;
            case 5U:
                value = DumpTransAddressType::kNanoWork;
                break;
            default:
                status = DumpTransStatus::kInvalidFormat;
                break;
        }
        return status;
    }

    static DumpTransStatus DecodeEnumValue(const uint64_t raw, DumpTransWorkspaceType& value)
    {
        if (raw != 0U) {
            return DumpTransStatus::kInvalidFormat;
        }
        value = DumpTransWorkspaceType::kLog;
        return DumpTransStatus::kOk;
    }

    static DumpTransStatus DecodeEnumValue(const uint64_t raw, DumpTransBufferType& value)
    {
        if (raw != 0U) {
            return DumpTransStatus::kInvalidFormat;
        }
        value = DumpTransBufferType::kL1;
        return DumpTransStatus::kOk;
    }

private:
    inline static constexpr uint16_t kKnownTags[] = {
        ToTag(DumpTransTag::kModel),
        ToTag(DumpTransTag::kTask),
        ToTag(DumpTransTag::kInput),
        ToTag(DumpTransTag::kOutput),
        ToTag(DumpTransTag::kWorkspace),
        ToTag(DumpTransTag::kBuffer),
        ToTag(DumpTransTag::kAttr),
        ToTag(DumpTransTag::kContext),
        ToTag(DumpTransTag::kContextInput),
        ToTag(DumpTransTag::kContextOutput),
        ToTag(DumpTransTag::kDimRange),
        ToTag(DumpTransTag::kDumpPath),
        ToTag(DumpTransTag::kModelName),
        ToTag(DumpTransTag::kModelId),
        ToTag(DumpTransTag::kStepIdAddr),
        ToTag(DumpTransTag::kIterationsPerLoopAddr),
        ToTag(DumpTransTag::kLoopCondAddr),
        ToTag(DumpTransTag::kFlag),
        ToTag(DumpTransTag::kDumpStep),
        ToTag(DumpTransTag::kDumpData),
        ToTag(DumpTransTag::kDumpSwitchAddr),
        ToTag(DumpTransTag::kTaskId),
        ToTag(DumpTransTag::kStreamId),
        ToTag(DumpTransTag::kOpName),
        ToTag(DumpTransTag::kOpType),
        ToTag(DumpTransTag::kEndGraph),
        ToTag(DumpTransTag::kTaskType),
        ToTag(DumpTransTag::kTaskContextId),
        ToTag(DumpTransTag::kTaskThreadId),
        ToTag(DumpTransTag::kInputDataType),
        ToTag(DumpTransTag::kInputFormat),
        ToTag(DumpTransTag::kInputShape),
        ToTag(DumpTransTag::kInputAddress),
        ToTag(DumpTransTag::kInputSize),
        ToTag(DumpTransTag::kInputOriginShape),
        ToTag(DumpTransTag::kInputAddrType),
        ToTag(DumpTransTag::kInputOffset),
        ToTag(DumpTransTag::kOutputDataType),
        ToTag(DumpTransTag::kOutputFormat),
        ToTag(DumpTransTag::kOutputShape),
        ToTag(DumpTransTag::kOutputAddress),
        ToTag(DumpTransTag::kOriginalName),
        ToTag(DumpTransTag::kOriginalOutputIndex),
        ToTag(DumpTransTag::kOriginalOutputDataType),
        ToTag(DumpTransTag::kOriginalOutputFormat),
        ToTag(DumpTransTag::kOutputSize),
        ToTag(DumpTransTag::kOutputOriginShape),
        ToTag(DumpTransTag::kOutputAddrType),
        ToTag(DumpTransTag::kOutputOffset),
        ToTag(DumpTransTag::kWorkspaceType),
        ToTag(DumpTransTag::kWorkspaceDataAddr),
        ToTag(DumpTransTag::kWorkspaceSize),
        ToTag(DumpTransTag::kBufferType),
        ToTag(DumpTransTag::kBufferAddress),
        ToTag(DumpTransTag::kBufferSize),
        ToTag(DumpTransTag::kAttrName),
        ToTag(DumpTransTag::kAttrValue),
        ToTag(DumpTransTag::kContextId),
        ToTag(DumpTransTag::kThreadId),
        ToTag(DumpTransTag::kContextAddress),
        ToTag(DumpTransTag::kContextSize),
        ToTag(DumpTransTag::kDimStart),
        ToTag(DumpTransTag::kDimEnd)};
};

class DumpTransTensorInfo {
public:
    void SetDataType(const int32_t value) { wire::SetWireTlvField(dataType_, value); }
    int32_t GetDataType() const { return wire::GetWireTlvField(dataType_); }
    void SetFormat(const int32_t value) { wire::SetWireTlvField(format_, value); }
    int32_t GetFormat() const { return wire::GetWireTlvField(format_); }
    void SetShape(const std::vector<uint64_t>& value) { wire::SetWireTlvField(shape_, value); }
    const std::vector<uint64_t>& GetShape() const { return wire::GetWireTlvField(shape_); }
    void SetAddress(const uint64_t value) { wire::SetWireTlvField(address_, value); }
    uint64_t GetAddress() const { return wire::GetWireTlvField(address_); }
    void SetSize(const uint64_t value) { wire::SetWireTlvField(size_, value); }
    uint64_t GetSize() const { return wire::GetWireTlvField(size_); }
    void SetOriginShape(const std::vector<uint64_t>& value) { wire::SetWireTlvField(originShape_, value); }
    const std::vector<uint64_t>& GetOriginShape() const { return wire::GetWireTlvField(originShape_); }
    void SetAddrType(const DumpTransAddressType value) { wire::SetWireTlvField(addrType_, value); }
    DumpTransAddressType GetAddrType() const { return wire::GetWireTlvField(addrType_); }
    void SetOffset(const uint64_t value) { wire::SetWireTlvField(offset_, value); }
    uint64_t GetOffset() const { return wire::GetWireTlvField(offset_); }

protected:
    template <typename Visitor>
    void VisitInputTensorFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kInputDataType), dataType_);
        visitor.VisitMember(ToTag(DumpTransTag::kInputFormat), format_);
        visitor.VisitMember(ToTag(DumpTransTag::kInputShape), shape_);
        visitor.VisitMember(ToTag(DumpTransTag::kInputAddress), address_);
        visitor.VisitMember(ToTag(DumpTransTag::kInputSize), size_);
        visitor.VisitMember(ToTag(DumpTransTag::kInputOriginShape), originShape_);
        visitor.VisitMember(ToTag(DumpTransTag::kInputAddrType), addrType_);
        visitor.VisitMember(ToTag(DumpTransTag::kInputOffset), offset_);
    }

    template <typename Visitor>
    void VisitOutputTensorFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kOutputDataType), dataType_);
        visitor.VisitMember(ToTag(DumpTransTag::kOutputFormat), format_);
        visitor.VisitMember(ToTag(DumpTransTag::kOutputShape), shape_);
        visitor.VisitMember(ToTag(DumpTransTag::kOutputAddress), address_);
    }

    template <typename Visitor>
    void VisitOutputTensorTailFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kOutputSize), size_);
        visitor.VisitMember(ToTag(DumpTransTag::kOutputOriginShape), originShape_);
        visitor.VisitMember(ToTag(DumpTransTag::kOutputAddrType), addrType_);
        visitor.VisitMember(ToTag(DumpTransTag::kOutputOffset), offset_);
    }

private:
    wire::WireTlvField<int32_t> dataType_;
    wire::WireTlvField<int32_t> format_;
    wire::WireTlvField<std::vector<uint64_t>> shape_;
    wire::WireTlvField<uint64_t> address_;
    wire::WireTlvField<uint64_t> size_;
    wire::WireTlvField<std::vector<uint64_t>> originShape_;
    wire::WireTlvField<DumpTransAddressType> addrType_;
    wire::WireTlvField<uint64_t> offset_;
};

class DumpTransModelInfo {
public:
    void SetDumpPath(const std::string& value) { wire::SetWireTlvField(dumpPath_, value); }
    const std::string& GetDumpPath() const { return wire::GetWireTlvField(dumpPath_); }
    // 以下 5 个字段用显式 presence，与 op_mapping.proto 中包在单成员 oneof 里的同名字段一一对应：
    // 消费端（AICPU dump kernel）按“字段是否下发”决定 has* 标志，进而影响落盘目录层级，
    // 因此 GE 侧即使取值为 0 / 空串也必须上线；其余字段沿用 proto3 plain 标量的 implicit presence。
    void SetModelName(const std::string& value) { wire::SetWireTlvField(modelName_, value); }
    const std::string& GetModelName() const { return wire::GetWireTlvField(modelName_); }
    bool HasModelName() const { return wire::HasWireTlvField(modelName_); }
    void SetModelId(const uint32_t value) { wire::SetWireTlvField(modelId_, value); }
    uint32_t GetModelId() const { return wire::GetWireTlvField(modelId_); }
    bool HasModelId() const { return wire::HasWireTlvField(modelId_); }
    void SetStepIdAddr(const uint64_t value) { wire::SetWireTlvField(stepIdAddr_, value); }
    uint64_t GetStepIdAddr() const { return wire::GetWireTlvField(stepIdAddr_); }
    bool HasStepIdAddr() const { return wire::HasWireTlvField(stepIdAddr_); }
    void SetIterationsPerLoopAddr(const uint64_t value) { wire::SetWireTlvField(iterationsPerLoopAddr_, value); }
    uint64_t GetIterationsPerLoopAddr() const { return wire::GetWireTlvField(iterationsPerLoopAddr_); }
    bool HasIterationsPerLoopAddr() const { return wire::HasWireTlvField(iterationsPerLoopAddr_); }
    void SetLoopCondAddr(const uint64_t value) { wire::SetWireTlvField(loopCondAddr_, value); }
    uint64_t GetLoopCondAddr() const { return wire::GetWireTlvField(loopCondAddr_); }
    bool HasLoopCondAddr() const { return wire::HasWireTlvField(loopCondAddr_); }
    void SetFlag(const uint32_t value) { wire::SetWireTlvField(flag_, value); }
    uint32_t GetFlag() const { return wire::GetWireTlvField(flag_); }
    void SetDumpStep(const std::string& value) { wire::SetWireTlvField(dumpStep_, value); }
    const std::string& GetDumpStep() const { return wire::GetWireTlvField(dumpStep_); }
    void SetDumpData(const DumpTransDumpData value) { wire::SetWireTlvField(dumpData_, value); }
    DumpTransDumpData GetDumpData() const { return wire::GetWireTlvField(dumpData_); }
    void SetDumpSwitchAddr(const uint64_t value) { wire::SetWireTlvField(dumpSwitchAddr_, value); }
    uint64_t GetDumpSwitchAddr() const { return wire::GetWireTlvField(dumpSwitchAddr_); }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kDumpPath), dumpPath_);
        visitor.VisitMember(ToTag(DumpTransTag::kModelName), modelName_);
        visitor.VisitMember(ToTag(DumpTransTag::kModelId), modelId_);
        visitor.VisitMember(ToTag(DumpTransTag::kStepIdAddr), stepIdAddr_);
        visitor.VisitMember(ToTag(DumpTransTag::kIterationsPerLoopAddr), iterationsPerLoopAddr_);
        visitor.VisitMember(ToTag(DumpTransTag::kLoopCondAddr), loopCondAddr_);
        visitor.VisitMember(ToTag(DumpTransTag::kFlag), flag_);
        visitor.VisitMember(ToTag(DumpTransTag::kDumpStep), dumpStep_);
        visitor.VisitMember(ToTag(DumpTransTag::kDumpData), dumpData_);
        visitor.VisitMember(ToTag(DumpTransTag::kDumpSwitchAddr), dumpSwitchAddr_);
    }

private:
    wire::WireTlvField<std::string> dumpPath_;
    wire::WireTlvField<std::string, true> modelName_;
    wire::WireTlvField<uint32_t, true> modelId_;
    wire::WireTlvField<uint64_t, true> stepIdAddr_;
    wire::WireTlvField<uint64_t, true> iterationsPerLoopAddr_;
    wire::WireTlvField<uint64_t, true> loopCondAddr_;
    wire::WireTlvField<uint32_t> flag_;
    wire::WireTlvField<std::string> dumpStep_;
    wire::WireTlvField<DumpTransDumpData> dumpData_;
    wire::WireTlvField<uint64_t> dumpSwitchAddr_;
};

class DumpTransDimRangeInfo {
public:
    void SetDimStart(const uint64_t value) { wire::SetWireTlvField(dimStart_, value); }
    uint64_t GetDimStart() const { return wire::GetWireTlvField(dimStart_); }
    void SetDimEnd(const uint64_t value) { wire::SetWireTlvField(dimEnd_, value); }
    uint64_t GetDimEnd() const { return wire::GetWireTlvField(dimEnd_); }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kDimStart), dimStart_);
        visitor.VisitMember(ToTag(DumpTransTag::kDimEnd), dimEnd_);
    }

private:
    wire::WireTlvField<uint64_t> dimStart_;
    wire::WireTlvField<uint64_t> dimEnd_;
};

class DumpTransInputInfo : public DumpTransTensorInfo {
public:
    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        VisitInputTensorFields(visitor);
    }
};

class DumpTransWorkspaceInfo {
public:
    void SetType(const DumpTransWorkspaceType value) { wire::SetWireTlvField(type_, value); }
    DumpTransWorkspaceType GetType() const { return wire::GetWireTlvField(type_); }
    void SetDataAddr(const uint64_t value) { wire::SetWireTlvField(dataAddr_, value); }
    uint64_t GetDataAddr() const { return wire::GetWireTlvField(dataAddr_); }
    void SetSize(const uint64_t value) { wire::SetWireTlvField(size_, value); }
    uint64_t GetSize() const { return wire::GetWireTlvField(size_); }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kWorkspaceType), type_);
        visitor.VisitMember(ToTag(DumpTransTag::kWorkspaceDataAddr), dataAddr_);
        visitor.VisitMember(ToTag(DumpTransTag::kWorkspaceSize), size_);
    }

private:
    wire::WireTlvField<DumpTransWorkspaceType> type_;
    wire::WireTlvField<uint64_t> dataAddr_;
    wire::WireTlvField<uint64_t> size_;
};

class DumpTransBufferInfo {
public:
    void SetType(const DumpTransBufferType value) { wire::SetWireTlvField(type_, value); }
    DumpTransBufferType GetType() const { return wire::GetWireTlvField(type_); }
    void SetAddress(const uint64_t value) { wire::SetWireTlvField(address_, value); }
    uint64_t GetAddress() const { return wire::GetWireTlvField(address_); }
    void SetSize(const uint64_t value) { wire::SetWireTlvField(size_, value); }
    uint64_t GetSize() const { return wire::GetWireTlvField(size_); }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kBufferType), type_);
        visitor.VisitMember(ToTag(DumpTransTag::kBufferAddress), address_);
        visitor.VisitMember(ToTag(DumpTransTag::kBufferSize), size_);
    }

private:
    wire::WireTlvField<DumpTransBufferType> type_;
    wire::WireTlvField<uint64_t> address_;
    wire::WireTlvField<uint64_t> size_;
};

class DumpTransAttrInfo {
public:
    void SetName(const std::string& value) { wire::SetWireTlvField(name_, value); }
    const std::string& GetName() const { return wire::GetWireTlvField(name_); }
    void SetValue(const std::string& value) { wire::SetWireTlvField(value_, value); }
    const std::string& GetValue() const { return wire::GetWireTlvField(value_); }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kAttrName), name_);
        visitor.VisitMember(ToTag(DumpTransTag::kAttrValue), value_);
    }

private:
    wire::WireTlvField<std::string> name_;
    wire::WireTlvField<std::string> value_;
};

class DumpTransAddrSizeInfo {
public:
    void SetAddress(const uint64_t value) { wire::SetWireTlvField(address_, value); }
    uint64_t GetAddress() const { return wire::GetWireTlvField(address_); }
    void SetSize(const uint64_t value) { wire::SetWireTlvField(size_, value); }
    uint64_t GetSize() const { return wire::GetWireTlvField(size_); }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kContextAddress), address_);
        visitor.VisitMember(ToTag(DumpTransTag::kContextSize), size_);
    }

private:
    wire::WireTlvField<uint64_t> address_;
    wire::WireTlvField<uint64_t> size_;
};

} // namespace dump
} // namespace aicpu

#endif // AICPU_DUMP_TRANSPORT_BASE_INFO_H_
