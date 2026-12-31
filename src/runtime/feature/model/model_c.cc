/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "enum_desc.hpp"
#include <algorithm>
#include <string>
#include "model_c.hpp"
#include "notify_c.hpp"
#include "stream.hpp"
#include "notify.hpp"
#include "task_david.hpp"
#include "error_message_manage.hpp"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "stream_david.hpp"
#include "stream_c.hpp"
#include "ctrl_sq.hpp"
#include "runtime_dump_task.h"
#include "model_maintaince_task.h"
#include "model_execute_task.h"
#include "model_to_aicpu_task.h"
#include "model_graph_task.h"
#include "model_update_task.h"
#include "stars_david.hpp"
#include "capture_model_utils.hpp"
#include "stream_jetty_handler.h"
#include "program.hpp"
#include "runtime_handle_guard.h"
#include "task.hpp"

namespace cce {
namespace runtime {

rtError_t ModelDebugRegister(
    Model* const mdl, const uint32_t flag, const void* const addr, uint32_t* const streamId, uint32_t* const taskId,
    Stream* const dftStm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dftStm, RT_ERROR_STREAM_NULL, "Registering a debugging task for a model");
    COND_RETURN_WARN(
        mdl->IsDebugRegister(), RT_ERROR_DEBUG_REGISTER_FAILED, "Failed to debug register model repeatedly.");

    rtError_t error = RT_ERROR_NONE;
    Device* device = dftStm->Device_();
    if (device->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        RtDebugRegisterParam param = {addr, mdl->Id_(), flag};
        error = device->GetCtrlSQ().SendDebugRegisterMsg(RtCtrlMsgType::RT_CTRL_MSG_DEBUG_REGISTER, param, taskId);
        *streamId = device->GetCtrlSQ().GetStream()->Id_();
        ERROR_RETURN_MSG_INNER(error, "Failed to SendDebugRegisterMsg, retCode=%#x.", error);
        mdl->SetDebugRegister(true);
        return error;
    }
    *streamId = static_cast<uint32_t>(dftStm->Id_());

    TaskInfo* rtDbgRegTask = nullptr;
    error = CheckTaskCanSend(dftStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", dftStm->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = dftStm;
    dftStm->StreamLock();
    rtDbgRegTask = dftStm->AllocTask(nullptr, TS_TASK_TYPE_DEBUG_REGISTER, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtDbgRegTask == nullptr, error, dftStm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", dftStm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = rtDbgRegTask->id;
    dstStm = rtDbgRegTask->stream;
    error = DebugRegisterTaskInit(rtDbgRegTask, mdl->Id_(), addr, flag);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtDbgRegTask); TaskRollBack(dstStm, pos); dftStm->StreamUnLock();
                                , "Failed to initialize debug register task, stream_id=%d, retCode=%#x.", dftStm->Id_(),
                                static_cast<uint32_t>(error));
    error = DavidSendTask(rtDbgRegTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtDbgRegTask); TaskRollBack(dstStm, pos); dftStm->StreamUnLock();
                                , "Failed to submit debug register task, stream_id=%d, retCode=%#x.", dftStm->Id_(),
                                static_cast<uint32_t>(error));
    dftStm->StreamUnLock();
    *taskId = rtDbgRegTask->taskSn;
    error = dftStm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002,
        "Registering a debugging task for a model failed.");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize DebugRegisterTask, retCode=%#x.", static_cast<uint32_t>(error));

    mdl->SetDebugRegister(true);
    return error;
}

rtError_t ModelDebugUnRegister(Model* const mdl, Stream* const dftStm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dftStm, RT_ERROR_STREAM_NULL, "Deregistering a debugging task for a model");
    COND_RETURN_WARN(
        !mdl->IsDebugRegister(), RT_ERROR_DEBUG_UNREGISTER_FAILED,
        "Failed to debug unregister model. The model is not debug registered.");
    rtError_t error = RT_ERROR_NONE;
    Device* device = dftStm->Device_();
    if (device->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        RtDebugUnRegisterParam param = {mdl->Id_()};
        error = device->GetCtrlSQ().SendDebugUnRegisterMsg(RtCtrlMsgType::RT_CTRL_MSG_DEBUG_UNREGISTER, param);
        ERROR_RETURN_MSG_INNER(error, "Failed to SendDebugUnRegisterMsg, retCode=%#x.", error);
        mdl->SetDebugRegister(false);
        return error;
    }

    TaskInfo* rtDbgUnregTask = nullptr;
    error = CheckTaskCanSend(dftStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", dftStm->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = dftStm;
    dftStm->StreamLock();
    rtDbgUnregTask = dftStm->AllocTask(nullptr, TS_TASK_TYPE_DEBUG_UNREGISTER, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtDbgUnregTask == nullptr, error, dftStm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", dftStm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = rtDbgUnregTask->id;
    dstStm = rtDbgUnregTask->stream;
    (void)DebugUnRegisterTaskInit(rtDbgUnregTask, mdl->Id_());
    error = DavidSendTask(rtDbgUnregTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtDbgUnregTask); TaskRollBack(dstStm, pos);
                                dftStm->StreamUnLock();
                                , "Failed to submit DebugUnRegisterTask, stream_id=%d, retCode=%#x", dftStm->Id_(),
                                static_cast<uint32_t>(error));
    dftStm->StreamUnLock();
    error = dftStm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002,
        "Deregistering a debugging task for a model failed.");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize DebugUnRegisterTask, retCode=%#x.", static_cast<uint32_t>(error));

    mdl->SetDebugRegister(false);
    return error;
}

rtError_t ModelExit(Model* const mdl, Stream* const stm)
{
    UNUSED(stm);
    mdl->IncModelExitNum();
    return RT_ERROR_NONE;
}

static uint32_t GetRealStreamId(const Stream* const desStm, uint32_t desTaskId)
{
    uint32_t realStreamId = desStm->Id_();
    if (desStm->IsAutoSplitSq() && !desStm->IsSlaveStream()) {
        for (Stream* slave : desStm->GetAutoSplitCtx()->slaveStreams) {
            bool isFind = false;
            const std::vector<uint16_t>& taskIds = slave->GetDelayRecycleTaskId();
            for (uint16_t i = 0U; i < taskIds.size(); i++) {
                const uint16_t taskId = taskIds[i];
                TaskInfo* task = desStm->Device_()->GetTaskFactory()->GetTask(slave->Id_(), taskId);
                if (task == nullptr) {
                    continue;
                }
                if (desTaskId == task->taskSn) {
                    realStreamId = slave->Id_();
                    isFind = true;
                    break;
                }
            }
            if (isFind) {
                break;
            }
        }
    }
    return realStreamId;
}

rtError_t MdlTaskUpdate(const Stream* const desStm, uint32_t desTaskId, Stream* sinkStm, rtMdlTaskUpdateInfo_t* para)
{
    void* devCopyMem = nullptr;
    uint32_t tilingTabLen = 0;
    Device* dev = sinkStm->Device_();
    Context* const curCtx = desStm->Context_();
    Program* program = nullptr;
    rtError_t error = GetValidatedObject<Program>(RtPtrToPtr<rtBinHandle>(para->hdl), program);
    ERROR_RETURN_MSG_INNER(error, "Failed to validate bin handle, retCode=%#x.", static_cast<uint32_t>(error));

    error = program->CopyTilingTabToDev(curCtx, dev, &devCopyMem, &tilingTabLen);
    ERROR_RETURN_MSG_INNER(error, "Failed to build tiling table, retCode=%#x.", static_cast<uint32_t>(error));

    TaskInfo* tsk = nullptr;
    uint32_t pos = 0xFFFFU;
    error = CheckTaskCanSend(sinkStm);
    ERROR_PROC_RETURN_MSG_INNER(error, (void)dev->Driver_()->DevMemFree(devCopyMem, sinkStm->Device_()->Id_());
                                , "Failed to check stream, stream_id=%d, retCode=%#x.", sinkStm->Id_(),
                                static_cast<uint32_t>(error));
    sinkStm->StreamLock();
    Stream* dstStm = sinkStm; // 用于存储实际发送任务的 stream
    tsk = sinkStm->AllocTask(nullptr, TS_TASK_TYPE_MODEL_TASK_UPDATE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(tsk == nullptr, error, sinkStm->StreamUnLock();
                                     (void)dev->Driver_()->DevMemFree(devCopyMem, sinkStm->Device_()->Id_());
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", sinkStm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = tsk->id;
    dstStm = tsk->stream;
    uint32_t realStreamId = GetRealStreamId(desStm, desTaskId);
    (void)ModelTaskUpdateInit(
        tsk, static_cast<uint16_t>(realStreamId), desTaskId, static_cast<uint16_t>(dstStm->Id_()), devCopyMem,
        tilingTabLen, para);
    error = DavidSendTask(tsk, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(tsk); TaskRollBack(dstStm, pos); sinkStm->StreamUnLock();
                                (void)dev->Driver_()->DevMemFree(devCopyMem, dev->Id_());
                                , "Failed to submit model update task, error=%#x.", static_cast<uint32_t>(error));
    sinkStm->StreamUnLock();
    dstStm->PushbackTilingTblAddr(devCopyMem);
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, devCopyMem=%p, stream_id=%d pos=%u.", dev->Id_(), devCopyMem, sinkStm->Id_(), pos);
    return RT_ERROR_NONE;
}

rtError_t AicpuMdlDestroy(Model* const mdl)
{
    Context* const context = mdl->Context_();
    Stream* const defaultStream = context->DefaultStream_();

    TaskInfo* toAicpuTask = nullptr;
    const uint32_t executorFlag = mdl->GetModelExecutorType();
    rtError_t error = CheckTaskCanSend(defaultStream);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", defaultStream->Id_(),
        static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = defaultStream;
    defaultStream->StreamLock();
    toAicpuTask = defaultStream->AllocTask(nullptr, TS_TASK_TYPE_MODEL_TO_AICPU, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(toAicpuTask == nullptr, error, defaultStream->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", defaultStream->Id_(),
                                     static_cast<uint32_t>(error));
    pos = toAicpuTask->id;
    dstStm = toAicpuTask->stream;
    (void)ModelToAicpuTaskInit(
        toAicpuTask, mdl->Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_DESTROY), executorFlag,
        RtPtrToValue(mdl->GetAicpuModelInfo()));
    error = DavidSendTask(toAicpuTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(
        error, TaskUnInitProc(toAicpuTask); TaskRollBack(dstStm, pos); defaultStream->StreamUnLock();
        , "Failed to submit ModelToAicpuTask task, model_id=%u, error=%#x.", mdl->Id_(), static_cast<uint32_t>(error));
    defaultStream->StreamUnLock();
    error = defaultStream->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002, "Destroying AI CPU model failed.");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize stream, model_id=%u, stream_id=%d, retCode=%#x.", mdl->Id_(),
        defaultStream->Id_(), static_cast<uint32_t>(error));
    return error;
}

static rtError_t AsyncJettyToHead(const Model* const mdl, Stream* const stm)
{
    if (!mdl->GetNeedUpdateUBPi()) {
        return RT_ERROR_NONE;
    }
    const auto jettyInfo = mdl->GetJettyInfo();
    if (jettyInfo.empty()) {
        return RT_ERROR_NONE;
    }

    RT_LOG(RT_LOG_INFO, "ub model includes async copy task, list_size=%zu.", jettyInfo.size());

    rtError_t error = RT_ERROR_NONE;
    rtUbDbInfo_t dbInfo;
    dbInfo.wrCqe = 0U;
    dbInfo.dbNum = UB_DOORBELL_NUM_MIN;

    for (const auto& info : jettyInfo) {
        dbInfo.info[0].dieId = info.dieId;
        dbInfo.info[0].jettyId = info.jettyId;
        dbInfo.info[0].functionId = info.functionId;
        dbInfo.info[0].piValue = info.piValue;
        error = StreamUbDbSend(&dbInfo, stm, static_cast<uint16_t>(UbDmaSqeSource::RT_UBDMA_SOURCE_MODEL_EXE));
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "send ub doorbell failed, stream_id=%d, jetty_id=%u, error=%d.",
            stm->Id_(), static_cast<uint32_t>(info.jettyId), error);
    }

    return RT_ERROR_NONE;
}

static rtError_t FlushJettyForModel(Model* const mdl)
{
    if (!Runtime::Instance()->GetConnectUbFlag()) {
        return RT_ERROR_NONE;
    }
    if (IsSoftwareSqCaptureModel(mdl)) {
        return RT_ERROR_NONE;
    }

    JettyManager* jettyMgr = mdl->Context_()->Device_()->GetJettyManager();
    if (jettyMgr == nullptr) {
        return RT_ERROR_NONE;
    }

    ScopeGuard rollbackJetty([mdl]() {
        if (mdl->IsAutoSplitSq() && mdl->IsUseDwqe()) {
            StreamJettyHandler::RollbackDwqeJetty(mdl);
            mdl->SetNeedRebindJetty(true);
        }
    });
    RT_LOG(RT_LOG_INFO, "FlushJettyForModel start, model_id=%u.", mdl->Id_());
    rtError_t error = RT_ERROR_NONE;
    for (Stream* stm : mdl->StreamList_()) {
        if (stm == nullptr) {
            continue;
        }
        for (const JettyType type : MODEL_JETTY_TYPES) {
            StreamJettyContext* ctx = jettyMgr->GetStreamJettyContext(stm->Id_(), type);
            if (ctx == nullptr || ctx->filledWqeCount == 0U) {
                continue;
            }
            if (type != JettyType::JETTY_TYPE_H2D_DWQE) {
                error = StreamJettyHandler::PrepareJettyOnModelEnd(stm, type);
                ERROR_RETURN_MSG_INNER(
                    error, "PrepareJettyOnModelEnd failed, stream_id=%d, type=%s(%d), retCode=%#x.", stm->Id_(),
                    JettyTypeName(type), static_cast<int32_t>(type), error);
            } else {
                if (mdl->GetNeedRebindJetty() && ctx->jettyHandleList.front().second == 0ULL) {
                    error = jettyMgr->PreAllocJetty(type, {JETTY_DEPTH_DWQE});
                    ERROR_RETURN_MSG_INNER(
                        error, "PreAlloc DWQE jetty during rebind failed, model_id=%u, stream_id=%d, retCode=%#x.",
                        mdl->Id_(), stm->Id_(), static_cast<uint32_t>(error));
                }
            }
            error = StreamJettyHandler::BindJetty(stm, type, mdl);
            ERROR_RETURN_MSG_INNER(
                error, "BindJetty failed, model_id=%u, stream_id=%d, type=%s(%d), retCode=%#x.", mdl->Id_(), stm->Id_(),
                JettyTypeName(type), static_cast<int32_t>(type), error);
        }
    }

    error = StreamJettyHandler::RefreshModelJettyInfoList(mdl);
    ERROR_RETURN_MSG_INNER(
        error, "RefreshModelJettyInfoList failed, model_id=%u, retCode=%#x.", mdl->Id_(), static_cast<uint32_t>(error));
    mdl->SetNeedUpdateUBPi(false);
    mdl->SetNeedRebindJetty(false);
    rollbackJetty.ReleaseGuard();
    RT_LOG(RT_LOG_INFO, "FlushJettyForModel success, model_id=%u.", mdl->Id_());
    return RT_ERROR_NONE;
}

rtError_t ModelSubmitExecuteTask(Model* const mdl, Notify* const notify, Stream* const streamIn)
{
    const bool needRebind = mdl->GetNeedRebindJetty();
    if (needRebind) {
        RT_LOG(RT_LOG_INFO, "Jetty rebind needed for model after execution failure, model_id=%u.", mdl->Id_());
        const rtError_t rebindError = FlushJettyForModel(mdl);
        COND_RETURN_ERROR_MSG_INNER(
            rebindError != RT_ERROR_NONE, rebindError,
            "FlushJettyForModel failed during rebind, model_id=%u, retCode=%#x.", mdl->Id_(),
            static_cast<uint32_t>(rebindError));
    }
    // 首次绑定或重绑Jetty需要刷新PI表
    if (mdl->IsAutoSplitSq() && mdl->IsSendSqe() && mdl->IsUseDwqe() &&
        (needRebind || mdl->GetDwqePiInfoDevice().empty())) {
        const rtError_t error = PrepareDwqePiInfo(mdl);
        ERROR_PROC_RETURN_MSG_INNER(
            error, mdl->SetNeedRebindJetty(true), "Prepare DWQE PI info failed, model_id=%u, retCode=%#x.", mdl->Id_(),
            static_cast<uint32_t>(error));
    }

    rtError_t error = AsyncJettyToHead(mdl, streamIn);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Failed to send UB doorbell, stream_id=%d, model_id=%u.", streamIn->Id_(),
        mdl->Id_());

    // private func, the caller guarantees that the pointer is not nullptr
    const uint32_t executeType = mdl->ModelExecuteType();
    const uint32_t executorFlag = mdl->GetModelExecutorType();
    RT_LOG(
        RT_LOG_DEBUG, "execute stream, model execute type=%u, model_id=%u, stream_id=%d.", executeType, mdl->Id_(),
        streamIn->Id_());
    COND_RETURN_ERROR_MSG_INNER(
        (executeType > EXECUTOR_AICPU), RT_ERROR_MODEL_EXECUTOR,
        "Unsupported executor type=%s, valid range is [0, %u], modelId=%u.", ModelExecutorToString(executeType).c_str(),
        EXECUTOR_AICPU, mdl->Id_());

    if (executeType != EXECUTOR_AICPU) {
        error = ModelSerialSchedPreProc(streamIn, notify, mdl);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Model serial sched pre proc failed, stream_id=%d.", streamIn->Id_());
    }

    TaskInfo* exeTask = nullptr;
    error = CheckTaskCanSend(streamIn);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamIn->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = streamIn;
    streamIn->StreamLock();
    exeTask = streamIn->AllocTask(nullptr, TS_TASK_TYPE_MODEL_EXECUTE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(exeTask == nullptr, error, streamIn->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamIn->Id_(),
                                     static_cast<uint32_t>(error));
    pos = exeTask->id;
    dstStm = exeTask->stream;
    if (executeType == EXECUTOR_AICPU) {
        error = ModelToAicpuTaskInit(
            exeTask, mdl->Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_EXECUTE), executorFlag,
            RtPtrToValue(mdl->GetAicpuModelInfo()));
    } else if (executeType == EXECUTOR_TS) {
        error = ModelExecuteTaskInit(exeTask, mdl, mdl->Id_(), mdl->GetFirstTaskId());
    } else {
        // no need to do
    }
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "exeTask init failed, retCode=%#x.", static_cast<uint32_t>(error));
        TaskUnInitProc(exeTask);
        TaskRollBack(dstStm, pos);
        streamIn->StreamUnLock();
        return RT_ERROR_MODEL_EXECUTOR;
    }
    exeTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(exeTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(exeTask); TaskRollBack(dstStm, pos); streamIn->StreamUnLock();
                                , "Failed to execute model, model_id=%u, retCode=%#x.", mdl->Id_(),
                                static_cast<uint32_t>(error));
    streamIn->StreamUnLock();
    if (mdl->GetModelType() == ModelType::RT_MODEL_NORMAL) {
        mdl->SetNeedUpdateUBPi(true);
    }

    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamIn->Id_(), static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

static rtError_t SubmitLoadCompleteDirectly(Model* const mdl, Stream* const stream)
{
    TaskInfo* maintainceTask = nullptr;
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stream;
    rtError_t error = CheckTaskCanSend(stream);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream (stream_id=%d), retCode=%#x.", stream->Id_(), static_cast<uint32_t>(error));
    stream->StreamLock();
    maintainceTask = stream->AllocTask(nullptr, TS_TASK_TYPE_MODEL_MAINTAINCE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(maintainceTask == nullptr, error, stream->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stream->Id_(),
                                     static_cast<uint32_t>(error));
    pos = maintainceTask->id;
    dstStm = maintainceTask->stream;
    (void)DavidModelMaintainceTaskInit(
        maintainceTask, MMT_MODEL_PRE_PROC, mdl, stream, RT_MODEL_HEAD_STREAM, mdl->GetFirstTaskId());
    error = DavidSendTask(maintainceTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(maintainceTask); TaskRollBack(dstStm, pos);
                                stream->StreamUnLock();
                                , "Failed to submit stream load complete task, sink stream_id=%d, retCode=%#x.",
                                stream->Id_(), static_cast<uint32_t>(error));
    stream->StreamUnLock();
    return RT_ERROR_NONE;
}

rtError_t ModelLoadCompleteByStream(Model* const mdl)
{
    Stream* stream = nullptr;
    std::function<void()> const stmDestroy = [&mdl, &stream]() {
        if (mdl->NeedLoadAicpuModelTask() && (stream != nullptr)) {
            (void)mdl->Context_()->StreamDestroy(stream);
        }
    };
    ScopeGuard streamGuard(stmDestroy);
    rtError_t error = mdl->LoadCompleteByStreamPrep(stream);
    ERROR_RETURN_MSG_INNER(error, "LoadCompleteByStreamPrep failed, retCode=%#x.", static_cast<uint32_t>(error));

    /* Mini should notify TS model load success for benchmarks,
    and decoupling model load with NPU power for lite */
    TaskInfo* aicpuTask = nullptr;
    const bool isNeedLoadAicpuModel = mdl->NeedLoadAicpuModelTask();
    const uint32_t executorFlag = mdl->GetModelExecutorType();
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stream;
    // per sink stream load complete for mini/cloud
    for (Stream* const sinkStream : mdl->StreamList_()) {
        if (((sinkStream->Flags() & RT_STREAM_AICPU) == 0) && (sinkStream->isModelComplete == false)) {
            sinkStream->isModelComplete = true;
            RT_LOG(RT_LOG_DEBUG, "Load for model_id=%u, stream_id=%d.", mdl->Id_(), sinkStream->Id_());
        }
    }

    error = FlushJettyForModel(mdl);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "FlushJettyForModel failed, model_id=%u, retCode=%#x.", mdl->Id_(),
        static_cast<uint32_t>(error));

    Device* const dev = mdl->Context_()->Device_();
    if (dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        error = dev->GetCtrlSQ().SendModelLoadCompleteMsg(mdl, mdl->GetFirstTaskId());
    } else {
        error = SubmitLoadCompleteDirectly(mdl, stream);
    }
    ERROR_RETURN(error, "Failed to submit load complete task, retCode=%#x.", static_cast<uint32_t>(error));
    mdl->SetNeedSubmitTask(true);

    if (isNeedLoadAicpuModel) {
        RT_LOG(
            RT_LOG_DEBUG, "packet model info for aicpu engine, model_id=%u, stream_id=%d.", mdl->Id_(), stream->Id_());
        aicpuTask = nullptr;
        stream->StreamLock();
        aicpuTask = stream->AllocTask(nullptr, TS_TASK_TYPE_MODEL_TO_AICPU, error);
        COND_PROC_RETURN_ERROR_MSG_INNER(aicpuTask == nullptr, error, stream->StreamUnLock();
                                         , "Failed to allocate task, stream_id=%d, retCode=%#x.", stream->Id_(),
                                         static_cast<uint32_t>(error));
        pos = aicpuTask->id;
        dstStm = aicpuTask->stream;
        (void)ModelToAicpuTaskInit(
            aicpuTask, mdl->Id_(), static_cast<uint32_t>(TS_AICPU_MODEL_LOAD), executorFlag,
            RtPtrToValue(mdl->GetAicpuModelInfo()));
        error = DavidSendTask(aicpuTask, dstStm);
        ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(aicpuTask); TaskRollBack(dstStm, pos); stream->StreamUnLock();
                                    , "Failed to submit aicpu model load task, model_id=%u, retCode=%#x.", mdl->Id_(),
                                    static_cast<uint32_t>(error));
        stream->StreamUnLock();
    }

    /* 这部分往下可以考虑提出来作为公共函数处理 */
    error = mdl->LoadCompleteByStreamPostp(stream);
    ERROR_RETURN_MSG_INNER(error, "LoadCompleteByStreamPostp failed, retCode=%#x.", static_cast<uint32_t>(error));
    streamGuard.ReleaseGuard();
    return error;
}

rtError_t MdlBindTaskSubmit(Model* const mdl, Stream* const streamIn, const uint32_t flag)
{
    TaskInfo* maintainceTask = nullptr;
    Stream* stm = mdl->Context_()->GetCtrlSQStream();
    const rtModelStreamType_t streamType =
        (flag == static_cast<uint32_t>(RT_HEAD_STREAM)) ? RT_MODEL_HEAD_STREAM : RT_MODEL_WAIT_ACTIVE_STREAM;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_PROC_RETURN_MSG_INNER(error, mdl->ModelRemoveStream(streamIn);
                                , "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(),
                                static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    maintainceTask = stm->AllocTask(nullptr, TS_TASK_TYPE_MODEL_MAINTAINCE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        maintainceTask == nullptr, error, stm->StreamUnLock(); mdl->ModelRemoveStream(streamIn);
        , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    pos = maintainceTask->id;
    dstStm = maintainceTask->stream;
    std::function<void()> const errRecycle = [&maintainceTask, &stm, &dstStm, &pos, &mdl, &streamIn]() {
        TaskUnInitProc(maintainceTask);
        TaskRollBack(dstStm, pos);
        stm->StreamUnLock();
        mdl->ModelRemoveStream(streamIn);
    };

    ScopeGuard tskErrRecycle(errRecycle);
    error = DavidModelMaintainceTaskInit(maintainceTask, MMT_STREAM_ADD, mdl, streamIn, streamType, 0U);
    ERROR_RETURN_MSG_INNER(
        error, "DavidModelMaintainceTaskInit failed, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(), mdl->Id_(),
        static_cast<uint32_t>(error));
    error = DavidSendTask(maintainceTask, dstStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit model bind task, stream_id=%d, model_id=%u, retCode=%#x.", stm->Id_(), mdl->Id_(),
        static_cast<uint32_t>(error));
    stm->StreamUnLock();
    tskErrRecycle.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t MdlUnBindTaskSubmit(Model* const mdl, Stream* const streamIn, const bool force)
{
    const uint32_t devId = streamIn->Device_()->Id_();
    const uint32_t tsId = streamIn->Device_()->DevGetTsId();
    const uint32_t sqId = streamIn->GetSqId();
    const uint32_t tail = streamIn->GetCurSqPos();
    Driver* driver = streamIn->Device_()->Driver_();
    uint16_t devTail = 0;
    rtError_t error;
    do {
        error = driver->GetSqTail(devId, tsId, sqId, devTail);
        COND_PROC(
            (error != RT_ERROR_NONE) ||
                (streamIn->Device_()->GetDevRunningState() == static_cast<uint32_t>(DEV_RUNNING_DOWN)),
            break);
    } while (static_cast<uint16_t>(tail) != devTail);

    if (!(streamIn->IsSoftwareSqEnable())) {
        mdl->ModelRemoveStream(streamIn);
    }

    Context* const context = mdl->Context_();
    if (context->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        return context->Device_()->GetCtrlSQ().SendModelUnbindMsg(mdl, streamIn, force);
    }
    Stream* const defaultStream = context->GetCtrlSQStream();
    error = CheckTaskCanSend(defaultStream);
    ERROR_PROC_RETURN_MSG_INNER(error, mdl->ModelPushFrontStream(streamIn);
                                , "Failed to check stream, stream_id=%d, retCode=%#x, current unbind stream_id=%d.",
                                defaultStream->Id_(), static_cast<uint32_t>(error), streamIn->Id_());

    TaskInfo* maintainceTask = nullptr;
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = defaultStream;
    defaultStream->StreamLock();
    maintainceTask = defaultStream->AllocTask(nullptr, TS_TASK_TYPE_MODEL_MAINTAINCE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        maintainceTask == nullptr, error, defaultStream->StreamUnLock(); mdl->ModelPushFrontStream(streamIn);
        , "Failed to allocate task, stream_id=%d, retCode=%#x.", defaultStream->Id_(), static_cast<uint32_t>(error));
    pos = maintainceTask->id;
    dstStm = maintainceTask->stream;
    (void)DavidModelMaintainceTaskInit(maintainceTask, MMT_STREAM_DEL, mdl, streamIn, RT_MODEL_HEAD_STREAM, 0U);
    error = DavidSendTask(maintainceTask, dstStm);
    if ((!force) && (error != RT_ERROR_NONE)) {
        TaskUnInitProc(maintainceTask);
        TaskRollBack(dstStm, pos);
        defaultStream->StreamUnLock();
        mdl->ModelPushFrontStream(streamIn);
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Stream unbind failed, stream_id=%d, model_id=%u.", streamIn->Id_(), mdl->Id_());
        return error;
    }
    defaultStream->StreamUnLock();
    (void)defaultStream->Synchronize();
    streamIn->SetIsTsBind(false);
    return RT_ERROR_NONE;
}

static rtError_t MdlEndGraphForAicpuStream(
    Model* const mdl, Stream* const stm, const uint32_t flags, const uint32_t modelExecuteType)
{
    TaskInfo taskSubmit = {};
    TaskInfo* rtAddEndGraphTask = &taskSubmit;
    rtAddEndGraphTask->stream = stm;

    (void)AddEndGraphTaskInit(
        rtAddEndGraphTask, mdl->Id_(), modelExecuteType, RtPtrToValue(mdl->GetDevModelID()),
        RtPtrToValue(mdl->GetDevString(RT_DEV_STRING_ENDGRAPH)), static_cast<uint8_t>(flags));
    const rtError_t error = ProcAicpuTask(rtAddEndGraphTask);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtAddEndGraphTask);, "Failed to process aicpu task.");
    mdl->IncEndGraphNum();
    return RT_ERROR_NONE;
}

static rtError_t ModelAddEndGraphForAicpuModel(
    Model* const mdl, Stream* const stm, const uint32_t flags, const uint32_t modelExecuteType)
{
    if ((stm->Flags() & RT_STREAM_AICPU) != 0U) {
        return MdlEndGraphForAicpuStream(mdl, stm, flags, modelExecuteType);
    }
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    TaskInfo* rtAddEndGraphTask = nullptr;
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    rtAddEndGraphTask = stm->AllocTask(nullptr, TS_TASK_TYPE_MODEL_END_GRAPH, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtAddEndGraphTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, model_id=%u, stream_id=%d, retCode=%#x.", mdl->Id_(),
                                     stm->Id_(), static_cast<uint32_t>(error));
    pos = rtAddEndGraphTask->id;
    dstStm = rtAddEndGraphTask->stream;
    (void)AddEndGraphTaskInit(
        rtAddEndGraphTask, mdl->Id_(), modelExecuteType, RtPtrToValue(mdl->GetDevModelID()),
        RtPtrToValue(mdl->GetDevString(RT_DEV_STRING_ENDGRAPH)), static_cast<uint8_t>(flags));
    error = DavidSendTask(rtAddEndGraphTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtAddEndGraphTask); TaskRollBack(dstStm, pos);
                                stm->StreamUnLock();
                                , "Failed to submit AddEndGraphTask, retCode=%#x.", static_cast<uint32_t>(error));
    stm->StreamUnLock();
    mdl->IncEndGraphNum();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtAddEndGraphTask->taskSn);
    return RT_ERROR_NONE;
}

rtError_t ModelAddEndGraph(Model* const mdl, Stream* const stm, const uint32_t flags)
{
    rtError_t error = RT_ERROR_NONE;
    const uint32_t modelExecuteType = mdl->ModelExecuteType();
    const uint32_t endGraphNum = mdl->EndGraphNum_();
    if (endGraphNum >= 1U) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1017, "Adding an EndGraph flag to the stream bound to the model", "endGraphNum",
            RtFmtMsg("Model (model_id=%u) must have only one endgraph", mdl->Id_()));
        return RT_ERROR_MODEL_ENDGRAPH;
    }
    if ((modelExecuteType != EXECUTOR_AICPU)) {
        const bool isBindThisModel = ((stm->Model_() != nullptr) && (stm->Model_()->Id_() == mdl->Id_()));
        if ((!stm->IsModelStream()) || (!isBindThisModel)) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1017, "Adding an EndGraph flag to the stream bound to the model", "stm",
                RtFmtMsg("stream (stream_id=%d) is not bound to the model", stm->Id_()));
            return RT_ERROR_STREAM_INVALID;
        }

        Notify* notify = nullptr;
        error = mdl->Context_()->GetCaptureModelEndGraphNotify(mdl, stm, notify);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to get capture model endgraph notify, model_id=%u, stream_id=%d",
            mdl->Id_(), stm->Id_());
        COND_RETURN_ERROR(
            notify == nullptr, RT_ERROR_NOTIFY_NEW, "Endgraph notify id is null, model_id=%u, stream_id=%d", mdl->Id_(),
            stm->Id_());

        error = NtyRecord(notify, stm);
        ERROR_PROC_RETURN_MSG_INNER(error, (void)ReleaseNotify(mdl, notify);
                                    , "Notify record failed, retCode=%#x.", static_cast<uint32_t>(error));

        notify->SetEndGraphModel(mdl);
        mdl->SetEndGraphNotify(notify);
        RT_LOG(RT_LOG_INFO, "notify record ok. stream_id=%d", stm->Id_());
        return RT_ERROR_NONE;
    }
    error = ModelAddEndGraphForAicpuModel(mdl, stm, flags, modelExecuteType);
    return error;
}

static rtError_t BuildDwqePiInfoForStreams(
    Model* const mdl, std::vector<UbDwqePiInfo>& infos, std::vector<uint64_t>& wqePiAddrArrays)
{
    constexpr auto type = JettyType::JETTY_TYPE_H2D_DWQE;
    JettyManager* const jettyMgr = mdl->Context_()->Device_()->GetJettyManager();
    NULL_PTR_RETURN(jettyMgr, RT_ERROR_INVALID_VALUE);

    for (Stream* const stream : mdl->StreamList_()) {
        const int32_t streamId = stream->Id_();
        const auto* const ctx = jettyMgr->GetStreamJettyContext(streamId, type);
        if (ctx == nullptr) {
            continue;
        }

        const auto& records = ctx->taskWqeRecords;
        if (records.empty() || wqePiAddrArrays.size() + records.size() > MAX_DWQE_MEMCPY_TASK_NUM) {
            RT_LOG(
                RT_LOG_ERROR,
                "Invalid DWQE copy task count, model_id=%u, stream_id=%d, "
                "stream_task_count=%zu, total_task_count=%zu, max_task_count=%zu.",
                mdl->Id_(), streamId, records.size(), wqePiAddrArrays.size() + records.size(),
                MAX_DWQE_MEMCPY_TASK_NUM);
            return RT_ERROR_INVALID_VALUE;
        }

        UbDwqePiInfo info{};
        info.count = static_cast<uint64_t>(records.size());
        for (const auto& record : records) {
            const TaskInfo* const task = record.first;
            NULL_PTR_RETURN(task, RT_ERROR_INVALID_VALUE);

            void* const firstSqe = stream->GetDeviceSqeAddrByPos(task->pos);
            NULL_PTR_RETURN(firstSqe, RT_ERROR_INVALID_VALUE);
            wqePiAddrArrays.emplace_back(RtPtrToValue(firstSqe) + SQE_SIZE_UNIT);
        }

        // 目前DWQE模式限制一个jetty ctx只有一个jettyHandle
        const rtError_t error = jettyMgr->PrepareDwqePiAddr(ctx->jettyHandleList.front().second, info.currentPiAddr);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        infos.emplace_back(info);
    }

    COND_RETURN_ERROR(infos.empty(), RT_ERROR_INVALID_VALUE, "No DWQE jetty found, model_id=%u.", mdl->Id_());
    return RT_ERROR_NONE;
}

rtError_t PrepareDwqePiInfo(Model* const mdl)
{
    constexpr uint64_t bufferBytes = 4096U;
    std::vector<UbDwqePiInfo> infos;
    std::vector<uint64_t> wqePiAddrArrays;
    rtError_t error = BuildDwqePiInfoForStreams(mdl, infos, wqePiAddrArrays);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    Device* const dev = mdl->Context_()->Device_();
    Driver* const driver = dev->Driver_();
    std::vector<void*> piInfoDevices;
    piInfoDevices.reserve(infos.size());
    const auto& oldPiInfoDevices = mdl->GetDwqePiInfoDevice();
    const bool needAlloc = oldPiInfoDevices.empty();
    void* dwqePiInfoDevice = needAlloc ? nullptr : oldPiInfoDevices.front();

    if (needAlloc) {
        error = driver->DevMemAllocWithBackupFlag(
            &dwqePiInfoDevice, bufferBytes, RT_MEMORY_DDR, dev->Id_(), DevMemBackupType::SNAPSHOT_NO_BACKUP);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        NULL_PTR_RETURN(dwqePiInfoDevice, RT_ERROR_DRV_MEMORY);
    }

    ScopeGuard memGuard([driver, dev, dwqePiInfoDevice, needAlloc]() {
        if (needAlloc) {
            (void)driver->DevMemFree(dwqePiInfoDevice, dev->Id_());
        }
    });

    const size_t arrayOffset = infos.size() * sizeof(UbDwqePiInfo);
    const size_t arrayBytes = wqePiAddrArrays.size() * sizeof(uint64_t);
    uint8_t hostBuffer[MAX_DWQE_MEMCPY_TASK_NUM * (sizeof(UbDwqePiInfo) + sizeof(uint64_t))]{};

    size_t offset = arrayOffset;
    for (size_t i = 0U; i < infos.size(); ++i) {
        infos[i].wqePiAddrArray = RtValueToPtr<void*>(RtPtrToValue(dwqePiInfoDevice) + offset);
        piInfoDevices.emplace_back(RtValueToPtr<void*>(RtPtrToValue(dwqePiInfoDevice) + i * sizeof(UbDwqePiInfo)));
        offset += infos[i].count * sizeof(uint64_t);
    }

    errno_t copyRet = memcpy_s(hostBuffer, sizeof(hostBuffer), infos.data(), arrayOffset);
    COND_RETURN_ERROR(
        copyRet != EOK, RT_ERROR_SEC_HANDLE, "Failed to copy DWQE PI info, model_id=%u, retCode=%d.", mdl->Id_(),
        copyRet);

    copyRet = memcpy_s(hostBuffer + arrayOffset, sizeof(hostBuffer) - arrayOffset, wqePiAddrArrays.data(), arrayBytes);
    COND_RETURN_ERROR(
        copyRet != EOK, RT_ERROR_SEC_HANDLE, "Failed to copy WQE PI address array, model_id=%u, retCode=%d.",
        mdl->Id_(), copyRet);

    error = driver->MemCopySync(
        dwqePiInfoDevice, bufferBytes, hostBuffer, arrayOffset + arrayBytes, RT_MEMCPY_HOST_TO_DEVICE);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    mdl->SetDwqePiInfoDevice(std::move(piInfoDevices));
    memGuard.ReleaseGuard();
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
