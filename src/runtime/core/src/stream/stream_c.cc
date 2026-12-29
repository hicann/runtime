/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "stream_c.hpp"
#include "runtime_dump_task.h"
#include "memcpy_c.hpp"
#include "task_david.hpp"
#include "stream_factory.hpp"
#include "error_message_manage.hpp"
#include "enum_desc.hpp"
#include "cond_enum_desc.hpp"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "context_data_manage.h"
#include "profiler_c.hpp"
#include "api.hpp"
#include "notify_c.hpp"
#include "ctrl_sq.hpp"
#include "cmo_task.h"
#include "stream_task.h"
#include "runtime_dump_task.h"
#include "timeout_set_task.h"
#include "maintenance_task.h"
#include "common_task.h"
#include "stars_david.hpp"
#include "capture_adapt.hpp"

namespace cce {
namespace runtime {
constexpr uint8_t SDMA_QOS_LEVEL = 6U;
TIMESTAMP_EXTERN(rtKernelLaunch_KernelLookup);
TIMESTAMP_EXTERN(rtKernelLaunch_GetModule);
TIMESTAMP_EXTERN(rtKernelLaunch_SubmitTask);
TIMESTAMP_EXTERN(rtKernelLaunch_PutProgram);
TIMESTAMP_EXTERN(rtKernelLaunch_ALLKernelLookup);

rtError_t StreamLaunchKernelPrepare(
    const Stream* const stm, Kernel*& registeredKernel, Program*& prog, rtKernelAttrType& kernelAttrType, Module*& mdl,
    const void* const stubFunc, uint64_t& addr1, uint64_t& addr2, void* const progHandle, const uint64_t tilingKey)
{
    Runtime* const rt = Runtime::Instance();
    const rtError_t error = RT_ERROR_NONE;

    if (progHandle == nullptr) {
        TIMESTAMP_BEGIN(rtKernelLaunch_KernelLookup);
        registeredKernel = rt->kernelTable_.Lookup(stubFunc);
        RT_LOG(
            RT_LOG_DEBUG, "launch kernel, registeredKernel=%s",
            (registeredKernel != nullptr) ? registeredKernel->Name_().c_str() : "(none)");
        TIMESTAMP_END(rtKernelLaunch_KernelLookup);
    } else {
        TIMESTAMP_BEGIN(rtKernelLaunch_ALLKernelLookup);
        Program* const programHdl = (static_cast<Program*>(progHandle));
        registeredKernel = (tilingKey == DEFAULT_TILING_KEY) ? nullptr : programHdl->AllKernelLookup(tilingKey);
        RT_LOG(
            RT_LOG_DEBUG, "launch kernel handle, tilingKey=%" PRIu64 ", registeredKernel=%" PRIu64, tilingKey,
            (registeredKernel != nullptr) ? registeredKernel->TilingKey() : 0UL);
        TIMESTAMP_END(rtKernelLaunch_ALLKernelLookup);
    }

    if (tilingKey == DEFAULT_TILING_KEY) {
        prog = nullptr;
        kernelAttrType = RT_KERNEL_ATTR_TYPE_AICORE;
        addr1 = 0ULL;
        addr2 = 0ULL;
        return RT_ERROR_NONE;
    }

    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_TBE, (registeredKernel == nullptr), RT_ERROR_KERNEL_NULL,
        "Can not find kernel by function[0x%" PRIx64 "], tilingKey=%" PRIu64 ".", RtPtrToValue(stubFunc), tilingKey);

    TIMESTAMP_BEGIN(rtKernelLaunch_GetModule);
    prog = registeredKernel->Program_();
    NULL_PTR_RETURN_MSG(prog, RT_ERROR_PROGRAM_NULL);
    COND_RETURN_ERROR_MSG_INNER(
        (progHandle != nullptr) && (prog != RtPtrToPtr<Program*, void*>(progHandle)), RT_ERROR_PROGRAM_BASE,
        "Kernel prog does not belong to the launch prog.");

    kernelAttrType = registeredKernel->GetKernelAttrType();
    COND_RETURN_AND_MSG_OUTER(
        kernelAttrType == RT_KERNEL_ATTR_TYPE_AICPU, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006,
        "Preparing a kernel launch", KernelAttrTypeToString(kernelAttrType),
        "CCE AI CPU kernels are not supported by this operation");

    mdl = stm->Context_()->GetModule(prog);
    TIMESTAMP_END(rtKernelLaunch_GetModule);
    NULL_PTR_RETURN_MSG(mdl, RT_ERROR_MODULE_NEW);

    const Kernel* kernel = registeredKernel;
    (void)mdl->GetFunction(kernel, &addr1, &addr2);
    return error;
}

void StreamLaunchKernelRecycle(
    StarsArgLoaderResult& result, TaskInfo*& recycleTask, const Program* const prog, Stream* stm)
{
    DavidStream* davidStm = static_cast<DavidStream*>(stm);
    if (result.handle != nullptr) {
        if (davidStm->ArgManagePtr() != nullptr) {
            davidStm->ArgManagePtr()->RecycleDevLoader(result.handle);
        }
        result.handle = nullptr;
    }
    if (recycleTask != nullptr) {
        if (recycleTask->isUpdateSinkSqe == 0U) {
            davidStm->ArgReleaseSingleTask(recycleTask, false);
            // the launch args cache in recycleTask->updateInfo is not owned by ArgReleaseSingleTask, and
            // TaskRollBack only reaches TaskUnInitProc on software-SQ/auto-split streams; release here (idempotent)
            TaskUpdateInfoFree(recycleTask);
            recycleTask = nullptr;
        } else {
            recycleTask->isUpdateSinkSqe = 0U;
        }
    }

    Runtime::Instance()->PutProgram(prog);
}

void StreamLaunchKernelRecycleAicpu(
    StarsArgLoaderResult& result, TaskInfo*& recycleTask, const Program* const prog, Stream* stm)
{
    StreamLaunchKernelRecycle(result, recycleTask, prog, stm);
}

static void InitStarsCmoSqeForDavid(
    RtDavidStarsMemcpySqe* sdmaSqe, const Stream* const stm, const rtCmoOpCode_t cmoOpCode)
{
    sdmaSqe->opcode = static_cast<uint8_t>(cmoOpCode);
    sdmaSqe->sssv = 1U;
    sdmaSqe->dssv = 1U;
    sdmaSqe->sns = 1U;
    sdmaSqe->dns = 1U;
    sdmaSqe->sro = 0U;
    sdmaSqe->dro = 0U;
    sdmaSqe->stride = 0U;
    sdmaSqe->ie2 = 0U;
    sdmaSqe->compEn = 0U;
    sdmaSqe->sqeId = static_cast<uint16_t>(stm->GetSqId());
    sdmaSqe->mapamPartId = 0U;
    sdmaSqe->mpamns = 0U;
    sdmaSqe->pmg = 0U;
    sdmaSqe->qos = SDMA_QOS_LEVEL;
    sdmaSqe->srcStreamId = static_cast<uint16_t>(RT_SMMU_STREAM_ID_1FU);
    sdmaSqe->srcSubStreamId = static_cast<uint16_t>(stm->Device_()->GetSSID_());
}

rtError_t StreamCmoAddrTaskLaunch(
    void* const cmoAddrInfo, const uint64_t destMax, const rtCmoOpCode_t cmoOpCode, Stream* const stm,
    const uint32_t flag)
{
    UNUSED(destMax);
    UNUSED(flag);
    rtError_t error = RT_ERROR_NONE;
    const int32_t streamId = stm->Id_();
    Device* dev = stm->Device_();
    rtDavidCmoAddrInfo* const davidCmoAddrInfo = static_cast<rtDavidCmoAddrInfo*>(cmoAddrInfo);

    COND_RETURN_AND_MSG_OUTER(
        (stm->Model_() == nullptr), RT_ERROR_MODEL_NULL, ErrorCode::EE1017,
        "Using the memory descriptor to operate the cache memory on the device", "stream",
        "The stream must be bound to a model before the CMO address task is delivered");

    TaskInfo* cmoAddrTask = nullptr;
    error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream (stream_id=%d), retCode=%#x.", streamId, static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    std::function<void()> const errRecycle = [&cmoAddrTask, &stm, &pos, &dstStm]() {
        TaskUnInitProc(cmoAddrTask);
        TaskRollBack(dstStm, pos);
        stm->StreamUnLock();
    };
    stm->StreamLock();
    cmoAddrTask = stm->AllocTask(nullptr, TS_TASK_TYPE_CMO, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(cmoAddrTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                     static_cast<uint32_t>(error));
    ScopeGuard tskErrRecycle(errRecycle);
    pos = cmoAddrTask->id;
    dstStm = cmoAddrTask->stream;
    RtDavidStarsMemcpySqe sdmaCmoSqe = {};
    // fill in head args
    InitStarsCmoSqeForDavid(&sdmaCmoSqe, dstStm, cmoOpCode);
    RT_LOG(
        RT_LOG_DEBUG, "cmoAddrInfo=0x%llx, cmoOpCode=%s, device_id=%u, stream_id=%d.", RtPtrToValue(davidCmoAddrInfo),
        CmoOpCodeToString(cmoOpCode).c_str(), dev->Id_(), streamId);
    Driver* const devDrv = dev->Driver_();
    if (devDrv != nullptr) {
        constexpr uint64_t dstMax = 28ULL;
        const auto memCopySync = dev->GetCachedDevInfoProcFunc().memProcFunc.memCopySync;
        if (memCopySync != nullptr) {
            error = memCopySync(davidCmoAddrInfo, dstMax, &sdmaCmoSqe, dstMax, RT_MEMCPY_HOST_TO_DEVICE);
            COND_RETURN_AND_MSG_OUTER(
                error == RT_ERROR_CONTINUE_EXECUTE, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
                "Using the memory descriptor to operate the cache memory on the device", "cmoAddrInfo",
                "The specified address must be a device address");
        } else {
            error = devDrv->MemCopySync(davidCmoAddrInfo, dstMax, &sdmaCmoSqe, dstMax, RT_MEMCPY_HOST_TO_DEVICE);
        }
        ERROR_RETURN_MSG_INNER(
            error, "Failed to memory copy stream info, device_id=%u, size=%" PRIu64 ", retCode=%#x.", dev->Id_(),
            dstMax, static_cast<uint32_t>(error));

        if (devDrv->GetRunMode() == RT_RUN_MODE_ONLINE) {
            error = dev->Driver_()->DevMemFlushCache(RtPtrToValue(davidCmoAddrInfo), dstMax);
            ERROR_RETURN_MSG_INNER(
                error, "Failed to flush stream info, device_id=%u, retCode=%#x.", dev->Id_(),
                static_cast<uint32_t>(error));
        }
    }
    (void)CmoAddrTaskInit(cmoAddrTask, davidCmoAddrInfo, cmoOpCode);
    cmoAddrTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(cmoAddrTask, dstStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit CMO addr task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), cmoAddrTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    return error;
}

rtError_t StreamDatadumpInfoLoad(
    const void* const dumpInfo, const uint32_t length, const uint32_t flag, Stream* const dftStm)
{
    UNUSED(flag);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dftStm, RT_ERROR_STREAM_NULL, "Dump information loading");
    Device* device = dftStm->Device_();
    if (device->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        RtDataDumpLoadInfoParam param = {dumpInfo, length, 0U};
        return device->GetCtrlSQ().SendDataDumpLoadInfoMsg(RtCtrlMsgType::RT_CTRL_MSG_DATADUMP_INFOLOAD, param);
    }

    rtError_t error = RT_ERROR_NONE;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dftStm, RT_ERROR_STREAM_NULL, "Dump information loading");
    const int32_t streamId = dftStm->Id_();

    TaskInfo* rtDumpLoadInfoTask = nullptr;
    error = CheckTaskCanSend(dftStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = dftStm;
    dftStm->StreamLock();
    rtDumpLoadInfoTask = dftStm->AllocTask(nullptr, TS_TASK_TYPE_DATADUMP_LOADINFO, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtDumpLoadInfoTask == nullptr, error, dftStm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtDumpLoadInfoTask->id;
    dstStm = rtDumpLoadInfoTask->stream;
    (void)DataDumpLoadInfoTaskInit(rtDumpLoadInfoTask, dumpInfo, length, 0U);
    error = DavidSendTask(rtDumpLoadInfoTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(
        error, TaskUnInitProc(rtDumpLoadInfoTask); TaskRollBack(dstStm, pos); dftStm->StreamUnLock();
        , "Failed to submit DataDumpLoadInfo task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    dftStm->StreamUnLock();
    error = dftStm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002, "Data dump information loading failed.");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize DataDumpLoadInfoTask, retCode=%#x.", static_cast<uint32_t>(error));
    return error;
}

rtError_t StreamDebugRegister(
    Stream* const debugStream, const uint32_t flag, const void* const addr, uint32_t* const streamId,
    uint32_t* const taskId, Stream* const defaultStm)
{
    UNUSED(defaultStm);
    rtError_t error = RT_ERROR_NONE;
    const int32_t stmId = debugStream->Id_();
    *streamId = static_cast<uint32_t>(stmId);

    COND_RETURN_WARN(
        debugStream->IsDebugRegister(), RT_ERROR_DEBUG_REGISTER_FAILED, "Failed to debug register stream repeatedly.");
    RT_LOG(
        RT_LOG_INFO, "Debug register send task stream_id=%d, debug stream_id=%d.", debugStream->Id_(),
        debugStream->Id_());

    TaskInfo* rtDbgRegStreamTask = nullptr;
    error = CheckTaskCanSend(debugStream);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stmId, static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = debugStream;
    debugStream->StreamLock();
    rtDbgRegStreamTask = debugStream->AllocTask(nullptr, TS_TASK_TYPE_DEBUG_REGISTER_FOR_STREAM, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtDbgRegStreamTask == nullptr, error, debugStream->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stmId,
                                     static_cast<uint32_t>(error));
    pos = rtDbgRegStreamTask->id;
    dstStm = rtDbgRegStreamTask->stream;

    error = DebugRegisterForStreamTaskInit(rtDbgRegStreamTask, static_cast<uint32_t>(stmId), addr, flag);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, RT_ERROR_DEBUG_REGISTER_FAILED, TaskUnInitProc(rtDbgRegStreamTask);
        TaskRollBack(dstStm, pos); debugStream->StreamUnLock();
        , "Failed to initialize task, stream_id=%d, retCode=%#x.", stmId, static_cast<uint32_t>(error));
    rtDbgRegStreamTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtDbgRegStreamTask, dstStm);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, RT_ERROR_DEBUG_REGISTER_FAILED, TaskUnInitProc(rtDbgRegStreamTask);
        TaskRollBack(dstStm, pos); debugStream->StreamUnLock();
        , "Failed to submit StreamDebugRegister task, stream_id=%d, retCode=%#x.", stmId, static_cast<uint32_t>(error));
    debugStream->StreamUnLock();
    debugStream->SetDebugRegister(true);
    *taskId = rtDbgRegStreamTask->taskSn;
    return error;
}

rtError_t StreamDebugUnRegister(Stream* const debugStream, Stream* const defaultStm)
{
    UNUSED(defaultStm);
    rtError_t error = RT_ERROR_NONE;
    COND_RETURN_WARN(
        !debugStream->IsDebugRegister(), RT_ERROR_DEBUG_UNREGISTER_FAILED,
        "Failed to debug unregister stream. The stream is not debug registered.");

    TaskInfo* rtDbgUnregStreamTask = nullptr;
    const int32_t streamId = debugStream->Id_();
    error = CheckTaskCanSend(debugStream);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = debugStream;
    debugStream->StreamLock();
    rtDbgUnregStreamTask = debugStream->AllocTask(nullptr, TS_TASK_TYPE_DEBUG_UNREGISTER_FOR_STREAM, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtDbgUnregStreamTask == nullptr, error, debugStream->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtDbgUnregStreamTask->id;
    dstStm = rtDbgUnregStreamTask->stream;
    (void)DebugUnRegisterForStreamTaskInit(rtDbgUnregStreamTask, streamId);
    rtDbgUnregStreamTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtDbgUnregStreamTask, dstStm);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, RT_ERROR_DEBUG_REGISTER_FAILED, TaskUnInitProc(rtDbgUnregStreamTask);
        TaskRollBack(dstStm, pos); debugStream->StreamUnLock();
        , "Failed to submit StreamDebugUnRegister task, stream_id=%d, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    debugStream->StreamUnLock();
    debugStream->SetDebugRegister(false);
    return error;
}

static bool IsTaskSendUserErrorReported(const Stream* const stm, const rtError_t error)
{
    // RT_ERROR_STREAM_INVALID also has a WARN-only path without RT_STREAM_CP_PROCESS_USE.
    return (error == RT_ERROR_INVALID_VALUE && !stm->IsSoftwareSqEnable() && stm->GetBindFlag() &&
            stm->Model_() != nullptr && stm->isModelComplete) ||
           (error == RT_ERROR_STREAM_ABORT_SEND_TASK_FAIL) ||
           (error == RT_ERROR_STREAM_INVALID && (stm->Flags() & RT_STREAM_CP_PROCESS_USE) != 0U);
}

rtError_t StreamNpuGetFloatStatus(
    void* const outputAddrPtr, const uint64_t outputSize, const uint32_t checkMode, Stream* const stm, bool isDebug)
{
    const int32_t streamId = stm->Id_();
    TaskInfo* rtNpuGetFloatStatusTask = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    COND_RETURN_ERROR(
        IsTaskSendUserErrorReported(stm, error), error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    rtNpuGetFloatStatusTask = stm->AllocTask(nullptr, TS_TASK_TYPE_NPU_GET_FLOAT_STATUS, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtNpuGetFloatStatusTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtNpuGetFloatStatusTask->id;
    dstStm = rtNpuGetFloatStatusTask->stream;
    (void)NpuGetFloatStaTaskInit(rtNpuGetFloatStatusTask, outputAddrPtr, outputSize, checkMode, isDebug);
    rtNpuGetFloatStatusTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtNpuGetFloatStatusTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtNpuGetFloatStatusTask); TaskRollBack(dstStm, pos);
                                stm->StreamUnLock();
                                , "Failed to submit NpuGetFloatStatus task, stream_id=%d, retCode=%#x.", streamId,
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtNpuGetFloatStatusTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t StreamNpuClearFloatStatus(const uint32_t checkMode, Stream* const stm, bool isDebug)
{
    const int32_t streamId = stm->Id_();
    RT_LOG(RT_LOG_INFO, "Begin to create NpuClearFloatStatus task.");

    TaskInfo* rtNpuClearFloatStatusTask = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    COND_RETURN_ERROR(
        IsTaskSendUserErrorReported(stm, error), error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId,
        static_cast<uint32_t>(error));
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    rtNpuClearFloatStatusTask = stm->AllocTask(nullptr, TS_TASK_TYPE_NPU_CLEAR_FLOAT_STATUS, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtNpuClearFloatStatusTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtNpuClearFloatStatusTask->id;
    dstStm = rtNpuClearFloatStatusTask->stream;
    (void)NpuClrFloatStaTaskInit(rtNpuClearFloatStatusTask, checkMode, isDebug);
    rtNpuClearFloatStatusTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtNpuClearFloatStatusTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtNpuClearFloatStatusTask); TaskRollBack(dstStm, pos);
                                stm->StreamUnLock();
                                , "Failed to submit NpuClearFloatStatus task, stream_id=%d, retCode=%#x.", streamId,
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtNpuClearFloatStatusTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return error;
}

rtError_t StreamGetSatStatus(const uint64_t outputSize, Stream* const curStm)
{
    rtError_t error = RT_ERROR_NONE;
    Device* dev = curStm->Device_();
    uint64_t realSize = 0U;
    void* hostPtr = nullptr;
    std::shared_ptr<void> hostPtrGuard;
    // H2D copy
    hostPtr = AlignedMalloc(Context::MEM_ALIGN_SIZE, sizeof(uint64_t));
    if (hostPtr == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(uint64_t), "malloc");
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    hostPtrGuard.reset(hostPtr, &AlignedFree);
    const errno_t ret = memset_s(hostPtr, sizeof(uint64_t), 0, sizeof(uint64_t));
    COND_PROC_RETURN_ERROR_MSG_INNER(
        ret != EOK, RT_ERROR_SEC_HANDLE, hostPtr = nullptr;
        , "Failed to call memset_s to set hostPtr, dest=%p, dest_max=%zu, c=0, count=%zu, retCode=%d.", hostPtr,
        sizeof(uint64_t), sizeof(uint64_t), ret);
    *(static_cast<uint64_t*>(hostPtr)) = RtPtrToValue(curStm->Context_()->CtxGetOverflowAddr());

    if (curStm->GetMemContainOverflowAddr() == nullptr) {
        void* memAddr = nullptr;
        error = dev->Driver_()->DevMemAllocWithBackupFlag(
            &memAddr, sizeof(uint64_t), RT_MEMORY_DEFAULT, dev->Id_(), DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "memAddr DevMemAlloc failed, retCode=%#x.", static_cast<uint32_t>(error));
        curStm->SetMemContainOverflowAddr(memAddr);
    }

    error = MemcopyAsync(
        curStm->GetMemContainOverflowAddr(), sizeof(uint64_t), hostPtr, sizeof(uint64_t), RT_MEMCPY_HOST_TO_DEVICE_EX,
        curStm, &realSize, hostPtrGuard);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "MemcpyAsync failed, retCode=%#x.", static_cast<uint32_t>(error));

    error = StreamNpuGetFloatStatus(curStm->GetMemContainOverflowAddr(), outputSize, 0U, curStm);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "NpuGetFloatStatus failed, retCode=%#x.", static_cast<uint32_t>(error));

    return error;
}

rtError_t SyncGetDeviceMsg(
    Device* const dev, const void* const devMemAddr, const uint32_t devMemSize, const rtGetDevMsgType_t getDevMsgType)
{
    // new a stream for get exception info
    std::unique_ptr<Stream, void (*)(Stream*)> stm(
        StreamFactory::CreateStream(dev, 0U), [](Stream* ptr) { ptr->Destructor(); });
    if (stm == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(Stream), "new");
        return RT_ERROR_STREAM_NEW;
    }
    rtError_t error = stm->Setup();
    ERROR_RETURN_MSG_INNER(error, "Failed to set up stream, retCode=%#x.", static_cast<uint32_t>(error));
    TaskInfo* tsk = nullptr;
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm.get();
    const std::function<void()> streamTearDownFunc = [&stm, &tsk, &pos, &dstStm]() {
        TaskUnInitProc(tsk);
        TaskRollBack(dstStm, pos);
        stm->StreamUnLock();
    };
    error = CheckTaskCanSend(stm.get());
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    stm->StreamLock();
    tsk = stm->AllocTask(nullptr, TS_TASK_TYPE_GET_DEVICE_MSG, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(tsk == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = tsk->id;
    dstStm = tsk->stream;
    ScopeGuard devErrMsgStreamRelease(streamTearDownFunc);
    // init RT_GET_DEV_ERROR_MSG task
    error = GetDevMsgTaskInit(tsk, devMemAddr, devMemSize, getDevMsgType);
    ERROR_RETURN(error, "Failed to init task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    error = DavidSendTask(tsk, dstStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    devErrMsgStreamRelease.ReleaseGuard();
    stm->StreamUnLock();
    // stream synchronize
    error = stm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002, "Retrieving device message failed.");
    ERROR_RETURN_MSG_INNER(error, "Failed to synchronize stream, retCode=%#x.", static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t StreamSetOverflowSwitch(Stream* const stm, const uint32_t flags, Stream* const defaultStm)
{
    UNUSED(defaultStm);
    TaskInfo* tsk = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    tsk = stm->AllocTask(nullptr, TS_TASK_TYPE_SET_OVERFLOW_SWITCH, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(tsk == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = tsk->id;
    dstStm = tsk->stream;
    (void)OverflowSwitchSetTaskInit(tsk, dstStm, flags);
    tsk->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(tsk, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(tsk); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit OverflowSwitchSet task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    stm->SetOverflowSwitch(flags != 0U);
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), tsk->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    return error;
}

rtError_t SetTagOnStream(Stream* const stm, const uint32_t geOpTag)
{
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    Device* device = stm->Device_();
    if (device->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        uint32_t taskSn = 0;
        RtSetStreamTagParam param = {stm, geOpTag};
        // SubmitTaskPostProc 改成stm Synchronize
        error = device->GetCtrlSQ().SendSetStreamTagMsg(RtCtrlMsgType::RT_CTRL_MSG_SET_STREAM_TAG, param, &taskSn);
        ERROR_RETURN_MSG_INNER(error, "Failed to SendSetStreamTagMsg, retCode=%#x.", error);
        stm->SetStreamTag(geOpTag);
        SET_THREAD_TASKID_AND_STREAMID(stm->Context_()->GetCtrlSQStream()->Id_(), taskSn);
        return error;
    }
    TaskInfo* tsk = nullptr;
    uint32_t pos = 0xFFFFU;
    Stream* defaultStm = stm->Context_()->DefaultStream_();
    Stream* dstStm = defaultStm;
    defaultStm->StreamLock();
    tsk = defaultStm->AllocTask(nullptr, TS_TASK_TYPE_SET_STREAM_GE_OP_TAG, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(tsk == nullptr, error, defaultStm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", defaultStm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = tsk->id;
    dstStm = tsk->stream;
    (void)StreamTagSetTaskInit(tsk, stm, geOpTag);
    tsk->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(tsk, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(tsk); TaskRollBack(dstStm, pos); defaultStm->StreamUnLock();
                                , "Failed to submit StreamTagSet task, stream_id=%d, retCode=%#x.", defaultStm->Id_(),
                                static_cast<uint32_t>(error));
    defaultStm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), tsk->taskSn);
    stm->SetStreamTag(geOpTag);
    error = SubmitTaskPostProc(dstStm, pos, tsk->isNeedStreamSync);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", defaultStm->Id_(), static_cast<uint32_t>(error));
    return error;
}

rtError_t StreamUbDbSend(const rtUbDbInfo_t* const dbInfo, Stream* const stm, const uint16_t source)
{
    rtError_t error = RT_ERROR_NONE;
    const int32_t streamId = stm->Id_();
    TaskInfo* rtUbSendTask = nullptr;
    error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    const uint32_t dieNum = stm->Device_()->GetDevProperties().ioDieNum;
    if (dieNum != 0U) {
        for (uint8_t i = 0; i < dbInfo->dbNum; i++) {
            uint32_t dieId = static_cast<uint32_t>(dbInfo->info[i].dieId);
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
                (dieId >= dieNum), RT_ERROR_INVALID_VALUE, "Delivering a UB doorbell task", dieId,
                "[0, " + std::to_string(dieNum) + ")");
        }
    }

    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    rtUbSendTask = stm->AllocTask(nullptr, TS_TASK_TYPE_UB_DB_SEND, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtUbSendTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtUbSendTask->id;
    dstStm = rtUbSendTask->stream;
    (void)UbDbSendTaskInit(rtUbSendTask, dbInfo, source);
    rtUbSendTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtUbSendTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtUbSendTask); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit UB doorbell task, stream_id=%d, retCode=%#x.", streamId,
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtUbSendTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return error;
}

rtError_t StreamUbDirectSend(rtUbWqeInfo_t* const wqeInfo, Stream* const stm)
{
    rtError_t error = RT_ERROR_NONE;
    const int32_t streamId = stm->Id_();
    TaskInfo* rtDirectSendTask = nullptr;
    const uint32_t sqeNum = (wqeInfo->wqeSize == 1U) ? 3U : 2U;
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    const uint32_t dieNum = stm->Device_()->GetDevProperties().ioDieNum;
    if (dieNum != 0U) {
        const uint32_t dieId = static_cast<uint32_t>(wqeInfo->dieId);
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            (dieId >= dieNum), RT_ERROR_INVALID_VALUE, "Delivering a UB Direct task", dieId, "wqeInfo->dieId",
            "[0, " + std::to_string(dieNum) + ")");
    }

    stm->StreamLock();
    rtDirectSendTask = stm->AllocTask(nullptr, TS_TASK_TYPE_DIRECT_SEND, error, sqeNum);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtDirectSendTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtDirectSendTask->id;
    dstStm = rtDirectSendTask->stream;
    UbDirectSendTaskInit(rtDirectSendTask, wqeInfo);
    rtDirectSendTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtDirectSendTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtDirectSendTask); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit UB direct send task, stream_id=%d, retCode=%#x.", streamId,
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtDirectSendTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return error;
}

rtError_t StreamNopTask(Stream* const stm, const TaskOwner owner)
{
    TaskInfo* rtNopTask = nullptr;
    uint32_t pos = 0xFFFFU;
    const int32_t streamId = stm->Id_();
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    Stream* dstStm = stm;
    stm->StreamLock();
    rtNopTask = stm->AllocTask(nullptr, TS_TASK_TYPE_NOP, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtNopTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtNopTask->id;
    dstStm = rtNopTask->stream;
    (void)NopTaskInit(rtNopTask);
    rtNopTask->taskOwner = static_cast<uint8_t>(owner);
    rtNopTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtNopTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(rtNopTask); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit NOP task, stream_id=%d, retCode=%#x.", streamId,
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtNopTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t StreamAicpuInfoLoad(
    Stream* const dftStm, const void* const aicpuInfo, const uint32_t length, Device* const device)
{
    UNUSED(device);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dftStm, RT_ERROR_STREAM_NULL, "Loading AI CPU information to the device");
    Device* const streamDevice = dftStm->Device_();
    if (streamDevice->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ)) {
        RtAicpuInfoLoadParam param = {aicpuInfo, length};
        return streamDevice->GetCtrlSQ().SendAicpuInfoLoadMsg(RtCtrlMsgType::RT_CTRL_MSG_AICPU_INFOLOAD, param);
    }

    TaskInfo* rtAicpuLoadInfoTask = nullptr;
    const int32_t streamId = dftStm->Id_();
    rtError_t error = CheckTaskCanSend(dftStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = dftStm;
    dftStm->StreamLock();
    rtAicpuLoadInfoTask = dftStm->AllocTask(nullptr, TS_TASK_TYPE_AICPU_INFO_LOAD, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtAicpuLoadInfoTask == nullptr, error, dftStm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtAicpuLoadInfoTask->id;
    dstStm = rtAicpuLoadInfoTask->stream;
    (void)AicpuInfoLoadTaskInit(rtAicpuLoadInfoTask, aicpuInfo, length);
    error = DavidSendTask(rtAicpuLoadInfoTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(
        error, TaskUnInitProc(rtAicpuLoadInfoTask); TaskRollBack(dstStm, pos); dftStm->StreamUnLock();
        , "Failed to submit AicpuInfoLoad task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    dftStm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtAicpuLoadInfoTask->taskSn);
    error = dftStm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002,
        "Loading AI CPU information to the device failed.");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize AicpuInfoLoadTask, retCode=%#x.", static_cast<uint32_t>(error));
    return error;
}

rtError_t UpdateTimeoutConfigTaskSubmitDavid(Stream* const stm, const RtTimeoutConfig& timeoutConfig)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_STREAM_NULL, "Delivering a task for updating the timeout interval");
    TaskInfo* timeoutSetTask = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    timeoutSetTask = stm->AllocTask(nullptr, TS_TASK_TYPE_TASK_TIMEOUT_SET, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(timeoutSetTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = timeoutSetTask->id;
    dstStm = timeoutSetTask->stream;
    TimeoutSetTaskInitV1(timeoutSetTask);
    if (timeoutConfig.isCfgOpWaitTaskTimeout) {
        TimeoutSetTaskUpdate(timeoutSetTask, RT_TIMEOUT_TYPE_OP_WAIT, timeoutConfig.opWaitTaskTimeout);
    }

    if (timeoutConfig.isCfgOpExcTaskTimeout) {
        TimeoutSetTaskUpdate(
            timeoutSetTask, RT_TIMEOUT_TYPE_OP_EXECUTE, timeoutConfig.opExcTaskTimeout / RT_TIMEOUT_S_TO_US);
    }
    error = DavidSendTask(timeoutSetTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(timeoutSetTask); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    error = stm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002,
        "Delivering a task for updating the timeout interval failed.");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    return error;
}

rtError_t SetTimeoutConfigTaskSubmitDavid(Stream* const stm, const rtTaskTimeoutType_t type, const uint32_t timeout)
{
    TaskInfo* timeoutSetTask = nullptr;

    rtError_t error = CheckTaskCanSend(stm);
    COND_RETURN_ERROR(
        IsTaskSendUserErrorReported(stm, error), error, "Failed to check stream, stream_id=%d, retCode=%#x.",
        stm->Id_(), static_cast<uint32_t>(error));
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    timeoutSetTask = stm->AllocTask(nullptr, TS_TASK_TYPE_TASK_TIMEOUT_SET, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(timeoutSetTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = timeoutSetTask->id;
    dstStm = timeoutSetTask->stream;
    (void)TimeoutSetTaskInit(timeoutSetTask, type, timeout);
    error = DavidSendTask(timeoutSetTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(timeoutSetTask); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                static_cast<uint32_t>(error));
    stm->StreamUnLock();
    error = stm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002,
        RtFmtMsg(
            "Timed out while waiting for the task that configures the operator timeout, stream_id=%d, "
            "device_id=%u, retCode=%#x.",
            stm->Id_(), stm->Device_()->Id_(), static_cast<uint32_t>(error)));
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    return error;
}

static rtError_t GetNotifyInfoForCallbackLaunchWithBlock(const Stream* const stm, int32_t& notifyId, Notify*& notify)
{
    rtError_t ret = RT_ERROR_NONE;
    Notify* curNotify = nullptr;
    ret = Runtime::Instance()->GetNotifyByStreamId(stm->Device_()->Id_(), stm->AllocTaskStreamId(), &curNotify);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "Call GetNotifyByStreamId failed for block callback, ret=%#x.", ret);
    NULL_PTR_RETURN_MSG(curNotify, RT_ERROR_NOTIFY_NULL);
    // 隐藏hostcallback任务隐式notify
    curNotify->SetNotifyOwner(TaskOwner::RT_TASK_INNER);
    notifyId = static_cast<int32_t>(curNotify->GetNotifyId());
    notify = curNotify;
    return RT_ERROR_NONE;
}

static rtError_t ProcCaptureStmSubscribeInfo(const Stream* const stm, const bool isBlock, const uint64_t threadId)
{
    Stream* captureStm = stm->GetCaptureStream();
    Runtime* const rtInstance = Runtime::Instance();
    Api* const apiObj = rtInstance->ApiImpl_();
    Device* const dev = stm->Device_();
    rtError_t ret = RT_ERROR_NONE;
    // prepare capture stream SubscribeReport
    if (stm->IsCapturing() && (captureStm != nullptr)) {
        if (captureStm->GetSubscribeFlag() == StreamSubscribeFlag::SUBSCRIBE_NONE) {
            Notify* curNotify = nullptr;
            if (isBlock) {
                ret = apiObj->NotifyCreate(static_cast<int32_t>(dev->Id_()), &curNotify);
                COND_RETURN_ERROR(
                    ret != RT_ERROR_NONE, ret,
                    "Create callback notify failed, drv devId=%u, original stream_id=%d, capture stream_id=%d, "
                    "retCode=%#x.",
                    dev->Id_(), stm->Id_(), captureStm->Id_(), ret);
            }
            if (threadId != MAX_UINT64_NUM) {
                ret = rtInstance->SubscribeCallback(threadId, captureStm, curNotify);
            } else {
                uint64_t threadIdValue = 0UL;
                ret = rtInstance->GetThreadIdByStreamId(dev->Id_(), stm->Id_(), &threadIdValue);
                COND_RETURN_ERROR(
                    ret != RT_ERROR_NONE, ret,
                    "Get threadId by streamId failed, drv devId=%u, original stream_id=%d, "
                    "capture stream_id=%d, retCode=%#x.",
                    dev->Id_(), stm->Id_(), captureStm->Id_(), ret);
                ret = rtInstance->SubscribeReport(threadIdValue, captureStm, static_cast<void*>(curNotify));
            }
            if (ret != RT_ERROR_NONE) {
                if (curNotify != nullptr) {
                    (void)apiObj->NotifyDestroy(curNotify);
                }
                return ret;
            }
        }
    }
    return RT_ERROR_NONE;
}

static rtError_t EnsureCallbackSubscribed(Stream* const stm, const uint64_t threadId)
{
    Runtime* const rtInstance = Runtime::Instance();
    if (!rtInstance->JudgeNeedSubscribe(threadId, stm, stm->Device_()->Id_())) {
        return RT_ERROR_NONE;
    }

    Notify* curNotify = nullptr;
    rtError_t ret = rtInstance->ApiImpl_()->NotifyCreate(
        static_cast<int32_t>(stm->Device_()->Id_()), &curNotify, RT_NOTIFY_DEFAULT);
    ERROR_RETURN(ret, "Call NotifyCreate failed for callback, ret=%#x.", ret);
    ret = rtInstance->SubscribeCallback(threadId, stm, static_cast<void*>(curNotify));
    if (ret != RT_ERROR_NONE) {
        (void)rtInstance->ApiImpl_()->NotifyDestroy(curNotify);
        if (ret == RT_ERROR_SUBSCRIBE_STREAM) {
            uint64_t subscribedThreadId = 0U;
            return rtInstance->GetThreadIdByStreamId(stm->Device_()->Id_(), stm->Id_(), &subscribedThreadId);
        }
    }
    return ret;
}

static rtError_t CallbackLaunchForDavid(
    const rtCallback_t callBackFunc, void* const fnData, Stream* const stm, const bool isBlock, Notify*& notify,
    const uint64_t threadId, TaskInfo** callbackTask = nullptr)
{
    const int32_t streamId = stm->Id_();
    TaskInfo* rtCbLaunchTask = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    std::function<void()> const errRecycle = [&rtCbLaunchTask, &stm, &pos, &dstStm]() {
        TaskUnInitProc(rtCbLaunchTask);
        TaskRollBack(dstStm, pos);
        stm->StreamUnLock();
    };
    int32_t notifyId = -1;
    stm->StreamLock();
    rtCbLaunchTask = stm->AllocTask(nullptr, TS_TASK_TYPE_HOSTFUNC_CALLBACK, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(rtCbLaunchTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = rtCbLaunchTask->id;
    dstStm = rtCbLaunchTask->stream;
    ScopeGuard tskErrRecycle(errRecycle);
    error = ProcCaptureStmSubscribeInfo(stm, isBlock, threadId);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to proc capture stream subscribe info, stream_id=%d, capture stream_id=%d, error=%#x.", streamId,
        dstStm->Id_(), static_cast<uint32_t>(error));
    const bool needTaskStreamSubscribe =
        (threadId != MAX_UINT64_NUM) && !stm->IsCapturing() && (dstStm != stm) && (isBlock || stm->IsAutoSplitSq());
    if (needTaskStreamSubscribe) {
        // auto-split 下任务可能落在 slave 流，按实际承载任务的 dstStm 订阅，保证 SQE 中 Cq/Group/StreamId 能查到。
        error = EnsureCallbackSubscribed(dstStm, threadId);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to subscribe callback for task stream, stream_id=%d, task_stream_id=%d, error=%#x.",
            streamId, dstStm->Id_(), static_cast<uint32_t>(error));
    }
    if (isBlock) {
        Stream* const notifyStm = needTaskStreamSubscribe ? dstStm : stm;
        error = GetNotifyInfoForCallbackLaunchWithBlock(notifyStm, notifyId, notify);
        ERROR_RETURN_MSG_INNER(
            error, "Failed to get notify info, stream_id=%d may have capture stream_id=%d, error=%#x.", streamId,
            dstStm->Id_(), static_cast<uint32_t>(error));
    }

    (void)CallbackLaunchTaskInit(rtCbLaunchTask, callBackFunc, fnData, isBlock, notifyId);
    rtCbLaunchTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(rtCbLaunchTask, dstStm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit callback task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    if (callbackTask != nullptr) {
        *callbackTask = stm->IsCapturing() ? rtCbLaunchTask : nullptr;
    }
    tskErrRecycle.ReleaseGuard();
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), rtCbLaunchTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t CallbackLaunchForDavidNoBlock(
    const rtCallback_t callBackFunc, void* const fnData, Stream* const stm, const uint64_t threadId)
{
    Notify* curNotify = nullptr;
    return CallbackLaunchForDavid(callBackFunc, fnData, stm, false, curNotify, threadId);
}

rtError_t CallbackLaunchForDavidWithBlock(
    const rtCallback_t callBackFunc, void* const fnData, Stream* const stm, const uint64_t threadId)
{
    rtError_t ret = RT_ERROR_NONE;
    Notify* curNotify = nullptr;
    TaskInfo* callbackTask = nullptr;
    ret = CallbackLaunchForDavid(callBackFunc, fnData, stm, true, curNotify, threadId, &callbackTask);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "Call CallbackLaunch failed for block callback, ret=%#x.", ret);
    TaskInfo* waitTask = nullptr;
    ret = NtyWait(curNotify, stm, 0U, &waitTask);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "Call NotifyWait failed for block callback, ret=%#x.", ret);
    ret = AttachCapturedCallbackTask(callbackTask, waitTask);
    ERROR_RETURN(ret, "Associate callback notify wait task failed.");
    return ret;
}

rtError_t StreamWriteValue(rtWriteValueInfo_t* const info, Stream* const stm)
{
    const int32_t streamId = stm->Id_();
    TaskInfo* writeValTask = nullptr;
    uint32_t pos = 0xFFFFU;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        info->value, RT_ERROR_INVALID_VALUE, "Writing data to the specified memory");
    Stream* dstStm = stm;
    stm->StreamLock();
    writeValTask = stm->AllocTask(nullptr, TS_TASK_TYPE_WRITE_VALUE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(writeValTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = writeValTask->id;
    dstStm = writeValTask->stream;
    const WriteValueSize awsize = WriteValueSize(static_cast<uint8_t>(info->size) - 1U);
    (void)WriteValueTaskInit(writeValTask, info->addr, awsize, info->value, TASK_WR_CQE_DEFAULT);
    writeValTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(writeValTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(writeValTask); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit WriteValue task, retCode=%#x.", static_cast<uint32_t>(error));
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), writeValTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t StreamWriteValuePtr(
    const rtWriteValueInfo_t* const writeValueInfo, Stream* const stm, void* const pointedAddr)
{
    if ((static_cast<uint32_t>(writeValueInfo->size) >= WRITE_VALUE_SIZE_TYPE_BUFF) ||
        (writeValueInfo->size == WRITE_VALUE_SIZE_TYPE_INVALID)) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Writing data to the specified memory", WriteValueSizeTypeToString(writeValueInfo->size),
            "writeValueInfo->size", "[1, " + std::to_string(WRITE_VALUE_SIZE_TYPE_BUFF) + ")");
        return RT_ERROR_INVALID_VALUE;
    }
    constexpr uint64_t temp = 0ULL;
    const uint64_t size = static_cast<uint64_t>(writeValueInfo->size);
    if (((~((~temp) << (size - 1U))) & writeValueInfo->addr) != 0U) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1017, "Writing data to the specified memory", "addr", "address is not aligned by awsize");
        return RT_ERROR_INVALID_VALUE;
    }
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        writeValueInfo->value, RT_ERROR_INVALID_VALUE, "Writing data to the specified memory");

    rtError_t error = RT_ERROR_NONE;
    const int32_t streamId = stm->Id_();
    const uint32_t cpySize = 64U; // sqe's size
    TaskInfo* writeValPtrTask = nullptr;
    uint32_t pos = 0xFFFFU;
    RtDavidStarsWriteValueSqe writeValueSqe = {};
    InitWriteValueSqe(&writeValueSqe, writeValueInfo);
    RT_LOG(
        RT_LOG_INFO, "pointed write value sqe's addr=0x%lx, addr=0x%" PRIx64 ".", RtPtrToValue(pointedAddr),
        writeValueInfo->addr);

    Device* dev = stm->Device_();
    error = dev->Driver_()->MemCopySync(pointedAddr, cpySize, &writeValueSqe, cpySize, RT_MEMCPY_HOST_TO_DEVICE);
    ERROR_RETURN_MSG_INNER(
        error,
        "Failed to memory copy info, device_id=%u, size=%u, "
        "retCode=%#x.",
        dev->Id_(), cpySize, static_cast<uint32_t>(error));
    error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    Stream* dstStm = stm;
    stm->StreamLock();
    writeValPtrTask = stm->AllocTask(nullptr, TS_TASK_TYPE_WRITE_VALUE, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(writeValPtrTask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", streamId,
                                     static_cast<uint32_t>(error));
    pos = writeValPtrTask->id;
    dstStm = writeValPtrTask->stream;
    (void)WriteValuePtrTaskInit(writeValPtrTask, nullptr, pointedAddr, TASK_WR_CQE_DEFAULT);
    writeValPtrTask->stmArgPos = static_cast<DavidStream*>(dstStm)->GetArgPos();
    error = DavidSendTask(writeValPtrTask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(writeValPtrTask); TaskRollBack(dstStm, pos); stm->StreamUnLock();
                                , "Failed to submit WriteValuePtr task, retCode=%#x.", static_cast<uint32_t>(error));
    stm->StreamUnLock();
    SET_THREAD_TASKID_AND_STREAMID(dstStm->GetExposedStreamId(), writeValPtrTask->taskSn);
    error = SubmitTaskPostProc(dstStm, pos);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to recycle task, stream_id=%d, retCode=%#x.", streamId, static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t SendTopicMsgVersionToAicpuDavid(Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_STREAM_NULL, "Sending the topic message version number to the AI CPU");
    TaskInfo* topicMsgVersiontask = nullptr;
    rtError_t error = CheckTaskCanSend(stm);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to check stream, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    uint32_t pos = 0xFFFFU;
    Stream* dstStm = stm;
    stm->StreamLock();
    topicMsgVersiontask = stm->AllocTask(nullptr, TS_TASK_TYPE_TSFW_AICPU_MSG_VERSION, error);
    COND_PROC_RETURN_ERROR_MSG_INNER(topicMsgVersiontask == nullptr, error, stm->StreamUnLock();
                                     , "Failed to allocate task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                     static_cast<uint32_t>(error));
    pos = topicMsgVersiontask->id;
    dstStm = topicMsgVersiontask->stream;
    AicpuMsgVersionTaskInit(topicMsgVersiontask);
    error = DavidSendTask(topicMsgVersiontask, dstStm);
    ERROR_PROC_RETURN_MSG_INNER(error, TaskUnInitProc(topicMsgVersiontask); TaskRollBack(dstStm, pos);
                                stm->StreamUnLock();, "Failed to submit task, stream_id=%d, retCode=%#x.", stm->Id_(),
                                                    static_cast<uint32_t>(error));
    stm->StreamUnLock();
    error = stm->Synchronize();
    COND_RETURN_AND_MSG_OUTER(
        error == RT_ERROR_STREAM_SYNC_TIMEOUT, error, ErrorCode::EE1002,
        "Sending the topic message version number to the AI CPU failed.");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to synchronize, stream_id=%d, retCode=%#x.", stm->Id_(), static_cast<uint32_t>(error));
    return error;
}

} // namespace runtime
} // namespace cce
