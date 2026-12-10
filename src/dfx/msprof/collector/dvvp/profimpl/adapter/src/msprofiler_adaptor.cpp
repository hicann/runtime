/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "msprofiler_adaptor.h"
#include "command_handle.h"
#include "compute_profiling_manager.h"
#include "prof_api_common.h"
#include "msprofiler_impl.h"
#include "platform/platform.h"
#include "json_parser.h"
#include "msprof_dlog.h"
#include "dyn_prof_mgr.h"
#include "singleton/singleton.h"
#include "prof_reporter_mgr.h"
#include "receive_data.h"
#include "prof_acl_mgr.h"
#include "securec.h"

using namespace Analysis::Dvvp::Common::Platform;
using namespace Msprofiler::Parser;
using namespace Msprof::Engine::Intf;
using namespace Collector::Dvvp::DynProf;
using namespace analysis::dvvp::common::utils;
using namespace analysis::dvvp::common::error;
using namespace Analysis::Dvvp::ProfilerCommon;

extern "C" MSVP_PROF_API int32_t MsprofSetConfig(uint32_t configType, const char* config, size_t configLength)
{
    return Analysis::Dvvp::ProfilerCommon::ProfSetConfig(configType, config, configLength);
}

extern "C" MSVP_PROF_API int32_t MsprofReportData(uint32_t moduleId, uint32_t type, VOID_PTR data, uint32_t len)
{
    return Analysis::Dvvp::ProfilerCommon::ProfReportData(moduleId, type, data, len);
}

extern "C" MSVP_PROF_API int32_t MsprofRegisterCallback(uint32_t moduleId, ProfCommandHandle handle)
{
    if (moduleId == AICPU) {
        return Analysis::Dvvp::ProfilerCommon::ProfAdprofRegisterCallback(moduleId, handle);
    }
    return Analysis::Dvvp::ProfilerCommon::ProfRegisterCallback(moduleId, handle);
}

/* host-side only: excluded from the ascend031 build so the artifact does not grow */
#ifndef ascend031
extern "C" MSVP_PROF_API int32_t MsprofUnRegisterCallback(uint32_t moduleId, ProfCommandHandle handle)
{
    if (handle == nullptr) {
        MSPROF_LOGE("Unregister callback with invalid handle nullptr, module[%u]", moduleId);
        return analysis::dvvp::common::error::PROFILING_FAILED;
    }
    if (moduleId == AICPU) {
        // host-side unregister cannot reach the adprof device-side registry: report failure instead of
        // pretending success, so the caller does not unload a module whose callback is still registered
        MSPROF_LOGE(
            "Unregister callback of module[%s(%u)] is not supported on device side.", ProfGetModuleName(moduleId),
            moduleId);
        return analysis::dvvp::common::error::PROFILING_FAILED;
    }
    return Analysis::Dvvp::ProfilerCommon::ProfUnRegisterCallback(moduleId, handle);
}
#endif

extern "C" MSVP_PROF_API int32_t MsprofRegisterDataCallback(uint32_t type, void* callback)
{
    return Analysis::Dvvp::ProfilerCommon::ProfRegisterDataCallback(type, callback);
}

extern "C" MSVP_PROF_API int32_t MsprofInit(uint32_t dataType, VOID_PTR data, uint32_t dataLen)
{
    // 单例已析构时直接返回，避免访问已析构对象。
    if (analysis::dvvp::common::singleton::Singleton<JsonParser>::destroyed()) {
        return MSPROF_ERROR_NONE;
    }
    JsonParser::instance()->Init(PROF_JSON_PATH);
    if (Platform::instance()->Init() != PROFILING_SUCCESS) {
        return MSPROF_ERROR;
    }
    if (dataType == MSPROF_CTRL_INIT_AICPU) {
        return Analysis::Dvvp::ProfilerCommon::ProfAdprofInit(data, dataLen);
    }
    return Analysis::Dvvp::ProfilerCommon::ProfInit(dataType, data, dataLen);
}

extern "C" MSVP_PROF_API int32_t MsprofStart(uint32_t dataType, const void* data, uint32_t length)
{
    if (dataType == MSPROF_CTRL_INIT_COMPUTE) {
        return ComputeProfilingManager::instance()->Start(data, length);
    }
    return Analysis::Dvvp::ProfilerCommon::ProfConfigStart(dataType, data, length);
}

extern "C" MSVP_PROF_API int32_t MsprofStop(uint32_t dataType, const void* data, uint32_t length)
{
    if (dataType == MSPROF_CTRL_INIT_COMPUTE) {
        return ComputeProfilingManager::instance()->Stop(data, length);
    }
    return Analysis::Dvvp::ProfilerCommon::ProfConfigStop(dataType, data, length);
}

extern "C" MSVP_PROF_API int32_t MsprofNotifySetDevice(uint32_t chipId, uint32_t deviceId, bool isOpen)
{
    // 单例已析构时直接返回，避免访问已析构对象。
    if (analysis::dvvp::common::singleton::Singleton<DynProfMgr>::destroyed()) {
        MSPROF_LOGI("MsprofNotifySetDevice skipped because singleton has been destroyed, devId=%u.", deviceId);
        return MSPROF_ERROR_NONE;
    }
    if (Utils::IsDynProfMode() && !DynProfMgr::instance()->IsProfStarted()) {
        return Analysis::Dvvp::ProfilerCommon::ProfNotifySetDeviceForDynProf(chipId, deviceId, isOpen);
    }
    return Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(chipId, deviceId, isOpen);
}

extern "C" MSVP_PROF_API int32_t MsprofFinalize()
{
    // 单例已析构时直接返回，避免访问已析构对象。
    if (analysis::dvvp::common::singleton::Singleton<Msprofiler::Api::ProfAclMgr>::destroyed()) {
        return MSPROF_ERROR_NONE;
    }
    return Analysis::Dvvp::ProfilerCommon::ProfFinalize();
}

extern "C" MSVP_PROF_API int32_t MsprofSetDeviceIdByGeModelIdx(const uint32_t geModelIdx, const uint32_t deviceId)
{
    return Analysis::Dvvp::ProfilerCommon::ProfSetDeviceIdByGeModelIdx(geModelIdx, deviceId);
}

extern "C" MSVP_PROF_API int32_t MsprofUnsetDeviceIdByGeModelIdx(const uint32_t geModelIdx, const uint32_t deviceId)
{
    return Analysis::Dvvp::ProfilerCommon::ProfUnsetDeviceIdByGeModelIdx(geModelIdx, deviceId);
}

extern "C" MSVP_PROF_API uint64_t ProfGetOpExecutionTime(CONST_VOID_PTR data, uint32_t len, uint32_t index)
{
    return Msprofiler::Api::ProfGetOpExecutionTime(data, len, index);
}

extern "C" MSVP_PROF_API int32_t ProfAclInit(ProfType type, const char* profilerPath, uint32_t length)
{
    JsonParser::instance()->Init(PROF_JSON_PATH);
    if (Platform::instance()->Init() != PROFILING_SUCCESS) {
        return MSPROF_ERROR;
    }
    return Msprofiler::AclApi::ProfInit(type, profilerPath, length);
}

extern "C" MSVP_PROF_API int32_t ProfAclWarmup(ProfType type, PROF_CONFIG_CONST_PTR profilerConfig)
{
    return Msprofiler::AclApi::ProfWarmup(type, profilerConfig);
}

extern "C" MSVP_PROF_API int32_t ProfAclStart(ProfType type, PROF_CONFIG_CONST_PTR profilerConfig)
{
    return Msprofiler::AclApi::ProfStart(type, profilerConfig);
}

extern "C" MSVP_PROF_API int32_t ProfAclStop(ProfType type, PROF_CONFIG_CONST_PTR profilerConfig)
{
    return Msprofiler::AclApi::ProfStop(type, profilerConfig);
}

extern "C" MSVP_PROF_API int32_t ProfAclFinalize(ProfType type) { return Msprofiler::AclApi::ProfFinalize(type); }

extern "C" MSVP_PROF_API int32_t ProfAclSetConfig(aclprofConfigType type, const char* config, size_t configLength)
{
    return Msprofiler::AclApi::ProfSetConfig(type, config, configLength);
}

extern "C" MSVP_PROF_API bool ProfIsInited() { return Msprofiler::Api::ProfAclMgr::instance()->IsInited(); }

extern "C" MSVP_PROF_API int32_t ProfGetResultPath(char* path, uint32_t len)
{
    std::string resultPath = Msprofiler::Api::ProfAclMgr::instance()->GetResultPath();
    if (resultPath.length() >= len) {
        MSPROF_LOGE("Result path buffer too small, need %zu, got %u", resultPath.length(), len);
        return PROFILING_FAILED;
    }
    if (resultPath.empty()) {
        path[0] = '\0';
        return PROFILING_SUCCESS;
    }
    errno_t ret = memcpy_s(path, len, resultPath.c_str(), resultPath.length() + 1);
    if (ret != EOK) {
        MSPROF_LOGE("Failed to copy result path");
        return PROFILING_FAILED;
    }
    return PROFILING_SUCCESS;
}

extern "C" MSVP_PROF_API int32_t
ProfAclSubscribe(ProfType type, uint32_t modelId, const aclprofSubscribeConfig* profSubscribeConfig)
{
    JsonParser::instance()->Init(PROF_JSON_PATH);
    if (Platform::instance()->Init() != PROFILING_SUCCESS) {
        return MSPROF_ERROR;
    }
    return Msprofiler::AclApi::ProfModelSubscribe(type, modelId, profSubscribeConfig);
}

extern "C" MSVP_PROF_API Msprofiler::AclApi::ProfCreateTransportFunc ProfCreateParsertransport()
{
    return Msprofiler::AclApi::CreateParserTransport;
}

extern "C" MSVP_PROF_API void ProfRegisterTransport(Msprofiler::AclApi::ProfCreateTransportFunc callback)
{
    Msprofiler::AclApi::ProfRegisterTransport(callback);
}

extern "C" MSVP_PROF_API int32_t ProfAclUnSubscribe(ProfType type, uint32_t modelId)
{
    return Msprofiler::AclApi::ProfModelUnSubscribe(type, modelId);
}

extern "C" MSVP_PROF_API int32_t ProfOpSubscribe(uint32_t devId, PROFAPI_SUBSCRIBECONFIG_CONST_PTR profSubscribeConfig)
{
    JsonParser::instance()->Init(PROF_JSON_PATH);
    if (Platform::instance()->Init() != PROFILING_SUCCESS) {
        return MSPROF_ERROR;
    }
    return Msprofiler::AclApi::ProfOpSubscribe(devId, static_cast<const aclprofSubscribeConfig*>(profSubscribeConfig));
}

extern "C" MSVP_PROF_API int32_t ProfOpUnSubscribe(uint32_t devId)
{
    return Msprofiler::AclApi::ProfOpUnSubscribe(devId);
}

extern "C" MSVP_PROF_API int32_t ProfAclDrvGetDevNum() { return Msprofiler::AclApi::ProfAclDrvGetDevNum(); }

extern "C" MSVP_PROF_API uint64_t
ProfAclGetOpTime(uint32_t type, CONST_VOID_PTR opInfo, size_t opInfoLen, uint32_t index)
{
    return Msprofiler::AclApi::ProfAclGetOpTime(type, opInfo, opInfoLen, index);
}

extern "C" MSVP_PROF_API size_t ProfAclGetId(ProfType type, CONST_VOID_PTR opInfo, size_t opInfoLen, uint32_t index)
{
    return Msprofiler::AclApi::ProfGetModelId(type, opInfo, opInfoLen, index);
}

extern "C" MSVP_PROF_API int32_t
ProfAclGetOpVal(uint32_t type, CONST_VOID_PTR opInfo, size_t opInfoLen, uint32_t index, VOID_PTR data, size_t len)
{
    return Msprofiler::AclApi::ProfAclGetOpVal(type, opInfo, opInfoLen, index, data, len);
}

extern "C" MSVP_PROF_API const char* ProfAclGetOpAttriVal(
    uint32_t type, const void* opInfo, size_t opInfoLen, uint32_t index, uint32_t attri)
{
    return Msprofiler::AclApi::ProfAclGetOpAttriVal(type, opInfo, opInfoLen, index, attri);
}

extern "C" MSVP_PROF_API int32_t ProfImplReportRegTypeInfo(uint16_t level, uint32_t type, const std::string& typeName)
{
    return Dvvp::Collect::Report::ProfReporterMgr::GetInstance().RegReportTypeInfo(level, type, typeName);
}

extern "C" MSVP_PROF_API int32_t ProfImplReportDataFormat(uint16_t level, uint32_t type, const std::string& dataFormat)
{
    return Dvvp::Collect::Report::ProfReporterMgr::GetInstance().RegReportDataFormat(level, type, dataFormat);
}

extern "C" MSVP_PROF_API uint64_t ProfImplReportGetHashId(const std::string& info)
{
    return Dvvp::Collect::Report::ProfReporterMgr::GetInstance().GetHashId(info);
}

extern "C" MSVP_PROF_API std::string ProfImplReportGetHashInfo(uint64_t hashId)
{
    return Dvvp::Collect::Report::ProfReporterMgr::GetInstance().GetHashInfo(hashId);
}

extern "C" MSVP_PROF_API std::string ProfImplGetOutputPath()
{
    return Msprofiler::Api::ProfAclMgr::instance()->GetOutputPath();
}

extern "C" MSVP_PROF_API bool ProfImplHostFreqIsEnable() { return Platform::instance()->PlatformHostFreqIsEnable(); }

extern "C" MSVP_PROF_API void ProfImplGetImplInfo(ProfImplInfo& info)
{
    return Analysis::Dvvp::ProfilerCommon::ProfGetImplInfo(info);
}

extern "C" MSVP_PROF_API void ProfImplSetApiBatchBufPop(const ProfApiBatchBufPopCallback func)
{
    Msprof::Engine::ReceiveData::apiBatchTryPop_ = func;
}

extern "C" MSVP_PROF_API void ProfImplSetApiBatchBufIndexShift(const ProfApiBatchBufIndexShiftCallback func)
{
    Msprof::Engine::ReceiveData::apiBatchBufferIndexShift_ = func;
}

extern "C" MSVP_PROF_API void ProfImplSetCompactBatchBufPop(const ProfCompactBatchBufPopCallback func)
{
    Msprof::Engine::ReceiveData::compactBatchTryPop_ = func;
}

extern "C" MSVP_PROF_API void ProfImplSetCompactBatchBufIndexShift(const ProfCompactBatchBufIndexShiftCallback func)
{
    Msprof::Engine::ReceiveData::compactBatchBufferIndexShift_ = func;
}

extern "C" MSVP_PROF_API void ProfImplSetAdditionalBatchBufPop(const ProfAdditionalBatchBufPopCallback func)
{
    Msprof::Engine::ReceiveData::additionalBatchTryPop_ = func;
}

extern "C" MSVP_PROF_API void ProfImplSetAdditionalBatchBufIndexShift(
    const ProfAdditionalBatchBufIndexShiftCallback func)
{
    Msprof::Engine::ReceiveData::additionalBatchBufferIndexShift_ = func;
}

extern "C" MSVP_PROF_API void ProfImplIfReportBufEmpty(const ProfReportBufEmptyCallback func)
{
    Msprof::Engine::ReceiveData::reportBufEmpty_ = func;
}

extern "C" MSVP_PROF_API int32_t ProfAclGetCompatibleFeatures(size_t* featuresSize, void** featuresData)
{
    return Msprofiler::AclApi::ProfAclGetCompatibleFeatures(featuresSize, featuresData);
}

extern "C" MSVP_PROF_API int32_t ProfAclGetCompatibleFeaturesV2(size_t* featuresSize, void** featuresData)
{
    return Msprofiler::AclApi::ProfAclGetCompatibleFeaturesV2(featuresSize, featuresData);
}

extern "C" MSVP_PROF_API int ProfAclRegisterDeviceCallback()
{
    return Msprofiler::AclApi::ProfAclRegisterDeviceCallback();
}

extern "C" MSVP_PROF_API void ProfImplSetBatchAddBufPop(const ProfBatchAddBufPopCallback func)
{
    Msprof::Engine::ReceiveData::batchAdditionalTryPop_ = func;
}

extern "C" MSVP_PROF_API void ProfImplSetBatchAddBufIndexShift(const ProfBatchAddBufIndexShiftCallBack func)
{
    Msprof::Engine::ReceiveData::batchAdditionalBufferIndexShift_ = func;
}

extern "C" MSVP_PROF_API int32_t ProfImplGetFeatureIsOn(uint64_t feature)
{
    return Analysis::Dvvp::ProfilerCommon::ProfAdprofGetFeatureIsOn(feature);
}

extern "C" MSVP_PROF_API int32_t ProfImplSubscribeRawData(MsprofRawDataCallback callback)
{
    int32_t ret = Analysis::Dvvp::ProfilerCommon::MsptiSubscribeRawData(callback);
    return ret;
}

extern "C" MSVP_PROF_API int32_t ProfImplUnSubscribeRawData()
{
    int32_t ret = Analysis::Dvvp::ProfilerCommon::MsptiUnSubscribeRawData();
    return ret;
}

extern "C" MSVP_PROF_API void ProfImplSetVarAddBlockBufBatchPop(const ProfVarAddBlockBufPopCallback func)
{
    Msprof::Engine::ReceiveData::varAdditionalTryPop_ = func;
}

extern "C" MSVP_PROF_API void ProfImplSetVarAddBlockBufIndexShift(const ProfVarAddBufIndexShiftCallBack func)
{
    Msprof::Engine::ReceiveData::varAdditionalBufferIndexShift_ = func;
}

extern "C" MSVP_PROF_API int32_t ProfImplSetProfCommand(VOID_PTR command, uint32_t len)
{
    if (static_cast<size_t>(len) != sizeof(ProfCommand) || command == nullptr) {
        MSPROF_LOGE("Invalid command to set");
        return PROFILING_FAILED;
    }
    return ProfSetProfCommand(*reinterpret_cast<ProfCommand*>(command));
}

extern "C" MSVP_PROF_API bool ProfCheckOpSwitch(uint32_t type, const char* op, size_t len)
{
    return Analysis::Dvvp::ProfilerCommon::ProfCheckOpSwitch(type, op, len);
}
