/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADUMP_DUMP_FILE_NAME_INTERNAL_H
#define ADUMP_DUMP_FILE_NAME_INTERNAL_H

#include <cstdint>
#include <string>
#include <vector>
#include "dump/adump_pub.h"
#include "dump_op_cache.h"

namespace Adx {
// 路径分量消毒（文件名段与目录层共用；aicpu ReplaceStringElem 同字符集，目录本身即防目录穿越）。
std::string SanitizeName(const std::string& name);
// 登记条目 → OperatorInfo（字段一一同型直拷）。
OperatorInfo CacheEntryToOpInfo(const DumpOpCache::Entry& entry);
// 目录层拼名（modelName/modelId/stepId 有则加），未下发不加层；model/step 层信息直接取自登记条目。
std::string BuildDumpFileName(const DumpOpCache::Entry& entry);
// 同上，但 stepId 层用调用方预读的 dumpNumber（hasDumpNumber=false 时不加层且不重读 device 内存）。
// 回传分支③需先按 dump_step 过滤整条请求、再拼名：两处都要 dumpNumber，预读一次即够。
std::string BuildDumpFileName(const DumpOpCache::Entry& entry, bool hasDumpNumber, uint64_t dumpNumber);
// 读登记条目的 stepId 三地址算 dumpNumber（与 aicpu GetDumpNumber 同一公式）；未下发或读取失败返回 false。
bool TryComputeDumpNumber(const DumpOpCache::Entry& entry, uint64_t& dumpNumber);
// dump_step 过滤（语法与 aicpu 相同："0|5-10" 单步与闭区间混排；空段忽略，无有效段即不过滤）。
// 语法非法、或配了过滤项却拿不到 stepId（hasDumpNumber=false）时返回 false —— 与老链路
// "解析失败整条登记被拒 / NeedDump 首条 hasStepId 缺失即不 dump" 同口径。
bool IsStepNeedDump(const std::string& dumpStep, bool hasDumpNumber, uint64_t dumpNumber);
// 分支③落盘前的步数判定：算 dumpNumber（出参，拼名复用）+ 按 dump_step 过滤；
// 返回 false 表示本条请求不落盘。
bool ResolveDumpStep(const DumpOpCache::Entry& entry, uint64_t& dumpNumber, bool& hasDumpNumber);
// 落盘分片缓冲的尺寸（按本次请求实际要写的字节数估算，上限为分片上限）。
size_t EstimateDumpBufferSize(const std::string& protoBuf, const std::vector<TensorInfo>& tensorInfos);
} // namespace Adx
#endif // ADUMP_DUMP_FILE_NAME_INTERNAL_H
