/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "stars_david.hpp"
#include "common/enum_log.hpp"
#include "runtime/kernel.h"
#include "stars/stars_base.hpp"
#include "david_sqe_adapter.hpp"
#include "runtime_task_manager.h"
#include "davinci_kernel_task.h"
#include "task/task_base.hpp"
#include "arch920x/aic_aiv_sqe.h"

namespace cce {
namespace runtime {
#if F_DESC("DavinciKernelTask")

bool IsAicAivBiuPerfStreamSupported(const Stream* const stm) { return !stm->GetBindFlag(); }

void ConstructDavidAICpuSqeForDavinciTask(TaskInfo* const taskInfo, void* const sqe, const TaskSqeInfo& sqeInfo)
{
    rtDavidSqe_t* davidSqe = static_cast<rtDavidSqe_t*>(sqe);
    uint64_t sqBaseAddr = sqeInfo.sqBaseAddr;
    ConstructDavidAICpuSqeForDavinciTaskBase(taskInfo, davidSqe, sqBaseAddr);

    RtDavidStarsAicpuKernelSqe* const aicpuKernelSqe = &(davidSqe->aicpuSqe);
    PrintDavidSqe(davidSqe, "AICpuTask");
    RT_LOG(
        RT_LOG_INFO,
        "topic_type=" RT_ENUM_LOG_FORMAT("%hu") ", kernel_type=" RT_ENUM_LOG_FORMAT("%u") ", debug_dump_en=%u",
        RT_ENUM_LOG_VALUE(aicpuKernelSqe->topicType, RtTopicTypeToString(aicpuKernelSqe->topicType)),
        RT_ENUM_LOG_VALUE(aicpuKernelSqe->kernelType, AicpuTaskKernelTypeToString(aicpuKernelSqe->kernelType)),
        aicpuKernelSqe->usrData.debugDumpEn);
    UpdateDavidSqeHeadUpdate(taskInfo, sqe);
    return;
}

void UpdateDavidAICoreSqeForDavinciTask(TaskInfo* taskInfo, RtDavidStarsAicAivKernelSqe* const sqe)
{
    UNUSED(taskInfo);
    UNUSED(sqe);
    return;
}

void UpdateDavidAICpuKernelSqeForDavinciTask(RtDavidStarsAicpuKernelSqe* const sqe)
{
    UNUSED(sqe);
    return;
}

void UpdateDavidAICpuControlSqeForDavinciTask(RtDavidStarsAicpuControlSqe* const sqe)
{
    UNUSED(sqe);
    return;
}

template <typename SqeType>
void ConfigSqeDieFriendly(SqeType* const sqe, const Stream* const stm)
{
#ifndef CFG_DEV_PLATFORM_PC
    const uint8_t dieNum = stm->Device_()->GetDavidDieNum();
    if (dieNum <= 1U) {
        sqe->dieFriendly = 0U;
    }
#else
    UNUSED(stm);
    UNUSED(sqe);
#endif
    return;
}

static bool DavinciKernelTaskRegister()
{
    TaskFuncSingle aicAivFuncs = {
        .toCommandFunc = &ToCommandBodyForAicAivTask,
        .toSqeFunc = &ConstructDavidAicAivSqeForDavinciTask,
        .doCompleteSuccFunc = &StarsV2DoCompleteSuccessForDavinciTask,
        .taskUnInitFunc = &StarsV2DavinciTaskUnInit,
        .waitAsyncCpCompleteFunc = nullptr,
        .printErrorInfoFunc = &PrintErrorInfoForDavinciTask,
        .setResultFunc = nullptr,
        .setStarsResultFunc = &StarsV2SetStarsResultForDavinciTask,
    };

    TaskFuncSingle aicpuFuncs = {
        .toCommandFunc = &ToCommandBodyForAicpuTask,
        .toSqeFunc = &ConstructDavidAICpuSqeForDavinciTask,
        .doCompleteSuccFunc = &StarsV2DoCompleteSuccessForDavinciTask,
        .taskUnInitFunc = &StarsV2DavinciTaskUnInit,
        .waitAsyncCpCompleteFunc = nullptr,
        .printErrorInfoFunc = &PrintErrorInfoForDavinciTask,
        .setResultFunc = nullptr,
        .setStarsResultFunc = &StarsV2SetStarsResultForDavinciTask,
    };

    constexpr rtChipType_t chips[] = {CHIP_DAVID, CHIP_ASCEND_350, CHIP_MC62CM12A, CHIP_MC32DM11A};
    for (const auto chip : chips) {
        RegTaskFunc(chip, TS_TASK_TYPE_KERNEL_AICPU, aicpuFuncs);
        RegTaskFunc(chip, TS_TASK_TYPE_KERNEL_AICORE, aicAivFuncs);
        RegTaskFunc(chip, TS_TASK_TYPE_KERNEL_AIVEC, aicAivFuncs);
    }

    return true;
}

static bool g_davinciKernelTaskRegister = DavinciKernelTaskRegister();
template void ConfigSqeDieFriendly<RtDavidStarsAicAivKernelSqe>(
    RtDavidStarsAicAivKernelSqe* const, const Stream* const);
template void ConfigSqeDieFriendly<RtArch920xStarsAicAivKernelSqe>(
    RtArch920xStarsAicAivKernelSqe* const, const Stream* const);
#endif

} // namespace runtime
} // namespace cce
