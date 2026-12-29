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

#define ACL_MEM_RANGE_HANDLE_TYPE_LOG_META(X) X(ACL_RT_RANGE_HANDLE_TYPE_DMA_BUF_FD, "RT_RANGE_HANDLE_TYPE_DMA_BUF_FD")

#define ACL_REDUCE_KIND_LOG_META(X)                                     \
    X(ACL_RT_MEMCPY_SDMA_AUTOMATIC_SUM, "RT_MEMCPY_SDMA_AUTOMATIC_SUM") \
    X(ACL_RT_MEMCPY_SDMA_AUTOMATIC_MAX, "RT_MEMCPY_SDMA_AUTOMATIC_MAX") \
    X(ACL_RT_MEMCPY_SDMA_AUTOMATIC_MIN, "RT_MEMCPY_SDMA_AUTOMATIC_MIN") \
    X(ACL_RT_MEMCPY_SDMA_AUTOMATIC_EQUAL, "RT_MEMCPY_SDMA_AUTOMATIC_EQUAL")

#define ACL_DATA_TYPE_LOG_META(X)         \
    X(ACL_DT_UNDEFINED, "DT_UNDEFINED")   \
    X(ACL_FLOAT, "FLOAT")                 \
    X(ACL_FLOAT16, "FLOAT16")             \
    X(ACL_INT8, "INT8")                   \
    X(ACL_INT32, "INT32")                 \
    X(ACL_UINT8, "UINT8")                 \
    X(ACL_INT16, "INT16")                 \
    X(ACL_UINT16, "UINT16")               \
    X(ACL_UINT32, "UINT32")               \
    X(ACL_INT64, "INT64")                 \
    X(ACL_UINT64, "UINT64")               \
    X(ACL_DOUBLE, "DOUBLE")               \
    X(ACL_BOOL, "BOOL")                   \
    X(ACL_STRING, "STRING")               \
    X(ACL_COMPLEX64, "COMPLEX64")         \
    X(ACL_COMPLEX128, "COMPLEX128")       \
    X(ACL_BF16, "BF16")                   \
    X(ACL_INT4, "INT4")                   \
    X(ACL_UINT1, "UINT1")                 \
    X(ACL_COMPLEX32, "COMPLEX32")         \
    X(ACL_HIFLOAT8, "HIFLOAT8")           \
    X(ACL_FLOAT8_E5M2, "FLOAT8_E5M2")     \
    X(ACL_FLOAT8_E4M3FN, "FLOAT8_E4M3FN") \
    X(ACL_FLOAT8_E8M0, "FLOAT8_E8M0")     \
    X(ACL_FLOAT6_E3M2, "FLOAT6_E3M2")     \
    X(ACL_FLOAT6_E2M3, "FLOAT6_E2M3")     \
    X(ACL_FLOAT4_E2M1, "FLOAT4_E2M1")     \
    X(ACL_FLOAT4_E1M2, "FLOAT4_E1M2")     \
    X(ACL_HIFLOAT4, "HIFLOAT4")           \
    X(ACL_HIFLOAT4_SCALE, "HIFLOAT4_SCALE")

namespace cce {
namespace runtime {

RT_ENUM_STRING_TO_STRING(AclApiMemcpyKindToString, aclrtMemcpyKind, ACL_MEMCPY_KIND_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiMemAttrToString, aclrtMemAttr, ACL_MEM_ATTR_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiMemMallocPolicyToString, aclrtMemMallocPolicy, ACL_MEM_MALLOC_POLICY_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiMemLocationTypeToString, aclrtMemLocationType, ACL_MEM_LOCATION_TYPE_LOG_META)
RT_ENUM_STRING_TO_STRING_U32(
    AclApiMemRangeHandleTypeToString, aclrtMemRangeHandleType, ACL_MEM_RANGE_HANDLE_TYPE_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiReduceKindToString, aclrtReduceKind, ACL_REDUCE_KIND_LOG_META)
RT_ENUM_STRING_TO_STRING(AclApiDataTypeToString, aclDataType, ACL_DATA_TYPE_LOG_META)

} // namespace runtime
} // namespace cce

#undef ACL_MEMCPY_KIND_LOG_META
#undef ACL_MEM_ATTR_LOG_META
#undef ACL_MEM_MALLOC_POLICY_LOG_META
#undef ACL_MEM_LOCATION_TYPE_LOG_META
#undef ACL_MEM_RANGE_HANDLE_TYPE_LOG_META
#undef ACL_REDUCE_KIND_LOG_META
#undef ACL_DATA_TYPE_LOG_META
#endif
