/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "logic_sq_utils.hpp"
#include "logic_sq.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "context.hpp"
#include "stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "task.hpp"
#include "stars_david.hpp"
#include "runtime.hpp"
#include "npu_driver.hpp"
#include "drv/driver.hpp"
#include "device.hpp"
#include "logic_sq_manage.hpp"
#include "sq_addr_memory_pool.hpp"
#include "error_message_manage.hpp"
#include "osal.hpp"
#include "securec.h"
#include "rt_log.h"
#include <algorithm>
#include <cstring>
#include <sstream>

namespace cce {
namespace runtime {
// 计算到级联阈值的剩余 SQE 数，curHwPos 为下一个可写位置。
uint32_t CalcLogicSqRemainNum(const LogicSq* const logicSq, const uint32_t curHwPos)
{
    const uint32_t depth = logicSq->GetLogicSqDepth();
    const uint32_t reserveSqeNum = logicSq->GetReserveSqeNum();
    COND_RETURN_ERROR(
        depth <= reserveSqeNum, 0U, "invalid logic sq reserve, depth=%u, reserve=%u.", depth, reserveSqeNum);
    const uint32_t cascadeThreshold = depth - reserveSqeNum;
    return (curHwPos < cascadeThreshold) ? (cascadeThreshold - curHwPos) : 0U;
}

rtError_t AssembleHostSqe(
    LogicSq* const logicSq, const uint32_t hwPos, Stream* const srcStm, const uint32_t streamPosStart,
    const uint32_t copyNum)
{
    RT_LOG(
        RT_LOG_DEBUG,
        "Assemble sqe, device_id=%u, stream_id=%d, logic_sq_id=%u, copyNum=%u, hwPos=%u, streamPosStart=%u",
        srcStm->Device_()->Id_(), srcStm->Id_(), logicSq->Id_(), copyNum, hwPos, streamPosStart);
    const uint8_t* src = srcStm->GetSqeBuffer() + streamPosStart * SQE_SIZE_UNIT;
    uint8_t* dst = RtPtrToPtr<uint8_t*>(logicSq->GetHostSqeAddr()) + hwPos * SQE_SIZE_UNIT;
    const errno_t ret = memcpy_s(dst, copyNum * SQE_SIZE_UNIT, src, copyNum * SQE_SIZE_UNIT);
    if (ret != EOK) {
        RT_LOG(
            RT_LOG_ERROR, "memcpy_s failed, device_id=%u, stream_id=%d, logic_sq_id=%u, hwPos=%u, copyNum=%u, ret=%d.",
            srcStm->Device_()->Id_(), srcStm->Id_(), logicSq->Id_(), hwPos, copyNum, ret);
        std::stringstream ss;
        ss << std::hex << "dest=0x" << RtPtrToValue(dst) << ", src=0x" << RtPtrToValue(src) << std::dec
           << ", destMax=" << copyNum * SQE_SIZE_UNIT << ", size=" << copyNum * SQE_SIZE_UNIT << ".";
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Assembling host sqe failed. Reason: Standard function memcpy_s failed. [Errno %d] %s. %s",
            ret, strerror(ret), ss.str().c_str());
        return RT_ERROR_SEC_HANDLE;
    }

    srcStm->InsertLogicSqId(logicSq->Id_());
    return RT_ERROR_NONE;
}

// 逐 SQE 建立源 Stream 位置与最终 hwPos 的双向映射。
void FillHwPosMapping(
    LogicSq* const logicSq, Stream* const stm, const uint32_t hwPosStart, const uint32_t streamPosStart,
    const uint32_t sqeNum)
{
    for (uint32_t i = 0U; i < sqeNum; ++i) {
        uint32_t taskId = 0U;
        const rtError_t ret = stm->GetTaskIdByPos(static_cast<uint16_t>(streamPosStart + i), taskId);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_WARNING, "get task id by pos failed, device_id=%u, pos=%u.", stm->Device_()->Id_(),
                streamPosStart + i);
            continue;
        }
        TaskInfo* taskInfo = stm->Device_()->GetTaskFactory()->GetTask(stm->Id_(), static_cast<uint16_t>(taskId));
        if (taskInfo == nullptr) {
            RT_LOG(
                RT_LOG_WARNING, "get task failed, device_id=%u, stream_id=%d, taskId=%u.", stm->Device_()->Id_(),
                stm->Id_(), taskId);
            continue;
        }
        const uint32_t pos = taskInfo->pos;

        RT_LOG(
            RT_LOG_DEBUG,
            "fill hwpos mapping, device_id=%u, stream_id=%d, taskId=%u, pos=%u, hwPos=%u, logicSqId=%u, SqeNum=%u, "
            "streamPosStart + i=%u.",
            stm->Device_()->Id_(), stm->Id_(), taskId, pos, hwPosStart + i, logicSq->Id_(), GetSendSqeNum(taskInfo),
            streamPosStart + i);
        logicSq->SetHwPosMapping(hwPosStart + i, static_cast<uint32_t>(stm->Id_()), streamPosStart + i);
        stm->SetPosToHwPos(streamPosStart + i, logicSq->Id_(), hwPosStart + i);

        // 多 SQE Task 的每个位置都会建立映射，仅在 Task 起点登记一次重构任务。
        if (((streamPosStart + i) == taskInfo->pos) && NeedRefreshLogicSqWaitSqe(taskInfo)) {
            CaptureModel* const captureModel = dynamic_cast<CaptureModel*>(stm->Model_());
            captureModel->MarkLogicSqSqeRefreshTask(taskInfo);
        }
    }
}

// 批量复制 Host SQE，并建立双向位置映射。
rtError_t CopySqeSegment(
    LogicSq* const logicSq, const uint32_t hwPos, Stream* const stm, const uint32_t streamPosStart,
    const uint32_t copyNum)
{
    const rtError_t ret = AssembleHostSqe(logicSq, hwPos, stm, streamPosStart, copyNum);
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, ret,
        "assemble host sqe failed, device_id=%u, logic_sq_id=%u, hwPos=%u, stream_id=%d, streamPosStart=%u, "
        "copyNum=%u, retCode=%#x.",
        stm->Device_()->Id_(), logicSq->Id_(), hwPos, stm->Id_(), streamPosStart, copyNum, static_cast<uint32_t>(ret));
    FillHwPosMapping(logicSq, stm, hwPos, streamPosStart, copyNum);
    return RT_ERROR_NONE;
}

void BuildOneLogicSqEndProc(
    LogicSq* const logicSq, const uint32_t sqeNum, CaptureModel* const targetModel, const bool isHead)
{
    logicSq->SetSqeNum(sqeNum);
    targetModel->AddLogicSq(logicSq, isHead);
}

// 将切分点延伸到完整 Task 末尾，允许使用部分预留区。
uint32_t AdjustCopyNumForMultiSqe(Stream* const stm, const uint32_t streamPosStart, const uint32_t copyNum)
{
    RT_LOG(
        RT_LOG_DEBUG, "device_id=%u, stream_id=%d, streamPosStart=%u, copyNum=%u.", stm->Device_()->Id_(), stm->Id_(),
        streamPosStart, copyNum);

    if (copyNum == 0U) {
        return 0U;
    }

    const uint32_t boundaryPos = streamPosStart + copyNum - 1U;
    uint32_t boundaryTaskId = 0U;
    const rtError_t ret = stm->GetTaskIdByPos(static_cast<uint16_t>(boundaryPos), boundaryTaskId);
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, 0U, "Get task id failed, device_id=%u, stream_id=%d, task_pos=%u.", stm->Device_()->Id_(),
        stm->Id_(), boundaryPos);

    TaskInfo* boundaryTask =
        stm->Device_()->GetTaskFactory()->GetTask(stm->Id_(), static_cast<uint16_t>(boundaryTaskId));
    COND_RETURN_ERROR(
        boundaryTask == nullptr, 0U, "Get task info failed, device_id=%u, stream_id=%d, task_id=%u, task_pos=%u.",
        stm->Device_()->Id_(), stm->Id_(), boundaryTaskId, boundaryPos);

    const uint32_t boundaryTaskSqeNum = GetSendSqeNum(boundaryTask);

    return boundaryTaskSqeNum + boundaryTask->pos - streamPosStart;
}

// 平铺和 1:1 构建期间，非空 Range 引用的源流均由捕获模型持有并保持登记。
// 每个 Range 独立构建，保留源 Active 并连接旧级联。
static rtError_t BuildOneToOneLogicSqs(
    const std::vector<StreamRange>& streamRanges, CaptureModel* const targetModel, Device* const dev)
{
    LogicSqManage* const manager = dev->GetLogicSqManage();
    rtError_t ret = RT_ERROR_NONE;
    LogicSq* previousSq = nullptr;
    for (const StreamRange& range : streamRanges) {
        COND_PROC(range.num == 0U, continue);
        Stream* stm = nullptr;
        (void)dev->GetStreamSqCqManage()->GetStreamById(range.streamId, &stm);

        LogicSq* logicSq = nullptr;
        ret = manager->CreateLogicSq(logicSq);
        COND_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, "create logic sq failed, device_id=%u, retCode=%#x.", dev->Id_(),
            static_cast<uint32_t>(ret));
        ScopeGuard rollback([manager, logicSq]() { manager->FreeLogicSq(logicSq->Id_()); });
        // 保留源 Stream ID 供旧 2 包绑定流程使用；新 2 包一对一构建时，也与源 Stream 对应。
        logicSq->SetStreamId(range.streamId);
        COND_RETURN_ERROR(
            range.num > logicSq->GetLogicSqDepth(), RT_ERROR_STREAM_FULL,
            "source stream exceeds logic sq depth, stream_id=%u, sqe_num=%u, depth=%u.", range.streamId, range.num,
            logicSq->GetLogicSqDepth());
        ret = CopySqeSegment(logicSq, 0U, stm, range.beginPos, range.num);
        COND_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, "copy source stream sqe failed, device_id=%u, retCode=%#x.", dev->Id_(),
            static_cast<uint32_t>(ret));
        BuildOneLogicSqEndProc(logicSq, range.num, targetModel, previousSq == nullptr);
        if (previousSq != nullptr) {
            previousSq->SetNextLogicSqId(logicSq->Id_());
        }
        previousSq = logicSq;
        rollback.ReleaseGuard();
    }
    return RT_ERROR_NONE;
}

// 跨 Range 连续复制，达到阈值且仍有 SQE 时创建级联。
static rtError_t BuildFlattenedLogicSqs(
    const std::vector<StreamRange>& streamRanges, CaptureModel* const targetModel, Device* const dev)
{
    LogicSqManage* const manager = dev->GetLogicSqManage();
    rtError_t ret = RT_ERROR_NONE;
    LogicSq* curLogicSq = nullptr;
    bool isHeadSq = true;
    uint32_t nextHwPos = 0U;
    ScopeGuard rollback([manager, &curLogicSq]() {
        if (curLogicSq != nullptr) {
            manager->FreeLogicSq(curLogicSq->Id_());
        }
    });
    for (const StreamRange& range : streamRanges) {
        COND_PROC(range.num == 0U, continue);
        Stream* stm = nullptr;
        (void)dev->GetStreamSqCqManage()->GetStreamById(range.streamId, &stm);

        const uint32_t streamSqeTotal = range.num;
        uint32_t streamSqeCopied = 0U;
        while (streamSqeCopied < streamSqeTotal) {
            if ((curLogicSq == nullptr) ||
                (nextHwPos >= curLogicSq->GetLogicSqDepth() - curLogicSq->GetReserveSqeNum())) {
                LogicSq* newSq = nullptr;
                ret = manager->CreateLogicSq(newSq);
                COND_RETURN_ERROR(
                    ret != RT_ERROR_NONE, ret, "create logic sq failed, device_id=%u, retCode=%#x.", dev->Id_(),
                    static_cast<uint32_t>(ret));
                ScopeGuard newSqRollback([manager, newSq]() { manager->FreeLogicSq(newSq->Id_()); });
                if (curLogicSq != nullptr) {
                    ret = targetModel->CreateLogicSqActiveTask(curLogicSq, newSq, nextHwPos);
                    COND_RETURN_ERROR(
                        ret != RT_ERROR_NONE, ret, "create logic sq active task failed, device_id=%u, retCode=%#x.",
                        dev->Id_(), static_cast<uint32_t>(ret));
                    curLogicSq->SetNextLogicSqId(newSq->Id_());
                    BuildOneLogicSqEndProc(curLogicSq, nextHwPos + 1U, targetModel, isHeadSq);
                    isHeadSq = false;
                }
                curLogicSq = newSq;
                nextHwPos = 0U;
                newSqRollback.ReleaseGuard();
            }

            // 按剩余容量复制，切分点需对齐完整 Task 边界。
            const uint32_t logicSqRemaining = CalcLogicSqRemainNum(curLogicSq, nextHwPos);
            COND_RETURN_ERROR(
                logicSqRemaining == 0U, RT_ERROR_STREAM_FULL,
                "flattened logic sq has no remaining space, logic_sq_id=%u, hw_pos=%u, depth=%u, reserve=%u.",
                curLogicSq->Id_(), nextHwPos, curLogicSq->GetLogicSqDepth(), curLogicSq->GetReserveSqeNum());
            uint32_t copyNum = std::min(logicSqRemaining, streamSqeTotal - streamSqeCopied);
            const uint32_t streamPosStart = range.beginPos + streamSqeCopied;
            if (copyNum == logicSqRemaining) {
                copyNum = AdjustCopyNumForMultiSqe(stm, streamPosStart, copyNum);
            }

            ret = CopySqeSegment(curLogicSq, nextHwPos, stm, streamPosStart, copyNum);
            COND_RETURN_ERROR(
                ret != RT_ERROR_NONE, ret, "copy sqe failed, device_id=%u, retCode=%#x.", dev->Id_(),
                static_cast<uint32_t>(ret));
            nextHwPos += copyNum;
            streamSqeCopied += copyNum;
        }
    }
    // 最后一段无需级联 Active。
    if (curLogicSq != nullptr) {
        BuildOneLogicSqEndProc(curLogicSq, nextHwPos, targetModel, isHeadSq);
    }
    rollback.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t BuildOneLogicSq(
    const std::vector<StreamRange>& streamRanges, CaptureModel* const targetModel, Device* const dev,
    const bool isFlattened)
{
    if (isFlattened) {
        return BuildFlattenedLogicSqs(streamRanges, targetModel, dev);
    }
    return BuildOneToOneLogicSqs(streamRanges, targetModel, dev);
}

} // namespace runtime
} // namespace cce
