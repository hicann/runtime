/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_ACL_API_ENUM_LOG_HPP
#define CCE_RUNTIME_ACL_API_ENUM_LOG_HPP

#include "enum_log.hpp"

#if RUNTIME_ENABLE_ENUM_LOG_NAMES
#include "acl/acl_rt.h"

namespace cce {
namespace runtime {

RT_ENUM_LOG_DECLARE(AclApiMemcpyKindToString, aclrtMemcpyKind)
RT_ENUM_LOG_DECLARE(AclApiDeviceLimitToString, aclrtDeviceLimit)
RT_ENUM_LOG_DECLARE(AclApiDeviceSuspendModeToString, aclrtDeviceSuspendMode)
RT_ENUM_LOG_DECLARE(AclApiMemAttrToString, aclrtMemAttr)
RT_ENUM_LOG_DECLARE(AclApiMemMallocPolicyToString, aclrtMemMallocPolicy)
RT_ENUM_LOG_DECLARE(AclApiMemLocationTypeToString, aclrtMemLocationType)
RT_ENUM_LOG_DECLARE(AclApiMemRangeHandleTypeToString, aclrtMemRangeHandleType)
RT_ENUM_LOG_DECLARE(AclApiReduceKindToString, aclrtReduceKind)
RT_ENUM_LOG_DECLARE(AclApiDataTypeToString, aclDataType)

} // namespace runtime
} // namespace cce
#endif

#endif
