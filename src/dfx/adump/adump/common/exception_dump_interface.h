/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADUMP_COMMON_EXCEPTION_DUMP_INTERFACE_H
#define ADUMP_COMMON_EXCEPTION_DUMP_INTERFACE_H

#include <cstdint>
#include "runtime/rt_external_base.h"

namespace Adx {

// Exception Dump（L1）特性下的平台子行为差异。L1 主路径全平台一致，仅 MC2 spaces dump、
// args 数据类型基准、快恢支持能力等子行为有平台差异。所有平台都注册此接口，未覆盖的方法走基类默认值。
class ExceptionDumpInterface {
public:
    virtual ~ExceptionDumpInterface() = default;

    virtual bool SupportMc2SpacesDump() const { return false; }
    virtual uint64_t GetMc2StructSize() const { return 0; } // 910_93 子型号判断内聚于 V2 实现
    virtual bool IsArgsDataTypeSizeByByte() const { return false; }
    // 是否支持快恢：支持时算子超时小于阈值走快恢（跳过落盘/解析）；默认支持，
    // 不支持快恢的平台返回 false，不再按超时阈值跳过。
    virtual bool IsSupportFastRecovery() const { return true; }
    // 内存访问错误位判定（pcie through 根因检测条件②）：按平台寄存器布局查表。
    // errReg 为逐核 64 项错误码数组（RT_ERR_REG_NUMS）；默认 false = 本平台不判。
    virtual bool IsMemAccessError(const uint32_t (& /* errReg */)[RT_ERR_REG_NUMS]) const { return false; }
};

} // namespace Adx
#endif // ADUMP_COMMON_EXCEPTION_DUMP_INTERFACE_H
