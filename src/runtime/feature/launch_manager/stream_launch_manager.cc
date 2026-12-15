/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "stream_launch_manager.hpp"

#include <memory>
#include <new>
#include <string>
#include "context.hpp"
#include "error_message_manage.hpp"
#include "runtime.hpp"
#include "stream.hpp"

namespace cce {
namespace runtime {
constexpr uint32_t LAUNCH_BLOCKING_UNSUPPORTED_STREAM_FLAGS =
    RT_STREAM_PERSISTENT | RT_STREAM_AICPU | RT_STREAM_FORBIDDEN_DEFAULT | RT_STREAM_CP_PROCESS_USE;

static std::string LaunchBlockingModeToString(const uint32_t mode)
{
    switch (mode) {
        case RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV:
            return "CTRL_BY_ENV(0)";
        case RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING:
            return "NON_BLOCKING(1)";
        case RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING:
            return "BLOCKING(2)";
        default:
            return RtFmtMsg("UNKNOWN(%u)", mode);
    }
}

StreamLaunchManager::StreamLaunchManager()
    : mode_(RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV), nonBlockingActiveNum_(0U)
{}

rtError_t StreamLaunchManager::GetOrCreateLaunchManager(Stream* const stm, StreamLaunchManager*& launchManager)
{
    launchManager = stm->launchManager_.Value();
    if (launchManager != nullptr) {
        return RT_ERROR_NONE;
    }

    // Concurrent first callers may allocate together; only the CAS winner installs the manager.
    std::unique_ptr<StreamLaunchManager> candidate(new (std::nothrow) StreamLaunchManager());
    COND_RETURN_AND_MSG_OUTER(
        candidate == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(StreamLaunchManager), "new");
    if (stm->launchManager_.CompareExchange(nullptr, candidate.get())) {
        launchManager = candidate.release();
    } else {
        launchManager = stm->launchManager_.Value();
    }
    return RT_ERROR_NONE;
}

void StreamLaunchManager::ReleaseLaunchManager(Stream* const stm)
{
    StreamLaunchManager* launchManager = stm->launchManager_.Exchange(nullptr);
    DELETE_O(launchManager);
}

rtError_t StreamLaunchManager::SetLaunchBlockingMode(Stream* const stm, const uint32_t mode)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext(true, DEFAULT_DEVICE_ID);
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);

    Stream* const targetStm = (stm == nullptr) ? curCtx->DefaultStream_() : stm;
    NULL_STREAM_PTR_RETURN_MSG(targetStm);
    COND_RETURN_AND_MSG_INVALID_CONTEXT_STREAM_WITH_FUNC_DESC(
        targetStm, curCtx, RT_ERROR_STREAM_CONTEXT, "Setting the stream launch blocking mode");

    StreamLaunchManager* launchManager = targetStm->launchManager_.Value();
    if ((launchManager == nullptr) && (mode == RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV)) {
        // A null manager already represents the default mode, so no allocation is needed.
        RT_LOG(
            RT_LOG_DEBUG,
            "Set launch blocking mode, stream_id=%d, mode=%s, non_blocking_active_num=0, launch_blocking=%d.",
            targetStm->Id_(), LaunchBlockingModeToString(mode).c_str(), ShouldLaunchBlock(targetStm));
        return RT_ERROR_NONE;
    }
    if (launchManager == nullptr) {
        const rtError_t error = GetOrCreateLaunchManager(targetStm, launchManager);
        if (error != RT_ERROR_NONE) {
            return error;
        }
    }
    launchManager->SetMode(mode);
    RT_LOG(
        RT_LOG_DEBUG,
        "Set launch blocking mode, stream_id=%d, mode=%s, non_blocking_active_num=%u, launch_blocking=%d.",
        targetStm->Id_(), LaunchBlockingModeToString(mode).c_str(), launchManager->nonBlockingActiveNum_.Value(),
        ShouldLaunchBlock(targetStm));
    return RT_ERROR_NONE;
}

rtError_t StreamLaunchManager::GetLaunchBlockingMode(const Stream* const stm, uint32_t* const mode)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext(true, DEFAULT_DEVICE_ID);
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);

    const Stream* const targetStm = (stm == nullptr) ? curCtx->DefaultStream_() : stm;
    NULL_STREAM_PTR_RETURN_MSG(targetStm);
    COND_RETURN_AND_MSG_INVALID_CONTEXT_STREAM_WITH_FUNC_DESC(
        targetStm, curCtx, RT_ERROR_STREAM_CONTEXT, "Obtaining the stream launch blocking mode");
    const StreamLaunchManager* const launchManager = targetStm->launchManager_.Value();
    *mode = (launchManager == nullptr) ? RT_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV : launchManager->GetMode();
    return RT_ERROR_NONE;
}

rtError_t StreamLaunchManager::NonBlockingLaunchBegin(Stream* const stream)
{
    StreamLaunchManager* launchManager = nullptr;
    const rtError_t error = GetOrCreateLaunchManager(stream, launchManager);
    if (error != RT_ERROR_NONE) {
        return error;
    }
    launchManager->Begin();
    RT_LOG(
        RT_LOG_DEBUG, "NonBlockingLaunchBegin, stream_id=%d, mode=%s, non_blocking_active_num=%u, launch_blocking=0.",
        stream->Id_(), LaunchBlockingModeToString(launchManager->GetMode()).c_str(),
        launchManager->nonBlockingActiveNum_.Value());
    return RT_ERROR_NONE;
}

rtError_t StreamLaunchManager::NonBlockingLaunchEnd(Stream* const stream)
{
    StreamLaunchManager* const launchManager = stream->launchManager_.Value();
    if ((launchManager == nullptr) || !launchManager->IsNonBlockingActive()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "Ending a non-blocking launch section",
            RtFmtMsg(
                "The stream (stream_id=%d) is not in a non-blocking launch section. Call the "
                "aclrtNonBlockingLaunchBegin API first",
                stream->Id_()));
        return RT_ERROR_INVALID_VALUE;
    }

    launchManager->End();
    RT_LOG(
        RT_LOG_DEBUG, "NonBlockingLaunchEnd, stream_id=%d, mode=%s, non_blocking_active_num=%u.", stream->Id_(),
        LaunchBlockingModeToString(launchManager->GetMode()).c_str(), launchManager->nonBlockingActiveNum_.Value());
    if (launchManager->IsNonBlockingActive()) {
        return RT_ERROR_NONE;
    }

    const rtError_t error = SynchronizeIfNeeded(stream);
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR,
            "Implicit synchronization triggered by NonBlockingLaunchEnd failed, stream_id=%d, retCode=%#x.",
            stream->Id_(), static_cast<uint32_t>(error));
    }
    return error;
}

rtError_t StreamLaunchManager::SynchronizeIfNeeded(Stream* const stream, const int32_t timeout)
{
    if (!ShouldLaunchBlock(stream)) {
        return RT_ERROR_NONE;
    }
    return stream->Synchronize(false, timeout);
}

bool StreamLaunchManager::ShouldLaunchBlock(const Stream* const stm)
{
    // 当前产品或Stream不支持Launch Blocking时，保持异步模式。
    if ((stm == nullptr) || stm->GetBindFlag() || stm->IsCapturing() ||
        ((stm->Flags() & LAUNCH_BLOCKING_UNSUPPORTED_STREAM_FLAGS) != 0U) ||
        !stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)) {
        return false;
    }

    const StreamLaunchManager* const launchManager = stm->launchManager_.Value();
    // Launch Blocking模式按以下优先级判断：
    // 第一优先级：处于非阻塞区间时，当前Stream保持异步模式。
    // 第二优先级：Stream属性配置为NON_BLOCKING时采用异步模式，配置为BLOCKING时采用同步模式。
    // 第三优先级：Stream属性为CTRL_BY_ENV时，由环境变量决定同步或异步模式。
    // Manager为空等价于未进入非阻塞区间且Stream属性为CTRL_BY_ENV，直接由环境变量决定。
    if (launchManager == nullptr) {
        return Runtime::Instance()->IsLaunchBlockingEnvEnabled();
    }

    if (launchManager->nonBlockingActiveNum_.Value() > 0U) {
        return false;
    }

    const uint32_t mode = launchManager->GetMode();
    if (mode == RT_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING) {
        return false;
    }
    if (mode == RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING) {
        return true;
    }
    return Runtime::Instance()->IsLaunchBlockingEnvEnabled();
}

} // namespace runtime
} // namespace cce
