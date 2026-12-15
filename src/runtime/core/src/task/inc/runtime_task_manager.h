/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef RUNTIME_CORE_SRC_TASK_INC_RUNTIME_TASK_MANAGER_H_
#define RUNTIME_CORE_SRC_TASK_INC_RUNTIME_TASK_MANAGER_H_

#include "stream.hpp"
#include "driver.hpp"
#include "stars_base.hpp"
#include "stars_sqe.hpp"

namespace cce {
namespace runtime {

constexpr uint32_t SQE_SIZE_UNIT = 64U;
constexpr uint32_t SQE_NUM_PER_TASK_MAX = SQE_NUM_PER_DAVID_TASK_MAX;
constexpr uint32_t SQE_SIZE_PER_TASK_MAX = SQE_SIZE_UNIT * SQE_NUM_PER_TASK_MAX;

struct TaskSqeInfo {
    uint64_t sqBaseAddr;
    uint64_t rsv;
};

struct TaskSqeBuffer final {
    uint8_t data[SQE_SIZE_PER_TASK_MAX];
};

constexpr uint64_t GetTaskSqeBytes(const uint32_t sqeNum) { return static_cast<uint64_t>(sqeNum) * SQE_SIZE_UNIT; }

constexpr uint64_t GetSqeAddr(const uint64_t base, const uint32_t pos) { return base + GetTaskSqeBytes(pos); }

inline uint8_t* GetSqeAddr(uint8_t* const base, const uint32_t pos) { return base + GetTaskSqeBytes(pos); }

inline const uint8_t* GetSqeAddr(const uint8_t* const base, const uint32_t pos) { return base + GetTaskSqeBytes(pos); }

static_assert(SQE_SIZE_UNIT == (1U << 6U), "SQE unit must remain 64 bytes");
static_assert(SQE_NUM_PER_STARS_TASK_MAX <= SQE_NUM_PER_TASK_MAX, "STARS task exceeds the common SQE capacity");
static_assert(SQE_NUM_PER_TASK_MAX == 5U, "task SQE capacity must remain five units");
static_assert(SQE_SIZE_PER_TASK_MAX == 320U, "per-task SQE buffer must hold five 64-byte units (320 bytes)");
static_assert(sizeof(TaskSqeInfo) == 16U, "TaskSqeInfo layout must remain stable");
static_assert(sizeof(TaskSqeBuffer) == SQE_SIZE_PER_TASK_MAX, "TaskSqeBuffer must not add padding");
static_assert(sizeof(rtStarsSqe_t) == SQE_SIZE_UNIT, "rtStarsSqe_t must occupy one SQE unit");

// record task error info for other thread sync
#define STREAM_REPORT_ERR_MSG(STREAM, ERR_MODULE, format, ...)                                           \
    do {                                                                                                 \
        char_t errRecordMsg[MSG_LENGTH] = {};                                                            \
        char_t* const errStrDes = errRecordMsg;                                                          \
        (void)snprintf_truncated_s(errStrDes, static_cast<size_t>(MSG_LENGTH), (format), ##__VA_ARGS__); \
        (STREAM)->ReportErrorMessage((ERR_MODULE), std::string(errStrDes));                              \
        RT_LOG(RT_LOG_ERROR, "%s", errStrDes);                                                           \
    } while (false)

Stream* GetReportStream(Stream* stream);
void PrintErrorSqe(const rtStarsSqe_t* const sqe, const char_t* desc);
uint64_t CombineTo64Bit(uint32_t high, uint32_t low);
void SetStarsResultCommon(TaskInfo* taskInfo, const rtCqReport_t& logicCq);
void SetResultCommon(TaskInfo* taskInfo, const void* const data, const uint32_t dataSize);
void DoCompleteSuccess(TaskInfo* taskInfo, const uint32_t devId);
void PrintErrorInfoCommon(TaskInfo* taskInfo, const uint32_t devId);

inline void SetCommonTaskParams(rtTaskParams* const params)
{
    params->taskGrp = nullptr;
    params->opInfoPtr = nullptr;
    params->opInfoSize = 0U;
}

using PfnTaskToCmd = void (*)(TaskInfo* const taskInfo, rtCommand_t* const command);
using PfnTaskToSqe = void (*)(TaskInfo* taskInfo, void* const sqe, const TaskSqeInfo& sqeInfo);
using PfnTaskSqeHeaderPostProc = void (*)(void* const sqeHeader);
using PfnWaitAsyncCpCompleteFunc = rtError_t (*)(TaskInfo* taskInfo);
using PfnTaskSetResult = void (*)(TaskInfo* taskInfo, const void* const data, const uint32_t dataSize);
using PfnDoCompleteSucc = void (*)(TaskInfo* taskInfo, const uint32_t devId);
using PfnTaskUnInit = void (*)(TaskInfo* taskInfo);
using PfnPrintErrorInfo = void (*)(TaskInfo* taskInfo, const uint32_t devId);
using PfnTaskSetStarsResult = void (*)(TaskInfo* taskInfo, const rtCqReport_t& logicCq);

struct TaskFuncArrays {
    PfnTaskToCmd toCommandFunc[TS_TASK_TYPE_RESERVED];
    PfnTaskToSqe toSqeFunc[TS_TASK_TYPE_RESERVED];
    PfnDoCompleteSucc doCompleteSuccFunc[TS_TASK_TYPE_RESERVED];
    PfnTaskUnInit taskUnInitFunc[TS_TASK_TYPE_RESERVED];
    PfnWaitAsyncCpCompleteFunc waitAsyncCpCompleteFunc[TS_TASK_TYPE_RESERVED];
    PfnPrintErrorInfo printErrorInfoFunc[TS_TASK_TYPE_RESERVED];
    PfnTaskSetResult setResultFunc[TS_TASK_TYPE_RESERVED];
    PfnTaskSetStarsResult setStarsResultFunc[TS_TASK_TYPE_RESERVED];
    PfnTaskSqeHeaderPostProc sqeHeaderPostProcFunc;
};

struct TaskFuncSingle {
    PfnTaskToCmd toCommandFunc;
    PfnTaskToSqe toSqeFunc;
    PfnDoCompleteSucc doCompleteSuccFunc;
    PfnTaskUnInit taskUnInitFunc;
    PfnWaitAsyncCpCompleteFunc waitAsyncCpCompleteFunc;
    PfnPrintErrorInfo printErrorInfoFunc;
    PfnTaskSetResult setResultFunc;
    PfnTaskSetStarsResult setStarsResultFunc;
};

extern TaskFuncArrays g_taskFuncArrays[CHIP_END];
extern PfnTaskUnInit* g_taskUnInitFunc;
extern PfnTaskSqeHeaderPostProc g_taskSqeHeaderPostProcRunningFunc;

void RefreshTaskFuncPointer(rtChipType_t chipType);
void RegTaskFunc(rtChipType_t chipType, tsTaskType_t taskType, const TaskFuncSingle& funcs);
void RegTaskSqeHeaderPostProcFunc(rtChipType_t chipType, PfnTaskSqeHeaderPostProc func);
void ToConstructSqe(TaskInfo* taskInfo, void* const sqe, const TaskSqeInfo& sqeInfo);
rtError_t ToConstructNopSqe(TaskInfo* taskInfo, void* const sqe, const TaskSqeInfo& sqeInfo);

inline void PostProcessTaskSqeHeader(void* const sqeHeader)
{
    PfnTaskSqeHeaderPostProc const postProcFunc = g_taskSqeHeaderPostProcRunningFunc;
    if (postProcFunc != nullptr) {
        postProcFunc(sqeHeader);
    }
}

const std::vector<rtChipType_t>& GetV100Chips();
const std::vector<rtChipType_t>& GetDavidChips();
const std::vector<rtChipType_t>& GetV200Chips();
const std::vector<rtChipType_t>& GetV201Chips();

} // namespace runtime
} // namespace cce
#endif // RUNTIME_CORE_SRC_TASK_INC_RUNTIME_TASK_MANAGER_H_
