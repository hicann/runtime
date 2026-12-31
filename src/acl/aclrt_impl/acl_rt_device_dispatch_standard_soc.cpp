/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "global_state_manager.hpp"
#include "acl_rt_device_dispatch.h"
#include "acl/acl_api.hpp"
#include "api.hpp"
#include "api_c.h"

namespace cce::runtime {
aclError AclDeviceGetLimit(const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, uint32_t* const value)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->DeviceGetLimit(limit, executionLimit, value);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceSetLimit(
    const int32_t deviceId, const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, const uint32_t value)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->DeviceSetLimit(deviceId, limit, executionLimit, value);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceGetSuspendConfig(const int32_t deviceId, rtDeviceSuspendConfig* const config)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const api = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(api);
    const rtError_t error = api->DeviceGetSuspendConfig(deviceId, config);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceSetSuspendConfig(
    const int32_t deviceId, const aclrtDeviceSuspendMode mode, const rtDeviceSuspendConfig* const config)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const api = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(api);
    const rtError_t error = api->DeviceSetSuspendConfig(deviceId, mode, config);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceL2CacheFlush(void* const rsv)
{
    UNUSED(rsv);
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->DeviceL2CacheFlush();
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceResumeExecution(const int32_t deviceId, const uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const api = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(api);
    const rtError_t error = api->DeviceResumeExecution(deviceId, flag);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceSuspendExecution(const int32_t deviceId, const uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const api = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(api);
    const rtError_t error = api->DeviceSuspendExecution(deviceId, flag);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclDeviceTaskAbort(const int32_t deviceId, const uint32_t timeout)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->DeviceTaskAbort(deviceId, timeout);
    COND_RETURN_WITH_NOLOG(
        (error == RT_ERROR_FEATURE_NOT_SUPPORT) || (error == ACL_ERROR_RT_FEATURE_NOT_SUPPORT),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

} // namespace cce::runtime
