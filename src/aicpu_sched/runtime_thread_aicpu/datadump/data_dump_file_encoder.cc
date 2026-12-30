/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "data_dump_file_encoder.hpp"

#include <limits>
#include <utility>

#include "securec.h"
#include "aicpu_sched/aicpu_schedule/common/aicpusd_status.h"
#include "data_dump_file_format.hpp"

namespace cce {
namespace runtime_thread_aicpu {
namespace datadump {
namespace {

template <typename T>
bool AppendStruct(std::vector<uint8_t>& buffer, const T& value)
{
    if (buffer.size() > (std::numeric_limits<size_t>::max() - sizeof(T))) {
        return false;
    }
    const size_t offset = buffer.size();
    buffer.resize(offset + sizeof(T));
    return memcpy_s(buffer.data() + offset, sizeof(T), &value, sizeof(T)) == EOK;
}

bool AppendBytes(std::vector<uint8_t>& buffer, const void* const data, const size_t size)
{
    if ((size == 0U) || (data == nullptr)) {
        return size == 0U;
    }
    if (buffer.size() > (std::numeric_limits<size_t>::max() - size)) {
        return false;
    }
    const size_t offset = buffer.size();
    buffer.resize(offset + size);
    return memcpy_s(buffer.data() + offset, size, data, size) == EOK;
}

bool AppendTlv(std::vector<uint8_t>& buffer, const uint32_t type, const std::vector<uint8_t>& value)
{
    if (value.size() > std::numeric_limits<uint32_t>::max()) {
        return false;
    }
    const file_format::TlvHeader header = {type, static_cast<uint32_t>(value.size())};
    return AppendStruct(buffer, header) && AppendBytes(buffer, value.data(), value.size());
}

bool AppendShapeTlv(
    std::vector<uint8_t>& nested, const file_format::TensorFieldType type, const std::vector<int64_t>& shape)
{
    if (shape.empty()) {
        return true;
    }
    if (shape.size() > (std::numeric_limits<size_t>::max() / sizeof(int64_t))) {
        return false;
    }
    std::vector<uint8_t> value;
    if (!AppendBytes(value, shape.data(), shape.size() * sizeof(int64_t))) {
        return false;
    }
    return AppendTlv(nested, static_cast<uint32_t>(type), value);
}

bool AppendStringTlv(std::vector<uint8_t>& nested, const file_format::TensorFieldType type, const std::string& value)
{
    if (value.empty()) {
        return true;
    }
    std::vector<uint8_t> bytes(value.begin(), value.end());
    return AppendTlv(nested, static_cast<uint32_t>(type), bytes);
}

constexpr size_t MAX_UINT32_FIELD_VALUE = std::numeric_limits<uint32_t>::max();

bool EncodeInputs(
    const std::vector<InputDumpInfo>& inputs, const std::vector<uint64_t>& addresses, const TaskKey& key,
    std::vector<uint8_t>& encoded)
{
    const uint32_t streamId = key.streamId;
    const uint32_t taskId = key.taskId;
    if (inputs.size() != addresses.size()) {
        aicpusd_err(
            "Encode DataDump input descriptors failed because the tensor and address counts differ, "
            "stream_id=%u, task_id=%u, tensor_count=%zu, address_count=%zu.",
            streamId, taskId, inputs.size(), addresses.size());
        return false;
    }
    if (inputs.size() > MAX_UINT32_FIELD_VALUE) {
        aicpusd_err(
            "DataDump input tensor count exceeds the list prefix limit, stream_id=%u, task_id=%u, "
            "tensor_count=%zu, max_count=%zu.",
            streamId, taskId, inputs.size(), MAX_UINT32_FIELD_VALUE);
        return false;
    }
    std::vector<uint8_t> list;
    if (!AppendStruct(list, file_format::ListPrefix{static_cast<uint32_t>(inputs.size())})) {
        aicpusd_err(
            "Append DataDump input list prefix failed, stream_id=%u, task_id=%u, tensor_count=%zu.", streamId, taskId,
            inputs.size());
        return false;
    }
    std::vector<uint8_t> nested;
    for (size_t index = 0U; index < inputs.size(); ++index) {
        const InputDumpInfo& input = inputs[index];
        nested.clear();
        if (!AppendShapeTlv(nested, file_format::TensorFieldType::SHAPE, input.shape)) {
            aicpusd_err(
                "Encode DataDump input shape TLV failed, stream_id=%u, task_id=%u, index=%zu, dim_count=%zu.", streamId,
                taskId, index, input.shape.size());
            return false;
        }
        if (!AppendShapeTlv(nested, file_format::TensorFieldType::ORIGINAL_SHAPE, input.originalShape)) {
            aicpusd_err(
                "Encode DataDump input original shape TLV failed, stream_id=%u, task_id=%u, index=%zu, dim_count=%zu.",
                streamId, taskId, index, input.originalShape.size());
            return false;
        }
        if (nested.size() > MAX_UINT32_FIELD_VALUE) {
            aicpusd_err(
                "DataDump input nested TLVs exceed the descriptor length limit, stream_id=%u, task_id=%u, "
                "index=%zu, size=%zu bytes, max_size=%zu bytes.",
                streamId, taskId, index, nested.size(), MAX_UINT32_FIELD_VALUE);
            return false;
        }
        const file_format::InputDescPrefix prefix = {
            input.dataType,      input.format,      static_cast<int32_t>(input.memory.addressType), addresses[index],
            input.memory.offset, input.memory.size, static_cast<uint32_t>(nested.size()),
        };
        if (!AppendStruct(list, prefix)) {
            aicpusd_err(
                "Append DataDump input descriptor prefix failed, stream_id=%u, task_id=%u, index=%zu.", streamId,
                taskId, index);
            return false;
        }
        if (!AppendBytes(list, nested.data(), nested.size())) {
            aicpusd_err(
                "Append DataDump input nested TLVs failed, stream_id=%u, task_id=%u, index=%zu, size=%zu bytes.",
                streamId, taskId, index, nested.size());
            return false;
        }
    }
    if (!AppendTlv(encoded, static_cast<uint32_t>(file_format::DescriptorType::INPUT), list)) {
        aicpusd_err(
            "Encode DataDump input list TLV failed, stream_id=%u, task_id=%u, tensor_count=%zu, size=%zu bytes.",
            streamId, taskId, inputs.size(), list.size());
        return false;
    }
    return true;
}

bool EncodeOutputs(
    const std::vector<OutputDumpInfo>& outputs, const std::vector<uint64_t>& addresses, const TaskKey& key,
    std::vector<uint8_t>& encoded)
{
    const uint32_t streamId = key.streamId;
    const uint32_t taskId = key.taskId;
    if (outputs.size() != addresses.size()) {
        aicpusd_err(
            "Encode DataDump output descriptors failed because the tensor and address counts differ, "
            "stream_id=%u, task_id=%u, tensor_count=%zu, address_count=%zu.",
            streamId, taskId, outputs.size(), addresses.size());
        return false;
    }
    if (outputs.size() > MAX_UINT32_FIELD_VALUE) {
        aicpusd_err(
            "DataDump output tensor count exceeds the list prefix limit, stream_id=%u, task_id=%u, "
            "tensor_count=%zu, max_count=%zu.",
            streamId, taskId, outputs.size(), MAX_UINT32_FIELD_VALUE);
        return false;
    }
    std::vector<uint8_t> list;
    if (!AppendStruct(list, file_format::ListPrefix{static_cast<uint32_t>(outputs.size())})) {
        aicpusd_err(
            "Append DataDump output list prefix failed, stream_id=%u, task_id=%u, tensor_count=%zu.", streamId, taskId,
            outputs.size());
        return false;
    }
    std::vector<uint8_t> nested;
    for (size_t index = 0U; index < outputs.size(); ++index) {
        const OutputDumpInfo& output = outputs[index];
        nested.clear();
        if (!AppendShapeTlv(nested, file_format::TensorFieldType::SHAPE, output.shape)) {
            aicpusd_err(
                "Encode DataDump output shape TLV failed, stream_id=%u, task_id=%u, index=%zu, dim_count=%zu.",
                streamId, taskId, index, output.shape.size());
            return false;
        }
        if (!AppendShapeTlv(nested, file_format::TensorFieldType::ORIGINAL_SHAPE, output.originalShape)) {
            aicpusd_err(
                "Encode DataDump output original shape TLV failed, stream_id=%u, task_id=%u, index=%zu, dim_count=%zu.",
                streamId, taskId, index, output.originalShape.size());
            return false;
        }
        if (!AppendStringTlv(nested, file_format::TensorFieldType::ORIGINAL_NAME, output.originalName)) {
            aicpusd_err(
                "Encode DataDump output original name TLV failed, stream_id=%u, task_id=%u, index=%zu, "
                "name_size=%zu bytes.",
                streamId, taskId, index, output.originalName.size());
            return false;
        }
        if (nested.size() > MAX_UINT32_FIELD_VALUE) {
            aicpusd_err(
                "DataDump output nested TLVs exceed the descriptor length limit, stream_id=%u, task_id=%u, "
                "index=%zu, size=%zu bytes, max_size=%zu bytes.",
                streamId, taskId, index, nested.size(), MAX_UINT32_FIELD_VALUE);
            return false;
        }
        const file_format::OutputDescPrefix prefix = {
            output.dataType,
            output.format,
            static_cast<int32_t>(output.memory.addressType),
            output.originalIndex,
            output.originalDataType,
            output.originalFormat,
            addresses[index],
            output.memory.offset,
            output.memory.size,
            static_cast<uint32_t>(nested.size()),
        };
        if (!AppendStruct(list, prefix)) {
            aicpusd_err(
                "Append DataDump output descriptor prefix failed, stream_id=%u, task_id=%u, index=%zu.", streamId,
                taskId, index);
            return false;
        }
        if (!AppendBytes(list, nested.data(), nested.size())) {
            aicpusd_err(
                "Append DataDump output nested TLVs failed, stream_id=%u, task_id=%u, index=%zu, size=%zu bytes.",
                streamId, taskId, index, nested.size());
            return false;
        }
    }
    if (!AppendTlv(encoded, static_cast<uint32_t>(file_format::DescriptorType::OUTPUT), list)) {
        aicpusd_err(
            "Encode DataDump output list TLV failed, stream_id=%u, task_id=%u, tensor_count=%zu, size=%zu bytes.",
            streamId, taskId, outputs.size(), list.size());
        return false;
    }
    return true;
}

} // namespace

RuntimeThreadAicpuStatus EncodeDataDumpFileDescriptors(
    const OpDumpInfo& op, const std::vector<uint64_t>& inputAddresses, const std::vector<uint64_t>& outputAddresses,
    DataDumpFileDescriptors& descriptors)
{
    DataDumpFileDescriptors encoded;
    const bool needInput = (op.config != nullptr) && (op.config->dumpMode != DumpMode::OUTPUT);
    const bool needOutput = (op.config != nullptr) && (op.config->dumpMode != DumpMode::INPUT);
    const std::vector<InputDumpInfo> emptyInputs;
    const std::vector<OutputDumpInfo> emptyOutputs;
    const std::vector<uint64_t> emptyAddresses;
    const std::vector<InputDumpInfo>& inputs = needInput ? op.inputList : emptyInputs;
    const std::vector<OutputDumpInfo>& outputs = needOutput ? op.outputList : emptyOutputs;
    const std::vector<uint64_t>& encodedInputAddresses = needInput ? inputAddresses : emptyAddresses;
    const std::vector<uint64_t>& encodedOutputAddresses = needOutput ? outputAddresses : emptyAddresses;
    if (!EncodeInputs(inputs, encodedInputAddresses, op.taskKey, encoded.inputs) ||
        !EncodeOutputs(outputs, encodedOutputAddresses, op.taskKey, encoded.outputs)) {
        return RuntimeThreadAicpuStatus::DATADUMP_TENSOR_INVALID;
    }
    descriptors = std::move(encoded);
    return RuntimeThreadAicpuStatus::OK;
}

} // namespace datadump
} // namespace runtime_thread_aicpu
} // namespace cce
