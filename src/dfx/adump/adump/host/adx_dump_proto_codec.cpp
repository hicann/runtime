/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "adx_dump_proto_codec.h"
#include <chrono>
#include "dump_datatype.h"

namespace Adx {
namespace {
// 老流程 DumpData.version 同值（dump_task.cpp / dump_stream_info.cpp 先例）。
constexpr char DUMP_FILE_VERSION[] = "2.0";

// dump_time 单位对齐老链路：异常链/流链先例（SysUtils::GetTimestamp）为微秒，
// 毫秒会让文件头时间字段与同类产物差三个数量级（下游按时间排序/对账会错位）。
uint64_t NowMicrosecond()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
}
} // namespace

// 注意 dataType 空间：proto 里是 OutputDataType（aicpu 填时已从 GeDataType 转过），本函数
// 只取拷贝所需的地址/尺寸/类型标记——dataType/format 不参与拷贝与判向，直接透传不回转。
TensorInfo ProtoInputToTensorInfo(const toolkit::dump::OpInput& in)
{
    TensorInfo t{};
    t.type = TensorType::INPUT;
    t.tensorSize = static_cast<size_t>(in.size());
    t.tensorAddr = reinterpret_cast<int64_t*>(static_cast<uintptr_t>(in.address()));
    t.addrType = AddressType::TRADITIONAL; // proto 无 addr_type 字段（aicpu 已在条目语义里消化），拷贝不判此字段
    t.argsOffSet = static_cast<uint32_t>(in.offset());
    for (const auto dim : in.shape().dim()) {
        t.shape.push_back(static_cast<int64_t>(dim));
    }
    for (const auto dim : in.original_shape().dim()) {
        t.originShape.push_back(static_cast<int64_t>(dim));
    }
    return t;
}

TensorInfo ProtoOutputToTensorInfo(const toolkit::dump::OpOutput& out)
{
    TensorInfo t{};
    t.type = TensorType::OUTPUT;
    t.tensorSize = static_cast<size_t>(out.size());
    t.tensorAddr = reinterpret_cast<int64_t*>(static_cast<uintptr_t>(out.address()));
    t.addrType = AddressType::TRADITIONAL;
    t.argsOffSet = static_cast<uint32_t>(out.offset());
    for (const auto dim : out.shape().dim()) {
        t.shape.push_back(static_cast<int64_t>(dim));
    }
    for (const auto dim : out.original_shape().dim()) {
        t.originShape.push_back(static_cast<int64_t>(dim));
    }
    return t;
}

// DumpData proto（文件头）拼装：字段口径对齐老 aicpu/异常链先例。
// data_type：TensorInfo.dataType 是 GeDataType 空间（float=0）而 DumpData proto 是
// OutputDataType 空间（float=1）——与 operator_dumper.cpp/exception dump_file.cpp 同款
// 过 GetIrDataType 转换，不经转换直传会把 DT_FLOAT 写成 DT_UNDEFINED+1（错位一档）。
// format 拆主/子格式同先例位运算。
toolkit::dump::DumpData BuildDumpDataProto(const OperatorInfo& opInfo)
{
    toolkit::dump::DumpData dumpData;
    dumpData.set_version(DUMP_FILE_VERSION);
    dumpData.set_dump_time(NowMicrosecond());
    dumpData.set_op_name(opInfo.opName);
    for (const auto& t : opInfo.tensorInfos) {
        const auto irDataType = DumpDataType::GetIrDataType(static_cast<GeDataType>(t.dataType));
        const auto primaryFormat = static_cast<int32_t>(static_cast<uint32_t>(t.format) & 0xffU);
        const auto subFormat = static_cast<int32_t>((static_cast<uint32_t>(t.format) & 0xffff00U) >> 8U);
        if (t.type == TensorType::INPUT) {
            auto* input = dumpData.add_input();
            input->set_data_type(static_cast<toolkit::dump::OutputDataType>(irDataType));
            input->set_format(static_cast<toolkit::dump::OutputFormat>(primaryFormat));
            input->set_sub_format(subFormat);
            input->set_size(static_cast<uint64_t>(t.tensorSize));
            input->set_address(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(t.tensorAddr)));
            input->set_offset(t.argsOffSet);
            for (auto dim : t.shape) {
                input->mutable_shape()->add_dim(static_cast<uint64_t>(dim));
            }
            for (auto dim : t.originShape) {
                input->mutable_original_shape()->add_dim(static_cast<uint64_t>(dim));
            }
        } else if (t.type == TensorType::OUTPUT) {
            auto* output = dumpData.add_output();
            output->set_data_type(static_cast<toolkit::dump::OutputDataType>(irDataType));
            output->set_format(static_cast<toolkit::dump::OutputFormat>(primaryFormat));
            output->set_sub_format(subFormat);
            output->set_size(static_cast<uint64_t>(t.tensorSize));
            output->set_address(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(t.tensorAddr)));
            output->set_offset(t.argsOffSet);
            for (auto dim : t.shape) {
                output->mutable_shape()->add_dim(static_cast<uint64_t>(dim));
            }
            for (auto dim : t.originShape) {
                output->mutable_original_shape()->add_dim(static_cast<uint64_t>(dim));
            }
        }
        // WORKSPACE 不进 DumpData（老流程 workspace 由 aicpu 按开关决定，新链路对端不编即不落）
    }
    return dumpData;
}

bool ParseDumpDataProto(const uint8_t* dataBuf, uint32_t bufLen, toolkit::dump::DumpData& out)
{
    if ((dataBuf == nullptr) || (bufLen == 0U)) {
        return false;
    }
    return out.ParseFromArray(dataBuf, static_cast<int32_t>(bufLen));
}

} // namespace Adx
