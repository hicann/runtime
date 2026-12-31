/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCEND_RUNTIME_ACL_RT_DEVICE_DISPATCH_H_
#define ASCEND_RUNTIME_ACL_RT_DEVICE_DISPATCH_H_

#include "runtime/rt_inner_device.h"
#include "runtime/dev.h"
#include <cstdint>
#include "acl/acl_rt.h"

namespace cce::runtime {
aclError AclDeviceGetStreamPriorityRange(int32_t* const leastPriority, int32_t* const greatestPriority);

aclError AclDeviceGetLimit(const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, uint32_t* const value);

aclError AclDeviceSetLimit(
    const int32_t deviceId, const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, const uint32_t value);

aclError AclDeviceGetSuspendConfig(const int32_t deviceId, rtDeviceSuspendConfig* const config);

aclError AclDeviceSetSuspendConfig(
    const int32_t deviceId, const aclrtDeviceSuspendMode mode, const rtDeviceSuspendConfig* const config);

aclError AclDeviceL2CacheFlush(void* const rsv);

aclError AclDeviceResumeExecution(const int32_t deviceId, const uint32_t flag);

aclError AclDeviceSuspendExecution(const int32_t deviceId, const uint32_t flag);

aclError AclDeviceTaskAbort(const int32_t deviceId, const uint32_t timeout);

} // namespace cce::runtime

#endif
