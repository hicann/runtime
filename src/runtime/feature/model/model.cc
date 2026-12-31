/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "task/task_base.hpp"
#include "common/enum_log.hpp"
#include "runtime/kernel.h"
#include "task_enum_desc.hpp"
#include "model.hpp"
#if (!defined(CFG_VECTOR_CAST))
#include <algorithm>
#endif
#include <cstring>
#include <new>
#include <functional>
#include "aicpu_sched/common/aicpu_task_struct.h"
#include "davinci_kernel_task.h"
#include "context.hpp"
#include "stream.hpp"
#include "stars_arg_manager.hpp"
#include "api.hpp"
#include "task.hpp"
#include "notify.hpp"
#include "count_notify.hpp"
#include "runtime.hpp"
#include "error_message_manage.hpp"
#include "enum_desc.hpp"
#include "capture_model_enum_desc.hpp"
#include "npu_driver.hpp"
#include "task_info.hpp"
#include "task_submit.hpp"
#include "stub_task.hpp"
#include "stream_jetty_handler.h"
#include "utils.h"
#include "model_maintaince_task.h"
#include "model_execute_task.h"
#include "model_to_aicpu_task.h"
#include "memory_task.h"
#include "ctrl_sq.hpp"
#include "inner_thread_local.hpp"
#include "task_david.hpp"
#include "capture_model.hpp"
#include "logic_sq.hpp"
#include "raw_device.hpp"

namespace cce {
namespace runtime {
namespace {
constexpr int16_t MODEL_SCH_GROUP_ID_DEFAULT = 0;
constexpr int32_t MAX_WAIT_TIME = 5000;
constexpr const char_t* AICPU_EXT_INFO_CONFIG_OP_NAME = "AicpuCfgExtInfo";
} // namespace
Model::Model(ModelType type)
    : NoCopy(),
      lastStreamId_(0U),
      kernelTaskId_(MAX_UINT32_NUM),
      firstTaskId_(MAX_UINT32_NUM),
      exeStream_(nullptr),
      needSubmitTask_(false),
      isDebugRegister_(false),
      context_(nullptr),
      executorFlag_(EXECUTOR_NONE),
      aicpuModelInfo_(nullptr),
      streamInfoPtr_(nullptr),
      aicpuTaskInfoPtr_(nullptr),
      queueInfoPtr_(nullptr),
      modeID_(nullptr),
      endGraphName_(nullptr),
      activeStreamName_(nullptr),
      endGraphNum_(0U),
      modelExitNum_(0U),
      notifier_(nullptr),
      labelAllocator_(nullptr),
      isModelDelete_(false),
      schGroupId_(MODEL_SCH_GROUP_ID_DEFAULT),
      labelCount_(0ULL),
      labelCountPtr_(nullptr),
      firstExecuteFlag_(true),
      needUpdateUbPi_(false),
      funcCallHostMem_(nullptr),
      funCallMemSize_(0ULL),
      funcCallSvmMem_(0ULL),
      funcCallInstrSize_(0U),
      baseFuncCallSvmMem_(nullptr),
      funcCallDfxBaseSvmMem_(nullptr),
      dfxPtr_(nullptr),
      modelType_(type),
      needRebindJetty_(false),
      executedTimesSvm_(nullptr)
{}

Model::~Model() noexcept
{
    // context_ is null means setup is not called, no need release member
    if (context_ == nullptr) {
        return;
    }
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        FinalizeHostStateOnExit();
        return;
    }

    DELETE_O(notifier_);
    DELETE_O(labelAllocator_);
    DELETE_O(endGraphNotify_);

    const std::list<Stream*> streamsCpy(streams_);
    for (Stream* const streamObj : streamsCpy) {
        (void)UnbindStream(streamObj, false);
        if (!streamObj->IsModelStream() && !(streamObj->IsAutoSplitSq() && streamObj->IsSlaveStream())) {
            context_->InsertStreamList(streamObj);
        }
    }

    DELETE_A(modelSwitchInfo_);
    SetIsSendSqe(false);

    ResetBoundLabelsOnDestroy();

    CmoIdFree();

    (void)ClearMemory();
    ModelIdFree();
    jettyInfoList_.clear();
}

void Model::ModelIdFree()
{
    if (id_ == MODEL_ID_INVALID) {
        return;
    }
    Device* const dev = context_->Device_();
    if (IsIdAllocByRuntime()) {
        ResourceIdAllocator* const allocator = dev->GetResourceIdAllocator();
        if (allocator != nullptr) {
            allocator->FreeModelId(id_);
            SetIdAllocByRuntimeFlag(false);
            RT_LOG(RT_LOG_INFO, "Free runtime model_id=%d.", id_);
        }
        id_ = MODEL_ID_INVALID;
        return;
    }
    (void)dev->Driver_()->ModelIdFree(id_, dev->Id_(), dev->DevGetTsId());
    id_ = MODEL_ID_INVALID;
}

rtError_t Model::ModelIdAlloc()
{
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();

    /* 只有A5/A6支持id由runtime分配 */
    if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID)) {
        return deviceDrv->ModelIdAlloc(&id_, dev->Id_(), dev->DevGetTsId());
    }

    int32_t allocId = -1;
    rtError_t error = RT_ERROR_NONE;
    /* 虚拟机场景，无论新老2包，都是驱动申请 */
    if (dev->GetSplitMode() == RT_SPLIT_MODE) {
        error = deviceDrv->ModelIdAlloc(&allocId, dev->Id_(), dev->DevGetTsId());
    } else {
        /* 物理机场景 + 新2包 + 支持pcieBar：指定范围0-2k申请, 因为capture model由runtime申请，避免冲突 */
        uint32_t val = RT_CAPABILITY_NOT_SUPPORT;
        (void)deviceDrv->CheckSupportPcieBarCopy(dev->Id_(), val, false);
        const bool isPcieBarSupport = (val == RT_CAPABILITY_SUPPORT);
        if (dev->CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING) && isPcieBarSupport) {
            // 通过驱动接口指定范围申请，指定范围为0-2k
            error = deviceDrv->ModelIdAllocByRange(&allocId, dev->Id_(), dev->DevGetTsId(), 0U, 2047U); // 指定范围0-2k
        } else {
            error = deviceDrv->ModelIdAlloc(&allocId, dev->Id_(), dev->DevGetTsId());
        }
    }

    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Alloc model id failed, device_id=%u, retCode=%#x.", dev->Id_(),
            static_cast<uint32_t>(error));
        return error;
    }

    id_ = allocId;
    RT_LOG(RT_LOG_DEBUG, "Alloc model id success, device_id=%u, model_id=%d.", dev->Id_(), id_);

    return RT_ERROR_NONE;
}

rtError_t Model::Setup(Context* const contextIn)
{
    context_ = contextIn;
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    const uint32_t devId = dev->Id_();
    const uint32_t tsId = dev->DevGetTsId();

    rtError_t error = ModelIdAlloc();
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Alloc model id failed, tsId=%u, retCode=%#x!", tsId, static_cast<uint32_t>(error));
        return error;
    }

    error = deviceDrv->DevMemAllocWithBackupFlag(
        &aicpuModelInfo_, sizeof(rtAicpuModelInfo_t), RT_MEMORY_DEFAULT, devId,
        DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Malloc aicpu model info failed, model_id=%d, device_id=%u, retCode=%#x!", id_, devId,
            static_cast<uint32_t>(error));
        return error;
    }

    error = MallocDevValue(&id_, static_cast<uint32_t>(sizeof(int32_t)), &modeID_);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Malloc dev value failed, model_id=%d, device_id=%u, retCode=%#x!", id_, devId,
            static_cast<uint32_t>(error));
        return error;
    }

    error = MallocDevString("endGraph", &endGraphName_);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Malloc dev string[endGraph] failed, model_id=%d, device_id=%u, retCode=%#x!", id_, devId,
            static_cast<uint32_t>(error));
        return error;
    }

    error = MallocDevString("activeEntryStream", &activeStreamName_);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Malloc dev string[activeEntryStream] failed, model_id=%d, device_id=%u, retCode=%#x!", id_,
            devId, static_cast<uint32_t>(error));
        return error;
    }

    notifier_ = OsalFactory::CreateNotifier();
    COND_RETURN_AND_MSG_OUTER(notifier_ == nullptr, RT_ERROR_NOTIFY_NULL, ErrorCode::EE1013, sizeof(Notifier), "new");

    const uint32_t tsVersion = dev->GetTschVersion();
    if ((tsVersion >= static_cast<uint32_t>(TS_VERSION_MORE_LABEL))) {
        labelAllocator_ = new (std::nothrow) LabelAllocator(MAX_UINT16_NUM);
    } else {
        labelAllocator_ = new (std::nothrow) LabelAllocator(static_cast<uint16_t>(RT_MAX_LABEL_NUM));
    }
    COND_RETURN_AND_MSG_OUTER(
        labelAllocator_ == nullptr, RT_ERROR_LABEL_ALLOCATOR, ErrorCode::EE1013, sizeof(LabelAllocator), "new");

    if (dev->IsStarsPlatform()) {
        error = dev->Driver_()->DevMemAllocWithBackupFlag(
            &labelCountPtr_, sizeof(uint64_t), RT_MEMORY_DDR, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Malloc labelCountPtr failed, model_id=%d, retCode=%#x!", id_,
                static_cast<uint32_t>(error));
            return error;
        }
    }

    error = AllocExecutedTimesSvm();
    ERROR_RETURN(error, "Allocate model executed times SVM failed, retCode=%#x.", error);

    InitEmbeddedInnerHandle<Model>(this);
    if (modelType_ == RT_MODEL_CAPTURE_MODEL) {
        return static_cast<CaptureModel*>(this)->InitExecutionOrderEvent();
    }
    return error;
}

rtError_t Model::AllocExecutedTimesSvm(void)
{
    if (executedTimesSvm_ != nullptr) {
        return RT_ERROR_NONE;
    }

    Device* const dev = context_->Device_();
    Runtime* const runtime = Runtime::Instance();
    const rtMemType_t memType = runtime->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, sizeof(uint64_t));
    rtError_t error = dev->Driver_()->DevMemAllocWithBackupFlag(
        RtPtrToPtr<void**>(&executedTimesSvm_), sizeof(uint64_t), memType, dev->Id_(),
        DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Allocate model executed times SVM failed, retCode=%#x.", error);
        return error;
    }

    error = dev->Driver_()->MemSetSync(executedTimesSvm_, sizeof(uint64_t), 0xFFU, sizeof(uint64_t));
    if (error != RT_ERROR_NONE) {
        (void)dev->Driver_()->DevMemFree(executedTimesSvm_, dev->Id_());
        executedTimesSvm_ = nullptr;
        RT_LOG(RT_LOG_ERROR, "Initialize model executed times SVM failed, retCode=%#x.", error);
        return error;
    }
    RT_LOG(RT_LOG_INFO, "Allocate model executed times SVM success.");
    return RT_ERROR_NONE;
}

void Model::FreeExecutedTimesSvm(void)
{
    if (executedTimesSvm_ != nullptr) {
        Device* const dev = context_->Device_();
        (void)dev->Driver_()->DevMemFree(executedTimesSvm_, dev->Id_());
        executedTimesSvm_ = nullptr;
    }
}

rtError_t Model::AicpuModelDestroy()
{
    Stream* const defaultStream = context_->DefaultStream_();
    Device* const dev = defaultStream->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        RtAicpuModelParam param = {
            Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_DESTROY), executorFlag_, RtPtrToValue(aicpuModelInfo_)};
        return dev->GetCtrlSQ().SendAicpuModelMsg(RtCtrlMsgType::RT_CTRL_MSG_AICPU_MODEL_DESTROY, param);
    }
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        return AicpuMdlDestroy(this);
    }
    TaskFactory* const devTaskFactory = dev->GetTaskFactory();
    TaskInfo taskSubmit = {};
    rtError_t errorReason;
    TaskInfo* toAicpuTask = defaultStream->AllocTask(&taskSubmit, TS_TASK_TYPE_MODEL_TO_AICPU, errorReason);
    NULL_PTR_RETURN_MSG(toAicpuTask, errorReason);

    std::unique_ptr<TaskInfo, std::function<void(TaskInfo*)>> taskGuard(
        toAicpuTask, [=](TaskInfo* const recycleTask) { (void)devTaskFactory->Recycle(recycleTask); });

    (void)ModelToAicpuTaskInit(
        toAicpuTask, Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_DESTROY), executorFlag_,
        RtPtrToValue(aicpuModelInfo_));
    rtError_t error = dev->SubmitTask(toAicpuTask);
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to submit ModelToAicpuTask, model_id=%d, retCode=%#x!", id_,
            static_cast<uint32_t>(error));
        return error;
    }
    // release ownership of toAicpuTask
    (void)taskGuard.release();
    error = defaultStream->Synchronize();
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Stream synchronize failed, model_id=%d, stream_id=%d, retCode=%#x.", id_,
            defaultStream->Id_(), static_cast<uint32_t>(error));
    }
    return error;
}

rtError_t Model::TearDown()
{
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        return RT_ERROR_NONE;
    }

    DELETE_O(endGraphNotify_);

    rtError_t error = RT_ERROR_NONE;
    if (NeedLoadAicpuModelTask()) {
        error = AicpuModelDestroy();
        ERROR_RETURN_MSG_INNER(error, "Failed to destroy aicpu model, retCode=%#x.", static_cast<uint32_t>(error));
    }

    error = ClearMemory();
    ERROR_RETURN_MSG_INNER(error, "Failed to clear memory, retCode=%#x.", static_cast<uint32_t>(error));

    ResetBoundLabelsOnDestroy();
    return ModelDestroyCallback();
}

void Model::ResetBoundLabelsOnDestroy()
{
    const std::unique_lock<std::mutex> lk(labelMapMutex_);
    isModelDelete_ = true;
    for (auto& it : labelMap_) {
        it.second->UnbindModel();
    }
    labelMap_.clear();
}

void Model::FinalizeHostStateOnExit() noexcept
{
    DELETE_O(notifier_);
    DELETE_O(labelAllocator_);
    DELETE_A(modelSwitchInfo_);
    // Notify owns driver notify id, so direct exit must not delete it.
    endGraphNotify_ = nullptr;
    streams_.clear();
    hcclStreams_.clear();
    headStreams_.clear();
    argLoaderRecord_.clear();
    dmaAddrRecord_.clear();
    argActiveStreamRecord_.clear();
    mapAicpuTask_.clear();
    jettyInfoList_.clear();
    context_ = nullptr;
    aicpuModelInfo_ = nullptr;
    streamInfoPtr_ = nullptr;
    aicpuTaskInfoPtr_ = nullptr;
    queueInfoPtr_ = nullptr;
    executedTimesSvm_ = nullptr;
}

void Model::ReplaceArgHandle(const uint16_t streamId, const uint16_t taskId, void* argHandle)
{
    if (argHandle != nullptr) {
        const uint32_t key = (streamId << 16U) | taskId;
        auto iter = argLoaderRecord_.find(key);
        if (iter != argLoaderRecord_.end()) {
            iter->second = argHandle;
        }
    }
}

rtError_t Model::ClearMemory()
{
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    ArgLoader* const argLoaderObj = dev->ArgLoader_();

    rtError_t error;
    for (const auto& argHandle : argLoaderRecord_) {
        (void)argLoaderObj->Release(argHandle.second);
    }
    argLoaderRecord_.clear();

    for (struct DMA_ADDR curDmaAddr : dmaAddrRecord_) {
        error = deviceDrv->MemDestroyAddr(&curDmaAddr);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to free DMA address after converting memory address, retCode=%#x.",
            static_cast<uint32_t>(error));
    }
    dmaAddrRecord_.clear();
    for (void* const activeArgs : argActiveStreamRecord_) {
        (void)deviceDrv->DevMemFree(activeArgs, dev->Id_());
    }
    argActiveStreamRecord_.clear();

    for (auto& iter : mapAicpuTask_) {
        iter.second.clear();
    }
    mapAicpuTask_.clear();

    if (aicpuModelInfo_ != nullptr) {
        (void)deviceDrv->DevMemFree(aicpuModelInfo_, dev->Id_());
        aicpuModelInfo_ = nullptr;
    }

    if (streamInfoPtr_ != nullptr) {
        (void)deviceDrv->DevMemFree(streamInfoPtr_, dev->Id_());
        streamInfoPtr_ = nullptr;
    }

    if (aicpuTaskInfoPtr_ != nullptr) {
        (void)deviceDrv->DevMemFree(aicpuTaskInfoPtr_, dev->Id_());
        aicpuTaskInfoPtr_ = nullptr;
    }

    if (queueInfoPtr_ != nullptr) {
        (void)deviceDrv->DevMemFree(queueInfoPtr_, dev->Id_());
        queueInfoPtr_ = nullptr;
    }

    if (modeID_ != nullptr) {
        (void)deviceDrv->DevMemFree(modeID_, dev->Id_());
        modeID_ = nullptr;
    }

    if (endGraphName_ != nullptr) {
        (void)deviceDrv->DevMemFree(endGraphName_, dev->Id_());
        endGraphName_ = nullptr;
    }

    if (activeStreamName_ != nullptr) {
        (void)deviceDrv->DevMemFree(activeStreamName_, dev->Id_());
        activeStreamName_ = nullptr;
    }

    if (labelCountPtr_ != nullptr) {
        (void)deviceDrv->DevMemFree(labelCountPtr_, dev->Id_());
        labelCountPtr_ = nullptr;
    }

    if (funcCallHostMem_ != nullptr) {
        free(funcCallHostMem_);
        funcCallHostMem_ = nullptr;
    }

    if (baseFuncCallSvmMem_ != nullptr) {
        (void)deviceDrv->DevMemFree(baseFuncCallSvmMem_, dev->Id_());
        baseFuncCallSvmMem_ = nullptr;
        dfxPtr_ = nullptr;
        funcCallSvmMem_ = 0ULL;
    }

    if (funcCallDfxBaseSvmMem_ != nullptr) {
        (void)deviceDrv->DevMemFree(funcCallDfxBaseSvmMem_, dev->Id_());
        funcCallDfxBaseSvmMem_ = nullptr;
        dfxPtr_ = nullptr;
    }

    FreeExecutedTimesSvm();

    if (!dwqePiInfoDeviceAddr_.empty()) {
        (void)deviceDrv->DevMemFree(dwqePiInfoDeviceAddr_.front(), dev->Id_());
        dwqePiInfoDeviceAddr_.clear();
    }
    (void)MemWaitDevListFree(dev);

    funCallMemSize_ = 0ULL;

    return RT_ERROR_NONE;
}

rtError_t Model::CheckBindStream(const Stream* const streamIn) const
{
    NULL_PTR_RETURN_MSG(streamIn, RT_ERROR_STREAM_NULL);
    RT_LOG(RT_LOG_DEBUG, "Bind-Stream stream start, stream_id=%d.", streamIn->Id_());
    const int32_t streamId = streamIn->Id_();
    if (streamIn->Model_() != nullptr) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1007, streamId,
            RtFmtMsg(
                "The current stream has been bound to a model (model_id=%u) and cannot be bound to the input model "
                "(model_id=%u)",
                streamIn->Model_()->Id_(), Id_()));
        return RT_ERROR_STREAM_MODEL;
    }

    return RT_ERROR_NONE;
}

rtError_t Model::ModelBindTaskSubmit(Stream* const execStream, Stream* const streamIn, const uint32_t flag)
{
    Device* const dev = context_->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        return MdlBindTaskSubmit(this, streamIn, flag);
    }

    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* maintainceTask = nullptr;

    TaskFactory* const devTaskFactory = streamIn->Device_()->GetTaskFactory();
    /* HWTS does not support sink task pool */
    const rtModelStreamType_t streamType =
        (flag == static_cast<uint32_t>(RT_HEAD_STREAM)) ? RT_MODEL_HEAD_STREAM : RT_MODEL_WAIT_ACTIVE_STREAM;
    maintainceTask = execStream->AllocTask(&submitTask, TS_TASK_TYPE_MODEL_MAINTAINCE, errorReason);
    COND_PROC_RETURN_ERROR_MSG_INNER(maintainceTask == nullptr, errorReason, streams_.remove(streamIn);
                                     , "Failed to allocate maintenance task, stream_id=%d.", streamIn->Id_());
    rtError_t error = ModelMaintainceTaskInit(maintainceTask, MMT_STREAM_ADD, this, streamIn, streamType, 0U);
    if (error != RT_ERROR_NONE) {
        (void)devTaskFactory->Recycle(maintainceTask);
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to init model maintenance task, stream_id=%d, model_id=%d, retCode=%#x.",
            streamIn->Id_(), id_, error);
        return error;
    }

    error = dev->SubmitTask(maintainceTask);
    if (error != RT_ERROR_NONE) {
        (void)devTaskFactory->Recycle(maintainceTask);
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to submit model maintenance task, stream_id=%d, model_id=%d, retCode=%#x.",
            streamIn->Id_(), id_, error);
        return error;
    }
    return error;
}

rtError_t Model::EnterBindStream(Stream* const streamIn, const uint32_t flag)
{
    Device* const dev = context_->Device_();
    if (dev->IsStarsPlatform()) {
        streamIn->SetBindFlag(false); // set bind flag false for model stream reuse;
        streamIn->SetModel(this);
        streamIn->SetBindFlag(true);  // set bind flag for alloc task resource;
        rtError_t error = RT_ERROR_NONE;
        if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
            error = dev->GetCtrlSQ().SendModelBindMsg(this, streamIn, flag);
        } else {
            Stream* const execStream = context_->DefaultStream_();
            error = ModelBindTaskSubmit(execStream, streamIn, flag);
            ERROR_RETURN_MSG_INNER(
                error, "Failed to submit the model (model_id=%d) bind task for stream (stream_id=%d), retCode=%#x.",
                id_, streamIn->Id_(), static_cast<uint32_t>(error));
            error = execStream->Synchronize();
        }
        if (error != RT_ERROR_NONE) {
            streamIn->SetModel(nullptr);
            streamIn->SetBindFlag(false);
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Failed to bind the stream (stream_id=%d) to the model (model_id=%d), retCode=%#x.",
                streamIn->Id_(), id_, static_cast<uint32_t>(error));
            return error;
        }
        streamIn->SetDebugRegister(IsDebugRegister());
        return RT_ERROR_NONE;
    } else {
        Stream* const execStream = streamIn;
        rtError_t error = ModelBindTaskSubmit(execStream, streamIn, flag);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to submit model bind task, model_id=%u, stream_id=%d, retCode=%#x.", Id_(), streamIn->Id_(),
            error);

        streamIn->SetModel(this);
        streamIn->SetBindFlag(true); // set bind flag for alloc task resource
        return RT_ERROR_NONE;
    }
}

rtError_t Model::BindStream(Stream* const streamIn, const uint32_t flag)
{
    rtError_t error = CheckBindStream(streamIn);
    if (error != RT_ERROR_NONE) {
        return error;
    }

    ModelPushFrontStream(streamIn);
    if (flag == static_cast<uint32_t>(RT_HEAD_STREAM)) {
        headStreams_.push_back(streamIn);
    }

    /* AICPU streamIn no need sent to TS */
    if ((streamIn->Flags() & RT_STREAM_AICPU) != 0U) {
        streamIn->SetModel(this);
        return RT_ERROR_NONE;
    }

    error = EnterBindStream(streamIn, flag);
    if (error != RT_ERROR_NONE) {
        ModelRemoveStream(streamIn);
        if (flag == static_cast<uint32_t>(RT_HEAD_STREAM)) {
            headStreams_.remove(streamIn);
        }
        return error;
    }

    streamIn->InsertCacheStream();
    RT_LOG(RT_LOG_DEBUG, "bind stream end, stream_id=%d, model_id=%d.", streamIn->Id_(), id_);
    return RT_ERROR_NONE;
}

rtError_t Model::DisableSq(const Stream* const streamIn) const
{
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    const uint32_t sqId = streamIn->GetSqId();
    const uint32_t tsId = dev->DevGetTsId();
    const uint32_t deviceId = dev->Id_();

    const rtError_t error = deviceDrv->DisableSq(deviceId, tsId, sqId);
    ERROR_RETURN_MSG_INNER(
        error, "Disable sq failed, stream_id=%d, sq_id=%u, device_id=%u, retCode=%#x.", streamIn->Id_(), sqId, deviceId,
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t Model::ModelUnBindTaskSubmit(Stream* const streamIn, const bool force)
{
    if (streamIn->IsAutoSplitSq() && !streamIn->IsTsBind()) {
        RT_LOG(RT_LOG_INFO, "no need to send unbind task, model_id=%u, stream_id=%d.", Id_(), streamIn->Id_());
        ModelRemoveStream(streamIn);
        return RT_ERROR_NONE;
    }
    Device* const dev = context_->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        return MdlUnBindTaskSubmit(this, streamIn, force);
    }

    /* HWTS does not support sink task pool */
    rtError_t syncRet = RT_ERROR_NONE;
    if (Runtime::Instance()->IsSupportOpTimeoutMs()) {
        syncRet = streamIn->ModelWaitForTask(streamIn->GetLastTaskId(), false);
    } else {
        syncRet = streamIn->Synchronize();
    }
    COND_RETURN_ERROR_MSG_INNER(
        syncRet != RT_ERROR_NONE, syncRet, "Failed to wait for all tasks in the stream to complete, stream_id=%d.",
        streamIn->Id_());
    streams_.remove(streamIn);

    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        return dev->GetCtrlSQ().SendModelUnbindMsg(this, streamIn, force);
    }
    TaskFactory* const devTaskFactory = context_->Device_()->GetTaskFactory();
    Stream* const defaultStream = context_->DefaultStream_();
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* maintainceTask = defaultStream->AllocTask(&submitTask, TS_TASK_TYPE_MODEL_MAINTAINCE, errorReason);
    NULL_PTR_RETURN_MSG(maintainceTask, errorReason);

    (void)ModelMaintainceTaskInit(maintainceTask, MMT_STREAM_DEL, this, streamIn, RT_MODEL_HEAD_STREAM, 0U);

    rtError_t error = context_->Device_()->SubmitTask(maintainceTask);
    if ((!force) && (error != RT_ERROR_NONE)) {
        (void)devTaskFactory->Recycle(maintainceTask);
        streams_.push_front(streamIn);
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to submit model maintenance task, stream_id=%d, model_id=%d, retCode=%#x.",
            streamIn->Id_(), id_, error);
        return error;
    }
    error = (context_->DefaultStream_())->Synchronize();
    if (error != RT_ERROR_NONE) {
        streams_.push_front(streamIn);
        return error;
    }
    return RT_ERROR_NONE;
}

rtError_t Model::UnbindStream(Stream* const streamIn, const bool force)
{
    NULL_PTR_RETURN(streamIn, RT_ERROR_STREAM_NULL);

    const int32_t streamId = streamIn->Id_();
    RT_LOG(RT_LOG_DEBUG, "unbind stream start, stream_id=%d, model_id=%d.", streamId, id_);

    COND_RETURN_AND_MSG_OUTER(
        !streamIn->IsModelStream() || (streamIn->Model_()->Id_() != static_cast<uint32_t>(id_)), RT_ERROR_STREAM_MODEL,
        ErrorCode::EE4002,
        RtFmtMsg(
            "The specified stream (stream_id=%d) is not bound to the current model (model_id=%d).", streamId, id_));

    /* AICPU streamIn no need sent to TS */
    if ((streamIn->Flags() & RT_STREAM_AICPU) != 0U) {
        ModelRemoveStream(streamIn);
        streamIn->SetModel(nullptr);
        headStreams_.remove(streamIn);
        return RT_ERROR_NONE;
    }

    rtError_t error = ModelUnBindTaskSubmit(streamIn, force);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to unbind the stream from the model, stream_id=%d, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    if (Runtime::Instance()->GetConnectUbFlag()) {
        for (const JettyType type : MODEL_JETTY_TYPES) {
            (void)StreamJettyHandler::ReleaseJetty(streamIn, type, true);
        }
    }
    streamIn->SetModel(nullptr);
    streamIn->SetBindFlag(false);
    streamIn->EraseCacheStream();
    headStreams_.remove(streamIn);
    RT_LOG(RT_LOG_INFO, "unbind stream end, stream_id=%d, model_id=%d.", streamId, id_);
    return RT_ERROR_NONE;
}

rtError_t Model::AddStream(Stream* const streamIn, const uint32_t flag)
{
    rtError_t error = CheckBindStream(streamIn);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    ModelPushFrontStream(streamIn);
    if (flag == static_cast<uint32_t>(RT_HEAD_STREAM)) {
        headStreams_.push_back(streamIn);
    }

    /* AICPU streamIn no need sent to TS */
    if ((streamIn->Flags() & RT_STREAM_AICPU) != 0U) {
        streamIn->SetModel(this);
        return RT_ERROR_NONE;
    }

    streamIn->SetModel(this);
    streamIn->SetBindFlag(true); // set bind flag for alloc task resource
    streamIn->InsertCacheStream();
    RT_LOG(RT_LOG_DEBUG, "add stream to model end, stream_id=%d, model_id=%d.", streamIn->Id_(), id_);
    return RT_ERROR_NONE;
}

rtError_t Model::DelStream(Stream* const streamIn)
{
    NULL_PTR_RETURN(streamIn, RT_ERROR_STREAM_NULL);

    const int32_t streamId = streamIn->Id_();
    RT_LOG(RT_LOG_DEBUG, "del stream from model start, stream_id=%d, model_id=%d.", streamId, id_);

    COND_RETURN_ERROR_MSG_INNER(
        !streamIn->IsModelStream() || (streamIn->Model_()->Id_() != static_cast<uint32_t>(id_)), RT_ERROR_STREAM_MODEL,
        "Failed to unbind the stream from the model. The specified stream is not bound to the current model. "
        "stream_id=%d, specified model_id=%d.",
        streamId, id_);

    /* AICPU streamIn no need sent to TS */
    if ((streamIn->Flags() & RT_STREAM_AICPU) != 0U) {
        ModelRemoveStream(streamIn);
        streamIn->SetModel(nullptr);
        headStreams_.remove(streamIn);
        return RT_ERROR_NONE;
    }
    ModelRemoveStream(streamIn);
    streamIn->SetModel(nullptr);
    streamIn->SetBindFlag(false);
    streamIn->EraseCacheStream();
    headStreams_.remove(streamIn);
    RT_LOG(RT_LOG_INFO, "del stream from model end, stream_id=%d, model_id=%d.", streamId, id_);
    return RT_ERROR_NONE;
}

rtError_t Model::BindSqPerStream(Stream* const streamIn, const uint32_t flag)
{
    if (context_->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        return context_->Device_()->GetCtrlSQ().SendModelBindMsgOnly(this, streamIn, flag);
    }
    Stream* execStream = context_->GetCtrlSQStream();
    rtError_t error = ModelBindTaskSubmit(execStream, streamIn, flag);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit model bind task, model_id=%d, stream_id=%d, sq_id=%u, retCode=%#x.", id_,
        streamIn->Id_(), streamIn->GetSqId(), static_cast<uint32_t>(error));

    error = execStream->Synchronize();
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Stream synchronize failed, model_id=%d, stream_id=%d, sq_id=%u, retCode=%#x.",
        id_, streamIn->Id_(), streamIn->GetSqId(), static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t Model::UnBindSqPerStream(Stream* const streamIn)
{
    if (streamIn->GetSqId() == UINT32_MAX) {
        RT_LOG(RT_LOG_INFO, "no need to unbind sq, stream_id=%d, model_id=%d.", streamIn->Id_(), id_);
        return RT_ERROR_NONE;
    }

    Device* const dev = context_->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        return MdlUnBindTaskSubmit(this, streamIn, true);
    }

    const rtError_t syncRet = streamIn->Synchronize();
    COND_RETURN_ERROR_MSG_INNER(
        syncRet != RT_ERROR_NONE, syncRet,
        "Stream Synchronize failed, model_id=%d, stream_id=%d, sq_id=%u, retCode=%#x.", id_, streamIn->Id_(),
        streamIn->GetSqId(), static_cast<uint32_t>(syncRet));

    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        return dev->GetCtrlSQ().SendModelUnbindMsgOnly(this, streamIn);
    }

    Stream* execStream = context_->GetCtrlSQStream();
    TaskFactory* const devTaskFactory = context_->Device_()->GetTaskFactory();
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* maintainceTask = execStream->AllocTask(&submitTask, TS_TASK_TYPE_MODEL_MAINTAINCE, errorReason);
    NULL_PTR_RETURN_MSG(maintainceTask, errorReason);

    (void)ModelMaintainceTaskInit(maintainceTask, MMT_STREAM_DEL, this, streamIn, RT_MODEL_HEAD_STREAM, 0U);

    rtError_t error = context_->Device_()->SubmitTask(maintainceTask);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, (void)devTaskFactory->Recycle(maintainceTask),
        "Failed to submit task, model_id=%d, stream_id=%d, sq_id=%u, retCode=%#x.", id_, streamIn->Id_(),
        streamIn->GetSqId(), static_cast<uint32_t>(error));

    error = execStream->Synchronize();
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Stream Synchronize failed, model_id=%d, stream_id=%d, sq_id=%u, retCode=%#x.",
        id_, streamIn->Id_(), streamIn->GetSqId(), static_cast<uint32_t>(error));

    return error;
}

// 未解耦模型通过汇总错误中的 SQ ID 反查源流；解耦模型的内部故障由实际任务 CQE 定位。
uint32_t Model::GetStreamIdBySqId(const uint16_t sqId) const
{
    for (auto stm : StreamList_()) {
        if (stm->GetSqId() == sqId) {
            return static_cast<uint32_t>(stm->Id_());
        }
    }

    return UINT32_MAX;
}

rtError_t Model::SendSqe(void)
{
    COND_PROC((IsSendSqe() == true), return RT_ERROR_NONE);
    const uint32_t deviceId = Context_()->Device_()->Id_();

    auto* capMdl = dynamic_cast<CaptureModel*>(this);
    COND_RETURN_ERROR(
        (capMdl == nullptr) || (!capMdl->IsSoftwareSqEnable()), RT_ERROR_INVALID_VALUE,
        "Invalid capture model, device_id=%u, model_id=%u, model_type=%s, isCaptureModel=%u", deviceId, Id_(),
        ModelTypeToString(GetModelType()).c_str(), (capMdl != nullptr));

    for (LogicSq* logicSq : capMdl->GetLogicSqs()) {
        if (logicSq->GetSqeNum() == 0U) {
            continue;
        }

        uint32_t streamId = IsSupportDecoupling() ? UINT32_MAX : logicSq->GetStreamId();
        const rtError_t ret = Context_()->Device_()->Driver_()->StreamTaskFill(
            deviceId, streamId, logicSq->GetDeviceSqeAddr(), RtPtrToPtr<uint8_t*>(logicSq->GetHostSqeAddr()),
            logicSq->GetSqeNum());
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret,
            "fill stream task for logicSq failed. device_id=%u, logicSqId=%u, streamId=%u, sqe_num=%u, retCode=%#x.",
            deviceId, logicSq->Id_(), streamId, logicSq->GetSqeNum(), static_cast<uint32_t>(ret));
    }

    SetIsSendSqe(true);
    return RT_ERROR_NONE;
}

rtError_t Model::SendSqeForAutoSplit(void)
{
    COND_PROC((IsSendSqe() == true), return RT_ERROR_NONE);
    const uint32_t deviceId = Context_()->Device_()->Id_();

    for (auto stm : StreamList_()) {
        COND_PROC(((stm->Flags() & RT_STREAM_AICPU) != 0U), continue);
        const uint32_t totalSqeNum = stm->GetDelayRecycleTaskSqeNum();
        if (totalSqeNum != 0U) {
            const rtError_t ret = Context_()->Device_()->Driver_()->StreamTaskFill(
                deviceId, static_cast<uint32_t>(stm->Id_()), RtValueToPtr<void*>(stm->GetSqBaseAddr()),
                RtPtrToPtr<void*, uint8_t*>(stm->GetSqeBuffer()), totalSqeNum);
            COND_RETURN_ERROR(
                (ret != RT_ERROR_NONE), ret,
                "StreamTaskFill failed. device_id=%u, software_sq_enable=%d, auto_split_sq=%d, "
                "stream_id=%d, model_id=%u, sqe_num=%u, retCode=%#x.",
                deviceId, stm->IsSoftwareSqEnable(), stm->IsAutoSplitSq(), stm->Id_(), Id_(), totalSqeNum,
                static_cast<uint32_t>(ret));
        }

        RT_LOG(
            RT_LOG_INFO,
            "send sqe success, device_id=%u, software_sq_enable=%d, auto_split_sq=%d, stream_id=%d, model_id=%u, "
            "sqe_num=%u, sq_addr=0x%llx.",
            deviceId, stm->IsSoftwareSqEnable(), stm->IsAutoSplitSq(), stm->Id_(), Id_(), totalSqeNum,
            stm->GetSqBaseAddr());
    }

    SetIsSendSqe(true);
    return RT_ERROR_NONE;
}

rtError_t Model::ConfigSqTail(void) const
{
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = Context_()->Device_();
    /* config sq tail */
    for (auto stm : StreamList_()) {
        COND_PROC(((stm->Flags() & RT_STREAM_AICPU) != 0U), continue);
        error = dev->Driver_()->SetSqTail(dev->Id_(), dev->DevGetTsId(), stm->GetSqId(), stm->GetCurSqPos());
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "set sq tail failed, device_id=%u, model_id=%u, software_sq_enable=%d, auto_split_sq=%d, stream_id=%d, "
            "sq_id=%u, retCode=%#x.",
            dev->Id_(), Id_(), stm->IsSoftwareSqEnable(), stm->IsAutoSplitSq(), stm->Id_(), stm->GetSqId(),
            static_cast<uint32_t>(error));
    }
    return error;
}

rtError_t Model::BuildSqCqForAutoSplit()
{
    COND_RETURN_AND_MSG_OUTER(
        static_cast<uint32_t>(StreamList_().size()) == 0U, RT_ERROR_MODEL_STREAM, ErrorCode::EE1018,
        "Ending model running instance build",
        RtFmtMsg(
            "The model running instance (model_id=%u) does not contain any stream. Before ending model running "
            "instance build, you need to call the aclmdlRIBindStream API to bind a stream to the model running "
            "instance.",
            Id_()));
    Device* const dev = Context_()->Device_();
    uint32_t streamNum = 0U;
    rtError_t error;
    for (auto stm : StreamList_()) {
        COND_PROC((((stm->Flags() & RT_STREAM_AICPU) != 0U) || (stm->isModelComplete)), continue);
        streamNum++;
        error = stm->AllocAutoSplitSqAddr();
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error,
            "AllocAutoSplitSqAddr failed. device_id=%u, stream_id=%d, "
            "model_id=%u, retCode=%#x.",
            dev->Id_(), stm->Id_(), Id_(), static_cast<uint32_t>(error));
    }
    if (streamNum == 0U) {
        return RT_ERROR_NONE;
    }

    if (modelSwitchInfo_ == nullptr) {
        modelSwitchInfo_ = new (std::nothrow) struct sq_switch_stream_info[streamNum]();
        COND_PROC_RETURN_AND_MSG_OUTER(
            modelSwitchInfo_ == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013,
            RT_LOG(
                RT_LOG_ERROR, "new sq switch info failed, model_id=%u, auto_split_sq=%d, sq_num=%u.", Id_(),
                IsAutoSplitSq(), streamNum),
            sizeof(sq_switch_stream_info) * streamNum, "new");
    }
    uint32_t index = 0U;
    for (auto stm : StreamList_()) {
        COND_PROC((((stm->Flags() & RT_STREAM_AICPU) != 0U) || stm->isModelComplete), continue);
        /* prepare sq switch Info */
        modelSwitchInfo_[index].stream_id = static_cast<uint32_t>(stm->Id_());
        modelSwitchInfo_[index].sq_id = stm->GetSqId();
        modelSwitchInfo_[index].sq_depth = stm->GetSqDepth();
        modelSwitchInfo_[index].stream_mem = RtValueToPtr<void*>(stm->GetSqBaseAddr());
        modelSwitchInfo_[index].ts_agent_flag = false;
        modelSwitchInfo_[index].by_pass_stream_id_flag = false;
        index++;
        RT_LOG(
            RT_LOG_INFO,
            "stream bind sq, device_id=%u, model_id=%u, auto_split_sq=%d, stream_id=%d, sq_id=%u, sq_tail=%u, "
            "sq_depth=%u.",
            dev->Id_(), Id_(), stm->IsAutoSplitSq(), stm->Id_(), stm->GetSqId(), stm->GetCurSqPos(), stm->GetSqDepth());
    }

    /* switch stream to sq */
    error = dev->Driver_()->SqSwitchStreamBatch(dev->Id_(), modelSwitchInfo_, streamNum);
    if (error == RT_ERROR_DRV_NOT_SUPPORT) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1016, "Ending model running instance build",
            "The driver does not support binding streams to the SQ/CQ");
    }
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error,
        "stream bind sq failed, device_id=%u, model_id=%u, auto_split_sq=%d, sq_num=%u, retCode=%#x.", dev->Id_(),
        Id_(), IsAutoSplitSq(), streamNum, static_cast<uint32_t>(error));

    error = StreamJettyHandler::PrepareDwqeJetty(this);
    ERROR_RETURN_MSG_INNER(
        error, "Prepare DWQE SQEs failed, model_id=%u, retCode=%#x.", Id_(), static_cast<uint32_t>(error));

    error = SendSqeForAutoSplit();
    ERROR_RETURN_MSG_INNER(
        error, "Send sqe failed, model_id=%u, auto_split_sq=%d, retCode=%#x.", Id_(), IsAutoSplitSq(),
        static_cast<uint32_t>(error));

    for (auto stm : StreamList_()) {
        COND_PROC((((stm->Flags() & RT_STREAM_AICPU) != 0U) || stm->IsTsBind()), continue);
        uint32_t streamFlag = static_cast<uint32_t>(RT_INVALID_FLAG);
        COND_PROC(IsModelHeadStream(stm), streamFlag = RT_HEAD_STREAM);
        error = EnterBindStream(stm, streamFlag);
        COND_PROC(error != RT_ERROR_NONE, break);
    }
    ERROR_RETURN_MSG_INNER(
        error, "Bind stream to model failed, model_id=%u, auto_split_sq=%d, retCode=%#x.", Id_(), IsAutoSplitSq(),
        static_cast<uint32_t>(error));

    error = ConfigSqTail();
    ERROR_RETURN_MSG_INNER(
        error, "Config sq tail failed, model_id=%u, auto_split_sq=%d, retCode=%#x.", Id_(), IsAutoSplitSq(),
        static_cast<uint32_t>(error));

    return RT_ERROR_NONE;
}

rtError_t Model::LoadComplete()
{
    if (IsAutoSplitSq()) {
        const rtError_t error = BuildSqCqForAutoSplit();
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Failed to build SQ/CQ, model_id=%u, auto_split_sq=%d.", Id_(),
            IsAutoSplitSq());
    }
    Device* const dev = context_->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        return ModelLoadCompleteByStream(this);
    }

    return LoadCompleteByStream();
}

rtError_t Model::SendAicpuModelLoadMsg(Stream* stream) const
{
    RT_LOG(RT_LOG_DEBUG, "packet model info for aicpu engine, model_id=%u, stream_id=%d.", Id_(), stream->Id_());
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* aicpuTask = stream->AllocTask(&submitTask, TS_TASK_TYPE_MODEL_TO_AICPU, errorReason);
    NULL_PTR_RETURN_MSG(aicpuTask, errorReason);

    (void)ModelToAicpuTaskInit(
        aicpuTask, Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_LOAD), executorFlag_, RtPtrToValue(aicpuModelInfo_));
    rtError_t error = stream->Device_()->SubmitTask(aicpuTask);
    if (error != RT_ERROR_NONE) {
        (void)stream->Device_()->GetTaskFactory()->Recycle(aicpuTask);
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to submit aicpu model load task, model_id=%d, retCode=%#x.", id_,
            static_cast<uint32_t>(error));
    }
    return error;
}

rtError_t Model::UpdateLabelCountPtr() const
{
    Device* const dev = context_->Device_();
    if (dev->IsStarsPlatform()) {
        const rtError_t error = dev->Driver_()->MemCopySync(
            labelCountPtr_, sizeof(uint64_t), &labelCount_, sizeof(uint64_t), RT_MEMCPY_HOST_TO_DEVICE);
        if (error != RT_ERROR_NONE) {
            COND_RETURN_AND_MSG_OUTER(
                error == RT_ERROR_DRV_NOT_SUPPORT, error, ErrorCode::EE1016, "Updating model label metadata",
                "The driver does not support synchronous host-to-device memory copy");
            ERROR_RETURN_MSG_INNER(error, "Failed to copy label count, retCode=%#x.", static_cast<uint32_t>(error));
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Model::LoadCompleteByStreamPrep(Stream*& stream)
{
    rtError_t error = PacketAicpuModelInfo();
    ERROR_RETURN_MSG_INNER(error, "Failed to packet aicpu model task, retCode=%#x.", static_cast<uint32_t>(error));
    const bool isNeedLoadAicpuModel = NeedLoadAicpuModelTask();
    Device* const dev = context_->Device_();
    if (isNeedLoadAicpuModel) {
        COND_RETURN_AND_MSG_OUTER(
            endGraphNum_ != 1U, RT_ERROR_MODEL_ENDGRAPH, ErrorCode::EE1018, "Ending model running instance build",
            "Before ending model running instance build, you need to call the aclmdlRIEndTask API to mark task "
            "delivery end in the stream");
        error = context_->StreamCreate(static_cast<uint32_t>(RT_STREAM_PRIORITY_DEFAULT), 0U, &stream);
        ERROR_RETURN_MSG_INNER(error, "Failed to create model load stream, retCode=%#x.", static_cast<uint32_t>(error));
        RT_LOG(RT_LOG_DEBUG, "create an aicpu stream for model load, model_id=%u, stream_id=%d.", Id_(), stream->Id_());
    } else if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        COND_RETURN_AND_MSG_OUTER(
            streams_.empty(), RT_ERROR_MODEL_STREAM, ErrorCode::EE1018, "Ending model running instance build",
            RtFmtMsg(
                "The model running instance (model_id=%u) does not contain any stream. Before ending model running "
                "instance build, you need to call the aclmdlRIBindStream API to bind a stream to the model running "
                "instance",
                Id_()));
        stream = context_->GetCtrlSQStream();
        RT_LOG(RT_LOG_DEBUG, "use ctrl sq for model load");
    } else {
        COND_RETURN_AND_MSG_OUTER(
            streams_.empty(), RT_ERROR_MODEL_STREAM, ErrorCode::EE1018, "Ending model running instance build",
            RtFmtMsg(
                "The model running instance (model_id=%u) does not contain any stream. Before ending model running "
                "instance build, you need to call the aclmdlRIBindStream API to bind a stream to the model running "
                "instance",
                Id_()));
        stream = context_->DefaultStream_();
        RT_LOG(RT_LOG_DEBUG, "use default stream for model load");
    }

    error = UpdateLabelCountPtr();
    if (error != RT_ERROR_NONE) {
        ERROR_RETURN_MSG_INNER(error, "Failed to copy label count, retCode=%#x.", static_cast<uint32_t>(error));
    }
    COND_RETURN_AND_MSG_OUTER(
        (endGraphNotify_ == nullptr) && dev->IsStarsPlatform() && (GetModelExecutorType() != EXECUTOR_AICPU),
        RT_ERROR_MODEL_NOT_END, ErrorCode::EE1018, "aclmdlRIBuildEnd",
        "Before calling aclmdlRIBuildEnd, you must call aclmdlRIEndTask to mark the end of task delivery in the "
        "stream");
    return RT_ERROR_NONE;
}

bool Model::CheckSqQuery(const Stream* const stm) const
{
    if (stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_STREAM_LOAD_COMPLETE_TO_RTSQ)) {
        if ((stm->Flags() & RT_STREAM_AICPU) != 0) {
            return false;
        }
        return true;
    }

    return false;
}

rtError_t Model::LoadCompleteByStreamPostp(Stream* const stream)
{
    const bool isNeedLoadAicpuModel = NeedLoadAicpuModelTask();
    stream->isModelComplete = true;
    rtError_t error = stream->Synchronize();
    ERROR_RETURN_MSG_INNER(error, "Failed to synchronize default stream, retCode=%#x.", static_cast<uint32_t>(error));
    isModelComplete_ = true;
    SetFirstExecute(true);
    for (Stream* const sinkStream : streams_) {
        if (!CheckSqQuery(sinkStream)) {
            break;
        }
        const uint32_t sqId = sinkStream->GetSqId();
        const uint32_t tsId = sinkStream->Device_()->DevGetTsId();
        const uint32_t devId = sinkStream->Device_()->Id_();
        const uint32_t flags = sinkStream->Flags();
        Driver* driver = sinkStream->Device_()->Driver_();
        uint16_t devTail = 0;
        const uint32_t totalTask = sinkStream->GetCurSqPos();
        if ((flags & RT_STREAM_AICPU) != 0U) {
            continue;
        }
        mmTimespec timeBegin = mmGetTickCount();
        uint64_t diff = 0ULL;
        do {
            COND_PROC(driver->GetSqTail(devId, tsId, sqId, devTail) != RT_ERROR_NONE, break);
            diff = GetTimeInterval(timeBegin);
        } while ((devTail < static_cast<uint16_t>(totalTask)) && (diff <= MAX_WAIT_TIME)); // Max wait time is 5000 ms
        COND_PROC(
            (diff > MAX_WAIT_TIME),
            RT_LOG(
                RT_LOG_EVENT,
                "refresh SqTail time is more than 5s, model_id=%u, stream_id=%d, devTail=%hu, totalTask=%u", Id_(),
                sinkStream->Id_(), devTail, totalTask));
    }

    if (isNeedLoadAicpuModel) {
        error = context_->StreamDestroy(stream);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to destroy model load stream, retCode=%#x.", static_cast<uint32_t>(error));
        RT_LOG(
            RT_LOG_DEBUG, "destroy an aicpu stream for model load, model_id=%u, stream_id=%d.", Id_(), stream->Id_());
    }

    return RT_ERROR_NONE;
}

rtError_t Model::LoadCompleteByStream(void)
{
    Stream* stream = nullptr;
    rtError_t syncError = RT_ERROR_NONE;
    rtError_t error = LoadCompleteByStreamPrep(stream);
    ERROR_RETURN(error, "Preprocess of load completion failed, retCode=%#x.", static_cast<uint32_t>(error));
    /* Mini should notify TS model load success for benchmarks,
    and decoupling model load with NPU power for lite */
    TaskInfo submitTask = {};
    TaskInfo submitTaskInfo = {};
    TaskInfo* maintainceTask = nullptr;

    const bool isNeedLoadAicpuModel = NeedLoadAicpuModelTask();
    Device* const dev = stream->Device_();
    TaskFactory* const devTaskFactory = dev->GetTaskFactory();
    rtError_t errorReason;
    // per sink stream load complete for mini/cloud
    for (Stream* const sinkStream : streams_) {
        if (((sinkStream->Flags() & RT_STREAM_AICPU) != 0)) {
            continue;
        }

        if (!dev->IsStarsPlatform()) {
            maintainceTask = sinkStream->AllocTask(&submitTask, TS_TASK_TYPE_MODEL_MAINTAINCE, errorReason);
            NULL_PTR_RETURN_MSG(maintainceTask, errorReason);

            (void)ModelMaintainceTaskInit(
                maintainceTask, MMT_STREAM_LOAD_COMPLETE, this, sinkStream, RT_MODEL_HEAD_STREAM, firstTaskId_);

            error = dev->SubmitTask(maintainceTask);
            ERROR_GOTO_MSG_INNER(
                error, ERROR_TASK, "Failed to submit stream load complete task, retCode=%#x.",
                static_cast<uint32_t>(error));
            error = sinkStream->Synchronize();
            syncError = ((syncError == RT_ERROR_NONE) ? error : syncError);
        }
    }
    ERROR_RETURN_MSG_INNER(
        syncError, "Failed to synchronize sink stream, retCode=%#x.", static_cast<uint32_t>(syncError));

    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        error = dev->GetCtrlSQ().SendModelLoadCompleteMsg(this, firstTaskId_);
        ERROR_RETURN_MSG_INNER(error, "SendModelLoadCompleteMsg failed, retCode=%#x.", static_cast<uint32_t>(error));
    } else {
        maintainceTask = stream->AllocTask(&submitTaskInfo, TS_TASK_TYPE_MODEL_MAINTAINCE, errorReason);
        NULL_PTR_RETURN_MSG(maintainceTask, errorReason);

        (void)ModelMaintainceTaskInit(
            maintainceTask, MMT_MODEL_PRE_PROC, this, stream, RT_MODEL_HEAD_STREAM, firstTaskId_);

        error = dev->SubmitTask(maintainceTask);
        ERROR_GOTO_MSG_INNER(
            error, ERROR_TASK, "Failed to submit model pre proc task, retCode=%#x.", static_cast<uint32_t>(error));
    }
    SetNeedSubmitTask(true);
    if (isNeedLoadAicpuModel) {
        error = SendAicpuModelLoadMsg(stream);
        ERROR_RETURN_MSG_INNER(error, "SendAicpuModelLoadMsg failed, retCode=%#x.", static_cast<uint32_t>(error));
    }
    error = LoadCompleteByStreamPostp(stream);
    ERROR_RETURN(error, "Postprocess of load completion failed, retCode=%#x.", static_cast<uint32_t>(error));

    return error;
ERROR_TASK:
    (void)devTaskFactory->Recycle(maintainceTask);
    return error;
}

void Model::ExecuteComplete(void) { (void)notifier_->Triger(); }

rtError_t Model::SynchronizeExecute(Stream* const stm, int32_t timeout)
{
    uint64_t time1;
    uint64_t time2;
    uint64_t time4;
    const mmTimespec timeBegin = mmGetTickCount();
    NULL_PTR_RETURN_MSG(stm, RT_ERROR_STREAM_NULL);
    COND_RETURN_ERROR_MSG_INNER(
        stm->Context_() != context_, RT_ERROR_STREAM_CONTEXT,
        "Stream does not belong to the current context, stream_id=%u.", stm->Id_());
    // Capture the mode before submission so this model execution keeps the same policy.
    const uint32_t mode = stm->Context_()->GetDeviceFlags();
    rtError_t error = RT_ERROR_NONE;
    const uint32_t executeType = ModelExecuteType();
    RT_LOG(
        RT_LOG_DEBUG, "sync execute stream, model execute type=%u, model_id=%u, stream_id=%d.", executeType, Id_(),
        stm->Id_());

    stm->SetSyncMdlId(id_);
    Device* const dev = context_->Device_();
    COND_RETURN_AND_MSG_OUTER(
        (endGraphNotify_ == nullptr) && dev->IsStarsPlatform() && (executeType != EXECUTOR_AICPU),
        RT_ERROR_MODEL_NOT_END, ErrorCode::EE1018, "Model execution",
        "Before calling rtModelExecute, you must call rtEndGraph to deliver the endgraph flag to the stream of the "
        "model");
    bool isNeedExecuteTimeoutMinotor =
        dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_EXECUTE_TIMEOUT_MONITOR);
    time1 = GetTimeInterval(timeBegin);
    const bool needModelExecGuard = dev->IsStarsPlatform();
    const bool needExecuteGroupLock = needModelExecGuard && (executeType != EXECUTOR_AICPU);
    if (needModelExecGuard) {
        // Increment the model-exec reference before submission and release it after ModelExecStreamSync;
        // stream sync must not receive CQEs meanwhile.
        stm->EnterModelExec();
    }
    ScopeGuard modelExecGuard([stm, needModelExecGuard]() {
        if (needModelExecGuard) {
            stm->ExitModelExec();
        }
    });
    if (needExecuteGroupLock) {
        ModelExecuteGroupLock(stm);
    }
    ScopeGuard executeGroupGuard([stm, needExecuteGroupLock]() {
        if (needExecuteGroupLock) {
            ModelExecuteGroupUnLock(stm);
        }
    });
    error = SubmitExecuteTask(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit exeTask, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    time2 = GetTimeInterval(timeBegin);
    if (needExecuteGroupLock) {
        error = EndGraphNtyWait(endGraphNotify_, stm, MAX_UINT32_NUM);
        ERROR_RETURN_MSG_INNER(error, "Failed to wait notify, retCode=%#x.", static_cast<uint32_t>(error));

        error = ModelSerialSchedPostProc(stm, endGraphNotify_, this);
        ERROR_RETURN_MSG_INNER(error, "Model serial sched post proc failed, stream_id=%d.", stm->Id_());

        SyncRecordInfo recordId = {};
        error = ModelExecStreamAddEventRecord(stm, timeout, recordId);
        ModelExecuteGroupUnLock(stm);
        executeGroupGuard.ReleaseGuard();
        ERROR_RETURN_MSG_INNER(
            error, "Failed to submit model sync record task, stream_id=%d, retCode=%#x.", stm->Id_(),
            static_cast<uint32_t>(error));

        error = ModelExecStreamSync(stm, recordId, timeout, mode);
        if (error == RT_ERROR_STREAM_SYNC_TIMEOUT) {
            AbortModelOnSyncTimeout(stm, recordId);
        }
        ERROR_RETURN_MSG_INNER(
            error, "Fail to synchronize forbidden stream, retCode=%#x.", static_cast<uint32_t>(error));
        RT_LOG(RT_LOG_INFO, "model synchronize execute success.");
        const uint64_t time3 = GetTimeInterval(timeBegin);
        COND_PROC(
            (isNeedExecuteTimeoutMinotor && (time3 > ADC_MODEL_EXE_TIMEOUT)),
            RT_LOG(
                RT_LOG_EVENT,
                "sync/model exec timeout, time1=%lums, time2=%lums, time3=%lums, stream_id=%d, model_id=%u", time1,
                time2, time3, stm->Id_(), Id_()));

        return RT_ERROR_NONE;
    }

    if (needModelExecGuard) {
        // AICPU and other non-group paths release before stream sync to avoid waiting for own reference count.
        stm->ExitModelExec();
        modelExecGuard.ReleaseGuard();
    }

    if (Runtime::Instance()->GetDisableThread()) {
        stm->isModelExcel = true;
        error = stm->Synchronize(false, timeout, mode);
    } else if (executeType == EXECUTOR_TS) {
        (void)notifier_->Wait();
        (void)notifier_->Reset();
        error = stm->GetError();
    } else {
        error = stm->Synchronize(false, timeout, mode);
    }
    ERROR_RETURN(
        error, "Fail to synchronize forbidden stream_id=%d, retCode=%#x!", stm->Id_(), static_cast<uint32_t>(error));
    time4 = GetTimeInterval(timeBegin);
    COND_PROC(
        (isNeedExecuteTimeoutMinotor && (time4 > ADC_MODEL_EXE_TIMEOUT)),
        RT_LOG(
            RT_LOG_EVENT, "sync/model exec timeout, time1=%lums, time2=%lums, time4=%lums, stream_id=%d, model_id=%u",
            time1, time2, time4, stm->Id_(), Id_()));

    return RT_ERROR_NONE;
}

Stream* Model::GetExecuteStream() const
{
    Stream* onlineStream = context_->OnlineStream_();
    if (onlineStream != nullptr) {
        RT_LOG(RT_LOG_DEBUG, "use online stream for model execute, model_id=%d.", id_);
        return onlineStream;
    }
    RT_LOG(RT_LOG_DEBUG, "use default stream for model execute, model_id=%d.", id_);
    return context_->DefaultStream_();
}

rtError_t Model::GetStreamToSyncExecute(int32_t timeout)
{
    Stream* executeStream = GetExecuteStream();
    SetExeStream(executeStream);
    const rtError_t error = SynchronizeExecute(executeStream, timeout);
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Model synchronize execute failed, model_id=%d, timeout=%dms!", id_, timeout);
        RT_LOG(RT_LOG_ERROR, "model[%s] execute failed!", GetName().c_str());
    }

    Device* const dev = context_->Device_();
    if ((error == RT_ERROR_STREAM_SYNC_TIMEOUT) &&
        dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_STREAM_DOT_SYNC_TIMEOUT_ABORT) &&
        !(executeStream->NeedAbortModelOnTimeout() && (ModelExecuteType() != EXECUTOR_AICPU))) {
        const rtError_t abortError = ModelAbort();
        COND_PROC(
            abortError != RT_ERROR_NONE, RT_LOG(
                                             RT_LOG_ERROR, "model abort failed=%#x, stmId=%d, mdlId=%u, mdlName=%s",
                                             abortError, executeStream->Id_(), Id_(), GetName().c_str()));
    }

    return error;
}

rtError_t Model::SubmitExecuteTask(Stream* const streamIn)
{
    if (streamIn->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_ALLOC_FROM_STREAM_POOL)) {
        return ModelSubmitExecuteTask(this, endGraphNotify_, streamIn);
    }
    // private func, the caller guarantees that the pointer is not nullptr
    Device* const dev = context_->Device_();
    uint32_t executeType = ModelExecuteType();
    TaskInfo submitTask = {};
    TaskInfo* exeTask = &submitTask;
    exeTask->stream = streamIn;
    RT_LOG(
        RT_LOG_DEBUG, "execute stream, model execute type=%u, model_id=%u, stream_id=%d.", executeType, Id_(),
        streamIn->Id_());

    rtError_t error = RT_ERROR_NONE;
    rtError_t errorReason;
    TaskFactory* const devTaskFactory = dev->GetTaskFactory();
    if (executeType == EXECUTOR_TS) {
        TaskInfo* modelExeTask = streamIn->AllocTask(exeTask, TS_TASK_TYPE_MODEL_EXECUTE, errorReason);
        NULL_PTR_RETURN_MSG(modelExeTask, errorReason);
        exeTask = modelExeTask;
        error = ModelExecuteTaskInit(modelExeTask, this, Id_(), firstTaskId_);
    } else if (executeType == EXECUTOR_AICPU) {
        TaskInfo* modelToAicpuExeTask = streamIn->AllocTask(exeTask, TS_TASK_TYPE_MODEL_TO_AICPU, errorReason);
        NULL_PTR_RETURN_MSG(modelToAicpuExeTask, errorReason);
        exeTask = modelToAicpuExeTask;
        error = ModelToAicpuTaskInit(
            modelToAicpuExeTask, Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_EXECUTE), executorFlag_,
            RtPtrToValue(aicpuModelInfo_));
    } else {
        ERROR_RETURN_MSG_INNER(
            RT_ERROR_MODEL_EXECUTOR, "Unsupported executor type=%s, modelId=%d, retCode=%#x.",
            ModelExecutorToString(executeType).c_str(), id_, static_cast<uint32_t>(RT_ERROR_MODEL_EXECUTOR));
    }

    if (unlikely(error != RT_ERROR_NONE)) {
        RT_LOG(RT_LOG_ERROR, "executeTask init failed, retCode=%#x.", static_cast<uint32_t>(error));
        (void)devTaskFactory->Recycle(exeTask);
        exeTask = nullptr;
        return RT_ERROR_MODEL_EXECUTOR;
    }

    error = dev->SubmitTask(exeTask);
    if (error != RT_ERROR_NONE) {
        (void)dev->GetTaskFactory()->Recycle(exeTask);
        exeTask = nullptr;
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Model execute failed, model_id=%d.", id_);
        return error;
    }

    return RT_ERROR_NONE;
}

rtError_t Model::GetStreamToAsyncExecute(Stream* stm)
{
    Device* const dev = context_->Device_();
    rtError_t error = RT_ERROR_NONE;
    bool isDelTmpStream = false;
    int32_t tmpStreamId = 0;
    const uint32_t modelId = Id_();
    const bool needModelExecGuard = dev->IsStarsPlatform();
    bool executeGroupLocked = false;
    bool modelExecEntered = false;
    ScopeGuard modelExecGuard([&stm, &modelExecEntered]() {
        if (modelExecEntered) {
            stm->ExitModelExec();
        }
    });
    ScopeGuard executeGroupGuard([&stm, &executeGroupLocked]() {
        if (executeGroupLocked) {
            ModelExecuteGroupUnLock(stm);
        }
    });

    if (stm == nullptr) {
        if (NeedLoadAicpuModelTask()) {
            error = context_->StreamCreate(static_cast<uint32_t>(RT_STREAM_PRIORITY_DEFAULT), 0U, &stm);
            ERROR_RETURN_MSG_INNER(
                error, "Fail to create model exe stream, retCode=%#x.", static_cast<uint32_t>(error));
            RT_LOG(
                RT_LOG_DEBUG,
                "create an aicpu stream for model execute, model_id=%u, "
                "stream_id=%d.",
                modelId, stm->Id_());
            isDelTmpStream = true;
            tmpStreamId = stm->Id_();
        } else {
            stm = context_->DefaultStream_();
        }
    }
    SetExeStream(stm);
    /* stars wait notify, does not need to send task to tscpu */
    if ((dev->IsStarsPlatform()) && (GetModelExecutorType() != EXECUTOR_AICPU)) {
        COND_GOTO_MSG_OUTER(
            endGraphNotify_ == nullptr, ERROR_RELEASE, error, RT_ERROR_MODEL_NOT_END, ErrorCode::EE1018,
            "Model execution",
            "Before calling rtModelExecute, you must call rtEndGraph to deliver the endgraph flag to the stream of the "
            "model");
    }

    if ((dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_EXE_DOT_NEED_LOAD_COMPLETE)) &&
        (GetModelExecutorType() != EXECUTOR_AICPU)) {
        COND_RETURN_AND_MSG_OUTER(
            (!isModelComplete_), RT_ERROR_MODEL_NOT_END, ErrorCode::EE1018, "Executing the model running instance",
            RtFmtMsg(
                "The model (model_id=%u) has not been fully loaded. Before executing the model, call "
                "aclmdlRIBuildEnd to complete the model loading",
                modelId));
    }

    if (needModelExecGuard) {
        // Async model submission group (including EndGraphNotifyWait/SerialSchedPostProc)
        // is mutually exclusive with stream sync.
        stm->EnterModelExec();
        modelExecEntered = true;
    }
    if (dev->IsStarsPlatform() && (GetModelExecutorType() != EXECUTOR_AICPU)) {
        ModelExecuteGroupLock(stm);
        executeGroupLocked = true;
    }
    error = SubmitExecuteTask(stm);
    ERROR_GOTO_MSG_INNER(
        error, ERROR_RELEASE, "Failed to submit execution task, stream_id=%d, retCode=%#x.", stm->Id_(),
        static_cast<uint32_t>(error));

    if ((dev->IsStarsPlatform()) && (GetModelExecutorType() != EXECUTOR_AICPU)) {
        error = EndGraphNtyWait(endGraphNotify_, stm, MAX_UINT32_NUM);
        ERROR_RETURN_MSG_INNER(error, "Failed to wait notify, retCode=%#x.", static_cast<uint32_t>(error));

        error = ModelSerialSchedPostProc(stm, endGraphNotify_, this);
        ERROR_RETURN_MSG_INNER(error, "Model serial sched post proc failed, stream_id=%d.", stm->Id_());
    }

    if (executeGroupLocked) {
        ModelExecuteGroupUnLock(stm);
        executeGroupLocked = false;
    }
    if (modelExecEntered) {
        stm->ExitModelExec();
        modelExecEntered = false;
    }

    if (isDelTmpStream) {
        error = context_->StreamDestroy(stm);
        SetExeStream(nullptr);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "fail to destroy model exe stream, retCode=%#x",
            static_cast<uint32_t>(error));
        RT_LOG(
            RT_LOG_DEBUG, "destroy an aicpu stream for model execute, model_id=%u, stream_id=%u.", modelId,
            tmpStreamId);
    }

    return RT_ERROR_NONE;

ERROR_RELEASE:
    if (modelExecEntered) {
        stm->ExitModelExec();
        modelExecEntered = false;
    }
    if (isDelTmpStream) {
        const rtError_t error2 = context_->StreamDestroy(stm);
        COND_LOG_ERROR(
            error2 != RT_ERROR_NONE, "fail to destroy model exe stream, retCode=%#x", static_cast<uint32_t>(error2));
    }

    RT_LOG(RT_LOG_ERROR, "Failed to execute model, model_id=%d, retCode=%#x.", id_, static_cast<uint32_t>(error));
    SetExeStream(nullptr);
    return error;
}

rtError_t Model::Execute(Stream* const stm, int32_t timeout)
{
    rtError_t error = RT_ERROR_NONE;
    Stream* curStm = stm;

    COND_RETURN_AND_MSG_OUTER(
        (curStm != nullptr) && (curStm->Context_() != context_), RT_ERROR_STREAM_CONTEXT, ErrorCode::EE1010, "Model",
        "stream", RtFmtMsg("stream_id=%u, stream_ctx=%p, cur_ctx=%p", curStm->Id_(), curStm->Context_(), context_));

    COND_RETURN_AND_MSG_OUTER(
        (GetModelExecutorType() == EXECUTOR_AICPU) && (queueInfo_.size() > 0UL), RT_ERROR_MODEL_EXE_FAILED,
        ErrorCode::EE1009, std::to_string(Id_()),
        "The AICPU model does not support execution via model execution APIs");

    // MAX_INT32_NUM means that stream is type of RT_STREAM_FORBIDDEN_DEFAULT
    const bool syncFlag = ((curStm != nullptr) && ((curStm->Flags() & RT_STREAM_FORBIDDEN_DEFAULT) != 0));
    if (syncFlag) {
        RT_LOG(RT_LOG_INFO, "synchronize execute model, timeout=%dms.", timeout);
        const uint32_t modelId = Id_();
        const mmTimespec timeBegin = mmGetTickCount();
        error = GetStreamToSyncExecute(timeout);
        Device* const dev = context_->Device_();
        const uint64_t time1 = GetTimeInterval(timeBegin);
        COND_PROC(
            ((dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_EXECUTE_TIMEOUT_MONITOR)) &&
             (time1 > ADC_MODEL_EXE_TIMEOUT)),
            RT_LOG(
                RT_LOG_EVENT, "sync/model exec timeout, time1=%lums, stream_id=%d, model_id=%u", time1, curStm->Id_(),
                modelId));
        return error;
    }

    error = GetStreamToAsyncExecute(curStm);
    return error;
}

rtError_t Model::AiCpuModelSyncExecute()
{
    rtError_t error = RT_ERROR_NONE;
    bool isDelTmpStream = false;
    int32_t tmpStreamId = 0;
    const uint32_t modelId = Id_();
    Stream* stm = nullptr;

    if (NeedLoadAicpuModelTask()) {
        error = context_->StreamCreate(static_cast<uint32_t>(RT_STREAM_PRIORITY_DEFAULT), 0U, &stm);
        ERROR_RETURN_MSG_INNER(error, "Fail to create model exe stream, retCode=%#x.", static_cast<uint32_t>(error));
        RT_LOG(
            RT_LOG_DEBUG,
            "create an aicpu stream for model execute, model_id=%u, "
            "stream_id=%d.",
            modelId, stm->Id_());
        isDelTmpStream = true;
        tmpStreamId = stm->Id_();
    } else {
        stm = context_->DefaultStream_();
    }

    SetExeStream(stm);
    {
        stm->EnterModelExec();
        ScopeGuard modelExecGuard([stm]() { stm->ExitModelExec(); });
        error = SubmitExecuteTask(stm);
    }
    ERROR_GOTO_MSG_INNER(error, ERROR_RELEASE, "Failed to submit execution task, stream_id=%d.", stm->Id_());

    if (isDelTmpStream) {
        error = context_->StreamDestroy(stm);
        SetExeStream(nullptr);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "fail to destroy model exe stream, retCode=%#x",
            static_cast<uint32_t>(error));
        RT_LOG(
            RT_LOG_DEBUG, "destroy an aicpu stream for model execute, model_id=%u, stream_id=%d.", modelId,
            tmpStreamId);
    }

    return RT_ERROR_NONE;

ERROR_RELEASE:
    if (isDelTmpStream) {
        const rtError_t error2 = context_->StreamDestroy(stm);
        COND_LOG_ERROR(
            error2 != RT_ERROR_NONE, "fail to destroy model exe stream, retCode=%#x", static_cast<uint32_t>(error2));
    }

    RT_LOG(RT_LOG_ERROR, "Failed to execute model, model_id=%d!", id_);
    SetExeStream(nullptr);
    return error;
}

rtError_t Model::ExecuteSync(int32_t timeout)
{
    rtError_t error = RT_ERROR_NONE;
    const uint32_t modelId = Id_();
    COND_RETURN_AND_MSG_OUTER(
        (GetModelExecutorType() == EXECUTOR_AICPU) && (queueInfo_.size() > 0UL), RT_ERROR_MODEL_EXE_FAILED,
        ErrorCode::EE1009, std::to_string(Id_()), "The AICPU model does not support execution via aclmdlRIExecute");

    if (GetModelExecutorType() == EXECUTOR_AICPU) {
        RT_LOG(RT_LOG_INFO, "synchronize execute aicpu model.");
        error = AiCpuModelSyncExecute();
        return error;
    }

    RT_LOG(RT_LOG_INFO, "synchronize execute model, timeout=%dms.", timeout);
    const mmTimespec timeBegin = mmGetTickCount();
    Stream* executeStream = GetExecuteStream();
    SetExeStream(executeStream);
    error = SynchronizeExecute(executeStream, timeout);
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Failed to execute model synchronously, model_id=%d, timeout=%dms.", id_, timeout);
    }
    Device* const dev = context_->Device_();
    const uint64_t time1 = GetTimeInterval(timeBegin);
    COND_PROC(
        ((dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_EXECUTE_TIMEOUT_MONITOR)) &&
         (time1 > ADC_MODEL_EXE_TIMEOUT)),
        RT_LOG(
            RT_LOG_EVENT, "sync/model exec timeout, time1=%lums, stream_id=%d, model_id=%u", time1,
            executeStream->Id_(), modelId));
    return error;
}

rtError_t Model::ExecuteAsync(Stream* const stm)
{
    rtError_t error = RT_ERROR_NONE;
    Stream* curStm = stm;
    COND_RETURN_AND_MSG_OUTER(
        (curStm != nullptr) && (curStm->Context_() != context_), RT_ERROR_STREAM_CONTEXT, ErrorCode::EE1010, "Model",
        "stream", RtFmtMsg("stream_id=%u, stream_ctx=%p, cur_ctx=%p", curStm->Id_(), curStm->Context_(), context_));
    COND_RETURN_WARN(
        GetModelExecutorType() == EXECUTOR_AICPU, RT_ERROR_FEATURE_NOT_SUPPORT, "feature is not supported!");

    error = GetStreamToAsyncExecute(curStm);
    return error;
}

rtError_t Model::SaveAicpuStreamTask(const Stream* const streamIn, const rtCommand_t* const command)
{
    NULL_PTR_RETURN_MSG(streamIn, RT_ERROR_STREAM_NULL);
    rtAicpuTaskInfo_t taskInfo;
    taskInfo.taskID = command->taskID;
    taskInfo.streamID = static_cast<uint32_t>(streamIn->Id_());
    tsTaskType_t const type = static_cast<tsTaskType_t>(command->type);

    if (type == TS_TASK_TYPE_ACTIVE_AICPU_STREAM) {
        taskInfo.kernelType = command->u.activeAicpuStreamTask.literalDstBase;
        taskInfo.kernelName = command->u.activeAicpuStreamTask.funcPtr;
        taskInfo.kernelSo = 0UL;
        taskInfo.paraBase = command->u.activeAicpuStreamTask.funcDesc;
        taskInfo.taskFlag = 0U;
    } else if (type == TS_TASK_TYPE_KERNEL_AICPU) {
        taskInfo.kernelType = command->u.kernelTask.literalDstBase;
        taskInfo.kernelName = command->u.kernelTask.funcPtr;
        taskInfo.kernelSo = command->u.kernelTask.literalSrcAddr;
        taskInfo.paraBase = command->u.kernelTask.funcDesc;
        taskInfo.taskFlag = 0U;
    } else if (type == TS_TASK_TYPE_MODEL_END_GRAPH) {
        taskInfo.kernelType = static_cast<uint32_t>(TS_AICPU_KERNEL_CCE);
        taskInfo.kernelName = command->u.modelEndGraphTask.endGraphNamePtr;
        taskInfo.kernelSo = 0UL;
        taskInfo.paraBase = command->u.modelEndGraphTask.argptr;
        taskInfo.taskFlag = 0U;
    } else {
        RT_LOG(
            RT_LOG_DEBUG,
            "don't need save task, not aicpu stream task, stream_id=%u, task_id=%u, task_type=" RT_ENUM_LOG_FORMAT(
                "%u") ".",
            taskInfo.streamID, taskInfo.taskID,
            RT_ENUM_LOG_VALUE(static_cast<uint32_t>(static_cast<uint32_t>(type)), TsTaskTypeToString(type)));
        return RT_ERROR_NONE;
    }

    mapAicpuTask_[static_cast<uint32_t>(streamIn->Id_())].push_back(taskInfo);
    RT_LOG(
        RT_LOG_DEBUG,
        "save aicpu stream task, stream_id=%u, task_id=%u, "
        "kernel_type=" RT_ENUM_LOG_FORMAT("%u") ", task_type=" RT_ENUM_LOG_FORMAT("%u") ".",
        taskInfo.streamID, taskInfo.taskID,
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(taskInfo.kernelType), AicpuTaskKernelTypeToString(taskInfo.kernelType)),
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(static_cast<int32_t>(type)), TsTaskTypeToString(type)));
    return RT_ERROR_NONE;
}

rtError_t Model::PacketAllStreamInfo(rtAicpuModelInfo_t* const aicpuModelInfoIn)
{
    const size_t streamInfoSize = aicpuModelInfoIn->streamInfoNum * sizeof(rtModelStreamInfo_t);
    rtModelStreamInfo_t* streamInfo = new (std::nothrow) rtModelStreamInfo_t[aicpuModelInfoIn->streamInfoNum];
    COND_RETURN_AND_MSG_OUTER(
        streamInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(rtModelStreamInfo_t) * aicpuModelInfoIn->streamInfoNum, "new");

    rtModelStreamInfo_t* curStreamInfo = streamInfo;
    for (Stream* const streamObj : streams_) {
        curStreamInfo->streamID = static_cast<uint32_t>(streamObj->Id_());
        const uint32_t bHeadStream = IsModelHeadStream(streamObj) ? RT_STREAM_HEAD : 0U;
        curStreamInfo->streamFlag = streamObj->Flags() | bHeadStream;
        curStreamInfo++;
    }

    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    rtError_t error = deviceDrv->DevMemAllocWithBackupFlag(
        &streamInfoPtr_, streamInfoSize, RT_MEMORY_DEFAULT, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Malloc stream info failed, modelId=%d, deviceId=%u, retCode=%#x.", id_, dev->Id_(),
            static_cast<uint32_t>(error));
        DELETE_A(streamInfo);
        return error;
    }

    aicpuModelInfoIn->streamInfoPtr = RtPtrToValue(streamInfoPtr_);
    if (deviceDrv->GetRunMode() == static_cast<uint32_t>(RT_RUN_MODE_ONLINE)) {
        error = deviceDrv->MemCopySync(
            streamInfoPtr_, streamInfoSize, RtPtrToPtr<void*>(streamInfo), streamInfoSize, RT_MEMCPY_HOST_TO_DEVICE);
        if (error != RT_ERROR_NONE) {
            ERROR_GOTO_MSG_INNER(
                error, FAIL_ALLOC,
                "Failed to memory copy stream info, model_id=%d, device_id=%u, size=%zu(bytes), retCode=%#x.", id_,
                dev->Id_(), streamInfoSize, static_cast<uint32_t>(error));
        }
        error = deviceDrv->DevMemFlushCache(RtPtrToValue(streamInfoPtr_), streamInfoSize);
        if (error != RT_ERROR_NONE) {
            ERROR_GOTO_MSG_INNER(
                error, FAIL_ALLOC,
                "Failed to flush stream info, model_id=%d, device_id=%u, "
                "retCode=%#x",
                id_, dev->Id_(), static_cast<uint32_t>(error));
        }
    } else {
        error = deviceDrv->MemCopySync(
            streamInfoPtr_, streamInfoSize, RtPtrToPtr<void*>(streamInfo), streamInfoSize, RT_MEMCPY_DEVICE_TO_DEVICE);
        if (error != RT_ERROR_NONE) {
            ERROR_GOTO_MSG_INNER(
                error, FAIL_ALLOC,
                "Failed to memory copy stream info, model_id=%d, device_id=%u, "
                "retCode=%#x",
                id_, dev->Id_(), static_cast<uint32_t>(error));
        }
    }

    DELETE_A(streamInfo);
    return RT_ERROR_NONE;

FAIL_ALLOC:
    DELETE_A(streamInfo);
    (void)deviceDrv->DevMemFree(streamInfoPtr_, dev->Id_());
    streamInfoPtr_ = nullptr;
    return error;
}

rtError_t Model::PacketAicpuTaskInfo(rtAicpuModelInfo_t* const infoAicpuModel)
{
    rtError_t error;
    Device* const dev = context_->Device_();
    const uint64_t aicpuTaskSize = infoAicpuModel->aicpuTaskNum * sizeof(rtAicpuTaskInfo_t);

    rtAicpuTaskInfo_t* taskInfo = new (std::nothrow) rtAicpuTaskInfo_t[infoAicpuModel->aicpuTaskNum];
    COND_RETURN_AND_MSG_OUTER(
        taskInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
        sizeof(rtAicpuTaskInfo_t) * infoAicpuModel->aicpuTaskNum, "new");
    rtAicpuTaskInfo_t* curTaskInfo = taskInfo;
    for (auto& iter : mapAicpuTask_) {
        for (auto& tempTask : iter.second) {
            *curTaskInfo = tempTask;
            curTaskInfo++;
        }
    }

    COND_PROC_RETURN_AND_MSG_OUTER(
        (aicpuTaskInfoPtr_ != nullptr), RT_ERROR_MODEL_BASE, ErrorCode::EE1018, DELETE_A(taskInfo), "modelLoadComplete",
        "The rtModelLoadComplete or rtStreamEndCapture API can be called only once");
    error = dev->Driver_()->DevMemAllocWithBackupFlag(
        &aicpuTaskInfoPtr_, aicpuTaskSize, RT_MEMORY_DEFAULT, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "Malloc aicpu task information failed, model_id=%d, "
            "device_id=%u, retCode=%#x!",
            id_, dev->Id_(), static_cast<uint32_t>(error));
        DELETE_A(taskInfo);
        return error;
    }

    infoAicpuModel->aicpuTaskPtr = RtPtrToValue(aicpuTaskInfoPtr_);
    if (dev->Driver_()->GetRunMode() == static_cast<uint32_t>(RT_RUN_MODE_ONLINE)) {
        error = dev->Driver_()->MemCopySync(
            aicpuTaskInfoPtr_, aicpuTaskSize, RtPtrToPtr<void*>(taskInfo), aicpuTaskSize, RT_MEMCPY_HOST_TO_DEVICE);
        if (error != RT_ERROR_NONE) {
            ERROR_GOTO_MSG_INNER(
                error, FAIL_ALLOC,
                "Failed to memory copy aicpu task information, "
                "modelId=%d, deviceId=%u, retCode=%#x!",
                id_, dev->Id_(), static_cast<uint32_t>(error));
        }
        error = dev->Driver_()->DevMemFlushCache(RtPtrToValue(aicpuTaskInfoPtr_), static_cast<size_t>(aicpuTaskSize));
        if (error != RT_ERROR_NONE) {
            ERROR_GOTO_MSG_INNER(
                error, FAIL_ALLOC,
                "Failed to flush aicpu task information, "
                "modelId=%d, deviceId=%u, retCode=%#x!",
                id_, dev->Id_(), static_cast<uint32_t>(error));
        }
    } else {
        error = dev->Driver_()->MemCopySync(
            aicpuTaskInfoPtr_, aicpuTaskSize, RtPtrToPtr<void*>(taskInfo), aicpuTaskSize, RT_MEMCPY_DEVICE_TO_DEVICE);
        if (error != RT_ERROR_NONE) {
            ERROR_GOTO_MSG_INNER(
                error, FAIL_ALLOC,
                "Failed to memory copy stream information, "
                "modelId=%d, deviceId=%u, retCode=%#x!",
                id_, dev->Id_(), static_cast<uint32_t>(error));
        }
    }

    DELETE_A(taskInfo);
    return RT_ERROR_NONE;

FAIL_ALLOC:
    DELETE_A(taskInfo);
    (void)dev->Driver_()->DevMemFree(aicpuTaskInfoPtr_, dev->Id_());
    aicpuTaskInfoPtr_ = nullptr;
    return error;
}

rtError_t Model::PacketQueueInfo(rtAicpuModelInfo_t* const aicpuModelInfoIn)
{
    rtError_t error;
    const uint64_t queueInfoSize = queueInfo_.size() * sizeof(rtModelQueueInfo_t);
    Device* const dev = context_->Device_();

    error = dev->Driver_()->DevMemAllocWithBackupFlag(
        &queueInfoPtr_, queueInfoSize, RT_MEMORY_DEFAULT, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Malloc stream info failed, modelId=%d, deviceId=%u, size=%" PRIu64 ", retCode=%#x!", id_,
            dev->Id_(), queueInfoSize, static_cast<uint32_t>(error));
        return error;
    }

    aicpuModelInfoIn->queueInfoPtr = RtPtrToValue(queueInfoPtr_);
    aicpuModelInfoIn->queueSize = static_cast<uint16_t>(queueInfo_.size());
    if (dev->Driver_()->GetRunMode() == static_cast<uint32_t>(RT_RUN_MODE_ONLINE)) {
        error = dev->Driver_()->MemCopySync(
            queueInfoPtr_, queueInfoSize, &queueInfo_[0U], queueInfoSize, RT_MEMCPY_HOST_TO_DEVICE);
        ERROR_GOTO(
            error, FAIL_ALLOC,
            "Failed to memory copy queue information, modelId=%d, deviceId=%u, "
            "size=%" PRIu64 "(bytes), retCode=%#x!",
            id_, dev->Id_(), queueInfoSize, static_cast<uint32_t>(error));
        error = dev->Driver_()->DevMemFlushCache(RtPtrToValue(queueInfoPtr_), static_cast<size_t>(queueInfoSize));
        ERROR_GOTO_MSG_INNER(
            error, FAIL_ALLOC,
            "Failed to flush queue information, modelId=%d, deviceId=%u, "
            "size=%" PRIu64 "(bytes), retCode=%#x!",
            id_, dev->Id_(), queueInfoSize, static_cast<uint32_t>(error));
    } else {
        error = dev->Driver_()->MemCopySync(
            queueInfoPtr_, queueInfoSize, &queueInfo_[0U], queueInfoSize, RT_MEMCPY_DEVICE_TO_DEVICE);
        ERROR_GOTO(
            error, FAIL_ALLOC,
            "Failed to copy queue information, modelId=%d, deviceId=%u, "
            "size=%" PRIu64 "(bytes), retCode=%#x!",
            id_, dev->Id_(), queueInfoSize, static_cast<uint32_t>(error));
    }

    return RT_ERROR_NONE;

FAIL_ALLOC:
    (void)dev->Driver_()->DevMemFree(queueInfoPtr_, dev->Id_());
    queueInfoPtr_ = nullptr;
    return error;
}

rtError_t Model::PacketAicpuModelInfo()
{
    // 已经完成过load complete的model，不需要再次重复申请aicpu model info内存
    if (isModelComplete_) {
        return RT_ERROR_NONE;
    }
    rtAicpuModelInfo_t infoAicpuModel;
    rtError_t error;

    Device* const dev = context_->Device_();

    infoAicpuModel.moduleID = Id_();
    infoAicpuModel.tsId = dev->DevGetTsId();
    infoAicpuModel.streamInfoNum = static_cast<uint16_t>(streams_.size());
    infoAicpuModel.aicpuTaskNum = 0U;
    infoAicpuModel.queueSize = 0U;
    for (auto& iter : mapAicpuTask_) {
        infoAicpuModel.aicpuTaskNum += static_cast<uint16_t>(iter.second.size());
    }

    if (infoAicpuModel.streamInfoNum > 0U) {
        error = PacketAllStreamInfo(&infoAicpuModel);
        if (error != RT_ERROR_NONE) {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR, "Failed to pack all stream info, modelId=%d, deviceId=%u, retCode=%#x.", id_, dev->Id_(),
                static_cast<uint32_t>(error));
            return error;
        }
    }

    if (infoAicpuModel.aicpuTaskNum > 0U) {
        error = PacketAicpuTaskInfo(&infoAicpuModel);
        ERROR_GOTO_MSG_INNER(
            error, PACKAGE_AICPU_FAIL,
            "Packet aicpu task information failed, modelId=%d, deviceId=%u, "
            "retCode=%#x!",
            id_, dev->Id_(), static_cast<uint32_t>(error));
    }

    if (queueInfo_.size() > 0U) {
        error = PacketQueueInfo(&infoAicpuModel);
        ERROR_GOTO_MSG_INNER(
            error, PACKAGE_QUEUE_FAIL,
            "Packet queue information failed, modelId=%d, deviceId=%u, "
            "retCode=%#x!",
            id_, dev->Id_(), static_cast<uint32_t>(error));
    }

    if (dev->Driver_()->GetRunMode() == static_cast<uint32_t>(RT_RUN_MODE_ONLINE)) {
        error = dev->Driver_()->MemCopySync(
            aicpuModelInfo_, sizeof(rtAicpuModelInfo_t), RtPtrToPtr<void*>(&infoAicpuModel), sizeof(rtAicpuModelInfo_t),
            RT_MEMCPY_HOST_TO_DEVICE);
        ERROR_GOTO_MSG_INNER(
            error, FAIL,
            "Copy stream information failed, modelId=%d, deviceId=%u, "
            "retCode=%#x!",
            id_, dev->Id_(), static_cast<uint32_t>(error));

        error = dev->Driver_()->DevMemFlushCache(RtPtrToValue(aicpuModelInfo_), sizeof(rtAicpuModelInfo_t));
        ERROR_GOTO_MSG_INNER(
            error, FAIL,
            "Flush stream information failed, modelId=%d, deviceId=%u, "
            "retCode=%#x!",
            id_, dev->Id_(), static_cast<uint32_t>(error));
    } else {
        error = dev->Driver_()->MemCopySync(
            aicpuModelInfo_, sizeof(rtAicpuModelInfo_t), RtPtrToPtr<void*>(&infoAicpuModel), sizeof(rtAicpuModelInfo_t),
            RT_MEMCPY_DEVICE_TO_DEVICE);
        ERROR_GOTO_MSG_INNER(
            error, FAIL,
            "Copy stream information failed, modelId=%d, deviceId=%u, "
            "retCode=%#x!",
            id_, dev->Id_(), static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
FAIL:
    (void)dev->Driver_()->DevMemFree(queueInfoPtr_, dev->Id_());
    queueInfoPtr_ = nullptr;
PACKAGE_QUEUE_FAIL:
    (void)dev->Driver_()->DevMemFree(aicpuTaskInfoPtr_, dev->Id_());
    aicpuTaskInfoPtr_ = nullptr;
PACKAGE_AICPU_FAIL:
    (void)dev->Driver_()->DevMemFree(streamInfoPtr_, dev->Id_());
    streamInfoPtr_ = nullptr;
    return error;
}

bool Model::NeedLoadAicpuModelTask()
{
    return ((ModelExecuteType() == EXECUTOR_AICPU) && (aicpuTaskInfoPtr_ != nullptr));
}
uint32_t Model::ModelExecuteType()
{
    if (GetModelExecutorType() == EXECUTOR_AICPU) {
        return EXECUTOR_AICPU;
    }

    if (GetModelExecutorType() == EXECUTOR_TS) {
        for (Stream* const stm : streams_) {
            if ((IsModelHeadStream(stm)) && ((stm->Flags() & RT_STREAM_AICPU) != 0U)) {
                SetModelExecutorType(EXECUTOR_NONE);
                return EXECUTOR_NONE;
            }
        }
        return EXECUTOR_TS;
    }
#if (!defined(CFG_VECTOR_CAST))
    const bool useAicpuExcutor = std::any_of(streams_.begin(), streams_.end(), [&](Stream* const stm) {
        return (IsModelHeadStream(stm)) && ((stm->Flags() & RT_STREAM_AICPU) != 0U);
    });
    if (useAicpuExcutor) {
        SetModelExecutorType(EXECUTOR_AICPU);
        return EXECUTOR_AICPU;
    }
#endif
    SetModelExecutorType(EXECUTOR_TS);
    return EXECUTOR_TS;
}

void Model::AbortModelOnSyncTimeout(Stream* const stm, const SyncRecordInfo& recordId)
{
    if (!stm->NeedAbortModelOnTimeout()) {
        return;
    }
    Device* const dev = context_->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_STREAM_DOT_SYNC_TIMEOUT_ABORT)) {
        // Model exec reservation is still held; issue abort directly to avoid implicit stream sync in MdlAbort.
        const rtError_t abortError = context_->ModelAbortById(Id_());
        if (abortError != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "model abort failed=%#x, stmId=%d, mdlId=%u, mdlName=%s", abortError, stm->Id_(), Id_(),
                GetName().c_str());
        }
    }
    stm->HandleTimedOutSyncRecord(recordId);
}

// if last Synchronize timeout, need Synchronize here
void Model::SyncExeStream(void) const
{
    auto* const exeStm = GetExeStream();
    if ((exeStm != nullptr) && exeStm->GetNeedSyncFlag()) {
        const rtError_t ret = exeStm->Synchronize(false, 100); // 100 wait 100ms
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_DEBUG, "In model abort, Synchronize return is %d.", ret);
        }
        exeStm->SetNeedSyncFlag(false);
    }
}

rtError_t MdlAbort(Model* const mdl)
{
    rtError_t error;
    Stream* streamObj = nullptr;
    Context* const context = mdl->Context_();

    TaskInfo* executeTask = nullptr;
    if (mdl->ModelExecuteType() != EXECUTOR_AICPU) {
        RT_LOG(RT_LOG_DEBUG, "Submit abort task to ts");
        error = context->ModelAbortById(mdl->Id_());
        COND_RETURN_ERROR(
            (error == RT_ERROR_TSFW_TASK_ABORT_STOP), error, "Model abort stop before post process, model_id=%u.",
            mdl->Id_());

        // if last Synchronize timeout, need Synchronize here
        auto* const exeStm = mdl->GetExeStream();
        if ((exeStm != nullptr) && exeStm->GetNeedSyncFlag()) {
            const rtError_t ret = exeStm->Synchronize(false, 100); // 100 wait 100ms
            if (ret != RT_ERROR_NONE) {
                RT_LOG(RT_LOG_DEBUG, "In model abort, Synchronize return is %d.", ret);
            }
            exeStm->SetNeedSyncFlag(false);
        }
        return RT_ERROR_NONE;
    }

    error = context->StreamCreate(static_cast<uint32_t>(RT_STREAM_PRIORITY_DEFAULT), 0U, &streamObj);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to create stream for model abort, retCode=%#x.", static_cast<uint32_t>(error));
    std::function<void()> const stmDestroy = [&context, &streamObj]() { (void)context->StreamDestroy(streamObj); };
    ScopeGuard streamGuard(stmDestroy);
    executeTask = nullptr;
    error = CheckTaskCanSend(streamObj);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamObj->Id_(), static_cast<uint32_t>(error));
    const uint32_t executorFlag = mdl->GetModelExecutorType();
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = streamObj;
    streamObj->StreamLock();
    executeTask = streamObj->AllocTask(nullptr, TS_TASK_TYPE_MODEL_TO_AICPU, error);
    ERROR_PROC_RETURN_MSG_INNER(error, streamObj->StreamUnLock();,
                                                                 "Failed to allocate task, stream_id=%d, retCode=%#x.",
                                                                 streamObj->Id_(), static_cast<uint32_t>(error));
    pos = executeTask->id;
    dstStm = executeTask->stream;
    (void)ModelToAicpuTaskInit(
        executeTask, mdl->Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_ABORT), executorFlag,
        RtPtrToValue(mdl->GetAicpuModelInfo()));
    error = DavidSendTask(executeTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(executeTask); TaskRollBack(dstStm, pos);
                                streamObj->StreamUnLock();
                                , "Failed to submit model abort task, error=%#x.", static_cast<uint32_t>(error));
    streamObj->StreamUnLock();
    RT_LOG(
        RT_LOG_DEBUG, "Submit task to ts, model_id=%u, executor_flag=%u, stream_id=%d.", mdl->Id_(), executorFlag,
        streamObj->Id_());
    error = streamObj->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002,
        RtFmtMsg(
            "Failed to wait for the model abort task to complete, model_id=%u, stream_id=%d.", mdl->Id_(),
            streamObj->Id_()));
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize model abort stream, retCode=%#x.", static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t Model::ModelAbort()
{
    Device* const dev = context_->Device_();
    // David 平台且非 AICPU 执行类型，走新方案
    if (dev->IsDavidPlatform() && (ModelExecuteType() != EXECUTOR_AICPU)) {
        return MdlAbort(this);
    }

    // 其他形态保持原方案
    rtError_t error;
    Stream* streamObj = nullptr;
    // stars model abort to ts
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* executeTask = nullptr;
    if (dev->IsStarsPlatform() && (ModelExecuteType() != EXECUTOR_AICPU)) {
        RT_LOG(RT_LOG_DEBUG, "Submit abort task to ts");
        if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_ABORT_USE_DEFAULT_STREAM)) {
            error = context_->StreamCreate(static_cast<uint32_t>(RT_STREAM_PRIORITY_DEFAULT), 0U, &streamObj);
            ERROR_RETURN_MSG_INNER(
                error, "Failed to create model abort stream, retCode=%#x.", static_cast<uint32_t>(error));
        } else if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
            (void)dev->GetCtrlSQ().SendModelAbortMsg(this);
            SyncExeStream();
            return RT_ERROR_NONE;
        } else {
            streamObj = context_->DefaultStream_();
        }

        executeTask = streamObj->AllocTask(&submitTask, TS_TASK_TYPE_MODEL_MAINTAINCE, errorReason);
        NULL_PTR_GOTO_MSG_INNER(executeTask, ERROR_DESTROY, error, errorReason);

        (void)ModelMaintainceTaskInit(executeTask, MMT_MODEL_ABORT, this, streamObj, RT_MODEL_HEAD_STREAM, 0U);

        error = dev->SubmitTask(executeTask);
        if (error != RT_ERROR_NONE) {
            goto ERROR_RECYCLE;
        }

        error = streamObj->Synchronize();
        ERROR_GOTO_MSG_INNER(
            error, ERROR_DESTROY, "Failed to synchronize model abort stream, retCode=%#x.",
            static_cast<uint32_t>(error));
        if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_ABORT_USE_DEFAULT_STREAM)) {
            error = context_->StreamDestroy(streamObj);
            ERROR_RETURN_MSG_INNER(
                error, "Failed to destroy model abort stream, retCode=%#x.", static_cast<uint32_t>(error));
        }

        SyncExeStream();
        return RT_ERROR_NONE;
    }

    error = context_->StreamCreate(static_cast<uint32_t>(RT_STREAM_PRIORITY_DEFAULT), 0U, &streamObj);
    ERROR_RETURN_MSG_INNER(error, "Failed to create stream, retCode=%#x.", static_cast<uint32_t>(error));

    executeTask = streamObj->AllocTask(&submitTask, TS_TASK_TYPE_MODEL_TO_AICPU, errorReason);
    COND_GOTO_ERROR_MSG_AND_ASSIGN_INNER(
        executeTask == nullptr, ERROR_DESTROY, error, errorReason, "Failed to allocate task, stream_id=%d.",
        streamObj->Id_());

    (void)ModelToAicpuTaskInit(
        executeTask, Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_ABORT), executorFlag_, RtPtrToValue(aicpuModelInfo_));

    error = dev->SubmitTask(executeTask);
    ERROR_GOTO_MSG_INNER(error, ERROR_RECYCLE, "Failed to submit task, retCode=%#x.", static_cast<uint32_t>(error));

    RT_LOG(
        RT_LOG_DEBUG, "Submit task to ts, model_id=%u, executor_flag=%u, stream_id=%d.", Id_(), executorFlag_,
        streamObj->Id_());
    error = streamObj->Synchronize();
    ERROR_GOTO_MSG_INNER(
        error, ERROR_DESTROY, "Failed to synchronize model abort stream, retCode=%#x.", static_cast<uint32_t>(error));

    error = context_->StreamDestroy(streamObj);
    ERROR_RETURN_MSG_INNER(error, "Failed to destroy model abort stream, retCode=%#x.", static_cast<uint32_t>(error));

    return RT_ERROR_NONE;

ERROR_RECYCLE:
    (void)dev->GetTaskFactory()->Recycle(executeTask);
ERROR_DESTROY:
    if (streamObj != context_->DefaultStream_()) {
        (void)context_->StreamDestroy(streamObj);
    }
    return error;
}

rtError_t Model::BindQueue(const uint32_t queueId, const rtModelQueueFlag_t flag)
{
    rtModelQueueInfo_t info;
    info.queueID = queueId;
    info.flag = static_cast<uint32_t>(flag);
    queueInfo_.push_back(info);

    return RT_ERROR_NONE;
}

rtError_t Model::MallocDevString(const char_t* const str, void** ptr) const
{
    NULL_PTR_RETURN_MSG(str, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(ptr, RT_ERROR_INVALID_VALUE);
    const size_t devStrLen = strnlen(str, MALLOC_DEV_NAME_STRING_MAX);
    COND_RETURN_ERROR_MSG_INNER(devStrLen == 0UL, RT_ERROR_INVALID_VALUE, "The length of str must be greater than 0.");

    const size_t devStrBufLen = devStrLen + 1UL;
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    rtError_t error = deviceDrv->DevMemAllocWithBackupFlag(
        ptr, devStrBufLen, RT_MEMORY_DEFAULT, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "Malloc device string failed, string=%s, kind=%d(RT_MEMORY_DEFAULT), "
            "retCode=%d!",
            str, RT_MEMORY_DEFAULT, static_cast<uint32_t>(error));
        return error;
    }

    error = deviceDrv->MemSetSync(*ptr, devStrBufLen, 0U, devStrBufLen);
    if (error != RT_ERROR_NONE) {
        ERROR_GOTO(
            error, FAIL_ALLOC, "Memset string failed, string=%s, size=%zu bytes, retCode=%#x!", str, devStrBufLen,
            static_cast<uint32_t>(error));
    }

    error = deviceDrv->MemCopySync(*ptr, devStrLen, str, devStrLen, RT_MEMCPY_HOST_TO_DEVICE);
    if (error != RT_ERROR_NONE) {
        if (error == RT_ERROR_DRV_NOT_SUPPORT) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1016, "Initializing model metadata strings",
                "The driver does not support synchronous host-to-device memory copy");
        }
        ERROR_GOTO(
            error, FAIL_ALLOC, "Memory copy string failed, string=%s, size=%zu bytes, retCode=%#x!", str, devStrLen,
            static_cast<uint32_t>(error));
    }

    return RT_ERROR_NONE;

FAIL_ALLOC:
    (void)deviceDrv->DevMemFree(*ptr, dev->Id_());
    *ptr = nullptr;
    return error;
}

rtError_t Model::MallocDevValue(const void* const data, const uint32_t size, void** ptr) const
{
    NULL_PTR_RETURN_MSG(data, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(ptr, RT_ERROR_INVALID_VALUE);
    COND_RETURN_ERROR_MSG_INNER(
        size == 0U, RT_ERROR_INVALID_VALUE, "Value 0 for parameter size is invalid. Expected value: greater than 0.");

    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();

    rtError_t error = deviceDrv->DevMemAllocWithBackupFlag(
        ptr, static_cast<uint64_t>(size), RT_MEMORY_DEFAULT, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR,
            "Failed to allocate device memory, size=%u bytes, kind=%u(RT_MEMORY_DEFAULT), "
            "retCode=%#x.",
            size, RT_MEMORY_DEFAULT, static_cast<uint32_t>(error));
        return error;
    }

    error = deviceDrv->MemSetSync(*ptr, static_cast<uint64_t>(size), 0U, static_cast<uint64_t>(size));
    if (error != RT_ERROR_NONE) {
        ERROR_GOTO(
            error, FAIL_ALLOC, "Memset value failed, size=%u bytes, retCode=%#x.", size, static_cast<uint32_t>(error));
    }

    error = deviceDrv->MemCopySync(
        *ptr, static_cast<uint64_t>(size), data, static_cast<uint64_t>(size), RT_MEMCPY_HOST_TO_DEVICE);
    if (error != RT_ERROR_NONE) {
        if (error == RT_ERROR_DRV_NOT_SUPPORT) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1016, "Initializing model metadata",
                "The driver does not support synchronous host-to-device memory copy");
        }
        ERROR_GOTO(
            error, FAIL_ALLOC, "Memory copy value failed, size=%u(bytes), kind=%s, retCode=%#x.", size,
            MemcpyKindToStr(RT_MEMCPY_HOST_TO_DEVICE), static_cast<uint32_t>(error));
    }

    return RT_ERROR_NONE;

FAIL_ALLOC:
    (void)deviceDrv->DevMemFree(*ptr, dev->Id_());
    *ptr = nullptr;
    return error;
}

rtError_t Model::LabelAlloc(Label* const labelIn, uint16_t& labelId)
{
    const std::unique_lock<std::mutex> lk(labelMapMutex_);

    COND_RETURN_AND_MSG_OUTER(
        isModelDelete_, RT_ERROR_LABEL_ALLOCATOR, ErrorCode::EE1018, "Label creation",
        "The model associated with the label has been destroyed");
    const rtError_t ret = labelAllocator_->LabelIdAlloc(labelId);
    ERROR_RETURN_MSG_INNER(ret, "Failed to allocate label ID, retCode=%#x.", static_cast<uint32_t>(ret));
    labelMap_[labelId] = labelIn;
    return ret;
}

rtError_t Model::LabelFree(const uint16_t labelId)
{
    const std::unique_lock<std::mutex> lk(labelMapMutex_);
    COND_RETURN_WARN(
        isModelDelete_, RT_ERROR_LABEL_MODEL_RELEASED, "don't free label resource after model tear down, label_id=%u.",
        static_cast<uint32_t>(labelId));
    (void)labelMap_.erase(labelId);
    return labelAllocator_->LabelIdFree(labelId);
}

rtError_t Model::CmoIdAlloc(const uint32_t logicId, uint16_t& cmoId)
{
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_CMO_BARRIER)) {
        return RT_ERROR_NONE;
    }

    int32_t tempId = 0;
    const std::unique_lock<std::mutex> lk(cmoIdMapMutex_);
    const auto it = logicIdToCMOIdMap_.find(logicId);
    if (it == logicIdToCMOIdMap_.end()) {
        const rtError_t error = deviceDrv->CmoIdAlloc(&tempId, dev->Id_(), dev->DevGetTsId());
        ERROR_RETURN(error, "Failed to alloc cmo id, retCode=%#x.", static_cast<uint32_t>(error));
        cmoId = static_cast<uint16_t>(tempId);
        logicIdToCMOIdMap_[logicId] = cmoId;
    } else {
        cmoId = it->second;
    }
    RT_LOG(RT_LOG_INFO, "alloc cmo id success, logicId=%u, cmoId=%hu.", logicId, cmoId);
    return RT_ERROR_NONE;
}

rtError_t Model::GetCmoId(const uint32_t logicId, uint16_t& cmoId)
{
    Device* const dev = context_->Device_();
    if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_CMO_BARRIER)) {
        return RT_ERROR_NONE;
    }

    const std::unique_lock<std::mutex> lk(cmoIdMapMutex_);
    const auto iter = logicIdToCMOIdMap_.find(logicId);
    if (iter == logicIdToCMOIdMap_.end()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "Waiting for cache memory operations to complete",
            RtFmtMsg(
                "Call aclrtCmoAsyncWithBarrier with the same barrier ID before waiting for the barrier. "
                "The CMO ID mapping does not exist for model (model_id=%u), logicId=%u",
                Id_(), logicId));
        return RT_ERROR_MODEL_EXIT_ID;
    }
    cmoId = iter->second;
    return RT_ERROR_NONE;
}

void Model::CmoIdFree(void)
{
    Device* const dev = context_->Device_();
    Driver* const deviceDrv = dev->Driver_();
    if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_CMO_BARRIER)) {
        return;
    }

    const std::unique_lock<std::mutex> lk(cmoIdMapMutex_);
    for (auto it = logicIdToCMOIdMap_.begin(); it != logicIdToCMOIdMap_.end(); it++) {
        const uint16_t tempCmoId = it->second;
        (void)deviceDrv->CmoIdFree(static_cast<int32_t>(tempCmoId), dev->Id_(), dev->DevGetTsId());
    }
    logicIdToCMOIdMap_.clear();
    return;
}

rtError_t Model::AicpuModelSetExtId(const uint32_t modelId, const uint32_t extId)
{
    aicpu::AicpuExtendInfo extInfoMsg;

    extInfoMsg.msgType = static_cast<uint8_t>(aicpu::AicpuExtInfoMsgType::EXT_MODEL_ID_MSG_TYPE);
    extInfoMsg.version = 0U;
    extInfoMsg.modelIdMap.modelId = modelId;
    extInfoMsg.modelIdMap.extendModelId = extId;

    rtKernelLaunchNames_t launchNames;
    launchNames.soName = nullptr;
    launchNames.kernelName = AICPU_EXT_INFO_CONFIG_OP_NAME;
    launchNames.opName = AICPU_EXT_INFO_CONFIG_OP_NAME;
    RT_LOG(RT_LOG_DEBUG, "Set task to aicpu, modelId=%u, extId=%u.", modelId, extId);
    const auto retErr = SendTaskToAicpu(
        &launchNames, 1U, static_cast<const void*>(&extInfoMsg), static_cast<uint32_t>(sizeof(aicpu::AicpuExtendInfo)),
        0U);
    return retErr;
}

rtError_t Model::SendTaskToAicpu(
    const rtKernelLaunchNames_t* const launchNames, const uint32_t coreDim, const void* const args,
    const uint32_t argsSize, const uint32_t flag)
{
    Device* const dev = context_->Device_();
    Stream* const stm = dev->PrimaryStream_();
    NULL_PTR_RETURN(stm, RT_ERROR_STREAM_NULL);

    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* kernTask = stm->AllocTask(&submitTask, TS_TASK_TYPE_KERNEL_AICORE, errorReason);
    NULL_PTR_RETURN(kernTask, errorReason);

    std::function<void()> const devTaskRecycle = [&dev, &kernTask]() {
        (void)dev->GetTaskFactory()->Recycle(kernTask);
    };
    StarsArgLoaderResult result{};
    ScopeGuard taskGuard(devTaskRecycle);
    // Init task
    AicpuTaskInit(kernTask, static_cast<uint16_t>(coreDim), flag);
    RT_LOG(
        RT_LOG_INFO, "flag=%u, kernelFlag=0x%x, blkdim=%u, soName=%s, kernel_name=%s.", flag,
        kernTask->u.aicpuTaskInfo.comm.kernelFlag, kernTask->u.aicpuTaskInfo.comm.dim,
        launchNames->soName != nullptr ? launchNames->soName : "null",
        launchNames->kernelName != nullptr ? launchNames->kernelName : "null");

    // Set args for task
    rtArgsEx_t argsInfo = {};
    argsInfo.args = const_cast<void*>(args);
    argsInfo.argsSize = argsSize;
    rtError_t retErr = stm->LoadArgsInfo(&argsInfo, false, &result, LoadPolicy::LP_CPU_KRN);
    ERROR_RETURN(retErr, "Failed to load cpu Kernel args , retCode=%d.", retErr);

    SetArgs(kernTask, result.kerArgs, argsSize, result.handle);
    result.handle = nullptr;

    retErr = FillKernelLaunchPara(launchNames, kernTask, dev->ArgLoader_());
    ERROR_RETURN(retErr, "Failed to fill kernel launch para, retCode=%d.", retErr);

    // Set kernel type and flags
    kernTask->u.aicpuTaskInfo.aicpuKernelType = static_cast<uint8_t>(TS_AICPU_KERNEL_AICPU);
    // Submit task
    retErr = dev->SubmitTask(kernTask);
    ERROR_RETURN(retErr, "Failed to submit kernel task, retCode=%d.", retErr);
    taskGuard.ReleaseGuard();

    return stm->Synchronize();
}

rtError_t Model::GetModelName(const uint32_t maxLen, char_t* const name) const
{
    const errno_t error = memcpy_s(name, static_cast<size_t>(maxLen), name_.c_str(), name_.length() + 1U);
    if (error != EOK) {
        std::stringstream ss;
        ss << std::hex << "name=0x" << RtPtrToValue(name) << ", src=0x" << RtPtrToValue(name_.c_str()) << std::dec
           << ", maxLen=" << maxLen << ", size=" << (name_.length() + 1U) << ".";
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1020, "Getting the model name", "memcpy_s", std::to_string(error), strerror(error),
            ss.str().c_str());
        return RT_ERROR_SEC_HANDLE;
    }
    return RT_ERROR_NONE;
}

rtError_t Model::UpdateSnapShotSqe(void)
{
    rtError_t error = RT_ERROR_NONE;
    for (Stream* const stm : streams_) {
        error = stm->UpdateSnapShotSqe();
        ERROR_RETURN_MSG_INNER(
            error, "Update sqe failed, model_id=%u, stream_id=%d, retCode=%#x.", Id_(), stm->Id_(),
            static_cast<uint32_t>(error));
    }
    return error;
}
rtError_t Model::MemWaitDevAlloc(void** devMem, const Device* const dev)
{
    const uint32_t ALLOC_MAX_NUM = PAGE_SIZE / MEM_WAIT_SPLIT_SIZE;
    rtError_t ret = RT_ERROR_NONE;
    const std::lock_guard<std::mutex> lock(memWaitMutex_);
    if (currentAddr_ == nullptr || allocTimes_ == ALLOC_MAX_NUM) {
        currentAddr_ = nullptr;
        allocTimes_ = 0;
        ret = dev->Driver_()->DevMemAllocWithBackupFlag(&currentAddr_, PAGE_SIZE, RT_MEMORY_DDR, dev->Id_());
        COND_RETURN_ERROR(
            ret != RT_ERROR_NONE, ret, "alloc dev memory failed, retCode=%#x, size=%" PRIu64 "(bytes), dev_id=%u.", ret,
            PAGE_SIZE, dev->Id_());
        devAddrList_.push_back(currentAddr_);
    }
    *devMem = RtValueToPtr<void*>((RtPtrToValue)(currentAddr_) + allocTimes_ * MEM_WAIT_SPLIT_SIZE);
    allocTimes_++;
    return RT_ERROR_NONE;
}

rtError_t Model::RegisterHcclStream(Stream* const stream)
{
    const std::lock_guard<std::mutex> guard(hcclStreamsMutex_);
    (void)hcclStreams_.insert(stream);
    return RT_ERROR_NONE;
}

rtError_t Model::CollectHcclStreams(std::vector<Stream*>& streams) const
{
    const std::lock_guard<std::mutex> guard(hcclStreamsMutex_);
    streams.assign(hcclStreams_.begin(), hcclStreams_.end());
    return RT_ERROR_NONE;
}

rtError_t Model::ModelGetStreams(Stream** streams, uint32_t* numStreams) const
{
    RT_LOG(
        RT_LOG_INFO, "start to get all streams in the model, modelId=%u, deviceId=%u, input numStreams=%u.", id_,
        context_->Device_()->Id_(), *numStreams);
    if (!isModelComplete_) {
        RT_LOG(RT_LOG_WARNING, "The model is not completely loaded, modelId=%u.", id_);
    }
    const uint32_t mdlStreamNum = static_cast<uint32_t>(streams_.size());
    if (streams == nullptr) {
        *numStreams = mdlStreamNum;
        RT_LOG(
            RT_LOG_INFO, "streams is nullptr, the number of all streams in the model is %u, deviceId=%u, modelId=%u.",
            *numStreams, context_->Device_()->Id_(), id_);
        return RT_ERROR_NONE;
    }
    const uint32_t retStreamNum = std::min(*numStreams, mdlStreamNum);
    uint32_t count = 0U;
    for (Stream* const stm : streams_) {
        if (count >= retStreamNum) {
            break;
        }
        streams[count++] = stm;
    }
    // 如果numStreams大于实际stm数量，剩余空间填充null
    for (uint32_t i = retStreamNum; i < *numStreams; i++) {
        streams[i] = nullptr;
    }
    *numStreams = retStreamNum;
    COND_RETURN_AND_MSG_OUTER(
        *numStreams < mdlStreamNum, RT_ERROR_INSUFFICIENT_INPUT_ARRAY, ErrorCode::EE1011,
        "Obtaining the stream associated with a model running instance", *numStreams, "numStreams",
        "The array space is insufficient. The array size is less than the total number of model streams " +
            std::to_string(mdlStreamNum));
    RT_LOG(
        RT_LOG_INFO,
        "end to get all streams in the model, modelId=%u, deviceId=%u, output numStreams=%u, mdlNumStreams=%u.", id_,
        context_->Device_()->Id_(), *numStreams, mdlStreamNum);
    return RT_ERROR_NONE;
}

rtError_t Model::ModelGetTasks(void** tasks, uint32_t* numTasks) const
{
    RT_LOG(RT_LOG_INFO, "start to get model tasks, modelId=%u, input numTasks=%u.", id_, *numTasks);
    if (!isModelComplete_) {
        RT_LOG(RT_LOG_WARNING, "The model is not completely loaded, modelId=%u.", id_);
    }

    const uint32_t capacity = *numTasks;
    uint32_t total = 0U;
    std::vector<TaskInfo*> taskInfos;
    for (Stream* const stm : streams_) {
        std::vector<uint16_t> taskIds;
        stm->GetDelayRecycleTaskIdWithLock(taskIds);
        // 数量和列表查询均过滤内部任务；数组已满时仍统计全部可见任务。
        for (const uint16_t taskId : taskIds) {
            TaskInfo* const task = stm->Device_()->GetTaskFactory()->GetTask(stm->Id_(), taskId);
            if (task == nullptr) {
                RT_LOG(
                    RT_LOG_ERROR, "task is nullptr, modelId=%u, streamId=%d, taskId=%u.", id_, stm->Id_(),
                    static_cast<uint32_t>(taskId));
                return RT_ERROR_INVALID_VALUE;
            }
            if (task->taskOwner == static_cast<uint8_t>(TaskOwner::RT_TASK_INNER)) {
                continue;
            }
            COND_RETURN_ERROR_MSG_INNER(
                total == UINT32_MAX, RT_ERROR_INVALID_VALUE, "Model task count exceeds UINT32_MAX, modelId=%u.", id_);
            ++total;
            if ((tasks != nullptr) && (taskInfos.size() < capacity)) {
                taskInfos.push_back(task);
            }
        }
    }

    const uint32_t taskNum = total;
    if (tasks == nullptr) {
        *numTasks = taskNum;
        return RT_ERROR_NONE;
    }
    const uint32_t retTaskNum = std::min(capacity, taskNum);
    for (uint32_t i = 0U; i < retTaskNum; ++i) {
        tasks[i] = RtPtrToPtr<void*>(taskInfos[i]);
    }
    for (uint32_t i = retTaskNum; i < capacity; ++i) {
        tasks[i] = nullptr;
    }
    *numTasks = retTaskNum;
    COND_RETURN_AND_MSG_OUTER(
        retTaskNum < taskNum, RT_ERROR_INSUFFICIENT_INPUT_ARRAY, ErrorCode::EE1011,
        "Obtaining all tasks in a model running instance", retTaskNum, "numTasks",
        RtFmtMsg(
            "The array space is insufficient. The array size is less than the total number of model tasks %u",
            taskNum));
    return RT_ERROR_NONE;
}

rtError_t Model::ModelDestroyRegisterCallback(rtCallback_t const fn, const void* ptr)
{
    const std::unique_lock<std::mutex> mdlDestroyCallbackLock(mdlDestroyCallbackMutex_);
    MdlDestroyCallbackInfo info{fn, RtPtrToUnConstPtr<void*>(ptr)};
    const auto callBackIter = mdlDestroyCallbackSet_.find(info);
    COND_RETURN_AND_MSG_OUTER(
        callBackIter != mdlDestroyCallbackSet_.end(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "rtModelDestroyRegisterCallback", "fn",
        "The callback function fn has been registered and cannot be registered again");
    (void)mdlDestroyCallbackSet_.insert(info);
    return RT_ERROR_NONE;
}

rtError_t Model::ModelDestroyUnregisterCallback(rtCallback_t const fn)
{
    const std::unique_lock<std::mutex> mdlDestroyCallbackLock(mdlDestroyCallbackMutex_);
    MdlDestroyCallbackInfo info{fn, nullptr};
    const auto callBackIter = mdlDestroyCallbackSet_.find(info);
    COND_RETURN_AND_MSG_OUTER(
        callBackIter == mdlDestroyCallbackSet_.end(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "rtModelDestroyUnregisterCallback", "fn", "The callback function fn has not been registered");
    (void)mdlDestroyCallbackSet_.erase(callBackIter);
    return RT_ERROR_NONE;
}

rtError_t Model::ModelDestroyCallback()
{
    Runtime* const runtime = Runtime::Instance();
    if (Runtime::IsProcessExiting(runtime)) {
        return RT_ERROR_NONE;
    }

    std::vector<MdlDestroyCallbackInfo> callbackInfos;
    {
        const std::unique_lock<std::mutex> mdlDestroyCallbackLock(mdlDestroyCallbackMutex_);
        callbackInfos.assign(mdlDestroyCallbackSet_.begin(), mdlDestroyCallbackSet_.end());
    }

    for (const auto& CallBackInfo : callbackInfos) {
        if (CallBackInfo.callback != nullptr) {
            RT_LOG(RT_LOG_DEBUG, "func [%p] mdlDestroy callback start.", CallBackInfo.callback);
            CallBackInfo.callback(CallBackInfo.ptr);
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Model::CacheLastTaskExtendInfo(const Stream* const stm, const char* infoPtr, const size_t infoSize)
{
    const uint32_t taskId = InnerThreadLocalContainer::GetLastTaskId();

    const std::lock_guard<std::mutex> lock(extendInfosMutex_);
    (void)this->extendInfos_[stm->Id_()][taskId].assign(infoPtr, infoSize);

    return RT_ERROR_NONE;
}

rtError_t Model::GetTaskExtendInfo(int32_t streamId, uint32_t taskId, std::string& info) const
{
    const std::lock_guard<std::mutex> lock(extendInfosMutex_);
    auto itStream = this->extendInfos_.find(streamId);
    if (itStream == this->extendInfos_.end()) {
        RT_LOG(RT_LOG_DEBUG, "Task extend info stream not found, stream_id=%d, task_id=%u.", streamId, taskId);
        info.clear();
        return RT_ERROR_NOT_FOUND;
    }

    auto itTask = itStream->second.find(taskId);
    if (itTask == itStream->second.end()) {
        RT_LOG(RT_LOG_DEBUG, "Task extend info task not found, stream_id=%d, task_id=%u.", streamId, taskId);
        info.clear();
        return RT_ERROR_NOT_FOUND;
    }

    info = itTask->second;
    return RT_ERROR_NONE;
}

void Model::ClearTaskExtendInfo(const int32_t streamId, const uint32_t taskId)
{
    const std::lock_guard<std::mutex> lock(extendInfosMutex_);
    auto itStream = this->extendInfos_.find(streamId);
    if (itStream != this->extendInfos_.end()) {
        (void)itStream->second.erase(taskId);
        if (itStream->second.empty()) {
            (void)this->extendInfos_.erase(itStream);
        }
    }
}
} // namespace runtime
} // namespace cce
