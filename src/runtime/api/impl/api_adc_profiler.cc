/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cinttypes>
#include "api_impl.hpp"
#include "api_error.hpp"
#include "api_decorator.hpp"
#include "context.hpp"
#include "profiler_c.hpp"
#include "stream.hpp"

namespace cce {
namespace runtime {

rtError_t ApiImpl::AdcProfiler(const uint64_t addr, const uint32_t length)
{
    RT_LOG(RT_LOG_DEBUG, "addr=%#" PRIx64 ", length=%u.", addr, length);
    Context* const curCtx = CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);

    Stream* const stm = curCtx->DefaultStream_();
    NULL_STREAM_PTR_RETURN_MSG(stm);
    COND_RETURN_AND_MSG_INVALID_CONTEXT_STREAM_WITH_FUNC_DESC(
        stm, curCtx, RT_ERROR_STREAM_CONTEXT, "Delivering a profiling task");
    return cce::runtime::AdcProfiler(stm, addr, length);
}

rtError_t ApiErrorDecorator::AdcProfiler(const uint64_t addr, const uint32_t length)
{
    return impl_->AdcProfiler(addr, length);
}

rtError_t ApiDecorator::AdcProfiler(const uint64_t addr, const uint32_t length)
{
    return impl_->AdcProfiler(addr, length);
}

} // namespace runtime
} // namespace cce
