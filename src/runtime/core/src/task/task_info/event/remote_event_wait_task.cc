/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "stream.hpp"
#include "event.hpp"
#include "event_task.h"
#include "task_info.hpp"
namespace cce {
namespace runtime {

#if F_DESC("RemoteEventWaitTask")
rtError_t RemoteEventWaitTaskInit(
    TaskInfo* const taskInfo, Event* const eventRec, const int32_t srcDeviceId, const int32_t eventIndex)
{
    RemoteEventWaitTaskInfo* remoteEventWaitTaskInfo = &(taskInfo->u.remoteEventWaitTaskInfo);
    Stream* const stream = taskInfo->stream;
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_REMOTE_EVENT_WAIT;
    taskInfo->typeName = const_cast<char_t*>("REMOTE_EVENT_WAIT");
    remoteEventWaitTaskInfo->channelType = static_cast<uint8_t>(UINT8_MAX);
    remoteEventWaitTaskInfo->srcMailboxPa = 0LU;
    remoteEventWaitTaskInfo->srcDoorbellPa = 0LU;
    remoteEventWaitTaskInfo->dstDoorbellPa = 0LU;
    remoteEventWaitTaskInfo->event = eventRec;
    remoteEventWaitTaskInfo->eventId = eventIndex;
    remoteEventWaitTaskInfo->srcDevId = srcDeviceId;
    remoteEventWaitTaskInfo->dstDevId = static_cast<int32_t>(stream->Device_()->Id_());
    // Event is record on source device, and wait on destination device.
    // But for event query message in the processing of RemoteEventWait,
    // the "source device" is destination of message, "destination device"
    // is source of message.

    return RT_ERROR_NONE;
}

void RemoteEventWaitTaskUnInit(TaskInfo* const taskInfo)
{
    RemoteEventWaitTaskInfo* remoteEventWaitTaskInfo = &(taskInfo->u.remoteEventWaitTaskInfo);

    remoteEventWaitTaskInfo->channelType = static_cast<uint8_t>(UINT8_MAX);
    remoteEventWaitTaskInfo->srcMailboxPa = 0LU;
    remoteEventWaitTaskInfo->srcDoorbellPa = 0LU;
    remoteEventWaitTaskInfo->dstDoorbellPa = 0LU;
    remoteEventWaitTaskInfo->event = nullptr;

    return;
}

void ToCommandBodyForRemoteEventWaitTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    RemoteEventWaitTaskInfo* remoteEventWaitTaskInfo = &(taskInfo->u.remoteEventWaitTaskInfo);
    COND_LOG_WARN(remoteEventWaitTaskInfo->srcMailboxPa == 0U, "srcMailboxPa_ = 0");
    COND_LOG_WARN(remoteEventWaitTaskInfo->srcDoorbellPa == 0U, "srcDoorbellPa_ = 0");
    COND_LOG_WARN(remoteEventWaitTaskInfo->dstDoorbellPa == 0U, "dstDoorbellPa_ = 0");
    command->u.remoteEventWaitTask.srcMailboxPa = remoteEventWaitTaskInfo->srcMailboxPa;
    command->u.remoteEventWaitTask.srcDoorbellPa = remoteEventWaitTaskInfo->srcDoorbellPa;
    command->u.remoteEventWaitTask.dstDoorbellPa = remoteEventWaitTaskInfo->dstDoorbellPa;
    command->u.remoteEventWaitTask.srcEventId = static_cast<uint16_t>(remoteEventWaitTaskInfo->eventId);
    command->u.remoteEventWaitTask.srcDeviceId = static_cast<uint16_t>(remoteEventWaitTaskInfo->srcDevId);
    command->u.remoteEventWaitTask.dstDeviceId = static_cast<uint16_t>(remoteEventWaitTaskInfo->dstDevId);
    command->u.remoteEventWaitTask.channelType = remoteEventWaitTaskInfo->channelType;
    if (remoteEventWaitTaskInfo->event != nullptr) {
        remoteEventWaitTaskInfo->event->InsertWaitToMap(taskInfo);
    }
}
#endif

} // namespace runtime
} // namespace cce
