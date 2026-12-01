/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "context.hpp"

namespace cce {
namespace runtime {

rtError_t Context::ModelGetNodes(const Model* const mdl, uint32_t* const num)
{
    UNUSED(mdl);
    UNUSED(num);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t Context::ModelDebugDotPrint(const Model* const mdl)
{
    UNUSED(mdl);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t Context::ModelDebugJsonPrint(const Model* const mdl, const char* path, const uint32_t flags)
{
    UNUSED(mdl);
    UNUSED(path);
    UNUSED(flags);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t Context::GetOnlineProfData(
    const Stream* const stm, rtProfDataInfo_t* const pProfData, const uint32_t profDataNum) const
{
    UNUSED(stm);
    UNUSED(pProfData);
    UNUSED(profDataNum);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t Context::GetSatStatusForStars(const uint64_t outputSize, Stream* const curStm)
{
    UNUSED(outputSize);
    UNUSED(curStm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

} // namespace runtime
} // namespace cce
