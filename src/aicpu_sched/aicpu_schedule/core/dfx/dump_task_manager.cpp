/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "dump_task.h"

#include <algorithm>
#include <limits>
#include <string>
#include <regex>
#include <sstream>
#include <vector>
#include <map>
#include <dlfcn.h>
#include "aicpusd_drv_manager.h"
#include "aicpusd_status.h"
#include "aicpusd_monitor.h"
#include "aicpusd_model_execute.h"
#include "common/aicpusd_util.h"
#include "securec.h"
#include "metadef_types.h"
#include "aicpusd_hal_interface_ref.h"
#include "aicpusd_common.h"
#include "dump_transport_proto_adapter.h"

namespace AicpuSchedule {
const size_t INTERNAL_STEP_SIZE = 2U;
const uint32_t VERSION_0 = 0U;
constexpr uint32_t OVERFLOW_DUMP_BIT = 0x04;
constexpr uint32_t STATS_DUMP_BIT = 0x02;
constexpr uint32_t TENSOR_DUMP_BIT = 0x01;
constexpr int32_t MAX_TASK_SIZE = 2;

OpDumpTaskManager& OpDumpTaskManager::GetInstance()
{
    static OpDumpTaskManager instance;
    return instance;
}

void OpDumpTaskManager::GetOptionalParam(
    const aicpu::dump::OpMappingInfo& opMappingInfo, MappingInfoOptionalParam& optionalParam) const
{
    if (opMappingInfo.model_name_param_case() == aicpu::dump::OpMappingInfo::kModelName) {
        optionalParam.modelName = opMappingInfo.model_name();
        ReplaceStringElem(optionalParam.modelName);
        optionalParam.hasModelName = true;
    }
    if (opMappingInfo.model_id_param_case() == aicpu::dump::OpMappingInfo::kModelId) {
        optionalParam.modelId = opMappingInfo.model_id();
        optionalParam.hasModelId = true;
    }
    if (opMappingInfo.step_id_case() == aicpu::dump::OpMappingInfo::kStepIdAddr) {
        optionalParam.stepIdAddr = PtrToPtr<void, uint64_t>(ValueToPtr(opMappingInfo.step_id_addr()));
        optionalParam.hasStepId = true;
    }
    if (opMappingInfo.iterations_per_loop_case() == aicpu::dump::OpMappingInfo::kIterationsPerLoopAddr) {
        optionalParam.iterationsPerLoopAddr =
            PtrToPtr<void, uint64_t>(ValueToPtr(opMappingInfo.iterations_per_loop_addr()));
        optionalParam.hasIterationsPerLoop = true;
    }
    if (opMappingInfo.loop_cond_case() == aicpu::dump::OpMappingInfo::kLoopCondAddr) {
        optionalParam.loopCondAddr = PtrToPtr<void, uint64_t>(ValueToPtr(opMappingInfo.loop_cond_addr()));
        optionalParam.hasLoopCond = true;
    }
    if (opMappingInfo.dump_switch_case() == aicpu::dump::OpMappingInfo::kDumpSwitchAddr) {
        optionalParam.dumpSwitchAddr = PtrToPtr<void, uint64_t>(ValueToPtr(opMappingInfo.dump_switch_addr()));
        optionalParam.hasDumpSwitch = true;
    }
}
int32_t OpDumpTaskManager::CreateOpDumpTask(
    std::shared_ptr<OpDumpTask>& opDumpTaskPtr, const int32_t hostPid, const uint32_t deviceId) const
{
    DATADUMP_MAKE_SHARED(
        opDumpTaskPtr = std::make_shared<OpDumpTask>(hostPid, deviceId), return AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    return AICPU_SCHEDULE_OK;
}

int32_t OpDumpTaskManager::Load(const aicpu::dump::OpMappingInfo& opMappingInfo, AicpuSqeAdapter& aicpuSqeAdapter)
{
    const std::string dumpPath = opMappingInfo.dump_path();
    MappingInfoOptionalParam optionalParam;
    GetOptionalParam(opMappingInfo, optionalParam);
    const std::string dumpStepStr = opMappingInfo.dump_step();

    uint32_t streamId = INVALID_VAL;
    uint32_t taskId = INVALID_VAL;
    if (!aicpuSqeAdapter.IsAdapterInvalidParameter()) {
        AicpuSqeAdapter::AicpuDataDumpInfoLoad info{};
        aicpuSqeAdapter.GetAicpuDataDumpInfoLoad(info);
        streamId = info.stream_id;
        taskId = info.task_id;
    }

    DumpStep dumpStep;
    if (!GetDumpStepFromString(dumpStepStr, dumpStep)) {
        aicpusd_err("Invalid dump step[%s], expected format like \"0|5-10\".", dumpStepStr.c_str());
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    const int32_t hostPid = static_cast<int32_t>(AicpuSchedule::AicpuDrvManager::GetInstance().GetHostPid());
    const uint32_t deviceId = AicpuSchedule::AicpuDrvManager::GetInstance().GetDeviceId();
    {
        std::set<TaskInfo> tasksInfo;
        const std::lock_guard<std::mutex> mapLock(dumpTaskMapMtx_);
        int32_t ret = AICPU_SCHEDULE_OK;
        aicpusd_info("Load Dump data is %d", static_cast<int32_t>(opMappingInfo.dump_data()));
        std::string taskList;
        for (int32_t i = 0; i < opMappingInfo.task_size(); ++i) {
            aicpu::dump::Task task = opMappingInfo.task(i);
            taskList += std::to_string(task.task_id()) + ":" + std::to_string(task.stream_id()) + " ";
            AicpuSqeAdapter::AicpuOpMappingDumpTaskInfo opmappingInfo(
                task.task_id(), task.stream_id(), taskId, streamId);
            const bool isOpMappingDumpTaskInfoVaild = aicpuSqeAdapter.IsOpMappingDumpTaskInfoVaild(opmappingInfo);
            if (!isOpMappingDumpTaskInfoVaild) {
                aicpusd_err(
                    "streamId or taskId is INVALID_VAL, task.task_id()[%u], task.stream_id()[%u], "
                    "streamId[%u], taskId[%u]",
                    opmappingInfo.proto_info_task_id, opmappingInfo.proto_info_stream_id, opmappingInfo.stream_id,
                    opmappingInfo.task_id);
            }
            AicpuSqeAdapter::AicpuDumpTaskInfo dumpTaskInfo{};
            aicpuSqeAdapter.GetAicpuDumpTaskInfo(opmappingInfo, dumpTaskInfo);
            uint32_t contextIdTmp = INVALID_VAL;
            uint32_t threadIdTmp = INVALID_VAL;
            if (task.tasktype() == aicpu::dump::Task::FFTSPLUS) {
                const auto& contextFromMapInfo = task.context();
                uint32_t contextFromMapInfoSize = static_cast<uint32_t>(contextFromMapInfo.size());
                for (uint32_t j = 0U; j < contextFromMapInfoSize; ++j) {
                    std::shared_ptr<OpDumpTask> opDumpTaskPtr = nullptr;
                    ret = CreateOpDumpTask(opDumpTaskPtr, hostPid, deviceId);
                    if (ret != AICPU_SCHEDULE_OK) {
                        aicpusd_err("Create opDumpTask failed, hostPid[%d], deviceId[%u]", hostPid, deviceId);
                        return ret;
                    }
                    aicpusd_memory_log(
                        "MallocMemory, func=new, size=%zu Bytes, purpose=data dumper", sizeof(OpDumpTask));
                    if (opDumpTaskPtr == nullptr) {
                        aicpusd_err("Allocating memory for OpDumpTask object failed in Load with fftsplus task");
                        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
                    }
                    DumpMode dumpMode = opMappingInfo.dump_data();
                    ret = opDumpTaskPtr->PreProcessOpMappingInfo(task, dumpPath, optionalParam, dumpStep, dumpMode);
                    if (ret != AICPU_SCHEDULE_OK) {
                        // when error occur, ge call unload op mapping info
                        aicpusd_err("pre process op mapping info failed");
                        return ret;
                    }
                    auto& item = contextFromMapInfo.at(j);
                    opDumpTaskPtr->UpdatePreProcessFftsPlusInputAndOutput(item);
                    contextIdTmp = item.context_id();
                    threadIdTmp = item.thread_id();
                    TaskInfo taskInfo(dumpTaskInfo.stream_id, dumpTaskInfo.task_id, contextIdTmp, threadIdTmp);
                    aicpusd_info(
                        "[stream id:%u, task id:%u, context id:%u, thread id:%u]", dumpTaskInfo.stream_id,
                        dumpTaskInfo.task_id, contextIdTmp, threadIdTmp);
                    (void)dumpTaskMap_.insert(std::make_pair(taskInfo, std::move(opDumpTaskPtr)));
                    (void)tasksInfo.insert(taskInfo);
                }
            } else {
                contextIdTmp = INVALID_VAL;
                threadIdTmp = INVALID_VAL;
                std::shared_ptr<OpDumpTask> opDumpTaskPtr = nullptr;
                ret = CreateOpDumpTask(opDumpTaskPtr, hostPid, deviceId);
                if (ret != AICPU_SCHEDULE_OK) {
                    aicpusd_err("Create opDumpTask failed");
                    return ret;
                }
                aicpusd_memory_log("MallocMemory, func=new, size=%zu Bytes, purpose=data dumper", sizeof(OpDumpTask));
                if (opDumpTaskPtr == nullptr) {
                    aicpusd_err("Allocating memory for OpDumpTask object failed in Load");
                    return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
                }
                DumpMode dumpMode = opMappingInfo.dump_data();
                ret = opDumpTaskPtr->PreProcessOpMappingInfo(task, dumpPath, optionalParam, dumpStep, dumpMode);
                if (ret != AICPU_SCHEDULE_OK) {
                    // when error occur, ge call unload op mapping info
                    aicpusd_err("pre process op mapping info failed");
                    return ret;
                }
                TaskInfo taskInfo(dumpTaskInfo.stream_id, dumpTaskInfo.task_id, contextIdTmp, threadIdTmp);
                aicpusd_info(
                    "[stream id:%u, task id:%u, context id:%u, thread id:%u]", dumpTaskInfo.stream_id,
                    dumpTaskInfo.task_id, contextIdTmp, threadIdTmp);
                (void)dumpTaskMap_.insert(std::make_pair(taskInfo, std::move(opDumpTaskPtr)));
                (void)tasksInfo.insert(taskInfo);
            }
        }
        aicpusd_info(
            "Get load dump data from proto, task num[%d], tasks[taskId:streamId][%s]", opMappingInfo.task_size(),
            taskList.c_str());
        if (optionalParam.hasModelId) {
            const auto iter = modelIdToTask_.find(optionalParam.modelId);
            if (iter == modelIdToTask_.end()) {
                (void)modelIdToTask_.insert(std::make_pair(optionalParam.modelId, std::move(tasksInfo)));
            } else {
                for (const auto item : tasksInfo) {
                    (void)iter->second.insert(item);
                }
            }
        }
    }
    return AICPU_SCHEDULE_OK;
}

void OpDumpTaskManager::UnloadClearTaskInfo(const TaskInfo& dumpTaskInfo)
{
    const auto range = dumpTaskMap_.equal_range(dumpTaskInfo);
    if (range.first != range.second) {
        for (auto item = range.first; item != range.second; ++item) {
            item->second->ClearBaseDumpData();
        }
    }
    (void)dumpTaskMap_.erase(dumpTaskInfo);
    return;
}

int32_t OpDumpTaskManager::Unload(const aicpu::dump::OpMappingInfo& opMappingInfo, AicpuSqeAdapter& aicpuSqeAdapter)
{
    const std::lock_guard<std::mutex> mapLock(dumpTaskMapMtx_);
    uint32_t streamId = INVALID_VAL;
    uint32_t taskId = INVALID_VAL;
    if (!aicpuSqeAdapter.IsAdapterInvalidParameter()) {
        AicpuSqeAdapter::AicpuDataDumpInfoLoad info{};
        aicpuSqeAdapter.GetAicpuDataDumpInfoLoad(info);
        streamId = info.stream_id;
        taskId = info.task_id;
    }
    for (int32_t i = 0; i < opMappingInfo.task_size(); ++i) {
        const aicpu::dump::Task task = opMappingInfo.task(i);
        AicpuSqeAdapter::AicpuOpMappingDumpTaskInfo opmappingInfo(task.task_id(), task.stream_id(), taskId, streamId);
        AicpuSqeAdapter::AicpuDumpTaskInfo taskInfo{};
        aicpuSqeAdapter.GetAicpuDumpTaskInfo(opmappingInfo, taskInfo);
        uint32_t contextIdTmp = INVALID_VAL;
        uint32_t threadIdTmp = INVALID_VAL;
        const auto& contextFromMapInfo = task.context();
        uint32_t contextFromMapInfoSize = static_cast<uint32_t>(contextFromMapInfo.size());
        bool isFftsPlusUnload = false;
        for (uint32_t j = 0U; j < contextFromMapInfoSize; ++j) {
            auto& item = contextFromMapInfo.at(j);
            contextIdTmp = item.context_id();
            threadIdTmp = item.thread_id();
            const TaskInfo dumpTaskInfo(taskInfo.stream_id, taskInfo.task_id, contextIdTmp, threadIdTmp);
            UnloadClearTaskInfo(dumpTaskInfo);
            aicpusd_info(
                "Unload stream id[%u], task id[%u], streamIdTmp[%u], taskIdTmp[%u],"
                " context id[%u], threadIdTmp[%u].",
                streamId, taskId, taskInfo.stream_id, taskInfo.task_id, contextIdTmp, threadIdTmp);
            isFftsPlusUnload = true;
        }
        if (isFftsPlusUnload == false) {
            const TaskInfo dumpTaskInfo(taskInfo.stream_id, taskInfo.task_id, contextIdTmp, threadIdTmp);
            UnloadClearTaskInfo(dumpTaskInfo);
            aicpusd_info(
                "Unload op mapping info, stream id[%u], task id[%u], streamIdTmp[%u], taskIdTmp[%u],"
                " context id[%u], threadIdTmp[%u].",
                streamId, taskId, taskInfo.stream_id, taskInfo.task_id, contextIdTmp, threadIdTmp);
        }
    }
    MappingInfoOptionalParam optionalParam;
    GetOptionalParam(opMappingInfo, optionalParam);
    if (optionalParam.hasModelId) {
        const auto iter = modelIdToTask_.find(optionalParam.modelId);
        if (iter == modelIdToTask_.end()) {
            aicpusd_warn("no model id[%u], unload dump model failed", optionalParam.modelId);
            return AICPU_SCHEDULE_OK;
        }
        for (const auto taskInfo : iter->second) {
            UnloadClearTaskInfo(taskInfo);
            aicpusd_info(
                "Check and clean data dump task resource, stream id[%u], task id[%u]"
                " context id[%u], thread id [%u].",
                taskInfo.streamId_, taskInfo.taskId_, taskInfo.contextId_, taskInfo.threadId_);
        }
        (void)modelIdToTask_.erase(iter);
        aicpusd_info("Unloaded model id[%u] successfully", optionalParam.modelId);
    }
    return AICPU_SCHEDULE_OK;
}

int32_t OpDumpTaskManager::LoadOpMappingInfo(const char_t* const infoAddr, const uint32_t len)
{
    AicpuSqeAdapter aicpuSqeAdapter(0U);
    return LoadOpMappingInfo(infoAddr, len, aicpuSqeAdapter);
}

int32_t OpDumpTaskManager::LoadOpMappingInfo(
    const char_t* const infoAddr, const uint32_t len, AicpuSqeAdapter& aicpuSqeAdapter)
{
    uint32_t streamId = INVALID_VAL;
    uint64_t taskId = INVALID_VAL;
    if (!aicpuSqeAdapter.IsAdapterInvalidParameter()) {
        AicpuSqeAdapter::AicpuDataDumpInfoLoad info{};
        aicpuSqeAdapter.GetAicpuDataDumpInfoLoad(info);
        streamId = info.stream_id;
        taskId = info.task_id;
    }
    aicpusd_info("Load op mapping info from ts, size[%u bytes], streamId[%u], taskId[%u]", len, streamId, taskId);
    if (infoAddr == nullptr) {
        aicpusd_err("op mapping info addr is null");
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    aicpu::dump::OpMappingInfo opMappingInfo;
    bool parseRet = false;
    const auto* const payload = PtrToPtr<const char_t, const uint8_t>(infoAddr);
    // 通过载荷头部的 TLV 魔术字判断编码格式
    const bool isTlvPayload = dump_transport_detail::IsTlvPayload(payload, static_cast<size_t>(len));
    if (isTlvPayload) {
        parseRet = dump_transport_detail::DecodeTlvPayload(payload, static_cast<size_t>(len), &opMappingInfo);
    } else {
        const std::string protoInfo(infoAddr, static_cast<uint64_t>(len));
        parseRet = opMappingInfo.ParseFromString(protoInfo);
    }
    if (!parseRet) {
        aicpusd_err("parse op mapping info failed");
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    if (opMappingInfo.flag() == 0x01U) {
        return Load(opMappingInfo, aicpuSqeAdapter);
    } else if (opMappingInfo.flag() == 0x00U) {
        return Unload(opMappingInfo, aicpuSqeAdapter);
    } else {
        aicpusd_err("Flag [%d] invalid, allow [0x00, 0x01]", opMappingInfo.flag());
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    return AICPU_SCHEDULE_OK;
}

int32_t OpDumpTaskManager::DumpOpInfo(
    const uint32_t streamId, const uint32_t taskId, const uint32_t streamId1, const uint32_t taskId1)
{
    TaskInfoExt dumpTaskInfo;
    dumpTaskInfo.streamId_ = streamId;
    dumpTaskInfo.taskId_ = taskId;
    dumpTaskInfo.contextId_ = INVALID_VAL;
    dumpTaskInfo.threadId_ = INVALID_VAL;
    bool isDebug = ((streamId1 != INVALID_VAL) && (taskId1 != INVALID_VAL));
    uint32_t fileNameStreamId = isDebug ? streamId1 : streamId;
    uint32_t fileNameTaskId = isDebug ? taskId1 : taskId;
    DumpFileName dumpFileName(fileNameStreamId, fileNameTaskId);
    return DumpOpInfo(dumpTaskInfo, dumpFileName);
}

int32_t OpDumpTaskManager::DumpOpInfo(
    TaskInfoExt& dumpTaskInfo, const uint32_t streamId, const uint32_t taskId, const uint32_t contextId,
    const uint32_t threadId)
{
    DumpFileName dumpFileName(streamId, taskId, contextId, threadId);
    return DumpOpInfo(dumpTaskInfo, dumpFileName);
}

int32_t OpDumpTaskManager::DumpOpInfo(TaskInfoExt& dumpTaskInfo, const DumpFileName& dumpFileName)
{
    TaskInfo curTaskInfo(dumpTaskInfo.streamId_, dumpTaskInfo.taskId_, dumpTaskInfo.contextId_, dumpTaskInfo.threadId_);
    dumpTaskMapMtx_.lock();
    const auto range = dumpTaskMap_.equal_range(curTaskInfo);
    if (range.first == range.second) {
        dumpTaskMapMtx_.unlock();
        aicpusd_warn(
            "task required to dump does not exist, stream id[%u], task id[%u], "
            "context id[%u], thread id[%u].",
            dumpTaskInfo.streamId_, dumpTaskInfo.taskId_, dumpTaskInfo.contextId_, dumpTaskInfo.threadId_);
        return AICPU_SCHEDULE_OK;
    } else {
        std::vector<std::shared_ptr<OpDumpTask>> opDumptasks;
        for (auto item = range.first; item != range.second; ++item) {
            std::shared_ptr<OpDumpTask> opDumpTask = item->second;
            opDumptasks.push_back(std::move(opDumpTask));
        }
        int32_t ret = AICPU_SCHEDULE_OK;
        dumpTaskMapMtx_.unlock();
        aicpusd_run_info(
            "Need to dump op info, stream id=%u, task id=%u, context id=%u, thread id=%u, task number=%zu",
            dumpTaskInfo.streamId_, dumpTaskInfo.taskId_, dumpTaskInfo.contextId_, dumpTaskInfo.threadId_,
            opDumptasks.size());
        uint32_t indexId = 0;
        for (auto item : opDumptasks) {
            auto startTime = std::chrono::steady_clock::now();
            const KfcDumpTask kfcDumpTaskinfo(dumpTaskInfo.streamId_, dumpTaskInfo.taskId_, indexId);
            MakeDumpOpInfoforKfc(kfcDumpTaskinfo, item);
            dumpTaskInfo.indexId_ = indexId;
            aicpusd_run_info(
                "start to dump op info, stream id=%u, task id=%u, context id=%u, "
                "thread id=%u, op name=%s",
                dumpTaskInfo.streamId_, dumpTaskInfo.taskId_, dumpTaskInfo.contextId_, dumpTaskInfo.threadId_,
                item->GetOpName().c_str());
            ret = item->DumpOpInfo(dumpTaskInfo, dumpFileName);
            auto endTime = std::chrono::steady_clock::now();
            double drUs = std::chrono::duration<double, std::micro>(endTime - startTime).count();
            aicpusd_run_info(
                "end of dumping op info, result=%d, stream id=%u, task id=%u, context id=%u, thread id=%u, op "
                "name=%s, cost time is [%.2lf]us",
                ret, dumpTaskInfo.streamId_, dumpTaskInfo.taskId_, dumpTaskInfo.contextId_, dumpTaskInfo.threadId_,
                item->GetOpName().c_str(), drUs);
            UNUSED(drUs);
            if (ret != AICPU_SCHEDULE_OK) {
                ClearKfcDumpTaskInfo(kfcDumpTaskinfo);
                return ret;
            }
            indexId++;
            ClearKfcDumpTaskInfo(kfcDumpTaskinfo);
        }
        // process if task is end graph
        ProcessEndGraph(opDumptasks);
    }
    return AICPU_SCHEDULE_OK;
}

static bool CheckAndGetDumpBitmap(MappingInfoOptionalParam& optionalParam, uint64_t& switchBitMap)
{
    // 检查是否有有效的dump开关
    if (!optionalParam.hasDumpSwitch) {
        aicpusd_info("Get op mapping info: no dump switch field.");
        return false;
    }
    // 检查dumpSwitchAddr是否有效
    if (optionalParam.dumpSwitchAddr == nullptr) {
        aicpusd_run_info("Get op mapping info: dump switch field exists but address is null.");
        return false;
    }
    switchBitMap = *(optionalParam.dumpSwitchAddr);
    aicpusd_info("Op mapping info dump bitmap is [%llx].", switchBitMap);
    return true;
}

int32_t OpDumpTaskManager::DumpOpInfoForUnknowShape(
    const uint64_t opMappingInfoAddr, const uint64_t opMappingInfoLen) const
{
    aicpusd_info(
        "load op mapping info from dump task, value[%llu], size[%llu bytes]", opMappingInfoAddr, opMappingInfoLen);
    if (opMappingInfoAddr == 0U) {
        aicpusd_err("op mapping info addr is null");
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    aicpu::dump::OpMappingInfo opMappingInfo;
    if (opMappingInfoLen > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        aicpusd_err("op mapping info size[%llu] exceeds size_t", opMappingInfoLen);
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    const auto* const infoAddr = PtrToPtr<const void, const char_t>(ValueToPtr(opMappingInfoAddr));
    const auto* const payload = PtrToPtr<const char_t, const uint8_t>(infoAddr);
    const auto payloadSize = static_cast<size_t>(opMappingInfoLen);
    // 通过载荷头部的 TLV 魔术字判断编码格式
    const bool isTlvPayload = dump_transport_detail::IsTlvPayload(payload, payloadSize);
    bool parseRet = false;
    if (isTlvPayload) {
        parseRet = dump_transport_detail::DecodeTlvPayload(payload, payloadSize, &opMappingInfo);
    } else {
        const std::string protoInfo(infoAddr, opMappingInfoLen);
        parseRet = opMappingInfo.ParseFromString(protoInfo);
    }
    if (!parseRet) {
        aicpusd_err("parse op mapping info failed, size[%u bytes]", opMappingInfoLen);
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    MappingInfoOptionalParam optionalParam;
    GetOptionalParam(opMappingInfo, optionalParam);
    uint64_t switchBitMap = 0UL;
    if (!CheckAndGetDumpBitmap(optionalParam, switchBitMap)) {
        return DoDump(opMappingInfo, optionalParam);
    } else {
        return DoDumpBySwitchBitmap(opMappingInfo, optionalParam, switchBitMap);
    }
}

int32_t OpDumpTaskManager::DoDump(
    const aicpu::dump::OpMappingInfo& opMappingInfo, const MappingInfoOptionalParam& optionalParam) const
{
    const int32_t taskSize = opMappingInfo.task_size();
    if (taskSize != 1) {
        aicpusd_err(
            "task number[%d] should be only one, op mapping info: %s", opMappingInfo.task_size(),
            opMappingInfo.DebugString().c_str());
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    const std::string dumpPath = opMappingInfo.dump_path();
    const std::string dumpStepStr = opMappingInfo.dump_step();

    DumpStep dumpStep;
    if (!GetDumpStepFromString(dumpStepStr, dumpStep)) {
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    const int32_t hostPid = static_cast<int32_t>(AicpuSchedule::AicpuDrvManager::GetInstance().GetHostPid());
    const uint32_t deviceId = AicpuSchedule::AicpuDrvManager::GetInstance().GetDeviceId();
    std::shared_ptr<OpDumpTask> opDumpTaskPtr = nullptr;
    int32_t ret = CreateOpDumpTask(opDumpTaskPtr, hostPid, deviceId);
    if (ret != AICPU_SCHEDULE_OK) {
        aicpusd_err("Create opDumpTask failed, hostPid[%d], deviceId[%u]", hostPid, deviceId);
        return ret;
    }
    aicpusd_memory_log("MallocMemory, func=new, size=%zu Bytes, purpose=data dumper", sizeof(OpDumpTask));
    if (opDumpTaskPtr == nullptr) {
        aicpusd_err("Allocating memory for OpDumpTask object failed in DoDump");
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    const aicpu::dump::Task task = opMappingInfo.task(0);
    DumpMode dumpMode = opMappingInfo.dump_data();
    aicpusd_info(
        "skipAddressConversion[true], hasStepId[%u], task_id[%u], stream_id[%u] dumpMode[%d]",
        static_cast<uint32_t>(optionalParam.hasStepId), task.task_id(), task.stream_id(),
        static_cast<int32_t>(dumpMode));
    ret = opDumpTaskPtr->PreProcessOpMappingInfo(task, dumpPath, optionalParam, dumpStep, dumpMode, true);
    if (ret != AICPU_SCHEDULE_OK) {
        aicpusd_err("pre process op mapping info failed, op mapping info: %s", opMappingInfo.DebugString().c_str());
        return ret;
    }
    AicpuSqeAdapter adapter(FeatureCtrl::GetTsMsgVersion());
    AicpuSqeAdapter::AicpuOpMappingDumpTaskInfo opmappingInfo(
        task.task_id(), task.stream_id(), INVALID_VAL, INVALID_VAL);
    AicpuSqeAdapter::AicpuDumpTaskInfo taskInfo{};
    adapter.GetAicpuDumpTaskInfo(opmappingInfo, taskInfo);
    auto startTime = std::chrono::steady_clock::now();
    aicpusd_run_info("start to dump op info, op name=%s", opDumpTaskPtr->GetOpName().c_str());
    const KfcDumpTask kfcDumpTaskinfo(taskInfo.stream_id, taskInfo.task_id, 0);
    const_cast<OpDumpTaskManager*>(this)->MakeDumpOpInfoforKfc(kfcDumpTaskinfo, opDumpTaskPtr);
    const TaskInfoExt dumpTaskInfo(taskInfo.stream_id, taskInfo.task_id, INVALID_VAL, INVALID_VAL, 0);
    DumpFileName dumpFileName(taskInfo.stream_id, taskInfo.task_id);
    ret = opDumpTaskPtr->DumpOpInfo(dumpTaskInfo, dumpFileName);
    auto endTime = std::chrono::steady_clock::now();
    double drUs = std::chrono::duration<double, std::micro>(endTime - startTime).count();
    aicpusd_run_info(
        "end of dumping op info, result=%d, op name=%s, cost time is [%.2lf]us", ret,
        opDumpTaskPtr->GetOpName().c_str(), drUs);
    UNUSED(drUs);
    opDumpTaskPtr->ClearBaseDumpData();
    const_cast<OpDumpTaskManager*>(this)->ClearKfcDumpTaskInfo(kfcDumpTaskinfo);
    return ret;
}

int32_t OpDumpTaskManager::GetAndClearOverflowStatus(
    const uint32_t deviceId, const uint32_t streamId, const uint32_t opType, uint32_t* status) const
{
    TsCtrlMsgBody queryIn = {};
    queryIn.type = opType;
    queryIn.u.query_stream_overflow_status.stream_id = streamId;
    TsCtrlMsgBody queryResult = {};
    size_t queryResultCount = sizeof(TsCtrlMsgBody);
    TsDrvCtrlMsg para;
    para.tsid = 0U;
    para.msg_len = sizeof(TsCtrlMsgBody);
    para.msg = static_cast<void*>(&queryIn);
    if (!EnsureDeviceOpened(deviceId)) {
        aicpusd_err(
            "Failed to open device, device id is %u, stream id is %u, op type is %u.", deviceId, streamId, opType);
        return AICPU_SCHEDULE_ERROR_FROM_DRV;
    }
    const drvError_t drvRet = halTsdrvCtl(
        deviceId, TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&para), sizeof(TsDrvCtrlMsg),
        static_cast<void*>(&queryResult), &queryResultCount);
    if (drvRet != DRV_ERROR_NONE) {
        aicpusd_err(
            "Query stream overflow status failed, halTsdrvCtl return result is %d, device id is %u, stream id is %u, "
            "op type is %u.",
            static_cast<int32_t>(drvRet), deviceId, streamId, opType);
        return static_cast<int32_t>(drvRet);
    }
    *status = queryResult.u.query_stream_overflow_status.status;
    aicpusd_run_info(
        "The device id is %u, stream id is %u, op type is %u, overflow status result is %u.", deviceId, streamId,
        opType, queryResult.u.query_stream_overflow_status.status);
    return AICPU_SCHEDULE_OK;
}

bool OpDumpTaskManager::EnsureDeviceOpened(const uint32_t deviceId) const
{
    static std::once_flag drvOpenflag;
    static bool isDeviceOpen = false;
    std::call_once(drvOpenflag, [&]() {
        struct drvDevInfo devInfo = {0};
        auto ret = drvDeviceOpen(PtrToPtr<void, void*>(&devInfo), deviceId);
        if ((ret != DRV_ERROR_NONE) && (ret != DRV_ERROR_REPEATED_INIT)) {
            aicpusd_err("Device %u open failed, ret=%d", deviceId, static_cast<int32_t>(ret));
            isDeviceOpen = false;
        } else {
            aicpusd_info("Device %u opened successfully", deviceId);
            isDeviceOpen = true;
        }
    });
    return isDeviceOpen;
}

int32_t OpDumpTaskManager::DoDumpBySwitchBitmap(
    const aicpu::dump::OpMappingInfo& opMappingInfo, const MappingInfoOptionalParam& optionalParam,
    const uint64_t switchBitMap) const
{
    // 全0表示关闭dump开关，或者溢出检测开关开启但是halTsdrvCtl接口或者drvDeviceOpen不存在，不做dump处理
    if ((switchBitMap == 0UL) ||
        ((switchBitMap & OVERFLOW_DUMP_BIT) != 0UL && ((&halTsdrvCtl == nullptr) || (&drvDeviceOpen == nullptr)))) {
        aicpusd_run_info(
            "Op mapping info dump bitmap is [%llx], halTsdrvCtl is null[%d], drvDeviceOpen is null[%d].", switchBitMap,
            &halTsdrvCtl == nullptr, &drvDeviceOpen == nullptr);
        return AICPU_SCHEDULE_OK;
    }
    DumpMode dumpMode = DumpMode::TENSOR_DUMP_DATA;
    if ((switchBitMap & STATS_DUMP_BIT) != 0UL) {
        dumpMode = DumpMode::STATS_DUMP_DATA;
    }
    if ((switchBitMap & TENSOR_DUMP_BIT) != 0UL) {
        dumpMode = DumpMode::TENSOR_DUMP_DATA;
    }
    const std::string dumpPath = opMappingInfo.dump_path();
    const std::string dumpStepStr = opMappingInfo.dump_step();
    DumpStep dumpStep;
    if (!GetDumpStepFromString(dumpStepStr, dumpStep)) {
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    const int32_t hostPid = static_cast<int32_t>(AicpuSchedule::AicpuDrvManager::GetInstance().GetHostPid());
    const uint32_t deviceId = AicpuSchedule::AicpuDrvManager::GetInstance().GetDeviceId();
    const int32_t taskSize = opMappingInfo.task_size();
    if (taskSize > MAX_TASK_SIZE) {
        aicpusd_run_info(
            "Task number[%d] exceeds 2, op mapping info: %s", taskSize, opMappingInfo.DebugString().c_str());
    }
    int32_t ret = AICPU_SCHEDULE_OK;
    for (int32_t i = 0; i < taskSize; i++) {
        const aicpu::dump::Task task = opMappingInfo.task(i);
        std::shared_ptr<OpDumpTask> opDumpTaskPtr = nullptr;
        ret = CreateOpDumpTask(opDumpTaskPtr, hostPid, deviceId);
        if (ret != AICPU_SCHEDULE_OK) {
            aicpusd_err("Create opDumpTask failed, hostPid[%d], deviceId[%u].", hostPid, deviceId);
            return ret;
        }
        aicpusd_memory_log("MallocMemory, func=new, size=%zu Bytes, purpose=data dumper.", sizeof(OpDumpTask));
        if (opDumpTaskPtr == nullptr) {
            aicpusd_err("Allocating memory for OpDumpTask object failed.");
            return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
        }
        if ((switchBitMap & OVERFLOW_DUMP_BIT) != 0UL) {
            uint32_t overflowStatus = 0U;
            const int32_t getRet =
                GetAndClearOverflowStatus(deviceId, task.stream_id(), OP_QUERY_OVERFLOW, &overflowStatus);
            if (getRet != AICPU_SCHEDULE_OK) {
                aicpusd_err(
                    "Querying overflow status interface returned: ret is %d, device id is %u, stream id is %u.", getRet,
                    deviceId, task.stream_id());
                return AICPU_SCHEDULE_ERROR_FROM_DRV;
            }
            if (overflowStatus == 0U) { // result 为0表示不溢出，不做dump处理直接返回
                aicpusd_run_info(
                    "The query overflow status is %u, the device id is %u, and the stream id is %u.", overflowStatus,
                    deviceId, task.stream_id());
                return AICPU_SCHEDULE_OK;
            }
        }
        aicpusd_info(
            "Dump the parameter information: single or unknown shape flag[false], has step id[%u], task id[%u], "
            "stream id[%u], dump mode[%d].",
            static_cast<uint32_t>(optionalParam.hasStepId), task.task_id(), task.stream_id(),
            static_cast<int32_t>(dumpMode));
        ret = opDumpTaskPtr->PreProcessOpMappingInfo(task, dumpPath, optionalParam, dumpStep, dumpMode, false);
        if (ret != AICPU_SCHEDULE_OK) {
            aicpusd_err(
                "Preprocess op mapping info failed. Op mapping info is %s", opMappingInfo.DebugString().c_str());
            return ret;
        }
        AicpuSqeAdapter adapter(static_cast<int16_t>(FeatureCtrl::GetTsMsgVersion()));
        AicpuSqeAdapter::AicpuOpMappingDumpTaskInfo opmappingInfo(
            task.task_id(), task.stream_id(), INVALID_VAL, INVALID_VAL);
        AicpuSqeAdapter::AicpuDumpTaskInfo taskInfo{};
        adapter.GetAicpuDumpTaskInfo(opmappingInfo, taskInfo);
        auto startTime = std::chrono::steady_clock::now();
        aicpusd_run_info("Start dumping operation information: op name is %s.", opDumpTaskPtr->GetOpName().c_str());
        const KfcDumpTask kfcDumpTaskinfo(taskInfo.stream_id, taskInfo.task_id, 0);
        const_cast<OpDumpTaskManager*>(this)->MakeDumpOpInfoforKfc(kfcDumpTaskinfo, opDumpTaskPtr);
        const TaskInfoExt dumpTaskInfo(taskInfo.stream_id, taskInfo.task_id, INVALID_VAL, INVALID_VAL, 0);
        DumpFileName dumpFileName(taskInfo.stream_id, taskInfo.task_id);
        ret = opDumpTaskPtr->DumpOpInfo(dumpTaskInfo, dumpFileName);
        auto endTime = std::chrono::steady_clock::now();
        const double drUs = std::chrono::duration<double, std::micro>(endTime - startTime).count();
        aicpusd_run_info(
            "end of dumping operation information: result is %d, op name is %s, cost time is [%.2lf]us.", ret,
            opDumpTaskPtr->GetOpName().c_str(), drUs);
        UNUSED(drUs);
        opDumpTaskPtr->ClearBaseDumpData();
        const_cast<OpDumpTaskManager*>(this)->ClearKfcDumpTaskInfo(kfcDumpTaskinfo);
    }
    return ret;
}

void OpDumpTaskManager::ProcessEndGraph(const std::vector<std::shared_ptr<OpDumpTask>>& opDumptasks)
{
    for (const auto& item : opDumptasks) {
        if (item->IsEndGraph()) {
            uint32_t modelId;
            if (item->GetModelId(modelId)) {
                UpdateDumpNumByModelId(modelId);
            } else {
                item->UpdateDumpNum();
            }
        }
    }
}

void OpDumpTaskManager::UpdateDumpNumByModelId(const uint32_t modelId)
{
    std::vector<std::shared_ptr<OpDumpTask>> opDumptasks;
    {
        const std::lock_guard<std::mutex> mapLock(dumpTaskMapMtx_);
        const auto iter = modelIdToTask_.find(modelId);
        if (iter != modelIdToTask_.end()) {
            for (auto& taskInfo : iter->second) {
                const auto range = dumpTaskMap_.equal_range(taskInfo);
                for (auto item = range.first; item != range.second; ++item) {
                    std::shared_ptr<OpDumpTask> opDumpTask = item->second;
                    opDumptasks.push_back(std::move(opDumpTask));
                }
            }
        }
    }

    for (auto& dumpTask : opDumptasks) {
        dumpTask->UpdateDumpNum();
    }
}

static void DoSplit(const std::string& externStr, std::vector<std::string>& ret, const std::string& delim)
{
    size_t i = 0UL;
    while (i < externStr.size()) {
        const size_t pos = externStr.find(delim, i);
        if (pos != std::string::npos) {
            std::string s = externStr.substr(i, pos - i);
            if (!s.empty()) {
                ret.push_back(std::move(s));
            }
            i = pos + delim.size() - 1UL;
        }
        ++i;
    }
}

static std::vector<std::string> Split(const std::string& str, const std::string& delim)
{
    std::vector<std::string> ret;
    if (!str.empty()) {
        const std::string externStr = str + delim;
        DoSplit(externStr, ret, delim);
    }
    return ret;
}

bool OpDumpTaskManager::MatchAndInsert(const std::string& step, DumpStep& tmpDumpStep) const
{
    // smatch result
    static const std::regex singleStepPatten("(\\s*)(\\d+)(\\s*)");
    static const std::regex intervalStepPatten("((\\s*)(\\d+)(\\s*)){1}(-(\\s*)(\\d+)(\\s*))");
    if (std::regex_match(step, singleStepPatten)) {
        (void)tmpDumpStep.singleStep.insert(static_cast<uint64_t>(std::stoull(step)));
    } else if (std::regex_match(step, intervalStepPatten)) {
        const std::vector<std::string> intervalStepStr = Split(step, "-");
        if (intervalStepStr.size() == INTERNAL_STEP_SIZE) {
            IntervalStep intervalStep;
            intervalStep.start = static_cast<uint64_t>(std::stoull(intervalStepStr[0U]));
            intervalStep.end = static_cast<uint64_t>(std::stoull(intervalStepStr[1U]));
            if (intervalStep.start > intervalStep.end) {
                std::swap(intervalStep.start, intervalStep.end);
            }
            tmpDumpStep.intervalStep.push_back(std::move(intervalStep));
        }
    } else {
        aicpusd_err("invalid step[%s], expected format like \"0|5-10\", please check.", step.c_str());
        return false;
    }
    return true;
}

bool OpDumpTaskManager::GetDumpStepFromString(const std::string& str, DumpStep& dumpStep) const
{
    // split by |, such as "0|5-10"
    aicpusd_info("The step to dump is [%s].", str.c_str());
    const std::vector<std::string> steps = Split(str, "|");
    DumpStep tmpDumpStep;
    for (const auto& step : steps) {
        try {
            if (!MatchAndInsert(step, tmpDumpStep)) {
                return false;
            }
        } catch (std::out_of_range& e) {
            aicpusd_err(
                "out of range of uint64_max[%llu], invalid step[%s], msg[%s], please check.", UINT64_MAX, step.c_str(),
                e.what());
            return false;
        } catch (...) {
            aicpusd_err("invalid step[%s], expected format like \"0|5-10\", please check.", step.c_str());
            return false;
        }
    }
    dumpStep = std::move(tmpDumpStep);
    return true;
}

void OpDumpTaskManager::ClearResource()
{
    const std::lock_guard<std::mutex> mapLock(dumpTaskMapMtx_);
    aicpusd_run_info("clear all resources of data dump");
    dumpTaskMap_.clear();
    modelIdToTask_.clear();
    kfcDumpTaskMap_.clear();
    kfcDumpInfoMap_.clear();
    custDumpTaskMap_.clear();
}

/*
 * 清除资源
 */
void OpDumpTaskManager::ClearKfcDumpTaskInfo(const KfcDumpTask& kfcTaskinfo)
{
    const std::lock_guard<std::mutex> mapLock(kfcDumpTaskMapMtx_);
    if (kfcDumpTaskMap_.find(kfcTaskinfo) != kfcDumpTaskMap_.end()) {
        (void)kfcDumpTaskMap_.erase(kfcTaskinfo);
        aicpusd_info(
            "erase key of dump task map: streamId[%u], taskId[%u], index[%u]", kfcTaskinfo.streamId_,
            kfcTaskinfo.taskId_, kfcTaskinfo.index_);
    }
    if (kfcDumpInfoMap_.find(kfcTaskinfo) != kfcDumpInfoMap_.end()) {
        (void)kfcDumpInfoMap_.erase(kfcTaskinfo);
        aicpusd_info(
            "erase key of dump info map: streamId[%u], taskId[%u], index[%u]", kfcTaskinfo.streamId_,
            kfcTaskinfo.taskId_, kfcTaskinfo.index_);
    }
    TaskInfo taskInfo(kfcTaskinfo.streamId_, kfcTaskinfo.taskId_);
    if (custDumpTaskMap_.find(taskInfo) != custDumpTaskMap_.end()) {
        (void)custDumpTaskMap_.erase(taskInfo);
        aicpusd_info(
            "erase key of cust dump task map: streamId[%u], taskId[%u], index[%u]", kfcTaskinfo.streamId_,
            kfcTaskinfo.taskId_, kfcTaskinfo.index_);
    }
    return;
}

/*
 * 查询是否是aicpu cust dump 任务
 */
bool OpDumpTaskManager::IsCustDumpTask(const uint32_t streamId, const uint32_t taskId)
{
    TaskInfo taskInfo(streamId, taskId);
    const auto iter = custDumpTaskMap_.find(taskInfo);
    if (iter == custDumpTaskMap_.end()) {
        aicpusd_info("Cannot find dump task [streamId:%u, taskId:%u] in cust dump task map.", streamId, taskId);
        return false;
    }
    aicpusd_info("Dump task [streamId:%u, taskId:%u] flag is [%d].", streamId, taskId, iter->second);
    return iter->second;
}

/*
 * 获取是否是aicpu cust dump 任务
 */
int32_t OpDumpTaskManager::SetCustDumpTaskFlag(const uint32_t streamId, const uint32_t taskId, const bool flag)
{
    TaskInfo taskInfo(streamId, taskId);
    custDumpTaskMap_.insert(std::make_pair(taskInfo, flag));
    aicpusd_info("Set dump task [streamId:%u, taskId:%u] flag [%d] in cust dump task map.", streamId, taskId, flag);
    return AICPU_SCHEDULE_OK;
}

/*
 * 构造kfc需要的dump信息映射关系{steamid taskid index, task}
 */
void OpDumpTaskManager::MakeDumpOpInfoforKfc(const KfcDumpTask& taskinfo, std::shared_ptr<OpDumpTask> dumpTask)
{
    const std::lock_guard<std::mutex> mapLock(kfcDumpTaskMapMtx_);
    if (!(dumpTask->IsSupportKfcDump())) {
        aicpusd_info(
            "task does not support kfc statistical dump, streamId[%u], taskId[%u].", taskinfo.streamId_,
            taskinfo.taskId_);
        return;
    }
    kfcDumpTaskMap_.insert(std::make_pair(taskinfo, dumpTask));
    aicpusd_info(
        "Make kfc dump task map, streamId[%u], taskId[%u], index[%u]", taskinfo.streamId_, taskinfo.taskId_,
        taskinfo.index_);
    return;
}
int32_t OpDumpTaskManager::CreateKfcDumpInfo(std::shared_ptr<KfcDumpInfo>& kfcDumpInfoPtr) const
{
    DATADUMP_MAKE_SHARED(kfcDumpInfoPtr = std::make_shared<KfcDumpInfo>(), return AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    return AICPU_SCHEDULE_OK;
}
/*
 * 向kfc提供dump查询信息接口
 */
int32_t OpDumpTaskManager::GetDumpOpTaskDataforKfc(const KfcDumpTask& taskKey, KfcDumpInfo** dumpInfo)
{
    const std::lock_guard<std::mutex> mapLock(kfcDumpTaskMapMtx_);
    aicpusd_info(
        "Get dump info for kfc, streamId[%u], taskId[%u], index[%u].", taskKey.streamId_, taskKey.taskId_,
        taskKey.index_);
    // dumpInfo 是否为空在上层调用处保证
    const auto iter = kfcDumpTaskMap_.find(taskKey);
    if (iter == kfcDumpTaskMap_.end()) {
        aicpusd_err(
            "Cannot find dump task info key for kfc. streamId[%u], taskId[%u], index[%u].", taskKey.streamId_,
            taskKey.taskId_, taskKey.index_);
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    if (iter->second == nullptr) {
        aicpusd_err(
            "Get dump task info failed. streamId[%u], taskId[%u], index[%u]", taskKey.streamId_, taskKey.taskId_,
            taskKey.index_);
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }

    std::shared_ptr<KfcDumpInfo> kfcDumpInfoPtr = nullptr;
    int32_t ret = CreateKfcDumpInfo(kfcDumpInfoPtr);
    if (ret != AICPU_SCHEDULE_OK) {
        aicpusd_err(
            "Create opDumpTask failed streamId[%u], taskId[%u], index[%u]", taskKey.streamId_, taskKey.taskId_,
            taskKey.index_);
        return ret;
    }
    if (kfcDumpInfoPtr == nullptr) {
        aicpusd_err("Allocating memory for KfcDumpInfo object failed");
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    iter->second->GetKfcDumpInfo(kfcDumpInfoPtr);
    kfcDumpInfoMap_.insert(std::make_pair(taskKey, kfcDumpInfoPtr));
    *dumpInfo = kfcDumpInfoPtr.get();
    return AICPU_SCHEDULE_OK;
}

/*
 * 向kfc提供dump数据接口
 */
int32_t OpDumpTaskManager::DumpOpTaskDataforKfc(const KfcDumpTask& taskKey, void* dumpData, uint32_t length) const
{
    aicpusd_info(
        "dump op task data for kfc, length [%u bytes], streamId[%u], taskId[%u], index[%u]", length, taskKey.streamId_,
        taskKey.taskId_, taskKey.index_);
    // dumpData 是否为空在上层调用处保证
    const auto iter = kfcDumpTaskMap_.find(taskKey);
    if (iter == kfcDumpTaskMap_.end()) {
        aicpusd_err(
            "Failed to get dump info for kfc. length [%u bytes], streamId[%u], taskId[%u], index[%u].", length,
            taskKey.streamId_, taskKey.taskId_, taskKey.index_);
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    if (iter->second == nullptr) {
        aicpusd_err(
            "Get dump task failed. length [%u bytes], streamId[%u], taskId[%u], index[%u]", length, taskKey.streamId_,
            taskKey.taskId_, taskKey.index_);
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }
    const std::string filePath = iter->second->GetDumpPath();
    const std::string dumpFilePath = filePath + ".bin";
    const int32_t hostPid = iter->second->GetHostPid();
    const uint32_t deviceId = iter->second->GetDeviceId();
    const std::string opName = iter->second->GetOpName();

    IDE_SESSION ideSession = DumpSessionManager::GetInstance().GetSession(hostPid, deviceId);
    if (ideSession == nullptr) {
        aicpusd_err(
            "op name[%s], call IdeDumpStart failed, path[%s]. length [%u bytes], streamId[%u], taskId[%u], index[%u]",
            opName.c_str(), dumpFilePath.c_str(), length, taskKey.streamId_, taskKey.taskId_, taskKey.index_);
        return AICPU_SCHEDULE_ERROR_DUMP_FAILED;
    }

    return iter->second->Dump(
        dumpFilePath, PtrToPtr<void, char>(dumpData), static_cast<uint64_t>(length), ideSession, true);
}
} // namespace AicpuSchedule