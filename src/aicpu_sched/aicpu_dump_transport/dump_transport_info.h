/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// OM2 dump 载荷的组合记录与 DumpWire v1 顶层 MODEL/TASK 编解码。
#ifndef AICPU_DUMP_TRANSPORT_INFO_H_
#define AICPU_DUMP_TRANSPORT_INFO_H_

#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "dump_transport_base_info.h"

namespace aicpu {
namespace dump {
constexpr uint32_t kModelRecordCount = 1U;

class DumpTransOutputInfo : public DumpTransTensorInfo {
public:
    void SetOriginalName(const std::string& value) { wire::SetWireTlvField(originalName_, value); }
    const std::string& GetOriginalName() const { return wire::GetWireTlvField(originalName_); }
    void SetOriginalOutputIndex(const int32_t value) { wire::SetWireTlvField(originalOutputIndex_, value); }
    int32_t GetOriginalOutputIndex() const { return wire::GetWireTlvField(originalOutputIndex_); }
    void SetOriginalOutputDataType(const int32_t value) { wire::SetWireTlvField(originalOutputDataType_, value); }
    int32_t GetOriginalOutputDataType() const { return wire::GetWireTlvField(originalOutputDataType_); }
    void SetOriginalOutputFormat(const int32_t value) { wire::SetWireTlvField(originalOutputFormat_, value); }
    int32_t GetOriginalOutputFormat() const { return wire::GetWireTlvField(originalOutputFormat_); }
    void AddDimRange(DumpTransDimRangeInfo value) { dimRanges_.push_back(std::move(value)); }
    size_t GetDimRangeCount() const { return wire::GetWireTlvItemCount(dimRanges_); }
    DumpTransStatus GetDimRange(const size_t index, const DumpTransDimRangeInfo*& value) const
    {
        return wire::GetWireTlvItem(dimRanges_, index, value);
    }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        VisitOutputTensorFields(visitor);
        visitor.VisitMember(ToTag(DumpTransTag::kOriginalName), originalName_);
        visitor.VisitMember(ToTag(DumpTransTag::kOriginalOutputIndex), originalOutputIndex_);
        visitor.VisitMember(ToTag(DumpTransTag::kOriginalOutputDataType), originalOutputDataType_);
        visitor.VisitMember(ToTag(DumpTransTag::kOriginalOutputFormat), originalOutputFormat_);
        VisitOutputTensorTailFields(visitor);
        visitor.VisitMember(ToTag(DumpTransTag::kDimRange), dimRanges_);
    }

private:
    wire::WireTlvField<std::string> originalName_;
    wire::WireTlvField<int32_t> originalOutputIndex_;
    wire::WireTlvField<int32_t> originalOutputDataType_;
    wire::WireTlvField<int32_t> originalOutputFormat_;
    std::vector<DumpTransDimRangeInfo> dimRanges_;
};

class DumpTransContextInfo {
public:
    void SetContextId(const uint32_t value) { wire::SetWireTlvField(contextId_, value); }
    uint32_t GetContextId() const { return wire::GetWireTlvField(contextId_); }
    void SetThreadId(const uint32_t value) { wire::SetWireTlvField(threadId_, value); }
    uint32_t GetThreadId() const { return wire::GetWireTlvField(threadId_); }
    void AddInput(DumpTransAddrSizeInfo value) { inputs_.push_back(std::move(value)); }
    size_t GetInputCount() const { return wire::GetWireTlvItemCount(inputs_); }
    DumpTransStatus GetInput(const size_t index, const DumpTransAddrSizeInfo*& value) const
    {
        return wire::GetWireTlvItem(inputs_, index, value);
    }
    void AddOutput(DumpTransAddrSizeInfo value) { outputs_.push_back(std::move(value)); }
    size_t GetOutputCount() const { return wire::GetWireTlvItemCount(outputs_); }
    DumpTransStatus GetOutput(const size_t index, const DumpTransAddrSizeInfo*& value) const
    {
        return wire::GetWireTlvItem(outputs_, index, value);
    }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kContextId), contextId_);
        visitor.VisitMember(ToTag(DumpTransTag::kThreadId), threadId_);
        visitor.VisitMember(ToTag(DumpTransTag::kContextInput), inputs_);
        visitor.VisitMember(ToTag(DumpTransTag::kContextOutput), outputs_);
    }

private:
    wire::WireTlvField<uint32_t> contextId_;
    wire::WireTlvField<uint32_t> threadId_;
    std::vector<DumpTransAddrSizeInfo> inputs_;
    std::vector<DumpTransAddrSizeInfo> outputs_;
};

class DumpTransTaskInfo {
public:
    void SetTaskId(const uint32_t value) { wire::SetWireTlvField(taskId_, value); }
    uint32_t GetTaskId() const { return wire::GetWireTlvField(taskId_); }
    void SetStreamId(const uint32_t value) { wire::SetWireTlvField(streamId_, value); }
    uint32_t GetStreamId() const { return wire::GetWireTlvField(streamId_); }
    void SetOpName(const std::string& value) { wire::SetWireTlvField(opName_, value); }
    const std::string& GetOpName() const { return wire::GetWireTlvField(opName_); }
    void SetOpType(const std::string& value) { wire::SetWireTlvField(opType_, value); }
    const std::string& GetOpType() const { return wire::GetWireTlvField(opType_); }
    void SetEndGraph(const bool value) { wire::SetWireTlvField(endGraph_, value); }
    bool GetEndGraph() const { return wire::GetWireTlvField(endGraph_); }
    void SetTaskType(const DumpTransTaskType value) { wire::SetWireTlvField(taskType_, value); }
    DumpTransTaskType GetTaskType() const { return wire::GetWireTlvField(taskType_); }
    void SetContextId(const uint32_t value) { wire::SetWireTlvField(contextId_, value); }
    uint32_t GetContextId() const { return wire::GetWireTlvField(contextId_); }
    void SetThreadId(const uint32_t value) { wire::SetWireTlvField(threadId_, value); }
    uint32_t GetThreadId() const { return wire::GetWireTlvField(threadId_); }

    void AddInput(DumpTransInputInfo value) { inputs_.push_back(std::move(value)); }
    size_t GetInputCount() const { return wire::GetWireTlvItemCount(inputs_); }
    DumpTransStatus GetInput(const size_t index, const DumpTransInputInfo*& value) const
    {
        return wire::GetWireTlvItem(inputs_, index, value);
    }
    void AddOutput(DumpTransOutputInfo value) { outputs_.push_back(std::move(value)); }
    size_t GetOutputCount() const { return wire::GetWireTlvItemCount(outputs_); }
    DumpTransStatus GetOutput(const size_t index, const DumpTransOutputInfo*& value) const
    {
        return wire::GetWireTlvItem(outputs_, index, value);
    }
    void AddWorkspace(DumpTransWorkspaceInfo value) { workspaces_.push_back(std::move(value)); }
    size_t GetWorkspaceCount() const { return wire::GetWireTlvItemCount(workspaces_); }
    DumpTransStatus GetWorkspace(const size_t index, const DumpTransWorkspaceInfo*& value) const
    {
        return wire::GetWireTlvItem(workspaces_, index, value);
    }
    void AddBuffer(DumpTransBufferInfo value) { buffers_.push_back(std::move(value)); }
    size_t GetBufferCount() const { return wire::GetWireTlvItemCount(buffers_); }
    DumpTransStatus GetBuffer(const size_t index, const DumpTransBufferInfo*& value) const
    {
        return wire::GetWireTlvItem(buffers_, index, value);
    }
    void AddAttr(DumpTransAttrInfo value) { attrs_.push_back(std::move(value)); }
    size_t GetAttrCount() const { return wire::GetWireTlvItemCount(attrs_); }
    DumpTransStatus GetAttr(const size_t index, const DumpTransAttrInfo*& value) const
    {
        return wire::GetWireTlvItem(attrs_, index, value);
    }
    void AddContext(DumpTransContextInfo value) { contexts_.push_back(std::move(value)); }
    size_t GetContextCount() const { return wire::GetWireTlvItemCount(contexts_); }
    DumpTransStatus GetContext(const size_t index, const DumpTransContextInfo*& value) const
    {
        return wire::GetWireTlvItem(contexts_, index, value);
    }

    template <typename Visitor>
    void VisitFields(Visitor& visitor)
    {
        visitor.VisitMember(ToTag(DumpTransTag::kTaskId), taskId_);
        visitor.VisitMember(ToTag(DumpTransTag::kStreamId), streamId_);
        visitor.VisitMember(ToTag(DumpTransTag::kOpName), opName_);
        visitor.VisitMember(ToTag(DumpTransTag::kOpType), opType_);
        visitor.VisitMember(ToTag(DumpTransTag::kEndGraph), endGraph_);
        visitor.VisitMember(ToTag(DumpTransTag::kTaskType), taskType_);
        visitor.VisitMember(ToTag(DumpTransTag::kTaskContextId), contextId_);
        visitor.VisitMember(ToTag(DumpTransTag::kTaskThreadId), threadId_);
        visitor.VisitMember(ToTag(DumpTransTag::kInput), inputs_);
        visitor.VisitMember(ToTag(DumpTransTag::kOutput), outputs_);
        visitor.VisitMember(ToTag(DumpTransTag::kWorkspace), workspaces_);
        visitor.VisitMember(ToTag(DumpTransTag::kBuffer), buffers_);
        visitor.VisitMember(ToTag(DumpTransTag::kAttr), attrs_);
        visitor.VisitMember(ToTag(DumpTransTag::kContext), contexts_);
    }

private:
    wire::WireTlvField<uint32_t> taskId_;
    wire::WireTlvField<uint32_t> streamId_;
    wire::WireTlvField<std::string> opName_;
    wire::WireTlvField<std::string> opType_;
    wire::WireTlvField<bool> endGraph_;
    wire::WireTlvField<DumpTransTaskType> taskType_;
    wire::WireTlvField<uint32_t> contextId_;
    wire::WireTlvField<uint32_t> threadId_;
    std::vector<DumpTransInputInfo> inputs_;
    std::vector<DumpTransOutputInfo> outputs_;
    std::vector<DumpTransWorkspaceInfo> workspaces_;
    std::vector<DumpTransBufferInfo> buffers_;
    std::vector<DumpTransAttrInfo> attrs_;
    std::vector<DumpTransContextInfo> contexts_;
};

class DumpTransportInfo {
public:
    uint16_t GetVersion() const { return DumpWireSchema::kVersion; }
    void SetModel(DumpTransModelInfo value) { model_ = std::move(value); }
    const DumpTransModelInfo& GetModel() const { return model_; }
    void AddTask(DumpTransTaskInfo value) { tasks_.push_back(std::move(value)); }
    size_t GetTaskCount() const { return tasks_.size(); }
    DumpTransStatus GetTask(const size_t index, const DumpTransTaskInfo*& task) const
    {
        if (index >= tasks_.size()) {
            return DumpTransStatus::kInvalidParam;
        }
        task = &tasks_[index];
        return DumpTransStatus::kOk;
    }
    void Clear()
    {
        model_ = DumpTransModelInfo{};
        tasks_.clear();
    }

    // 顶层写入顺序：公共头（total_size 占位）→ MODEL → TASK*N → 回填 total_size
    DumpTransStatus Serialize(std::vector<uint8_t>& buffer)
    {
        constexpr size_t maxTaskCount =
            static_cast<size_t>(std::numeric_limits<uint32_t>::max()) - static_cast<size_t>(kModelRecordCount);
        if (tasks_.size() > maxTaskCount) {
            return DumpTransStatus::kLengthOverflow;
        }
        try {
            wire::WireTlvEncoder encoder;
            const uint32_t taskCount = static_cast<uint32_t>(tasks_.size());
            const uint32_t recordCount = taskCount + kModelRecordCount;
            wire::WriteCommonHeader<DumpWireSchema>(encoder, recordCount);
            encoder.WriteRecord(ToTag(DumpTransTag::kModel), model_);
            encoder.VisitMember(ToTag(DumpTransTag::kTask), tasks_);
            if (encoder.GetStatus() != DumpTransStatus::kOk) {
                return encoder.GetStatus();
            }
            encoder.FillTotalSize();
            if (encoder.GetStatus() != DumpTransStatus::kOk) {
                return encoder.GetStatus();
            }
            std::vector<uint8_t> encoded = encoder.TakeBytes();
            buffer.swap(encoded);
            return DumpTransStatus::kOk;
        } catch (const std::bad_alloc&) {
            return DumpTransStatus::kNoMemory;
        } catch (const std::length_error&) {
            return DumpTransStatus::kLengthOverflow;
        }
    }

    DumpTransStatus Deserialize(const uint8_t* const data, const size_t size)
    {
        try {
            DumpTransportInfo parsed;
            uint32_t count = 0U;
            bool hasModel = false;
            const DumpTransStatus status = wire::DecodeWireTlvRecords<DumpWireSchema>(
                data, size, [&parsed, &count, &hasModel](const uint16_t tag, const wire::WireByteView& payload) {
                    if (count == std::numeric_limits<uint32_t>::max()) {
                        return DumpTransStatus::kLengthOverflow;
                    }
                    ++count;
                    if (tag == ToTag(DumpTransTag::kModel)) {
                        if (hasModel) {
                            return DumpTransStatus::kInvalidFormat;
                        }
                        hasModel = true;
                        return wire::WireTlvDecodeRecord<DumpWireSchema>(payload, parsed.model_);
                    }
                    if (tag == ToTag(DumpTransTag::kTask)) {
                        DumpTransTaskInfo task;
                        const DumpTransStatus taskStatus = wire::WireTlvDecodeRecord<DumpWireSchema>(payload, task);
                        if (taskStatus == DumpTransStatus::kOk) {
                            parsed.AddTask(std::move(task));
                        }
                        return taskStatus;
                    }
                    // 已知子级标签漏到顶层 = 层次非法；未知标签跳过（前向兼容）
                    if (DumpWireSchema::IsKnownTag(tag)) {
                        return DumpTransStatus::kInvalidFormat;
                    }
                    return DumpTransStatus::kOk;
                });
            if (status != DumpTransStatus::kOk) {
                return status;
            }
            const wire::WireByteView document(data, size);
            if (!hasModel || (count != wire::GetRecordCountFromHeader(document))) {
                return DumpTransStatus::kInvalidFormat;
            }
            std::swap(model_, parsed.model_);
            tasks_.swap(parsed.tasks_);
            return DumpTransStatus::kOk;
        } catch (const std::bad_alloc&) {
            return DumpTransStatus::kNoMemory;
        } catch (const std::length_error&) {
            return DumpTransStatus::kLengthOverflow;
        }
    }

private:
    DumpTransModelInfo model_;
    std::vector<DumpTransTaskInfo> tasks_;
};
} // namespace dump
} // namespace aicpu
#endif // AICPU_DUMP_TRANSPORT_INFO_H_
