/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "capture_model.hpp"
#include "capture_func.hpp"
#include "capture_model_utils.hpp"
#include "notify_task.h"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"

namespace cce {
namespace runtime {

namespace {
Model* GetModelIfCapture(Model* const model) { return dynamic_cast<CaptureModel*>(model); }

void ReleaseCaptureArgHandle(Model* const model, const uint16_t streamId, const uint16_t taskId)
{
    dynamic_cast<CaptureModel*>(model)->ReleaseTaskArgHandle(streamId, taskId);
}

bool IsCaptureFinish(const Model* const model)
{
    const CaptureModel* const captureModel = dynamic_cast<const CaptureModel*>(model);
    return (captureModel != nullptr) && captureModel->IsCaptureFinish();
}

rtError_t AllocCaptureTaskStub(
    Stream* const stm, const tsTaskType_t taskType, const uint32_t sqeNum, TaskInfo** const task)
{
    UNUSED(stm);
    UNUSED(taskType);
    UNUSED(sqeNum);
    UNUSED(task);
    return RT_ERROR_STREAM_CAPTURE_EXIT;
}

void CacheCaptureTaskIdStub(Stream* const stm, const uint16_t taskId)
{
    UNUSED(stm);
    UNUSED(taskId);
}

uint32_t GetCacheOpInfoSwitchStub(const Stream* const stm)
{
    UNUSED(stm);
    return 0U;
}

void SetCacheOpInfoOriginSwitchStub(const Stream* const stm, const uint32_t status)
{
    UNUSED(stm);
    UNUSED(status);
}

void ResetTaskGroupStub(Stream* const stm) { UNUSED(stm); }

rtError_t PackingTaskGroupStub(Stream* const stm, const TaskInfo* const task, const uint16_t streamId)
{
    UNUSED(stm);
    UNUSED(task);
    UNUSED(streamId);
    return RT_ERROR_NONE;
}

static bool CaptureFuncRegister()
{
    const CaptureFunc funcs = {
        .createContextExtension = nullptr,
        .createStreamExtension = nullptr,
        .createSubCaptureModels = nullptr,
        .streamAddCondTask = nullptr,
        .detachCaptureEvent = nullptr,
        .setTaskGroupErrCode = nullptr,
        .allocCaptureTask = &AllocCaptureTaskStub,
        .generateSeqId = nullptr,
        .getModelIfCapture = &GetModelIfCapture,
        .releaseArgHandle = &ReleaseCaptureArgHandle,
        .isCaptureFinish = &IsCaptureFinish,
        .cacheCaptureTaskId = &CacheCaptureTaskIdStub,
        .getCacheOpInfoSwitch = &GetCacheOpInfoSwitchStub,
        .setCacheOpInfoOriginSwitch = &SetCacheOpInfoOriginSwitchStub,
        .isOrigCaptureStream = nullptr,
        .resetTaskGroup = &ResetTaskGroupStub,
        .updateTask = nullptr,
        .packingTaskGroup = &PackingTaskGroupStub,
    };
    RegCaptureFunc(funcs);
    return true;
}

static bool g_captureFuncRegister = CaptureFuncRegister();
} // namespace

rtError_t CaptureModel::CollectHcclStreams(std::vector<Stream*>& streams) const
{
    UNUSED(streams);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

CaptureModel::CaptureModel(ModelType type) : Model(type) {}

CaptureModel::~CaptureModel() noexcept {}

rtError_t CaptureModel::LoadComplete() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::LoadCompleteByStreamPrep(Stream*& stream)
{
    UNUSED(stream);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::LoadCompleteByStreamPostp(Stream* const stream)
{
    UNUSED(stream);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::LoadCompleteByStream() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::InitExecutionOrderEvent() { return RT_ERROR_NONE; }

rtError_t CaptureModel::Execute(Stream* const stm, int32_t timeout)
{
    UNUSED(stm);
    UNUSED(timeout);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::ExecuteAsync(Stream* const stm)
{
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::TearDown() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::AddStreamToCaptureModel(Stream* const stm)
{
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::SetEventBeforeExecute(Stream* const exeStm, CaptureModel* const captureMdl)
{
    UNUSED(exeStm);
    UNUSED(captureMdl);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::SetEventAfterExecute(Stream* const exeStm, CaptureModel* const captureMdl)
{
    UNUSED(exeStm);
    UNUSED(captureMdl);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

bool CaptureModel::IsAddStream(const Stream* stm) const
{
    UNUSED(stm);
    return false;
}

void CaptureModel::EnterCaptureNotify(const int32_t singleOperStmId, const int32_t captureStmId)
{
    UNUSED(singleOperStmId);
    UNUSED(captureStmId);
}

void CaptureModel::ExitCaptureNotify() {}

rtError_t CaptureModel::ResetCaptureEvents(Stream* const stm) const
{
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::DebugDotPrintTaskGroups(const uint32_t deviceId) const { UNUSED(deviceId); }

void CaptureModel::ReportedStreamInfoForProfiling() const {}

void CaptureModel::EraseStreamInfoForProfiling() const {}

rtError_t CaptureModel::SetShapeInfo(
    const Stream* const stm, const uint32_t taskId, const void* const infoPtr, const size_t infoSize)
{
    UNUSED(stm);
    UNUSED(taskId);
    UNUSED(infoPtr);
    UNUSED(infoSize);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::ClearShapeInfo(const int32_t streamId, const uint32_t taskId)
{
    UNUSED(streamId);
    UNUSED(taskId);
}

void* CaptureModel::GetShapeInfo(const int32_t streamId, const uint32_t taskId, size_t& infoSize) const
{
    UNUSED(streamId);
    UNUSED(taskId);
    UNUSED(infoSize);
    return nullptr;
}

rtError_t CaptureModel::CacheLastTaskOpInfo(const void* const infoPtr, const size_t infoSize, const Stream* const stm)
{
    UNUSED(infoPtr);
    UNUSED(infoSize);
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::ReportShapeInfoForProfiling() const {}

void CaptureModel::SetModelCacheOpInfoSwitch(const uint32_t status) const { UNUSED(status); }

const TaskGroup* CaptureModel::GetTaskGroup(uint16_t streamId, uint16_t taskId)
{
    UNUSED(streamId);
    UNUSED(taskId);
    return nullptr;
}

void CaptureModel::ReleaseTaskArgHandle(const uint16_t streamId, const uint16_t taskId)
{
    UNUSED(streamId);
    UNUSED(taskId);
}

rtError_t CaptureModel::Update(void) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

void CaptureModel::InsertGraphUpdateTask(TaskInfo* const taskInfo) { UNUSED(taskInfo); }

bool CaptureModel::SupportsFixedTask(const TaskInfo* task) const
{
    UNUSED(task);
    return false;
}

rtError_t CaptureModel::RequestTaskEnabled(TaskInfo* task, bool enabled)
{
    UNUSED(task);
    UNUSED(enabled);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareCompactTaskUpdates(bool& hasWork)
{
    hasWork = false;
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::ClearGraphUpdateTask() {}

bool CaptureModel::IsCaptureModelRunningAfterPoll() const { return false; }

void CaptureModel::ProcessExternalRecordNormalCqe(TaskInfo* const taskInfo, const rtCqReport_t& logicCq)
{
    UNUSED(taskInfo);
    UNUSED(logicCq);
}

rtError_t CaptureModel::ReleaseNotifyId(uint32_t& releaseNum)
{
    UNUSED(releaseNum);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::UpdateNotifyId(Stream* const exeStream)
{
    UNUSED(exeStream);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::BuildSqCq(Stream* const exeStream)
{
    UNUSED(exeStream);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::DeconstructSqCq(void) {}

rtError_t CaptureModel::TryRecycleResource(uint32_t& releaseSqNum, uint32_t& releaseNtyNum)
{
    releaseSqNum = 0U;
    releaseNtyNum = 0U;
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::TryRecycleResource(const JettyType type, uint32_t& releaseNum)
{
    UNUSED(type);
    releaseNum = 0U;
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::ReleaseSqCqAndNotifyId(uint32_t& releaseSqNum, uint32_t& releaseNtyNum, bool isDeconstruct)
{
    UNUSED(releaseSqNum);
    UNUSED(releaseNtyNum);
    UNUSED(isDeconstruct);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::CaptureModelExecuteFinish(const uint32_t errCode) { UNUSED(errCode); }

rtError_t CaptureModel::MarkStreamActiveTask(TaskInfo* streamActiveTask)
{
    UNUSED(streamActiveTask);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::MarkLogicSqSqeRefreshTask(TaskInfo* const task) { UNUSED(task); }

void CaptureModel::ClearLogicSqSqeRefreshTasks() {}

rtError_t CaptureModel::RefreshLogicSqTaskSqes() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::RefreshLogicSqTaskSqesAll() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::RestoreForSoftwareSq(Device* const dev)
{
    UNUSED(dev);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::RestoreForSoftwareSqForOneModels(Device* const dev)
{
    UNUSED(dev);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::RollbackSqCqArray() {}
void CaptureModel::RollbackAllSqCq() {}

void CaptureModel::RestoreJettyForSnapshot() {}

rtError_t CaptureModel::BindSqCqAndSendSqe(void) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t UpdateHostSqeBufferByTask(TaskInfo* const task)
{
    UNUSED(task);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AllocateTaskSqeBuffer(const TaskInfo* const task, std::shared_ptr<void>& hostCopyBuffer)
{
    UNUSED(task);
    UNUSED(hostCopyBuffer);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

bool NeedReadNormalTaskSqeFromDevice(const TaskInfo* const task)
{
    UNUSED(task);
    return false;
}

rtError_t UpdateSqeBufferAndInitCopyBuffer(TaskInfo* const task, std::shared_ptr<void>& hostCopyBuffer)
{
    UNUSED(task);
    UNUSED(hostCopyBuffer);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AppendTaskUpdateCopy(
    const TaskInfo* const taskInfo, void* const hostSqeAddr, std::vector<void*>& dsts, std::vector<void*>& srcs,
    std::vector<size_t>& sizes)
{
    UNUSED(taskInfo);
    UNUSED(hostSqeAddr);
    UNUSED(dsts);
    UNUSED(srcs);
    UNUSED(sizes);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t EnqueueTaskUpdate(TaskInfo* const taskInfo, const TaskUpdateItem& updateItem)
{
    UNUSED(taskInfo);
    UNUSED(updateItem);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

size_t GetExternalRecordRefreshEntrySize() { return 0U; }

rtError_t FillExternalRecordRefreshEntry(void* const entry, uint64_t eventAddr)
{
    UNUSED(entry);
    UNUSED(eventAddr);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::AddExternalRecordEvent(Event* const event, uint32_t captureStreamId, uint32_t taskId)
{
    UNUSED(event);
    UNUSED(captureStreamId);
    UNUSED(taskId);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::CheckExternalEventConstraints(const Event* const event, bool isRecord) const
{
    UNUSED(event);
    UNUSED(isRecord);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::AddExternalWaitEvent(Event* const event, uint32_t captureStreamId, uint32_t taskId)
{
    UNUSED(event);
    UNUSED(captureStreamId);
    UNUSED(taskId);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::RebuildAllExternalTaskSqes() const { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::FinalizeExternalRefreshTable() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

void CaptureModel::ReleaseExternalRefreshTable() {}

rtError_t CaptureModel::PrepareExternalEventRefreshInfo(ExternalEventRefreshInfo* refreshInfo)
{
    UNUSED(refreshInfo);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t AttachGraphUpdateRes(TaskInfo* const taskInfo, CaptureModel* const captureModel)
{
    UNUSED(taskInfo);
    UNUSED(captureModel);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareGraphUpdateProc(Stream* const exeStm)
{
    UNUSED(exeStm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void CaptureModel::SwapUpdateTask() { return; }

rtError_t ConstructTaskDisabledSqes(TaskInfo* task, void* buffer)
{
    UNUSED(task);
    UNUSED(buffer);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::CheckUpdateTask() const { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::PrepareTaskEnabledUpdate(
    TaskInfo* const taskInfo, bool enabled, std::vector<void*>& dsts, std::vector<void*>& srcs,
    std::vector<size_t>& sizes) const
{
    UNUSED(taskInfo);
    UNUSED(enabled);
    UNUSED(dsts);
    UNUSED(srcs);
    UNUSED(sizes);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareTaskUpdate(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    UNUSED(taskInfo);
    UNUSED(dsts);
    UNUSED(srcs);
    UNUSED(sizes);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareHostFuncTaskUpdateInfo(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    UNUSED(taskInfo);
    UNUSED(dsts);
    UNUSED(srcs);
    UNUSED(sizes);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareKernelTaskUpdateInfo(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes) const
{
    UNUSED(taskInfo);
    UNUSED(dsts);
    UNUSED(srcs);
    UNUSED(sizes);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareExternalRecordTaskUpdate(
    TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes)
{
    UNUSED(taskInfo);
    UNUSED(dsts);
    UNUSED(srcs);
    UNUSED(sizes);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareExternalRecordReplayInfo() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::AllocateExternalRefreshTable() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::BuildActualExternalRecordTasks() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::BuildActualExternalWaitTasks() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::PrepareExternalRecordsForReplay(ExternalEventRefreshInfo* refreshInfo)
{
    UNUSED(refreshInfo);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::PrepareExternalWaitsForReplay(ExternalEventRefreshInfo* refreshInfo)
{
    UNUSED(refreshInfo);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::BindSqCq(void) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::BindStreamToModel(void) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::UnBindStreamToModel(void) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::ModelIdAlloc() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

bool CaptureModel::IsExecuteException() const { return false; }
void CaptureModel::SetExecuteExceptionFlagForAllModels(bool flag)
{
    UNUSED(flag);
    return;
}

void CaptureModel::ClearExecuteExceptionFlagForAllModels() { return; }
CaptureModel* CaptureModel::GetRootModel() { return nullptr; }

rtError_t CaptureModel::UnBindSqCq(void) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::AllocSqCqProc(const uint32_t logicSqNum) const
{
    UNUSED(logicSqNum);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CaptureModel::UpdateStreamActiveTaskFuncCallMem(void) { return RT_ERROR_FEATURE_NOT_SUPPORT; }

void CaptureModel::ClearStreamActiveTask(void) {}

rtError_t CaptureModel::ExecuteCommon(Stream* const stm, int32_t timeout, const uint8_t executeMode)
{
    UNUSED(stm);
    UNUSED(timeout);
    UNUSED(executeMode);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

Stream* CaptureModel::GetOriginalCaptureStream(void) const { return nullptr; }

void CaptureModel::ReportCacheTrackData() {}

void CaptureModel::ResetTrackDataReportFlag() {}

rtError_t CaptureModel::BuildLogicSqs() { return RT_ERROR_FEATURE_NOT_SUPPORT; }

rtError_t CaptureModel::AllocAllLogicSqDeviceAddr(const uint32_t additionalSqeNum)
{
    UNUSED(additionalSqeNum);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

LogicSq::~LogicSq() noexcept {}

uint16_t* LogicSq::GetExecutedTimesSvm() const { return nullptr; }

bool LogicSq::GetStreamIdAndPosByHwPos(const uint32_t hwPos, uint32_t& streamId, uint32_t& pos) const
{
    UNUSED(hwPos);
    UNUSED(streamId);
    UNUSED(pos);
    return false;
}

void LogicSq::SetHwPosMapping(const uint32_t hwPos, const uint32_t streamId, const uint32_t pos)
{
    UNUSED(hwPos);
    UNUSED(streamId);
    UNUSED(pos);
}

rtError_t LogicSq::SetUp(const uint32_t logicSqId, const uint32_t reserveSqeNum)
{
    UNUSED(logicSqId);
    UNUSED(reserveSqeNum);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t LogicSq::AllocDeviceSqeAddr(const uint32_t additionalSqeNum)
{
    UNUSED(additionalSqeNum);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

LogicSqManage::~LogicSqManage() {}

rtError_t LogicSqManage::CreateLogicSq(LogicSq*& logicSq)
{
    UNUSED(logicSq);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

void LogicSqManage::FreeLogicSq(const uint32_t logicSqId) { UNUSED(logicSqId); }

rtError_t LogicSqManage::BindRtsqToLogicSq(const uint32_t rtsqId, const uint32_t logicSqId)
{
    UNUSED(rtsqId);
    UNUSED(logicSqId);
    return RT_ERROR_NONE;
}

void LogicSqManage::UnbindRtsqFromLogicSq(const uint32_t rtsqId) { UNUSED(rtsqId); }

bool LogicSqManage::IsRtsqBoundToLogicSq(const uint32_t rtsqId) const
{
    UNUSED(rtsqId);
    return false;
}

rtError_t LogicSqManage::GetStreamIdAndPosBySqIdAndHwPos(
    const uint32_t rtsqId, const uint32_t hwPos, uint32_t& streamId, uint32_t& pos) const
{
    UNUSED(rtsqId);
    UNUSED(hwPos);
    UNUSED(streamId);
    UNUSED(pos);
    return RT_ERROR_NOT_FOUND;
}

rtError_t LogicSqManage::GetSqDepthByLogicSqId(const uint32_t logicSqId, uint32_t& sqDepth) const
{
    UNUSED(sqDepth);
    UNUSED(logicSqId);
    return RT_ERROR_STREAM_INVALID;
}

rtError_t LogicSqManage::GetRtsqIdByLogicSqId(const uint32_t logicSqId, uint32_t& rtsqId) const
{
    UNUSED(rtsqId);
    UNUSED(logicSqId);
    return RT_ERROR_STREAM_INVALID;
}

rtError_t LogicSqManage::GetLogicSqById(const uint32_t logicSqId, LogicSq*& logicSq) const
{
    UNUSED(logicSqId);
    UNUSED(logicSq);
    return RT_ERROR_STREAM_INVALID;
}

bool LogicSqManage::IsExistCqe(const uint32_t logicSqId) const
{
    UNUSED(logicSqId);
    return false;
}

rtError_t GetActiveStreamSqId(TaskInfo* const task, uint32_t& activeStreamSqId)
{
    UNUSED(task);
    UNUSED(activeStreamSqId);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

} // namespace runtime
} // namespace cce
