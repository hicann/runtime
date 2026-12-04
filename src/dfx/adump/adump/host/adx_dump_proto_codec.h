/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADX_DUMP_PROTO_CODEC_H
#define ADX_DUMP_PROTO_CODEC_H

#include <cstdint>
#include <string>
#include <vector>
#include "dump/adump_pub.h"
#include "proto/dump_task.pb.h"

namespace Adx {

// host 侧 DumpData proto 编解码单一收敛（收包分派见 adx_dump_receive.cpp，本文件只管
// proto 与 TensorInfo 互转，不碰收包/拷贝/落盘流程）。

// REQ_WITH_OPINFO 载荷 proto 的 OpInput → TensorInfo 视图。
TensorInfo ProtoInputToTensorInfo(const toolkit::dump::OpInput& in);

// REQ_WITH_OPINFO 载荷 proto 的 OpOutput → TensorInfo 视图。
TensorInfo ProtoOutputToTensorInfo(const toolkit::dump::OpOutput& out);

// DumpData proto（落盘文件头）拼装：登记条目（OperatorInfo）→ proto，字段口径对齐
// 老 aicpu/异常链先例。A5 分支3（REQ_WITH_ID 反查后现拼头部）使用。
toolkit::dump::DumpData BuildDumpDataProto(const OperatorInfo& opInfo);

// DumpData proto 反序列化：A2A3 分支4（REQ_WITH_OPINFO，对端原产字节）使用。
// 解析失败返回 false（坏包，由调用方按会话语义应答，不杀会话）。
bool ParseDumpDataProto(const uint8_t* dataBuf, uint32_t bufLen, toolkit::dump::DumpData& out);

} // namespace Adx
#endif // ADX_DUMP_PROTO_CODEC_H
