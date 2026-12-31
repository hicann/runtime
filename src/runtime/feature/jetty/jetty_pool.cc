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
    // 三个方向共享 994 个普通额度和 30 个按规格预留的额度。
    h2dJettyPool_.reserve(JETTY_POOL_H2D_AND_D2D_MAX_SIZE);
    d2dInBoardJettyPool_.reserve(JETTY_POOL_H2D_AND_D2D_MAX_SIZE);
    d2dCrossBoardJettyPool_.reserve(JETTY_POOL_H2D_AND_D2D_MAX_SIZE);
    // tsdrv约束, 必须device申请过jetty,才能create
    JettyInfo h2dJetty = {};
    (void)CreateJetty(JettyType::JETTY_TYPE_H2D, JETTY_DEPTH_STANDARD, h2dJetty);
    JettyInfo d2dInBoardJetty = {};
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

std::vector<JettyInfo>* JettyPool::GetJettyPool(JettyType type)
{
    switch (type) {
        case JettyType::JETTY_TYPE_H2D:
            return &h2dJettyPool_;
        case JettyType::JETTY_TYPE_D2D_IN_BOARD:
            return &d2dInBoardJettyPool_;
        case JettyType::JETTY_TYPE_D2D_CROSS_BOARD:
            return &d2dCrossBoardJettyPool_;
        case JettyType::JETTY_TYPE_H2D_DWQE:
            return &dwqeJettyPool_;
        default:
            RT_LOG(
                RT_LOG_ERROR, "Invalid jetty type=" RT_ENUM_LOG_FORMAT("%d") ".",
                RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)));
            return nullptr;
    }
}

rtError_t JettyPool::PreAllocJetty(JettyType type, const std::vector<uint32_t>& depths)
{
    if (depths.empty()) {
        return RT_ERROR_NONE;
    }

    std::lock_guard<std::mutex> lock(poolLock_);
    for (const uint32_t depth : depths) {
        const rtError_t error = (type == JettyType::JETTY_TYPE_H2D_DWQE) ? PreAllocDWQEJetty(type, depth) :
                                                                           PreAllocNormalJetty(type, depth);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "PreAlloc jetty failed, device_id=%u, type=%s(%d), depth=%u, retCode=%#x.",
            deviceId_, JettyTypeName(type), static_cast<int32_t>(type), depth, error);
    }

    return RT_ERROR_NONE;
}

rtError_t JettyPool::PreAllocNormalJetty(JettyType type, uint32_t depth)
{
    std::vector<JettyInfo>* const poolPtr = GetJettyPool(type);
    NULL_PTR_RETURN(poolPtr, RT_ERROR_INVALID_VALUE);

    const size_t poolSize = h2dJettyPool_.size() + d2dInBoardJettyPool_.size() + d2dCrossBoardJettyPool_.size();
    // 超过Jetty池中最大上限不报错，等模型执行时尝试回收复用
    if (poolSize >= JETTY_POOL_H2D_AND_D2D_MAX_SIZE) {
        RT_LOG(
            RT_LOG_DEBUG, "Jetty pool exhausted, device_id=%u, type=%s(%d).", deviceId_, JettyTypeName(type),
            static_cast<int32_t>(type));
        return RT_ERROR_NONE;
    }

    // 如果非预留Jetty资源达到上限，则使用预留Jetty
    ReservedJettyStatus* const reservedStatus = GetReservedJettyStatus(type, depth);
    const bool useReserveJetty = GetNormalNonReservedJettyCount() >= JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE;
    if (useReserveJetty) {
        NULL_PTR_RETURN(reservedStatus, RT_ERROR_INVALID_VALUE);
        if (reservedStatus->created) {
            return RT_ERROR_NONE;
        }
    }

    JettyInfo newJetty = {};
    const rtError_t error = CreateJetty(type, depth, newJetty);
    ERROR_RETURN_MSG_INNER(
        error, "Create jetty failed, device_id=%u, type=%s(%d), depth=%u, retCode=%#x.", deviceId_, JettyTypeName(type),
        static_cast<int32_t>(type), depth, error);

    poolPtr->push_back(newJetty);
    if (useReserveJetty) {
        reservedStatus->created = true;
        reservedStatus->state = JettyState::FREE;
    }
    RT_LOG(
        RT_LOG_INFO, "Create normal jetty (FREE), device_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ", jetty_id=%u.",
        deviceId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), newJetty.jettyId);
    return RT_ERROR_NONE;
}

rtError_t JettyPool::PreAllocDWQEJetty(JettyType type, uint32_t depth)
{
    std::vector<JettyInfo>* const poolPtr = GetJettyPool(type);
    NULL_PTR_RETURN(poolPtr, RT_ERROR_INVALID_VALUE);

    if (poolPtr->size() >= JETTY_POOL_DWQE_MAX_SIZE) {
        RT_LOG(
            RT_LOG_DEBUG, "DWQE jetty pool exhausted, device_id=%u, type=%s(%d), max_size=%u.", deviceId_,
            JettyTypeName(type), static_cast<int32_t>(type), JETTY_POOL_DWQE_MAX_SIZE);
        return RT_ERROR_NONE;
    }

    JettyInfo newJetty = {};
    const rtError_t error = CreateJetty(type, depth, newJetty);
    ERROR_RETURN_MSG_INNER(
        error, "Create DWQE jetty failed, device_id=%u, type=%s(%d), depth=%u, retCode=%#x.", deviceId_,
        JettyTypeName(type), static_cast<int32_t>(type), depth, error);

    poolPtr->push_back(newJetty);
    RT_LOG(
        RT_LOG_INFO,
        "Create DWQE jetty (FREE), device_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ", depth=%u, jetty_id=%u.", deviceId_,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), depth, newJetty.jettyId);
    return RT_ERROR_NONE;
}

rtError_t JettyPool::FreeJetty(uint64_t handle, JettyType type)
{
    std::lock_guard<std::mutex> lock(poolLock_);

    Driver* const driver = Runtime::Instance()->driverFactory_.GetDriver(NPU_DRIVER);
    if (driver == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }

    std::vector<JettyInfo>* const poolPtr = GetJettyPool(type);
    NULL_PTR_RETURN(poolPtr, RT_ERROR_INVALID_VALUE);

    std::vector<JettyInfo>& pool = *poolPtr;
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
            if (type != JettyType::JETTY_TYPE_H2D_DWQE) {
                RefreshReserveState(it->type, it->depth, false);
            }
            (void)pool.erase(it);
            return RT_ERROR_NONE;
        }
    }
    return RT_ERROR_INVALID_VALUE;
}

rtError_t JettyPool::AllocJetty(JettyType type, uint32_t depth, JettyInfo& jettyInfo)
{
    std::lock_guard<std::mutex> lock(poolLock_);
    JettyInfo* freeJetty = nullptr;
    // 优先查找jetty pool中是否存在空闲jetty，如不存在且jetty pool池子已满，则使用预留jetty
    if (!FindJettyByState(type, depth, JettyState::FREE, freeJetty)) {
        RT_LOG(
            RT_LOG_WARNING, "No free jetty available, device_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ", depth=%u.",
            deviceId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), depth);
        return RT_ERROR_JETTY_POOL_NO_RESOURCES;
    }
    // 无论是预留或非预留Jetty，都在pool中，找到即可绑定使用
    freeJetty->state = JettyState::BOUND;
    jettyInfo = *freeJetty;

    if (type == JettyType::JETTY_TYPE_H2D_DWQE) {
        return RT_ERROR_NONE;
    }

    // 如果池中没有free的jetty，则使用预留jetty，刷新预留Jetty状态
    ReservedJettyStatus* const reservedStatus = GetReservedJettyStatus(type, depth);
    if (reservedStatus != nullptr && reservedStatus->created) {
        JettyInfo* remainingFreeJetty = nullptr;
        reservedStatus->state =
            FindJettyByState(type, depth, JettyState::FREE, remainingFreeJetty) ? JettyState::FREE : JettyState::BOUND;
    }
    RT_LOG(
        RT_LOG_INFO, "Acquire jetty (FREE->BOUND), device_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ", jetty_id=%u.",
        deviceId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), jettyInfo.jettyId);
    return RT_ERROR_NONE;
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
    RefreshReserveState(jetty->type, jetty->depth, true);
    RT_LOG(RT_LOG_INFO, "Mark jetty free success, device_id=%u, jetty_id=%u.", deviceId_, jetty->jettyId);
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

uint32_t JettyPool::GetJettyCount(JettyType type, uint32_t depth)
{
    std::lock_guard<std::mutex> lock(poolLock_);

    uint32_t jettyCount = 0U;
    const std::vector<JettyInfo>* const poolPtr = GetJettyPool(type);
    if (poolPtr == nullptr) {
        return 0U;
    }
    for (const JettyInfo& jettyInfo : *poolPtr) {
        if (jettyInfo.depth == depth) {
            ++jettyCount;
        }
    }
    return jettyCount;
}

void JettyPool::CreateCrossBoardJetty()
{
    std::lock_guard<std::mutex> lock(poolLock_);
    if (!ifHasCrossBoardJetty_) {
        JettyInfo d2dCrossBoardJetty;
        const rtError_t error =
            CreateJetty(JettyType::JETTY_TYPE_D2D_CROSS_BOARD, JETTY_DEPTH_STANDARD, d2dCrossBoardJetty);
        COND_RETURN_VOID(error != RT_ERROR_NONE, "Create cross-board jetty failed, retCode=%#x.", error);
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
    h2dReserveJetty_ = {};
    d2dInBoardReserveJetty_ = {};
    d2dCrossBoardReserveJetty_ = {};
    ifHasCrossBoardJetty_ = false;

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

bool JettyPool::FindJettyByState(JettyType type, uint32_t depth, JettyState state, JettyInfo*& jettyInfo)
{
    std::vector<JettyInfo>* const poolPtr = GetJettyPool(type);
    if (poolPtr == nullptr) {
        return false;
    }

    for (auto& jetty : *poolPtr) {
        if (jetty.depth == depth && jetty.state == state) {
            jettyInfo = &jetty;
            return true;
        }
    }
    return false;
}

bool JettyPool::FindJettyByHandle(uint64_t handle, JettyInfo*& jettyInfo)
{
    jettyInfo = nullptr;
    std::vector<JettyInfo>* const pools[] = {
        &h2dJettyPool_, &d2dInBoardJettyPool_, &d2dCrossBoardJettyPool_, &dwqeJettyPool_};

    for (std::vector<JettyInfo>* pool : pools) {
        for (JettyInfo& jetty : *pool) {
            if (jetty.handle == handle) {
                jettyInfo = &jetty;
                return true;
            }
        }
    }
    return false;
}

ReservedJettyStatus* JettyPool::GetReservedJettyStatus(JettyType type, uint32_t depth)
{
    const auto depthIt = std::find(RESERVED_JETTY_DEPTHS.begin(), RESERVED_JETTY_DEPTHS.end(), depth);
    if (depthIt == RESERVED_JETTY_DEPTHS.end()) {
        return nullptr;
    }
    const size_t index = static_cast<size_t>(std::distance(RESERVED_JETTY_DEPTHS.begin(), depthIt));
    switch (type) {
        case JettyType::JETTY_TYPE_H2D:
            return &h2dReserveJetty_[index];
        case JettyType::JETTY_TYPE_D2D_IN_BOARD:
            return &d2dInBoardReserveJetty_[index];
        case JettyType::JETTY_TYPE_D2D_CROSS_BOARD:
            return &d2dCrossBoardReserveJetty_[index];
        default:
            return nullptr;
    }
}

void JettyPool::RefreshReserveState(JettyType type, uint32_t depth, bool isFreeLazy)
{
    ReservedJettyStatus* const status = GetReservedJettyStatus(type, depth);
    if (status == nullptr || !status->created) {
        return;
    }
    if (isFreeLazy) {
        status->state = JettyState::FREE;
    } else {
        *status = {};
    }
}

uint32_t JettyPool::GetNormalNonReservedJettyCount() const
{
    const uint32_t totalCount =
        static_cast<uint32_t>(h2dJettyPool_.size() + d2dInBoardJettyPool_.size() + d2dCrossBoardJettyPool_.size());

    uint32_t reservedCount = 0U;
    for (uint32_t i = 0U; i < JETTY_DEPTH_COUNT; ++i) {
        if (h2dReserveJetty_[i].created) {
            ++reservedCount;
        }
        if (d2dInBoardReserveJetty_[i].created) {
            ++reservedCount;
        }
        if (d2dCrossBoardReserveJetty_[i].created) {
            ++reservedCount;
        }
    }

    return totalCount - reservedCount;
}

} // namespace runtime
} // namespace cce
