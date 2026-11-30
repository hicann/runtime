/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "notify.hpp"
#include "notify_task.h"
#include "task_info.hpp"

namespace cce {
namespace runtime {

#if F_DESC("NotifyResetTask")
rtError_t NotifyResetTaskInit(
    TaskInfo* taskInfo, const uint32_t notifyIndex, const SingleBitNotifyRecordInfo* const singleInfo,
    void* const notify)
{
    COND_RETURN_ERROR((notify == nullptr), RT_ERROR_NOTIFY_NULL, "notify is nullptr.");
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_NOTIFY_RECORD;
    taskInfo->typeName = "NOTIFY_RESET";
    NotifyRecordTaskInfo* notifyReset = &(taskInfo->u.notifyrecordTask);
    notifyReset->notifyId = notifyIndex;
    notifyReset->isCountNotify = false;
    notifyReset->uPtr.notify = static_cast<Notify*>(notify);
    notifyReset->uInfo.singleBitNtfyInfo = *singleInfo;
    return RT_ERROR_NONE;
}
#endif

} // namespace runtime
} // namespace cce
