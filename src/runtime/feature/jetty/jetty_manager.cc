/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "jetty_pool.h"
#include "runtime/base.h"
#include "jetty_manager.h"
#include "npu_driver.hpp"
#include "common/internal_error_define.hpp"
#include "error_message_manage.hpp"
#include "runtime.hpp"
#include "context.hpp"
namespace cce {
namespace runtime {

JettyManager::JettyManager(uint32_t deviceId) : jettyPool_(std::make_unique<JettyPool>(deviceId))
{
    RT_LOG(RT_LOG_INFO, "JettyManager created for device_id=%u.", deviceId);
}

rtError_t JettyManager::PrepareDwqePiAddr(uint64_t handle, void*& piAddr)
{
    return jettyPool_->PrepareDwqePiAddr(handle, piAddr);
}

rtError_t JettyManager::PreAllocJetty(JettyType type, const std::vector<uint32_t>& depths)
{
    const rtError_t error = jettyPool_->PreAllocJetty(type, depths);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Reserve jetty for stream failed, type=%s(%d), retCode=%#x.",
        JettyTypeName(type), static_cast<int32_t>(type), error);
    return RT_ERROR_NONE;
}

rtError_t JettyManager::AllocJettyWithRetry(
    JettyType type, uint32_t depth, int32_t streamId, const Model* const excludeMdl, JettyInfo& jettyInfo)
{
    rtError_t error = jettyPool_->AllocJetty(type, depth, jettyInfo);
    if (error != RT_ERROR_JETTY_POOL_NO_RESOURCES) {
        return error;
    }

    Runtime* rt = Runtime::Instance();
    COND_RETURN_ERROR(rt == nullptr, RT_ERROR_INVALID_VALUE, "Runtime instance is null.");
    Context* curCtx = rt->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);

    rtError_t errorTmp = RT_ERROR_NONE;
    do {
        error = curCtx->CheckStatus();
        ERROR_RETURN(error, "context is aborted, status=%#x.", static_cast<uint32_t>(error));
        (void)PreAllocJetty(type, std::vector<uint32_t>{depth});
        error = jettyPool_->AllocJetty(type, depth, jettyInfo);
        COND_PROC(error != RT_ERROR_NONE, errorTmp = curCtx->TryRecycleModelJettyResource(excludeMdl, type));
        COND_RETURN_ERROR(
            (errorTmp != RT_ERROR_NONE), errorTmp, "release resource failed, stream_id=%u, retCode=%#x.", streamId,
            static_cast<uint32_t>(errorTmp));
        COND_PROC(error != RT_ERROR_NONE, (void)mmSleep(1U)); // sleep 1ms
    } while (((error != RT_ERROR_NONE)));

    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "jetty alloc failed, stream_id=%u, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t JettyManager::AllocDwqeJettyWithRetry(JettyType type, const Model* const excludeMdl, JettyInfo& jettyInfo)
{
    rtError_t error = jettyPool_->AllocJetty(type, JETTY_DEPTH_DWQE, jettyInfo);
    if (error != RT_ERROR_JETTY_POOL_NO_RESOURCES) {
        return error;
    }
    Runtime* const rt = Runtime::Instance();
    COND_RETURN_ERROR(rt == nullptr, RT_ERROR_INVALID_VALUE, "Runtime instance is null.");
    Context* const ctx = rt->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(ctx, RT_ERROR_CONTEXT_NULL);

    rtError_t errorTmp = RT_ERROR_NONE;
    do {
        error = ctx->CheckStatus();
        ERROR_RETURN(error, "context is aborted, status=%#x.", static_cast<uint32_t>(error));

        (void)PreAllocJetty(type, {JETTY_DEPTH_DWQE});
        error = jettyPool_->AllocJetty(type, JETTY_DEPTH_DWQE, jettyInfo);
        COND_PROC(error != RT_ERROR_NONE, errorTmp = ctx->TryRecycleModelJettyResource(excludeMdl, type));
        COND_RETURN_ERROR(
            errorTmp != RT_ERROR_NONE, errorTmp,
            "Failed to recycle Jetty during DWQE allocation, type=%s(%d), retCode=%#x.", JettyTypeName(type),
            static_cast<int32_t>(type), static_cast<uint32_t>(errorTmp));
        COND_PROC(error != RT_ERROR_NONE, (void)mmSleep(1U));
    } while (error != RT_ERROR_NONE);

    return RT_ERROR_NONE;
}

rtError_t JettyManager::BindJettyForStream(int32_t streamId, const Model* const excludeMdl, JettyType type)
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    StreamJettyContext* jettyCtx = GetStreamJettyContext(streamId, type);
    if (jettyCtx == nullptr || jettyCtx->jettyHandleList.empty()) {
        RT_LOG(
            RT_LOG_ERROR, "GetStreamJettyContext failed, stream_id=%d, type=%s(%d).", streamId, JettyTypeName(type),
            static_cast<int32_t>(type));
        return RT_ERROR_INVALID_VALUE;
    }
    const bool isNormalModel = jettyCtx->modelType == ModelType::RT_MODEL_NORMAL;
    for (auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
        if (jettyHandleInfo.second != 0ULL) {
            continue; // 已有绑定，不重复申请
        }
        JettyInfo jettyInfo = {};
        const uint32_t depth = jettyHandleInfo.first;
        rtError_t error = RT_ERROR_NONE;
        if (isNormalModel) {
            // GE 在加载时已预申请，池中无空闲队列时直接报错
            error = jettyPool_->AllocJetty(type, depth, jettyInfo);
        } else if (jettyCtx->jettyType == JettyType::JETTY_TYPE_H2D_DWQE) {
            error = AllocDwqeJettyWithRetry(type, excludeMdl, jettyInfo);
            ERROR_RETURN_MSG_INNER(
                error, "Alloc DWQE jetty failed, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
        } else {
            error = AllocJettyWithRetry(type, depth, streamId, excludeMdl, jettyInfo);
        }
        ERROR_RETURN_MSG_INNER(
            error, "Acquire jetty failed, stream_id=%d, type=%s(%d), depth=%u, retCode=%#x.", streamId,
            JettyTypeName(type), static_cast<int32_t>(type), depth, error);
        jettyHandleInfo.second = jettyInfo.handle;
    }
    RT_LOG(
        RT_LOG_INFO, "Bind jetty for stream success, stream_id=%d, type=" RT_ENUM_LOG_FORMAT("%d") ".", streamId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)));
    return RT_ERROR_NONE;
}

rtError_t JettyManager::UnbindJettyForStream(
    int32_t streamId, JettyType type, std::pair<uint32_t, uint64_t>& jettyHandleInfo)
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    if (jettyHandleInfo.second == 0ULL) {
        return RT_ERROR_NONE;
    }

    const rtError_t error = jettyPool_->FreeJettyLazy(jettyHandleInfo.second);
    ERROR_RETURN_MSG_INNER(
        error, "Unbind jetty for stream failed, stream_id=%d, type=%s(%d), retCode=%#x.", streamId, JettyTypeName(type),
        static_cast<int32_t>(type), error);

    jettyHandleInfo.second = 0ULL;
    RT_LOG(
        RT_LOG_INFO, "Unbind jetty for stream success, stream_id=%d, type=" RT_ENUM_LOG_FORMAT("%d") ".", streamId,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)));
    return RT_ERROR_NONE;
}

rtError_t JettyManager::CheckJettyResourcesForCaptureModel(const Model* model)
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);

    // Capture 可以回收其他 Capture 图的 Jetty 队列，但无法回收 GE 图持有的 Jetty 队列
    std::map<std::pair<JettyType, uint32_t>, uint32_t> normalModelJettyCounts;
    for (const auto& entry : streamJettyContexts_) {
        const auto& ctx = entry.second;
        if (ctx == nullptr || ctx->modelType != ModelType::RT_MODEL_NORMAL) {
            continue;
        }
        for (const auto& jetty : ctx->jettyHandleList) {
            if (jetty.second != 0ULL) {
                ++normalModelJettyCounts[{ctx->jettyType, jetty.first}];
            }
        }
    }

    const auto streams = model->StreamList_();
    constexpr JettyType jettyTypes[] = {
        JettyType::JETTY_TYPE_H2D, JettyType::JETTY_TYPE_D2D_IN_BOARD, JettyType::JETTY_TYPE_D2D_CROSS_BOARD};
    for (const JettyType type : jettyTypes) {
        std::map<uint32_t, uint32_t> requiredJettyCounts; // key：Jetty 深度；value：整张图在当前方向需要的 Jetty 数量

        // 1.先汇总当前方向下，所有 stream 的需求
        for (Stream* stream : streams) {
            if (stream == nullptr) {
                continue;
            }
            const StreamJettyContext* jettyCtx = GetStreamJettyContext(stream->Id_(), type);
            if (jettyCtx == nullptr || jettyCtx->filledWqeCount == 0U) {
                continue;
            }
            for (const auto& jettyHandleInfo : jettyCtx->jettyHandleList) {
                ++requiredJettyCounts[jettyHandleInfo.first];
            }
        }

        // 2.按方向和深度检查可用队列，排除 GE 图独占的资源。
        for (const auto& depthCount : requiredJettyCounts) {
            const uint32_t depth = depthCount.first;
            const uint32_t requiredCount = depthCount.second;
            const uint32_t poolCount = jettyPool_->GetJettyCount(type, depth);
            const uint32_t availableCount = poolCount - normalModelJettyCounts[{type, depth}];
            if (availableCount < requiredCount) {
                RT_LOG(
                    RT_LOG_ERROR,
                    "Insufficient jetty resources for model, "
                    "model_id=%u, type=" RT_ENUM_LOG_FORMAT("%d") ", depth=%u, "
                                                                  "required_count=%u, available_count=%u",
                    model->Id_(), RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)), depth,
                    requiredCount, availableCount);
                RT_LOG_OUTER_MSG_IMPL(
                    ErrorCode::EE1023, "Alloc copy resource", "Too many streams with asynchronous copy tasks");
                return RT_ERROR_JETTY_POOL_NO_RESOURCES;
            }
        }
    }

    return RT_ERROR_NONE;
}

rtError_t JettyManager::FreeJettyByHandle(uint64_t handle, JettyType type) const
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    if (handle == 0ULL) {
        return RT_ERROR_NONE;
    }
    const rtError_t error = jettyPool_->FreeJetty(handle, type);
    ERROR_RETURN_MSG_INNER(
        error, "Release jetty by handle failed, handle=%" PRIu64 ", type=%s(%d), retCode=%#x.", handle,
        JettyTypeName(type), static_cast<int32_t>(type), error);
    RT_LOG(
        RT_LOG_INFO, "Release jetty by handle success, handle=%" PRIu64 ", type=" RT_ENUM_LOG_FORMAT("%d") ".", handle,
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), JettyTypeToString(type)));
    return RT_ERROR_NONE;
}

rtError_t JettyManager::ResetJettyForSnapshotRestore()
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    jettyPool_->Clear();
    for (auto& entry : streamJettyContexts_) {
        StreamJettyContext* jettyCtx = entry.second.get();
        if (jettyCtx == nullptr) {
            continue;
        }
        for (auto& handle : jettyCtx->jettyHandleList) {
            handle.second = 0ULL;
        }
        for (auto& taskRecord : jettyCtx->taskWqeRecords) {
            taskRecord.second.jettySlices.clear();
        }
    }
    RT_LOG(RT_LOG_INFO, "Reset jetty for snapshot restore, context_num=%zu.", streamJettyContexts_.size());
    return RT_ERROR_NONE;
}

rtError_t JettyManager::GetJettyInfoByHandle(uint64_t jettyHandle, JettyInfo& jettyInfo)
{
    return jettyPool_->GetJettyInfoByHandle(jettyHandle, jettyInfo);
}

StreamJettyContext* JettyManager::GetOrCreateStreamJettyContext(const Stream* stream, JettyType type)
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    const int32_t streamId = static_cast<int32_t>(stream->Id_());
    auto key = std::make_pair(static_cast<uint32_t>(streamId), type);
    auto it = streamJettyContexts_.find(key);
    if (it != streamJettyContexts_.end()) {
        return it->second.get();
    }

    auto jettyContext = std::make_unique<StreamJettyContext>();
    NULL_PTR_RETURN(jettyContext, nullptr);
    jettyContext->jettyType = type;
    const Model* const model = stream->Model_();
    if (model != nullptr) {
        jettyContext->modelType = model->GetModelType();
    }

    StreamJettyContext* jettyCtx = jettyContext.get();
    streamJettyContexts_[key] = std::move(jettyContext);

    RT_LOG(
        RT_LOG_INFO, "Create jetty context, stream_id=%d, type=%s(%d).", streamId, JettyTypeName(type),
        static_cast<int32_t>(type));
    return jettyCtx;
}

StreamJettyContext* JettyManager::GetStreamJettyContext(int32_t streamId, JettyType type) const
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    auto key = std::make_pair(static_cast<uint32_t>(streamId), type);
    auto it = streamJettyContexts_.find(key);
    if (it != streamJettyContexts_.end()) {
        return it->second.get();
    }
    return nullptr;
}

rtError_t JettyManager::ChangeStreamJettyContextType(int32_t streamId, JettyType oldType, JettyType newType)
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    const auto oldKey = std::make_pair(static_cast<uint32_t>(streamId), oldType);
    const auto newKey = std::make_pair(static_cast<uint32_t>(streamId), newType);

    const auto oldIt = streamJettyContexts_.find(oldKey);
    COND_RETURN_ERROR(
        oldIt == streamJettyContexts_.end(), RT_ERROR_INVALID_VALUE,
        "Source jetty context not found, stream_id=%d, type=%s(%d).", streamId, JettyTypeName(oldType),
        static_cast<int32_t>(oldType));

    auto node = streamJettyContexts_.extract(oldKey);
    node.key() = newKey;
    node.mapped()->jettyType = newType;
    streamJettyContexts_.insert(std::move(node));
    return RT_ERROR_NONE;
}

void JettyManager::DeleteStreamJettyContext(int32_t streamId, JettyType type)
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    auto key = std::make_pair(static_cast<uint32_t>(streamId), type);
    auto it = streamJettyContexts_.find(key);
    if (it != streamJettyContexts_.end()) {
        (void)streamJettyContexts_.erase(it);
    }
}

void JettyManager::CreateCrossBoardJetty() { jettyPool_->CreateCrossBoardJetty(); }

void JettyManager::Clear()
{
    std::lock_guard<std::recursive_mutex> lock(managerLock_);
    streamJettyContexts_.clear();
}

} // namespace runtime
} // namespace cce
