/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "cc_worker.h"
#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <thread>
#include "ascend_hal_base.h"
#include "cc_manager.h"
#include "crypto/cc_crypto_plugin.h"
#include "cc_stream_res_manage.h"
#include "common/cc_utils.h"
#include "context.hpp"
#include "device.hpp"
#include "driver.hpp"
#include "osal.hpp"
#include "runtime.hpp"
#include "stream.hpp"
#include "stream_sqcq_manage.hpp"
#include "type_def.h"
namespace cce {
namespace runtime {
static constexpr uint64_t CC_TIMEOUT_MS = 18ULL * 60ULL * 1000ULL;

void DebugDumpRingState(
    const char_t* const where, const uint32_t workerId, const BarTaskQueue* const barQueue, const uint32_t expectSlices)
{
    if (barQueue == nullptr) {
        return;
    }
    static thread_local std::chrono::steady_clock::time_point lastDump{};
    const auto now = std::chrono::steady_clock::now();
    if ((now - lastDump) < std::chrono::seconds(1)) {
        return;
    }
    lastDump = now;
    [[maybe_unused]] const TaskQueueStatus hostStatus = barQueue->hostStatus;
    [[maybe_unused]] const TaskQueueStatus deviceStatus = barQueue->deviceStatus;
    RT_LOG(
        RT_LOG_DEBUG,
        // clang-format off
        "CC ring dump [%s] worker=%u hostStatus=" RT_ENUM_LOG_FORMAT("%d") " deviceStatus=" RT_ENUM_LOG_FORMAT("%d")
        " complete=%u head=%u tail=%u depth=%u descSize=%u expect=%u",
        // clang-format on
        where, workerId, RT_ENUM_LOG_VALUE(static_cast<int32_t>(hostStatus), TaskQueueStatusToString(hostStatus)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(deviceStatus), TaskQueueStatusToString(deviceStatus)),
        barQueue->complete, barQueue->head, barQueue->tail, barQueue->depth, barQueue->taskDescSize, expectSlices);
}

CCWorker::~CCWorker() { Destroy(); }

rtError_t CCWorker::Init(
    uint32_t workerId, uint32_t sliceSize, CCMemcpyTaskQueue* taskQueue, Device* device, CCCryptoPlugin* plugin)
{
    COND_RETURN_ERROR(device == nullptr, RT_ERROR_DEVICE_NULL, "CC worker device is null.");
    COND_RETURN_ERROR(plugin == nullptr, RT_ERROR_INVALID_VALUE, "CC worker crypto plugin is null.");
    workerId_ = workerId;
    maxSliceSize_ = sliceSize;
    taskQueue_ = taskQueue;
    device_ = device;
    plugin_ = plugin;
    cancelled_.store(false);

    void* rawBuf = nullptr;
    rtError_t ret = device_->Driver_()->HostMemAlloc(&rawBuf, maxSliceSize_, device_->Id_());
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "CC worker %u failed to alloc hostCryptoBuf, size=%u bytes, ret=%#x", workerId_,
            maxSliceSize_, ret);
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, maxSliceSize_, "HostMemAlloc");
        return ret;
    }
    hostCryptoBuf_ = rawBuf;

    ret = device_->Driver_()->HostDmaMap(hostCryptoBuf_, maxSliceSize_, device_->Id_());
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "CC worker %u failed to map/register hostCryptoBuf, ret=%#x", workerId_, ret);
        Destroy();
        return ret;
    }
    hostCryptoRegistered_ = true;

    for (uint32_t i = 0U; i < CC_BUFFER_SLOT_NUM; ++i) {
        ret = device_->Driver_()->DevMemAllocWithBackupFlag(
            &deviceBuffers_[i], maxSliceSize_, RT_MEMORY_HBM, device_->Id_(), DevMemBackupType::SNAPSHOT_NO_BACKUP);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "CC worker %u failed to allocate Device buffer %u, size=%u bytes, ret=%#x", workerId_, i,
                maxSliceSize_, ret);
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1023, "Alloc device memory for data transfer", "Device memory is insufficient");
            Destroy();
            return ret;
        }
    }

    RT_LOG(
        RT_LOG_INFO, "CC worker %u initialized, sliceSize=%u bytes, deviceId=%u", workerId_, maxSliceSize_,
        device_->Id_());
    return RT_ERROR_NONE;
}

void CCWorker::Destroy()
{
    // 线程已由所属线程池 Join，此处只释放搬运缓冲。
    cancelled_.store(true);

    if (hostCryptoRegistered_ && (device_ != nullptr) && (device_->Driver_() != nullptr)) {
        rtError_t ret = device_->Driver_()->HostDmaUnmap(hostCryptoBuf_, device_->Id_());
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "CC worker %u: HostDmaUnmap/HostUnregister failed, ret=%#x", workerId_, ret);
        }
        hostCryptoRegistered_ = false;
    }

    if (hostCryptoBuf_ != nullptr) {
        if (device_ != nullptr && device_->Driver_() != nullptr) {
            rtError_t ret = device_->Driver_()->HostMemFree(hostCryptoBuf_);
            if (ret != RT_ERROR_NONE) {
                RT_LOG(RT_LOG_ERROR, "CC worker %u: HostMemFree failed, ret=%#x", workerId_, ret);
            }
        }
        hostCryptoBuf_ = nullptr;
    }

    if ((device_ != nullptr) && (device_->Driver_() != nullptr)) {
        for (uint32_t i = 0U; i < CC_BUFFER_SLOT_NUM; ++i) {
            if (deviceBuffers_[i] != nullptr) {
                rtError_t ret = device_->Driver_()->DevMemFree(deviceBuffers_[i], device_->Id_());
                if (ret != RT_ERROR_NONE) {
                    RT_LOG(RT_LOG_ERROR, "CC worker %u: DevMemFree buffer %u failed, ret=%#x", workerId_, i, ret);
                }
                deviceBuffers_[i] = nullptr;
            }
        }
    }
    device_ = nullptr;
}

void* CCWorker::DeviceBuffer(const uint32_t sliceIdx) const
{
    // 分片序号交替映射到 Device Buffer A/B，保证双缓冲不冲突
    const uint32_t slot = PhysicalBufferIndex(sliceIdx);
    return (slot < CC_BUFFER_SLOT_NUM) ? deviceBuffers_[slot] : nullptr;
}

void CCWorker::Run()
{
    while (true) {
        CCMemcpyTask task{};
        if (!taskQueue_->Pop(task)) {
            break;
        }
        rtError_t ret = ProcessTask(task);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "CC worker %u: ProcessTask failed, ret=%#x", workerId_, ret);
        }
    }
    RT_LOG(RT_LOG_INFO, "CC worker %u exited", workerId_);
}

bool CCWorker::ShouldWorkerExit(const uint32_t streamId) const
{
    if (cancelled_.load()) {
        return true;
    }
    if ((device_ == nullptr) || (device_->GetStreamSqCqManage() == nullptr)) {
        return true;
    }
    std::shared_ptr<Stream> stream;
    if (device_->GetStreamSqCqManage()->GetStreamSharedPtrById(streamId, stream) != RT_ERROR_NONE) {
        return true;
    }
    // 外部中断优先于超时判断：快恢 stop 阶段、流 abort、遇错即停均由 engine 上报错误，worker 静默退出。
    if (stream->GetAbortStatus() != RT_ERROR_NONE) {
        return true;
    }
    if (device_->GetDeviceStatus() != RT_ERROR_NONE) {
        return true;
    }
    if (stream->GetFailureMode() == ABORT_ON_FAILURE) {
        return true;
    }
    // 增加stream res manager 非空校验，处理流强制销毁场景
    if (stream->GetCCStreamResource() == nullptr) {
        return true;
    }
    mmTimespec now = mmGetTickCount();
    uint64_t nowMs = static_cast<uint64_t>(now.tv_sec) * RT_MS_PER_S + static_cast<uint64_t>(now.tv_nsec) / RT_MS_TO_NS;
    return nowMs > deadlineMs_;
}

rtError_t CCWorker::SetupTask(
    const CCMemcpyTask& task, std::shared_ptr<Stream>& stream, CCStreamResManage*& resource, uint32_t& sliceNum)
{
    rtError_t ret = device_->GetStreamSqCqManage()->GetStreamSharedPtrById(task.streamId, stream);
    if (ret == RT_ERROR_STREAM_NULL) {
        RT_LOG(RT_LOG_DEBUG, "CC worker %u: stream has been destroyed, stream_id=%u", workerId_, task.streamId);
        return RT_ERROR_NONE;
    }
    ERROR_RETURN(ret, "CC worker %u: stream lookup failed, stream_id=%u.", workerId_, task.streamId);
    NULL_PTR_RETURN_MSG(stream.get(), RT_ERROR_CC_WORKER_FAILED);

    // 先设定本次任务 deadline，保证 ShouldWorkerExit 的超时判断基于本任务而非上一任务的残留值。
    mmTimespec startTime = mmGetTickCount();
    deadlineMs_ = static_cast<uint64_t>(startTime.tv_sec) * RT_MS_PER_S +
                  static_cast<uint64_t>(startTime.tv_nsec) / RT_MS_TO_NS + CC_TIMEOUT_MS;

    resource = stream->GetCCStreamResource();
    if (resource == nullptr) {
        RT_LOG(RT_LOG_ERROR, "CC worker %u: task stream resource is null, stream_id=%u", workerId_, task.streamId);
        return RT_ERROR_CC_WORKER_FAILED;
    }

    BarTaskQueue* const barQueue = resource->BarQueue();
    if (barQueue == nullptr) {
        RT_LOG(RT_LOG_ERROR, "CC worker %u: task bar queue is null", workerId_);
        return RT_ERROR_CC_WORKER_FAILED;
    }

    size_t totalSize = task.totalSize;
    const uint64_t sliceNum64 = (totalSize + CC_PLAINTEXT_SLICE_SIZE - 1U) / CC_PLAINTEXT_SLICE_SIZE;
    sliceNum = static_cast<uint32_t>(sliceNum64);

    return RT_ERROR_NONE;
}

void CCWorker::FailTask(const CCMemcpyTask& task, const rtError_t ret) const
{
    std::shared_ptr<Stream> stream;
    if ((device_ == nullptr) || (device_->GetStreamSqCqManage() == nullptr) ||
        (device_->GetStreamSqCqManage()->GetStreamSharedPtrById(task.streamId, stream) != RT_ERROR_NONE) ||
        (stream == nullptr)) {
        RT_LOG(
            RT_LOG_ERROR, "CC worker %u: task failed but stream gone, stream=%u ret=%#x", workerId_, task.streamId,
            static_cast<uint32_t>(ret));
        return;
    }
    CCStreamResManage* const resource = stream->GetCCStreamResource();
    if (resource == nullptr) {
        return;
    }
    BarTaskQueue* const barQueue = resource->BarQueue();
    if (barQueue != nullptr) {
        (void)SetBarTaskQueueHostStatus(barQueue, TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED);
    }
    stream->SetErrCode(static_cast<uint32_t>(RT_ERROR_HOST_FUNC_EXE_FAILED));
    stream->SetAbortStatus(RT_ERROR_STREAM_ABORT);
    if (taskQueue_ != nullptr) {
        (void)taskQueue_->CancelTasksByStream(task.streamId);
    }
    RT_LOG(
        RT_LOG_ERROR, "CC worker %u: task failed, stream=%u ret=%#x head=%u tail=%u complete=%u devErr=%u", workerId_,
        task.streamId, static_cast<uint32_t>(ret), (barQueue == nullptr) ? 0U : barQueue->head,
        (barQueue == nullptr) ? 0U : barQueue->tail, (barQueue == nullptr) ? 0U : barQueue->complete,
        (barQueue == nullptr) ? 0U : barQueue->deviceErrCode);
}

static rtError_t RecordWorkerNotify(const Device* const device, const CCMemcpyTask& task)
{
    if (task.notifyId == MAX_UINT32_NUM) {
        return RT_ERROR_NONE;
    }
    const rtError_t ret = device->Driver_()->WriteNotifyRecord(device->Id_(), device->DevGetTsId(), task.notifyId);
    ERROR_RETURN(
        ret, "CC worker record failed, stream_id=%u, notify_id=%u, ret=%#x.", task.streamId, task.notifyId, ret);
    return RT_ERROR_NONE;
}

rtError_t CCWorker::ProcessTask(const CCMemcpyTask& task)
{
    std::shared_ptr<Stream> stream;
    CCStreamResManage* resource = nullptr;
    uint32_t sliceNum = 0U;
    rtError_t ret = SetupTask(task, stream, resource, sliceNum);
    if ((ret != RT_ERROR_NONE) || (stream == nullptr)) {
        return ret;
    }
    // 外部中断预检：遇错即停/快恢等场景下静默丢弃任务
    if (ShouldWorkerExit(task.streamId)) {
        SetBarTaskQueueHostStatus(resource->BarQueue(), TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED);
        stream.reset();
        resource = nullptr;
        RT_LOG(RT_LOG_INFO, "CC worker %u: task dropped, stream_id=%u", workerId_, task.streamId);
        return RT_ERROR_NONE;
    }
    const std::lock_guard<std::mutex> processLock(resource->ProcessMutex());
    ret = ProcessTaskImpl(task, resource, sliceNum);
    if (ret != RT_ERROR_NONE) {
        FailTask(task, ret);
    }
    return ret;
}

rtError_t CCWorker::ProcessTaskImpl(const CCMemcpyTask& task, CCStreamResManage* resource, uint32_t sliceNum)
{
    COND_RETURN_ERROR(plugin_ == nullptr, RT_ERROR_CC_INIT_FAILED, "CC worker crypto plugin is null.");
    if (resource->IsUbMirror() && (plugin_->AlgType() == CC_CRYPTO_ALG_TYPE::GCM)) {
        return ProcessUbGcmSlice(task, resource);
    }
    BarTaskQueue* const barQueue = resource->BarQueue();
    COND_RETURN_ERROR(
        barQueue->hostStatus != TaskQueueStatus::TASK_QUEUE_STATUS_WAITING, RT_ERROR_CC_INIT_FAILED,
        "CC worker %u: unexpected bar task queue state at round start, stream_id=%u, hostStatus=%" PRIu32
        ", deviceStatus=%" PRIu32 ", complete=%" PRIu32 ", head=%" PRIu32 ", tail=%" PRIu32 ".",
        workerId_, task.streamId, static_cast<uint32_t>(barQueue->hostStatus),
        static_cast<uint32_t>(barQueue->deviceStatus), static_cast<uint32_t>(barQueue->complete),
        static_cast<uint32_t>(barQueue->head), static_cast<uint32_t>(barQueue->tail));

    void* pluginTaskCtx = nullptr;
    rtError_t ret = plugin_->OnTaskBegin(task, device_->Id_(), sliceNum, &pluginTaskCtx);
    if (ret != RT_ERROR_NONE) {
        SetBarTaskQueueHostStatus(barQueue, TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED);
        return ret;
    }
    SetBarTaskQueueHostStatus(barQueue, TaskQueueStatus::TASK_QUEUE_STATUS_WORKING);
    ret = RecordWorkerNotify(device_, task);
    if (ret == RT_ERROR_NONE) {
        ret = ProcessSlices(task, resource, sliceNum, pluginTaskCtx);
    }
    plugin_->OnTaskEnd(task, device_->Id_(), sliceNum, pluginTaskCtx);
    if (ret != RT_ERROR_NONE) {
        SetBarTaskQueueHostStatus(barQueue, TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED);
        RT_LOG(
            RT_LOG_ERROR, "CC worker %u: ProcessSlices failed, stream_id=%u, ret=%#x.", workerId_, task.streamId,
            static_cast<uint32_t>(ret));
        return ret;
    }
    ret = ResetBarTaskQueue(barQueue);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    if (task.kind != RT_MEMCPY_DEVICE_TO_HOST) {
        return RT_ERROR_NONE;
    }
    return RecordWorkerNotify(device_, task);
}

rtError_t CCWorker::WaitD2HSliceDone(
    const uint32_t streamId, BarTaskQueue* const barQueue, const uint32_t sliceIdx) const
{
    COND_RETURN_ERROR(barQueue == nullptr, RT_ERROR_CC_WORKER_FAILED, "CC worker bar task queue is null.");
    const auto waitStart = std::chrono::steady_clock::now();
    for (;;) {
        const bool terminated = barQueue->deviceStatus == TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED;
        __sync_synchronize();
        uint32_t completed = 0U;
        const rtError_t ret = GetCompletedBarTaskNum(barQueue, &completed);
        COND_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, "CC worker %u: get completed num failed, slice=%u, ret=%#x.", workerId_,
            sliceIdx, ret);
        if (completed > sliceIdx) {
            break;
        }
        COND_RETURN_ERROR(terminated, RT_ERROR_CC_WORKER_FAILED, "CC worker: device kernel exited early.");
        if (ShouldWorkerExit(streamId)) {
            return RT_ERROR_CC_WORKER_TIMEOUT;
        }
        DebugDumpRingState("WaitD2HSliceDone", workerId_, barQueue, sliceIdx + 1U);
        CCSpinWait(waitStart);
    }
    __sync_synchronize();
    return RT_ERROR_NONE;
}

constexpr uint32_t CC_SLICE_DESC_MAX_SIZE = 64U;
constexpr uint32_t CC_SLICE_DESC_ALIGN_BYTES = 8U;

static void FillSliceDescCommon(AiccSliceDescBase* desc, const void* remoteAddr, size_t sliceSize, uint32_t sliceIdx)
{
    desc->ciphertextAddr = PtrToValue(nullptr);
    desc->plaintextAddr = PtrToValue(remoteAddr);
    desc->ciphertextLen = 0U; // 由插件钩子按算法密文格式填充
    desc->plaintextLen = static_cast<uint32_t>(sliceSize);
    desc->sliceIdx = sliceIdx;
}

rtError_t CCWorker::ProcessSlices(
    const CCMemcpyTask& task, const CCStreamResManage* resource, uint32_t sliceNum, void* pluginTaskCtx) const
{
    size_t totalSize = task.totalSize;
    rtError_t ret = RT_ERROR_NONE;
    uint32_t doneIdx = 0U; // H2D 已回调（分片完成通知）的分片水位

    for (uint32_t i = 0U; i < sliceNum; ++i) {
        if (ShouldWorkerExit(task.streamId)) {
            RT_LOG(RT_LOG_ERROR, "CC worker %u: hook task interrupted, slice=%u/%u", workerId_, i, sliceNum);
            return RT_ERROR_CC_WORKER_TIMEOUT;
        }
        if (task.kind == RT_MEMCPY_HOST_TO_DEVICE) {
            ret = RetireDoneH2DSlices(resource, sliceNum, pluginTaskCtx, doneIdx);
            if (ret != RT_ERROR_NONE) {
                break;
            }
        }

        size_t offset = static_cast<size_t>(i) * CC_PLAINTEXT_SLICE_SIZE;
        size_t sliceSize = std::min(static_cast<size_t>(CC_PLAINTEXT_SLICE_SIZE), totalSize - offset);

        if (task.kind == RT_MEMCPY_HOST_TO_DEVICE) {
            ret = ProcessH2DSlice(task, resource, i, offset, sliceSize, pluginTaskCtx);
        } else if (task.kind == RT_MEMCPY_DEVICE_TO_HOST) {
            ret = ProcessD2HSlice(task, resource, i, offset, sliceSize, sliceNum, pluginTaskCtx);
        } else {
            RT_LOG(RT_LOG_ERROR, "CC worker %u: unsupported memcpy kind %d", workerId_, task.kind);
            ret = RT_ERROR_INVALID_VALUE;
        }
        if (ret != RT_ERROR_NONE) {
            break;
        }
    }

    if (ret == RT_ERROR_NONE) {
        ret = WaitDeviceRoundEnd(task.streamId, resource->BarQueue(), sliceNum);
    }
    if ((ret == RT_ERROR_NONE) && (task.kind == RT_MEMCPY_HOST_TO_DEVICE)) {
        ret = RetireDoneH2DSlices(resource, sliceNum, pluginTaskCtx, doneIdx);
    }
    return ret;
}

rtError_t CCWorker::RetireDoneH2DSlices(
    const CCStreamResManage* resource, uint32_t totalSlices, const void* const pluginTaskCtx, uint32_t& doneIdx) const
{
    BarTaskQueue* const barQueue = resource->BarQueue();
    rtError_t ret = RT_ERROR_NONE;
    uint32_t completed = 0U;
    ret = GetCompletedBarTaskNum(barQueue, &completed);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }
    // pluginTaskCtx 此处只向下传递：per-task 状态由插件钩子（FinishH2DSlice）持有并改写，故仅去掉 const 以填 ctx。
    CCCryptoSliceCtx ctx{nullptr, nullptr, nullptr,        nullptr,
                         0U,      0U,      device_->Id_(), RtPtrToUnConstPtr<void*>(pluginTaskCtx)};
    while (doneIdx < std::min(completed, totalSlices)) {
        ctx.sliceIdx = doneIdx;
        ret = plugin_->FinishH2DSlice(ctx);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "CC worker %u: slice done callback failed, slice=%u, ret=%#x", workerId_, doneIdx, ret);
            return ret;
        }
        ++doneIdx;
    }
    return RT_ERROR_NONE;
}

rtError_t CCWorker::ProcessH2DSlice(
    const CCMemcpyTask& task, const CCStreamResManage* resource, uint32_t sliceIdx, size_t offset, size_t sliceSize,
    void* pluginTaskCtx) const
{
    BarTaskQueue* const barQueue = resource->BarQueue();
    const auto waitStart = std::chrono::steady_clock::now();
    while (true) {
        bool isFull = false;
        (void)IsBarTaskQueueFull(barQueue, &isFull);
        if (!isFull) {
            break;
        }
        if (IsBarTaskQueueTerminated(barQueue) || ShouldWorkerExit(task.streamId)) {
            return RT_ERROR_CC_WORKER_TIMEOUT;
        }
        DebugDumpRingState("H2D wait slot", workerId_, barQueue, sliceIdx + 1U);
        CCSpinWait(waitStart);
    }

    alignas(CC_SLICE_DESC_ALIGN_BYTES) uint8_t descBuf[CC_SLICE_DESC_MAX_SIZE] = {0};
    auto* desc = RtPtrToPtr<AiccSliceDescBase*>(descBuf);
    void* const deviceBuffer = DeviceBuffer(sliceIdx);
    FillSliceDescCommon(desc, static_cast<uint8_t*>(task.dst) + offset, sliceSize, sliceIdx);
    desc->ciphertextAddr = PtrToValue(deviceBuffer);

    CCCryptoSliceCtx ctx{
        desc,
        hostCryptoBuf_,
        static_cast<const uint8_t*>(task.src) + offset,
        static_cast<uint8_t*>(task.dst) + offset,
        sliceSize,
        sliceIdx,
        device_->Id_(),
        pluginTaskCtx};

    size_t dmaLen = 0U;
    rtError_t ret = plugin_->PrepareH2DSlice(ctx, dmaLen);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "CC worker %u: prepare H2D callback failed, slice=%u, ret=%#x", workerId_, sliceIdx, ret);
        return ret;
    }

    drvError_t drvRet =
        drvMemcpy(RtPtrToPtr<UINT64>(deviceBuffer), maxSliceSize_, RtPtrToPtr<UINT64>(hostCryptoBuf_), dmaLen);
    if (drvRet != 0) {
        RT_LOG(RT_LOG_ERROR, "CC worker %u: DMA H2D failed, slice=%u, ret=%d", workerId_, sliceIdx, drvRet);
        return RT_ERROR_CC_WORKER_FAILED;
    }

    const rtError_t pushRet = PushBarTask(barQueue, descBuf, plugin_->SliceDescSize());
    COND_RETURN_ERROR(
        pushRet != RT_ERROR_NONE, pushRet, "CC worker %u: push H2D hook slice failed, slice=%u, ret=%#x.", workerId_,
        sliceIdx, pushRet);
    return RT_ERROR_NONE;
}

rtError_t CCWorker::PublishD2HSlice(
    const CCMemcpyTask& task, const CCStreamResManage* resource, uint32_t sliceIdx, size_t offset, size_t sliceSize,
    void* pluginTaskCtx) const
{
    BarTaskQueue* const barQueue = resource->BarQueue();
    const auto waitStart = std::chrono::steady_clock::now();
    while (true) {
        bool isFull = false;
        (void)IsBarTaskQueueFull(barQueue, &isFull);
        if (!isFull) {
            break;
        }
        if (IsBarTaskQueueTerminated(barQueue) || ShouldWorkerExit(task.streamId)) {
            return RT_ERROR_CC_WORKER_TIMEOUT;
        }
        DebugDumpRingState("D2H wait slot", workerId_, barQueue, sliceIdx + 1U);
        CCSpinWait(waitStart);
    }

    alignas(CC_SLICE_DESC_ALIGN_BYTES) uint8_t descBuf[CC_SLICE_DESC_MAX_SIZE] = {0};
    auto* desc = RtPtrToPtr<AiccSliceDescBase*>(descBuf);
    void* const deviceBuffer = DeviceBuffer(sliceIdx);
    FillSliceDescCommon(desc, static_cast<const uint8_t*>(task.src) + offset, sliceSize, sliceIdx);
    desc->ciphertextAddr = PtrToValue(deviceBuffer);

    CCCryptoSliceCtx ctx{
        desc,
        hostCryptoBuf_,
        static_cast<const uint8_t*>(task.src) + offset,
        static_cast<uint8_t*>(task.dst) + offset,
        sliceSize,
        sliceIdx,
        device_->Id_(),
        pluginTaskCtx};

    const rtError_t ret = plugin_->PrepareD2HSlice(ctx);
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, ret, "CC worker %u: prepare D2H callback failed, slice=%u, ret=%#x.", workerId_, sliceIdx,
        ret);

    const rtError_t pushRet = PushBarTask(barQueue, descBuf, plugin_->SliceDescSize());
    COND_RETURN_ERROR(
        pushRet != RT_ERROR_NONE, pushRet, "CC worker %u: push D2H hook slice failed, slice=%u, ret=%#x.", workerId_,
        sliceIdx, pushRet);
    return RT_ERROR_NONE;
}

rtError_t CCWorker::ProcessD2HSlice(
    const CCMemcpyTask& task, const CCStreamResManage* resource, uint32_t sliceIdx, size_t offset, size_t sliceSize,
    uint32_t totalSlices, void* pluginTaskCtx) const
{
    BarTaskQueue* const barQueue = resource->BarQueue();
    if (sliceIdx == 0U) {
        const rtError_t publishRet = PublishD2HSlice(task, resource, sliceIdx, offset, sliceSize, pluginTaskCtx);
        COND_RETURN_WITH_NOLOG(publishRet != RT_ERROR_NONE, publishRet);
    }

    rtError_t ret = WaitD2HSliceDone(task.streamId, barQueue, sliceIdx);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    bool nextPublished = false;
    uint32_t nextSliceIdx = sliceIdx + 1U;
    if (nextSliceIdx < totalSlices) {
        const size_t nextOffset = static_cast<size_t>(nextSliceIdx) * CC_PLAINTEXT_SLICE_SIZE;
        const size_t nextSliceSize =
            std::min(static_cast<size_t>(CC_PLAINTEXT_SLICE_SIZE), task.totalSize - nextOffset);
        const rtError_t publishRet =
            PublishD2HSlice(task, resource, nextSliceIdx, nextOffset, nextSliceSize, pluginTaskCtx);
        COND_RETURN_WITH_NOLOG(publishRet != RT_ERROR_NONE, publishRet);
        nextPublished = true;
    }

    void* const deviceBuffer = DeviceBuffer(sliceIdx);
    auto* const sliceDesc = RtPtrToPtr<AiccSliceDescBase*>(
        barQueue->taskDescList + (static_cast<size_t>(sliceIdx % barQueue->depth) * barQueue->taskDescSize));
    const uint32_t ciphertextLen = sliceDesc->ciphertextLen;
    drvError_t drvRet =
        drvMemcpy(RtPtrToPtr<UINT64>(hostCryptoBuf_), maxSliceSize_, RtPtrToPtr<UINT64>(deviceBuffer), ciphertextLen);
    if (drvRet != 0) {
        if (nextPublished) {
            (void)WaitD2HSliceDone(task.streamId, barQueue, nextSliceIdx);
        }
        RT_LOG(RT_LOG_ERROR, "CC worker %u: DMA D2H failed, slice=%u, ret=%d", workerId_, sliceIdx, drvRet);
        return RT_ERROR_CC_WORKER_FAILED;
    }

    CCCryptoSliceCtx ctx{sliceDesc, hostCryptoBuf_, nullptr,        static_cast<uint8_t*>(task.dst) + offset,
                         sliceSize, sliceIdx,       device_->Id_(), pluginTaskCtx};

    ret = plugin_->FinishD2HSlice(ctx);
    if (ret != RT_ERROR_NONE) {
        if (nextPublished) {
            (void)WaitD2HSliceDone(task.streamId, barQueue, nextSliceIdx);
        }
        RT_LOG(RT_LOG_ERROR, "CC worker %u: finish D2H callback failed, slice=%u, ret=%#x", workerId_, sliceIdx, ret);
        return ret;
    }
    return RT_ERROR_NONE;
}

rtError_t CCWorker::WaitDeviceRoundEnd(
    const uint32_t streamId, const BarTaskQueue* const barQueue, const uint32_t totalSlices) const
{
    COND_RETURN_ERROR(barQueue == nullptr, RT_ERROR_CC_WORKER_FAILED, "CC worker bar task queue is null.");
    const auto waitStart = std::chrono::steady_clock::now();
    while (barQueue->deviceStatus != TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED) {
        if (barQueue->hostStatus == TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED || ShouldWorkerExit(streamId)) {
            return RT_ERROR_CC_WORKER_TIMEOUT;
        }
        DebugDumpRingState("WaitDeviceRoundEnd", workerId_, barQueue, totalSlices);
        CCSpinWait(waitStart);
    }
    __sync_synchronize();
    COND_RETURN_ERROR(
        (barQueue->deviceErrCode != AICC_QUEUE_ERR_OK) || (barQueue->complete != totalSlices) ||
            (barQueue->hostStatus != TaskQueueStatus::TASK_QUEUE_STATUS_WORKING),
        RT_ERROR_CC_WORKER_FAILED,
        "CC worker %u: device round ended abnormally, deviceErrCode=%" PRIu32 ", complete=%" PRIu32 "/%" PRIu32
        ", hostStatus=%" PRIu32 ".",
        workerId_, static_cast<uint32_t>(barQueue->deviceErrCode), static_cast<uint32_t>(barQueue->complete),
        totalSlices, static_cast<uint32_t>(barQueue->hostStatus));
    return RT_ERROR_NONE;
}

rtError_t CCWorker::ProcessUbGcmSlice(const CCMemcpyTask& task, const CCStreamResManage* const resource) const
{
    COND_RETURN_ERROR(resource == nullptr, RT_ERROR_CC_INIT_FAILED, "CC UB worker resource is null.");
    COND_RETURN_ERROR(
        !resource->IsUbMirror(), RT_ERROR_FEATURE_NOT_SUPPORT, "CC UB worker: resource is not a UB mirror queue.");
    BarTaskQueue* const barQueue = resource->BarQueue();
    COND_RETURN_ERROR(barQueue == nullptr, RT_ERROR_CC_WORKER_FAILED, "CC UB worker queue is null.");

    const size_t sliceSize = task.totalSize;
    COND_RETURN_ERROR(
        (sliceSize == 0U) || (sliceSize > CC_PLAINTEXT_SLICE_SIZE), RT_ERROR_INVALID_VALUE,
        "CC UB worker invalid slice size=%zu.", sliceSize);

    alignas(CC_SLICE_DESC_ALIGN_BYTES) uint8_t descBuf[CC_SLICE_DESC_MAX_SIZE] = {0};
    auto* desc = RtPtrToPtr<AiccSliceDescBase*>(descBuf);
    void* const deviceBuffer = DeviceBuffer(0U);
    COND_RETURN_ERROR(deviceBuffer == nullptr, RT_ERROR_CC_WORKER_FAILED, "CC UB worker device buffer is null.");

    COND_RETURN_ERROR(plugin_ == nullptr, RT_ERROR_CC_INIT_FAILED, "CC UB worker crypto plugin is null.");
    rtError_t ret = RT_ERROR_NONE;
    void* pluginTaskCtx = nullptr;
    ret = plugin_->OnTaskBegin(task, device_->Id_(), 1U, &pluginTaskCtx);
    if (ret != RT_ERROR_NONE) {
        barQueue->hostStatus = TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED;
        return ret;
    }
    ScopeGuard endGuard(
        [this, &task, pluginTaskCtx]() { plugin_->OnTaskEnd(task, device_->Id_(), 1U, pluginTaskCtx); });

    const bool h2d = (task.kind == RT_MEMCPY_HOST_TO_DEVICE);
    // UB 每轮只有单元素队列，descriptor/totalSlices/DeviceBuffer 都按局部片 0 对齐。
    const uint32_t localSliceIdx = 0U;
    FillSliceDescCommon(desc, h2d ? task.dst : task.src, sliceSize, localSliceIdx);
    desc->ciphertextAddr = PtrToValue(deviceBuffer);
    RT_LOG(
        RT_LOG_INFO, "CC worker %u: ProcessTask ub gcm, stream_id=%u, globalSlice=%u.", workerId_, task.streamId,
        task.sliceIdx);

    CCCryptoSliceCtx ctx{desc,      hostCryptoBuf_, task.src,       task.dst,
                         sliceSize, localSliceIdx,  device_->Id_(), pluginTaskCtx};
    if (h2d) {
        size_t dmaLen = 0U;
        ret = plugin_->PrepareH2DSlice(ctx, dmaLen);
        COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
        const drvError_t drvRet =
            drvMemcpy(RtPtrToPtr<UINT64>(deviceBuffer), maxSliceSize_, RtPtrToPtr<UINT64>(hostCryptoBuf_), dmaLen);
        COND_RETURN_WITH_NOLOG(drvRet != 0, RT_ERROR_CC_WORKER_FAILED);
    } else {
        ret = plugin_->PrepareD2HSlice(ctx);
        COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    }

    ret = PublishUbSingleTask(barQueue, descBuf, plugin_->SliceDescSize());
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    ret = RecordWorkerNotify(device_, task);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);

    const auto waitStart = std::chrono::steady_clock::now();
    for (;;) {
        BarTaskQueue header{};
        ret = RefreshUbTaskQueueHeader(barQueue, &header);
        COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
        if (header.deviceStatus == TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED) {
            COND_RETURN_ERROR(
                (header.deviceErrCode != AICC_QUEUE_ERR_OK) || (header.complete != 1U) ||
                    (header.hostStatus != TaskQueueStatus::TASK_QUEUE_STATUS_WORKING),
                RT_ERROR_CC_WORKER_FAILED,
                "CC UB worker %u: device round ended abnormally, deviceErrCode=%u, complete=%u, hostStatus=%u.",
                workerId_, static_cast<uint32_t>(header.deviceErrCode), static_cast<uint32_t>(header.complete),
                static_cast<uint32_t>(header.hostStatus));
            break;
        }
        if ((header.hostStatus == TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED) || ShouldWorkerExit(task.streamId)) {
            return RT_ERROR_CC_WORKER_TIMEOUT;
        }
        CCSpinWait(waitStart);
    }

    if (!h2d) {
        const uint32_t ciphertextLen = desc->ciphertextLen;
        const drvError_t drvRet = drvMemcpy(
            RtPtrToPtr<UINT64>(hostCryptoBuf_), maxSliceSize_, RtPtrToPtr<UINT64>(deviceBuffer), ciphertextLen);
        COND_RETURN_WITH_NOLOG(drvRet != 0, RT_ERROR_CC_WORKER_FAILED);
        ret = plugin_->FinishD2HSlice(ctx);
        COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    }

    plugin_->OnTaskEnd(task, device_->Id_(), 1U, pluginTaskCtx);
    endGuard.ReleaseGuard();

    // 与 PCIe 路径一致，在 Worker 尾部复位 queue；UB 还需把 hostStatus 同步到 Device。
    (void)ResetBarTaskQueue(barQueue);
    ret = SetBarTaskQueueHostStatus(barQueue, TaskQueueStatus::TASK_QUEUE_STATUS_WAITING);
    COND_RETURN_WITH_NOLOG(ret != RT_ERROR_NONE, ret);
    return h2d ? RT_ERROR_NONE : RecordWorkerNotify(device_, task);
}

} // namespace runtime
} // namespace cce
