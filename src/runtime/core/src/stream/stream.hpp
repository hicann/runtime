/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_STREAM_HPP__
#define __CCE_RUNTIME_STREAM_HPP__

#include "common/enum_log.hpp"
#include "runtime/base.h"

#include <atomic>
#include <pthread.h>
#include <list>
#include <vector>
#include <mutex>
#include <set>
#include <map>
#include <fstream>
#include <memory>
#include <sstream>
#include "runtime/dev.h"
#include "base.hpp"
#include "osal.hpp"
#include "driver/ascend_hal.h"
#include "group_device.hpp"
#include "npu_driver.hpp"
#include "host_task.hpp"
#include "task_info.hpp"
#include "device_sq_cq_pool.hpp"
#include "sq_addr_memory_pool.hpp"
#include "event.h"
#include "runtime_handle_guard.h"
#include "stars_arg_manager.hpp"
#include "stream_extension.hpp"

namespace cce {
namespace runtime {
// Sync callback parameters: ownership remains with the waiter, or Device after failure.
struct SyncFuncArgs {
    pthread_cond_t cond;
    pthread_mutex_t mutex;
    uint32_t currentCnt;
};

rtError_t CreateSyncFuncArgs(SyncFuncArgs*& args);
void DestroySyncFuncArgs(SyncFuncArgs* args);

constexpr uint64_t ABORT_STREAM_TIMEOUT = (60UL * 1000 * 1000); // us
constexpr uint32_t DEBUG_JSON_PRINT_VERBOSE = 0x1U;
constexpr uint32_t NOP_TASK_E2E_DURATION = 1U;
constexpr uint32_t RECORD_TASK_E2E_DURATION = 5U;
constexpr uint32_t WAIT_TASK_E2E_DURATION = 15U;
constexpr uint32_t DEFAULT_TASK_E2E_DURATION = 10U;

constexpr uint16_t STREAM_TASK_BUFF_SIZE = 1025U;
constexpr uint16_t STREAM_PUBLIC_TASK_BUFF_SIZE = 10241U;
constexpr uint32_t TASK_NO_SEND_CQ_MAX = 32U;
constexpr uint32_t ACTIVE_TASK_CNT_MAX = 1U;
constexpr uint32_t DVPP_RR_WRITE_VALUE_LEN = 32U;
// Dvpp send 2 write value, Consistent runtime
constexpr uint32_t DVPP_RR_TASK_NUM = 2U;
constexpr uint32_t CTRLSQ_SYNC_CNT = 1000U;
constexpr uint32_t RECYCLE_CNT = 32U;
constexpr uint32_t RECYCLE_INTERVAL = 10U;
constexpr uint64_t STREAM_FAILURE_MODE_MASK = 0x00000001U;
constexpr uint32_t STREAM_TO_FULL_CNT = 64U;
constexpr uint32_t MODEL_STREAM_RESERVED_SQE_NUM = 32U;
constexpr uint32_t STREAM_SQE_BUFFER_MAX_SIZE = 2U * 1024U * 1024U; // 2M, max sq depth 32768
constexpr uint32_t STREAM_SQ_MAX_DEPTH = 32768U;

// 自动切分SQ相关常量
constexpr uint32_t STREAM_SQE_BUFFER_INIT_SIZE = 2U * 1024U * 64U; // host sq buffer初始化大小 128K (128 * 1024)
constexpr uint32_t HOST_SQ_MAX_COUNT = 32767U;                     // 32K-1后创建slave stream

constexpr float NOP_TASK_DURATION = 0.5F;
constexpr float RECORD_TASK_DURATION = 4.5F;
constexpr float WAIT_TASK_DURATION = 14.5F;
constexpr float DEFAULT_TASK_DURATION = 9.5F;

class Event;
class Context;
class Device;
class Runtime;
class Task;
class EventRecordTask;
class Model;
class Label;
class DvppGrp;
class TaskResManage;
class StreamSqCqManage;
class EngineStreamObserver;
class TaskAllocator;
class LogicSq;
class StreamLaunchManager;
class CCStreamResManage;

enum class TagtsSqAllocType : std::uint32_t { SQ_ALLOC_TYPE_RT_DEFAULT = 0U };
using RtSqAllocType = TagtsSqAllocType;
typedef enum TagStreamFailureMode {
    CONTINUE_ON_FAILURE = 0U,
    STOP_ON_FAILURE = 1U,
    ABORT_ON_FAILURE = 2U,
} TsStreamFailureMode;
RT_ENUM_LOG_DECLARE(StreamFailureModeLogToString, uint64_t)

enum class StreamStateCallback : uint8_t {
    RT_STREAM_STATE_CALLBACK = 0,
    RTS_STREAM_STATE_CALLBACK,
    STREAM_CALLBACK_TYPE_MAX
};
RT_ENUM_LOG_DECLARE(StreamStateCallbackToString, StreamStateCallback)

struct RtTaskCqeStatus {
    TaskInfo* taskPtr;
    bool isCqeArrived;
};

struct RtStarsRecordQueue {
    uint32_t* queue = nullptr;
    uint32_t size = 0U;
    uint32_t front = 0U;
    uint32_t rear = 0U;
    uint32_t count = 0U;
};

struct TraceArgs {
    uint32_t modelId;
    int32_t streamId;
    uint16_t taskId;
    std::string taskType;
    int32_t numBlocks = -1;
    int32_t taskRation = 0;
    int32_t schemMode = static_cast<int32_t>(RT_SCHEM_MODE_END);
    int32_t activeStreamId = -1;
    std::string extendInfo;
    std::string kernelArgs;
    uint32_t argsSize = 0U;
    std::string conditionalNodeType;
    uint32_t conditionalNodeSize = 0U;
    std::string subGraphIdList;
    uint32_t parentGraphId = MAX_UINT32_NUM;
};

struct TraceEvent {
    std::string name;
    std::string pid;
    std::string tid;
    double ts;
    double dur;
    std::string ph;
    TraceArgs args;
};

struct ModelDebugTaskCursor {
    size_t nextTask;
    size_t endTask;
};

enum class StreamTaskGroupStatus : uint8_t { NONE, SAMPLE, UPDATE, BUTT };

struct TaskGroup {
    std::vector<std::pair<uint16_t, uint16_t>> taskIds; // streamId + taskId
    bool isUpdate{false};
    uint32_t updateTaskIndex{0};
};

// 自动切分SQ上下文结构体
struct AutoSplitSqContext {
    std::vector<Stream*> slaveStreams; // master stream的slave列表
    int32_t exposedStreamId{-1};       // 对外暴露的streamId (master的)
    uint32_t curStreamSqeCount{0U};    // 当前stream已分配的SQE数量
};

enum class StreamInfoExHeaderType : uint8_t {
    TS_SQCQ_NORMAL_TYPE = 0,
    TS_SQCQ_TOPIC_TYPE,
    TS_SUB_TYPE_INVALID,
};

enum class StreamSubscribeFlag : uint8_t {
    SUBSCRIBE_NONE = 0,
    SUBSCRIBE_USER,
    SUBSCRIBE_RUNTIME,
};
RT_ENUM_LOG_DECLARE(StreamSubscribeFlagToString, StreamSubscribeFlag)

enum class UpdateTaskFlag : int32_t {
    SUPPORT = 0,
    NOT_SUPPORT,
    NOT_SUPPORT_AND_SKIP,
};

enum class StreamStatus : uint8_t { NORMAL = 0U, ABNORMAL = 1U };

// A stream is a sequence of task that execute in order.
class Stream : public NoCopy {
public:
    Stream(Device* const dev, const uint32_t prio);
    Stream(Device* const dev, const uint32_t prio, const uint32_t stmFlags, DvppGrp* const dvppGrp = nullptr);
    Stream(const Context* const stmCtx, const uint32_t prio);
    Stream(const Context* const stmCtx, const uint32_t prio, const uint32_t stmFlags);
    ~Stream() override;
    rtInnerObject* GetInnerHandle() { return &handle_; }
    const rtInnerObject* GetInnerHandle() const { return &handle_; }

    // init stream
    virtual rtError_t Setup();

    virtual rtError_t SetupWithoutBindSq();
    virtual rtError_t SetupForAutoSplit();
    virtual rtError_t CreateStreamArgRes();

    // ArgManager interface
    bool GetIsHasArgPool() const { return isHasArgPool_; }
    virtual uint32_t GetArgPos() const;
    virtual void ArgReleaseStmPool(TaskInfo* const taskInfo) const;
    virtual void ArgReleaseSingleTask(TaskInfo* const taskInfo, bool freeStmPool);
    virtual void ArgReleaseMultipleTask(TaskInfo* const taskInfo);

    // kernel参数加载统一入口：通过 ArgManager 4 步流程（copy 判定→分配→地址修复→H2D 拷贝）
    template <typename T>
    rtError_t LoadArgsInfo(
        const T* argsInfo, const bool useArgPool, StarsArgLoaderResult* const result,
        const LoadPolicy policy = LoadPolicy::LP_GENERIC) const
    {
        if (argManage_ != nullptr) {
            return argManage_->LoadArgs(argsInfo, useArgPool, result, policy);
        }
        result->kerArgs = argsInfo->args;
        return RT_ERROR_NONE;
    }

    rtError_t GetDevArgsAddr(
        const rtArgsEx_t* const argsInfo, void** const devArgsAddr, void** const argsHandle, uint32_t logDeviceId);

    virtual void SetAbortStatus(rtError_t status);

    virtual rtError_t GetAbortStatus() const;

    void SetStopped(bool stopped) { isStopped_.store(stopped); }
    bool IsStopped() const { return isStopped_.load(); }

    virtual void SetBeingAbortedFlag(bool abortFlag);

    virtual bool GetBeingAbortedFlag();

    virtual rtError_t CleanSq();

    virtual rtError_t TaskKill(const uint32_t operationType);

    // only pid abort use default
    virtual rtError_t TaskAbortByType(uint32_t& result, const uint32_t opType, const uint32_t targetId = 0U);

    virtual rtError_t SqCqUpdate();

    virtual rtError_t ReAllocStreamId();
    virtual rtError_t AllocStreamId();
    rtError_t ReBuildDriverStreamResource();

    virtual rtError_t Restore();

    // only pid abort use default
    virtual rtError_t QueryAbortStatusByType(uint32_t& status, const uint32_t opType, const uint32_t targetId = 0U);

    virtual rtError_t RecoverAbortByType(const uint32_t opType, const uint32_t targetId, uint32_t& result);

    virtual rtError_t QueryRecoverStatusByType(uint32_t& status, const uint32_t opType, const uint32_t targetId);

    virtual rtError_t QuerySq(const uint32_t queryType, uint32_t& status);

    virtual bool IsNeedSendFlipTask(uint16_t preTaskId);

    // destroy this stream
    virtual rtError_t TearDown(const bool terminal = false, bool flag = true);

    virtual void EnterFailureAbort();
    bool IsSeparateSendAndRecycle() const;
    // use ctrlsq to recycle task in stream
    rtError_t RecycleTaskWithCtrlsq(Device* const dev, const uint32_t logicCqId, const uint32_t recycleCnt);

    // Block following task to issue after this until the event complete.
    rtError_t WaitEvent(Event* const evt, const uint32_t timeout);

    virtual void StreamLock();
    uint32_t GetSchedOperatorCount() const { return schedOperatorCount_; }
    void SetSchedOperatorCount(const uint32_t count) { schedOperatorCount_ = count; }
    // Start a new counting lifecycle; UINT32_MAX keeps the first gate wait pending.
    void InitSchedOperatorCount() { schedOperatorCount_ = UINT32_MAX; }
    void ResetSchedOperatorCount() { schedOperatorCount_ = 0U; }
    void CountSchedOperator(const uint32_t interval)
    {
        if (schedOperatorCount_ < interval) {
            ++schedOperatorCount_;
        }
    }

private:
    // Physical-stream count under submission serialization; UINT32_MAX means the first wait is pending.
    uint32_t schedOperatorCount_ = UINT32_MAX;

public:
    virtual void StreamUnLock();

    void ModelExecuteGroupLock();
    void ModelExecuteGroupUnLock();

    void StreamSyncLock();
    bool StreamSyncTryLock(uint64_t time);

    void StreamSyncUnLock();

    void StreamRecycleLock();
    void StreamRecycleUnlock();

    rtError_t AcquireTimeline(uint64_t& base, uint32_t& offset);
    rtError_t ReleaseTimeline(const uint64_t base, const uint32_t offset);
    uint64_t GetTimelineValue(const uint64_t base, const uint32_t offset);

    void StreamSyncFinishReport() const;
    // Block current host thread until all task ahead finish.
    virtual rtError_t Synchronize(
        const bool isNeedWaitSyncCq = false, int32_t timeout = -1, uint32_t mode = RT_DEVICE_SCHEDULE_AUTO);
    rtError_t SynchronizeBlocking(int32_t timeout);
    rtError_t CheckSyncStatus() const;

    // Query state of event
    rtError_t Query(void) const;

    rtError_t FreePersistentTaskID(TaskAllocator* const tskAllocator);

    rtError_t GetError(void);
    rtError_t ProcessDrvErr(void);
    void SetContextFailureCode();
    rtError_t SetFailMode(const uint64_t mode);

    void EraseEventTask(TaskInfo* const tsk);
    void InsertEventTask(TaskInfo* const tsk);

    int32_t Id_() const { return streamId_; }

    // profiling needs to record the actual stream that executes the task.
    int32_t AllocTaskStreamId() const
    {
        if (captureStream_ != nullptr) {
            return captureStream_->Id_();
        } else {
            return streamId_;
        }
    }

    uint32_t GetSqId() const { return sqId_; }
    uint32_t GetSqIdByPos(const uint32_t pos) const;

    uint64_t GetSqIdMemAddr() const { return sqIdMemAddr_; }

    void SetSqIdMemAddr(const uint64_t sqIdMemAddr)
    {
        sqIdMemAddr_ = sqIdMemAddr;
        return;
    }

    uint32_t GetCqId() const { return cqId_; }

    uint32_t GetPoolId() const { return poolId_; }

    Device* Device_() const { return device_; }

    CCStreamResManage* GetCCStreamResource() const { return ccStreamResource_; }

    void SetCCStreamResource(CCStreamResManage* const resource) { ccStreamResource_ = resource; }

    CCStreamResManage* TakeCCStreamResource()
    {
        CCStreamResManage* const resource = ccStreamResource_;
        ccStreamResource_ = nullptr;
        return resource;
    }

    uint32_t Priority() const { return priority_; }

    void SetContext(Context* ctx) { context_ = ctx; }

    void SetPoolId(uint32_t poolId) { poolId_ = poolId; }

    Context* Context_() const { return context_; }

    void SetName(const char_t* name)
    {
        if (name != nullptr) {
            (void)name_.assign(name);
        }
    }

    void SetModel(Model* mdl) { model_ = mdl; }

    Model* Model_() const { return model_; }

    bool IsModelStream() const { return model_ != nullptr; }

    uint32_t Flags() const { return flags_; }

    void SetErrCode(const uint32_t errCode)
    {
        errCode_ = errCode;
        if (GetFailureMode() == ABORT_ON_FAILURE) {
            SetContextFailureCode();
        }
    }

    uint32_t GetErrCode() const { return errCode_; }

    void SetDrvErr(const uint32_t drvErr) { drvErr_ = drvErr; }

    uint32_t GetDrvErr() const { return drvErr_; }

    bool NeedSaveTask(const TaskInfo* const tsk) const;

    bool NeedDelSelfStream(void) const;

    uint32_t GetCbRptCqid() const;

    uint32_t GetCbGrpId() const;

    bool IsHostFuncCbReg();

    uint32_t GetPriority() const { return priority_; }
    void SetPriority(const uint32_t priority) { priority_ = priority; }
    void PushPersistentTaskID(uint32_t taskID)
    {
        const std::lock_guard<std::mutex> stmLock(persistentTaskMutex_);
        persistentTaskid_.push_back(taskID);
    }

    bool IsPersistentTaskFull();
    void FreePersistentTaskID(const Stream* const exeStream);
    // some works are not supported in model compile step,
    //      e.q. HCCL task need device memory but not supported now;
    //             so HCCL kernel task can't support arg memory 0 cpy in model loading step,
    //             which need runtime alloc and mamage arg memory.
    bool NonSupportModelCompile() const
    {
        return (
            (Flags() & (RT_STREAM_FORCE_COPY | RT_STREAM_PERSISTENT)) == (RT_STREAM_FORCE_COPY | RT_STREAM_PERSISTENT));
    }

    void* L2BaseVaddr() const { return l2BaseVaddr_; }

    void InsertLabelList(Label* label)
    {
        labelLock_.Lock();
        labels_.push_back(label);
        labelLock_.Unlock();
    }

    bool IsTaskSink() const { return GetBindFlag() && ((Flags() & RT_STREAM_AICPU) == 0); }

    bool IsSteamNeedFastCq() const { return needFastcqFlag_; }

    void SetLastTaskId(uint32_t lastTaskId) { lastTaskId_ = lastTaskId; }

    uint32_t GetLastTaskId() const { return lastTaskId_; }

    bool NeedSubmitTask(void) const { return needSubmitTask_; }

    void SetNeedSubmitTask(bool needSubmitTask) { needSubmitTask_ = needSubmitTask; }

    void PushbackSwitchNArgs(void* args) { switchNArg_.push_back(args); }

    void* GetOnProfDeviceAddr(void) const { return onProfDeviceAddr_; }

    void SetOnProfDeviceAddr(void* streamOnProfAddr) { onProfDeviceAddr_ = streamOnProfAddr; }

    void* GetOnProfHostRtAddr(void) const { return onProfHostRtAddr_; }

    void SetOnProfHostRtAddr(void* streamOnProfAddr) { onProfHostRtAddr_ = streamOnProfAddr; }

    void* GetOnProfHostTsAddr(void) const { return onProfHostTsAddr_; }

    void SetOnProfHostTsAddr(void* streamOnProfAddr) { onProfHostTsAddr_ = streamOnProfAddr; }

    void SetBindFlag(bool flag) { bindFlag_.Set(flag); }

    bool GetBindFlag() const { return bindFlag_.Value(); }

    bool GetStarsWrCqeFlag() const
    {
        return (dvppGrp_ != nullptr); // all dvpp task need cqe in stars
    }

    void SetRecycleFlag(bool flag) { recycleFlag_.Set(flag); }

    bool GetRecycleFlag() const { return recycleFlag_.Value(); }

    void SetSubscribeFlag(StreamSubscribeFlag flag) { subscribeFlag_.Set(flag); }

    StreamSubscribeFlag GetSubscribeFlag() const { return subscribeFlag_.Value(); }

    void SetStreamStopSyncFlag(bool flag) { streamStopSyncFlag_ = flag; }

    void SetStreamFastSync(bool flag) { streamFastSync_ = flag; }

    bool IsDavinciTask(const TaskInfo* const tsk) const;

    bool IsFusionKernelTask(const TaskInfo* const tsk) const;

    bool CheckASyncRecycle();

    rtError_t AddTaskToStream(const TaskInfo* const tsk);

    rtError_t UpdateAllPersistentTask();
    virtual rtError_t WaitTaskFinished(const SyncRecordInfo& recordId, int32_t timeout);
    virtual void EnterModelExec() {}
    virtual void ExitModelExec() {}
    virtual bool NeedAbortModelOnTimeout() const { return false; }
    virtual void HandleTimedOutSyncRecord(const SyncRecordInfo& recordId) { UNUSED(recordId); }
    virtual void EnterStreamSync() {}
    virtual void ExitStreamSync() {}
    virtual bool IsCqeRecvReserved() const { return false; }
    virtual bool IsSyncRecordTask(const TaskInfo&) const { return false; }
    virtual TaskInfo* GetSyncRecordTaskAt(uint32_t) const { return nullptr; }
    // Head offset for SQ resume on an error CQE; keep each chip's default behavior.
    virtual uint32_t GetRtsqResumeOffset(const TaskInfo* const taskInfo, const uint32_t sqHead) const;

    void CacheBindTrackTaskId(const uint16_t taskId) { cacheTrackTaskid_.push_back(taskId); }

    const std::list<uint16_t>& GetCacheTrackTaskList() const;

    void ClearCacheTrackTaskList() { cacheTrackTaskid_.clear(); }

    void CacheCaptureTaskId(const uint16_t taskId);

    void InsertCacheStream();
    virtual void EraseCacheStream();

    bool IsStreamFull(const uint32_t head, const uint32_t tail, const uint32_t depth, const uint32_t addCnt);

#define FLAG_OFFSET (31U)
    bool StarsCheckSqeFull(const uint32_t sendSqeNum);
    void StarsSqTailAdd();
    void StarsSqHeadSet(const uint32_t data);

    RtStarsRecordQueue StarsGetWrRecordQueue() { return wrRecordQueue_; }

    virtual rtError_t StarsAddTaskToStream(TaskInfo* const tsk, const uint32_t sendSqeNum);

    rtError_t StarsAddTaskToStreamForModelUpdate(TaskInfo* const tsk, const uint32_t sendSqeNum);
    rtError_t TryDelRecordedTask(const bool isTaskBind, const uint16_t tailTaskId);

    rtError_t StarsTryDelRecordedTask(const TaskInfo* const workTask, const bool isTaskBind, const uint16_t tailTaskId);

    rtError_t TryDelDavinciRecordedTask(const uint16_t tailTaskId, uint16_t* const delTaskId);

    virtual rtError_t StarsGetPublicTaskHead(
        TaskInfo* workTask, const bool isTaskBind, const uint16_t tailTaskId, uint16_t* const delTaskId);
    rtError_t GetPublicTaskHead(const bool isTaskBind, const uint16_t tailTaskId, uint16_t* const delTaskId);
    void BatchDelDavinciRecordedTask(const uint16_t tailTaskId, const uint32_t davinciTaskNum);

    void ClearTaskCount(const bool isTaskBind);

    int32_t GetRecycleTaskHeadId(const uint16_t tailTaskId, uint16_t& recycleTaskId);

    uint8_t GetTaskRevFlag(const bool isTaskBind);

    void SetStreamMark(const TaskInfo* const tsk);
    bool IsTaskLimited(const TaskInfo* const tsk);

    virtual uint32_t GetPendingNum() const { return pendingNum_.Value(); }
    rtError_t ProcRecordTask(TaskInfo*& tsk);
    virtual rtError_t SubmitRecordTask(int32_t timeout);
    virtual rtError_t SubmitSyncRecordTask(int32_t timeout, SyncRecordInfo& recordId);

    rtError_t WaitForTask(const uint32_t taskId, const bool isNeedWaitSyncCq = false, int32_t timeout = -1);
    rtError_t WaitTask(const bool isReclaim, const uint32_t taskId, const int32_t timeout = -1);
    virtual rtError_t QueryWaitTask(bool& isWaitFlag, const uint32_t taskId);
    rtError_t GetLastTaskIdFromCqShm(uint32_t& lastTaskId);
    virtual rtError_t GetLastTaskIdFromRtsq(uint32_t& lastTaskId);
    virtual rtError_t JudgeTaskFinish(uint16_t taskPos, bool& isFinished);
    virtual rtError_t JudgeHeadTailPos(rtEventStatus_t* const status, uint16_t eventPos);
    rtError_t GetLastFinishTaskId(const uint32_t taskId, uint32_t& currId, int32_t timeout);
    virtual bool IsWaitFinish(const uint32_t finishedTaskId, const uint32_t submittedTaskId);
    void ReportErrorMessage(const uint32_t errCode, const std::string& errMsg);
    void SetTraceKernelArgs(const TaskInfo* const taskInfo, const uint16_t taskId, TraceArgs& args) const;

    bool IsDebugRegister(void) const { return isDebugRegister_; }

    void SetDebugRegister(bool isDebugRegister) { isDebugRegister_ = isDebugRegister; }

    bool GetOverflowSwtich(void) const { return isOverflowSwitchOn_; }

    void SetOverflowSwitch(bool flag) { isOverflowSwitchOn_ = flag; }

    uint32_t GetStreamTag(void) const { return streamGeOpTag_; }

    void SetStreamTag(const uint32_t geOpTag) { streamGeOpTag_ = geOpTag; }

    bool IsOverflowEnable(void) const { return (isDebugRegister_ || isOverflowSwitchOn_); }

    rtError_t AllocExecutedTimesSvm();
    rtError_t FreeExecutedTimesSvm();
    uint16_t* GetExecutedTimesSvm(void);
    uint64_t GetSqRegVirtualAddr(void) const { return sqRegVirtualAddr_; }
    rtError_t SetSqRegVirtualAddrToDevice(uint64_t sqRegVirtualAddr) const;

    void InsertPendingList(uint32_t hostTaskType, HostTaskBase* base);
    bool IsPendingListEmpty(uint32_t hostTaskType);
    rtError_t ExecPendingList(uint32_t hostTaskType);

    uint16_t GetTaskIdFlipNum() const { return taskIdFlipNum_.Value(); }

    void SetTaskIdFlipNum(uint16_t flipNum) { taskIdFlipNum_.Set(flipNum); }

    void SetNeedFastcqFlag() { needFastcqFlag_ = true; }

    void SetSatMode(const rtFloatOverflowMode_t mode) { satMode_ = mode; }

    rtFloatOverflowMode_t GetSatMode() const { return satMode_; }

    bool IsBindDvppGrp(void) const { return (dvppGrp_ != nullptr); }

    uint32_t GetCurrentTid() const { return tid_; }

    void SetLimitFlag(bool flag) { limitFlag_.Set(flag); }

    bool GetLimitFlag() const { return limitFlag_.Value(); }

    virtual uint32_t GetTaskPosHead() const { return taskPosHead_.Value(); }

    virtual uint32_t GetTaskPosTail() const { return taskPosTail_.Value(); }

    void SetLogicalCqId(uint32_t logicCqId) { logicalCqId_ = logicCqId; }

    uint32_t GetLogicalCqId() const { return logicalCqId_; }

    void DelPosToTaskIdMap(uint16_t pos) const;

    void SetIsSupportASyncRecycle(bool flag) { isSupportASyncRecycle_ = flag; }

    bool GetIsSupportASyncRecycle() const { return isSupportASyncRecycle_; }

    void SaveIsSupportASyncRecycleBeforeModelBind() { isSupportASyncRecycleBeforeModelBind_ = isSupportASyncRecycle_; }

    void RestoreIsSupportASyncRecycleAfterModelUnbind()
    {
        isSupportASyncRecycle_ = isAutoSplitSq_ || isSoftwareSqEnable_ ? false : isSupportASyncRecycleBeforeModelBind_;
    }

    void SetRecycleEndTaskId(uint16_t taskId) { recycleEndTaskId_.Set(taskId); }

    uint16_t GetRecycleEndTaskId() const { return recycleEndTaskId_.Value(); }

    void SetExecuteEndTaskId(uint16_t taskId) { executeEndTaskid_.Set(taskId); }

    uint16_t GetExecuteEndTaskId() const { return executeEndTaskid_.Value(); }

    void SetStreamAsyncRecycleFlag(bool flag) const { isNeedStreamAsyncRecycle_ = flag; }

    bool GetStreamAsyncRecycleFlag() const { return isNeedStreamAsyncRecycle_; }
    bool IsCtrlStream() const { return isCtrlStream_; }

    void SetSqTailPos(uint32_t pos) { sqTailPos_ = pos; }

    uint32_t GetSqTailPos() const { return sqTailPos_; }

    void SetFlowCtrlFlag(void)
    {
        isFlowCtrl = true;
        return;
    }

    void ClearFlowCtrlFlag(void)
    {
        isFlowCtrl = false;
        return;
    }

    bool GetFlowCtrlFlag(void) const { return isFlowCtrl; }

    void SetFailureMode(uint64_t mode)
    {
        while (true) {
            const uint64_t current = failureMode_.Value();
            if (current == ABORT_ON_FAILURE) {
                return;
            }
            if (failureMode_.CompareExchange(current, mode)) {
                return;
            }
        }
    }

    uint64_t GetFailureMode() const { return failureMode_.Value(); }

    bool AbortedStreamToFull() const;

    void SetMode(uint64_t mode) { modeConfig_.Set(mode); }

    uint64_t GetMode() const { return modeConfig_.Value(); }

    void SetIsHasPcieBarFlag(bool pcieBarFlag) { isHasPcieBar_ = pcieBarFlag; }

    void SetIsSubmitTaskFailFlag(bool submitTaskFailFlag) { isSubmitTaskFail_ = submitTaskFailFlag; }

    void SetNeedRecvCqeFlag(bool flag) { isNeedRecvCqe_ = flag; }

    bool GetNeedRecvCqeFlag() const { return isNeedRecvCqe_; }

    void SetLatestConcernedTaskId(const uint16_t taskId) { latestConcernedTaskId.Set(taskId); }

    void AddCqePendingCnt() { cqePendingCnt_.Add(1U); }

    void SubCqePendingCnt() { cqePendingCnt_.Sub(1U); }

    uint32_t GetCqePendingCnt() const { return cqePendingCnt_.Value(); }

    void SetIsForceRecycle(bool flag) { isForceRecycle_ = flag; }

    bool GetIsForceRecycle() const { return isForceRecycle_; }

    uint16_t GetLastRecyclePos() const { return lastRecyclePos_; }

    void SetLastRecyclePos(uint16_t curPos) { lastRecyclePos_ = curPos; }

    void SetNeedSyncFlag(bool flag) { needSync_ = flag; }

    bool GetNeedSyncFlag() const { return needSync_; }
    void SetThreadProcFlag(bool flag) { isRecycleThreadProc_ = flag; }

    uint16_t GetTaskPublicBuffSize() const { return taskPublicBuffSize_; }
    Event* GetLastHalfRecord() const { return lastHalfRecord_; }

    void SetLastHalfRecord(Event* evt) { lastHalfRecord_ = evt; }
    void Destructor();

    std::shared_ptr<Stream> GetSharedPtr()
    {
        if (myself == nullptr) {
            myself.reset(this);
        }
        return myself;
    }

    rtError_t AllocLogicCq(
        const bool isDisableThread, const bool starsFlag, StreamSqCqManage* const stmSqCqManage,
        const uint32_t drvFlag = 0U);
    virtual rtError_t GetTaskIdByPos(const uint16_t recycleHead, uint32_t& taskId);
    rtError_t ModelWaitForTask(const uint32_t taskId, const bool isNeedWaitSyncCq);
    rtError_t StarsWaitForTask(const uint32_t taskId, const bool isNeedWaitSyncCq, int32_t timeout);
    virtual bool IsTaskExcuted(
        const uint32_t executeEndTaskid, const uint32_t taskId, bool* recycleConfirmed = nullptr);
    virtual bool SynchronizeDelayTime(
        const uint16_t finishedId, const uint16_t taskId, bool* recycleConfirmed = nullptr);
    rtError_t SyncWaitPolling(
        const uint32_t taskId, const mmTimespec& beginTime, int32_t timeout, uint32_t mode,
        bool* recycleConfirmed = nullptr);
    rtError_t SynchronizeImpl(
        const uint32_t syncTaskId, const uint16_t concernedTaskId, int32_t timeout = -1,
        uint32_t mode = RT_DEVICE_SCHEDULE_AUTO);
    uint32_t ResolveSyncScheduleMode(uint32_t mode) const;
    virtual rtError_t SynchronizeExecutedTask(
        const uint32_t taskId, const mmTimespec& beginTime, int32_t timeout, uint32_t mode = RT_DEVICE_SCHEDULE_AUTO,
        bool* recycleConfirmed = nullptr);
    rtError_t WaitConcernedTaskRecycled(const uint16_t taskId, const mmTimespec& beginTime, int32_t timeout);
    virtual rtError_t GetFinishedTaskIdBySqHead(uint16_t& sqHead, uint32_t& finishedId);
    void* GetDvppRRTaskAddr(void);
    uint32_t GetMaxTryCount() const;
    bool IsSyncFinished();
    void GetCurrentRunningTaskInfo(uint16_t& taskId, tsTaskType_t& taskType, const char_t*& taskTypeName) const;

    virtual RtSqAllocType GetTsSqAllocType() const { return RtSqAllocType::SQ_ALLOC_TYPE_RT_DEFAULT; }

    virtual rtError_t AddTaskToList(const TaskInfo* const tsk);
    rtError_t TryDelPublicRecordedTask(const uint16_t tailTaskId);
    void UpdateTaskPosHead(const uint32_t sqPos, const uint32_t sqeNum);
    virtual uint32_t StarsGetMaxTryCount() const;

    rtError_t EschedManage(const bool enFlag) const;

    virtual bool IsExistCqe(void) const;
    rtError_t CreateArgRecycleList(uint32_t size);
    void DestroyArgRecycleList(uint32_t size);
    virtual bool AddArgToRecycleList(TaskInfo* const tsk);
    virtual void ProcArgRecycleList(void);
    RecycleArgs* GetNextRecycleArg(void);
    bool IsNeedPostProc(const TaskInfo* const tsk) const;
    bool IsReclaimAsync(const TaskInfo* const tsk) const;
    void AddTaskTag(const uint16_t taskId, const std::string& taskTag);
    void DelTaskTag(const uint16_t taskId);
    const std::string GetTaskTag(const uint16_t taskId);

    virtual rtError_t CreateStreamTaskRes(void);
    void ReleaseStreamTaskRes(void);
    void SetMaxTaskId(const bool isDisableThread);

    uint16_t GetMaxTaskId() const { return maxTaskId_; }

    rtError_t ProcFlipTask(TaskInfo*& tsk, uint16_t flipNum);
    void ReportDestroyFlipTask();
    rtError_t GetStarsVersion();
    void SetCheckTaskId(const uint32_t taskId) { checkTaskId_ = taskId; }

    uint32_t GetCheckTaskId() const { return checkTaskId_; }

    rtError_t GetErrorForAbortOnFailure(rtError_t defaultError);
    virtual rtError_t CheckContextStatus(const bool isBlockDefaultStream = true) const;
    rtError_t CheckContextTaskSend(const TaskInfo* const workTask) const;

    void SetSyncRemainTime(const int32_t timeout) { syncTimeout_ = timeout; }

    int32_t GetSyncRemainTime() const { return syncTimeout_; }

    virtual uint32_t GetCurSqPos() const { return taskPersistentTail_.Value(); }

    void* GetMemContainOverflowAddr() const { return memContainOverflowAddr_; }
    void SetMemContainOverflowAddr(void* addr) { memContainOverflowAddr_ = addr; }
    std::string SyncMdlName() const { return syncMdlName_; }

    int32_t SyncMdlId() const { return syncMdlId_; }

    void SetSyncMdlId(const int32_t syncModelId) { syncMdlId_ = syncModelId; }

    bool IsCapturing(void) const
    {
        return (
            (captureStatus_ == RT_STREAM_CAPTURE_STATUS_ACTIVE) ||
            (captureStatus_ == RT_STREAM_CAPTURE_STATUS_INVALIDATED));
    }

    rtStreamCaptureStatus GetCaptureStatus(void) const { return captureStatus_; }

    void SetCaptureStatus(rtStreamCaptureStatus status) { captureStatus_ = status; }

    void UpdateCaptureStream(const Stream* const captureStream)
    {
        captureStream_ = RtPtrToUnConstPtr<Stream*>(captureStream);
    }

    Stream* GetCaptureStream(void) const { return captureStream_; }

    StreamExtension* GetExtension() const;
    StreamExtension* EnsureExtension() const;
    void ResetExtension();

    virtual uint32_t GetDelayRecycleTaskSqeNum(void) const { return taskPersistentTail_.Value(); }

    uint32_t GetTaskPersistentHeadValue(void) const { return taskPersistentHead_.Value(); }

    uint32_t GetCaptureSqeNum(void) const { return captureSqeNum_; }

    void AddCaptureSqeNum(uint32_t sqeNum) { captureSqeNum_ += sqeNum; }

    void ResetCaptureInfo();
    virtual bool StartModelDebugDotStream(ModelDebugTaskCursor& cursor) const;
    virtual void LogModelDebugDotTask(TaskInfo* task, const ModelDebugTaskCursor& cursor) const;
    static std::string TraceEventToJson(const TraceEvent& record);
    std::string GetTaskTypeForMixKernel(const uint8_t mixType, const std::string& originTaskType) const;
    void FillTaskExtendInfo(const TaskInfo* task, TraceEvent& record) const;
    double CollectTraceEventsForModelStm(
        std::vector<TraceEvent>& recordArray, const uint32_t modelId, const double startTs, const uint32_t flags);
    virtual ModelDebugTaskCursor CreateModelDebugTaskCursor() const;
    virtual TaskInfo* GetNextModelDebugTask(ModelDebugTaskCursor& cursor) const;

    uint32_t GetHwPosByPos(const uint32_t pos) const;
    uint8_t* GetHostSqeAddrByPos(const uint32_t pos) const;
    void* GetDeviceSqeAddrByPos(const uint32_t pos) const;
    uint64_t GetSqIdMemAddrByPos(const uint32_t pos) const;
    LogicSq* GetLogicSqByPos(const uint32_t pos) const;
    // 返回指定源 pos 所在的 LogicSq 及 hwPos，用于一条 stream 被平铺到多个 LogicSq 的场景。
    bool GetHwPosByPos(const uint32_t pos, uint32_t& logicSqId, uint32_t& hwPos) const;
    void SetPosToHwPos(const uint32_t pos, const uint32_t logicSqId, const uint32_t hwPos);
    void ClearPosToHwPos() { posToHwPos_.clear(); }

    uint32_t GetDavinciTaskHead(void) const { return davinciTaskHead_; }

    uint32_t GetDavinciTaskTail(void) const { return davinciTaskTail_; }

    uint32_t GetTaskHead(void) const { return taskHead_; }

    uint32_t GetTaskTail(void) const { return taskTail_; }

    size_t GetDelayRecycleTaskSize(void) const { return delayRecycleTaskid_.size(); }

    const std::vector<uint16_t>& GetDelayRecycleTaskId(void) const { return delayRecycleTaskid_; }

    // 按成功提交顺序记录本捕获流上的 Condition；写入时持有捕获锁，捕获结束后供平铺读取。
    void AddConditionTaskId(const uint16_t taskId) { conditionTaskIds_.push_back(taskId); }

    const std::vector<uint16_t>& GetConditionTaskIds() const { return conditionTaskIds_; }

    bool HasConditionTasks() const { return !conditionTaskIds_.empty(); }

    uint8_t GetGroupId() const;
    void ResetStreamConstruct();
    void FreeOnlineProf() const;
    virtual rtError_t ResClear(uint64_t timeout = 0);
    virtual void StarsShowStmDfxInfo(void);
    void DcShowStmDfxInfo(void);
    void ShowStmDfxInfo(void);
    void StarsStmDfxCheck(uint64_t& beginCnt, uint64_t& endCnt, uint16_t& checkCount);
    void StmDfxCheck(uint64_t& beginCnt, uint64_t& endCnt, uint16_t& checkCount);
    virtual rtError_t DavidUpdatePublicQueue(void) { return RT_ERROR_NONE; }
    virtual bool IsCntNotifyReachThreshold(void) { return false; }
    virtual rtError_t ApplyCntNotifyId(int32_t& newEventId)
    {
        (void)newEventId;
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    virtual rtError_t ApplyCntValue(uint32_t& cntValue)
    {
        (void)cntValue;
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    virtual bool GetSqLocType(void) const { return false; }

    virtual void SetSqMemAttr(bool hostFlag) { (void)hostFlag; }
    virtual rtError_t PrintStmDfxAndCheckDevice(
        uint64_t& beginCnt, uint64_t& endCnt, uint16_t& checkCount, uint32_t tryCount);
    virtual rtError_t StreamTaskClean(void);
    rtError_t ReBuildStreamId();
    void PushbackTilingTblAddr(void* addr) { devTilingTblAddr.push_back(addr); }
    rtError_t ModelTaskUpdate(
        const Stream* desStm, uint32_t desTaskId, void* devCopyMem, uint32_t tilingTabLen, rtMdlTaskUpdateInfo_t* para);
    void FreeStreamId();
    bool GetForceRecycleFlag(bool flag) const;
    rtError_t CheckGroup();
    virtual void StarsShowPublicQueueDfxInfo(void) {}
    // use for david
    rtError_t TaskAbortAndQueryStatus(const uint32_t opType);
    rtError_t StreamAbort();
    rtError_t StreamStop();
    virtual rtError_t StreamRecoverAbort(void) { return RT_ERROR_NONE; }
    TaskInfo* AllocTask(
        TaskInfo* pTask, tsTaskType_t taskType, rtError_t& errorReason, uint32_t sqeNum = 1U,
        UpdateTaskFlag flag = UpdateTaskFlag::NOT_SUPPORT);
    rtError_t LaunchExtTask(tsTaskType_t taskType, const void* params);
    rtError_t TaskReclaim(void);
    TaskInfo* AllocCaptureTask(tsTaskType_t taskType, uint32_t sqeNum, TaskInfo* pTask, rtError_t& errorReason);
    TaskInfo* HandleTaskGroupUpdate(tsTaskType_t taskType, UpdateTaskFlag flag, rtError_t& errorReason);
    void GetTaskEventIdOrNotifyId(TaskInfo* taskInfo, int32_t& eventId, uint32_t& notifyId, uint64_t& devAddr) const;
    rtError_t AllocAutoSplitSqAddr();

    uint64_t GetSqBaseAddr(void) const { return sqAddr_; }

    void SetSqBaseAddr(uint64_t sqAddr) { sqAddr_ = sqAddr; }

    uint32_t GetSqMemOrderType(void) const { return sqMemOrderType_; }

    void SetSqMemOrderType(const uint32_t type) { sqMemOrderType_ = type; }

    void SetSoftWareSqEnable() { isSoftwareSqEnable_ = true; }

    bool IsSoftwareSqEnable(void) const { return isSoftwareSqEnable_; }

    bool IsAutoSplitSq() const { return isAutoSplitSq_; }
    void SetAutoSplitSq(bool enable) { isAutoSplitSq_ = enable; }
    AutoSplitSqContext* GetAutoSplitCtx() const { return autoSplitCtx_; }
    void SetAutoSplitCtx(AutoSplitSqContext* ctx) { autoSplitCtx_ = ctx; }
    bool IsSlaveStream() const { return isSlaveStream_; }
    void SetIsSlaveStream(bool isSlave) { isSlaveStream_ = isSlave; }
    int32_t GetExposedStreamId() const
    {
        return (autoSplitCtx_ != nullptr) ? autoSplitCtx_->exposedStreamId : streamId_;
    }
    uint32_t GetHostSqeCount() const { return (autoSplitCtx_ != nullptr) ? autoSplitCtx_->curStreamSqeCount : 0U; }
    std::vector<Stream*>& GetSlaveStreams() { return autoSplitCtx_->slaveStreams; }
    bool IsTsBind() const { return isTsBind_; }
    void SetIsTsBind(bool isTsBind) { isTsBind_ = isTsBind; }
    void IncHostSqeCount(uint32_t num)
    {
        if (autoSplitCtx_ != nullptr) {
            autoSplitCtx_->curStreamSqeCount += num;
        }
    }

    uint32_t GetSqDepth(void) const { return sqDepth_; }
    uint32_t GetSqDepthByPos(const uint32_t pos) const;

    void SetSqDepth(const uint32_t sqDepth) { sqDepth_ = sqDepth; }

    uint8_t* GetSqeBuffer(void) const { return sqeBuffer_; }

    uint32_t GetSqeBufferSize(void) const { return sqeBufferSize_; }

    void SetSqeBufferSize(uint32_t size) { sqeBufferSize_ = size; }

    void SetSqeBuffer(uint8_t* buffer) { sqeBuffer_ = buffer; }

    void UpdateSqCq(const rtDeviceSqCqInfo_t* const sqCqInfo);
    void ResetSqCq(void);

    rtError_t UpdateTaskGroupStatus(const StreamTaskGroupStatus status);

    StreamTaskGroupStatus GetTaskGroupStatus(void) const { return taskGroupStatus_; }

    bool IsTaskGroupUpdate() const { return (taskGroupStatus_ == StreamTaskGroupStatus::UPDATE); }

    bool IsTaskGrouping(void) const;

    std::mutex& GetHostFuncSubmitMutex() { return hostFuncSubmitMutex_; }

    std::mutex& GetCaptureLock() { return captureLock_; }

    void SetTaskGroupErrCode(const rtError_t errorCode) const;

    void InsertResLimit(const rtDevResLimitType_t type, const uint32_t value);
    void ResetResLimit(void);
    uint32_t GetResValue(const rtDevResLimitType_t type) const;
    bool GetResLimitFlag(const rtDevResLimitType_t type) const;
    rtError_t PackingTaskGroup(const TaskInfo* const task, const uint16_t streamId);
    virtual rtError_t UpdateSnapShotSqe();
    rtError_t UpdateDeviceSqeForSnapshot();
    rtError_t UpdateHostSqeForSnapshot();
    rtError_t SubmitMemCpyAsyncTask(TaskInfo* const updateTask);

    void RecordDevMemAddr(void* devAddr) { recordDevMemAddr_.push_back(devAddr); }

    void SetArgHandle(void* argHandle) { argsHandle_ = argHandle; }

    void ReleaseArgHandle(void* const handle) const;

    void* GetArgHandle() const { return argsHandle_; }

    void SetStreamStatus(StreamStatus status) { streamStatus_ = status; }

    bool IsIdAllocByRuntime() const { return isIdAllocByRuntime_; }

    void SetIdAllocByRuntimeFlag(bool flag) { isIdAllocByRuntime_ = flag; }

    StreamStatus GetStreamStatus() const { return streamStatus_; }
    rtError_t StreamGetTasks(void** tasks, uint32_t* numTasks);
    void GetDelayRecycleTaskIdWithLock(std::vector<uint16_t>& taskIds);
    rtError_t RestoreForSoftwareSq();
    void SetCtrlSQStream() { isCtrlSQStream_ = true; }

    bool IsCtrlSQStream(void) const { return isCtrlSQStream_; }
    void InsertLogicSqId(uint32_t logicSqId);
    void ClearLogicSqId(void);
    std::set<uint32_t> GetLogicSqIds() const;

protected:
    virtual double BuildModelDebugTraceEvent(TaskInfo* task, uint32_t flags, TraceEvent& record) const;
    virtual void LogModelDebugJsonStream(const ModelDebugTaskCursor&) const {}
    void ClearErrorMessage();
    rtError_t GetSynchronizeStatusError();

private:
    friend class Context;
    friend class StreamLaunchManager;
    void SetDestroyTaskRecycledOnTearDownOutput(bool* const output)
    {
        destroyTaskRecycledOnTearDownOutput_ = output;
        if (destroyTaskRecycledOnTearDownOutput_ != nullptr) {
            *destroyTaskRecycledOnTearDownOutput_ = false;
        }
    }

    void ClearDestroyTaskRecycledOnTearDownOutput() { destroyTaskRecycledOnTearDownOutput_ = nullptr; }

    void ConstructTraceEventFromTask(TaskInfo* const task, const uint32_t flags, TraceEvent& record) const;

    // Set after Stop succeeds; clear only after the queue has been recovered.
    std::atomic<bool> isStopped_{false};
    rtInnerObject handle_{};
    // submit create stream task
    rtError_t SubmitCreateStreamTask();
    virtual rtError_t GetSynchronizeError(rtError_t error);
    rtError_t SubmitStreamRecycle(Stream* exeStream, bool isForceRecycle, uint16_t logicCqId, TaskInfo*& task) const;
    void ResetHostResourceForPersistentStream();
    void RecycleModelDelayRecycleTask();
    virtual rtError_t HandleTaskUpdate(TaskInfo* workTask, Model* model, uint8_t* sqeBufferBackup, uint32_t sendSqeNum);
    virtual rtError_t HandleTaskDisable(TaskInfo* workTask, Model* model);
    virtual rtError_t HandleTaskDefault(
        TaskInfo* workTask, Model* model, uint8_t* sqeBufferBackup, uint32_t sendSqeNum);
    rtError_t AllocStreamIdFromDriver();

    // Auto Split 辅助方法
    rtError_t InitAutoSplitBasicParams();
    rtError_t AllocPosToTaskIdMap();
    rtError_t AllocAutoSplitContext();
    rtError_t AllocSqeBufferForAutoSplit();
    rtError_t AllocStreamIdForAutoSplit();
    rtError_t AllocSqCqForAutoSplitWithRetry();
    void WaitAsyncRecycleThreadOnTearDown(const bool starsFlag);
    void RecycleDelayedTasksAfterTearDown(const bool eraseProfiler);
    rtError_t UnsubscribeStreamReportOnTearDown(Runtime* const rt);
    bool ShouldSkipDestroyTaskSubmissionOnTearDown(const bool starsFlag) const;
    rtError_t FinalizeTearDownWithoutDestroyTask(const bool starsFlag);
    void FinalizeHostStateOnExit();
    void DetachOwnerOnExit(Runtime* const rt);
    void ResetHostPointersOnExit();

public:
    bool isDeviceSyncFlag = false;
    uint32_t streamResId{RTS_INVALID_RES_ID};
    bool isModelExcel = false;
    bool isModelComplete = false;
    bool isForceRecycle_ = false;
    std::mutex streamMutex_;            // Guard for stream exclusive.
    std::mutex modelExecuteGroupMutex_; // Guard for an atomic group of model execute tasks.
    std::mutex recycleMutex_;

protected:
    Device* device_;
    int32_t streamId_;
    uint32_t sqId_;
    uint32_t cqId_;
    uint32_t priority_;
    uint32_t flags_;
    uint32_t errCode_;
    uint32_t drvErr_;
    DvppGrp* dvppGrp_;
    Atomic<void*> dvppRRTaskAddr_{nullptr};
    uint32_t* taskPublicBuff_{nullptr};
    uint16_t taskPublicBuffSize_{0};
    uint64_t sqRegVirtualAddr_{0ULL}; // virtual address of stars_simple_sq0_4k head, get from DRV by sq_id
    uint32_t finishTaskId_{MAX_UINT32_NUM};
    bool isNeedRecvCqe_{false};
    Atomic<uint32_t> cqePendingCnt_{0U};
    Event* lastHalfRecord_{nullptr};
    std::mutex publicTaskMutex_;
    Model* model_{nullptr};
    std::vector<std::pair<uint32_t, std::string>> errorMsg_;
    Atomic<uint32_t> taskPersistentHead_;
    Atomic<uint32_t> taskPersistentTail_;
    uint16_t taskPersistentBuff_[STREAM_TASK_BUFF_SIZE] = {0};
    std::vector<uint16_t> delayRecycleTaskid_; // save delay recycle task id, thread unsafe
    std::mutex posToTaskIdMapLock_;
    uint16_t* posToTaskIdMap_{nullptr};
    uint32_t posToTaskIdMapSize_{0U};

private:
    uint32_t poolId_;
    void* l2BaseVaddr_;
    bool needSubmitTask_;

    bool fusioning_;
    std::string name_;
    SpinLock labelLock_;
    uint32_t lastTaskId_;
    uint32_t checkTaskId_{MAX_UINT32_NUM};
    std::mutex persistentTaskMutex_;
    std::vector<uint16_t> persistentTaskid_;
    // 仅保存实际归属本 Stream 的 Condition taskId，不包含 GOTO、JumpBack 和 PH。
    std::vector<uint16_t> conditionTaskIds_;
    class EngineStreamObserver;
    std::vector<void*> switchNArg_;
    void* onProfDeviceAddr_;
    void* onProfHostRtAddr_;
    void* onProfHostTsAddr_;
    uint32_t taskHead_;
    uint32_t taskTail_;
    Atomic<uint32_t> countingNum_;
    uint32_t davinciTaskHead_;
    uint32_t davinciTaskTail_;
    uint32_t* davinciTaskList_{nullptr};
    uint16_t davinciTaskListSize_{0};
    std::mutex davinciTaskMutex_;

    Atomic<uint32_t> countingPersistentNum_;
    Atomic<bool> bindFlag_;
    Atomic<StreamSubscribeFlag> subscribeFlag_{StreamSubscribeFlag::SUBSCRIBE_NONE};
    Atomic<uint32_t> countingActiveNum_;
    // save not report track task for bind stream, clean when stream destroy or reported
    std::list<uint16_t> cacheTrackTaskid_;
    uint32_t lastEventId_{MAX_UINT32_NUM};
    std::vector<uint32_t> waitTaskList_;

    std::mutex timelineMutex_;
    std::timed_mutex streamSyncMutex_;
    std::mutex hostFuncSubmitMutex_;
    std::mutex hostTaskMutex_;
    std::set<uint32_t> timelineOffset_;
    uint64_t* timelineAddr_{nullptr};
    uint64_t timelineBase_{0};
    bool isDebugRegister_;
    bool isOverflowSwitchOn_;
    std::mutex errorMsgLock_;
    uint32_t earlyRecycleTaskHead_;
    uint16_t* executedTimesSvm_; // Initialized to 0xFFFF, increased before every ActiveStream and ModelExecute
    bool isPoolMemForExecutedTimesSvm_{false}; // Address is the device SQ execution counter base plus the sqId_ offset.
    bool isIdAllocByRuntime_{false};
    std::map<uint32_t, std::list<HostTaskBase*>> hostTaskPendingList_;
    Atomic<uint16_t> taskIdFlipNum_;
    bool needFastcqFlag_;
    Atomic<bool> recycleFlag_;
    uint32_t tid_;
    Atomic<bool> limitFlag_;
    uint32_t logicalCqId_{MAX_UINT32_NUM};
    RtStarsRecordQueue wrRecordQueue_{};
    std::mutex eventTaskListLock_;
    std::set<TaskInfo*> eventTaskList;
    std::mutex dvppRRTaskAddrLock_;
    bool streamStopSyncFlag_{true};
    bool streamFastSync_{false};
    uint32_t streamGeOpTag_;
    bool isSupportASyncRecycle_{false};
    bool isSupportASyncRecycleBeforeModelBind_{false};
    static __THREAD_LOCAL__ bool isNeedStreamAsyncRecycle_;
    bool isFlowCtrl{false};             // Indicating has flow ctrl in this stream
    Atomic<uint32_t> taskPosHead_;      // only for stars
    Atomic<uint32_t> taskPosTail_;      // only for stars
    Atomic<uint64_t> modeConfig_{0ULL}; // 遇错即停开关
    std::mutex taskIdToTaskTagMapMutex_;
    std::unordered_map<uint16_t, std::string> taskIdToTaskTagMap_;
    bool needSync_{false};
    uint16_t lastRecyclePos_{0xFFFFU};
    uint16_t maxTaskId_{MAX_UINT16_NUM};
    std::string syncMdlName_;
    int32_t syncMdlId_{-1};
    bool isBeingAborted_{false};
    Stream* captureStream_{nullptr};
    uint32_t captureSqeNum_{0U};
    rtStreamCaptureStatus captureStatus_{
        RT_STREAM_CAPTURE_STATUS_NONE}; // only for single-operator stream, not capture stream
    std::mutex captureLock_;            // used to mutually exclusive alloc task between begin/end capture
    mutable std::mutex extensionLock_;
    mutable std::unique_ptr<StreamExtension> extension_;
    StreamTaskGroupStatus taskGroupStatus_{StreamTaskGroupStatus::NONE};

    // Null means the default mode with no active non-blocking section.
    Atomic<StreamLaunchManager*> launchManager_{nullptr};
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> posToHwPos_; // pos -> (logicSqId, hwPos)
    Atomic<uint16_t> recycleEndTaskId_{MAX_UINT16_NUM};
    Atomic<uint16_t> executeEndTaskid_{MAX_UINT16_NUM};
    Context* context_{nullptr};
    rtFloatOverflowMode_t satMode_{RT_OVERFLOW_MODE_SATURATION};
    std::array<uint32_t, RT_DEV_RES_TYPE_MAX> resLimitArray_{}; // resource limit for stream
    std::array<bool, RT_DEV_RES_TYPE_MAX> resLimitFlag_{};
    uint64_t sqAddr_{0ULL};                                     /* max size is 2M */
    uint32_t sqMemOrderType_{SQ_ADDR_MEM_ORDER_TYPE_MAX};
    bool isSoftwareSqEnable_{false};
    uint32_t sqDepth_;
    uint8_t* sqeBuffer_{nullptr};
    uint32_t sqeBufferSize_{0U};
    uint64_t sqIdMemAddr_{0UL};
    void* argsHandle_{nullptr};
    StreamStatus streamStatus_{StreamStatus::NORMAL};
    bool isCtrlSQStream_{false};
    bool isAutoSplitSq_{false}; // 是否为自动切分SQ模式
    bool* destroyTaskRecycledOnTearDownOutput_{nullptr};
    bool isSlaveStream_{false}; // 是否为slave stream
    CCStreamResManage* ccStreamResource_{nullptr};

    mutable std::mutex logicSqIdLock_; // 维护logic sq id列表
    std::set<uint32_t> logicSqIds_; // aclgraph场景，记录stream都被分配到了哪些logic sq，用于回收线程遍历收cqe
public:
    TaskResManage* taskResMang_{nullptr};
    bool isHasPcieBar_{false};
    Atomic<uint32_t> pendingNum_;
    bool isSubmitTaskFail_{false};
    RecycleArgs** argRecycleList_;
    uint16_t argRecycleListSize_{0U};
    uint16_t argRecycleListHead_;
    uint16_t argRecycleListTail_;
    std::mutex argRecycleListMutex_;
    std::vector<void*> devTilingTblAddr;
    void* memContainOverflowAddr_{nullptr};
    bool isRecycleThreadProc_{false};
    struct sq_switch_stream_info* streamSwitchInfo_{nullptr};

protected:
    void ReleaseStreamArgRes();
    StarsArgManager* argManage_{nullptr};
    bool isHasArgPool_{false};
    bool isCtrlStream_;
    uint32_t sqTailPos_;
    uint32_t sqHeadPos_;
    Atomic<uint64_t> failureMode_; // 遇错即停状态
    std::shared_ptr<Stream> myself = nullptr;
    bool isTsBind_{false};
    AutoSplitSqContext* autoSplitCtx_{nullptr}; // 自动切分上下文
public:
    uint32_t fftsMemAllocCnt;
    uint32_t fftsMemFreeCnt;
    uint16_t hcclIndex_;
    int32_t syncTimeout_ = -1; // -1 no timeout default
    rtError_t abortStatus_;
    std::list<Label*> labels_;
    std::vector<void*> recordDevMemAddr_;
    Atomic<uint16_t> latestConcernedTaskId{MAX_UINT16_NUM};
};

inline void DeleteStream(Stream*& stm)
{
    if (stm != nullptr) {
        stm->Destructor();
        stm = nullptr;
    }
}

} // namespace runtime
} // namespace cce

#endif // __CCE_RUNTIME_STREAM_HPP__
