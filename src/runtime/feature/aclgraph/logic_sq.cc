/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "sq_addr_memory_pool.hpp"
#include "task.hpp"
#include "device.hpp"
#include "runtime.hpp"
#include "securec.h"
#include "rt_log.h"
namespace cce {
namespace runtime {
LogicSq::~LogicSq() noexcept
{
    try {
        DELETE_A(hostSqeAddr_);

        if ((deviceSqeAddr_ != nullptr) && (device_ != nullptr) && (sqMemOrderType_ != UINT32_MAX)) {
            SqAddrMemoryOrder* sqAddrMemoryManage = device_->GetSqAddrMemoryManage();
            if (sqAddrMemoryManage != nullptr) {
                const rtError_t error =
                    sqAddrMemoryManage->FreeSqAddr(RtPtrToPtr<uint64_t*>(deviceSqeAddr_), sqMemOrderType_);
                COND_LOG_WARN(
                    error != RT_ERROR_NONE, "Free logic sq device sqe addr failed, device_id=%u, retCode=%#x.",
                    device_->Id_(), static_cast<uint32_t>(error));
            }
            deviceSqeAddr_ = nullptr;
            sqMemOrderType_ = UINT32_MAX;
        }

        if ((sqIdMemAddr_ != 0UL) && (device_ != nullptr)) {
            device_->FreeSqIdMemAddr(sqIdMemAddr_);
            sqIdMemAddr_ = 0UL;
        }

        if ((executedTimesSvm_ != nullptr) && (device_ != nullptr)) {
            const rtError_t error = device_->Driver_()->DevMemFree(executedTimesSvm_, device_->Id_());
            COND_LOG_WARN(
                error != RT_ERROR_NONE,
                "Free logic sq executed times SVM failed, device_id=%u, logic_sq_id=%u, "
                "retCode=%#x.",
                device_->Id_(), Id_(), static_cast<uint32_t>(error));
            executedTimesSvm_ = nullptr;
        }
    } catch (...) {
        RT_LOG(RT_LOG_EVENT, "Unexpected exception in logic sq destructor.");
    }
}

rtError_t LogicSq::SetUp(const uint32_t logicSqId, const uint32_t reserveSqeNum)
{
    id_ = logicSqId;
    logicSqDepth_ = STREAM_SQ_MAX_DEPTH;
    reserveSqeNum_ = reserveSqeNum;
    rtsqId_ = UINT16_MAX; // 推迟到模型执行时（BindSqCq）填充
    cqId_ = UINT32_MAX;
    hostSqeSize_ = logicSqDepth_ * static_cast<uint32_t>(sizeof(rtStarsSqe_t));
    auto* hostBuf = new (std::nothrow) uint8_t[hostSqeSize_];
    COND_RETURN_AND_MSG_OUTER(hostBuf == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, hostSqeSize_, "new");
    (void)memset_s(hostBuf, hostSqeSize_, 0U, hostSqeSize_);
    hostSqeAddr_ = hostBuf;

    // sqId 地址属于 LogicSq；解耦时执行计数使用设备统一计数区的物理 SQ 槽位。
    sqIdMemAddr_ = device_->AllocSqIdMemAddr();
    if (sqIdMemAddr_ == 0UL) {
        DELETE_A(hostSqeAddr_);
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    isPoolMemForExecutedTimesSvm_ = device_->CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING);
    if (!isPoolMemForExecutedTimesSvm_) {
        const rtMemType_t memType = Runtime::Instance()->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, sizeof(uint16_t));
        rtError_t error = device_->Driver_()->DevMemAllocWithBackupFlag(
            RtPtrToPtr<void**>(&executedTimesSvm_), sizeof(uint16_t), memType, device_->Id_(),
            DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
        if ((error != RT_ERROR_NONE) || (executedTimesSvm_ == nullptr)) {
            device_->FreeSqIdMemAddr(sqIdMemAddr_);
            sqIdMemAddr_ = 0UL;
            DELETE_A(hostSqeAddr_);
            return (error == RT_ERROR_NONE) ? RT_ERROR_MEMORY_ALLOCATION : error;
        }
        error = device_->Driver_()->MemSetSync(executedTimesSvm_, sizeof(uint16_t), 0xFFU, sizeof(uint16_t));
        if (error != RT_ERROR_NONE) {
            (void)device_->Driver_()->DevMemFree(executedTimesSvm_, device_->Id_());
            executedTimesSvm_ = nullptr;
            device_->FreeSqIdMemAddr(sqIdMemAddr_);
            sqIdMemAddr_ = 0UL;
            DELETE_A(hostSqeAddr_);
            return error;
        }
    }
    return RT_ERROR_NONE;
}

uint16_t* LogicSq::GetExecutedTimesSvm() const
{
    if (!isPoolMemForExecutedTimesSvm_) {
        return executedTimesSvm_;
    }

    void* const baseAddr = device_->GetSqExecTimesSvmBaseAddr_();
    if ((baseAddr == nullptr) || (rtsqId_ >= (RT_SQ_EXEC_TIMES_SVM_4K / sizeof(uint16_t)))) {
        return nullptr;
    }
    return RtPtrToPtr<uint16_t*>(baseAddr) + rtsqId_;
}

rtError_t LogicSq::AllocDeviceSqeAddr(const uint32_t additionalSqeNum)
{
    const std::lock_guard<std::mutex> lock(deviceSqeAddrMutex_);
    if (deviceSqeAddr_ != nullptr) {
        return RT_ERROR_NONE;
    }

    SqAddrMemoryOrder* sqAddrMemoryManage = device_->GetSqAddrMemoryManage();
    if (sqAddrMemoryManage == nullptr) {
        RT_LOG(RT_LOG_ERROR, "sqAddrMemoryManage is null, device_id=%u, logic_sq_id=%u.", device_->Id_(), Id_());
        return RT_ERROR_INVALID_VALUE;
    }

    uint32_t allocSqeNum = GetSqeNum() + additionalSqeNum;
    // 级联或者流刚好下发满的场景。由于最后一个task可能是多sqe，或者stream
    // active，所以加上32个预留task，总和可能大于32k。
    allocSqeNum = allocSqeNum > STREAM_SQ_MAX_DEPTH ? STREAM_SQ_MAX_DEPTH : allocSqeNum;
    const uint32_t allocMemSize = allocSqeNum * static_cast<uint32_t>(sizeof(rtStarsSqe_t));
    const uint32_t memOrderType = sqAddrMemoryManage->GetMemOrderTypeByMemSize(allocMemSize);
    const uint32_t memOrderSize = sqAddrMemoryManage->GetMemOrderSizeByMemOrderType(memOrderType);
    const uint32_t sqDepthAfterUpdate = memOrderSize / static_cast<uint32_t>(sizeof(rtStarsSqe_t));

    uint64_t* sqBaseAddr = nullptr;
    const rtError_t ret = sqAddrMemoryManage->AllocSqAddr(memOrderType, &sqBaseAddr);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "alloc sq addr failed, device_id=%u, logic_sq_id=%u, retCode=%#x.", device_->Id_(), Id_(),
            static_cast<uint32_t>(ret));
        return ret;
    }

    deviceSqeAddr_ = RtPtrToPtr<void*>(sqBaseAddr);
    SetDeviceSqeSize(allocMemSize);
    SetSqMemOrderType(memOrderType);

    // stars v2要求sq深度必须是8的整数倍+1，调用者给additionalSqeNum加了8个，结合sq addr mem pool的各个内存梯度，
    // 可以保证这里再减7也能放的下全部的sqe，同时满足stars v2的要求。
    SetLogicSqDepth(sqDepthAfterUpdate - device_->GetDevProperties().expandStreamSqDepthAdapt);
    return RT_ERROR_NONE;
}

bool LogicSq::GetStreamIdAndPosByHwPos(const uint32_t hwPos, uint32_t& streamId, uint32_t& pos) const
{
    const auto it = hwPosToTask_.find(hwPos);
    COND_RETURN_ERROR(
        it == hwPosToTask_.end(), false, "Get task failed, device_id=%u, logic_sq_id=%u, hw_pos=%u.", device_->Id_(),
        Id_(), hwPos);

    streamId = it->second.first;
    pos = it->second.second;
    return true;
}

void LogicSq::SetHwPosMapping(const uint32_t hwPos, const uint32_t streamId, const uint32_t pos)
{
    hwPosToTask_[hwPos] = std::make_pair(streamId, pos);
}

bool LogicSq::IsExistCqe(void) const
{
    bool status = false;
    const uint32_t sqId = GetRtsqId();
    const uint32_t tsId = device_->DevGetTsId();

    /* 支持sq和stream动态绑定 */
    if (sqId == UINT16_MAX) {
        return false;
    }

    const rtError_t error = device_->Driver_()->GetCqeStatus(device_->Id_(), tsId, sqId, status);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_DEBUG, "Get cqe status failed, retCode=%#x.", error);
    }
    return status;
}

} // namespace runtime
} // namespace cce
