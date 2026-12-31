/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_JETTY_POOL_H__
#define __CCE_RUNTIME_JETTY_POOL_H__

#include "common/enum_log.hpp"
#include "runtime/base.h"
#include <array>
#include <cstdint>
#include <vector>
#include <mutex>
#include "base.hpp"
#include "drv/driver.hpp"

namespace cce {
namespace runtime {

constexpr uint32_t JETTY_POOL_DWQE_MAX_SIZE = 1024U;
constexpr uint32_t JETTY_DEPTH_DWQE = 64U;

constexpr uint32_t JETTY_POOL_H2D_AND_D2D_MAX_SIZE = 1024U; // H2D D2D D2D_CROSS共用1024个jetty
constexpr uint32_t JETTY_DEPTH_STANDARD = 2048U;
constexpr uint32_t JETTY_DEPTH_COUNT = 10U;                 // 64 128 256 512 1k 2k 4k 8k 16k 32k
constexpr uint32_t JETTY_POOL_RESERVED_SIZE = 3 * JETTY_DEPTH_COUNT;
constexpr uint32_t JETTY_POOL_NORMAL_ORDINARY_MAX_SIZE =
    JETTY_POOL_H2D_AND_D2D_MAX_SIZE - JETTY_POOL_RESERVED_SIZE; // 994

enum class JettyType : uint8_t {
    JETTY_TYPE_H2D = 0, // NORMAL
    JETTY_TYPE_D2D_IN_BOARD = 1,
    JETTY_TYPE_D2D_CROSS_BOARD = 2,
    JETTY_TYPE_H2D_DWQE = 3,
    JETTY_TYPE_MAX
};
RT_ENUM_LOG_DECLARE(JettyTypeToString, const JettyType)

constexpr JettyType MODEL_JETTY_TYPES[] = {
    JettyType::JETTY_TYPE_H2D,
    JettyType::JETTY_TYPE_D2D_IN_BOARD,
    JettyType::JETTY_TYPE_D2D_CROSS_BOARD,
    JettyType::JETTY_TYPE_H2D_DWQE,
};

static inline const char* JettyTypeName(const JettyType type)
{
    switch (type) {
        case JettyType::JETTY_TYPE_H2D:
            return "JETTY_TYPE_H2D";
        case JettyType::JETTY_TYPE_D2D_IN_BOARD:
            return "JETTY_TYPE_D2D_IN_BOARD";
        case JettyType::JETTY_TYPE_D2D_CROSS_BOARD:
            return "JETTY_TYPE_D2D_CROSS_BOARD";
        case JettyType::JETTY_TYPE_H2D_DWQE:
            return "JETTY_TYPE_H2D_DWQE";
        case JettyType::JETTY_TYPE_MAX:
            return "JETTY_TYPE_MAX";
        default:
            return "UNKNOWN";
    }
}

enum class JettyState : uint8_t { FREE = 0, BOUND };

struct JettyInfo {
    uint64_t handle = 0ULL;
    uint32_t dieId = 0U;
    uint32_t functionId = 0U;
    uint32_t jettyId = 0U;
    uint32_t depth = 0U;
    JettyType type = JettyType::JETTY_TYPE_MAX;
    JettyState state = JettyState::FREE;
    void* currentPiAddr = nullptr; // only for DWQE Jetty
};

struct ReservedJettyStatus {
    bool created = false;
    JettyState state = JettyState::FREE;
};

class JettyPool {
public:
    explicit JettyPool(uint32_t deviceId);
    ~JettyPool();

    /**
     * @brief 创建 jetty 并放入 pool（状态为 FREE）
     * @param type Jetty 类型
     * @return rtError_t 错误码
     */
    rtError_t PreAllocJetty(JettyType type, const std::vector<uint32_t>& depths);

    /**
     * @brief 释放 Jetty（销毁并移除）
     * @param handle 待销毁的 Jetty 句柄
     * @param type Jetty 类型（仅 POOLED 模式使用）
     * @return rtError_t 错误码
     */
    rtError_t FreeJetty(uint64_t handle, JettyType type);

    /**
     * @brief 获取 FREE jetty 并标记为 BOUND（用于 Graph Reply 阶段绑定）
     * @param type Jetty 类型
     * @param jettyInfo 输出参数，返回 Jetty 信息
     * @return rtError_t 错误码
     */
    rtError_t AllocJetty(JettyType type, uint32_t depth, JettyInfo& jettyInfo);

    /**
     * @brief 标记 Jetty 为空闲
     * @param handle Jetty 句柄
     * @return rtError_t 错误码
     */
    rtError_t FreeJettyLazy(uint64_t handle);

    /**
     * @brief 获取并初始化 DWQE Jetty 的 current PI 设备地址
     * @param handle DWQE Jetty 句柄
     * @param piAddr 输出参数，返回 current PI 设备地址
     * @return rtError_t 错误码
     */
    rtError_t PrepareDwqePiAddr(uint64_t handle, void*& piAddr);

    /**
     * @brief 查询 Jetty 信息
     * @param handle Jetty 句柄
     * @param dieId 输出参数，返回 DIE ID
     * @param functionId 输出参数，返回函数 ID
     * @param jettyId 输出参数，返回 Jetty ID
     * @return rtError_t 错误码
     */
    rtError_t GetJettyInfo(uint64_t handle, uint32_t& dieId, uint32_t& functionId, uint32_t& jettyId) const;

    /**
     * @brief 查询指定方向、深度的实际 Jetty 数量，包含 FREE 和 BOUND
     */
    uint32_t GetJettyCount(JettyType type, uint32_t depth);

    /**
     * @brief 根据句柄查找 Jetty 信息(适用于全部类型)
     * @param handle Jetty 句柄
     * @param jettyInfo 输出参数，返回 Jetty 信息指针
     * @return bool 是否找到
     */
    bool FindJettyByHandle(uint64_t handle, JettyInfo*& jettyInfo);

    /**
     * @brief 根据句柄查找 Jetty 信息并拷贝(线程安全，内部持有 poolLock_)
     * @param handle Jetty 句柄
     * @param jettyInfo 输出参数，返回 Jetty 信息副本
     * @return rtError_t 错误码
     */
    rtError_t GetJettyInfoByHandle(uint64_t handle, JettyInfo& jettyInfo);

    /**
     * @brief 创建wqe之前需要先创建jetty
     */
    void CreateCrossBoardJetty();

    /**
     * @brief 清空 JettyPool
     */
    void Clear();

private:
    static constexpr std::array<uint32_t, JETTY_DEPTH_COUNT> RESERVED_JETTY_DEPTHS = {
        64U, 128U, 256U, 512U, 1024U, 2048U, 4096U, 8192U, 16384U, 32768U};
    rtError_t CreateJetty(JettyType type, uint32_t depth, JettyInfo& jettyInfo) const;
    // 调用方持有 poolLock_，这里只选择资源池。
    std::vector<JettyInfo>* GetJettyPool(JettyType type);
    bool FindJettyByState(JettyType type, uint32_t depth, JettyState state, JettyInfo*& jettyInfo);

    uint32_t deviceId_{0U};
    std::vector<JettyInfo> h2dJettyPool_;
    std::vector<JettyInfo> d2dInBoardJettyPool_;
    std::vector<JettyInfo> d2dCrossBoardJettyPool_;
    std::vector<JettyInfo> dwqeJettyPool_;
    std::array<ReservedJettyStatus, JETTY_DEPTH_COUNT> h2dReserveJetty_{};
    std::array<ReservedJettyStatus, JETTY_DEPTH_COUNT> d2dInBoardReserveJetty_{};
    std::array<ReservedJettyStatus, JETTY_DEPTH_COUNT> d2dCrossBoardReserveJetty_{};
    std::mutex poolLock_;
    bool ifHasCrossBoardJetty_{false};

    ReservedJettyStatus* GetReservedJettyStatus(JettyType type, uint32_t depth);
    void RefreshReserveState(JettyType type, uint32_t depth, bool isFreeLazy);
    uint32_t GetNormalNonReservedJettyCount() const;
    rtError_t PreAllocNormalJetty(JettyType type, uint32_t depth);
    rtError_t PreAllocDWQEJetty(JettyType type, uint32_t depth);
};
} // namespace runtime
} // namespace cce

#endif
