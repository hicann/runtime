/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "dump_manager.h"
#include <thread>
#include <atomic>
#include <cctype>
#include <cinttypes>
#include <map>
#include <algorithm>
#include <cerrno>
#include "str_utils.h"
#include "lib_path.h"
#include "file_utils.h"
#include "log/adx_log.h"
#include "runtime/context.h"
#include "adump_dsmi.h"
#include "common_utils.h"
#include "dump_config_converter.h"
#include "adump_api.h"

namespace Adx {

// AdumpGetDFXInfoAddr chunk
uint64_t* g_dynamicChunk = nullptr;
uint64_t* g_staticChunk = nullptr;
// 031 形态不编译 exception_dumper.cpp（InitArgsExceptionMemory 所在 TU），
// 此处平行定义使能标志以满足 adump_api.cpp 的符号引用；031 侧无人调用
// InitArgsExceptionMemory()，标志恒为 false，等价于改动前 g_dynamicChunk == nullptr 的守卫行为。
std::atomic<bool> g_argsExceptionMemInited{false};

DumpManager::DumpManager() {}

DumpManager& DumpManager::Instance()
{
    static DumpManager instance;
    return instance;
}

void DumpManager::KFCResourceInit() { isKFCInit_ = true; }

int32_t DumpManager::SetDumpConfig(DumpType dumpType, const DumpConfig& dumpConfig)
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    if (dumpType == DumpType::OPERATOR || dumpType == DumpType::OP_OVERFLOW) {
        return dumpSetting_.Init(dumpType, dumpConfig);
    }
    return ADUMP_SUCCESS;
}

int32_t DumpManager::SetDumpConfig(const char* dumpConfigData, size_t dumpConfigSize, const char* dumpConfigPath)
{
    std::lock_guard<std::mutex> lk(resourceMtx2_);
    if ((dumpConfigData == nullptr) || (dumpConfigSize == 0U) || (dumpConfigPath == nullptr)) {
        IDE_LOGE("Set dump config failed. Config data is null or empty.");
        return ADUMP_FAILED;
    }
    DumpConfig dumpConfig;
    DumpDfxConfig dumpDfxConfig;
    DumpType dumpType;
    bool needDump = true;
    DumpConfigConverter converter{dumpConfigData, dumpConfigSize, dumpConfigPath};
    int32_t ret = converter.Convert(dumpType, dumpConfig, needDump, dumpDfxConfig);
    IDE_CTRL_VALUE_FAILED(ret == ADUMP_SUCCESS, return ADUMP_INPUT_FAILED, "Parse dump config failed.");
    if (!needDump) {
        return ADUMP_SUCCESS;
    }

    (void)dumpConfigInfo_.assign(dumpConfigData, dumpConfigSize);
    IDE_LOGI("Dump config info set: addr=%p, size=%zu", dumpConfigInfo_.data(), dumpConfigInfo_.size());
    ret = SetDumpConfig(dumpType, dumpConfig);
    if (ret != ADUMP_SUCCESS) {
        IDE_LOGE("Enable dump config failed, config=%s", dumpConfigInfo_.c_str());
        dumpConfigInfo_.clear();
        return ret;
    }
    IDE_LOGI("Enable dump config success, dumpType=%s", DumpConfigConverter::DumpTypeToStr(dumpType).c_str());
    for (auto& item : enableCallbackFunc_) {
        IDE_LOGI("Start to enable dump config for module[%u].", item.first);
        HandleDumpEvent(item.first, DumpEnableAction::ENABLE);
    }
    return ADUMP_SUCCESS;
}

int32_t DumpManager::UnSetDumpConfig()
{
    std::lock_guard<std::mutex> lk(resourceMtx2_);
    DumpConfig config;
    config.dumpStatus = ADUMP_DUMP_STATUS_SWITCH_OFF;
    for (const auto dumpType : {DumpType::OPERATOR, DumpType::OP_OVERFLOW}) {
        if (IsEnableDump(dumpType)) {
            const auto ret = SetDumpConfig(dumpType, config);
            IDE_CTRL_VALUE_FAILED(
                ret == ADUMP_SUCCESS, return ADUMP_FAILED, "Disable dump config failed, dumpType=%s",
                DumpConfigConverter::DumpTypeToStr(dumpType).c_str());
            IDE_LOGI("Disable dump config success, dumpType=%s", DumpConfigConverter::DumpTypeToStr(dumpType).c_str());
        }
    }
    for (auto& item : disableCallbackFunc_) {
        IDE_LOGI("Start to disable dump config for module[%u].", item.first);
        HandleDumpEvent(item.first, DumpEnableAction::DISABLE);
    }
    dumpConfigInfo_.clear();
    return ADUMP_SUCCESS;
}

std::string DumpManager::GetBinName() const { return ""; }

bool DumpManager::CheckBinValidation() { return false; }

bool DumpManager::IsEnableDump(DumpType dumpType)
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    if (dumpType == DumpType::OPERATOR) {
        return dumpSetting_.GetDumpStatus();
    } else if (dumpType == DumpType::OP_OVERFLOW) {
        return dumpSetting_.GetDumpDebugStatus();
    } else {
        IDE_LOGW("Dump type is not support, dumpType=%s", DumpConfigConverter::DumpTypeToStr(dumpType).c_str());
    }
    return false;
}

int32_t DumpManager::DumpOperator(
    const std::string& opType, const std::string& opName, const std::vector<TensorInfo>& tensors, rtStream_t stream)
{
    UNUSED(opType);
    UNUSED(opName);
    UNUSED(tensors);
    UNUSED(stream);
    return ADUMP_SUCCESS;
}

int32_t DumpManager::DumpOperatorV2(
    const std::string& opType, const std::string& opName, const std::vector<TensorInfoV2>& tensors, rtStream_t stream)
{
    UNUSED(opType);
    UNUSED(opName);
    UNUSED(tensors);
    UNUSED(stream);
    return ADUMP_SUCCESS;
}

int32_t DumpManager::DumpOperatorWithCfg(
    const std::string& opType, const std::string& opName, const std::vector<TensorInfo>& tensors, aclrtStream stream,
    const DumpCfg& dumpCfg)
{
    UNUSED(opType);
    UNUSED(opName);
    UNUSED(tensors);
    UNUSED(stream);
    UNUSED(dumpCfg);
    return ADUMP_SUCCESS;
}

int32_t DumpManager::RegisterExceptionDumpCallback(ExceptionDumpCallback callback)
{
    UNUSED(callback);
    return ADUMP_SUCCESS;
}

int32_t DumpManager::UnregisterExceptionDumpCallback(ExceptionDumpCallback callback)
{
    UNUSED(callback);
    return ADUMP_SUCCESS;
}

void DumpManager::AddExceptionOp(const OperatorInfo& opInfo) { UNUSED(opInfo); }

void DumpManager::AddExceptionOpV2(const OperatorInfoV2& opInfo) { UNUSED(opInfo); }

int32_t DumpManager::DelExceptionOp(uint32_t deviceId, uint32_t streamId)
{
    UNUSED(deviceId);
    UNUSED(streamId);
    return ADUMP_SUCCESS;
}

std::vector<TensorInfoV2> DumpManager::ConvertTensorInfoToDumpTensorV2(const std::vector<TensorInfo>& tensorInfos) const
{
    std::vector<TensorInfoV2> tensors;
    tensors.reserve(tensorInfos.size());
    for (const auto& tensorInfo : tensorInfos) {
        TensorInfoV2 tensor = {};
        ConvertTensorInfo(tensorInfo, tensor);
        tensors.emplace_back(tensor);
    }
    return tensors;
}

void DumpManager::ConvertTensorInfo(const TensorInfo& tensorInfo, TensorInfoV2& tensor) const
{
    tensor.dataType = tensorInfo.dataType;
    tensor.format = tensorInfo.format;
    tensor.placement = tensorInfo.placement;
    tensor.tensorAddr = tensorInfo.tensorAddr;
    tensor.tensorSize = tensorInfo.tensorSize;
    tensor.type = tensorInfo.type;
    tensor.addrType = tensorInfo.addrType;
    tensor.argsOffSet = tensorInfo.argsOffSet;
    std::vector<int64_t> shape = tensorInfo.shape;
    for (auto dim : shape) {
        tensor.shape.emplace_back(static_cast<uint64_t>(dim));
    }
    std::vector<int64_t> originShape = tensorInfo.originShape;
    for (auto dim : originShape) {
        tensor.originShape.emplace_back(static_cast<uint64_t>(dim));
    }
}

void DumpManager::ConvertOperatorInfo(const OperatorInfo& opInfo, OperatorInfoV2& operatorInfoV2) const
{
    operatorInfoV2.agingFlag = opInfo.agingFlag;
    operatorInfoV2.taskId = opInfo.taskId;
    operatorInfoV2.streamId = opInfo.streamId;
    operatorInfoV2.deviceId = opInfo.deviceId;
    operatorInfoV2.contextId = opInfo.contextId;
    operatorInfoV2.opType = opInfo.opType;
    operatorInfoV2.opName = opInfo.opName;
    operatorInfoV2.tensorInfos = ConvertTensorInfoToDumpTensorV2(opInfo.tensorInfos);
    operatorInfoV2.deviceInfos = opInfo.deviceInfos;
    operatorInfoV2.additionalInfo = opInfo.additionalInfo;
}

uint64_t DumpManager::AdumpGetDumpSwitch()
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    return dumpSetting_.GetDumpSwitch();
}

DumpSetting DumpManager::GetDumpSetting() const { return dumpSetting_; }

const char* DumpManager::GetDataDumpPath()
{
    std::lock_guard<std::mutex> lk(resourceMtx_);
    return dumpSetting_.GetDumpCPath();
}

int32_t DumpManager::RegisterCallback(uint32_t moduleId, AdumpCallback enableFunc, AdumpCallback disableFunc)
{
    if (enableFunc == nullptr) {
        IDE_LOGE("Register callback failed: enableFunc is null for module %u", moduleId);
        return ADUMP_FAILED;
    }

    if (disableFunc == nullptr) {
        IDE_LOGE("Register callback failed: disableFunc is null for module %u", moduleId);
        return ADUMP_FAILED;
    }
    std::lock_guard<std::mutex> lk(resourceMtx2_);
    enableCallbackFunc_[moduleId] = enableFunc;
    disableCallbackFunc_[moduleId] = disableFunc;
    IDE_LOGI("Registered callback for module %u", moduleId);
    return HandleDumpEvent(moduleId, DumpEnableAction::AUTO);
}

int32_t DumpManager::HandleDumpEvent(uint32_t moduleId, DumpEnableAction action)
{
    IDE_LOGI("RegisterCallback HandleDumpEvent start for module %u", moduleId);
    uint64_t dumpSwitch = 0;
    {
        std::lock_guard<std::mutex> lk(resourceMtx_);
        dumpSwitch = dumpSetting_.GetDumpSwitch();
    }
    auto callbackFunc = disableCallbackFunc_[moduleId];
    if (action == DumpEnableAction::ENABLE) {
        callbackFunc = enableCallbackFunc_[moduleId];
    }
    if (action == DumpEnableAction::AUTO) {
        if (dumpConfigInfo_.data() == nullptr || dumpConfigInfo_.size() == 0U) {
            IDE_LOGW("Config data is null or empty. Not trigger HandleDumpEvent. ");
            return ADUMP_SUCCESS;
        }
        if (dumpSwitch > 0U) {
            callbackFunc = enableCallbackFunc_[moduleId];
        }
    }

    if (!callbackFunc) {
        IDE_LOGE("No registered callback for module %u", moduleId);
        return ADUMP_FAILED;
    }

    IDE_LOGI("HandleDumpEvent callbackFunc start for module [%u]", moduleId);
    IDE_LOGI("HandleDumpEvent callbackFunc switch [%" PRIu64 "]", dumpSwitch);
    IDE_LOGI(
        "HandleDumpEvent callbackFunc Dump config info: addr=%p, size=%zu", dumpConfigInfo_.data(),
        dumpConfigInfo_.size());
    int32_t result = callbackFunc(dumpSwitch, dumpConfigInfo_.data(), dumpConfigInfo_.size());
    IDE_LOGI("callbackFunc returned: %d", result);
    return result;
}

} // namespace Adx