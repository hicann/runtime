/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "runtime/base.h"
#include "jetty_pool.h"
#include "runtime.hpp"
#include "npu_driver.hpp"
#include "common/internal_error_define.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {

JettyPool::JettyPool(uint32_t deviceId) : deviceId_(deviceId)
{
    h2dJettyPool_.reserve(JETTY_POOL_H2D_MAX_SIZE);
    d2dInBoardJettyPool_.reserve(JETTY_POOL_D2D_MAX_SIZE);
    d2dCrossBoardJettyPool_.reserve(JETTY_POOL_D2D_MAX_SIZE);
    // tsdrv约束, 必须device申请过jetty,才能create wqe
    JettyInfo h2dJetty;
    (void)CreateJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, h2dJetty);
    JettyInfo d2dInBoardJetty;
    (void)CreateJetty(JettyType::JETTY_TYPE_D2D_IN_BOARD, JETTY_DEPTH_STANDARD, d2dInBoardJetty);

    RT_LOG(RT_LOG_INFO, "Jetty pool created, device_id=%u.", deviceId_);
}

JettyPool::~JettyPool() { Clear(); }

rtError_t JettyPool::CreateJetty(JettyType type, uint32_t depth, JettyInfo& jettyInfo) const
{
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    if (driver == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    const bool isDwqe = (type == JettyType::JETTY_TYPE_H2D_DWQE);
    const uint32_t dir = (type == JettyType::JETTY_TYPE_H2D || isDwqe) ? TRS_ASYNC_JETTY_HOST_DEVICE :
                         (type == JettyType::JETTY_TYPE_D2D_IN_BOARD)  ? TRS_ASYNC_JETTY_DEVICE_TO_DEVICE :
                                                                         TRS_ASYNC_JETTY_D2D_CROSS_BOARD;
    const drvAsyncDmaJettyType_t drvJettyType =
        isDwqe ? DRV_ASYNC_DMA_JETTY_TYPE_CACHE_LOCK_DWQE : DRV_ASYNC_DMA_JETTY_TYPE_NORMAL;
    const auto piMode = isDwqe ? DRV_ASYNC_DMA_JETTY_PI_MODE_ABSOLUTE : DRV_ASYNC_DMA_JETTY_PI_MODE_RELATIVELY;

    uint64_t handle = 0ULL;
    rtError_t error = driver->AsyncDmaJettyCreate(deviceId_, piMode, depth, dir, &handle, drvJettyType);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Create jetty failed, device_id=%u, type=%s(%d), depth=%u, retCode=%#x.",
        deviceId_, JettyTypeName(type), static_cast<int32_t>(type), depth, error);

    uint32_t dieId = 0U;
    uint32_t functionId = 0U;
    uint32_t jettyId = 0U;
    error = driver->AsyncDmaJettyQuery(deviceId_, handle, dieId, functionId, jettyId);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Query jetty failed, device_id=%u, handle=%" PRIu64 ", retCode=%#x.", deviceId_, handle,
            error);
        (void)driver->AsyncDmaJettyDestroy(deviceId_, handle);
        return error;
    }

    jettyInfo.handle = handle;
    jettyInfo.dieId = dieId;
    jettyInfo.functionId = functionId;
    jettyInfo.jettyId = jettyId;
    jettyInfo.depth = depth;
    jettyInfo.type = type;
    jettyInfo.state = JettyState::FREE;

    RT_LOG(
        RT_LOG_INFO,
        "Create jetty success, device_id=%u, type=" RT_ENUM_LOG_FORMAT(
            "%d") ", depth=%u, jetty_id=%u, die_id=%u, func_id=%u.",
        deviceId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), depth, jettyId, dieId,
        functionId);
    return RT_ERROR_NONE;
}

rtError_t JettyPool::PreAllocJetty(JettyType type)
{
    std::lock_guard<std::mutex> lock(poolLock_);
    std::vector<JettyInfo>* poolPtr = nullptr;
    uint32_t maxSize = 0, poolSize = 0;
    uint32_t depth = JETTY_DEPTH_STANDARD;
    switch (type) {
        case JettyType::JETTY_TYPE_H2D:
            poolPtr = &h2dJettyPool_;
            maxSize = JETTY_POOL_H2D_MAX_SIZE;
            poolSize = h2dJettyPool_.size();
            break;
        case JettyType::JETTY_TYPE_D2D_IN_BOARD:
            poolPtr = &d2dInBoardJettyPool_;
            maxSize = JETTY_POOL_D2D_MAX_SIZE;
            poolSize = d2dInBoardJettyPool_.size() + d2dCrossBoardJettyPool_.size();
            break;
        case JettyType::JETTY_TYPE_D2D_CROSS_BOARD:
            poolPtr = &d2dCrossBoardJettyPool_;
            maxSize = JETTY_POOL_D2D_MAX_SIZE;
            poolSize = d2dInBoardJettyPool_.size() + d2dCrossBoardJettyPool_.size();
            break;
        case JettyType::JETTY_TYPE_H2D_DWQE:
            poolPtr = &dwqeJettyPool_;
            maxSize = JETTY_POOL_DWQE_MAX_SIZE;
            poolSize = dwqeJettyPool_.size();
            depth = JETTY_DEPTH_DWQE;
            break;
        default:
            RT_LOG(RT_LOG_ERROR, "Invalid jetty type=%s(%d).", JettyTypeName(type), static_cast<int32_t>(type));
            return RT_ERROR_INVALID_VALUE;
    }
    if (poolSize < maxSize) {
        JettyInfo newJetty;
        const rtError_t error = CreateJetty(type, depth, newJetty);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        newJetty.state = JettyState::FREE;
        poolPtr->push_back(newJetty);
        RT_LOG(
            RT_LOG_INFO, "Create jetty (FREE), device_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ", jetty_id=%u.",
            deviceId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), newJetty.jettyId);
        return RT_ERROR_NONE;
    }

    RT_LOG(
        RT_LOG_DEBUG, "Jetty pool exhausted, device_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ".", deviceId_,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)));
    return RT_ERROR_NONE;
}

rtError_t JettyPool::FreeJetty(uint64_t handle, JettyAllocMode mode, JettyType type)
{
    std::lock_guard<std::mutex> lock(poolLock_);

    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    if (driver == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    std::vector<JettyInfo>& pool = (type == JettyType::JETTY_TYPE_H2D_DWQE)     ? dwqeJettyPool_ :
                                   (mode == JettyAllocMode::DIRECT)             ? directJettyList_ :
                                   (type == JettyType::JETTY_TYPE_H2D)          ? h2dJettyPool_ :
                                   (type == JettyType::JETTY_TYPE_D2D_IN_BOARD) ? d2dInBoardJettyPool_ :
                                                                                  d2dCrossBoardJettyPool_;
    for (auto it = pool.begin(); it != pool.end(); ++it) {
        if (it->handle == handle) {
            const rtError_t ret = driver->AsyncDmaJettyDestroy(deviceId_, it->handle);
            if (ret != RT_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_ERROR, "Destroy jetty failed, device_id=%u, type=%s(%d), jetty_id=%u, retCode=%#x.",
                    deviceId_, JettyTypeName(type), static_cast<int32_t>(type), it->jettyId, ret);
                return ret;
            }
            if (it->currentPiAddr != nullptr) {
                (void)driver->DevMemFree(it->currentPiAddr, deviceId_);
                it->currentPiAddr = nullptr;
            }
            RT_LOG(
                RT_LOG_INFO, "Release jetty success, device_id=%u, handle=%" PRIu64 ", jetty_id=%u.", deviceId_, handle,
                it->jettyId);
            (void)pool.erase(it);
            return RT_ERROR_NONE;
        }
    }

    return RT_ERROR_INVALID_VALUE;
}

rtError_t JettyPool::AllocJetty(JettyType type, JettyInfo& jettyInfo)
{
    std::lock_guard<std::mutex> lock(poolLock_);
    JettyInfo* freeJetty = nullptr;
    if (FindJettyByState(type, JettyState::FREE, freeJetty)) {
        freeJetty->state = JettyState::BOUND;
        jettyInfo = *freeJetty;
        RT_LOG(
            RT_LOG_INFO, "Acquire jetty (FREE->BOUND), device_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ", jetty_id=%u.",
            deviceId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), freeJetty->jettyId);
        return RT_ERROR_NONE;
    }

    RT_LOG(RT_LOG_WARNING, "No FREE jetty to acquire, device_id=%u, type=%d.", deviceId_, static_cast<int32_t>(type));
    return RT_ERROR_JETTY_POOL_NO_RESOURCES;
}

rtError_t JettyPool::FreeJettyLazy(uint64_t handle)
{
    std::lock_guard<std::mutex> lock(poolLock_);

    JettyInfo* jetty = nullptr;
    if (!FindJettyByHandle(handle, jetty)) {
        RT_LOG(RT_LOG_ERROR, "Jetty not found for FreeJettyLazy, device_id=%u, handle=%" PRIu64 ".", deviceId_, handle);
        return RT_ERROR_INVALID_VALUE;
    }

    jetty->state = JettyState::FREE;
    RT_LOG(RT_LOG_INFO, "Mark jetty free success, device_id=%u, jetty_id=%u.", deviceId_, jetty->jettyId);
    return RT_ERROR_NONE;
}

rtError_t JettyPool::AllocDirectJetty(JettyType type, uint32_t depth, JettyInfo& jettyInfo)
{
    COND_RETURN_ERROR(
        depth < JETTY_DEPTH_STANDARD, RT_ERROR_INVALID_VALUE, "Invalid direct jetty depth=%u, minimum valid depth=%u.",
        depth, JETTY_DEPTH_STANDARD);

    std::lock_guard<std::mutex> lock(poolLock_);
    JettyInfo newJetty{};
    const rtError_t error = CreateJetty(type, depth, newJetty);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    newJetty.state = JettyState::BOUND;
    directJettyList_.push_back(newJetty);
    jettyInfo = newJetty;
    return RT_ERROR_NONE;
}

rtError_t JettyPool::PrepareDwqePiAddr(uint64_t handle, void*& piAddr)
{
    const std::lock_guard<std::mutex> lock(poolLock_);
    for (auto& jetty : dwqeJettyPool_) {
        if (jetty.handle != handle || jetty.state != JettyState::BOUND) {
            continue;
        }
        if (jetty.currentPiAddr == nullptr) {
            Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
            NULL_PTR_RETURN(driver, RT_ERROR_DRV_NULL);

            void* addr = nullptr;
            rtError_t error = driver->DevMemAllocWithBackupFlag(
                &addr, sizeof(uint64_t), RT_MEMORY_DDR, deviceId_, DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
            COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
            NULL_PTR_RETURN(addr, RT_ERROR_DRV_MEMORY);

            error = driver->MemSetSync(addr, sizeof(uint64_t), 0U, sizeof(uint64_t));
            if (error != RT_ERROR_NONE) {
                (void)driver->DevMemFree(addr, deviceId_);
                return error;
            }
            jetty.currentPiAddr = addr;
            RT_LOG(RT_LOG_INFO, "Init DWQE PI success, jetty_id=%u, current_pi=0.", jetty.jettyId);
        }
        piAddr = jetty.currentPiAddr;
        return RT_ERROR_NONE;
    }
    return RT_ERROR_INVALID_VALUE;
}

rtError_t JettyPool::GetJettyInfoByHandle(uint64_t handle, JettyInfo& jettyInfo)
{
    std::lock_guard<std::mutex> lock(poolLock_);

    JettyInfo* jetty = nullptr;
    if (!FindJettyByHandle(handle, jetty) || jetty == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "Jetty not found for GetJettyInfoByHandle, device_id=%u, handle=%" PRIu64 ".", deviceId_,
            handle);
        return RT_ERROR_INVALID_VALUE;
    }

    jettyInfo = *jetty;
    return RT_ERROR_NONE;
}

rtError_t JettyPool::GetJettyInfo(uint64_t handle, uint32_t& dieId, uint32_t& functionId, uint32_t& jettyId) const
{
    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    if (driver == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    return driver->AsyncDmaJettyQuery(deviceId_, handle, dieId, functionId, jettyId);
}

void JettyPool::CreateCrossBoardJetty()
{
    std::lock_guard<std::mutex> lock(poolLock_);
    if (!ifHasCrossBoardJetty_) {
        JettyInfo d2dCrossBoardJetty;
        (void)CreateJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, JETTY_DEPTH_STANDARD, d2dCrossBoardJetty);
        ifHasCrossBoardJetty_ = true;
        RT_LOG(RT_LOG_INFO, "D2d Cross Board jetty created, device_id=%u.", deviceId_);
    }
}

void JettyPool::Clear()
{
    // jetty handle destroy by tsdrv
    std::lock_guard<std::mutex> lock(poolLock_);
    h2dJettyPool_.clear();
    d2dInBoardJettyPool_.clear();
    d2dCrossBoardJettyPool_.clear();
    directJettyList_.clear();

    Runtime* const rtInstance = Runtime::Instance();
    Driver* const driver =
        Runtime::IsProcessExiting(rtInstance) ? nullptr : rtInstance->driverFactory_.GetDriver(NPU_DRIVER);
    for (auto& jetty : dwqeJettyPool_) {
        if (driver != nullptr && jetty.currentPiAddr != nullptr) {
            (void)driver->DevMemFree(jetty.currentPiAddr, deviceId_);
            jetty.currentPiAddr = nullptr;
        }
    }
    dwqeJettyPool_.clear();
    RT_LOG(RT_LOG_INFO, "Jetty pool cleared, device_id=%u.", deviceId_);
}

bool JettyPool::FindJettyByState(JettyType type, JettyState state, JettyInfo*& jettyInfo)
{
    std::vector<JettyInfo>& pool = (type == JettyType::JETTY_TYPE_H2D_DWQE)     ? dwqeJettyPool_ :
                                   (type == JettyType::JETTY_TYPE_H2D)          ? h2dJettyPool_ :
                                   (type == JettyType::JETTY_TYPE_D2D_IN_BOARD) ? d2dInBoardJettyPool_ :
                                                                                  d2dCrossBoardJettyPool_;
    for (auto& jetty : pool) {
        if (jetty.state == state) {
            jettyInfo = &jetty;
            return true;
        }
    }
    return false;
}

bool JettyPool::FindJettyByHandle(uint64_t handle, JettyInfo*& jettyInfo)
{
    for (auto& jetty : h2dJettyPool_) {
        if (jetty.handle == handle) {
            jettyInfo = &jetty;
            return true;
        }
    }
    for (auto& jetty : d2dInBoardJettyPool_) {
        if (jetty.handle == handle) {
            jettyInfo = &jetty;
            return true;
        }
    }
    for (auto& jetty : d2dCrossBoardJettyPool_) {
        if (jetty.handle == handle) {
            jettyInfo = &jetty;
            return true;
        }
    }
    for (auto& jetty : directJettyList_) {
        if (jetty.handle == handle) {
            jettyInfo = &jetty;
            return true;
        }
    }
    for (auto& jetty : dwqeJettyPool_) {
        if (jetty.handle == handle) {
            jettyInfo = &jetty;
            return true;
        }
    }
    return false;
}

} // namespace runtime
} // namespace cce
