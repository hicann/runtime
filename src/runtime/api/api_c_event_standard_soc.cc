/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "profiler.hpp"
#include "global_state_manager.hpp"
#include "api_handle_guard.h"
#include "api_event.hpp"
#include "event.hpp"
#include "api_c.h"
#include "api.hpp"

using namespace cce::runtime;

namespace cce::runtime {
TIMESTAMP_EXTERN(rtsEventCreate);
TIMESTAMP_EXTERN(rtEventCreate);
TIMESTAMP_EXTERN(rtEventDestroy);
} // namespace cce::runtime

extern "C" {
constexpr uint64_t RT_EVENT_FLAG_VALID_MASK =
    (RT_EVENT_FLAG_SYNC | RT_EVENT_FLAG_TRACE_STREAM | RT_EVENT_FLAG_TIME_LINE | RT_EVENT_FLAG_EXTERNAL | RT_EVENT_MC2);

VISIBILITY_DEFAULT
rtError_t rtGetAvailEventNum(uint32_t* const eventCount)
{
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t ret = apiInstance->GetAvailEventNum(eventCount);
    ERROR_RETURN_WITH_EXT_ERRCODE(ret);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsEventGetAvailNum(uint32_t* eventCount) { return rtGetAvailEventNum(eventCount); }

VISIBILITY_DEFAULT
rtError_t rtEventCreateWithFlag(rtEvent_t* evt, uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtEventCreate);
    const rtError_t error = apiInstance->EventCreate(RtPtrToPtr<Event**>(evt), static_cast<uint64_t>(flag));
    TIMESTAMP_END(rtEventCreate);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    Event* realEvent = RtPtrToPtr<Event*>(*evt);
    *evt = ExportEmbeddedHandle<rtEvent_t>(realEvent);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtEventCreateExWithFlag(rtEvent_t* evt, uint32_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->EventCreateEx(RtPtrToPtr<Event**>(evt), static_cast<uint64_t>(flag));
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    Event* realEvent = RtPtrToPtr<Event*>(*evt);
    *evt = ExportEmbeddedHandle<rtEvent_t>(realEvent);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtEventDestroy(rtEvent_t evt)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);

    TIMESTAMP_BEGIN(rtEventDestroy);
    RT_VALIDATE_AND_UNWRAP_OBJECT(evt, Event, eventPtr);
    const rtError_t error = apiInstance->EventDestroy(eventPtr);
    TIMESTAMP_END(rtEventDestroy);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtEventElapsedTime(float32_t* timeInterval, rtEvent_t startEvent, rtEvent_t endEvent)
{
    ApiEvent* const apiEventInstance = ApiEvent::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiEventInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(startEvent, Event, startEventPtr);
    RT_VALIDATE_AND_UNWRAP_OBJECT(endEvent, Event, endEventPtr);
    const rtError_t error = apiEventInstance->EventElapsedTime(timeInterval, startEventPtr, endEventPtr);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtEventGetTimeStamp(uint64_t* timeStamp, rtEvent_t evt)
{
    ApiEvent* const apiEventInstance = ApiEvent::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiEventInstance);
    RT_VALIDATE_AND_UNWRAP_OBJECT(evt, Event, eventPtr);
    const rtError_t error = apiEventInstance->EventGetTimeStamp(timeStamp, eventPtr);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtEventCreate(rtEvent_t* evt) { return rtEventCreateWithFlag(evt, RT_EVENT_DEFAULT); }

VISIBILITY_DEFAULT
rtError_t rtsEventCreate(rtEvent_t* evt, uint64_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    if ((flag & ~RT_EVENT_FLAG_VALID_MASK) != 0U) {
        RT_LOG_OUTER_MSG_INVALID_PARAM(flag, "exclusive OR value with RT_EVENT_FLAG");
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    if (flag == RT_EVENT_FLAG_DEFAULT) {
        flag = RT_EVENT_DEFAULT;
    }
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    TIMESTAMP_BEGIN(rtsEventCreate);
    const rtError_t error = apiInstance->EventCreate(RtPtrToPtr<Event**>(evt), flag);
    TIMESTAMP_END(rtsEventCreate);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    Event* realEvent = RtPtrToPtr<Event*>(*evt);
    *evt = ExportEmbeddedHandle<rtEvent_t>(realEvent);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsEventCreateEx(rtEvent_t* evt, uint64_t flag)
{
    GLOBAL_STATE_WAIT_IF_LOCKED();
    if (flag == RT_EVENT_FLAG_DEFAULT || (flag & ~RT_EVENT_FLAG_VALID_MASK) != 0U) {
        RT_LOG_OUTER_MSG_INVALID_PARAM(flag, "exclusive OR value with RT_EVENT_FLAG and cannot be 0");
        return GetRtExtErrCodeAndSetGlobalErr(RT_ERROR_INVALID_VALUE);
    }
    Api* const apiInstance = Api::Instance();
    NULL_RETURN_ERROR_WITH_EXT_ERRCODE(apiInstance);
    const rtError_t error = apiInstance->EventCreateEx(RtPtrToPtr<Event**>(evt), flag);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    Event* realEvent = RtPtrToPtr<Event*>(*evt);
    *evt = ExportEmbeddedHandle<rtEvent_t>(realEvent);
    return ACL_RT_SUCCESS;
}

VISIBILITY_DEFAULT
rtError_t rtsEventDestroy(rtEvent_t evt) { return rtEventDestroy(evt); }

VISIBILITY_DEFAULT
rtError_t rtsEventGetTimeStamp(uint64_t* timeStamp, rtEvent_t evt) { return rtEventGetTimeStamp(timeStamp, evt); }

VISIBILITY_DEFAULT
rtError_t rtsEventElapsedTime(float32_t* timeInterval, rtEvent_t startEvent, rtEvent_t endEvent)
{
    return rtEventElapsedTime(timeInterval, startEvent, endEvent);
}
}
