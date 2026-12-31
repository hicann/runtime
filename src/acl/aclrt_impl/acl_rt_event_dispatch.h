/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCEND_RUNTIME_ACL_RT_EVENT_DISPATCH_H_
#define ASCEND_RUNTIME_ACL_RT_EVENT_DISPATCH_H_

#include <cstdint>
#include "acl/acl_rt.h"

namespace cce::runtime {
aclError AclGetAvailEventNum(uint32_t* const eventCount);
aclError AclEventCreateWithFlag(aclrtEvent* const event, const uint32_t flag);

aclError AclEventCreateExWithFlag(aclrtEvent* const event, const uint32_t flag);

aclError AclEventDestroy(const aclrtEvent event);

aclError AclEventCreate(aclrtEvent* const event);

aclError AclEventElapsedTime(float* const ms, const aclrtEvent startEvent, const aclrtEvent endEvent);

aclError AclEventGetTimeStamp(uint64_t* const timestamp, const aclrtEvent event);

} // namespace cce::runtime

#endif
