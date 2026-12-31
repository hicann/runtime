/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "api_event.hpp"
#include "runtime/event.h"
#include "profiler.hpp"
#include "global_state_manager.hpp"
#include "api_handle_guard.h"
#include "event.hpp"
#include "acl_rt_event_dispatch.h"
#include "acl/acl_api.hpp"
#include "api.hpp"
#include "api_c.h"

namespace cce::runtime {
TIMESTAMP_EXTERN(aclrtCreateEvent);
TIMESTAMP_EXTERN(aclrtDestroyEvent);
aclError AclGetAvailEventNum(uint32_t* const eventCount)
{
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->GetAvailEventNum(eventCount);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}
aclError AclEventCreateWithFlag(aclrtEvent* const event, const uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(aclrtCreateEvent);
    const rtError_t error = apiInstance->EventCreate(RtPtrToPtr<Event**>(event), static_cast<uint64_t>(flag));
    TIMESTAMP_END(aclrtCreateEvent);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    Event* realEvent = RtPtrToPtr<Event*>(*event);
    *event = ExportEmbeddedHandle<aclrtEvent>(realEvent);
    return ACL_SUCCESS;
}

aclError AclEventCreateExWithFlag(aclrtEvent* const event, const uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->EventCreateEx(RtPtrToPtr<Event**>(event), static_cast<uint64_t>(flag));
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    Event* realEvent = RtPtrToPtr<Event*>(*event);
    *event = ExportEmbeddedHandle<aclrtEvent>(realEvent);
    return ACL_SUCCESS;
}

aclError AclEventDestroy(const aclrtEvent event)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    AclApi* const apiInstance = AclApi::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    TIMESTAMP_BEGIN(aclrtDestroyEvent);
    RT_VALIDATE_AND_UNWRAP_OBJECT(event, Event, eventPtr);
    const rtError_t error = apiInstance->EventDestroy(eventPtr);
    TIMESTAMP_END(aclrtDestroyEvent);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclEventCreate(aclrtEvent* const event) { return AclEventCreateWithFlag(event, RT_EVENT_DEFAULT); }

aclError AclEventElapsedTime(float* const ms, const aclrtEvent startEvent, const aclrtEvent endEvent)
{
    ApiEvent* const apiEventInstance = ApiEvent::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiEventInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(startEvent, Event, startEventPtr);
    RT_VALIDATE_AND_UNWRAP_OBJECT(endEvent, Event, endEventPtr);
    const rtError_t error = apiEventInstance->EventElapsedTime(ms, startEventPtr, endEventPtr);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

aclError AclEventGetTimeStamp(uint64_t* const timestamp, const aclrtEvent event)
{
    ApiEvent* const apiEventInstance = ApiEvent::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiEventInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(event, Event, eventPtr);
    const rtError_t error = apiEventInstance->EventGetTimeStamp(timestamp, eventPtr);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_SUCCESS;
}

} // namespace cce::runtime
