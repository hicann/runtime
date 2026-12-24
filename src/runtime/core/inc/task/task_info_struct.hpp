/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef CCE_RUNTIME_TASK_INFO_STRUCT_HPP
#define CCE_RUNTIME_TASK_INFO_STRUCT_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <vector>

#include "args/args_inner.h"
#include "dev.h"
#include "task_info_base.hpp"
#include "runtime/mem.h"
#include "rt_inner_model.h"

#define THREAD_FOR_PRE_LOAD (30U)

namespace cce {
namespace runtime {

struct SyncRecordInfo {
    uint32_t taskPos;
    uint32_t taskSn;
    uint16_t taskFlipNum;
};

class Notify;
class CountNotify;
class CntNotifyRes;
class Event;
struct EventResource;
class IpcEvent;
class Program;
class Model;
class Driver;
class ArgLoader;
class CondHandle;
class Kernel;
typedef struct tagTaskInfoStru TaskInfo;

struct MemcpyCaptureInfo {
    // The public task type can be memset even when its captured fragments are DMA copies.
    rtTaskType type = RT_TASK_MEMCPY;
    union {
        rtMemcpyTaskParams originalParams;
        rtMemsetTaskParams originalMemsetParams;
    };
    rtPtrAttributes_t originalDstAttributes;
    std::vector<TaskInfo*> splitTasks;
    rtPtrAttributes_t originalSrcAttributes;
    uint64_t singleMaxSize;
    bool capturedUb = false;
    std::shared_ptr<void> pendingMemsetSource;
};

struct MemsetCaptureArgs {
    rtMemsetTaskParams originalParams;
    rtPtrAttributes_t originalDstAttributes;
    TaskInfo* firstTask;
};

struct MemcpyCaptureArgs {
    rtMemcpyTaskParams originalParams;
    TaskInfo* firstTask;
    uint64_t singleMaxSize;
    MemsetCaptureArgs* memsetArgs = nullptr;
};

struct KernelTaskUpdateInfo {
    Kernel* kernel;
    TaskCfg taskCfg;
    rtKernelArgsType argsType;
    union { // mirrors the rtKernelTaskParams ABI union; only the member matching argsType is valid
        // RT_KERNEL_ARGS_ARRAY: deep-copied array, base of the single [ptr array][param bytes] block
        void** argsArray;
        struct {
            void* hostArgs; // RT_KERNEL_ARGS_HOST_BUFFER: deep copy
            size_t hostArgsSize;
            rtPlaceHolderInfo_t* placeHolderArray;
            size_t placeHolderNum;
        } hostBuffer;
        struct {
            void* deviceArgs; // RT_KERNEL_ARGS_DEVICE_BUFFER: user pointer, zero copy
            size_t deviceArgsSize;
        } deviceBuffer;
    };
    uint32_t numBlocks;
    // echoed by Get: the original func from launch/Set, or the kernel handle when no raw func
    const void* launchFunc;
};

// SIMT counterpart of KernelTaskUpdateInfo; no deviceBuffer, args always go through a host copy
struct SimtKernelTaskUpdateInfo {
    Kernel* kernel;
    TaskCfg taskCfg;
    rtKernelArgsType argsType; // RT_KERNEL_ARGS_ARRAY or RT_KERNEL_ARGS_HOST_BUFFER
    union {
        // RT_KERNEL_ARGS_ARRAY: deep-copied array, base of the [ptr array][user params] block (header added at load)
        void** argsArray;
        struct {
            void* hostArgs; // RT_KERNEL_ARGS_HOST_BUFFER: deep-copied user params (header added at load)
            size_t hostArgsSize;
            rtPlaceHolderInfo_t* placeHolderArray; // deep-copied, user-region offsets
            size_t placeHolderNum;
        } hostBuffer;
    };
    uint32_t numBlocks; // scheduling count capped at UINT16_MAX; gridDim retains the logical dimensions
    rtDim3 gridDim;
    rtDim3 blockDim;
    size_t dynUbufSize;
    const void* launchFunc; // same semantics as KernelTaskUpdateInfo::launchFunc
};

struct KernelLoadedParams {
    rtPlaceHolderInfo_t* placeHolderArray;
    size_t placeHolderNum;
};

struct EventRecordTaskUpdateInfo {
    Event* event;
    uint32_t eventFlag;
    uint32_t recordFlag;
};

struct EventWaitTaskUpdateInfo {
    Event* event;
    uint32_t eventFlag;
    uint32_t waitFlag;
};

struct TaskUpdateParams {
    uint8_t isValid;
    uint8_t rsv1[3];
    rtTaskType type;
    union {
        uint8_t rsv2[64];
        KernelTaskUpdateInfo kernelUpdateParams;
        SimtKernelTaskUpdateInfo simtKernelUpdateParams;
        EventRecordTaskUpdateInfo eventRecordUpdateParams;
        EventWaitTaskUpdateInfo eventWaitUpdateParams;
        rtMemcpyTaskParams memcpyUpdateParams;
        rtMemsetTaskParams memsetUpdateParams;
        rtValueWriteTaskParams valueWriteUpdateParams;
        rtValueWaitTaskParams valueWaitUpdateParams;
        rtHostTaskParams hostUpdateParams;
    } u;
};

struct EventRecordUpdateInfo {
    Event* event;
    uint64_t expectCqeNo;
};

struct EventWaitUpdateInfo {
    Event* event;
};

struct MemcpyTaskUpdateInfo {
    void* src;
    void* dst;
    uint64_t count;
    struct DMA_ADDR dmaAddr;
    std::optional<uint32_t> copyType;
    std::shared_ptr<void> memsetSource;
};

struct KernelTaskUpdateItemInfo {
    Kernel* kernel;
    void* args;
    void* argHandle; // 动态更新时新加载的参数资源句柄，转交前通过 ReleaseArgHandle 释放 TaskInfo 的旧参数资源。
    void* descBuf; // 动态更新时独立申请的 MIX context 设备内存，转交前按旧 mixOpt 释放 TaskInfo 的旧 context。
    void* descAlignBuf;
    uint32_t argsSize;
    TaskCfg taskCfg;
    uint32_t dynamicShareMemSize;
    uint32_t simtDcuSmSize;
    uint32_t numBlocks;
    uint8_t isSimt;
    rtDim3 gridDim;
    rtDim3 blockDim;
};

struct HostFuncTaskUpdateInfo {
    rtHostTaskParams params;
};

enum class TaskEnabledUpdate : uint8_t { DISABLE = 0U, ENABLE = 1U, NONE = 0xFFU };

struct TaskUpdateItem {
    uint32_t launchNo;
    TaskEnabledUpdate enabledUpdate{TaskEnabledUpdate::NONE}; // NONE: no state change in this item.
    bool hasParams{false};               // Whether this task has parameter updates for this model execution.
    std::shared_ptr<void> hostSqeBuffer; // H2D source of this launch, kept alive until Pop.
    MemcpyTaskUpdateInfo memcpyInfo;
    union {
        KernelTaskUpdateItemInfo kernelInfo;
        EventRecordUpdateInfo eventRecordInfo;
        EventWaitUpdateInfo eventWaitInfo;
        HostFuncTaskUpdateInfo hostInfo;
        rtMemsetTaskParams memsetParams;
    } u;
};

struct TaskUpdateInfo {
    TaskUpdateParams latestParams;        // 必须用graph里面的update锁
    KernelLoadedParams loadedParams{};    // relocation metadata refreshed at capture launch or RIUpdate
    bool latestEnabled{true};             // Latest requested state, applied on the next model update.
    std::shared_ptr<void> latestValidSqe; // Normal execution SQEs; Disable never overwrites this buffer.
    std::mutex updateMutex;               // 保护 updateQueue 和 latestValidSqe，与回收线程互斥
    std::queue<TaskUpdateItem> updateQueue;
};

struct CmoAddrTaskInfo {
    void* src;
    void* cmoAddrInfo;
    uint32_t lenInner;
    uint16_t numOuter;
    uint16_t numInner;
    uint32_t strideOuter;
    uint32_t strideInner;
    uint8_t cmoOpCode;
};

struct ReduceAsyncV2TaskInfo {
    void* src;
    void* destPtr;
    void* overflowAddr;
    std::vector<std::shared_ptr<void>>* guardMemVec;
    uint64_t size;
    uint32_t copyType;
    uint32_t copyKind;
    uint64_t overflowAddrOffset;
    uint8_t copyDataType;
};

struct EventRecordTaskInfo {
    Event* event;
    uint64_t timelineBase;   // valid when flag bit 0 set, otherwise set to MAX.
    uint64_t timestamp;
    uint32_t timelineOffset; // offset of timeline
    int32_t eventid;
    int32_t timeout;         // for stream sync timeout
    uint16_t waitCqId;
    bool isNotifyRecord;
    bool waitCqflag;
};

struct EventResetTaskInfo {
    Event* event;
    int32_t eventid;
    bool isNotify;
};

struct RemoteEventWaitTaskInfo {
    Event* event;
    uint64_t srcMailboxPa;
    uint64_t srcDoorbellPa;
    uint64_t dstDoorbellPa;
    int32_t eventId;
    int32_t srcDevId;
    int32_t dstDevId;
    uint8_t channelType;
};

struct EventWaitTaskInfo {
    Event* event;
    int32_t eventId;
    uint32_t timeout;      // used only for 51 pg1
    uint8_t eventWaitFlag; // 0: event wait(default), 1: notify wait
};

struct DavidEventRecordTaskInfo {
    Event* event;
    uint64_t timestamp;
    int32_t eventId;
    int32_t timeout; // for stream sync timeout
    uint32_t isCountNotify;
    uint32_t countValue;
    uint8_t isSyncRecordTask;
};

struct DavidEventResetTaskInfo {
    Event* event;
    int32_t eventId;
    uint32_t isCountNotify;
    CntNotifyRes* cntRes; // 任务持有的计数通知资源引用，任务收尾时归还
};

struct DavidEventWaitTaskInfo {
    Event* event;
    int32_t eventId;
    uint32_t timeout;
    uint32_t isCountNotify;
    uint32_t countValue;
    CntNotifyRes* cntRes; // 任务持有的计数通知资源引用，任务收尾时归还
};

struct MaintenanceTaskInfo {
    MtType mtType;
    uint32_t mtId;
    uint32_t mtIdType;
    uint16_t waitCqId;
    bool flag; // take effect when goal(MtType) is recycle task
};

struct CreateStreamTaskInfo {
    uint32_t streamAttr;
};

struct CreateL2AddrTaskInfo {
    uint64_t ptePA;
};

struct KernelFusionTaskInfo {
    FusionFlag flag;
};

struct ProfilingEnableTaskInfo {
    uint8_t eventMuxConfig[M_PROF_EVEID_NUM];
    uint64_t pid;
    uint64_t startCycle;
    uint64_t stopCycle;
    uint8_t userDefinedEnable;
    uint8_t isRtsProfEn : 1;
    uint8_t isTaskBasedProfEn : 1;
    uint8_t isProfLogEn : 1;
    uint8_t isHwtsLogEn : 1;
    uint8_t reserved : 4; // reserved 4 bits
};

struct ProfilingDisableTaskInfo {
    uint64_t pid;
    uint8_t isRtsProfEn;
    uint8_t isTaskBasedProfEn;
    uint8_t isProfLogEn;
    uint8_t isHwtsLogEn;
};

struct OnlineProfEnableTaskInfo {
    uint64_t onlineProfAddr;
};

struct OnlineProfDisableTaskInfo {
    uint64_t onlineProfAddr;
};

struct AdcProfTaskInfo {
    uint64_t addr;
    uint32_t length;
};

struct ModelMaintainceTaskInfo {
    Stream* opStream;
    Model* model;
    uint64_t execTimesSvmOffset;
    MmtType type;
    uint32_t streamType;
    uint32_t firstTaskId;
    uint8_t enableCqe : 1;
    uint8_t reserved : 7;
};

struct ModelExecuteTaskInfo {
    Model* model;
    uint32_t modelId;
    uint32_t firstTaskId;
    uint32_t errorTaskId;
    uint32_t errorStreamId;
};

// DebugUnRegisterForStreamTask
struct DebugUnRegForStreamTaskInfo {
    uint32_t streamId;
};

// AddEndGraphTask
struct ModelEndGraphTaskInfo {
    uint64_t argptr;
    uint64_t endGraphNamePtr;
    uint32_t modelId;
    uint32_t executorFlag;
    uint8_t datadumpFlag;
};

// AddModelExitTask
struct ModelExitTaskInfo {
    uint32_t modelId;
    uint32_t streamId;
};

// ModelToAicpuTask
struct ModelToAicpuTaskInfo {
    uint64_t modelArgPtr;
    uint32_t modelId;
    uint32_t cmdType;
    uint32_t executorFlag;
};

// ActiveAicpuStreamTask
struct ActiveAicpuStreamTaskInfo {
    uint64_t args;
    uint64_t funcName;
    uint32_t kernelType;
    uint32_t argsSize;
};

// CallbackLaunchTask
struct CallbackLaunchTaskInfo {
    TaskInfo* waitTask;        // Capture-only, non-owning; the model owns these tasks.
    TaskInfo* resetTask;       // V100 event reset; David notify wait clears the event itself.
    void* fnData;
    rtCallback_t callBackFunc; // 定义在kernel.h中
    int32_t eventId;
    bool isBlock;
};

// StreamLabelGotoTask
struct StreamLabelGotoTaskInfo {
    uint16_t labelId;
};

// FftsPlusTask
struct FftsPlusTaskInfo {
    void* descBuf; // device memory
    void* descAlignBuf;
    void* argHandle;
    std::vector<rtFftsPlusTaskErrInfo_t>* errInfo;
    rtFftsPlusSqe_t fftsSqe; // 在rt_stars_define.h中定义
    uint64_t descBufLen;
    uint64_t loadDumpInfo;
    uint64_t unloadDumpInfo;
    uint32_t loadDumpInfoLen;
    uint32_t unloadDumpInfoLen;
    uint32_t argsHandleInfoNum;
    std::vector<void*>* argsHandleInfoPtr;
    uint8_t kernelFlag;
    rtArgsSizeInfo_t inputArgsSize;
};

// NpuGetFloatStatusTask
struct NpuGetFloatStatusTaskInfo {
    void* outputAddrPtr; // the second rank pointer to output data
    uint64_t outputSize;
    uint32_t checkMode;
    bool debugFlag;
};

// NpuClearFloatStatusTask
struct NpuClearFloatStatusTaskInfo {
    uint32_t checkMode;
    bool debugFlag;
};

// OverflowSwitchSetTask
struct OverflowSwitchSetTaskInfo {
    Stream* targetStm;
    bool switchFlag;
};

// StreamTagSetTask
struct StreamTagSetTaskInfo {
    Stream* targetStm;
    uint32_t geOpTag;
};

// RingBufferMaintainTask
struct RingBufferMaintainTaskInfo {
    void* deviceRingBufferAddr;
    uint32_t bufferLen;
    bool deleteFlag;
};

// WriteValueTask
struct WriteValueTaskInfo {
    uint8_t value[WRITE_VALUE_SIZE_MAX_LEN];
    uint64_t addr;
    WriteValueSize awSize;
    TaskWrCqeFlag cqeFlag;
    uint32_t ptrFlag;
    uint64_t sqeAddr;
    uint64_t recvCqeNo;    // used for external event
    uint64_t expectCqeCnt; // used for external event
    Event* event;          // used for external event，other scene is null
};

// CmoTask
struct CmoTaskInfo {
    rtCmoTaskInfo_t cmoSqeInfo; // rt_stars_define.h
    uint16_t cmoid;
};

// BarrierTask
struct BarrierTaskInfo {
    rtBarrierTaskMsg_t barrierMsg;
};

// SetStreamModeTask
struct SetStreamModeTaskInfo {
    uint64_t mode;
};

struct SingleBitNotifyRecordInfo {
    bool isIpc;
    bool isPcie;
    bool isSdma;
    bool lastIsPcie;
    bool lastIsSdma;
    bool isPod;
    uint32_t lastLocalId;
    uint64_t lastBaseAddr;
    bool isNotifyReset;
};

struct NotifyRecordTaskInfo {
    uint64_t timestamp;
    uint32_t notifyId;
    uint32_t deviceId;
    uint32_t phyId;
    union {
        SingleBitNotifyRecordInfo singleBitNtfyInfo;
        rtCntNtyRecordInfo_t countNtfyInfo;
    } uInfo;
    union {
        Notify* notify;
        CountNotify* countNotify;
    } uPtr;
    bool isCountNotify;
};

struct CountNotifyWaitInfo {
    rtCntNotifyWaitMode_t mode;
    uint32_t value;
    bool isClear;
};

struct NotifyWaitTaskInfo {
    union {
        Notify* notify;
        CountNotify* countNotify;
    } u;
    uint64_t timestamp;
    uint32_t notifyId;
    uint32_t timeout;
    bool isCountNotify;
    CountNotifyWaitInfo cntNtfyInfo;
};

struct EndGraphNotifyWaitTaskInfo {
    Notify* notify;
    Model* endGraphModel;
    uint64_t timestamp;
    uint32_t notifyId;
    uint32_t timeout;
    std::vector<EventResource>* externalEventsRes;
    uint32_t launchNo;
    uint64_t expectTotalRecvCqeCnt;
    std::set<TaskInfo*>* updateTask;
    bool isSoftwareSqCaptureModel;
    bool isCurExecuteNeedCqe;
};

struct LabelSetTaskInfo {
    void* devDstAddr;
    uint16_t labelId;
};

struct LabelSwitchTaskInfo {
    uint64_t pptr;
    uint32_t condition;
    uint32_t value;
    uint16_t trueLabelId;
};

struct LabelGotoTaskInfo {
    uint16_t labelId;
};

struct ProfilerTraceTaskInfo {
    uint64_t profilerTraceId;
    uint8_t notify;
};

struct ProfilerTraceExTaskInfo {
    uint64_t profilerTraceId;
    uint64_t modelId;
    uint16_t tagId;
};

struct FusionDumpAddrSetTaskInfo {
    uint64_t addr;
    uint64_t combAddr;
    uint32_t dumpSize;
    uint32_t modelId;
    uint8_t flag;
};

struct DataDumpLoadInfoTaskInfo {
    uint64_t dumpInfo;
    uint32_t length;
    uint16_t kernelType;
};

struct AicpuInfoLoadTaskInfo {
    uint64_t aicpuInfo;
    uint32_t length;
};

struct DebugRegisterTaskInfo {
    uint64_t addr;
    uint32_t modelId;
    uint32_t flag;
};

struct DebugUnRegisterTaskInfo {
    uint32_t modelId;
};

struct TimeoutSetTaskInfo {
    uint32_t opWaitTimeout;
    uint32_t opExecuteTimeout;
    bool opWaitTimeoutEn;
    bool opExecuteTimeoutEn;
};

struct GetDevMsgTaskInfo {
    void* devMem;
    uint64_t offset;
    uint32_t msgBufferLen;
    rtGetDevMsgType_t msgType;
};

struct DebugRegisterForStreamTaskInfo {
    uint64_t addr;
    uint32_t streamId;
    uint32_t flag;
};

struct FlipTaskInfo {
    uint16_t flipNumReport;
    uint16_t subType; // 0：使用当前流的streamId上报, 1：使用task中携带的streamId上报
    uint32_t streamId;
};

// Add place holder sq lock/unlock task info.
struct SqLockUnlockTaskInfo {
    uint8_t sqLock;
    uint8_t sqUnlock;
};

struct UpdateAddressTaskInfo {
    uint64_t devAddr;
    uint64_t len;
};

struct MdlUpdateTaskInfo {
    uint16_t desStreamId;
    uint16_t exeStreamId;
    uint32_t destaskId;
    void* prgHandle;
    uint64_t descBufOffset;
    uint64_t fftsPlusSqeOffset;
    uint64_t tilingKeyOffset;
    uint64_t blockDimOffset;
    uint64_t tilingTabOffset;
    void* tilingTabAddr;
    uint32_t tilingTabLen;
    void* fftsPlusTaskDescBuf;
    void* blockDimAddr;
    void* tilingKeyAddr;
};

struct MemWriteValueTaskInfo {
    Event* event;
    uint64_t devAddr;
    uint64_t value;
    uint16_t curIndex;
    uint16_t awSize;
    // 当前任务持有的Software Event ID
    int32_t ownedEventId;
    uint64_t timestamp;
    uint8_t hasTimestamp;
};

struct SqeUpdateTaskInfo {
    uint64_t funcPtr;
    uint64_t funcDesc;
    uint64_t literalSrcAddr;
    uint32_t literalSize;
    uint16_t blockDim;
    uint16_t desStreamId;
    uint16_t desTaskId;
    uint8_t schemMode;
    void* updateArgHandle;
};

struct CaptureTaskRef {
    // 捕获阶段记录逻辑任务坐标；LogicSq 构造完成后再解析为 sqId + hwPos。
    uint32_t streamId;
    uint32_t taskId;
};

struct CaptureTransferTargetParam {
    // 低位为目标 RTSQ ID，高位为目标 hwPos，可直接作为 GotoR 的源操作数。
    uint64_t gotoValue;
    // 目标 LogicSq 的执行次数计数地址，跨 RTSQ 激活时使用。
    uint64_t executedTimesSvm;
};

struct CaptureConditionTaskInfo {
    // === 全局属性 ===
    CondHandle* condHandle;        // 条件操作 Handle（type/size/devAddr 均可从中获取）
    rtModel_t* modelRIArray;
    CaptureTaskRef* branchTargets; // 各分支平铺后入口，数组内存由 condition TaskInfo 持有
    CaptureTaskRef defaultTarget;  // 条件不命中时的 PH 任务
    uint32_t branchTargetCount;    // 与 CondHandle 子模型顺序一致

    // 捕获顺序的控制任务引用：GOTO/JumpBack 在前、PH 在最后，不包含 Condition 自身。
    // 仅保存逻辑身份；引用数组由 Condition 持有，控制任务仍由各自源 Stream 管理和回收。
    CaptureTaskRef* controlTaskRefs;
    uint32_t controlTaskCount;

    // 非解耦组合 SQE 的 NotifyWait 和 WHILE 回跳指令。
    uint32_t notifyId;
    uint32_t notifyTimeout;
    void* jumpBackBaseFuncCallSvmMem;
    void* jumpBackFuncCallSvmMem;
    uint64_t jumpBackFunCallMemSize;

    // === 单 SQE Condition：条件判断 FunctionCall ===
    void* funcCallSvmMem;     // FunctionCall 指令设备内存地址（已对齐）
    void* baseFuncCallSvmMem; // 设备内存分配基地址（用于 free）
    void* baseFuncCallDevMem; // 设备内存分配基地址，存储条件算子各个入参，如sqlist、sqcountlist、sqsvmlist
    void* funcCallHostMem;            // FunctionCall 指令主机内存地址
    uint64_t funCallMemSize;          // FunctionCall 指令大小
    void* dfxPtr;                     // dfx 数据起始地址
    void* headSqArrPtrArrSvmMem;      // 每个模型 sq list 首地址的指针数组设备内存
    void* headSqArrDataSvmMem;        // 所有模型 sq id 数据设备内存
    uint32_t headSqArrDataSvmMemSize; // sq id 数据大小
    void* modelSqCountArrSvmMem;      // 每个模型的 sq 数量数组设备内存
    void* streamSvmPtrArrSvmMem;      // 每个模型 svm list 首地址的指针数组设备内存
    void* streamSvmDataSvmMem;        // 所有模型 svm 数据设备内存
    uint32_t streamSvmDataSvmMemSize; // svm 数据大小
    void* transferTargetsSvmMem;      // 分支入口和 PH 的 CaptureTransferTargetParam 设备数组
    uint32_t transferTargetsSvmMemSize;
};

struct CaptureConditionControlTaskInfo {
    CondHandle* condHandle;
    CaptureTaskRef trueTarget;  // GOTO 目标，或 WHILE 条件为真时回跳目标
    CaptureTaskRef falseTarget; // 仅 WHILE 使用，条件为假时跳转到 PH
    void* funcCallSvmMem;       // 对齐后的设备 FunctionCall 地址，SQE 始终引用该地址
    void* baseFuncCallSvmMem;   // 原始申请地址，用于释放
    uint64_t funCallMemSize;
    uint32_t branchIndex;       // 捕获阶段保留 GOTO 所属分支下标
};

struct ModelSerialSchedTaskInfo {
    uint32_t modelId;
    uint32_t modelPriority;
    uint32_t notifyId;
    uint32_t sqId;
    uint32_t pid;
    uint32_t groupId;
    uint32_t exeSqId;
    uint32_t modelSchedMode;
};

struct SqExecTimesAddrTaskInfo {
    uint64_t execTimesAddr;
    uint8_t freeFlag;
};

} // namespace runtime
} // namespace cce
#endif // CCE_RUNTIME_TASK_INFO_STRUCT_HPP
