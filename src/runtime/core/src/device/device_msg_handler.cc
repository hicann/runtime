/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "device_msg_handler.hpp"
#include "runtime.hpp"
#include "error_message_manage.hpp"
#include "ttlv.hpp"
#include "task.hpp"
#include "stub_task.hpp"

namespace cce {
namespace runtime {
namespace {
// alloc a huge page size
constexpr uint32_t GET_DEVICE_MSG_BUF_SIZE = 2U * 1024U * 1024U;
constexpr uint32_t RT_MAX_LOG_LEN = 900U;
} // namespace

DeviceMsgHandler::DeviceMsgHandler(Device* const devInfo, const rtGetMsgCallback msgCallback)
    : dev_(devInfo), callback_(msgCallback), devMemSize_(GET_DEVICE_MSG_BUF_SIZE)
{}

DeviceMsgHandler::~DeviceMsgHandler() noexcept { FreeDevMem(); }

rtError_t DeviceMsgHandler::Init()
{
    const rtError_t ret = AllocDevMem();
    ERROR_RETURN(ret, "Failed to alloc device memory, deviceId=%u.", dev_->Id_());
    return RT_ERROR_NONE;
}

void DeviceMsgHandler::MsgNotify(const char_t* const msg, const uint32_t len) const { callback_(msg, len); }

rtError_t DeviceMsgHandler::AllocDevMem()
{
    if (devMemAddr_ != nullptr) {
        RT_LOG(RT_LOG_INFO, "no need repeat alloc dev mem device_id=%u.", dev_->Id_());
        return RT_ERROR_NONE;
    }
    Driver* const devDrv = dev_->Driver_();
    Runtime* const rtInstance = Runtime::Instance();
    const rtMemType_t memType = rtInstance->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, devMemSize_);

    // create task to transfer the addr to device for error message.
    void* devMem = nullptr;
    const rtError_t error = devDrv->DevMemAllocWithBackupFlag(
        &devMem, static_cast<uint64_t>(devMemSize_), memType, dev_->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    ERROR_RETURN(
        error,
        "Failed to alloc device memory for get device message, size=%u (bytes), "
        "memType=%u, deviceId=%u.",
        devMemSize_, memType, dev_->Id_());

    COND_RETURN_ERROR(
        devMem == nullptr, RT_ERROR_DRV_MEMORY,
        "DevMemAlloc failed, size=%u (bytes), "
        "memType=%u, deviceId=%u",
        devMemSize_, memType, dev_->Id_());
    devMemAddr_ = devMem;
    return RT_ERROR_NONE;
}

void DeviceMsgHandler::FreeDevMem()
{
    // if nullptr, it don`t need to release, directly to return.
    if (devMemAddr_ == nullptr) {
        return;
    }

    Driver* const devDrv = const_cast<Driver*>(dev_->Driver_());
    const rtError_t error = devDrv->DevMemFree(devMemAddr_, dev_->Id_());
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Failed to release device error message memory, device_id=%u.", dev_->Id_());
    }
    devMemAddr_ = nullptr;
}

rtError_t DeviceMsgHandler::CheckGetDevMsgCtrlValid(const rtGetDevMsgCtrlInfo_t* const ctrlInfo) const
{
    if (ctrlInfo->magic != DEVICE_GET_MSG_MAGIC) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "The magic %#x of the device message is invalid. Expected value: %#x.", ctrlInfo->magic,
            DEVICE_GET_MSG_MAGIC);
        return RT_ERROR_INVALID_VALUE;
    }
    uint32_t pid = 0U;
    const auto error = dev_->Driver_()->DeviceGetBareTgid(&pid);
    ERROR_RETURN(error, "Call driver api DeviceGetBareTgid failed, device id=%u.", dev_->Id_());
    COND_RETURN_ERROR_MSG_INNER(
        ctrlInfo->pid != pid, RT_ERROR_INVALID_VALUE,
        "The PID of the error message does not match, device pid=%u, host pid=%u.", ctrlInfo->pid, pid);

    COND_RETURN_ERROR_MSG_INNER(
        (ctrlInfo->bufferLen < sizeof(rtGetDevMsgCtrlInfo_t)) || (ctrlInfo->bufferLen > devMemSize_),
        RT_ERROR_INVALID_VALUE,
        "Failed to parse the device message on device (device_id=%u) for process (pid=%u). "
        "The header reports %u bytes. Expected %zu to %u bytes.",
        dev_->Id_(), pid, ctrlInfo->bufferLen, sizeof(rtGetDevMsgCtrlInfo_t), devMemSize_);
    return RT_ERROR_NONE;
}

rtError_t DeviceMsgHandler::HandleMsg()
{
    if (devMemAddr_ == nullptr) {
        RT_LOG(RT_LOG_ERROR, "dev mem is null, can't handle msg.");
        return RT_ERROR_INVALID_VALUE;
    }

    RT_LOG(RT_LOG_INFO, "Begin to process device errMessage.");
    const std::unique_ptr<char_t[]> hostBuf(new (std::nothrow) char_t[devMemSize_]);
    COND_RETURN_AND_MSG_OUTER(
        hostBuf == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, devMemSize_ * sizeof(char_t), "new");
    auto* const devDrv = dev_->Driver_();
    // 1. memcpy error message buffer to host
    const uint64_t destMax = devMemSize_;
    rtError_t error = devDrv->MemCopySync(hostBuf.get(), destMax, devMemAddr_, destMax, RT_MEMCPY_DEVICE_TO_HOST);
    ERROR_RETURN(error, "Failed to Memcpy from device to host, devMemSize_=%u (bytes).", devMemSize_);

    auto* const ctrlInfo = RtPtrToPtr<rtGetDevMsgCtrlInfo_t*, char_t*>(hostBuf.get());
    error = CheckGetDevMsgCtrlValid(ctrlInfo);
    ERROR_RETURN(error, "Failed to check GetDevMsgCtrlInfo.");

    // 2. memset device ms ctrl info
    error = devDrv->MemSetSync(devMemAddr_, destMax, 0U, sizeof(rtGetDevMsgCtrlInfo_t));
    ERROR_RETURN(error, "MemSetSync failed, buffer len=%zu (bytes).", sizeof(rtGetDevMsgCtrlInfo_t));

    RT_LOG(RT_LOG_INFO, "Finished to process device errInfo, retCode=%#x.", error);
    const char_t* const msgBuff = hostBuf.get() + sizeof(rtGetDevMsgCtrlInfo_t);
    const uint32_t msgBuffSize = ctrlInfo->bufferLen - static_cast<uint32_t>(sizeof(rtGetDevMsgCtrlInfo_t));
    return HandleMsgInHostBuf(msgBuff, msgBuffSize);
}

rtError_t DeviceErrMsgHandler::HandleMsgInHostBuf(const char_t* const msgBuff, const uint32_t msgBuffSize)
{
    TTLV ttlvData(msgBuff, msgBuffSize);
    const rtError_t decodeRet = ttlvData.Decode();
    // Translate ts error message to std string
    ERROR_RETURN(decodeRet, "HandleMsgInHostBuf failed, failed to decode error message, devId=%u.", dev_->Id_());
    // Splicing string should be an atomic operation
    const std::string reportMsg =
        ("\nDEVICE[" + std::to_string(dev_->Id_()) + "] PID[" + std::to_string(mmGetPid()) +
         "]:" + ttlvData.GetDecodeStr());
    if (!ttlvData.DecodeMsgFlag()) {
        MsgNotify("", 0U);
        return RT_ERROR_NONE;
    }
    size_t offset = 0U;
    const size_t msgSize = reportMsg.size();
    while (offset < msgSize) {
        char_t logBuffer[RT_MAX_LOG_LEN + 1U] = {};
        char_t* const bAddr = logBuffer;
        size_t copySize = RT_MAX_LOG_LEN;
        if ((offset + copySize) > msgSize) {
            copySize = msgSize - offset;
        }
        const errno_t err = strncpy_s(bAddr, sizeof(logBuffer), reportMsg.c_str() + offset, copySize);
        COND_RETURN_ERROR_MSG_INNER(
            err != EOK, RT_ERROR_SEC_HANDLE,
            "Failed to call strncpy_s to copy reportMsg,"
            " destMax=%zu, strSrc=%s, count=%zu, retCode=%d.",
            sizeof(logBuffer), reportMsg.c_str() + offset, copySize, err);
        offset += copySize;
        RT_LOG(RT_LOG_ERROR, "%s", bAddr);
    }

    // TTLV
    MsgNotify(reportMsg.c_str(), static_cast<uint32_t>(reportMsg.length()));
    return RT_ERROR_NONE;
}

rtError_t DeviceStreamSnapshotHandler::HandleMsgInHostBuf(const char_t* const msgBuff, const uint32_t msgBuffSize)
{
    COND_RETURN_ERROR_MSG_INNER(
        (msgBuffSize % sizeof(rtStreamSnapshot_t)) != 0U, RT_ERROR_INVALID_VALUE,
        "Failed to parse the stream snapshot on device (device_id=%u). "
        "The payload size is %u bytes and must be a multiple of the %zu-byte record size.",
        dev_->Id_(), msgBuffSize, sizeof(rtStreamSnapshot_t));

    const auto streamSnapshots = RtPtrToPtr<const rtStreamSnapshot_t*, const char_t*>(msgBuff);
    const uint32_t streamSnapshotCount = msgBuffSize / static_cast<uint32_t>(sizeof(rtStreamSnapshot_t));
    const std::string snapshotMsg = GetActiveStreamSnapshot(streamSnapshots, streamSnapshotCount);
    MsgNotify(snapshotMsg.c_str(), static_cast<uint32_t>(snapshotMsg.length()));
    return RT_ERROR_NONE;
}

std::string DeviceStreamSnapshotHandler::GetActiveStreamSnapshot(
    const rtStreamSnapshot_t* const streamSnapshots, const uint32_t cnt) const
{
    std::ostringstream outStream;
    uint32_t realDeviceId = dev_->Id_();
    (void)Runtime::Instance()->GetUserDevIdByDeviceId(dev_->Id_(), &realDeviceId, false, true);
    outStream << "Device[" << realDeviceId << "] total running stream num=" << cnt << std::endl;
    for (uint32_t i = 0U; i < cnt; ++i) {
        auto& streamSnapshot = streamSnapshots[i];
        uint32_t streamId = streamSnapshot.streamId;
        uint32_t taskId = streamSnapshot.taskId;
        if (streamId == UINT16_MAX) {
            uint32_t pos = UINT32_MAX;
            (void)dev_->GetStreamSqCqManage()->GetStreamIdAndPosByFaultSqId(streamSnapshot.sqId, streamId, pos);
            if (dev_->IsDavidPlatform() && (pos != UINT32_MAX)) {
                taskId = pos;
            }
        }
        TaskInfo* tsk = GetTaskInfo(dev_, streamId, taskId, true);
        outStream << "\t"
                  << "[" << i << "] streamId=" << streamId << ", " << TaskIdCamelbackNaming() << "=" << taskId;
        if (tsk == nullptr) {
            outStream << ", no task info found in runtime." << std::endl;
            continue;
        }
        outStream << ", taskType=" << tsk->type;
        if (Runtime::Instance()->ChipIsHaveStars()) {
            outStream << ", sq_id=" << streamSnapshot.sqId << ", sq_fsm=" << streamSnapshot.sqFsm
                      << ", acsq_id=" << streamSnapshot.acsqId << ", acsq_fsm=" << streamSnapshot.acsqFsm
                      << ", is_swap_in=" << streamSnapshot.isSwapIn;
        }

        Stream* curStm = nullptr;
        (void)dev_->GetStreamSqCqManage()->GetStreamById(streamId, &curStm);
        COND_PROC((curStm == nullptr), continue;);

        std::string taskTag = curStm->GetTaskTag(tsk->id);
        if (taskTag.empty()) {
            outStream << ", no task tag is set." << std::endl;
            continue;
        }
        outStream << ", taskTag=" << taskTag << "." << std::endl;
    }
    return outStream.str();
}

} // namespace runtime
} // namespace cce
