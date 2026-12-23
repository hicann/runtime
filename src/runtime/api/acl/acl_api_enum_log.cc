/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl/acl_api_enum_log.hpp"

#if RUNTIME_ENABLE_ENUM_LOG_NAMES
#include "enum_log_impl.hpp"

#define ACL_MEMCPY_KIND_LOG_META(X)                                       \
    X(ACL_MEMCPY_HOST_TO_HOST, "MEMCPY_HOST_TO_HOST")                     \
    X(ACL_MEMCPY_HOST_TO_DEVICE, "MEMCPY_HOST_TO_DEVICE")                 \
    X(ACL_MEMCPY_DEVICE_TO_HOST, "MEMCPY_DEVICE_TO_HOST")                 \
    X(ACL_MEMCPY_DEVICE_TO_DEVICE, "MEMCPY_DEVICE_TO_DEVICE")             \
    X(ACL_MEMCPY_DEFAULT, "MEMCPY_DEFAULT")                               \
    X(ACL_MEMCPY_HOST_TO_BUF_TO_DEVICE, "MEMCPY_HOST_TO_BUF_TO_DEVICE")   \
    X(ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, "MEMCPY_INNER_DEVICE_TO_DEVICE") \
    X(ACL_MEMCPY_INTER_DEVICE_TO_DEVICE, "MEMCPY_INTER_DEVICE_TO_DEVICE")

#define ACL_MEM_ATTR_LOG_META(X)                    \
    X(ACL_DDR_MEM, "DDR_MEM")                       \
    X(ACL_HBM_MEM, "HBM_MEM")                       \
    X(ACL_DDR_MEM_HUGE, "DDR_MEM_HUGE")             \
    X(ACL_DDR_MEM_NORMAL, "DDR_MEM_NORMAL")         \
    X(ACL_HBM_MEM_HUGE, "HBM_MEM_HUGE")             \
    X(ACL_HBM_MEM_NORMAL, "HBM_MEM_NORMAL")         \
    X(ACL_DDR_MEM_P2P_HUGE, "DDR_MEM_P2P_HUGE")     \
    X(ACL_DDR_MEM_P2P_NORMAL, "DDR_MEM_P2P_NORMAL") \
    X(ACL_HBM_MEM_P2P_HUGE, "HBM_MEM_P2P_HUGE")     \
    X(ACL_HBM_MEM_P2P_NORMAL, "HBM_MEM_P2P_NORMAL") \
    X(ACL_HBM_MEM_HUGE1G, "HBM_MEM_HUGE1G")         \
    X(ACL_HBM_MEM_P2P_HUGE1G, "HBM_MEM_P2P_HUGE1G") \
    X(ACL_MEM_NORMAL, "MEM_NORMAL")                 \
    X(ACL_MEM_HUGE, "MEM_HUGE")                     \
    X(ACL_MEM_HUGE1G, "MEM_HUGE1G")                 \
    X(ACL_MEM_P2P_NORMAL, "MEM_P2P_NORMAL")         \
    X(ACL_MEM_P2P_HUGE, "MEM_P2P_HUGE")             \
    X(ACL_MEM_P2P_HUGE1G, "MEM_P2P_HUGE1G")

#define ACL_MEM_MALLOC_POLICY_LOG_META(X)                           \
    X(ACL_MEM_MALLOC_HUGE_FIRST, "MEM_MALLOC_HUGE_FIRST")           \
    X(ACL_MEM_MALLOC_HUGE_ONLY, "MEM_MALLOC_HUGE_ONLY")             \
    X(ACL_MEM_MALLOC_NORMAL_ONLY, "MEM_MALLOC_NORMAL_ONLY")         \
    X(ACL_MEM_MALLOC_HUGE_FIRST_P2P, "MEM_MALLOC_HUGE_FIRST_P2P")   \
    X(ACL_MEM_MALLOC_HUGE_ONLY_P2P, "MEM_MALLOC_HUGE_ONLY_P2P")     \
    X(ACL_MEM_MALLOC_NORMAL_ONLY_P2P, "MEM_MALLOC_NORMAL_ONLY_P2P") \
    X(ACL_MEM_MALLOC_HUGE1G_ONLY, "MEM_MALLOC_HUGE1G_ONLY")         \
    X(ACL_MEM_MALLOC_HUGE1G_ONLY_P2P, "MEM_MALLOC_HUGE1G_ONLY_P2P") \
    X(ACL_MEM_TYPE_LOW_BAND_WIDTH, "MEM_TYPE_LOW_BAND_WIDTH")       \
    X(ACL_MEM_TYPE_HIGH_BAND_WIDTH, "MEM_TYPE_HIGH_BAND_WIDTH")     \
    X(ACL_MEM_ACCESS_USER_SPACE_READONLY, "MEM_ACCESS_USER_SPACE_READONLY")

#define ACL_MEM_LOCATION_TYPE_LOG_META(X)                                   \
    X(ACL_MEM_LOCATION_TYPE_HOST, "MEM_LOCATION_TYPE_HOST")                 \
    X(ACL_MEM_LOCATION_TYPE_DEVICE, "MEM_LOCATION_TYPE_DEVICE")             \
    X(ACL_MEM_LOCATION_TYPE_UNREGISTERED, "MEM_LOCATION_TYPE_UNREGISTERED") \
    X(ACL_MEM_LOCATION_TYPE_MANAGED, "MEM_LOCATION_TYPE_MANAGED")           \
    X(ACL_MEM_LOCATION_TYPE_HOST_NUMA, "MEM_LOCATION_TYPE_HOST_NUMA")

namespace cce {
namespace runtime {

RT_ENUM_STRING_TO_STRING(AclApiMemcpyKindToString, aclrtMemcpyKind, ACL_MEMCPY_KIND_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiMemAttrToString, aclrtMemAttr, ACL_MEM_ATTR_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiMemMallocPolicyToString, aclrtMemMallocPolicy, ACL_MEM_MALLOC_POLICY_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiMemLocationTypeToString, aclrtMemLocationType, ACL_MEM_LOCATION_TYPE_LOG_META)
} // namespace runtime
} // namespace cce

#undef ACL_MEMCPY_KIND_LOG_META
#undef ACL_MEM_ATTR_LOG_META
#undef ACL_MEM_MALLOC_POLICY_LOG_META
#undef ACL_MEM_LOCATION_TYPE_LOG_META
#endif
