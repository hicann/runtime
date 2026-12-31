/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_JETTY_MANAGER_H__
#define __CCE_RUNTIME_JETTY_MANAGER_H__

#include <map>
#include <utility>
#include <mutex>
#include <memory>
#include "jetty_pool.h"
#include "stream_jetty_context.h"
#include "capture_model.hpp"

namespace cce {
namespace runtime {

class JettyManager {
public:
    explicit JettyManager(uint32_t deviceId);
    ~JettyManager() { Clear(); }

    /**
     * @brief 获取并初始化 DWQE Jetty 的 current PI 设备地址
     * @param handle DWQE Jetty 句柄
     * @param piAddr 输出参数，返回 current PI 设备地址
     * @return rtError_t 错误码
     */
    rtError_t PrepareDwqePiAddr(uint64_t handle, void*& piAddr);

    /**
     * @brief 为流预留 Jetty(Capture 阶段使用)
     * @param type Jetty 类型
     * @return rtError_t 错误码
     */
    rtError_t PreAllocJetty(JettyType type, const std::vector<uint32_t>& depths);

    /**
     * @brief 绑定 Jetty 到流(Graph Reply 阶段使用)
     * @param streamId 流 ID
     * @param excludeMdl model
     * @param type Jetty 类型
     * @return rtError_t 错误码
     */
    rtError_t BindJettyForStream(int32_t streamId, const Model* const excludeMdl, JettyType type);

    /**
     * @brief 解绑 Jetty 从流
     * @param streamId 流 ID
     * @param type Jetty 类型
     * @param jettyHandleInfo context 中的原始列表项，解绑成功后将 handle 清零
     * @return rtError_t 错误码
     */
    rtError_t UnbindJettyForStream(int32_t streamId, JettyType type, std::pair<uint32_t, uint64_t>& jettyHandleInfo);

    /**
     * @brief 检查池内资源数量是否满足整张模型的 Jetty 需求
     * @param model 模型对象
     * @return rtError_t 错误码
     */
    rtError_t CheckJettyResourcesForCaptureModel(const Model* model);

    /**
     * @brief 根据 handle 直接释放 Jetty（不依赖 context）
     * @param handle 待销毁的 Jetty 句柄
     * @param type Jetty 类型
     * @return rtError_t 错误码
     */
    rtError_t FreeJettyByHandle(uint64_t handle, JettyType type) const;

    /**
     * @brief 重置 snapshot restore 前遗留的 Jetty 状态，保留 WQE 元数据
     * @return rtError_t 错误码
     */
    rtError_t ResetJettyForSnapshotRestore();

    /**
     * @brief 根据 handle 获取 Jetty 信息
     * @param jettyHandle Jetty handle
     * @param jettyInfo 输出参数，返回 Jetty 信息
     * @return rtError_t 错误码
     */
    rtError_t GetJettyInfoByHandle(uint64_t jettyHandle, JettyInfo& jettyInfo);

    /**
     * @brief 获取或创建流的 Capture Jetty 上下文
     * @param stream 流
     * @param type Jetty 类型
     * @return StreamJettyContext* 上下文指针
     */
    StreamJettyContext* GetOrCreateStreamJettyContext(const Stream* stream, JettyType type);

    /**
     * @brief 获取流的 Capture Jetty 上下文(只读，不创建)
     * @param streamId 流 ID
     * @param type Jetty 类型
     * @return StreamJettyContext* 上下文指针，不存在返回 nullptr
     */
    StreamJettyContext* GetStreamJettyContext(int32_t streamId, JettyType type) const;

    /**
     * @brief 迁移流的 Jetty 上下文到新的 Jetty 类型
     * @param streamId 流 ID
     * @param oldType 当前 Jetty 类型
     * @param newType 目标 Jetty 类型
     * @return rtError_t 错误码
     */
    rtError_t ChangeStreamJettyContextType(int32_t streamId, JettyType oldType, JettyType newType);

    /**
     * @brief 销毁流的 Capture Jetty 上下文
     * @param streamId 流 ID
     * @param type Jetty 类型
     */
    void DeleteStreamJettyContext(int32_t streamId, JettyType type);

    /**
     * @brief 创建wqe之前需要先创建jetty
     */
    void CreateCrossBoardJetty();

    /**
     * @brief 清空所有 Jetty
     */
    void Clear();

private:
    std::unique_ptr<JettyPool> jettyPool_;
    std::map<std::pair<uint32_t, JettyType>, std::unique_ptr<StreamJettyContext>> streamJettyContexts_;
    mutable std::recursive_mutex managerLock_;

    rtError_t AllocJettyWithRetry(
        JettyType type, uint32_t depth, int32_t streamId, const Model* const excludeMdl, JettyInfo& jettyInfo);
    rtError_t AllocDwqeJettyWithRetry(JettyType type, const Model* const excludeMdl, JettyInfo& jettyInfo);
};

} // namespace runtime
} // namespace cce

#endif
