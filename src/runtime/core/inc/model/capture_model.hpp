/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_CAPTURE_MODEL_HPP__
#define __CCE_RUNTIME_CAPTURE_MODEL_HPP__

#include "model.hpp"
#include "event_resource.hpp"
#include "task_info.hpp"
#include "stream.hpp"
#include "stars.hpp"
#include "device_sq_cq_pool.hpp"
#include "cond_handle.hpp"
#include "logic_sq.hpp"
#include <list>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_set>

namespace cce {
namespace runtime {
class Event;
struct EventResource;

struct StreamRange {
    uint32_t streamId{UINT32_MAX};
    uint32_t beginPos{UINT32_MAX};
    uint32_t num{0U};
};

enum class RtCaptureModelStatus {
    NONE = 0,            // init status
    CAPTURE_ACTIVE,      // capture status
    CAPTURE_INVALIDATED, // capture invalidated status
    UPDATING,            // updating status
    FAULT,               // fault status
    READY,               // capture or updating finish
};

struct MsprofShapeHeader {
    uint32_t modelId;
    uint32_t deviceId;
    uint32_t streamId;
    uint32_t taskId;
};

constexpr uint32_t MS_PROF_SHAPE_INFO_SIZE = static_cast<uint32_t>(sizeof(MsprofShapeInfo));
constexpr uint32_t MS_PROF_SHAPE_HEADER_SIZE = static_cast<uint32_t>(sizeof(MsprofShapeHeader));
constexpr uint64_t EXTERNAL_WAIT_REFRESH_ENTRY_SIZE = sizeof(uint64_t);

struct ExternalEventRefreshLayout {
    // record refresh entry区域在device表中的偏移。
    uint64_t recordOffset{0U};
    // wait refresh entry区域在device表中的偏移。
    uint64_t waitOffset{0U};
    // host/device refresh表总大小，用于内存申请、拷贝和释放。
    uint64_t totalSize{0U};
};

struct ExternalEventRefreshInfo {
    // 本轮replay的host刷新buffer，随H2D任务guardMem生命周期释放。
    std::shared_ptr<uint8_t[]> hostRefresh{nullptr};
    // 本轮external record预分配但尚未发布到event的资源。
    std::vector<EventResource> preparedRecords;
    // 本轮external record和wait资源，挂靠到endGraph notify释放。
    std::vector<EventResource> retainedEventResources;
};

struct GraphUpdateInfo {
    uint32_t launchCnt{0U};
    Atomic<uint64_t> totalRecvCqeCnt{0ULL};
    uint64_t totalNeedCqeCnt{0ULL};
    uint32_t isCurExecuteNeedCqe : 1;
    uint32_t rsv : 31;
    std::mutex updateMutex;
    std::set<TaskInfo*> updateTask;         /* 通过set接口设置下来的更新任务 */
    std::set<TaskInfo*> curApplyUpdateTask; /* 本次graph launch时，应用的更新任务 */
};

enum class CaptureUpdateLayout : uint8_t { UNSELECTED, DYNAMIC, STATIC };

struct UbDwqePiInfo {
    void* currentPiAddr; // 指每个Jetty当前PI值对应的地址
    uint64_t count;      // 指当前Jetty上wqe的数量
    void* wqePiAddrArray; // 指每个wqe的pi值地址（sqe地址）*wqePiAddrArray[i] = (*currentPiAddr + i + 1) & 0xFFFF
};

class CaptureModel : public Model {
public:
    bool SupportsFixedTask(const TaskInfo* task) const;
    rtError_t RequestTaskEnabled(TaskInfo* task, bool enabled);
    rtError_t PrepareCompactTaskUpdates(bool& hasWork);
    CaptureUpdateLayout GetUpdateLayout() const { return updateLayout_; }
    explicit CaptureModel(ModelType type = RT_MODEL_CAPTURE_MODEL);

    ~CaptureModel() noexcept override;

    rtError_t LoadComplete() override;
    rtError_t LoadCompleteByStreamPrep(Stream*& stream) override;
    rtError_t LoadCompleteByStreamPostp(Stream* const stream) override;
    rtError_t LoadCompleteByStream() override;
    rtError_t Execute(Stream* const stm, int32_t timeout = -1) override;
    rtError_t ExecuteAsync(Stream* const stm) override;
    rtError_t TearDown() override;
    rtError_t InitExecutionOrderEvent();
    rtError_t AddStreamToCaptureModel(Stream* const stm);
    rtError_t SetEventBeforeExecute(Stream* const exeStm, CaptureModel* const captureMdl);
    rtError_t SetEventAfterExecute(Stream* const exeStm, CaptureModel* const captureMdl);
    bool IsAddStream(const Stream* stm) const;

    void EnterCaptureNotify(const int32_t singleOperStmId, const int32_t captureStmId);
    void ExitCaptureNotify();
    void ExitCaptureNotifyForSingleModel();

    void SetCaptureModelStatus(RtCaptureModelStatus status) { captureModelStatus_ = status; }

    RtCaptureModelStatus GetCaptureModelStatus() const { return captureModelStatus_; }

    void TerminateCapture()
    {
        if (captureModelStatus_ == RtCaptureModelStatus::CAPTURE_ACTIVE) {
            captureModelStatus_ = RtCaptureModelStatus::CAPTURE_INVALIDATED;
        }
    }

    bool IsCaptureReady() const { return (captureModelStatus_ == RtCaptureModelStatus::READY); }

    bool IsCaptureFinish() const { return (captureModelStatus_ > RtCaptureModelStatus::CAPTURE_INVALIDATED); }

    bool IsCapturing() const
    {
        return (
            (captureModelStatus_ == RtCaptureModelStatus::CAPTURE_ACTIVE) ||
            (captureModelStatus_ == RtCaptureModelStatus::CAPTURE_INVALIDATED));
    }

    bool IsCaptureActive() const { return (captureModelStatus_ == RtCaptureModelStatus::CAPTURE_ACTIVE); }

    bool IsCaptureInvalid() const { return (captureModelStatus_ == RtCaptureModelStatus::CAPTURE_INVALIDATED); }

    bool IsUpdating() const { return (captureModelStatus_ == RtCaptureModelStatus::UPDATING); }

    bool CanUpdate() const
    {
        return (
            (captureModelStatus_ == RtCaptureModelStatus::READY) ||
            (captureModelStatus_ == RtCaptureModelStatus::UPDATING));
    }

    void InsertSingleOperStmIdAndCaptureStmId(const int32_t singleOperStmId, const int32_t captureStmId)
    {
        singleOperStmIdAndCaptureStmIdMap_[singleOperStmId].insert(captureStmId);
    }

    int32_t GetOriginalStreamId(int32_t captureStreamId) const
    {
        for (const auto& entry : singleOperStmIdAndCaptureStmIdMap_) {
            if (entry.second.count(captureStreamId) != 0U) {
                return entry.first;
            }
        }
        return -1;
    }

    void InsertCaptureEvent(Event* const event) { captureEvents_.insert(event); }

    std::set<Event*> GetCaptureEvent() const { return captureEvents_; }

    void InsertSingleOperEvent(Event* const event) { singleOperEvents_.insert(event); }

    void DeleteSingleOperEvent(Event* const event) { (void)singleOperEvents_.erase(event); }

    rtError_t ResetCaptureEvents(Stream* const stm) const;

    rtError_t CheckExternalEventConstraints(const Event* const event, bool isRecord) const;
    // 注册capture阶段生成的external record占位任务，replay阶段再实例化真实record资源。
    rtError_t AddExternalRecordEvent(Event* event, uint32_t captureStreamId, uint32_t taskId);
    // 注册capture阶段生成的external wait占位任务，replay阶段再绑定真实producer资源。
    rtError_t AddExternalWaitEvent(Event* event, uint32_t captureStreamId, uint32_t taskId);

    rtError_t CollectHcclStreams(std::vector<Stream*>& streams) const override;

    const std::map<Stream*, std::vector<Stream*>>& GetAddStreamMap() { return addStreamMap_; }

    bool CheckIsUserAddStream(Stream* stm)
    {
        auto it = addStreamMap_.find(stm);
        COND_PROC((it != addStreamMap_.end()), return true;);

        return false;
    }

    void SetAddStreamMap(Stream* stm1, Stream* stm2) { addStreamMap_[stm1].push_back(stm2); }

    void InsertTaskGroupStreamId(const uint16_t streamId) { (void)taskGroupStmIds_.insert(streamId); }

    std::set<uint16_t>& GetTaskGroupStreamIds() { return taskGroupStmIds_; }

    void DeleteTaskGroupStreamId(const uint16_t streamId) { (void)taskGroupStmIds_.erase(streamId); }

    void ReplaceTaskGroupStreamId(const uint16_t oldStmId, const uint16_t newStmId)
    {
        auto iter = taskGroupStmIds_.find(oldStmId);
        if (iter != taskGroupStmIds_.end()) {
            (void)taskGroupStmIds_.erase(iter);
            (void)taskGroupStmIds_.insert(newStmId);
        }
    }

    void AddTaskGroupList(std::unique_ptr<TaskGroup>& taskGrp)
    {
        const std::unique_lock<std::mutex> lk(taskGroupListMutex_);
        taskGroupList_.push_back(std::move(taskGrp));
    }

    void SetTaskGroupErrCode(const rtError_t errCode) { taskGroupErrCode_ = errCode; }

    rtError_t GetTaskGroupErrCode(void) const { return taskGroupErrCode_; }

    const std::map<std::tuple<int32_t, uint16_t>, CondHandle*>& GetCondHandleTaskMap() const
    {
        return condHandleTaskMap_;
    }

    void DebugDotPrintTaskGroups(const uint32_t deviceId) const;
    void ReportedStreamInfoForProfiling() const;
    void ReportedStreamInfoForProfilingForAllModels();
    void EraseStreamInfoForProfiling() const;
    rtError_t SetShapeInfo(
        const Stream* const stm, const uint32_t taskId, const void* const infoPtr, const size_t infoSize);
    void ClearShapeInfo(const int32_t streamId, const uint32_t taskId);
    void* GetShapeInfo(const int32_t streamId, const uint32_t taskId, size_t& infoSize) const;

    rtError_t CacheLastTaskOpInfo(const void* const infoPtr, const size_t infoSize, const Stream* const stm);
    void ReportShapeInfoForProfiling() const;
    void ReportShapeInfoForProfilingForAllModels();
    void SetModelCacheOpInfoSwitch(const uint32_t status) const;
    void ReportTrackData(Profiler* profiler);
    void ReportTrackDataForAllModels(Profiler* profiler);

    uint32_t GetModelCacheOpInfoSwitch() const { return cacheOpInfoSwitch_; }

    void InsertRdmaPiValueModifyInfo(int32_t streamId, uint16_t taskId)
    {
        const std::lock_guard<std::mutex> lock(rdmaPiValueModifyTaskInfoMutex_);
        (void)rdmaPiValueModifyTaskInfoMap_[streamId].insert(taskId);
    }

    std::unordered_map<int32_t, std::unordered_set<uint16_t>> GetRdmaPiValueModifyTaskInfoMap() const
    {
        return rdmaPiValueModifyTaskInfoMap_;
    }

    bool IsSoftwareSqEnable(void) const { return isSoftwareSqEnable_; }

    void SetSoftwareSqEnable(void) { isSoftwareSqEnable_ = true; }
    std::vector<EventResource>* GetCurReplayExternalEventsRes() const { return curReplayExternalEventsRes_; }

    rtError_t BuildLogicSqs();
    rtError_t AllocAllLogicSqDeviceAddr(const uint32_t additionalSqeNum);
    // 在最终位置映射建立时登记需要重构的普通 wait Task。
    void MarkLogicSqSqeRefreshTask(TaskInfo* const task);
    // 刷新当前模型及其全部子模型中已登记的 Task SQE。
    rtError_t RefreshLogicSqTaskSqesAll();
    std::list<LogicSq*>& GetLogicSqs() { return logicSqs_; }
    void AddLogicSq(LogicSq* const logicSq, const bool isHead)
    {
        logicSqs_.push_back(logicSq);
        if (isHead) {
            headLogicSqs_.push_back(logicSq);
        }
    }
    const std::vector<LogicSq*>& GetHeadLogicSqs() const { return headLogicSqs_; }

    bool IsCaptureModelRunning(void) const { return (refCount_ != 0U); }

    bool IsCaptureModelRunningAfterPoll() const;

    bool ModelSqOperTryLock(void) { return sqBindMutex_.try_lock(); }

    void ModelSqOperUnLock(void) { return sqBindMutex_.unlock(); }

    void ResetTrackDataReportFlag();

    uint32_t GenerateSeqId() { return seqId_++; }

    const std::list<CondHandle*> CondHandle_() const { return condHandles_; }

    void ModelEraseCondHandle(CondHandle* const condHandle) { condHandles_.remove(condHandle); }

    void ModelPushBackCondHandle(CondHandle* const condHandle) { condHandles_.push_back(condHandle); }

    bool IsSubCaptureModel(void) const { return isSubCaptureModel_; }

    void SetSubCaptureModelEnable(void) { isSubCaptureModel_ = true; }

    const std::vector<StreamRange>& GetFlattenedMainRanges() const { return flattenedMainRanges_; }

    void SetCondHandle(rtCondHandle_t condHandle) { condHandle_ = condHandle; }

    rtCondHandle_t GetCondHandle() const { return condHandle_; }

    void SetIsNeedUpdateEndGraph(bool isNeedUpdateEndGraph) { isNeedUpdateEndGraph_ = isNeedUpdateEndGraph; }

    void SetRootExeStreamId(uint16_t rootExeStreamId) { rootExeStreamId_ = rootExeStreamId; }

    uint16_t GetRootExeStreamId() const { return rootExeStreamId_; }

    uint32_t GetLoadCompleteNotifyid() const { return loadCompleteNotifyId_; }

    const TaskGroup* GetTaskGroup(uint16_t streamId, uint16_t taskId);
    void ReleaseTaskArgHandle(const uint16_t streamId, const uint16_t taskId);
    rtError_t Update(void);
    void ProcessExternalRecordNormalCqe(TaskInfo* const taskInfo, const rtCqReport_t& logicCq);

    rtError_t ReleaseNotifyId(uint32_t& releaseNum);
    rtError_t UpdateNotifyId(Stream* const exeStream);
    // endGraph + alloc sq cq + Send sqe + bind sq cq + load complete + update task
    rtError_t BuildSqCq(Stream* const exeStream);
    void DeconstructSqCq(void);
    rtError_t TryRecycleResource(uint32_t& releaseSqNum, uint32_t& releaseNtyNum) override;
    rtError_t TryRecycleResource(const JettyType type, uint32_t& releaseNum) override;
    rtError_t ReleaseSqCqAndNotifyId(uint32_t& releaseSqNum, uint32_t& releaseNtyNum, bool isDeconstruct = false);
    void CaptureModelExecuteFinish(const uint32_t errCode);

    // 子模型资源管理相关方法
    void GetSqCqTotalNum(uint32_t& logicSqNum);
    rtError_t ModelEndGraph();
    rtError_t SendLoadCompleteEndGraph();
    rtError_t AllocSqCqAndBindInternal();
    rtError_t AllocAllSqCq();
    rtError_t ReleaseSqCqInternal(uint32_t& releaseNum);
    rtError_t ReleaseAllSubModelSqCq(uint32_t& releaseNum);
    rtError_t LoadCompleteAll(uint32_t loadCompltetNotifyId);
    void UpdateIsNeedUpdateEndGraphFlagAll();
    rtError_t UpdateNotifyIdAll(Stream* const exeStream);
    rtError_t UpdateNotifyIdForAllModels(Stream* const exeStream);
    rtError_t UpdateCondTaskNotifyWaitSqe(Stream* const exeStream);
    rtError_t UpdateStreamActiveTaskFuncCallMemAll();
    rtError_t UpdateCondTaskFuncCallMemAll();
    void SetRootExeStreamIdAll(uint16_t rootExeStreamId);
    rtError_t StoreCondHandleTaskInfo(const int32_t streamId, const uint16_t taskId, CondHandle* condHandle);
    bool CheckSubModelsIsEndCapture();
    void ClearCachedAllSubModels();
    uint32_t GetSubModelStreamIdBySqId(const uint16_t sqId);

    rtError_t MarkStreamActiveTask(TaskInfo* streamActiveTask); // the task of stream active is need updated
                                                                // after sq cq is allocated
    rtError_t RestoreForSoftwareSq(Device* const dev);
    rtError_t RestoreForSoftwareSqForOneModels(Device* const dev);

    rtError_t BindJettyForUbdma();
    rtError_t RecycleJettyByType(uint32_t jettyTypeBitmap, JettyType requiredType, uint32_t& releaseNum);
    rtError_t ReleaseAllJetty();
    rtError_t PrepareDwqeJetty();

    bool GetJettyBindFlag() const { return jettyBindFlag_; }
    void SetJettyBindFlag(bool bound) { jettyBindFlag_ = bound; }
    rtError_t EndCaptureAdapterProc();
    CaptureModel* GetRootModel();
    bool IsExecuteException() const;
    void SetExecuteExceptionFlagForAllModels(bool flag);
    void ClearExecuteExceptionFlagForAllModels();
    rtError_t BuildFlattenedStreamRanges(Stream* const headStream, std::vector<StreamRange>& ranges);
    rtError_t CreateLogicSqActiveTask(
        LogicSq* const currentLogicSq, const LogicSq* const nextLogicSq, const uint32_t hwPos);

    GraphUpdateInfo& GetGraphUpdateInfo() { return updateInfo_; }

    std::mutex& GetExecutionOrderMutex() { return executionOrderMutex_; }

    void SetEndGraphNotifyWaitSubmitted() { isEndGraphNotifyWaitSubmitted_ = true; }

    void InsertGraphUpdateTask(TaskInfo* const taskInfo);
    void ClearGraphUpdateTask();
    bool HasExternalEvent() { return !externalRecordEventItems_.empty(); }
    rtError_t CopyTaskArgsDeviceBuffer(const TaskInfo* taskInfo, void** devBufferAddr, size_t* size);

protected:
    rtError_t ModelIdAlloc() override;

private:
    void CollectSourceStreamRanges(
        Stream* const headStream, std::vector<StreamRange>& ranges, const bool stripCascadeActive) const;
    rtError_t BuildOneToOneCaptureLogicSqs();
    rtError_t BuildFlattenedCaptureLogicSqs();
    void ClearLogicSqSqeRefreshTasks();
    rtError_t RefreshLogicSqTaskSqes();
    rtError_t AllocSqCqProc(const uint32_t logicSqNum) const;
    rtError_t BindSqCq(void);
    rtError_t UnBindSqCq(void);
    rtError_t ConfigLogicSqTail(void) const;
    rtError_t UpdateStreamActiveTaskFuncCallMem(void);
    void SetExecuteExceptionFlag(bool flag) { isExecuteException_ = flag; }
    void RollbackSqCqArray(void);
    void RollbackAllSqCq(void);
    void ClearStreamActiveTask(void);
    void ReleaseArgsDeviceBufferBackups(bool releaseDeviceMemory);
    std::list<void*> argsDeviceBufferBackups_;
    void ReleaseLogicSqActiveTaskStream(void);
    void ResetStreamActiveTaskLogicSq(void);
    void FinalizeHostStateOnExit() noexcept;
    Stream* GetOriginalCaptureStream(void) const;
    rtError_t CheckExecuteReady(void) const;
    rtError_t PreModelExecute(Stream* const stm, ExternalEventRefreshInfo* refreshInfo, bool& executeRefAcquired);
    rtError_t ExecuteModel(
        Stream* const stm, int32_t timeout, const uint8_t executeMode, ExternalEventRefreshInfo* refreshInfo);
    rtError_t PostModelExecute(Stream* const stm, ExternalEventRefreshInfo* refreshInfo);
    rtError_t ExecuteCommon(Stream* const stm, int32_t timeout, const uint8_t executeMode);
    rtError_t AddPreviousExecutionDependency(Stream* const stm) const;
    rtError_t BindSqCqAndSendSqe(void);
    rtError_t RebuildAllExternalTaskSqes() const;
    // capture end阶段创建external refresh表并替换record/wait占位任务。
    rtError_t FinalizeExternalRefreshTable();
    // 释放capture model持有的external refresh host模板和device表。
    void ReleaseExternalRefreshTable();
    // graph replay前准备本轮host refresh内容并持有record/wait资源。
    rtError_t PrepareExternalEventRefreshInfo(ExternalEventRefreshInfo* refreshInfo);
    rtError_t AllocateExternalRefreshTable();
    rtError_t BuildActualExternalRecordTasks();
    rtError_t BuildActualExternalWaitTasks();
    rtError_t PrepareExternalRecordsForReplay(ExternalEventRefreshInfo* refreshInfo);
    rtError_t PrepareExternalWaitsForReplay(ExternalEventRefreshInfo* refreshInfo);
    rtError_t BindStreamToModel(void);
    rtError_t UnBindStreamToModel(void);
    void ReportCacheTrackData();
    rtError_t InitAllSubCaptureModelCondTaskByDefValue(Stream* const stm);
    rtError_t PrepareGraphUpdateProc(Stream* const exeStm);
    rtError_t PrepareTaskEnabledUpdate(
        TaskInfo* const taskInfo, bool enabled, std::vector<void*>& dsts, std::vector<void*>& srcs,
        std::vector<size_t>& sizes) const;
    rtError_t PrepareTaskUpdate(
        TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes);
    rtError_t PrepareExternalWaitTaskUpdateInfo(TaskInfo* const taskInfo);
    rtError_t PrepareHostFuncTaskUpdateInfo(
        TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes);
    rtError_t PrepareKernelTaskUpdateInfo(
        TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes) const;
    rtError_t PrepareExternalRecordTaskUpdate(
        TaskInfo* const taskInfo, std::vector<void*>& dsts, std::vector<void*>& srcs, std::vector<size_t>& sizes);
    rtError_t PrepareExternalRecordReplayInfo();
    void SwapUpdateTask();
    rtError_t CheckUpdateTask() const;
    std::vector<CaptureModel*>& GetAllSubCaptureModels();
    void RestoreJettyForSnapshot();
    rtError_t RefreshJettyInfoList();
    bool ReportSingleCaptureStreamInfo(
        uint16_t captureStatus, uint32_t captureStmId, uint32_t singleOperStmId, uint64_t timeStamp) const;
    RtCaptureModelStatus captureModelStatus_{RtCaptureModelStatus::NONE};
    mutable uint32_t cacheOpInfoSwitch_{0U}; // aclgraph stream status: 0: false, 1:true
    std::map<int32_t, std::map<uint32_t, std::unique_ptr<uint8_t[]>>> shapeInfos_;
    std::unordered_map<int32_t, std::unordered_set<int32_t>> singleOperStmIdAndCaptureStmIdMap_;
    std::set<Event*> singleOperEvents_;
    std::set<Event*> captureEvents_;
    // external record占位任务引用，capture end和每次replay按该列表刷新。
    std::map<std::tuple<uint32_t, uint32_t>, Event*> externalRecordEventItems_;
    // external wait占位任务引用，capture end和每次replay按该列表刷新。
    std::map<std::tuple<uint32_t, uint32_t>, Event*> externalWaitEventItems_;
    // external refresh表布局，先存record entry，再存wait producer地址entry。
    ExternalEventRefreshLayout externalEventRefreshLayout_;
    // capture model生命周期内固定的device refresh表基地址。
    void* externalEventRefreshDeviceBase_{nullptr};
    // capture end生成的host模板，replay时复制后仅刷新动态字段。
    std::shared_ptr<uint8_t[]> externalEventRefreshHostTemplate_{nullptr};
    // 每次replay的Event资源owner在execute期间由此中转，并由主endGraph notify接管。
    std::vector<EventResource>* curReplayExternalEventsRes_{nullptr};
    CaptureUpdateLayout updateLayout_{CaptureUpdateLayout::UNSELECTED};
    GraphUpdateInfo updateInfo_{};
    std::map<Stream*, std::vector<Stream*>> addStreamMap_; // key为add进来的stream，value为隐式创建的stream
    Event* streamSyncEvent_{nullptr};
    std::mutex executionOrderMutex_;
    Event* executionOrderEvent_{nullptr};
    std::mutex taskGroupListMutex_;
    std::set<uint16_t> taskGroupStmIds_;
    std::vector<std::unique_ptr<TaskGroup>> taskGroupList_;
    rtError_t taskGroupErrCode_{RT_ERROR_NONE};
    mutable std::mutex rdmaPiValueModifyTaskInfoMutex_;
    std::unordered_map<int32_t, std::unordered_set<uint16_t>> rdmaPiValueModifyTaskInfoMap_;
    bool isSoftwareSqEnable_{false};
    rtDeviceSqCqInfo_t* sqCqArray_{nullptr};
    struct sq_switch_stream_info* switchInfo_{nullptr};
    uint32_t sqCqNum_{0U};
    std::mutex streamActiveTaskListMutex_;
    std::vector<TaskInfo*> streamActiveTaskList_;
    std::mutex sqBindMutex_;
    std::list<CondHandle*> condHandles_; // 模型下发的condHandle
    uint32_t refCount_{0U};
    bool isEndGraphNotifyWaitSubmitted_{false};
    bool isNeedUpdateEndGraph_{false};
    uint64_t beginCaptureTimeStamp_{0UL};
    // false表示当前Track采集尚未上报Graph元数据，true表示已上报。
    // 运行期间的读写由trackDataReportMutex_保护；Stop复位为false后，下一轮replay重新上报。
    std::mutex trackDataReportMutex_;
    bool trackDataReportFlag_{false};
    std::atomic<uint32_t> seqId_{0};
    std::mutex jettyMutex_;
    bool jettyBindFlag_{false}; // 表示当前model里normal jetty的绑定状态 -- 改成 jettyBindFlag_
    std::mutex condHandleTaskMapLock_;
    std::map<std::tuple<int32_t, uint16_t>, CondHandle*>
        condHandleTaskMap_;                         // <stream id, condition task id>, condHandle 只有父model非空
    std::vector<CaptureModel*> cachedAllSubModels_; // 只有根model有效，子model为空。缓存所有子model
    bool isSubCaptureModel_{false};
    uint64_t resourceGroupId_{0U};                  // 资源组ID，同一父子关系网共享
    rtCondHandle_t condHandle_{nullptr};            // 模型归属的condHandle
    uint16_t rootExeStreamId_{UINT16_MAX};
    uint32_t loadCompleteNotifyId_{0U};             // 用于子模型task error等异常场景
    std::list<LogicSq*> logicSqs_;                  // 归属本model；模型执行/释放随本model
    bool isExecuteException_{false};                // 模型执行是否异常
    // 需要模型首次激活的入口，级联后继不在其中。
    std::vector<LogicSq*> headLogicSqs_;
    // 有序源 SQE 区间，供父层拼接；源缓冲在构建 LogicSq 前保留。
    std::vector<StreamRange> flattenedMainRanges_;
    // 最终 LogicSq 位置确定后，需要按 hwPos 重构的普通 wait 类任务。
    std::mutex logicSqSqeRefreshTaskMutex_;
    std::set<TaskInfo*> logicSqSqeRefreshTasks_;
    // 仅管理新级联 Active 的 TaskInfo/FC，不独占 RTSQ。
    Stream* logicSqActiveTaskStream_{nullptr};
};
} // namespace runtime
} // namespace cce

#endif // __CCE_RUNTIME_CAPTURE_MODEL_HPP__
