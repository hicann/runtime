/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl_rt_memory_dispatch.h"
#include "acl/acl_api.hpp"
#include "api_c.h"
#include "global_state_manager.hpp"

namespace cce::runtime {
TIMESTAMP_EXTERN(aclrtMallocCached);

aclError AclMallocCached(
    void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, uint64_t alignedSize, rtMemType_t type,
    uint16_t moduleId)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtMallocCached);
    const rtError_t error = apiInstance->DevMallocCached(devPtr, size, policy, alignedSize, type, moduleId);
    TIMESTAMP_END(aclrtMallocCached);
    if (unlikely(error != RT_ERROR_NONE)) {
        return GetRtExtErrCodeAndSetGlobalErr(error);
    }
    return ACL_SUCCESS;
}
} // namespace cce::runtime
