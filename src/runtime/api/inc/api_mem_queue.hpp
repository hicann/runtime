/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef CCE_RUNTIME_API_MEM_QUEUE_HPP
#define CCE_RUNTIME_API_MEM_QUEUE_HPP

#include "internal_error_define.hpp"
#include "runtime/rt_mem_queue.h"

namespace cce {
namespace runtime {

class ApiMemQueue {
public:
    ApiMemQueue() = default;
    virtual ~ApiMemQueue() = default;
    ApiMemQueue(const ApiMemQueue&) = delete;
    ApiMemQueue& operator=(const ApiMemQueue&) = delete;
    ApiMemQueue(ApiMemQueue&&) = delete;
    ApiMemQueue& operator=(ApiMemQueue&&) = delete;

    static ApiMemQueue* Instance();

    virtual rtError_t MemQueueInitQS(const int32_t devId, const char_t* const grpName) = 0;
    virtual rtError_t MemQueueInitFlowGw(const int32_t devId, const rtInitFlowGwInfo_t* const initInfo) = 0;
    virtual rtError_t MemQueueCreate(
        const int32_t devId, const rtMemQueueAttr_t* const queAttr, uint32_t* const qid) = 0;
    virtual rtError_t MemQueueExport(
        const int32_t devId, const uint32_t qid, const int32_t peerDevId, const char* const shareName) = 0;
    virtual rtError_t MemQueueUnExport(
        const int32_t devId, const uint32_t qid, const int32_t peerDevId, const char* const shareName) = 0;
    virtual rtError_t MemQueueImport(
        const int32_t devId, const int32_t peerDevId, const char* const shareName, uint32_t* const qid) = 0;
    virtual rtError_t MemQueueUnImport(
        const int32_t devId, const uint32_t qid, const int32_t peerDevId, const char* const shareName) = 0;
    virtual rtError_t MemQueueSet(
        const int32_t devId, const rtMemQueueSetCmdType cmd, const rtMemQueueSetInputPara* const input) = 0;
    virtual rtError_t MemQueueDestroy(const int32_t devId, const uint32_t qid) = 0;
    virtual rtError_t MemQueueInit(const int32_t devId) = 0;
    virtual rtError_t MemQueueReset(const int32_t devId, const uint32_t qid) = 0;
    virtual rtError_t MemQueueEnQueue(const int32_t devId, const uint32_t qid, void* const enQBuf) = 0;
    virtual rtError_t MemQueueDeQueue(const int32_t devId, const uint32_t qid, void** const deQBuf) = 0;
    virtual rtError_t MemQueuePeek(
        const int32_t devId, const uint32_t qid, size_t* const bufLen, const int32_t timeout) = 0;
    virtual rtError_t MemQueueEnQueueBuff(
        const int32_t devId, const uint32_t qid, rtMemQueueBuff_t* const inBuf, const int32_t timeout) = 0;
    virtual rtError_t MemQueueDeQueueBuff(
        const int32_t devId, const uint32_t qid, rtMemQueueBuff_t* const outBuf, const int32_t timeout) = 0;
    virtual rtError_t MemQueueQueryInfo(
        const int32_t devId, const uint32_t qid, rtMemQueueInfo_t* const queryQueueInfo) = 0;
    virtual rtError_t MemQueueQuery(
        const int32_t devId, const rtMemQueueQueryCmd_t cmd, const void* const inBuff, const uint32_t inLen,
        void* const outBuff, uint32_t* const outLen) = 0;
    virtual rtError_t MemQueueGrant(
        const int32_t devId, const uint32_t qid, const int32_t pid, rtMemQueueShareAttr_t* const attr) = 0;
    virtual rtError_t MemQueueAttach(const int32_t devId, const uint32_t qid, const int32_t timeOut) = 0;
    virtual rtError_t MemQueueGetQidByName(const int32_t devId, const char_t* const name, uint32_t* const qId) = 0;
};

} // namespace runtime
} // namespace cce

#endif // CCE_RUNTIME_API_MEM_QUEUE_HPP
