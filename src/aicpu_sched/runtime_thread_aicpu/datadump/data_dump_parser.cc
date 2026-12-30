/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "data_dump_parser.hpp"

#include <limits>
#include <memory>
#include <new>
#include <utility>

#include "aicpu_sched/aicpu_dump_transport/dump_transport_info.h"
#include "aicpu_sched/aicpu_schedule/common/aicpusd_status.h"
#include "data_dump_step.hpp"

namespace cce {
namespace runtime_thread_aicpu {
namespace datadump {
namespace {

constexpr uint32_t LOAD_FLAG = 1U;
constexpr uint32_t UNLOAD_FLAG = 0U;
constexpr char OP_DEBUG_NAME[] = "Node_OpDebug";
constexpr char OP_DEBUG_TYPE[] = "Opdebug";

RuntimeThreadAicpuStatus Fail(
    std::string& errorDetail, const char* const detail,
    const RuntimeThreadAicpuStatus status = RuntimeThreadAicpuStatus::DATADUMP_PARSE_FAILED)
{
    errorDetail = detail;
    return status;
}

RuntimeThreadAicpuStatus MapWireStatus(const aicpu::dump::DumpTransStatus status, std::string& errorDetail)
{
    switch (status) {
        case aicpu::dump::DumpTransStatus::kOk:
            return RuntimeThreadAicpuStatus::OK;
        case aicpu::dump::DumpTransStatus::kInvalidParam:
            return Fail(errorDetail, "invalid DumpWire input buffer", RuntimeThreadAicpuStatus::INVALID_PARAM);
        case aicpu::dump::DumpTransStatus::kUnsupportedVersion:
            return Fail(errorDetail, "unsupported DumpWire version", RuntimeThreadAicpuStatus::NOT_SUPPORTED);
        case aicpu::dump::DumpTransStatus::kNoMemory:
            return Fail(
                errorDetail, "memory allocation failed while decoding DumpWire", RuntimeThreadAicpuStatus::NO_MEMORY);
        case aicpu::dump::DumpTransStatus::kInvalidFormat:
        case aicpu::dump::DumpTransStatus::kLengthOverflow:
        default:
            return Fail(errorDetail, "malformed DumpWire payload");
    }
}

int64_t Uint64BitsToInt64(const uint64_t value)
{
    if (value <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return static_cast<int64_t>(value);
    }
    return -static_cast<int64_t>(~value) - 1;
}

void CopyShape(const std::vector<uint64_t>& source, std::vector<int64_t>& target)
{
    target.reserve(source.size());
    for (const uint64_t dimension : source) {
        target.emplace_back(Uint64BitsToInt64(dimension));
    }
}

RuntimeThreadAicpuStatus SetMemoryRegion(
    const aicpu::dump::DumpTransTensorInfo& source, MemoryRegion& target, std::string& errorDetail)
{
    switch (source.GetAddrType()) {
        case aicpu::dump::DumpTransAddressType::kTraditional:
            target.addressType = AddressType::TRADITIONAL_ADDR;
            break;
        case aicpu::dump::DumpTransAddressType::kRaw:
            target.addressType = AddressType::RAW_ADDR;
            break;
        default:
            return Fail(
                errorDetail, "arch5162 supports only raw and traditional tensor addresses",
                RuntimeThreadAicpuStatus::NOT_SUPPORTED);
    }
    target.address = source.GetAddress();
    target.offset = source.GetOffset();
    target.size = source.GetSize();
    return RuntimeThreadAicpuStatus::OK;
}

RuntimeThreadAicpuStatus ParseInputs(
    const aicpu::dump::DumpTransTaskInfo& task, OpDumpInfo& op, std::string& errorDetail)
{
    op.inputList.reserve(task.GetInputCount());
    for (size_t index = 0U; index < task.GetInputCount(); ++index) {
        const aicpu::dump::DumpTransInputInfo* source = nullptr;
        if (task.GetInput(index, source) != aicpu::dump::DumpTransStatus::kOk || source == nullptr) {
            return Fail(errorDetail, "failed to read DumpWire input descriptor");
        }
        InputDumpInfo input;
        input.dataType = source->GetDataType();
        input.format = source->GetFormat();
        RuntimeThreadAicpuStatus status = SetMemoryRegion(*source, input.memory, errorDetail);
        if (status != RuntimeThreadAicpuStatus::OK) {
            return status;
        }
        CopyShape(source->GetShape(), input.shape);
        CopyShape(source->GetOriginShape(), input.originalShape);
        op.inputList.emplace_back(std::move(input));
    }
    return RuntimeThreadAicpuStatus::OK;
}

RuntimeThreadAicpuStatus ParseOutputs(
    const aicpu::dump::DumpTransTaskInfo& task, OpDumpInfo& op, std::string& errorDetail)
{
    op.outputList.reserve(task.GetOutputCount());
    for (size_t index = 0U; index < task.GetOutputCount(); ++index) {
        const aicpu::dump::DumpTransOutputInfo* source = nullptr;
        if (task.GetOutput(index, source) != aicpu::dump::DumpTransStatus::kOk || source == nullptr) {
            return Fail(errorDetail, "failed to read DumpWire output descriptor");
        }
        OutputDumpInfo output;
        output.dataType = source->GetDataType();
        output.format = source->GetFormat();
        output.originalIndex = source->GetOriginalOutputIndex();
        output.originalDataType = source->GetOriginalOutputDataType();
        output.originalFormat = source->GetOriginalOutputFormat();
        output.originalName = source->GetOriginalName();
        RuntimeThreadAicpuStatus status = SetMemoryRegion(*source, output.memory, errorDetail);
        if (status != RuntimeThreadAicpuStatus::OK) {
            return status;
        }
        CopyShape(source->GetShape(), output.shape);
        CopyShape(source->GetOriginShape(), output.originalShape);
        op.outputList.emplace_back(std::move(output));
    }
    return RuntimeThreadAicpuStatus::OK;
}

RuntimeThreadAicpuStatus ParseWorkspaces(
    const aicpu::dump::DumpTransTaskInfo& task, OpDumpInfo& op, std::string& errorDetail)
{
    op.workspaces.reserve(task.GetWorkspaceCount());
    for (size_t index = 0U; index < task.GetWorkspaceCount(); ++index) {
        const aicpu::dump::DumpTransWorkspaceInfo* source = nullptr;
        if (task.GetWorkspace(index, source) != aicpu::dump::DumpTransStatus::kOk || source == nullptr) {
            return Fail(errorDetail, "failed to read DumpWire workspace descriptor");
        }
        WorkspaceDumpInfo workspace;
        workspace.type = WorkspaceType::LOG;
        workspace.dataAddress = source->GetDataAddr();
        workspace.size = source->GetSize();
        op.workspaces.emplace_back(workspace);
    }
    return RuntimeThreadAicpuStatus::OK;
}

RuntimeThreadAicpuStatus ParseBuffers(
    const aicpu::dump::DumpTransTaskInfo& task, OpDumpInfo& op, std::string& errorDetail)
{
    op.buffers.reserve(task.GetBufferCount());
    for (size_t index = 0U; index < task.GetBufferCount(); ++index) {
        const aicpu::dump::DumpTransBufferInfo* source = nullptr;
        if (task.GetBuffer(index, source) != aicpu::dump::DumpTransStatus::kOk || source == nullptr) {
            return Fail(errorDetail, "failed to read DumpWire buffer descriptor");
        }
        OpBufferInfo buffer;
        buffer.type = BufferType::L1;
        buffer.address = source->GetAddress();
        buffer.size = source->GetSize();
        op.buffers.emplace_back(buffer);
    }
    return RuntimeThreadAicpuStatus::OK;
}

RuntimeThreadAicpuStatus ParseTask(
    const aicpu::dump::DumpTransTaskInfo& task, const ModelDumpConfigPtr& config, OpDumpInfoPtr& op,
    std::string& errorDetail)
{
    if ((task.GetStreamId() > std::numeric_limits<uint16_t>::max()) ||
        (task.GetTaskId() > std::numeric_limits<uint16_t>::max())) {
        return Fail(errorDetail, "DumpWire stream ID or task ID exceeds callback-report width");
    }
    if (task.GetTaskType() != aicpu::dump::DumpTransTaskType::kAiCore || task.GetEndGraph()) {
        return Fail(
            errorDetail, "arch5162 supports only ordinary AI Core dump tasks", RuntimeThreadAicpuStatus::NOT_SUPPORTED);
    }
    if ((task.GetOpName() == OP_DEBUG_NAME) || (task.GetOpType() == OP_DEBUG_TYPE)) {
        return Fail(
            errorDetail, "arch5162 does not support OpDebug dump tasks", RuntimeThreadAicpuStatus::NOT_SUPPORTED);
    }
    if (task.GetOpName().empty() || task.GetOpType().empty()) {
        return Fail(errorDetail, "DumpWire task is missing its op name or op type");
    }

    op = std::make_shared<OpDumpInfo>();
    op->taskKey.streamId = static_cast<uint16_t>(task.GetStreamId());
    op->taskKey.taskId = static_cast<uint16_t>(task.GetTaskId());
    op->config = config;
    op->taskType = DataDumpTaskType::AICORE;
    op->opName = task.GetOpName();
    op->opType = task.GetOpType();
    RuntimeThreadAicpuStatus status = ParseInputs(task, *op, errorDetail);
    if (status == RuntimeThreadAicpuStatus::OK) {
        status = ParseOutputs(task, *op, errorDetail);
    }
    if (status == RuntimeThreadAicpuStatus::OK) {
        status = ParseWorkspaces(task, *op, errorDetail);
    }
    if (status == RuntimeThreadAicpuStatus::OK) {
        status = ParseBuffers(task, *op, errorDetail);
    }
    return status;
}

RuntimeThreadAicpuStatus BuildLoadCommand(
    const aicpu::dump::DumpTransportInfo& transport, ParsedDumpCommand& command, std::string& errorDetail)
{
    const aicpu::dump::DumpTransModelInfo& source = transport.GetModel();
    if (!source.HasModelId() || !source.HasModelName() || source.GetModelName().empty() ||
        source.GetDumpPath().empty()) {
        return Fail(errorDetail, "DumpWire load is missing its model ID, model name, or dump path");
    }

    std::shared_ptr<ModelDumpConfig> config = std::make_shared<ModelDumpConfig>();
    config->modelId = source.GetModelId();
    config->hasModelId = source.HasModelId();
    config->modelName = source.GetModelName();
    config->hasModelName = source.HasModelName();
    config->dumpPath = source.GetDumpPath();
    config->stepIdAddress = source.GetStepIdAddr();
    config->hasStepIdAddress = source.HasStepIdAddr();
    config->iterationsPerLoopAddress = source.GetIterationsPerLoopAddr();
    config->hasIterationsPerLoopAddress = source.HasIterationsPerLoopAddr();
    config->loopCondAddress = source.GetLoopCondAddr();
    config->hasLoopCondAddress = source.HasLoopCondAddr();
    config->dumpMode = DumpMode::ALL;
    if (!ParseDumpStep(source.GetDumpStep(), config->dumpStep)) {
        return Fail(errorDetail, "DumpWire contains an invalid dump_step expression");
    }
    if (!config->dumpStep.Empty() && (!config->hasStepIdAddress || config->stepIdAddress == 0U)) {
        return Fail(errorDetail, "DumpWire dump_step requires a nonzero step_id_addr");
    }
    switch (source.GetDumpData()) {
        case aicpu::dump::DumpTransDumpData::kTensor:
            config->dumpOutputType = DumpOutputType::TENSOR;
            break;
        case aicpu::dump::DumpTransDumpData::kStats:
            config->dumpOutputType = DumpOutputType::STATS;
            break;
        default:
            return Fail(errorDetail, "DumpWire contains an invalid dump data type");
    }

    ModelDumpInfoPtr model = std::make_shared<ModelDumpInfo>();
    model->config = config;
    for (size_t index = 0U; index < transport.GetTaskCount(); ++index) {
        const aicpu::dump::DumpTransTaskInfo* task = nullptr;
        if (transport.GetTask(index, task) != aicpu::dump::DumpTransStatus::kOk || task == nullptr) {
            return Fail(errorDetail, "failed to read DumpWire task descriptor");
        }
        OpDumpInfoPtr op;
        const RuntimeThreadAicpuStatus status = ParseTask(*task, config, op, errorDetail);
        if (status != RuntimeThreadAicpuStatus::OK) {
            return status;
        }
        const auto previous = model->ops.find(op->taskKey);
        if (previous != model->ops.end()) {
            aicpusd_warn(
                "Duplicate DumpWire task key in one model; the later op wins, model_id=%u, stream_id=%u, task_id=%u.",
                config->modelId, static_cast<uint32_t>(op->taskKey.streamId),
                static_cast<uint32_t>(op->taskKey.taskId));
        }
        model->ops[op->taskKey] = std::move(op);
    }
    command.action = DumpInfoAction::LOAD;
    command.modelId = config->modelId;
    command.model = std::move(model);
    return RuntimeThreadAicpuStatus::OK;
}

RuntimeThreadAicpuStatus ParseDumpWire(
    const void* const dumpInfo, const uint32_t length, ParsedDumpCommand& command, std::string& errorDetail)
{
    if ((dumpInfo == nullptr) || (length < sizeof(uint32_t))) {
        return Fail(
            errorDetail, "DumpWire buffer is null or shorter than its magic", RuntimeThreadAicpuStatus::INVALID_PARAM);
    }
    const auto* const bytes = static_cast<const uint8_t*>(dumpInfo);
    uint32_t magic = 0U;
    if (aicpu::wire::ReadWireUint32(bytes, length, magic) != aicpu::wire::WireStatus::kOk) {
        return Fail(errorDetail, "failed to read DumpWire magic", RuntimeThreadAicpuStatus::INVALID_PARAM);
    }
    if (magic != aicpu::dump::DumpWireSchema::kMagic) {
        return Fail(errorDetail, "unsupported DataDump payload magic", RuntimeThreadAicpuStatus::NOT_SUPPORTED);
    }

    aicpu::dump::DumpTransportInfo transport;
    const RuntimeThreadAicpuStatus decodeStatus = MapWireStatus(transport.Deserialize(bytes, length), errorDetail);
    if (decodeStatus != RuntimeThreadAicpuStatus::OK) {
        return decodeStatus;
    }
    const aicpu::dump::DumpTransModelInfo& model = transport.GetModel();
    if (!model.HasModelId()) {
        return Fail(errorDetail, "DumpWire model ID is absent");
    }
    if (model.GetFlag() == UNLOAD_FLAG) {
        command.action = DumpInfoAction::UNLOAD;
        command.modelId = model.GetModelId();
        command.model.reset();
        return RuntimeThreadAicpuStatus::OK;
    }
    if (model.GetFlag() != LOAD_FLAG) {
        return Fail(errorDetail, "DumpWire contains an invalid load flag");
    }
    return BuildLoadCommand(transport, command, errorDetail);
}

} // namespace

RuntimeThreadAicpuStatus DataDumpParser::Parse(
    const void* const dumpInfo, const uint32_t length, ParsedDumpCommand& command, std::string& errorDetail) const
{
    command = ParsedDumpCommand();
    errorDetail.clear();
    try {
        return ParseDumpWire(dumpInfo, length, command, errorDetail);
    } catch (const std::bad_alloc&) {
        command = ParsedDumpCommand();
        return Fail(
            errorDetail, "memory allocation failed while parsing DumpWire", RuntimeThreadAicpuStatus::NO_MEMORY);
    } catch (...) {
        command = ParsedDumpCommand();
        return Fail(
            errorDetail, "unexpected exception while parsing DumpWire", RuntimeThreadAicpuStatus::INTERNAL_ERROR);
    }
}

} // namespace datadump
} // namespace runtime_thread_aicpu
} // namespace cce
