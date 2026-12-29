/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef CCE_RUNTIME_TASK_INFO_STRUCT_COND_HPP
#define CCE_RUNTIME_TASK_INFO_STRUCT_COND_HPP

#include "task_info_base.hpp"
#include "event_resource.hpp"

#define THREAD_FOR_PRE_LOAD (30U)

namespace cce {
namespace runtime {
class Event;
// StreamLabelSwitchByIndexTask
struct StmLabelSwitchByIdxTaskInfo {
    void* indexPtr;
    void* labelInfoPtr;
    void* funcCallSvmMem;
    void* dfxPtr;
    void* baseFuncCallSvmMem;
    uint64_t phyIndexPtr;
    uint64_t phyLabelInfoPtr;
    uint32_t max;
    uint32_t funCallMemSize;
};

struct StreamSwitchTaskInfo {
    Stream* trueStream;
    void* funcCallSvmMem;
    void* baseFuncCallSvmMem;
    void* dfxPtr;
    uint64_t ptr;
    uint64_t phyPtr;             // ptr_ physic addr
    uint64_t funCallMemSize;
    int64_t value;               // only used when isCondEx_=false
    uint64_t valuePtr;           // only used when isCondEx_=true
    uint64_t phyValuePtr;        // only used when isCondEx_=true
    uint32_t trueStreamId;
    rtSwitchDataType_t dataType; // only used when isCondEx_=true
    rtCondition_t condition;
    bool isCondEx;
};

struct StreamActiveTaskInfo {
    Stream* activeStream;
    void* funcCallSvmMem;
    void* baseFuncCallSvmMem;
    void* dfxPtr;
    uint64_t funCallMemSize;
    uint32_t activeStreamId;
    uint32_t activeStreamSqId;
    // 有效时直接从目标 LogicSq 获取 sqId、executedTimesSvm 和寄存器地址。
    uint32_t activeLogicSqId;
    // 原主流级联 Active 已从平铺序列剥离，不再重建或输出到 DOT/JSON。
    bool isFlattenedOut;
};

// 保存打点程序的Device内存信息，供SQE填写执行入口和任务回收时释放内存
struct WriteTimestampTaskInfo {
    void* baseFuncCallSvmMem; // 原始分配地址，释放程序内存时使用
    void* funcCallSvmMem;     // 对齐后的程序入口地址，写入Function Call SQE
    uint32_t funCallMemSize;  // 实际程序长度，单位为字节
};

struct MemWaitValueTaskInfo {
    uint64_t devAddr;
    uint64_t value;
    uint64_t funCallMemSize2;
    uint64_t profDisableStatusAddr;
    uint32_t flag;
    uint16_t curIndex;
    uint16_t awSize;
    void* baseFuncCallSvmMem;
    void* funcCallSvmMem2;
    void* writeValueAddr;
    Event* event;
    // 普通stream wait消费software event latest时会增加eventId引用，task回收时需按本次绑定的id释放。
    int32_t ownedEventId;
    CrossEventWaitInfo crossDeviceWaitInfo;
};

struct DqsCommonTaskInfo {
    void* funcCallSvmMem;
    void* baseFuncCallSvmMem;
    void* dfxPtr;
    uint64_t funCallMemSize;
    uint64_t sqId;
};

struct RdmaSendTaskInfo {
    uint32_t sqIndex;
    uint32_t wqeIndex;
};

struct RdmaDbSendTaskInfo {
    rtRdmaDbIndex_t taskDbIndex;
    rtRdmaDbInfo_t taskDbInfo;
    uint32_t taskSeq; // for stars model task
};

struct RdmaPiValueModifyInfo {
    void* funCallMemAddr; // 只需要释放funCallMemAddr
    void* funCallMemAddrAlign;
    void* dfxAddr;
    uint32_t rdmaSubContextCount;
    size_t funCallMemSize;
};

struct DqsZeroCopyTaskInfo {
    DqsCommonTaskInfo commonTaskInfo;

    void* destPtr;
    void* offsetPtr;
    uint64_t allocSize;
    rtDqsZeroCopyType copyType;
};

struct DqsSchedEndTaskInfo {
    Stream* stream;
};

struct DqsInterChipProcTaskInfo {
    DqsCommonTaskInfo commonTaskInfo;

    uint32_t groupIdx;
};

struct DqsAdspcTaskInfo {
    DqsCommonTaskInfo commonTaskInfo;

    uint64_t qmngrEnqRegAddr;
    uint64_t qmngrOwRegAddr;
    uint64_t mbufFreeRegAddr;
    uint8_t cqeHeadTailMask;
};

struct StreamSwitchNTaskInfo {
    uint64_t ptr;
    uint64_t phyPtr; // ptr_ physic addr
    uint64_t trueStreamPtr;
    uint64_t phyTrueStreamPtr;
    uint64_t valuePtr;
    uint64_t phyValuePtr;
    uint32_t size;
    uint32_t elementSize;
    rtSwitchDataType_t dataType;
    bool isTransAddr;
};

} // namespace runtime
} // namespace cce
#endif // CCE_RUNTIME_TASK_INFO_STRUCT_COND_HPP
