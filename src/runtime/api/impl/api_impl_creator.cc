/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "api_impl_creator.hpp"
#include "api_impl.hpp"
#include "api_impl_event.hpp"

namespace cce {
namespace runtime {

ApiEvent* CreateImplEventAndGet()
{
    ApiEvent* const impl = new (std::nothrow) ApiImplEvent();
    if (impl == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ApiImplEvent), "new");
        RT_LOG(RT_LOG_ERROR, "create ApiImplEvent failed.");
        return nullptr;
    }
    RT_LOG(RT_LOG_INFO, "ApiImplEvent:Runtime_alloc_size %zu bytes", sizeof(ApiImplEvent));
    return impl;
}

void DestroyImplEvent(ApiEvent*& apiImplEvent)
{
    delete apiImplEvent;
    apiImplEvent = nullptr;
}

} // namespace runtime
} // namespace cce
