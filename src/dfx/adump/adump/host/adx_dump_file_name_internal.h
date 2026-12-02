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

#include <string>
#include "dump/adump_pub.h"
#include "dump_op_cache.h"

namespace Adx {
// 路径分量消毒（文件名段与目录层共用；aicpu ReplaceStringElem 同字符集，目录本身即防目录穿越）。
std::string SanitizeName(const std::string& name);
// 登记条目 → OperatorInfo（字段一一同型直拷）。
OperatorInfo CacheEntryToOpInfo(const DumpOpCache::Entry& entry);
// 目录层拼名（modelName/modelId/stepId 有则加），未下发不加层；model/step 层信息直接取自登记条目。
std::string BuildDumpFileName(const DumpOpCache::Entry& entry);
} // namespace Adx
#endif // ADUMP_DUMP_FILE_NAME_INTERNAL_H
