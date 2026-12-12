/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef RT_AICPU_KERNEL_BASE_H
#define RT_AICPU_KERNEL_BASE_H

#include <cstdio>
#include <cstdint>
#include <vector>
#include <sys/types.h>
#include "aicpu_kernel_log.h"

namespace RT_AICPU_KERNEL {
enum ErrorCode : uint32_t {
    RT_AICPU_KERNEL_SUCCESS = 0U,
    RT_AICPU_KERNEL_E_PARA,
    RT_AICPU_KERNEL_E_TIMEOUT,
    RT_AICPU_KERNEL_E_NOT_SUPPORT,
    RT_AICPU_KERNEL_E_AGAIN,
    RT_AICPU_KERNEL_E_INTERNAL,
    RT_AICPU_KERNEL_E_MEMORY,
    RT_AICPU_KERNEL_E_DRIVE
};

enum RtAicpuKernelType : uint32_t { RT_AICPU_KERNEL_DSA_UPDATE = 0U };

struct RtAicpuKernelArgs {
    uint32_t kernel_type;
    uint32_t param_length;
};

#define COND_RETURN_ERROR_MSG(COND, ERRCODE, format, ...) \
    if (COND) {                                           \
        KERNEL_LOG_ERROR(format, ##__VA_ARGS__);          \
        return ERRCODE;                                   \
    }

} // namespace RT_AICPU_KERNEL
#endif // RT_AICPU_KERNEL_BASE_H
