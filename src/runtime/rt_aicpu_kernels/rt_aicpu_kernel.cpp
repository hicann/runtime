/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "rt_aicpu_kernel.h"
#include "rt_aicpu_kernel_base.h"
#include "rt_kernel_dsa_update.h"

using namespace RT_AICPU_KERNEL;

extern "C" {
__attribute__((visibility(("default")))) uint32_t RuntimeAicpuKernel(void* args)
{
    if (args == nullptr) {
        KERNEL_LOG_ERROR("Runtime aicpu kernel args is null");
        return static_cast<uint32_t>(RT_AICPU_KERNEL_E_PARA);
    }
    RtAicpuKernelArgs* tl = RtPtrToPtr<RtAicpuKernelArgs*>(args);
    COND_RETURN_ERROR_MSG(tl == nullptr, RT_AICPU_KERNEL_E_PARA, "RtAicpuKernelArgs reinterpret failed.");
    uint32_t ret = RT_AICPU_KERNEL_SUCCESS;
    switch (tl->kernel_type) {
        case RT_AICPU_KERNEL_DSA_UPDATE:
            ret = DsaUpdate(args);
            break;
        default:
            ret = RT_AICPU_KERNEL_E_NOT_SUPPORT;
            KERNEL_LOG_ERROR("kernelType [%d] is not supported.", tl->kernel_type);
            break;
    }
    return ret;
}
}
