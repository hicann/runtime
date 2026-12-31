/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl_rt_device_dispatch.h"
#include "acl/acl_api.hpp"
#include "api.hpp"
#include "api_c.h"

namespace cce::runtime {
aclError AclDeviceGetStreamPriorityRange(int32_t* const leastPriority, int32_t* const greatestPriority)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->DeviceGetStreamPriorityRange(leastPriority, greatestPriority);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

} // namespace cce::runtime
