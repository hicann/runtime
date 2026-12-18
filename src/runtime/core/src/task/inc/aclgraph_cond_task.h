/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ACLGRAPH_COND_TASK_H
#define ACLGRAPH_COND_TASK_H

#include "driver.hpp"
#include "stars.hpp"
#include "cond_handle/cond_handle.hpp"
#include "rt_inner_task.h"

namespace cce {
namespace runtime {

struct TaskSqeInfo;
struct CaptureConditionTaskInfo;

constexpr uint8_t COND_TASK_IF_SWITCH_SQE_NUM = 2U;
constexpr uint8_t COND_TASK_WHILE_SQE_NUM = 3U;

constexpr uint8_t COND_TASK_RESV_LEN_FOR_COND_EXECUTE =
    32U; // 存放headSqArrAddr、headSqArrMax、streamSvmArrAddr和条件值的暂存地址（保障在当前条件节点执行时每次读到的条件值唯一），各8字节

rtError_t CaptureConditionTaskInit(TaskInfo* taskInfo, CondHandle* condHandle);
rtError_t CaptureOneToOneConditionTaskInit(TaskInfo* taskInfo, CondHandle* condHandle);
rtError_t GetCondTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params);
void CaptureConditionTaskUnInit(TaskInfo* const taskInfo);
// 条件节点的分支尾控制任务：捕获时仅记录逻辑目标，LogicSq 绑定后再生成跳转指令。
rtError_t CaptureConditionGotoTaskInit(TaskInfo* taskInfo, CondHandle* condHandle, const uint32_t branchIndex);
rtError_t CaptureConditionJumpBackTaskInit(TaskInfo* taskInfo, CondHandle* condHandle);
void CaptureConditionControlTaskUnInit(TaskInfo* const taskInfo);
TaskInfo* GetCaptureConditionControlTask(
    const Device* const dev, const CaptureConditionTaskInfo& conditionInfo, const uint32_t index);
void ConstructDavidSqeForCaptureConditionControlTask(
    TaskInfo* const taskInfo, void* const sqe, const TaskSqeInfo& sqeInfo);
rtError_t ReConstructCaptureConditionTaskFc(TaskInfo* taskInfo, CondHandle* condHandle);
// 使用最终 LogicSq 的 sqId/hwPos 原地重建 GOTO 或 WHILE 回跳 FunctionCall。
rtError_t ReConstructCaptureConditionControlTaskFc(TaskInfo* taskInfo);
rtError_t PostProcCaptureConditionTask(
    CondHandle* condHandle, Stream* const stm, const uint16_t taskId, const int32_t conditionStreamId);
rtError_t CheckCondTaskParamsSize(rtCondTaskParams params);

} // namespace runtime
} // namespace cce
#endif // ACLGRAPH_COND_TASK_H
