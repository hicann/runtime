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

namespace cce {
namespace runtime {

RT_ENUM_STRING_TO_STRING(AclApiMemcpyKindToString, aclrtMemcpyKind, ACL_MEMCPY_KIND_LOG_META)

}
} // namespace cce

#undef ACL_MEMCPY_KIND_LOG_META
#endif
