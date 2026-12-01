/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "cond_op_label_task.h"

namespace cce {
namespace runtime {

#if F_DESC("LabelGotoTask")
rtError_t LabelGotoTaskInit(TaskInfo* taskInfo, const uint16_t lblId)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_LABEL_GOTO;
    taskInfo->typeName = "LABEL_GOTO";
    taskInfo->u.labelGotoTask.labelId = lblId;
    return RT_ERROR_NONE;
}

void ToCommandBodyForLabelGotoTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.labelGotoTask.labelId = taskInfo->u.labelGotoTask.labelId;
}

#endif

} // namespace runtime
} // namespace cce
