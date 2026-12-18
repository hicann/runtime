/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef AICPUSD_DUMP_TRANSPORT_PROTO_ADAPTER_H
#define AICPUSD_DUMP_TRANSPORT_PROTO_ADAPTER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "aicpusd_status.h"
#include "dump_transport_info.h"
#include "op_mapping_info.pb.h"

namespace AicpuSchedule {
namespace dump_transport_detail {
constexpr uint64_t kInvalidDumpSwitchAddr = 0U;

inline bool ConvertAddressType(const aicpu::dump::DumpTransAddressType source, aicpu::dump::AddressType& destination)
{
    bool conversionSucceeded = true;
    switch (source) {
        case aicpu::dump::DumpTransAddressType::kTraditional:
            destination = aicpu::dump::TRADITIONAL_ADDR;
            break;
        case aicpu::dump::DumpTransAddressType::kNoTiling:
            destination = aicpu::dump::NOTILING_ADDR;
            break;
        case aicpu::dump::DumpTransAddressType::kRaw:
            destination = aicpu::dump::RAW_ADDR;
            break;
        case aicpu::dump::DumpTransAddressType::kNanoIo:
            destination = aicpu::dump::NANO_IO_ADDR;
            break;
        case aicpu::dump::DumpTransAddressType::kNanoWeight:
            destination = aicpu::dump::NANO_WEIGHT_ADDR;
            break;
        case aicpu::dump::DumpTransAddressType::kNanoWork:
            destination = aicpu::dump::NANO_WORK_ADDR;
            break;
        default:
            conversionSucceeded = false;
            break;
    }
    return conversionSucceeded;
}

inline bool ConvertDumpData(const aicpu::dump::DumpTransDumpData source, aicpu::dump::DumpData& destination)
{
    if (source == aicpu::dump::DumpTransDumpData::kTensor) {
        destination = aicpu::dump::TENSOR_DUMP_DATA;
    } else if (source == aicpu::dump::DumpTransDumpData::kStats) {
        destination = aicpu::dump::STATS_DUMP_DATA;
    } else {
        return false;
    }
    return true;
}

inline bool ConvertTaskType(const aicpu::dump::DumpTransTaskType source, aicpu::dump::Task::TaskType& destination)
{
    bool conversionSucceeded = true;
    switch (source) {
        case aicpu::dump::DumpTransTaskType::kAiCore:
            destination = aicpu::dump::Task::AICORE;
            break;
        case aicpu::dump::DumpTransTaskType::kAiCpu:
            destination = aicpu::dump::Task::AICPU;
            break;
        case aicpu::dump::DumpTransTaskType::kDebug:
            destination = aicpu::dump::Task::DEBUG;
            break;
        case aicpu::dump::DumpTransTaskType::kSdma:
            destination = aicpu::dump::Task::SDMA;
            break;
        case aicpu::dump::DumpTransTaskType::kFftsPlus:
            destination = aicpu::dump::Task::FFTSPLUS;
            break;
        case aicpu::dump::DumpTransTaskType::kDsa:
            destination = aicpu::dump::Task::DSA;
            break;
        default:
            conversionSucceeded = false;
            break;
    }
    return conversionSucceeded;
}

inline bool IsTlvPayload(const uint8_t* const data, const size_t size)
{
    uint32_t magic = 0U;
    return (data != nullptr) && (aicpu::wire::ReadWireUint32(data, size, magic) == aicpu::wire::WireStatus::kOk) &&
           (magic == aicpu::dump::DumpWireSchema::kMagic);
}

// The TLV protocol has two presence classes, mirroring Protobuf exactly:
// 1) implicit presence (proto3 plain scalars / repeated fields): the wire omits values equal to the type
//    default, and protobuf cannot tell "set to default" from "absent" either, so the converted proto is
//    byte-equivalent to the legacy protobuf payload whether the field is copied unconditionally or not;
// 2) explicit presence (single-member oneof in op_mapping_info.proto): the wire carries the field whenever
//    GE set it, default value included, and Has*() reports exactly that. Copying only in that case
//    reproduces xxx_case() == kXxx for model_name/model_id/step_id/iterations_per_loop/loop_cond, including
//    the "provided but empty or zero" case that the legacy protobuf payload could express.

template <typename ProtoTensor>
inline bool CopyTensorInfo(const aicpu::dump::DumpTransTensorInfo& source, ProtoTensor* const destination)
{
    if (destination == nullptr) {
        aicpusd_err("copy tensor info failed, destination is null");
        return false;
    }
    destination->set_data_type(source.GetDataType());
    destination->set_format(source.GetFormat());
    destination->set_address(source.GetAddress());
    destination->set_size(source.GetSize());
    destination->set_offset(source.GetOffset());
    for (const uint64_t dim : source.GetShape()) {
        destination->mutable_shape()->add_dim(dim);
    }
    for (const uint64_t dim : source.GetOriginShape()) {
        destination->mutable_origin_shape()->add_dim(dim);
    }
    const aicpu::dump::DumpTransAddressType sourceAddressType = source.GetAddrType();
    aicpu::dump::AddressType addressType = aicpu::dump::TRADITIONAL_ADDR;
    if (!ConvertAddressType(sourceAddressType, addressType)) {
        aicpusd_err("invalid tensor addr type[%u]", static_cast<uint32_t>(sourceAddressType));
        return false;
    }
    destination->set_addr_type(addressType);
    return true;
}

inline bool CopyModel(const aicpu::dump::DumpTransModelInfo& source, aicpu::dump::OpMappingInfo* const destination)
{
    if (destination == nullptr) {
        aicpusd_err("copy model info failed, destination is null");
        return false;
    }
    destination->set_dump_path(source.GetDumpPath());
    destination->set_flag(source.GetFlag());
    destination->set_dump_step(source.GetDumpStep());
    // dump_switch_addr 在 proto 侧同样是单成员 oneof, 但 TLV 侧是 implicit presence(无 Has*),
    // 且 GE 从不生产该字段; 这里按"0 即不下发"处理, 避免把空地址误判为 kDumpSwitchAddr
    if (source.GetDumpSwitchAddr() != kInvalidDumpSwitchAddr) {
        destination->set_dump_switch_addr(source.GetDumpSwitchAddr());
    }
    if (source.HasModelName()) {
        destination->set_model_name(source.GetModelName());
    }
    if (source.HasModelId()) {
        destination->set_model_id(source.GetModelId());
    }
    if (source.HasStepIdAddr()) {
        destination->set_step_id_addr(source.GetStepIdAddr());
    }
    if (source.HasIterationsPerLoopAddr()) {
        destination->set_iterations_per_loop_addr(source.GetIterationsPerLoopAddr());
    }
    if (source.HasLoopCondAddr()) {
        destination->set_loop_cond_addr(source.GetLoopCondAddr());
    }
    const aicpu::dump::DumpTransDumpData sourceDumpData = source.GetDumpData();
    aicpu::dump::DumpData dumpData = aicpu::dump::TENSOR_DUMP_DATA;
    if (!ConvertDumpData(sourceDumpData, dumpData)) {
        aicpusd_err("invalid model dump data type[%u]", static_cast<uint32_t>(sourceDumpData));
        return false;
    }
    destination->set_dump_data(dumpData);
    return true;
}

inline bool CopyTask(const aicpu::dump::DumpTransTaskInfo& source, aicpu::dump::Task* const destination)
{
    if (destination == nullptr) {
        aicpusd_err("copy task info failed, destination is null");
        return false;
    }
    destination->set_task_id(source.GetTaskId());
    destination->set_stream_id(source.GetStreamId());
    destination->set_context_id(source.GetContextId());
    destination->set_thread_id(source.GetThreadId());
    destination->set_end_graph(source.GetEndGraph());
    destination->mutable_op()->set_op_name(source.GetOpName());
    destination->mutable_op()->set_op_type(source.GetOpType());
    const aicpu::dump::DumpTransTaskType sourceTaskType = source.GetTaskType();
    aicpu::dump::Task::TaskType taskType = aicpu::dump::Task::AICORE;
    if (!ConvertTaskType(sourceTaskType, taskType)) {
        aicpusd_err("invalid task type[%u]", static_cast<uint32_t>(sourceTaskType));
        return false;
    }
    destination->set_tasktype(taskType);
    for (size_t i = 0U; i < source.GetInputCount(); ++i) {
        const aicpu::dump::DumpTransInputInfo* input = nullptr;
        const aicpu::dump::DumpTransStatus inputStatus = source.GetInput(i, input);
        if (inputStatus != aicpu::dump::DumpTransStatus::kOk) {
            aicpusd_err("get task input[%zu] failed, status[%d]", i, static_cast<int32_t>(inputStatus));
            return false;
        }
        if (!CopyTensorInfo(*input, destination->add_input())) {
            aicpusd_err("copy task input[%zu] tensor info failed", i);
            return false;
        }
    }
    for (size_t i = 0U; i < source.GetOutputCount(); ++i) {
        const aicpu::dump::DumpTransOutputInfo* output = nullptr;
        const aicpu::dump::DumpTransStatus outputStatus = source.GetOutput(i, output);
        if (outputStatus != aicpu::dump::DumpTransStatus::kOk) {
            aicpusd_err("get task output[%zu] failed, status[%d]", i, static_cast<int32_t>(outputStatus));
            return false;
        }
        aicpu::dump::Output* const protoOutput = destination->add_output();
        if (!CopyTensorInfo(*output, protoOutput)) {
            aicpusd_err("copy task output[%zu] tensor info failed", i);
            return false;
        }
        protoOutput->set_original_name(output->GetOriginalName());
        protoOutput->set_original_output_index(output->GetOriginalOutputIndex());
        protoOutput->set_original_output_data_type(output->GetOriginalOutputDataType());
        protoOutput->set_original_output_format(output->GetOriginalOutputFormat());
        for (size_t j = 0U; j < output->GetDimRangeCount(); ++j) {
            const aicpu::dump::DumpTransDimRangeInfo* dimRange = nullptr;
            const aicpu::dump::DumpTransStatus dimRangeStatus = output->GetDimRange(j, dimRange);
            if (dimRangeStatus != aicpu::dump::DumpTransStatus::kOk) {
                aicpusd_err(
                    "get task output[%zu] dim range[%zu] failed, status[%d]", i, j,
                    static_cast<int32_t>(dimRangeStatus));
                return false;
            }
            aicpu::dump::DimRange* const protoDimRange = protoOutput->add_dim_range();
            protoDimRange->set_dim_start(dimRange->GetDimStart());
            protoDimRange->set_dim_end(dimRange->GetDimEnd());
        }
    }
    for (size_t i = 0U; i < source.GetWorkspaceCount(); ++i) {
        const aicpu::dump::DumpTransWorkspaceInfo* workspace = nullptr;
        const aicpu::dump::DumpTransStatus workspaceStatus = source.GetWorkspace(i, workspace);
        if (workspaceStatus != aicpu::dump::DumpTransStatus::kOk) {
            aicpusd_err("get task workspace[%zu] failed, status[%d]", i, static_cast<int32_t>(workspaceStatus));
            return false;
        }
        aicpu::dump::Workspace* const protoWorkspace = destination->add_space();
        protoWorkspace->set_data_addr(workspace->GetDataAddr());
        protoWorkspace->set_size(workspace->GetSize());
        const aicpu::dump::DumpTransWorkspaceType type = workspace->GetType();
        if (type != aicpu::dump::DumpTransWorkspaceType::kLog) {
            aicpusd_err("invalid task workspace[%zu] type[%u]", i, static_cast<uint32_t>(type));
            return false;
        }
        protoWorkspace->set_type(aicpu::dump::Workspace::LOG);
    }
    for (size_t i = 0U; i < source.GetBufferCount(); ++i) {
        const aicpu::dump::DumpTransBufferInfo* buffer = nullptr;
        const aicpu::dump::DumpTransStatus bufferStatus = source.GetBuffer(i, buffer);
        if (bufferStatus != aicpu::dump::DumpTransStatus::kOk) {
            aicpusd_err("get task buffer[%zu] failed, status[%d]", i, static_cast<int32_t>(bufferStatus));
            return false;
        }
        aicpu::dump::OpBuffer* const protoBuffer = destination->add_buffer();
        protoBuffer->set_address(buffer->GetAddress());
        protoBuffer->set_size(buffer->GetSize());
        const aicpu::dump::DumpTransBufferType type = buffer->GetType();
        if (type != aicpu::dump::DumpTransBufferType::kL1) {
            aicpusd_err("invalid task buffer[%zu] type[%u]", i, static_cast<uint32_t>(type));
            return false;
        }
        protoBuffer->set_buffer_type(aicpu::dump::L1);
    }
    for (size_t i = 0U; i < source.GetAttrCount(); ++i) {
        const aicpu::dump::DumpTransAttrInfo* attr = nullptr;
        const aicpu::dump::DumpTransStatus attrStatus = source.GetAttr(i, attr);
        if (attrStatus != aicpu::dump::DumpTransStatus::kOk) {
            aicpusd_err("get task attr[%zu] failed, status[%d]", i, static_cast<int32_t>(attrStatus));
            return false;
        }
        aicpu::dump::OpAttr* const protoAttr = destination->add_attr();
        protoAttr->set_name(attr->GetName());
        protoAttr->set_value(attr->GetValue());
    }
    for (size_t i = 0U; i < source.GetContextCount(); ++i) {
        const aicpu::dump::DumpTransContextInfo* context = nullptr;
        const aicpu::dump::DumpTransStatus contextStatus = source.GetContext(i, context);
        if (contextStatus != aicpu::dump::DumpTransStatus::kOk) {
            aicpusd_err("get task context[%zu] failed, status[%d]", i, static_cast<int32_t>(contextStatus));
            return false;
        }
        aicpu::dump::Context* const protoContext = destination->add_context();
        protoContext->set_context_id(context->GetContextId());
        protoContext->set_thread_id(context->GetThreadId());
        for (size_t j = 0U; j < context->GetInputCount(); ++j) {
            const aicpu::dump::DumpTransAddrSizeInfo* address = nullptr;
            const aicpu::dump::DumpTransStatus addressStatus = context->GetInput(j, address);
            if (addressStatus != aicpu::dump::DumpTransStatus::kOk) {
                aicpusd_err(
                    "get task context[%zu] input[%zu] failed, status[%d]", i, j, static_cast<int32_t>(addressStatus));
                return false;
            }
            aicpu::dump::RealAddressAndSize* const protoAddress = protoContext->add_input();
            protoAddress->set_address(address->GetAddress());
            protoAddress->set_size(address->GetSize());
        }
        for (size_t j = 0U; j < context->GetOutputCount(); ++j) {
            const aicpu::dump::DumpTransAddrSizeInfo* address = nullptr;
            const aicpu::dump::DumpTransStatus addressStatus = context->GetOutput(j, address);
            if (addressStatus != aicpu::dump::DumpTransStatus::kOk) {
                aicpusd_err(
                    "get task context[%zu] output[%zu] failed, status[%d]", i, j, static_cast<int32_t>(addressStatus));
                return false;
            }
            aicpu::dump::RealAddressAndSize* const protoAddress = protoContext->add_output();
            protoAddress->set_address(address->GetAddress());
            protoAddress->set_size(address->GetSize());
        }
    }
    return true;
}

inline bool DecodeTlvPayload(const uint8_t* const data, const size_t size, aicpu::dump::OpMappingInfo* const output)
{
    if ((data == nullptr) || (output == nullptr)) {
        aicpusd_err(
            "decode tlv payload failed, data is null[%d], output is null[%d], size[%zu]", data == nullptr,
            output == nullptr, size);
        return false;
    }
    aicpu::dump::DumpTransportInfo transportInfo;
    const aicpu::dump::DumpTransStatus deserializeStatus = transportInfo.Deserialize(data, size);
    if (deserializeStatus != aicpu::dump::DumpTransStatus::kOk) {
        aicpusd_err(
            "deserialize tlv payload failed, status[%d], size[%zu]", static_cast<int32_t>(deserializeStatus), size);
        return false;
    }
    aicpu::dump::OpMappingInfo converted;
    if (!CopyModel(transportInfo.GetModel(), &converted)) {
        aicpusd_err("decode tlv payload failed, copy model info failed, size[%zu]", size);
        return false;
    }
    const size_t taskCount = transportInfo.GetTaskCount();
    for (size_t i = 0U; i < taskCount; ++i) {
        const aicpu::dump::DumpTransTaskInfo* task = nullptr;
        const aicpu::dump::DumpTransStatus taskStatus = transportInfo.GetTask(i, task);
        if (taskStatus != aicpu::dump::DumpTransStatus::kOk) {
            aicpusd_err("get tlv task[%zu/%zu] failed, status[%d]", i, taskCount, static_cast<int32_t>(taskStatus));
            return false;
        }
        if (!CopyTask(*task, converted.add_task())) {
            aicpusd_err("decode tlv payload failed, copy task[%zu/%zu] failed", i, taskCount);
            return false;
        }
    }
    output->Swap(&converted);
    return true;
}

} // namespace dump_transport_detail
} // namespace AicpuSchedule

#endif // AICPUSD_DUMP_TRANSPORT_PROTO_ADAPTER_H
