/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "api_impl_mem_queue.hpp"

#include <new>
#include "api_impl_creator.hpp"
#include "common/api_enum_log.hpp"
#include "error_message_manage.hpp"
#include "npu_driver.hpp"
#include "runtime.hpp"

namespace cce {
namespace runtime {

ApiMemQueue* CreateImplMemQueueAndGet()
{
    ApiMemQueue* const impl = new (std::nothrow) ApiImplMemQueue();
    if (impl == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ApiImplMemQueue), "new");
        RT_LOG(RT_LOG_ERROR, "create ApiImplMemQueue failed.");
    }
    return impl;
}

void DestroyImplMemQueue(ApiMemQueue*& impl)
{
    delete impl;
    impl = nullptr;
}

static rtError_t QueryQueueInfo(
    const int32_t devId, const void* const inBuff, const uint32_t inLen, void* const outBuff, uint32_t* const outLen)
{
    RT_LOG(RT_LOG_DEBUG, "query mem queue info start, drv devId=%d", devId);
    COND_RETURN_AND_MSG_OUTER(
        static_cast<size_t>(inLen) < sizeof(uint32_t), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Querying queue information", static_cast<size_t>(inLen), "inLen",
        RtFmtMsg("The value of parameter inLen must be greater than or equal to %zu bytes", sizeof(uint32_t)));
    COND_RETURN_AND_MSG_OUTER(
        static_cast<size_t>(*outLen) < sizeof(uint32_t), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Querying queue information", static_cast<size_t>(*outLen), "outLen",
        RtFmtMsg("The value of parameter outLen must be greater than or equal to %zu bytes", sizeof(uint32_t)));

    const uint32_t* const qidPtr = RtPtrToPtr<const uint32_t* const>(inBuff);
    QueueInfo memQueInfo = {};
    const uint32_t qid = *qidPtr;
    const rtError_t ret = NpuDriver::MemQueueQueryInfoV2(devId, qid, &memQueInfo);
    ERROR_RETURN(ret, "query queue info failed. ret=%#x", static_cast<uint32_t>(ret));

    *outLen = static_cast<uint32_t>(sizeof(uint32_t));
    uint32_t* entityType = RtPtrToPtr<uint32_t*>(outBuff);
    *entityType = memQueInfo.entity_type;

    RT_LOG(RT_LOG_INFO, "query mem queue info end, drv devId=%d, qid=%u", devId, qid);

    return RT_ERROR_NONE;
}

static inline bool IsHostCpuDevId(const int32_t devId) { return (devId == DEFAULT_HOSTCPU_USER_DEVICE_ID); }

rtError_t ApiImplMemQueue::MemQueueInitQS(const int32_t devId, const char_t* const grpName)
{
    int32_t realDeviceId;
    const rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    RT_LOG(RT_LOG_DEBUG, "Start to init queue schedule on drv devId %d.", realDeviceId);
    Runtime* const rtInstance = Runtime::Instance();
    return rtInstance->InitAicpuQS(static_cast<uint32_t>(realDeviceId), grpName);
}

rtError_t ApiImplMemQueue::MemQueueInitFlowGw(const int32_t devId, const rtInitFlowGwInfo_t* const initInfo)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        initInfo, RT_ERROR_INVALID_VALUE, "Initializing the FlowGw of a memory queue");
    int32_t realDeviceId;
    const rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    RT_LOG(RT_LOG_DEBUG, "Start to init FlowGw on drv devId %d.", realDeviceId);
    Runtime* const rtInstance = Runtime::Instance();
    return rtInstance->InitAicpuFlowGw(static_cast<uint32_t>(realDeviceId), initInfo);
}

rtError_t ApiImplMemQueue::MemQueueCreate(
    const int32_t devId, const rtMemQueueAttr_t* const queAttr, uint32_t* const qid)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(queAttr, RT_ERROR_INVALID_VALUE, "Memory queue creation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(qid, RT_ERROR_INVALID_VALUE, "Memory queue creation");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to create queue on drv devId %d.", realDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueCreate(realDeviceId, queAttr, qid);
}

rtError_t ApiImplMemQueue::MemQueueExport(
    const int32_t devId, const uint32_t qid, const int32_t peerDevId, const char* const shareName)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(shareName, RT_ERROR_INVALID_VALUE, "Memory queue export");
    const auto len = strnlen(shareName, SHARE_QUEUE_NAME_LEN);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        len >= SHARE_QUEUE_NAME_LEN, RT_ERROR_INVALID_VALUE, "Memory queue export", len,
        "less than " + std::to_string(SHARE_QUEUE_NAME_LEN));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(devId), RT_ERROR_INVALID_VALUE, "Memory queue export", devId,
        "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(peerDevId), RT_ERROR_INVALID_VALUE, "Memory queue export", peerDevId,
        "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER(
        devId == peerDevId, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Memory queue export", "devId or peerDevId",
        RtFmtMsg("Parameter devId %d should not be equal to parameter peerDevId %d", devId, peerDevId));
    int32_t realDeviceId = 0;
    int32_t realPeerDeviceId = 0;
    rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    error = Runtime::Instance()->ChgUserDevIdToDeviceId(
        static_cast<uint32_t>(peerDevId), RtPtrToPtr<uint32_t*>(&realPeerDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", peerDevId);
    RT_LOG(
        RT_LOG_DEBUG, "Start to Export queue on drv devId [%d], qid [%u], peerDevId [%d].", realDeviceId, qid,
        realPeerDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueExport(realDeviceId, qid, realPeerDeviceId, shareName);
}

rtError_t ApiImplMemQueue::MemQueueUnExport(
    const int32_t devId, const uint32_t qid, const int32_t peerDevId, const char* const shareName)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        shareName, RT_ERROR_INVALID_VALUE, "Canceling the export of a specified memory queue");
    const auto len = strnlen(shareName, SHARE_QUEUE_NAME_LEN);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        len >= SHARE_QUEUE_NAME_LEN, RT_ERROR_INVALID_VALUE, "Canceling the export of a specified memory queue", len,
        "less than " + std::to_string(SHARE_QUEUE_NAME_LEN));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(devId), RT_ERROR_INVALID_VALUE, "Canceling the export of a specified memory queue", devId,
        "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(peerDevId), RT_ERROR_INVALID_VALUE, "Canceling the export of a specified memory queue",
        peerDevId, "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER(
        devId == peerDevId, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Canceling the export of a specified memory queue", "devId or peerDevId",
        RtFmtMsg("Parameter devId %d should not be equal to parameter peerDevId %d", devId, peerDevId));
    int32_t realDeviceId = 0;
    int32_t realPeerDeviceId = 0;
    rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    error = Runtime::Instance()->ChgUserDevIdToDeviceId(
        static_cast<uint32_t>(peerDevId), RtPtrToPtr<uint32_t*>(&realPeerDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", peerDevId);
    RT_LOG(
        RT_LOG_DEBUG, "Start to UnExport queue on drv devId [%d], qid [%u], peerDevId [%d].", realDeviceId, qid,
        realPeerDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueUnExport(realDeviceId, qid, realPeerDeviceId, shareName);
}

rtError_t ApiImplMemQueue::MemQueueImport(
    const int32_t devId, const int32_t peerDevId, const char* const shareName, uint32_t* const qid)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(shareName, RT_ERROR_INVALID_VALUE, "Importing a memory queue");
    const auto len = strnlen(shareName, SHARE_QUEUE_NAME_LEN);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        len >= SHARE_QUEUE_NAME_LEN, RT_ERROR_INVALID_VALUE, "Importing a memory queue", len,
        "less than " + std::to_string(SHARE_QUEUE_NAME_LEN));
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(qid, RT_ERROR_INVALID_VALUE, "Importing a memory queue");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(devId), RT_ERROR_INVALID_VALUE, "Importing a memory queue", devId,
        "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(peerDevId), RT_ERROR_INVALID_VALUE, "Importing a memory queue", peerDevId,
        "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER(
        devId == peerDevId, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Importing a memory queue", "devId or peerDevId",
        RtFmtMsg("Parameter devId %d should not be equal to parameter peerDevId %d", devId, peerDevId));
    int32_t realDeviceId = 0;
    int32_t realPeerDeviceId = 0;
    rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    error = Runtime::Instance()->ChgUserDevIdToDeviceId(
        static_cast<uint32_t>(peerDevId), RtPtrToPtr<uint32_t*>(&realPeerDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", peerDevId);
    RT_LOG(RT_LOG_DEBUG, "Start to Import queue on drv devId [%d], peerDevId [%d].", realDeviceId, realPeerDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueImport(realDeviceId, realPeerDeviceId, shareName, qid);
}

rtError_t ApiImplMemQueue::MemQueueUnImport(
    const int32_t devId, const uint32_t qid, const int32_t peerDevId, const char* const shareName)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        shareName, RT_ERROR_INVALID_VALUE, "Canceling the import of a specified memory queue");
    const auto len = strnlen(shareName, SHARE_QUEUE_NAME_LEN);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        len >= SHARE_QUEUE_NAME_LEN, RT_ERROR_INVALID_VALUE, "Canceling the import of a specified memory queue", len,
        "less than " + std::to_string(SHARE_QUEUE_NAME_LEN));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(devId), RT_ERROR_INVALID_VALUE, "Canceling the import of a specified memory queue", devId,
        "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        IsHostCpuDevId(peerDevId), RT_ERROR_INVALID_VALUE, "Canceling the import of a specified memory queue",
        peerDevId, "not equal to " + std::to_string(DEFAULT_HOSTCPU_USER_DEVICE_ID));
    COND_RETURN_AND_MSG_OUTER(
        devId == peerDevId, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Canceling the import of a specified memory queue", "devId or peerDevId",
        RtFmtMsg("Parameter devId %d should not be equal to parameter peerDevId %d", devId, peerDevId));
    int32_t realDeviceId = 0;
    int32_t realPeerDeviceId = 0;
    rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    error = Runtime::Instance()->ChgUserDevIdToDeviceId(
        static_cast<uint32_t>(peerDevId), RtPtrToPtr<uint32_t*>(&realPeerDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", peerDevId);
    RT_LOG(
        RT_LOG_DEBUG, "Start to UnImport queue on drv devId [%d], qid [%u], peerDevId [%d].", realDeviceId, qid,
        realPeerDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueUnImport(realDeviceId, qid, realPeerDeviceId, shareName);
}

rtError_t ApiImplMemQueue::MemQueueSet(
    const int32_t devId, const rtMemQueueSetCmdType cmd, const rtMemQueueSetInputPara* const input)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(input, RT_ERROR_INVALID_VALUE, "Memory queue setting");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to queue set on drv devId %d.", realDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueSet(realDeviceId, cmd, input);
}

rtError_t ApiImplMemQueue::MemQueueDestroy(const int32_t devId, const uint32_t qid)
{
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to destroy queue on drv devId %d, qid is %u.", realDeviceId, qid);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueDestroy(realDeviceId, qid);
}

rtError_t ApiImplMemQueue::MemQueueInit(const int32_t devId)
{
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to init queue on drv devId %d.", realDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueInit(realDeviceId);
}

rtError_t ApiImplMemQueue::MemQueueReset(const int32_t devId, const uint32_t qid)
{
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to reset queue on drv devId %d.", realDeviceId);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueReset(realDeviceId, qid);
}

rtError_t ApiImplMemQueue::MemQueueEnQueue(const int32_t devId, const uint32_t qid, void* const enQBuf)
{
    COND_RETURN_AND_MSG_OUTER(
        enQBuf == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1004, "Memory queue enqueuing", "memBuf");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to enqueue on drv devId %d, qid is %u.", realDeviceId, qid);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueEnQueue(realDeviceId, qid, enQBuf);
}

rtError_t ApiImplMemQueue::MemQueueDeQueue(const int32_t devId, const uint32_t qid, void** const deQBuf)
{
    COND_RETURN_AND_MSG_OUTER(
        deQBuf == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1004, "Memory queue dequeuing", "memBuf");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to dequeue on drv devId %d, qid is %u.", realDeviceId, qid);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueDeQueue(realDeviceId, qid, deQBuf);
}

rtError_t ApiImplMemQueue::MemQueuePeek(
    const int32_t devId, const uint32_t qid, size_t* const bufLen, const int32_t timeout)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(bufLen, RT_ERROR_INVALID_VALUE, "Peeking the memory queue");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to peek queue on drv devId %d, qid is %u.", realDeviceId, qid);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueuePeek(realDeviceId, qid, bufLen, timeout);
}

rtError_t ApiImplMemQueue::MemQueueQueryInfo(
    const int32_t devId, const uint32_t qid, rtMemQueueInfo_t* const queryQueueInfo)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        queryQueueInfo, RT_ERROR_INVALID_VALUE, "Querying memory queue information");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to query queue info on drv devId %d, qid is %u.", realDeviceId, qid);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueQueryInfo(realDeviceId, qid, queryQueueInfo);
}

rtError_t ApiImplMemQueue::MemQueueQuery(
    const int32_t devId, const rtMemQueueQueryCmd_t cmd, const void* const inBuff, const uint32_t inLen,
    void* const outBuff, uint32_t* const outLen)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        inBuff, RT_ERROR_INVALID_VALUE,
        "Querying the access permission of the current process on a specified memory queue");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        outBuff, RT_ERROR_INVALID_VALUE,
        "Querying the access permission of the current process on a specified memory queue");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        outLen, RT_ERROR_INVALID_VALUE,
        "Querying the access permission of the current process on a specified memory queue");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(
        RT_LOG_DEBUG, "Start to query queue on drv devId %d, cmd is " RT_ENUM_LOG_FORMAT("%d") ".", realDeviceId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(cmd), RtMemQueueQueryCmdToString(cmd)));
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);

    COND_PROC(
        cmd == RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE, return QueryQueueInfo(realDeviceId, inBuff, inLen, outBuff, outLen));

    return NpuDriver::MemQueueQuery(realDeviceId, cmd, inBuff, inLen, outBuff, outLen);
}

rtError_t ApiImplMemQueue::MemQueueGrant(
    const int32_t devId, const uint32_t qid, const int32_t pid, rtMemQueueShareAttr_t* const attr)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        attr, RT_ERROR_INVALID_VALUE, "Authorizing a specified process to access a memory queue");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to grant queue on drv devId %d, qid is %u, pid is %d", realDeviceId, qid, pid);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueGrant(realDeviceId, qid, pid, attr);
}

rtError_t ApiImplMemQueue::MemQueueAttach(const int32_t devId, const uint32_t qid, const int32_t timeOut)
{
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to attach queue on drv devId %d, qid is %u, timeout=%dms.", realDeviceId, qid, timeOut);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueAttach(realDeviceId, qid, timeOut);
}

rtError_t ApiImplMemQueue::MemQueueEnQueueBuff(
    const int32_t devId, const uint32_t qid, rtMemQueueBuff_t* const inBuf, const int32_t timeout)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(inBuf, RT_ERROR_INVALID_VALUE, "Memory queue enqueuing");
    COND_RETURN_AND_MSG_OUTER(
        (inBuf->buffCount > 0U) && (inBuf->buffInfo == nullptr), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Memory queue enqueuing", "nullptr", "inBuf->buffInfo",
        RtFmtMsg(
            "When inBuf->buffCount is greater than 0, inBuf->buffInfo cannot be a null pointer."
            " Parameter inBuf->buffCount is %u, devId is %u, and qid is %u",
            inBuf->buffCount, devId, qid));
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to enqueue buf on drv devId %d, qid is %u, timeout=%dms.", realDeviceId, qid, timeout);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueEnQueueBuff(realDeviceId, qid, inBuf, timeout);
}

rtError_t ApiImplMemQueue::MemQueueDeQueueBuff(
    const int32_t devId, const uint32_t qid, rtMemQueueBuff_t* const outBuf, const int32_t timeout)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(outBuf, RT_ERROR_INVALID_VALUE, "Memory queue dequeuing");
    COND_RETURN_AND_MSG_OUTER(
        (outBuf->buffCount > 0U) && (outBuf->buffInfo == nullptr), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Memory queue dequeuing", "nullptr", "outBuf->buffInfo",
        RtFmtMsg(
            "When outBuf->buffCount is greater than 0, outBuf->buffInfo cannot be a null pointer."
            " Parameter outBuf->buffCount is %u, devId is %u, and qid is %u",
            outBuf->buffCount, devId, qid));
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    RT_LOG(RT_LOG_DEBUG, "Start to dequeue buf on drv devId %d, qid is %u, timeout=%dms.", realDeviceId, qid, timeout);
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueDeQueueBuff(realDeviceId, qid, outBuf, timeout);
}

rtError_t ApiImplMemQueue::MemQueueGetQidByName(const int32_t devId, const char_t* const name, uint32_t* const qId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        name, RT_ERROR_INVALID_VALUE, "Obtaining the ID of a memory queue by name");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(qId, RT_ERROR_INVALID_VALUE, "Obtaining the ID of a memory queue by name");
    int32_t realDeviceId = 0;
    if (IsHostCpuDevId(devId)) {
        realDeviceId = DEFAULT_HOSTCPU_LOGIC_DEVICE_ID;
    } else {
        const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
            static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    }
    COND_RETURN_ERROR(
        Runtime::Instance()->CheckCurCtxValid(realDeviceId) != RT_ERROR_NONE, RT_ERROR_CONTEXT_NULL,
        "Current Context is null, drv devId[%d].", realDeviceId);
    return NpuDriver::MemQueueGetQidByName(realDeviceId, name, qId);
}

} // namespace runtime
} // namespace cce
