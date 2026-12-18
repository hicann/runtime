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
#include "runtime.hpp"
#include "cond_enum_desc.hpp"
#include "stars_cond_isa_helper.hpp"
#include "context.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "notify.hpp"
#include "aclgraph_cond_task.h"
#include "model.hpp"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "task.hpp"
#include <cstring>
#include <algorithm>

namespace cce {
namespace runtime {

#if F_DESC("aclgraph condition task")
// 控制组提交完成后才登记 Condition，按捕获时保存的引用获取组内控制任务。
TaskInfo* GetCaptureConditionControlTask(
    const Device* const dev, const CaptureConditionTaskInfo& conditionInfo, const uint32_t index)
{
    const CaptureTaskRef& taskRef = conditionInfo.controlTaskRefs[index];
    return dev->GetTaskFactory()->GetTask(
        static_cast<int32_t>(taskRef.streamId), static_cast<uint16_t>(taskRef.taskId));
}

static_assert(
    sizeof(CaptureTransferTargetParam) == 2U * sizeof(uint64_t),
    "Capture transfer target table entries must remain 16 bytes");

static rtError_t ResolveCaptureTaskRef(
    const TaskInfo* const taskInfo, const CaptureTaskRef taskRef, LogicSq*& sourceLogicSq, LogicSq*& targetLogicSq,
    uint32_t& targetHwPos);
static void ConstructCaptureGotoFc(
    const LogicSq* const sourceLogicSq, const LogicSq* const targetLogicSq, const uint32_t targetHwPos,
    RtStarsCaptureConditionTransferFc& fc);
static void ConstructCaptureConditionJumpBackBaseFc(
    const uint64_t devAddr, const LogicSq* const trueSourceLogicSq, const LogicSq* const trueTargetLogicSq,
    const uint32_t trueTargetHwPos, RtStarsCaptureConditionJumpBackTransferFc& fc);
static void FillNopInstructions(void* const addr, const uint64_t size);

static rtError_t GetCondTaskTotalSqAndModelCount(CondHandle* condHandle, uint64_t& totalSqCount, uint64_t& modelCount)
{
    std::vector<Model*>& subModels = condHandle->GetSubCaptureModels();
    modelCount = subModels.size();

    totalSqCount = 0U;
    for (Model* subModel : subModels) {
        const auto* const captureModel = dynamic_cast<const CaptureModel*>(subModel);
        NULL_PTR_RETURN(captureModel, RT_ERROR_MODEL_NULL);
        // 已平铺的主流和级联后继不在入口集合中。
        totalSqCount += static_cast<uint64_t>(captureModel->GetHeadLogicSqs().size());
    }

    return RT_ERROR_NONE;
}

static rtError_t CondTaskFuncCallDevMemAlloc(TaskInfo* taskInfo, CondHandle* condHandle)
{
    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    void* devMem = nullptr;
    Stream* const stream = taskInfo->stream;
    const Device* dev = stream->Device_();
    uint64_t totalSqCount = 0U;
    uint64_t modelCount = 0U;
    rtError_t ret = GetCondTaskTotalSqAndModelCount(condHandle, totalSqCount, modelCount);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    const uint64_t sqDataCount = std::max<uint64_t>(totalSqCount, 1U);

    // 每个分支入口及公共 PH 各占一个目标项。
    // 1:1 布局只保留未命中时的后继目标，目标表只有一项。
    const uint64_t transferTargetsSize =
        (taskInfo->sqeNum > 1U ? 1U : modelCount + 1U) * sizeof(CaptureTransferTargetParam);
    /* totalSqCount * 2U + modelCount * 3U 为了存储条件算子用到的几个dev地址，含义见下文注释 */
    // SQ 数据至少预留一项，另外分配目标表、DFX 和对齐空间。
    const uint64_t allocSize = (sqDataCount * 2U + modelCount * 3U) * sizeof(uint64_t) + transferTargetsSize +
                               TS_STARS_COND_DFX_SIZE + static_cast<uint64_t>(FUNC_CALL_INSTR_ALIGN_SIZE);
    ret = dev->Driver_()->DevMemAllocWithBackupFlag(
        &devMem, allocSize, RT_MEMORY_DDR, dev->Id_(), DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "alloc func call memory failed, retCode=%#x, size=%" PRIu64 "(bytes), device_id=%u", ret,
            condTaskInfo->funCallMemSize, dev->Id_());
        return ret;
    }

    condTaskInfo->baseFuncCallDevMem = devMem;

    // instr addr should align to 256b
    if ((RtPtrToPtr<uintptr_t, void*>(devMem) & 0xFFULL) != 0ULL) {
        // 2 ^ 8 is 256 align
        const uintptr_t devMemAlign = (((RtPtrToPtr<uintptr_t, void*>(devMem)) >> 8U) + 1UL) << 8U;
        devMem = RtPtrToPtr<void*, const uintptr_t>(devMemAlign);
    }
    /* 从第一个模型到最后一个，依次存放每个模型sqlistAddr的首地址 */
    const uint64_t totalModelSize = modelCount * sizeof(uint64_t);
    const uint64_t totalSqSize = sqDataCount * sizeof(uint64_t);
    condTaskInfo->headSqArrPtrArrSvmMem = RtValueToPtr<void*>(RtPtrToValue(devMem) + TS_STARS_COND_DFX_SIZE);
    /* 依次存放所有模型sqlist */
    condTaskInfo->headSqArrDataSvmMem =
        RtValueToPtr<void*>(RtPtrToValue(condTaskInfo->headSqArrPtrArrSvmMem) + totalModelSize);
    condTaskInfo->headSqArrDataSvmMemSize = totalSqSize;

    /* 依次存放每个模型sqcount */
    condTaskInfo->modelSqCountArrSvmMem =
        RtValueToPtr<void*>(RtPtrToValue(condTaskInfo->headSqArrDataSvmMem) + totalSqSize);

    /* 依次存放每个模型sqSvmlistAddr的首地址 */
    condTaskInfo->streamSvmPtrArrSvmMem =
        RtValueToPtr<void*>(RtPtrToValue(condTaskInfo->modelSqCountArrSvmMem) + totalModelSize);
    /* 依次存放所有模型sqSvmlist */
    condTaskInfo->streamSvmDataSvmMem =
        RtValueToPtr<void*>(RtPtrToValue(condTaskInfo->streamSvmPtrArrSvmMem) + totalModelSize);
    condTaskInfo->streamSvmDataSvmMemSize = totalSqSize;
    condTaskInfo->transferTargetsSvmMem =
        RtValueToPtr<void*>(RtPtrToValue(condTaskInfo->streamSvmDataSvmMem) + totalSqSize);
    condTaskInfo->transferTargetsSvmMemSize = static_cast<uint32_t>(transferTargetsSize);

    return RT_ERROR_NONE;
}

static rtError_t AllocCondTaskFuncCallMem(TaskInfo* taskInfo)
{
    void* devMem = nullptr;
    Stream* const stream = taskInfo->stream;
    const Device* dev = stream->Device_();

    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    const uint64_t allocSize = condTaskInfo->funCallMemSize + TS_STARS_COND_DFX_SIZE +
                               COND_TASK_RESV_LEN_FOR_COND_EXECUTE + static_cast<uint64_t>(FUNC_CALL_INSTR_ALIGN_SIZE);
    const rtError_t ret = dev->Driver_()->DevMemAllocWithBackupFlag(
        &devMem, allocSize, RT_MEMORY_DDR, dev->Id_(), DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "alloc func call memory failed, retCode=%#x, size=%" PRIu64 "(bytes), device_id=%u", ret,
            condTaskInfo->funCallMemSize, dev->Id_());
        return ret;
    }

    condTaskInfo->baseFuncCallSvmMem = devMem;

    // instr addr should align to 256b
    if ((RtPtrToPtr<uintptr_t, void*>(devMem) & 0xFFULL) != 0ULL) {
        // 2 ^ 8 is 256 align
        const uintptr_t devMemAlign = (((RtPtrToPtr<uintptr_t, void*>(devMem)) >> 8U) + 1UL) << 8U;
        devMem = RtPtrToPtr<void*, const uintptr_t>(devMemAlign);
    }
    condTaskInfo->funcCallSvmMem = devMem;
    condTaskInfo->dfxPtr =
        RtValueToPtr<void*>(RtPtrToValue(condTaskInfo->funcCallSvmMem) + condTaskInfo->funCallMemSize);

    return RT_ERROR_NONE;
}

static uint64_t GetCaptureConditionFuncCallSize() { return sizeof(RtStarsCaptureConditionDynamicFc); }

rtError_t FreeFuncCallDevForCaptureCondTask(TaskInfo* const taskInfo)
{
    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    const auto dev = taskInfo->stream->Device_();
    rtError_t ret = RT_ERROR_NONE;

    if (condTaskInfo->funcCallHostMem != nullptr) {
        free(condTaskInfo->funcCallHostMem);
        condTaskInfo->funcCallHostMem = nullptr;
    }

    if (condTaskInfo->baseFuncCallDevMem != nullptr) {
        ret = dev->Driver_()->DevMemFree(condTaskInfo->baseFuncCallDevMem, dev->Id_());
        COND_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, "Free func call svm mem free failed,retCode=%#x,dev_id=%u.", ret, dev->Id_());
        condTaskInfo->baseFuncCallDevMem = nullptr;

        condTaskInfo->headSqArrPtrArrSvmMem = nullptr;
        condTaskInfo->headSqArrDataSvmMem = nullptr;
        condTaskInfo->headSqArrDataSvmMemSize = 0;
        condTaskInfo->modelSqCountArrSvmMem = nullptr;
        condTaskInfo->streamSvmPtrArrSvmMem = nullptr;
        condTaskInfo->streamSvmDataSvmMem = nullptr;
        condTaskInfo->streamSvmDataSvmMemSize = 0;
        condTaskInfo->transferTargetsSvmMem = nullptr;
        condTaskInfo->transferTargetsSvmMemSize = 0U;
    }

    return RT_ERROR_NONE;
}

rtError_t FreeFuncCallMemForCaptureCondTask(TaskInfo* const taskInfo)
{
    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    const auto dev = taskInfo->stream->Device_();
    rtError_t ret = RT_ERROR_NONE;

    if (condTaskInfo->baseFuncCallSvmMem != nullptr) {
        ret = dev->Driver_()->DevMemFree(condTaskInfo->baseFuncCallSvmMem, dev->Id_());
        COND_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, "Free func call svm mem free failed,retCode=%#x,dev_id=%u.", ret, dev->Id_());
        condTaskInfo->baseFuncCallSvmMem = nullptr;
        condTaskInfo->funcCallSvmMem = nullptr;
        condTaskInfo->dfxPtr = nullptr;
    }

    condTaskInfo->funCallMemSize = 0UL;
    (void)FreeFuncCallDevForCaptureCondTask(taskInfo);
    return RT_ERROR_NONE;
}

static rtError_t AllocCaptureConditionControlFuncCallMem(TaskInfo* taskInfo, const uint64_t funcCallSize)
{
    CaptureConditionControlTaskInfo* const controlInfo = &(taskInfo->u.captureConditionControlTask);
    void* devMem = nullptr;
    const Device* const dev = taskInfo->stream->Device_();
    const uint64_t allocSize = funcCallSize + FUNC_CALL_INSTR_ALIGN_SIZE;
    const rtError_t ret = dev->Driver_()->DevMemAllocWithBackupFlag(
        &devMem, allocSize, RT_MEMORY_DDR, dev->Id_(), DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP);
    COND_RETURN_ERROR(
        (ret != RT_ERROR_NONE) || (devMem == nullptr), RT_ERROR_MEMORY_ALLOCATION,
        "alloc capture condition control func call mem failed, retCode=%#x.", ret);
    controlInfo->baseFuncCallSvmMem = devMem;
    if ((RtPtrToPtr<uintptr_t, void*>(devMem) & 0xFFULL) != 0ULL) {
        const uintptr_t devMemAlign = (((RtPtrToPtr<uintptr_t, void*>(devMem)) >> 8U) + 1UL) << 8U;
        devMem = RtPtrToPtr<void*, const uintptr_t>(devMemAlign);
    }
    controlInfo->funcCallSvmMem = devMem;
    controlInfo->funCallMemSize = funcCallSize;

    // 先填 NOP，物理绑定后原地重建，保持 SQE 引用的 FC 地址不变。
    std::vector<uint32_t> nopInstr(funcCallSize / sizeof(uint32_t), 0U);
    for (uint32_t& instr : nopInstr) {
        RtStarsCondOpNop nop = {};
        ConstructNop(nop);
        instr = *RtPtrToPtr<uint32_t*>(&nop);
    }
    return dev->Driver_()->MemCopySync(
        controlInfo->funcCallSvmMem, controlInfo->funCallMemSize, nopInstr.data(), controlInfo->funCallMemSize,
        RT_MEMCPY_HOST_TO_DEVICE);
}

rtError_t CaptureConditionGotoTaskInit(TaskInfo* taskInfo, CondHandle* condHandle, const uint32_t branchIndex)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->typeName = "CAPTURE_CONDITION_GOTO";
    taskInfo->type = TS_TASK_TYPE_CAPTURE_CONDITION_GOTO;
    taskInfo->taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    taskInfo->sqeNum = 1U;
    CaptureConditionControlTaskInfo* const controlInfo = &(taskInfo->u.captureConditionControlTask);
    controlInfo->condHandle = condHandle;
    controlInfo->branchIndex = branchIndex;
    controlInfo->trueTarget = {UINT32_MAX, UINT32_MAX};
    controlInfo->falseTarget = {UINT32_MAX, UINT32_MAX};
    return AllocCaptureConditionControlFuncCallMem(taskInfo, sizeof(RtStarsCaptureConditionTransferFc));
}

rtError_t CaptureConditionJumpBackTaskInit(TaskInfo* taskInfo, CondHandle* condHandle)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->typeName = "CAPTURE_CONDITION_JUMP_BACK";
    taskInfo->type = TS_TASK_TYPE_CAPTURE_CONDITION_JUMP_BACK;
    taskInfo->taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    taskInfo->sqeNum = 1U;
    CaptureConditionControlTaskInfo* const controlInfo = &(taskInfo->u.captureConditionControlTask);
    controlInfo->condHandle = condHandle;
    controlInfo->branchIndex = 0U;
    controlInfo->trueTarget = {UINT32_MAX, UINT32_MAX};
    controlInfo->falseTarget = {UINT32_MAX, UINT32_MAX};
    return AllocCaptureConditionControlFuncCallMem(taskInfo, sizeof(RtStarsCaptureConditionJumpBackTransferFc));
}

void CaptureConditionControlTaskUnInit(TaskInfo* const taskInfo)
{
    CaptureConditionControlTaskInfo* const controlInfo = &(taskInfo->u.captureConditionControlTask);
    if (controlInfo->baseFuncCallSvmMem != nullptr) {
        const Device* const dev = taskInfo->stream->Device_();
        (void)dev->Driver_()->DevMemFree(controlInfo->baseFuncCallSvmMem, dev->Id_());
        controlInfo->baseFuncCallSvmMem = nullptr;
        controlInfo->funcCallSvmMem = nullptr;
    }
    controlInfo->funCallMemSize = 0UL;
}

static rtError_t AllocJumpBackFuncCallMemForCaptureCondTask(TaskInfo* taskInfo)
{
    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    void* devMem = nullptr;
    condTaskInfo->jumpBackFunCallMemSize = sizeof(RtStarsCaptureConditionJumpBackTransferFc);
    const Device* dev = taskInfo->stream->Device_();
    const uint64_t allocSize = condTaskInfo->jumpBackFunCallMemSize + FUNC_CALL_INSTR_ALIGN_SIZE;
    const rtError_t ret = dev->Driver_()->DevMemAllocWithBackupFlag(
        &devMem, allocSize, RT_MEMORY_DDR, dev->Id_(), DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP);
    COND_RETURN_ERROR(
        (ret != RT_ERROR_NONE) || (devMem == nullptr), RT_ERROR_MEMORY_ALLOCATION,
        "alloc jumpBack func call mem failed, retCode=%#x.", ret);
    condTaskInfo->jumpBackBaseFuncCallSvmMem = devMem;
    if ((RtPtrToPtr<uintptr_t, void*>(devMem) & 0xFFULL) != 0ULL) {
        const uintptr_t devMemAlign = (((RtPtrToPtr<uintptr_t, void*>(devMem)) >> 8U) + 1UL) << 8U;
        devMem = RtPtrToPtr<void*, const uintptr_t>(devMemAlign);
    }
    condTaskInfo->jumpBackFuncCallSvmMem = devMem;
    return RT_ERROR_NONE;
}

static void InitCaptureConditionTaskInfo(TaskInfo* taskInfo, CondHandle* condHandle)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->typeName = "CONDITIONAL_NODE";
    taskInfo->type = TS_TASK_TYPE_CAPTURE_CONDITION;
    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    condTaskInfo->condHandle = condHandle;
    condTaskInfo->modelRIArray = nullptr;
    condTaskInfo->defaultTarget = {UINT32_MAX, UINT32_MAX};
    condTaskInfo->controlTaskRefs = nullptr;
    condTaskInfo->controlTaskCount = 0U;
    condTaskInfo->branchTargets = nullptr;
    condTaskInfo->branchTargetCount = 0U;
    condTaskInfo->jumpBackBaseFuncCallSvmMem = nullptr;
    condTaskInfo->jumpBackFuncCallSvmMem = nullptr;
    condTaskInfo->jumpBackFunCallMemSize = 0U;
    condTaskInfo->funCallMemSize = GetCaptureConditionFuncCallSize();
}

static rtError_t AllocCaptureConditionTaskResources(TaskInfo* taskInfo, CondHandle* condHandle)
{
    CaptureConditionTaskInfo* const condTaskInfo = &taskInfo->u.captureConditionTask;
    const rtError_t error = AllocCondTaskFuncCallMem(taskInfo);
    ERROR_RETURN(error, "alloc condition task func call mem failed, retCode=%#x.", error);

    const std::vector<Model*>& subModels = condHandle->GetSubCaptureModels();
    rtModel_t* modelRIArray = new (std::nothrow) rtModel_t[subModels.size()];
    COND_RETURN_AND_MSG_OUTER(
        modelRIArray == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, subModels.size() * sizeof(rtModel_t),
        "new");
    for (size_t i = 0U; i < subModels.size(); ++i) {
        if (subModels[i] == nullptr) {
            DELETE_A(modelRIArray);
            return RT_ERROR_MODEL_NULL;
        }
        modelRIArray[i] = static_cast<rtModel_t>(subModels[i]->GetInnerHandle());
    }
    condTaskInfo->modelRIArray = modelRIArray;
    return RT_ERROR_NONE;
}

rtError_t CaptureConditionTaskInit(TaskInfo* taskInfo, CondHandle* condHandle)
{
    InitCaptureConditionTaskInfo(taskInfo, condHandle);
    CaptureConditionTaskInfo* const condTaskInfo = &taskInfo->u.captureConditionTask;
    // 分支顺序与 CondHandle 的子模型顺序一致，入口由 EndCapture 填写。
    condTaskInfo->branchTargetCount = static_cast<uint32_t>(condHandle->GetSubCaptureModels().size());
    condTaskInfo->branchTargets = new (std::nothrow) CaptureTaskRef[condTaskInfo->branchTargetCount];
    COND_RETURN_AND_MSG_OUTER(
        condTaskInfo->branchTargets == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(CaptureTaskRef) * condTaskInfo->branchTargetCount, "new");
    for (uint32_t i = 0U; i < condTaskInfo->branchTargetCount; ++i) {
        condTaskInfo->branchTargets[i] = {UINT32_MAX, UINT32_MAX};
    }

    // 组内不含 Condition，固定以 PH 结尾： IF单分支只有1个 [PH]，WHILE 为 [JumpBack, PH]，其他为[n*GoTo, PH]。
    const rtCondTaskType_t condType = condHandle->GetCondType();
    condTaskInfo->controlTaskCount = 1U;
    if (((condType == RT_COND_TASK_TYPE_IF) && (condTaskInfo->branchTargetCount > 1U)) ||
        (condType == RT_COND_TASK_TYPE_SWITCH)) {
        condTaskInfo->controlTaskCount += condTaskInfo->branchTargetCount;
    } else if (condType == RT_COND_TASK_TYPE_WHILE) {
        condTaskInfo->controlTaskCount += 1U;
    }
    condTaskInfo->controlTaskRefs = new (std::nothrow) CaptureTaskRef[condTaskInfo->controlTaskCount];
    COND_RETURN_AND_MSG_OUTER(
        condTaskInfo->controlTaskRefs == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(CaptureTaskRef) * condTaskInfo->controlTaskCount, "new");
    for (uint32_t i = 0U; i < condTaskInfo->controlTaskCount; ++i) {
        condTaskInfo->controlTaskRefs[i] = {UINT32_MAX, UINT32_MAX};
    }
    taskInfo->sqeNum = 1U;

    return AllocCaptureConditionTaskResources(taskInfo, condHandle);
}

rtError_t CaptureOneToOneConditionTaskInit(TaskInfo* taskInfo, CondHandle* condHandle)
{
    InitCaptureConditionTaskInfo(taskInfo, condHandle);
    CaptureConditionTaskInfo* const condTaskInfo = &taskInfo->u.captureConditionTask;
    taskInfo->sqeNum =
        (condHandle->GetCondType() == RT_COND_TASK_TYPE_WHILE) ? COND_TASK_WHILE_SQE_NUM : COND_TASK_IF_SWITCH_SQE_NUM;

    Notify* notify = condHandle->GetSubModelNotify();
    COND_RETURN_ERROR((notify == nullptr), RT_ERROR_NOTIFY_NULL, "Sub model end graph notify is null.");

    condTaskInfo->notifyId = notify->GetNotifyId();
    condTaskInfo->notifyTimeout = MAX_UINT32_NUM;
    if (condHandle->GetCondType() == RT_COND_TASK_TYPE_WHILE) {
        // 申请while条件算子中第二个条件算子任务，用于判断是否继续执行while子模型
        const rtError_t ret = AllocJumpBackFuncCallMemForCaptureCondTask(taskInfo);
        ERROR_RETURN(ret, "alloc jumpBack func call mem failed, retCode=%#x.", ret);
    }
    return AllocCaptureConditionTaskResources(taskInfo, condHandle);
}

rtError_t GetCondTaskParams(const TaskInfo* const taskInfo, rtTaskParams* const params)
{
    const CaptureConditionTaskInfo* const condTaskInfo = &(taskInfo->u.captureConditionTask);
    CondHandle* const condHandle = condTaskInfo->condHandle;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        condHandle, RT_ERROR_INVALID_VALUE, "Obtaining the Condition task parameters");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        condTaskInfo->modelRIArray, RT_ERROR_INVALID_VALUE, "Obtaining the Condition task parameters");
    params->type = RT_TASK_COND;
    params->condTaskParams.handle = static_cast<rtCondHandle_t>(condHandle->GetInnerHandle());
    params->condTaskParams.type = condHandle->GetCondType();
    params->condTaskParams.size = condHandle->GetCondSize();
    params->condTaskParams.modelRIArray = condTaskInfo->modelRIArray;
    return RT_ERROR_NONE;
}

void CaptureConditionTaskUnInit(TaskInfo* const taskInfo)
{
    (void)FreeFuncCallMemForCaptureCondTask(taskInfo);

    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    DELETE_A(condTaskInfo->modelRIArray);
    // 1:1 布局的 WHILE 在 Condition 任务内持有 JumpBack 指令内存，在此释放。
    // 平铺布局的 JumpBack 是独立任务，由其自身释放；此处指针为空。
    if (condTaskInfo->jumpBackBaseFuncCallSvmMem != nullptr) {
        const auto dev = taskInfo->stream->Device_();
        (void)dev->Driver_()->DevMemFree(condTaskInfo->jumpBackBaseFuncCallSvmMem, dev->Id_());
        condTaskInfo->jumpBackBaseFuncCallSvmMem = nullptr;
        condTaskInfo->jumpBackFuncCallSvmMem = nullptr;
        condTaskInfo->jumpBackFunCallMemSize = 0;
    }
    DELETE_A(condTaskInfo->controlTaskRefs);
    condTaskInfo->controlTaskCount = 0U;
    DELETE_A(condTaskInfo->branchTargets);
    condTaskInfo->branchTargetCount = 0U;
}

rtError_t CheckCondTaskParamsSize(rtCondTaskParams params)
{
    RT_LOG(
        RT_LOG_DEBUG, "condition type=%s, condition size=%u", CondTaskTypeToString(params.type).c_str(), params.size);
    switch (params.type) {
        case RT_COND_TASK_TYPE_IF:
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
                (params.size != RT_COND_NUMBER_ONE) && (params.size != RT_COND_NUMBER_TWO), RT_ERROR_INVALID_VALUE,
                "Verifying the number of parameters of a conditional task", params.size, "1 or 2");
            return RT_ERROR_NONE;
        case RT_COND_TASK_TYPE_WHILE:
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
                params.size != RT_COND_NUMBER_ONE, RT_ERROR_INVALID_VALUE,
                "Verifying the number of parameters of a conditional task", params.size, "1");
            return RT_ERROR_NONE;
        case RT_COND_TASK_TYPE_SWITCH:
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
                params.size == RT_COND_NUMBER_ZERO, RT_ERROR_INVALID_VALUE,
                "Verifying the number of parameters of a conditional task", params.size, "greater than 0");
            return RT_ERROR_NONE;
        default:
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
                true, RT_ERROR_INVALID_VALUE, "Verifying the number of parameters of a conditional task",
                CondTaskTypeToString(params.type), "params.type",
                "[0, " + std::to_string(RT_COND_TASK_TYPE_SWITCH) + "]");
    }
}

rtError_t PostProcCaptureConditionTask(
    CondHandle* condHandle, Stream* const stm, const uint16_t taskId, const int32_t conditionStreamId)
{
    // 存储stream id, task id, handle到父capture model中
    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(condHandle->GetParentModel());
    NULL_PTR_RETURN(captureModel, RT_ERROR_MODEL_NULL);

    const rtError_t error = captureModel->StoreCondHandleTaskInfo(conditionStreamId, taskId, condHandle);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    RT_LOG(
        RT_LOG_INFO, "capture model condition task submit, origin stream_id=%d, stream_id=%d, task_id=%u", stm->Id_(),
        conditionStreamId, taskId);
    return RT_ERROR_NONE;
}

static void ConstructCapCondIfSelectBranch(const uint64_t offset, RtStarsCapCondSelectBranchFc& selectBranch)
{
    constexpr rtStarsCondIsaRegister_t r0 = RT_STARS_COND_ISA_REGISTER_R0;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3;
    constexpr rtStarsCondIsaRegister_t r5 = RT_STARS_COND_ISA_REGISTER_R5;

    ConstructBranch(
        r2, r0, RT_STARS_COND_ISA_BRANCH_FUNC3_BNE, static_cast<uint8_t>(offset), selectBranch.branchFirstModel);
    ConstructOpImmAndi(r5, r5, 1U, RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI, selectBranch.setSecondTargetIndex);
    ConstructBranch(
        r5, r3, RT_STARS_COND_ISA_BRANCH_FUNC3_BLTU, static_cast<uint8_t>(offset), selectBranch.branchSecondModel);
}

static void ConstructCapCondWhileSelectBranch(const uint64_t offset, RtStarsCapCondSelectBranchFc& selectBranch)
{
    constexpr rtStarsCondIsaRegister_t r0 = RT_STARS_COND_ISA_REGISTER_R0;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;

    ConstructBranch(
        r2, r0, RT_STARS_COND_ISA_BRANCH_FUNC3_BNE, static_cast<uint8_t>(offset), selectBranch.branchFirstModel);
}

static void ConstructCapCondSwitchSelectBranch(const uint64_t offset, RtStarsCapCondSelectBranchFc& selectBranch)
{
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3;

    ConstructBranch(
        r2, r3, RT_STARS_COND_ISA_BRANCH_FUNC3_BLTU, static_cast<uint8_t>(offset), selectBranch.branchFirstModel);
}

static void ConstructCaptureConditionSelectBranch(
    const rtCondTaskType_t condType, const uint64_t offset, RtStarsCapCondSelectBranchFc& selectBranch)
{
    switch (condType) {
        case RT_COND_TASK_TYPE_IF: {
            ConstructCapCondIfSelectBranch(offset, selectBranch);
        } break;

        case RT_COND_TASK_TYPE_WHILE: {
            ConstructCapCondWhileSelectBranch(offset, selectBranch);
        } break;

        case RT_COND_TASK_TYPE_SWITCH: {
            ConstructCapCondSwitchSelectBranch(offset, selectBranch);
        } break;

        default:
            RT_LOG(RT_LOG_EVENT, "unsupported condType=%s.", CondTaskTypeToString(condType).c_str());
            break;
    }
}

static void ConstructCaptureConditionInitialResolveFc(
    const rtCondTaskType_t condType, const uint64_t devAddr, const uint64_t modelCount,
    const uint64_t defaultTargetIndex, const uint64_t storeParaOffset, const uint64_t noMatchOffset,
    RtStarsCaptureConditionInitialResolveFc& resolve)
{
    // 三种条件分支共用selectBranch，while、switch部分指令用不上，填nop
    FillNopInstructions(&resolve.selectBranch, sizeof(resolve.selectBranch));
    constexpr rtStarsCondIsaRegister_t r0 = RT_STARS_COND_ISA_REGISTER_R0;
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3;
    constexpr rtStarsCondIsaRegister_t r5 = RT_STARS_COND_ISA_REGISTER_R5;

    ConstructLoadImm(r2, devAddr, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD, resolve.loadDevAddr);
    const rtStarsCondIsaRegister_t indexSource = (condType == RT_COND_TASK_TYPE_SWITCH) ? r2 : r0;
    ConstructOpImmAndi(indexSource, r5, 0U, RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI, resolve.initOrCopyTargetIndex);
    ConstructLHWI(r3, modelCount, resolve.lhwiModelCount);
    ConstructLLWI(r3, modelCount, resolve.llwiModelCount);
    ConstructSetJumpPcFc(r1, storeParaOffset, resolve.jumpPcToStorePara);
    ConstructCaptureConditionSelectBranch(condType, storeParaOffset, resolve.selectBranch);

    // 未命中时跳过 ModelExecute。后继目标下标在 1:1 布局为 0，在平铺布局为分支数。
    ConstructLHWI(r5, defaultTargetIndex, resolve.lhwiPhIndex);
    ConstructLLWI(r5, defaultTargetIndex, resolve.llwiPhIndex);
    ConstructSetJumpPcFc(r1, noMatchOffset, resolve.jumpPcToLoadTarget);
    ConstructBranch(
        r0, r0, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, static_cast<uint8_t>(noMatchOffset & 0xFU),
        resolve.branchToLoadTarget);
}

static void ConstructCaptureConditionLoadTarget(
    const uint64_t targetsAddr, RtStarsCaptureConditionLoadTargetFc& loadTarget)
{
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3;
    constexpr rtStarsCondIsaRegister_t r4 = RT_STARS_COND_ISA_REGISTER_R4;
    constexpr rtStarsCondIsaRegister_t r5 = RT_STARS_COND_ISA_REGISTER_R5;

    // 每项目标参数固定16字节，R5 保持最终 targetIndex，R1/R4 分别保存跳转值和执行次数地址。
    // R5: 待执行target的数组下标
    ConstructOpImmSlli(
        r5, r4, 4U, RT_STARS_COND_ISA_OP_IMM_FUNC3_SLLI, RT_STARS_COND_ISA_OP_IMM_FUNC7_SLLI,
        loadTarget.slliTargetIndex);
    // 加载target数组的地址
    ConstructLHWI(r3, targetsAddr, loadTarget.lhwiTargetsAddr);
    ConstructLLWI(r3, targetsAddr, loadTarget.llwiTargetsAddr);
    // 根据偏移找到待执行的target地址，存在R3中
    ConstructOpOp(r3, r4, r3, RT_STARS_COND_ISA_OP_FUNC3_ADD, RT_STARS_COND_ISA_OP_FUNC7_ADD, loadTarget.addTargetAddr);
    // 把R3表示的地址的值，取8字节，加载到R1中，即rtsqid+hwPos
    ConstructLoad(r3, 0U, r1, RT_STARS_COND_ISA_LOAD_FUNC3_LDR, loadTarget.loadGotoValue);
    // 把R3 + 8U表示的地址的值，取8字节，加载到R4中，即svm地址
    ConstructLoad(r3, sizeof(uint64_t), r4, RT_STARS_COND_ISA_LOAD_FUNC3_LDR, loadTarget.loadExecutedTimesSvm);
    // R2 = R1 & 0x7FFU, 取到rtsqid
    ConstructOpImmAndi(r1, r2, 0x7FFU, RT_STARS_COND_ISA_OP_IMM_FUNC3_ANDI, loadTarget.extractTargetRtsqId);
}

static void ConstructCaptureConditionDynamicTransfer(
    const rtStarsCaptureCondFcPara_t& para, const uint64_t sameRtsqOffset, const uint64_t endOffset,
    RtStarsCaptureConditionDynamicTransferFc& transfer)
{
    constexpr rtStarsCondIsaRegister_t r0 = RT_STARS_COND_ISA_REGISTER_R0;
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1; // gotoValue
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2; // targetRtsqId
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3; // address/jump scratch
    constexpr rtStarsCondIsaRegister_t r4 = RT_STARS_COND_ISA_REGISTER_R4; // executedTimesSvm
    constexpr rtStarsCondIsaRegister_t r5 = RT_STARS_COND_ISA_REGISTER_R5; // value/scratch

    // 非平铺分支由 ModelExecute 激活，非法目标表示顺序执行后续 NotifyWait。
    ConstructLHWI(r5, UINT64_MAX, transfer.lhwiInvalidTarget);
    ConstructLLWI(r5, UINT64_MAX, transfer.llwiInvalidTarget);
    ConstructSetJumpPcFc(r3, endOffset, transfer.jumpPcToSkipTransfer);
    ConstructBranch(
        r1, r5, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, static_cast<uint8_t>(endOffset & 0xFU),
        transfer.branchToSkipTransfer);

    // R1: rtsqid+hwPos
    // R2: 取到rtsqid
    // R4: svm地址
    ConstructLHWI(r5, para.srcRtsqId, transfer.lhwiSrcRtsqId);
    ConstructLLWI(r5, para.srcRtsqId, transfer.llwiSrcRtsqId);
    ConstructSetJumpPcFc(r3, sameRtsqOffset, transfer.jumpPcToSameRtsq);
    ConstructBranch(
        r2, r5, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, static_cast<uint8_t>(sameRtsqOffset & 0xFU),
        transfer.branchToSameRtsq);

    // 跨 RTSQ 时按 targetRtsqId 查询已由 SQ/CQ 资源池维护的寄存器虚拟地址表。
    ConstructOpImmSlli(
        r2, r5, 3U, RT_STARS_COND_ISA_OP_IMM_FUNC3_SLLI, RT_STARS_COND_ISA_OP_IMM_FUNC7_SLLI,
        transfer.slliSqVirtualOffset);
    ConstructLHWI(r3, para.sqVirtualAddr, transfer.lhwiSqVirtualArr);
    ConstructLLWI(r3, para.sqVirtualAddr, transfer.llwiSqVirtualArr);
    ConstructOpOp(
        r3, r5, r3, RT_STARS_COND_ISA_OP_FUNC3_ADD, RT_STARS_COND_ISA_OP_FUNC7_ADD, transfer.addSqVirtualAddr);
    ConstructLoad(r3, 0U, r3, RT_STARS_COND_ISA_LOAD_FUNC3_LDR, transfer.loadSqVirtualAddr);
    ConstructSwitchDisableStreamFcI(r3, transfer.disableTargetSq);
    ConstructGotoR(r1, r5, transfer.moveToOtherSqHead);

    // executedTimesSvm 地址来自目标项，必须按寄存器地址完成 Load/Add/Store。
    ConstructLoad(r4, 0U, r5, RT_STARS_COND_ISA_LOAD_FUNC3_LDR, transfer.loadExecutedTimes);
    ConstructOpImmAndi(r5, r5, 1U, RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI, transfer.addExecutedTimes);
    ConstructStore(r4, r5, 0U, RT_STARS_COND_ISA_STORE_FUNC3_SH, transfer.storeExecutedTimes);
    ConstructActiveR(r1, r5, transfer.activeTargetSq);
    ConstructDeActiveI(r5, para.srcRtsqId, transfer.deactiveCurrentSq);
    ConstructSetJumpPcFc(r3, endOffset, transfer.jumpPcToEnd);
    ConstructBranch(
        r0, r0, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, static_cast<uint8_t>(endOffset & 0xFU), transfer.branchToEnd);

    ConstructGotoR(r1, r5, transfer.moveToCurSqHead);
    ConstructNop(transfer.end);
}

static rtError_t ReConstructOneToOneCaptureConditionTask(TaskInfo* const taskInfo)
{
    CaptureConditionTaskInfo* const info = &taskInfo->u.captureConditionTask;
    Stream* const stream = taskInfo->stream;
    Driver* const drv = stream->Device_()->Driver_();
    if (info->condHandle->GetCondType() == RT_COND_TASK_TYPE_WHILE) {
        LogicSq* const source = stream->GetLogicSqByPos(taskInfo->pos);
        RtStarsCaptureConditionJumpBackTransferFc fc = {};
        ConstructCaptureConditionJumpBackBaseFc(
            RtPtrToValue(info->condHandle->GetDevAddr()), source, source, stream->GetHwPosByPos(taskInfo->pos), fc);
        const rtError_t error = drv->MemCopySync(
            info->jumpBackFuncCallSvmMem, info->jumpBackFunCallMemSize, &fc, sizeof(fc), RT_MEMCPY_HOST_TO_DEVICE);
        ERROR_RETURN(error, "Copy condition jump back func call failed, retCode=%#x.", error);
    }

    return RT_ERROR_NONE;
}

static rtError_t ConstructCaptureCondTaskFc(TaskInfo* const taskInfo, rtStarsCaptureCondFcPara_t& para)
{
    CaptureConditionTaskInfo* const condTaskInfo = &(taskInfo->u.captureConditionTask);
    COND_RETURN_ERROR(
        condTaskInfo->funCallMemSize != GetCaptureConditionFuncCallSize(), RT_ERROR_INVALID_VALUE,
        "invalid condition func call size, actual_size=%" PRIu64 ", expected_size=%" PRIu64 ".",
        condTaskInfo->funCallMemSize, GetCaptureConditionFuncCallSize());
    FillNopInstructions(condTaskInfo->funcCallHostMem, condTaskInfo->funCallMemSize);

    // 固定 FC 布局；各分支和 PH 的物理目标从设备参数表读取。
    auto* const fc = RtPtrToPtr<RtStarsCaptureConditionDynamicFc*>(condTaskInfo->funcCallHostMem);
    const uint64_t storeParaOffset = offsetof(RtStarsCaptureConditionDynamicFc, lhwiTargetIndexAddr) / sizeof(uint32_t);
    const uint64_t modelExecuteOffset = offsetof(RtStarsCaptureConditionDynamicFc, modelExecute) / sizeof(uint32_t);
    const uint64_t loadTargetOffset = offsetof(RtStarsCaptureConditionDynamicFc, loadTarget) / sizeof(uint32_t);
    const uint64_t sameRtsqOffset =
        offsetof(RtStarsCaptureConditionDynamicFc, transfer.moveToCurSqHead) / sizeof(uint32_t);
    const uint64_t endOffset = offsetof(RtStarsCaptureConditionDynamicFc, transfer.end) / sizeof(uint32_t);

    const rtCondTaskType_t condType = condTaskInfo->condHandle->GetCondType();
    ConstructCaptureConditionInitialResolveFc(
        condType, para.devAddr, para.modelCount, taskInfo->sqeNum > 1U ? 0U : para.modelCount, storeParaOffset,
        loadTargetOffset, fc->firstResolve);
    // ModelExecute 会覆盖寄存器；用任务参数区的第4个槽保存本次选中的分支，避免重新读取条件值。
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1;
    constexpr rtStarsCondIsaRegister_t r5 = RT_STARS_COND_ISA_REGISTER_R5;
    const uint64_t targetIndexAddr = para.dfxAddr + TS_STARS_COND_DFX_SIZE + 3U * sizeof(uint64_t);
    ConstructLHWI(r1, targetIndexAddr, fc->lhwiTargetIndexAddr);
    ConstructLLWI(r1, targetIndexAddr, fc->llwiTargetIndexAddr);
    ConstructStore(r1, r5, 0U, RT_STARS_COND_ISA_STORE_FUNC3_SD, fc->storeTargetIndex);
    ConstructCondStoreCurModelPara(
        para.dfxAddr, para.headSqArrPtrArrAddr, para.modelSqCountArrAddr, para.streamSvmPtrArrAddr, fc->storeModelPara);
    para.deltaOffset = modelExecuteOffset;
    rtStarsModelExeFuncCallPara_t modelPara = {};
    TransParaToModelExecuteFuncCallPara(para, modelPara);
    if (taskInfo->sqeNum > 1U) {
        // 1:1 布局命中后结束 FC，顺序执行 NotifyWait；未命中才查第 0 项。
        modelPara.endInstrDistance = static_cast<uint16_t>((endOffset - modelExecuteOffset) * sizeof(uint32_t));
    }
    ConstrucModelExeFuncCall(modelPara, fc->modelExecute);
    ConstructLoadImm(r5, targetIndexAddr, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD, fc->loadTargetIndex);
    ConstructCaptureConditionLoadTarget(para.transferTargetsAddr, fc->loadTarget);
    ConstructCaptureConditionDynamicTransfer(para, sameRtsqOffset, endOffset, fc->transfer);
    return RT_ERROR_NONE;
}

rtError_t ConstructCaptureCondTaskPara(TaskInfo* taskInfo, CondHandle* condHandle, rtStarsCaptureCondFcPara_t& para)
{
    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    Stream* stream = taskInfo->stream;
    Device* dev = stream->Device_();

    para.devAddr = RtPtrToValue(condHandle->GetDevAddr());
    LogicSq* const sourceLogicSq = stream->GetLogicSqByPos(taskInfo->pos);
    COND_RETURN_ERROR(
        sourceLogicSq == nullptr, RT_ERROR_INVALID_VALUE,
        "get condition source logic sq failed, stream_id=%d, task_id=%u, pos=%u.", stream->Id_(), taskInfo->id,
        taskInfo->pos);
    para.sqIdMemAddr = sourceLogicSq->GetSqIdMemAddr();
    para.srcRtsqId = sourceLogicSq->GetRtsqId();
    para.transferTargetsAddr = RtPtrToValue(condTaskInfo->transferTargetsSvmMem);
    para.headSqArrPtrArrAddr = RtPtrToValue(condTaskInfo->headSqArrPtrArrSvmMem);
    para.modelSqCountArrAddr = RtPtrToValue(condTaskInfo->modelSqCountArrSvmMem);
    para.modelCount = condHandle->GetSubCaptureModels().size();

    const DevProperties props = dev->GetDevProperties();
    para.sqFsmSelBasAddr = static_cast<uint64_t>(props.fsmSelBase);
    if (props.starsResourceAddrCalculateMethod ==
        StarsResourceAddrCalculateMethod::STARS_RESOURCE_ADDR_CALCULATE_BY_DEVICE_INFO) {
        const uint64_t chipAddr = dev->GetChipAddr();
        const uint64_t chipOffset = dev->GetChipOffset();
        const uint64_t dieOffset = dev->GetDieOffset();
        para.sqFsmSelBasAddr = para.sqFsmSelBasAddr + (chipOffset * static_cast<uint64_t>(dev->GetPhyChipId())) +
                               (dieOffset * static_cast<uint64_t>(dev->GetPhyDieId())) + chipAddr;
    }
    if (props.starsBaseMethod == StarsBaseMethod::STARS_BASE_CALCULATE_BY_DRIVER) {
        const uint64_t baseAddr = dev->GetStarsRegBaseAddr();
        if (baseAddr == 0ULL) {
            RT_LOG(RT_LOG_ERROR, "invalid baseAddr, device_id=%u.", dev->Id_());
            return RT_ERROR_DEVICE_INVALID;
        }
        para.sqFsmSelBasAddr = baseAddr + DAVID_SIMPLE_RTSQ_FSM_SEL_REG;
    }
    para.sqVirtualAddr = RtPtrToValue(dev->GetSqVirtualArrBaseAddr_());
    para.dfxAddr = RtPtrToValue(condTaskInfo->dfxPtr);
    para.sqHeadOffset = STARS_SIMPLE_SQ_HEAD_OFFSET;
    para.sqTailOffset = props.sqTailOffset;
    para.streamSvmPtrArrAddr = RtPtrToValue(condTaskInfo->streamSvmPtrArrSvmMem);
    // 用映射后的 hwPos 计算下一 head，源 task->pos 不是物理位置。
    uint32_t taskPos = stream->GetHwPosByPos(taskInfo->pos);
    const uint32_t sqDepth = sourceLogicSq->GetLogicSqDepth();
    const uint32_t nextTaskPos = taskPos + taskInfo->sqeNum;
    para.sqHeadNext = nextTaskPos % sqDepth;

    RT_LOG(
        RT_LOG_DEBUG,
        "devAddr=%#" PRIx64 ", sqIdMemAddr=%#" PRIx64 ", transferTargetsAddr=%#" PRIx64 ", "
        "srcRtsqId=%u, headSqArrPtrArrAddr=%#" PRIx64 ", "
        "modelSqCountArrAddr=%#" PRIx64 ", modelCount=%#" PRIx64 ", sqFsmSelBasAddr=%#" PRIx64 ", "
        "sqVirtualAddr=%#" PRIx64 ", dfxAddr=%#" PRIx64 ", sqHeadOffset=%u, sqTailOffset=%u, "
        "streamSvmPtrArrAddr=%#" PRIx64 ", deltaOffset=%#" PRIx64 ", sqHeadNext=%#" PRIx64 ".",
        para.devAddr, para.sqIdMemAddr, para.transferTargetsAddr, para.srcRtsqId, para.headSqArrPtrArrAddr,
        para.modelSqCountArrAddr, para.modelCount, para.sqFsmSelBasAddr, para.sqVirtualAddr, para.dfxAddr,
        para.sqHeadOffset, para.sqTailOffset, para.streamSvmPtrArrAddr, para.deltaOffset, para.sqHeadNext);

    return RT_ERROR_NONE;
}

static rtError_t BuildCaptureConditionTransferTargets(
    const TaskInfo* const taskInfo, std::vector<CaptureTransferTargetParam>& transferTargets)
{
    const CaptureConditionTaskInfo* const condTaskInfo = &taskInfo->u.captureConditionTask;
    const uint64_t modelCount = condTaskInfo->condHandle->GetSubCaptureModels().size();
    // 配套老2包是采用1:1平铺方案，conditional task是多sqe task（跳转task + notify wait + while jump back）。
    if (taskInfo->sqeNum > 1U) {
        // 命中后顺序进入 NotifyWait；未命中时跳过整个组合任务。
        LogicSq* const source = taskInfo->stream->GetLogicSqByPos(taskInfo->pos);
        NULL_PTR_RETURN(source, RT_ERROR_INVALID_VALUE);
        const uint32_t nextPos =
            (taskInfo->stream->GetHwPosByPos(taskInfo->pos) + taskInfo->sqeNum) % source->GetLogicSqDepth();
        transferTargets.push_back(
            {static_cast<uint64_t>(source->GetRtsqId()) | (static_cast<uint64_t>(nextPos) << 16U), 0U});
        return RT_ERROR_NONE;
    }
    rtError_t ret = RT_ERROR_NONE;
    // 保持既有错误路径：先刷新非主流参数表，再解析平铺主流和 PH 的最终物理位置。
    COND_RETURN_ERROR(
        condTaskInfo->branchTargetCount != modelCount, RT_ERROR_INVALID_VALUE,
        "condition branch target count mismatch, target_count=%u, model_count=%" PRIu64 ".",
        condTaskInfo->branchTargetCount, modelCount);
    transferTargets.reserve(modelCount + 1U); // 前面modelCount个分支，最后一个是PH任务
    for (uint32_t i = 0U; i <= condTaskInfo->branchTargetCount; ++i) {
        const CaptureTaskRef& taskRef =
            (i < condTaskInfo->branchTargetCount) ? condTaskInfo->branchTargets[i] : condTaskInfo->defaultTarget;
        LogicSq* sourceLogicSq = nullptr;
        LogicSq* targetLogicSq = nullptr;
        uint32_t targetHwPos = UINT32_MAX;
        ret = ResolveCaptureTaskRef(taskInfo, taskRef, sourceLogicSq, targetLogicSq, targetHwPos);
        COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
        COND_RETURN_ERROR(
            (targetLogicSq->GetRtsqId() > 0x7FFU) || (targetHwPos > UINT16_MAX), RT_ERROR_INVALID_VALUE,
            "invalid condition transfer target, branch_index=%u, rtsq_id=%u, hw_pos=%u.", i, targetLogicSq->GetRtsqId(),
            targetHwPos);
        const uint64_t gotoValue =
            static_cast<uint64_t>(targetLogicSq->GetRtsqId()) | (static_cast<uint64_t>(targetHwPos) << 16U);
        transferTargets.push_back({gotoValue, RtPtrToValue(targetLogicSq->GetExecutedTimesSvm())});
    }

    return RT_ERROR_NONE;
}

// 所有 LogicSq 绑定后，刷新子模型激活表和 Condition FC。
rtError_t ReConstructCaptureConditionTaskFc(TaskInfo* taskInfo, CondHandle* condHandle)
{
    // 重建辅助参数表，保留 SQE 引用的 funcCallSvmMem。
    (void)FreeFuncCallDevForCaptureCondTask(taskInfo);
    rtError_t ret = CondTaskFuncCallDevMemAlloc(taskInfo, condHandle);
    ERROR_RETURN(ret, "Alloc func call svm failed, retCode=%#x.", ret);

    Stream* stream = taskInfo->stream;
    Device* dev = stream->Device_();
    Driver* drv = dev->Driver_();

    std::vector<Model*>& subModels = condHandle->GetSubCaptureModels();
    const uint64_t modelCount = subModels.size();
    if (modelCount == 0U) {
        RT_LOG(RT_LOG_ERROR, "subCaptureModels is empty.");
        return RT_ERROR_INVALID_VALUE;
    }

    std::vector<uint64_t> headSqArrData;
    std::vector<uint64_t> modelSqCountArr;
    std::vector<uint64_t> streamSvmData;
    std::vector<uint64_t> headSqArrPtrArr;
    std::vector<uint64_t> streamSvmPtrArr;
    CaptureConditionTaskInfo* condTaskInfo = &(taskInfo->u.captureConditionTask);
    uint64_t totalSqCount = 0U;
    for (Model* subModel : subModels) {
        const auto* const captureModel = dynamic_cast<const CaptureModel*>(subModel);
        NULL_PTR_RETURN(captureModel, RT_ERROR_MODEL_NULL);
        const auto& headLogicSqs = captureModel->GetHeadLogicSqs();
        const uint64_t sqCount = static_cast<uint64_t>(headLogicSqs.size());
        modelSqCountArr.emplace_back(sqCount);

        for (LogicSq* const logicSq : headLogicSqs) {
            NULL_PTR_RETURN(logicSq, RT_ERROR_INVALID_VALUE);
            (void)headSqArrData.emplace_back(logicSq->GetRtsqId());
            (void)streamSvmData.emplace_back(RtPtrToValue(logicSq->GetExecutedTimesSvm()));
        }
        totalSqCount += sqCount;
    }

    // 零 SQ 时仍分配一项占位，实际激活数量保持为 0。
    if (headSqArrData.empty()) {
        headSqArrData.emplace_back(0U);
        streamSvmData.emplace_back(0U);
    }

    const uint64_t totalModelSize = modelCount * sizeof(uint64_t);
    const uint64_t totalSqSize = std::max<uint64_t>(totalSqCount, 1U) * sizeof(uint64_t);

    // 按子模型记录 SQ/执行计数数组的起点和数量。
    uint64_t sqDataAddr = RtPtrToValue(condTaskInfo->headSqArrDataSvmMem);
    uint64_t svmDataAddr = RtPtrToValue(condTaskInfo->streamSvmDataSvmMem);
    for (size_t i = 0U; i < modelCount; i++) {
        headSqArrPtrArr.emplace_back(
            (modelSqCountArr[i] == 0U) ? RtPtrToValue(condTaskInfo->headSqArrDataSvmMem) : sqDataAddr);
        streamSvmPtrArr.emplace_back(
            (modelSqCountArr[i] == 0U) ? RtPtrToValue(condTaskInfo->streamSvmDataSvmMem) : svmDataAddr);
        sqDataAddr += modelSqCountArr[i] * sizeof(uint64_t);
        svmDataAddr += modelSqCountArr[i] * sizeof(uint64_t);
    }

    condTaskInfo->funcCallHostMem = malloc(condTaskInfo->funCallMemSize);
    COND_RETURN_AND_MSG_OUTER(
        condTaskInfo->funcCallHostMem == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        condTaskInfo->funCallMemSize, "malloc");

    constexpr rtMemcpyKind_t kind = RT_MEMCPY_HOST_TO_DEVICE;
    ret = drv->MemCopySync(
        condTaskInfo->headSqArrPtrArrSvmMem, totalModelSize, headSqArrPtrArr.data(), totalModelSize, kind);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "H2D ptrArr failed, retCode=%#x.", ret);

    ret = drv->MemCopySync(condTaskInfo->headSqArrDataSvmMem, totalSqSize, headSqArrData.data(), totalSqSize, kind);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "H2D sqData failed, retCode=%#x.", ret);

    ret = drv->MemCopySync(
        condTaskInfo->modelSqCountArrSvmMem, totalModelSize, modelSqCountArr.data(), totalModelSize, kind);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "H2D countArr failed, retCode=%#x.", ret);

    ret = drv->MemCopySync(
        condTaskInfo->streamSvmPtrArrSvmMem, totalModelSize, streamSvmPtrArr.data(), totalModelSize, kind);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "H2D svmPtrArr failed, retCode=%#x.", ret);

    ret = drv->MemCopySync(condTaskInfo->streamSvmDataSvmMem, totalSqSize, streamSvmData.data(), totalSqSize, kind);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "H2D svmData failed, retCode=%#x.", ret);

    std::vector<CaptureTransferTargetParam> transferTargets;
    ret = BuildCaptureConditionTransferTargets(taskInfo, transferTargets);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    const uint64_t transferTargetsSize = transferTargets.size() * sizeof(CaptureTransferTargetParam);
    COND_RETURN_ERROR(
        transferTargetsSize != condTaskInfo->transferTargetsSvmMemSize, RT_ERROR_INVALID_VALUE,
        "condition transfer target size mismatch, actual_size=%" PRIu64 ", alloc_size=%u.", transferTargetsSize,
        condTaskInfo->transferTargetsSvmMemSize);
    ret = drv->MemCopySync(
        condTaskInfo->transferTargetsSvmMem, transferTargetsSize, transferTargets.data(), transferTargetsSize, kind);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "H2D transfer targets failed, retCode=%#x.", ret);

    rtStarsCaptureCondFcPara_t para = {};
    ret = ConstructCaptureCondTaskPara(taskInfo, condHandle, para);
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, ret,
        "construct cond task para failed, device_id=%u, stream_id=%d, task_id=%u, condtype=%s, retCode=%#x.",
        dev->Id_(), stream->Id_(), taskInfo->id, CondTaskTypeToString(condTaskInfo->condHandle->GetCondType()).c_str(),
        ret);

    ret = ConstructCaptureCondTaskFc(taskInfo, para);
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, ret,
        "construct cond task fc failed, device_id=%u, stream_id=%d, task_id=%u, condtype=%s, retCode=%#x.", dev->Id_(),
        stream->Id_(), taskInfo->id, CondTaskTypeToString(condTaskInfo->condHandle->GetCondType()).c_str(), ret);

    ret = drv->MemCopySync(
        condTaskInfo->funcCallSvmMem, condTaskInfo->funCallMemSize, condTaskInfo->funcCallHostMem,
        condTaskInfo->funCallMemSize, kind);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "H2D funcCall failed, retCode=%#x.", ret);

    // 兼容aclgraph stream解耦需求前的2包，condition node是多sqe task，更新while jumpback sqe
    if (taskInfo->sqeNum > 1U) {
        ret = ReConstructOneToOneCaptureConditionTask(taskInfo);
        COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    }

    RT_LOG(
        RT_LOG_INFO,
        "ReConstructCaptureConditionTaskFc success, type=" RT_ENUM_LOG_FORMAT("%d") ", modelCount=%" PRIu64 ".",
        RT_ENUM_LOG_VALUE(
            static_cast<int32_t>(condTaskInfo->condHandle->GetCondType()),
            RtCondTaskTypeToString(condTaskInfo->condHandle->GetCondType())),
        modelCount);
    return RT_ERROR_NONE;
}

static void FillNopInstructions(void* const addr, const uint64_t size)
{
    uint32_t* const instructions = RtPtrToPtr<uint32_t*>(addr);
    const uint64_t count = size / sizeof(uint32_t);
    for (uint64_t i = 0U; i < count; ++i) {
        RtStarsCondOpNop nop = {};
        ConstructNop(nop);
        instructions[i] = *RtPtrToPtr<uint32_t*>(&nop);
    }
}

// (streamId, taskId) -> TaskInfo::pos -> (LogicSq, hwPos)，目标可跨流、跨模型。
static rtError_t ResolveCaptureTaskRef(
    const TaskInfo* const taskInfo, const CaptureTaskRef taskRef, LogicSq*& sourceLogicSq, LogicSq*& targetLogicSq,
    uint32_t& targetHwPos)
{
    Device* const dev = taskInfo->stream->Device_();
    uint32_t sourceLogicSqId = UINT32_MAX;
    uint32_t sourceHwPos = UINT32_MAX;
    COND_RETURN_ERROR(
        !taskInfo->stream->GetHwPosByPos(taskInfo->pos, sourceLogicSqId, sourceHwPos), RT_ERROR_INVALID_VALUE,
        "resolve source control task position failed, stream_id=%d, task_id=%u, pos=%u.", taskInfo->stream->Id_(),
        taskInfo->id, taskInfo->pos);
    rtError_t ret = dev->GetLogicSqManage()->GetLogicSqById(sourceLogicSqId, sourceLogicSq);
    COND_RETURN_ERROR(
        (ret != RT_ERROR_NONE) || (sourceLogicSq == nullptr), RT_ERROR_INVALID_VALUE,
        "get source logic sq failed, logic_sq_id=%u.", sourceLogicSqId);

    Stream* targetStream = nullptr;
    (void)dev->GetStreamSqCqManage()->GetStreamById(taskRef.streamId, &targetStream);
    COND_RETURN_ERROR(
        targetStream == nullptr, RT_ERROR_STREAM_NULL, "get target stream failed, stream_id=%u.", taskRef.streamId);
    TaskInfo* const targetTask =
        dev->GetTaskFactory()->GetTask(static_cast<int32_t>(taskRef.streamId), static_cast<uint16_t>(taskRef.taskId));
    COND_RETURN_ERROR(
        targetTask == nullptr, RT_ERROR_TASK_NULL, "get target task failed, stream_id=%u, task_id=%u.",
        taskRef.streamId, taskRef.taskId);
    uint32_t targetLogicSqId = UINT32_MAX;
    COND_RETURN_ERROR(
        !targetStream->GetHwPosByPos(targetTask->pos, targetLogicSqId, targetHwPos), RT_ERROR_INVALID_VALUE,
        "resolve target control task position failed, stream_id=%u, task_id=%u, pos=%u.", taskRef.streamId,
        taskRef.taskId, targetTask->pos);
    ret = dev->GetLogicSqManage()->GetLogicSqById(targetLogicSqId, targetLogicSq);
    COND_RETURN_ERROR(
        (ret != RT_ERROR_NONE) || (targetLogicSq == nullptr), RT_ERROR_INVALID_VALUE,
        "get target logic sq failed, logic_sq_id=%u.", targetLogicSqId);
    return RT_ERROR_NONE;
}

// GOTO 和 JumpBack 共用的物理跳转编码；Condition 使用查表式跳转。
static void ConstructCaptureGotoFc(
    const LogicSq* const sourceLogicSq, const LogicSq* const targetLogicSq, const uint32_t targetHwPos,
    RtStarsCaptureConditionTransferFc& fc)
{
    FillNopInstructions(&fc, sizeof(fc));
    constexpr rtStarsCondIsaRegister_t r0 = RT_STARS_COND_ISA_REGISTER_R0;
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3;
    constexpr rtStarsCondIsaRegister_t r5 = RT_STARS_COND_ISA_REGISTER_R5;
    if (sourceLogicSq->Id_() == targetLogicSq->Id_()) {
        // 同 LogicSq 只调整当前 SQ head。
        const uint64_t gotoValue =
            static_cast<uint64_t>(targetLogicSq->GetRtsqId()) | (static_cast<uint64_t>(targetHwPos) << 16U);
        ConstructLHWI(r3, gotoValue, fc.lhwiTarget);
        ConstructLLWI(r3, gotoValue, fc.llwiTarget);
        ConstructGotoR(r3, r5, fc.gotoTargetR);
        return;
    }

    // 跨 LogicSq：禁用目标、设置 head、增加执行计数、激活目标并停用源 SQ。
    const uint64_t targetEnableAddr = STARS_SIMPLE_SQ_ENABLE_OFFSET + targetLogicSq->GetSqRegVirtualAddr();
    ConstructDisableStreamFcI(r1, targetEnableAddr, fc.disableTargetSq);
    ConstructGotoI(
        r0, static_cast<uint16_t>(targetLogicSq->GetRtsqId()), static_cast<uint16_t>(targetHwPos), fc.gotoTarget);
    ConstructAddStreamActiveTimesFcI(
        r1, r2, RtPtrToValue(targetLogicSq->GetExecutedTimesSvm()), fc.addTargetActiveTimes);
    ConstructActiveI(r0, static_cast<uint16_t>(targetLogicSq->GetRtsqId()), fc.activeTargetSq);
    ConstructDeActiveI(r2, static_cast<uint16_t>(sourceLogicSq->GetRtsqId()), fc.deactiveCurrentSq);
    ConstructNop(fc.end);
}

// WHILE：非零回跳 Condition；零值路径在 1:1 布局下顺序执行，平铺时跳转到 PH。
static void ConstructCaptureConditionJumpBackBaseFc(
    const uint64_t devAddr, const LogicSq* const trueSourceLogicSq, const LogicSq* const trueTargetLogicSq,
    const uint32_t trueTargetHwPos, RtStarsCaptureConditionJumpBackTransferFc& fc)
{
    FillNopInstructions(&fc, sizeof(fc));
    ConstructLoadImm(RT_STARS_COND_ISA_REGISTER_R1, devAddr, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD, fc.loadDevAddr);
    constexpr uint64_t falseOffset =
        offsetof(RtStarsCaptureConditionJumpBackTransferFc, falseTransfer) / sizeof(uint32_t);
    ConstructSetJumpPcFc(RT_STARS_COND_ISA_REGISTER_R2, falseOffset, fc.jumpPcToFalse);
    ConstructBranch(
        RT_STARS_COND_ISA_REGISTER_R1, RT_STARS_COND_ISA_REGISTER_R0, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ,
        static_cast<uint8_t>(falseOffset & 0xFU), fc.beqToFalse);
    ConstructCaptureGotoFc(trueSourceLogicSq, trueTargetLogicSq, trueTargetHwPos, fc.trueTransfer);
    constexpr uint64_t endOffset = offsetof(RtStarsCaptureConditionJumpBackTransferFc, end) / sizeof(uint32_t);
    ConstructSetJumpPcFc(RT_STARS_COND_ISA_REGISTER_R1, endOffset, fc.jumpPcToEnd);
    ConstructBranch(
        RT_STARS_COND_ISA_REGISTER_R0, RT_STARS_COND_ISA_REGISTER_R0, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ,
        static_cast<uint8_t>(endOffset & 0xFU), fc.branchToEnd);

    ConstructNop(fc.end);
}

static rtError_t ConstructFlattenedCaptureConditionJumpBackFc(
    TaskInfo* const taskInfo, const LogicSq* const trueSourceLogicSq, const LogicSq* const trueTargetLogicSq,
    const uint32_t trueTargetHwPos, RtStarsCaptureConditionJumpBackTransferFc& fc)
{
    CaptureConditionControlTaskInfo* const controlInfo = &(taskInfo->u.captureConditionControlTask);
    ConstructCaptureConditionJumpBackBaseFc(
        RtPtrToValue(controlInfo->condHandle->GetDevAddr()), trueSourceLogicSq, trueTargetLogicSq, trueTargetHwPos, fc);

    LogicSq* falseSourceLogicSq = nullptr;
    LogicSq* falseTargetLogicSq = nullptr;
    uint32_t falseTargetHwPos = UINT32_MAX;
    const rtError_t ret = ResolveCaptureTaskRef(
        taskInfo, controlInfo->falseTarget, falseSourceLogicSq, falseTargetLogicSq, falseTargetHwPos);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    ConstructCaptureGotoFc(falseSourceLogicSq, falseTargetLogicSq, falseTargetHwPos, fc.falseTransfer);
    return RT_ERROR_NONE;
}

rtError_t ReConstructCaptureConditionControlTaskFc(TaskInfo* taskInfo)
{
    CaptureConditionControlTaskInfo* const controlInfo = &(taskInfo->u.captureConditionControlTask);
    LogicSq* sourceLogicSq = nullptr;
    LogicSq* targetLogicSq = nullptr;
    uint32_t targetHwPos = UINT32_MAX;
    rtError_t ret = ResolveCaptureTaskRef(taskInfo, controlInfo->trueTarget, sourceLogicSq, targetLogicSq, targetHwPos);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    if (taskInfo->type == TS_TASK_TYPE_CAPTURE_CONDITION_GOTO) {
        RtStarsCaptureConditionTransferFc fc = {};
        ConstructCaptureGotoFc(sourceLogicSq, targetLogicSq, targetHwPos, fc);
        return taskInfo->stream->Device_()->Driver_()->MemCopySync(
            controlInfo->funcCallSvmMem, controlInfo->funCallMemSize, &fc, sizeof(fc), RT_MEMCPY_HOST_TO_DEVICE);
    }

    COND_RETURN_ERROR(
        taskInfo->type != TS_TASK_TYPE_CAPTURE_CONDITION_JUMP_BACK, RT_ERROR_INVALID_VALUE,
        "invalid capture condition control task type=%u, expected_type=%u.", static_cast<uint32_t>(taskInfo->type),
        static_cast<uint32_t>(TS_TASK_TYPE_CAPTURE_CONDITION_JUMP_BACK));
    // WHILE：非零回到前置 Condition，零进入 PH。
    RtStarsCaptureConditionJumpBackTransferFc fc = {};
    ret = ConstructFlattenedCaptureConditionJumpBackFc(taskInfo, sourceLogicSq, targetLogicSq, targetHwPos, fc);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    return taskInfo->stream->Device_()->Driver_()->MemCopySync(
        controlInfo->funcCallSvmMem, controlInfo->funCallMemSize, &fc, sizeof(fc), RT_MEMCPY_HOST_TO_DEVICE);
}

#endif

} // namespace runtime
} // namespace cce
