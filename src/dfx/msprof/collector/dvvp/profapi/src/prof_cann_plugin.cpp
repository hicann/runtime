/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "prof_cann_plugin.h"
#include <cstdlib>
#include <dlfcn.h>
#include <mutex>
#include "prof_acl_plugin.h"
#include "prof_compute_injection_impl.h"
#include "prof_tx_plugin.h"
#include "prof_mstx_plugin.h"
#include "msprof_dlog.h"
#include "errno/error_code.h"
#include "prof_api.h"
#include "utils/utils.h"
#include "securec.h"

using namespace analysis::dvvp::common::error;
using namespace analysis::dvvp::common::utils;

namespace ProfAPI {
#if (defined(_WIN32) || defined(_WIN64) || defined(_MSC_VER))
const std::string MSPROFILER_LIB_PATH = "libmsprofiler.dll";
#else
const std::string MSPROFILER_LIB_PATH = "libprofimpl.so";
#endif
const std::string PROFILER_SAMPLE_CONFIG_ENV = "PROFILER_SAMPLECONFIG";

struct ProfSetDevPara {
    uint32_t chipId;
    uint32_t deviceId;
    bool isOpen;
};

#define LOAD_MSPROF_API(api, hanle, func, name)           \
    do {                                                  \
        api = reinterpret_cast<func>(dlsym(hanle, name)); \
    } while (0)

ProfCannPlugin::ProfCannPlugin() : injectionState_(std::make_unique<InjectionState>()) {}

InjectionState& ProfCannPlugin::GetInjectionState() { return *injectionState_; }

ProfCannPlugin::~ProfCannPlugin()
{
    ProfResetInjectionState();
    void* handle = msProfLibHandle_.load(std::memory_order_acquire);
    if (handle != nullptr) {
        dlclose(handle);
    }
    ProfUnInitReportBuf();
}

/**
 * @name  ProfApiInit
 * @brief load prof plugin
 * @param type    [IN] Init type
 * @param data    [IN] Init parameters
 * @param dataLen [IN] parameters length
 * @return void
 */
void ProfCannPlugin::ProfApiInit()
{
    void* handle = msProfLibHandle_.load(std::memory_order_acquire);
    if (handle == nullptr) {
        void* loadedHandle = dlopen(MSPROFILER_LIB_PATH.c_str(), RTLD_LAZY | RTLD_NODELETE);
        if (loadedHandle != nullptr) {
            if (msProfLibHandle_.compare_exchange_strong(
                    handle, loadedHandle, std::memory_order_acq_rel, std::memory_order_acquire)) {
                handle = loadedHandle;
            } else {
                dlclose(loadedHandle);
            }
        }
    }
    if (handle != nullptr) {
        PthreadOnce(&profApiLoadFlag_, []() -> void { ProfCannPlugin::instance()->LoadProfApi(); });
    } else {
        MSPROF_LOGW("Unable to open MSPROF API from %s, return code: %s\n", MSPROFILER_LIB_PATH.c_str(), dlerror());
    }
    return;
}

void ProfCannPlugin::LoadProfApi()
{
    LoadProfCoreApi();
    LoadProfReportApi();
    LoadProfBufferApi();
    LoadProfRawDataApi();
    LoadProfExtendedApi();
    LoadProfInfo();
    LoadProftxApiInit(msProfLibHandle_);
    ProfAclPlugin::instance()->ProfAclApiInit(msProfLibHandle_);
}

void ProfCannPlugin::LoadProfCoreApi()
{
    LOAD_MSPROF_API(profInit_, msProfLibHandle_, ProfInitFunc, "MsprofInit");
    LOAD_MSPROF_API(profStart_, msProfLibHandle_, ProfStartFunc, "MsprofStart");
    LOAD_MSPROF_API(profStop_, msProfLibHandle_, ProfStopFunc, "MsprofStop");
    LOAD_MSPROF_API(profSetConfig_, msProfLibHandle_, ProfSetConfigFunc, "MsprofSetConfig");
    LOAD_MSPROF_API(profRegisterCallback_, msProfLibHandle_, ProfRegisterCallbackFunc, "MsprofRegisterCallback");
#ifndef ascend031
    LOAD_MSPROF_API(profUnRegisterCallback_, msProfLibHandle_, ProfUnRegisterCallbackFunc, "MsprofUnRegisterCallback");
#endif
    LOAD_MSPROF_API(profReportData_, msProfLibHandle_, ProfReportDataFunc, "MsprofReportData");
    LOAD_MSPROF_API(profGetPath_, msProfLibHandle_, ProfGetPathFunc, "ProfImplGetOutputPath");
    LOAD_MSPROF_API(profSetDeviceId_, msProfLibHandle_, ProfSetDeviceIdFunc, "MsprofSetDeviceIdByGeModelIdx");
    LOAD_MSPROF_API(profNotifySetDevice_, msProfLibHandle_, ProfNotifySetDeviceFunc, "MsprofNotifySetDevice");
    LOAD_MSPROF_API(profFinalize_, msProfLibHandle_, ProfFinalizeFunc, "MsprofFinalize");
    LOAD_MSPROF_API(profUnSetDeviceId_, msProfLibHandle_, ProfSetDeviceIdFunc, "MsprofUnsetDeviceIdByGeModelIdx");
    LOAD_MSPROF_API(profHostFreqIsEnable_, msProfLibHandle_, ProfHostFreqIsEnableFunc, "ProfImplHostFreqIsEnable");
    LOAD_MSPROF_API(profGetImplInfo_, msProfLibHandle_, ProfGetImplInfoFunc, "ProfImplGetImplInfo");
}

void ProfCannPlugin::LoadProfReportApi()
{
    LOAD_MSPROF_API(profReportRegTypeInfo_, msProfLibHandle_, ProfReportRegTypeInfoFunc, "ProfImplReportRegTypeInfo");
    LOAD_MSPROF_API(
        profReportRegDataFormat_, msProfLibHandle_, ProfReportRegDataFormatFunc, "ProfImplReportDataFormat");
    LOAD_MSPROF_API(profReportGetHashId_, msProfLibHandle_, ProfReportGetHashIdFunc, "ProfImplReportGetHashId");
    LOAD_MSPROF_API(profReportGetHashInfo_, msProfLibHandle_, ProfReportGetHashInfoFunc, "ProfImplReportGetHashInfo");
}

void ProfCannPlugin::LoadProfBufferApi()
{
    LOAD_MSPROF_API(profApiBatchBufPop_, msProfLibHandle_, ProfApiBatchBufPopFunc, "ProfImplSetApiBatchBufPop");
    LOAD_MSPROF_API(
        profApiBatchBufIndexShift_, msProfLibHandle_, ProfApiBatchBufIndexShiftFunc,
        "ProfImplSetApiBatchBufIndexShift");
    LOAD_MSPROF_API(
        profCompactBatchBufPop_, msProfLibHandle_, ProfCompactBatchBufPopFunc, "ProfImplSetCompactBatchBufPop");
    LOAD_MSPROF_API(
        profCompactBatchBufIndexShift_, msProfLibHandle_, ProfCompactBatchBufIndexShiftFunc,
        "ProfImplSetCompactBatchBufIndexShift");
    LOAD_MSPROF_API(
        profAdditionalBatchBufPop_, msProfLibHandle_, ProfAdditionalBatchBufPopFunc,
        "ProfImplSetAdditionalBatchBufPop");
    LOAD_MSPROF_API(
        profAdditionalBatchBufIndexShift_, msProfLibHandle_, ProfAdditionalBatchBufIndexShiftFunc,
        "ProfImplSetAdditionalBatchBufIndexShift");
    LOAD_MSPROF_API(profReportBufEmpty_, msProfLibHandle_, ProfReportBufEmptyFunc, "ProfImplIfReportBufEmpty");
    LOAD_MSPROF_API(
        profAdditionalBufPush_, msProfLibHandle_, ProfAdditionalBufPushFunc, "ProfImplSetAdditionalBufPush");
    LOAD_MSPROF_API(profMarkEx_, msProfLibHandle_, ProfMarkExFunc, "ProfImplSetMarkEx");
    LOAD_MSPROF_API(profSetStreamIdentity_, msProfLibHandle_, ProfSetStreamIdentityFunc, "ProfImplSetStreamIdentity");
    if (profSetStreamIdentity_ == nullptr) {
        MSPROF_LOGW(
            "Unable to load api[ProfImplSetStreamIdentity] from %s. Only raw stream handles will be recorded.",
            MSPROFILER_LIB_PATH.c_str());
    }
    LOAD_MSPROF_API(profBatchAddBufPop_, msProfLibHandle_, ProfBatchAddBufPopFunc, "ProfImplSetBatchAddBufPop");
    LOAD_MSPROF_API(
        profBatchAddBufIndexShift_, msProfLibHandle_, ProfBatchAddBufIndexShiftFunc,
        "ProfImplSetBatchAddBufIndexShift");
    LOAD_MSPROF_API(profGetFeatureIsOn_, msProfLibHandle_, ProfGetFeatureIsOnFunc, "ProfImplGetFeatureIsOn");
}

void ProfCannPlugin::LoadProfRawDataApi()
{
    LOAD_MSPROF_API(
        profImplInitMstxInjection_, msProfLibHandle_, ProfImplInitMstxInjectionFunc, "ProfImplInitMstxInjection");
    LOAD_MSPROF_API(profSubscribeRawData_, msProfLibHandle_, ProfSubscribeRawDataFunc, "ProfImplSubscribeRawData");
    LOAD_MSPROF_API(
        profUnSubscribeRawData_, msProfLibHandle_, ProfUnSubscribeRawDataFunc, "ProfImplUnSubscribeRawData");
    LOAD_MSPROF_API(
        profRegisterDataCallback_, msProfLibHandle_, ProfRegisterDataCallbackFunc, "MsprofRegisterDataCallback");
}

void ProfCannPlugin::LoadProfExtendedApi()
{
    LOAD_MSPROF_API(
        profVarAddBlockBufPop_, msProfLibHandle_, ProfVarAddBlockBufPopFunc, "ProfImplSetVarAddBlockBufBatchPop");
    LOAD_MSPROF_API(
        profVarAddBlockBufIndexShift_, msProfLibHandle_, ProfVarAddBufIndexShiftFunc,
        "ProfImplSetVarAddBlockBufIndexShift");
    LOAD_MSPROF_API(profSetProfCommand_, msProfLibHandle_, ProfSetCommandFunc, "ProfImplSetProfCommand");
    LOAD_MSPROF_API(profCheckOpSwitch_, msProfLibHandle_, ProfCheckOpSwitchFunc, "ProfCheckOpSwitch");
}

void ProfCannPlugin::LoadProfInfo()
{
    if (profRegisterCallback_ != nullptr) {
        for (const auto& model : ProfPlugin::moduleCallbacks_) {
            for (const auto& handle : model.second) {
                profRegisterCallback_(model.first, handle);
            }
        }
    }

    if (profSetDeviceId_ != nullptr) {
        for (const auto& corres : deviceIdMaps_) {
            profSetDeviceId_(corres.first, corres.second);
        }
    }

    if (profNotifySetDevice_ != nullptr) {
        for (const auto& device : deviceStates_) {
            profNotifySetDevice_(device.first & 0xFFFFFFFFULL, device.first >> 32ULL, device.second);
        }
    }
}

int32_t ProfCannPlugin::ProfSetProfCommand(VOID_PTR command, uint32_t len)
{
    ProfApiInit();
    if (profSetProfCommand_ != nullptr) {
        return profSetProfCommand_(command, len);
    } else {
        MSPROF_LOGW("MSPROF API Has Not Been Loaded!");
    }
    return PROFILING_FAILED;
}

void ProfCannPlugin::ProfNotifyCachedDevice()
{
    if (atlsSetDevice_ == nullptr) {
        return;
    }
    std::map<uint64_t, bool> deviceStatesCopy;
    {
        const std::lock_guard<std::mutex> lock(cachedDeviceStateMutex_);
        deviceStatesCopy = cachedDeviceStates_;
    }
    for (const auto& device : deviceStatesCopy) {
        ProfSetDevPara para;
        para.chipId = static_cast<uint32_t>(device.first & 0xFFFFFFFFU);
        para.deviceId = static_cast<uint32_t>(device.first >> 32);
        para.isOpen = device.second;
        atlsSetDevice_(reinterpret_cast<VOID_PTR>(&para), sizeof(ProfSetDevPara));
    }
}

int32_t ProfCannPlugin::RegisterProfileCallbackForAtls(int32_t callbackType, VOID_PTR callback)
{
    auto ret = PROFILING_SUCCESS;
    switch (callbackType) {
        case PROFILE_REPORT_API_C_CALLBACK:
            atlsReportApi_ = reinterpret_cast<decltype(atlsReportApi_)>(callback);
            break;
        case PROFILE_REPORT_EVENT_C_CALLBACK:
            atlsReportEvent_ = reinterpret_cast<decltype(atlsReportEvent_)>(callback);
            break;
        case PROFILE_REPORT_REG_TYPE_INFO_C_CALLBACK:
            atlsReportRegTypeInfo_ = reinterpret_cast<decltype(atlsReportRegTypeInfo_)>(callback);
            break;
        case PROFILE_REPORT_REG_DATA_FORMAT_C_CALLBACK:
            break;
        case PROFILE_REPORT_GET_HASH_ID_C_CALLBACK:
            atlsReportGetHashId_ = reinterpret_cast<decltype(atlsReportGetHashId_)>(callback);
            break;
        case PROFILE_HOST_FREQ_IS_ENABLE_C_CALLBACK:
            atlsHostFreqIsEnable_ = reinterpret_cast<decltype(atlsHostFreqIsEnable_)>(callback);
            break;
        case PROFILE_DEVICE_STATE_C_CALLBACK:
            atlsSetDevice_ = reinterpret_cast<decltype(atlsSetDevice_)>(callback);
            ProfNotifyCachedDevice();
            break;
        default:
            ret = PROFILING_FAILED;
            break;
    }
    return ret;
}

int32_t ProfCannPlugin::RegisterProfileCallback(int32_t callbackType, VOID_PTR callback, uint32_t /* len */)
{
    MSPROF_EVENT("RegisterProfileCallback, callback type is %d", callbackType);
    auto ret = PROFILING_SUCCESS;
    switch (callbackType) {
        case PROFILE_CTRL_CALLBACK:
        case PROFILE_DEVICE_STATE_CALLBACK:
        case PROFILE_REPORT_API_CALLBACK:
        case PROFILE_REPORT_EVENT_CALLBACK:
        case PROFILE_REPORT_REG_TYPE_INFO_CALLBACK:
        case PROFILE_REPORT_REG_DATA_FORMAT_CALLBACK:
        case PROFILE_REPORT_GET_HASH_ID_CALLBACK:
        case PROFILE_HOST_FREQ_IS_ENABLE_CALLBACK:
            MSPROF_LOGI("Register type %d for atls msprof just returns success", callbackType);
            break;
        case PROFILE_REPORT_COMPACT_CALLBACK:
            atlsReportCompactInfo_ = reinterpret_cast<decltype(atlsReportCompactInfo_)>(callback);
            break;
        case PROFILE_REPORT_ADDITIONAL_CALLBACK:
            atlsReportAdditionalInfo_ = reinterpret_cast<decltype(atlsReportAdditionalInfo_)>(callback);
            break;
        default:
            ret = RegisterProfileCallbackForAtls(callbackType, callback);
            break;
    }

    return ret;
}

/**
 * @name  ProfInitReportBufSize
 * @brief Select report buffer size
 */
size_t ProfCannPlugin::ProfInitReportBufSize(uint32_t type)
{
    if (type == MSPROF_CTRL_INIT_PURE_CPU) {
        return HOST_API_RING_BUFF_CAPACITY;
    }

    ProfImplInfo info;
    info.profType = type;
    info.sysFreeRam = 0;
    info.profInitFlag = true;
    if (profGetImplInfo_ != nullptr) {
        ProfGetImplInfo(info);
        if (!info.profInitFlag) {
            return 0;
        }
    }

    size_t expectBuffer = HOST_MIN_RING_BUFF_CAPACITY;
    for (size_t loopBuffer = HOST_MIN_RING_BUFF_CAPACITY; loopBuffer <= HOST_MAX_RING_BUFF_CAPACITY;) {
        if (loopBuffer * HOST_NEG_RING_BUFF_PERCENT > info.sysFreeRam) {
            break;
        }
        expectBuffer = loopBuffer;
        loopBuffer *= HOST_CARDINALITY_RING_BUFF;
    }

    return expectBuffer;
}

/**
 * @name  ProfInitReportBuf
 * @brief Based on sys free ram, init three report buffer
 */
void ProfCannPlugin::ProfInitReportBuf(uint32_t type)
{
    // Compute suitable ring buffer
    size_t expectBuffer = ProfInitReportBufSize(type);
    if (expectBuffer == 0) {
        MSPROF_LOGI("Report buffer does not need to be initialized.");
        return;
    }
    // Init report buffer by dynamic expectBuffer
    const size_t apiBufferSize =
        (expectBuffer < HOST_API_RING_BUFF_CAPACITY) ? expectBuffer : HOST_API_RING_BUFF_CAPACITY;
    const size_t compactBufferSize =
        (expectBuffer < HOST_COM_RING_BUFF_CAPACITY) ? expectBuffer : HOST_COM_RING_BUFF_CAPACITY;
    const size_t additionalBufferSize =
        (expectBuffer < HOST_ADD_RING_BUFF_CAPACITY) ? expectBuffer : HOST_ADD_RING_BUFF_CAPACITY;
    apiBuffer_.Init(apiBufferSize, "api_event");
    compactBuffer_.Init(compactBufferSize, "compact");
    additionalBuffer_.Init(additionalBufferSize, "additional");

    variableAdditionalBuffer_.Init("variable");

    // Register try pop function to libprofimpl.so
    ProfRegisterFunc(REPORT_API_BATCH_POP, reinterpret_cast<VOID_PTR>(TryBatchPopApiBuf));
    ProfRegisterFunc(REPORT_API_BATCH_INDEX_SHIFT, reinterpret_cast<VOID_PTR>(TryBatchPopApiBufIndexShift));
    ProfRegisterFunc(REPORT_COMPACT_BATCH_POP, reinterpret_cast<VOID_PTR>(TryBatchPopCompactBuf));
    ProfRegisterFunc(REPORT_COMPACT_BATCH_INDEX_SHIFT, reinterpret_cast<VOID_PTR>(TryBatchPopCompactBufIndexShift));
    ProfRegisterFunc(REPORT_ADDITIONAL_BATCH_POP, reinterpret_cast<VOID_PTR>(TryBatchPopAdditionalBuf));
    ProfRegisterFunc(
        REPORT_ADDITIONAL_BATCH_INDEX_SHIFT, reinterpret_cast<VOID_PTR>(TryBatchPopAdditionalBufIndexShift));
    ProfRegisterFunc(REPORT_BUF_EMPTY, reinterpret_cast<VOID_PTR>(IsReportBufEmpty));

    ProfRegisterFunc(REPORT_VARIABLE_ADDITIONAL_POP, reinterpret_cast<VOID_PTR>(TryPopVariableAdditionalBuf));
    ProfRegisterFunc(REPORT_VARIABLE_ADDITIONAL_INDEX_SHIFT, reinterpret_cast<VOID_PTR>(TryIndexShiftVariableAddBuf));
}

/**
 * @name  ProfUnInitReportBuf
 * @brief Uninit three report buffer in libprofapi.so
 */
void ProfCannPlugin::ProfUnInitReportBuf()
{
    // UnInit report buffer before finalize
    apiBuffer_.UnInit();
    compactBuffer_.UnInit();
    additionalBuffer_.UnInit();
    batchAdditionalBuffer_.UnInit();
    variableAdditionalBuffer_.UnInit();
}

/**
 * @name  ProfTxInit
 * @brief Init runtime plugin and register function to MsprofTxManager
 */
void ProfCannPlugin::ProfTxInit()
{
    auto* const runtimePlugin = ProfRuntimePlugin::instance();
    if (runtimePlugin->RuntimeApiInit() != PROFILING_SUCCESS) {
        return;
    }
    // Register try push function to libprofimpl.so for tx
    ProfRegisterFunc(REPORT_ADDITIONAL_PUSH, reinterpret_cast<VOID_PTR>(TryPushAdditionalBuf));
    ProfRegisterFunc(PROF_MARK_EX, reinterpret_cast<VOID_PTR>(TryMarkEx));
    if (profSetStreamIdentity_ != nullptr) {
        profSetStreamIdentity_(runtimePlugin->GetStreamIdentityCallback());
    }

    // enable msprof mstx functions
    if (profImplInitMstxInjection_ != nullptr) {
        profImplInitMstxInjection_(ProfRegisterMstxFunc);
    }
}

int32_t ProfCannPlugin::ProfInit(uint32_t type, void* data, uint32_t dataLen)
{
    std::unique_lock<std::mutex> envLock(envMutex_);
    ProfApiInit();
    if (type == MSPROF_CTRL_INIT_AICPU) {
        ProfInitDevReportBuf();
    } else {
        ProfInitReportBuf(type);
        ProfTxInit();
    }
    if (profInit_ != nullptr) {
        return profInit_(type, data, dataLen);
    } else {
        MSPROF_LOGW("MSPROF API Has Not Been Loaded!");
    }
    return 0;
}

int32_t ProfCannPlugin::ProfStart(uint32_t dataType, const void* data, uint32_t length)
{
    std::unique_lock<std::mutex> envLock(envMutex_);
    ProfApiInit();
#ifndef ascend031
    if (dataType == MSPROF_CTRL_INIT_COMPUTE && SyncComputeDataCallback() != PROFILING_SUCCESS) {
        return PROFILING_FAILED;
    }
#endif
    ProfInitReportBuf(dataType);
    ProfTxInit();
    if (profStart_ != nullptr) {
        return profStart_(dataType, data, length);
    } else {
        MSPROF_LOGW("MSPROF API Has Not Been Loaded!");
    }
    return 0;
}

int32_t ProfCannPlugin::ProfStop(uint32_t dataType, const void* data, uint32_t length)
{
    if (profStop_ != nullptr) {
        int32_t ret = profStop_(dataType, data, length);
        ProfUnInitReportBuf();
        return ret;
    }
    return 0;
}

int32_t ProfCannPlugin::ProfSetConfig(uint32_t configType, const char* config, size_t configLength)
{
    if (profSetConfig_ != nullptr) {
        return profSetConfig_(configType, config, configLength);
    }
    return 0;
}

int32_t ProfCannPlugin::ProfRegisterCallback(uint32_t moduleId, ProfCommandHandle handle)
{
    if (handle == nullptr) {
        MSPROF_LOGE("Register callback with invalid handle nullptr, module[%u]", moduleId);
        return -1;
    }
    if (profRegisterCallback_ != nullptr) {
        MSPROF_LOGI("Register module[%s(%u)] callback with handle.", ProfGetModuleName(moduleId), moduleId);
        profRegisterCallback_(moduleId, handle);
    } else {
        MSPROF_LOGI("Register module[%s(%u)] callback.", ProfGetModuleName(moduleId), moduleId);
        const std::unique_lock<std::mutex> lock(ProfPlugin::callbackMutex_);
        auto it = ProfPlugin::moduleCallbacks_.find(moduleId);
        if (it != ProfPlugin::moduleCallbacks_.cend()) {
            ProfPlugin::moduleCallbacks_[moduleId].insert(handle);
        } else {
            ProfPlugin::moduleCallbacks_.insert(std::make_pair(moduleId, std::set<ProfCommandHandle>{handle}));
        }
    }
    return 0;
}

/* host-side only: excluded from the ascend031 build so libprofapi.so does not grow */
#ifndef ascend031
int32_t ProfCannPlugin::ProfUnRegisterCallback(uint32_t moduleId, ProfCommandHandle handle)
{
    if (handle == nullptr) {
        MSPROF_LOGE("Unregister callback with invalid handle nullptr, module[%u]", moduleId);
        return -1;
    }
    if (profUnRegisterCallback_ != nullptr) {
        MSPROF_LOGI("Unregister module[%s(%u)] callback with handle.", ProfGetModuleName(moduleId), moduleId);
        const int32_t ret = profUnRegisterCallback_(moduleId, handle);
        if (ret != 0) {
            // the local fallback entry below is still cleaned; only the profiler-lib side result is reported
            MSPROF_LOGE(
                "Unregister module[%s(%u)] callback failed in profiler lib, ret:%d.", ProfGetModuleName(moduleId),
                moduleId, ret);
        }
    } else {
        MSPROF_LOGI("Unregister module[%s(%u)] callback.", ProfGetModuleName(moduleId), moduleId);
    }
    // callbacks registered before the profiler lib was loaded live in the local table; always drop the
    // matching entry so a later lib re-load does not replay an already unregistered callback
    const std::unique_lock<std::mutex> lock(ProfPlugin::callbackMutex_);
    auto it = ProfPlugin::moduleCallbacks_.find(moduleId);
    if (it == ProfPlugin::moduleCallbacks_.cend() || it->second.erase(handle) == 0) {
        if (profUnRegisterCallback_ == nullptr) {
            MSPROF_EVENT(
                "Module[%s(%u)] callback was not registered, nothing to unregister.", ProfGetModuleName(moduleId),
                moduleId);
        }
        return 0;
    }
    if (it->second.empty()) {
        ProfPlugin::moduleCallbacks_.erase(it);
    }
    return 0;
}
#endif

int32_t ProfCannPlugin::ProfReportData(uint32_t moduleId, uint32_t type, void* data, uint32_t len)
{
    if (profReportData_ != nullptr) {
        return profReportData_(moduleId, type, data, len);
    }
    return 0;
}

/**
 * @name  ProfReportApi
 * @brief push api data to apiBuffer_
 * @param [in] agingFlag : if need age
 * @param [in] api: data using MsprofApi struct
 * @return MSPROF_ERROR_UNINITIALIZE
           MSPROF_ERROR_NONE
 */
int32_t ProfCannPlugin::ProfReportApi(uint32_t agingFlag, const MsprofApi* api)
{
    if (atlsReportApi_ != nullptr) {
        return atlsReportApi_(agingFlag, api);
    }
    return apiBuffer_.BatchPush(agingFlag, api, sizeof(MsprofApi));
}

/**
 * @name  ProfReportEvent
 * @brief push event data to apiBuffer_
 * @param [in] agingFlag : if need age
 * @param [in] event: data using MsprofEvent struct
 * @return MSPROF_ERROR_UNINITIALIZE
           MSPROF_ERROR_NONE
 */
int32_t ProfCannPlugin::ProfReportEvent(uint32_t agingFlag, const MsprofEvent* event)
{
    if (atlsReportEvent_ != nullptr) {
        return atlsReportEvent_(agingFlag, event);
    }
    return apiBuffer_.BatchPush(agingFlag, reinterpret_cast<const MsprofApi*>(event), sizeof(MsprofApi));
}

/**
 * @name  ProfReportCompactInfo
 * @brief push compact data to compactBuffer_
 * @param [in] agingFlag : if need age
 * @param [in] data: data using MsprofCompactInfo struct
 * @return MSPROF_ERROR_UNINITIALIZE
           MSPROF_ERROR_NONE
 */
int32_t ProfCannPlugin::ProfReportCompactInfo(uint32_t agingFlag, const VOID_PTR data, uint32_t len)
{
    if (atlsReportCompactInfo_ != nullptr) {
        return atlsReportCompactInfo_(agingFlag, data, len);
    }
    return compactBuffer_.BatchPush(agingFlag, reinterpret_cast<const MsprofCompactInfo*>(data), len);
}

/**
 * @name  ProfReportAdditionalInfo
 * @brief push additional data to additionalBuffer_
 * @param [in] agingFlag : if need age
 * @param [in] data: data using MsprofAdditionalInfo struct
 * @return MSPROF_ERROR_UNINITIALIZE
           MSPROF_ERROR_NONE
 */
int32_t ProfCannPlugin::ProfReportAdditionalInfo(uint32_t agingFlag, const VOID_PTR data, uint32_t length)
{
    if (atlsReportAdditionalInfo_ != nullptr) {
        return atlsReportAdditionalInfo_(agingFlag, data, length);
    }
    if (length > MAX_VARIABLE_DATA_LENGTH) {
        MSPROF_LOGE("Additional info length exceeds the maximum");
        return PROFILING_FAILED;
    }
    if (length > STANDARD_ADDITIONAL_INFO_LENGTH) {
        char* info = reinterpret_cast<char*>(data);
        return variableAdditionalBuffer_.BatchPush(info, length);
    } else {
        MsprofAdditionalInfo* info = static_cast<MsprofAdditionalInfo*>(data);
        if (info->level == MSPROF_REPORT_AICPU_LEVEL) {
            return batchAdditionalBuffer_.BatchPush(info, length);
        } else if (length == sizeof(MsprofAdditionalInfo)) {
            return additionalBuffer_.BatchPush(agingFlag, data, sizeof(MsprofAdditionalInfo));
        } else if (length < offsetof(MsprofAdditionalInfo, data)) {
            MSPROF_LOGE(
                "Additional info length is invalid, length=%u, length should not be less than %zu.", length,
                offsetof(MsprofAdditionalInfo, data));
            return PROFILING_FAILED;
        } else {
            MsprofAdditionalInfo tempInfo;
            errno_t err = memcpy_s(&tempInfo, sizeof(tempInfo), data, length);
            if (err != EOK) {
                MSPROF_LOGE("Memcpy failed in ProfReportAdditionalInfo, err=%d.", err);
                return PROFILING_FAILED;
            }
            const size_t paddingSize = sizeof(tempInfo) - length;
            err = memset_s(reinterpret_cast<char*>(&tempInfo) + length, paddingSize, 0, paddingSize);
            if (err != EOK) {
                MSPROF_LOGE("Memset failed in ProfReportAdditionalInfo, err=%d.", err);
                return PROFILING_FAILED;
            }
            return additionalBuffer_.BatchPush(agingFlag, &tempInfo, sizeof(MsprofAdditionalInfo));
        }
    }
}

/**
 * @name  ProfIfReportBufEmpty
 * @brief check if report buffer empty
 * @return true  : report buffer is empty
           false : report buffer is not empty
 */
bool ProfCannPlugin::ProfIfReportBufEmpty()
{
    static uint32_t cnt = 0;
    int printFreq = 10;
    if ((cnt++) % printFreq == 0) {
        MSPROF_LOGD(
            "apiBuffer_:%zu compactBuffer_:%zu additionalBuffer_:%zu batchAdditionalBuffer_:%zu \
            variableAdditionalBuffer_:%zu",
            apiBuffer_.GetUsedSize(), compactBuffer_.GetUsedSize(), additionalBuffer_.GetUsedSize(),
            batchAdditionalBuffer_.GetUsedSize(), variableAdditionalBuffer_.GetUsedSize());
    }
    if (apiBuffer_.GetUsedSize() == 0 && compactBuffer_.GetUsedSize() == 0 && additionalBuffer_.GetUsedSize() == 0 &&
        batchAdditionalBuffer_.GetUsedSize() == 0 && variableAdditionalBuffer_.GetUsedSize() == 0) {
        return true;
    }

    return false;
}

void* ProfCannPlugin::ProfReportBufBatchPop(uint32_t aging, size_t& popSize, bool popForce, MsprofApi* /*tag*/)
{
    return apiBuffer_.BatchPop(aging, popSize, popForce);
}

void* ProfCannPlugin::ProfReportBufBatchPop(uint32_t aging, size_t& popSize, bool popForce, MsprofCompactInfo* /*tag*/)
{
    return compactBuffer_.BatchPop(aging, popSize, popForce);
}

void* ProfCannPlugin::ProfReportBufBatchPop(
    uint32_t aging, size_t& popSize, bool popForce, MsprofAdditionalInfo* /*tag*/)
{
    return additionalBuffer_.BatchPop(aging, popSize, popForce);
}

void ProfCannPlugin::ProfReportBufBatchPopIndexShift(void* popPtr, const size_t popSize, MsprofApi* /*tag*/)
{
    apiBuffer_.BatchPopBufferIndexShift(popPtr, popSize);
}

void ProfCannPlugin::ProfReportBufBatchPopIndexShift(void* popPtr, const size_t popSize, MsprofCompactInfo* /*tag*/)
{
    compactBuffer_.BatchPopBufferIndexShift(popPtr, popSize);
}

void ProfCannPlugin::ProfReportBufBatchPopIndexShift(void* popPtr, const size_t popSize, MsprofAdditionalInfo* /*tag*/)
{
    additionalBuffer_.BatchPopBufferIndexShift(popPtr, popSize);
}

/**
 * @name  ProfVarBlockBufBatchPop
 * @brief pop from variableAdditionalBuffer_
 */
void* ProfCannPlugin::ProfVarBlockBufBatchPop(size_t& popSize) { return variableAdditionalBuffer_.BatchPop(popSize); }

/**
 * @name  ProfVarAddBufIndexShift
 * @brief pop from variableAdditionalBuffer_
 */
void ProfCannPlugin::ProfVarAddBufIndexShift(void* popPtr, const size_t popSize)
{
    return variableAdditionalBuffer_.BatchPopBufferIndexShift(popPtr, popSize);
}

/**
 * @name  ProfRegisterFunc
 * @brief Register report function to impl
 */
void ProfCannPlugin::ProfRegisterFunc(uint32_t type, VOID_PTR func)
{
    switch (type) {
        case REPORT_API_BATCH_POP:
            if (profApiBatchBufPop_ != nullptr) {
                profApiBatchBufPop_(reinterpret_cast<ProfApiBatchBufPopCallback>(func));
            }
            break;
        case REPORT_API_BATCH_INDEX_SHIFT:
            if (profApiBatchBufIndexShift_ != nullptr) {
                profApiBatchBufIndexShift_(reinterpret_cast<ProfApiBatchBufIndexShiftCallback>(func));
            }
            break;
        case REPORT_COMPACT_BATCH_POP:
            if (profCompactBatchBufPop_ != nullptr) {
                profCompactBatchBufPop_(reinterpret_cast<ProfCompactBatchBufPopCallback>(func));
            }
            break;
        case REPORT_COMPACT_BATCH_INDEX_SHIFT:
            if (profCompactBatchBufIndexShift_ != nullptr) {
                profCompactBatchBufIndexShift_(reinterpret_cast<ProfCompactBatchBufIndexShiftCallback>(func));
            }
            break;
        case REPORT_ADDITIONAL_BATCH_POP:
            if (profAdditionalBatchBufPop_ != nullptr) {
                profAdditionalBatchBufPop_(reinterpret_cast<ProfAdditionalBatchBufPopCallback>(func));
            }
            break;
        case REPORT_ADDITIONAL_BATCH_INDEX_SHIFT:
            if (profAdditionalBatchBufIndexShift_ != nullptr) {
                profAdditionalBatchBufIndexShift_(reinterpret_cast<ProfAdditionalBatchBufIndexShiftCallback>(func));
            }
            break;
        case REPORT_BUF_EMPTY:
            if (profReportBufEmpty_ != nullptr) {
                profReportBufEmpty_(reinterpret_cast<ProfReportBufEmptyCallback>(func));
            }
            break;
        case REPORT_ADDITIONAL_PUSH:
            if (profAdditionalBufPush_ != nullptr) {
                profAdditionalBufPush_(reinterpret_cast<ProfAdditionalBufPushCallback>(func));
            }
            break;
        case PROF_MARK_EX:
            if (profMarkEx_ != nullptr) {
                profMarkEx_(reinterpret_cast<ProfMarkExCallback>(func));
            }
            break;
        case REPORT_ADPROF_POP:
            if (profBatchAddBufPop_ != nullptr) {
                profBatchAddBufPop_(reinterpret_cast<ProfBatchAddBufPopCallback>(func));
            }
            break;
        case REPORT_ADPROF_INDEX_SHIFT:
            if (profBatchAddBufIndexShift_ != nullptr) {
                profBatchAddBufIndexShift_(reinterpret_cast<ProfBatchAddBufIndexShiftCallBack>(func));
            }
            break;
        case REPORT_VARIABLE_ADDITIONAL_POP:
            if (profVarAddBlockBufPop_ != nullptr) {
                profVarAddBlockBufPop_(reinterpret_cast<ProfVarAddBlockBufPopCallback>(func));
            }
            break;
        case REPORT_VARIABLE_ADDITIONAL_INDEX_SHIFT:
            if (profVarAddBlockBufIndexShift_ != nullptr) {
                profVarAddBlockBufIndexShift_(reinterpret_cast<ProfVarAddBufIndexShiftCallBack>(func));
            }
            break;
        default:
            MSPROF_LOGE("Invalid register type");
            break;
    }
}

int32_t ProfCannPlugin::ProfReportRegTypeInfo(uint16_t level, uint32_t typeId, const char* typeName, size_t len)
{
    if (atlsReportRegTypeInfo_ != nullptr) {
        (void)atlsReportRegTypeInfo_(level, typeId, typeName, len);
    }
    if (profReportRegTypeInfo_ != nullptr) {
        (void)profReportRegTypeInfo_(level, typeId, std::string(typeName, len));
    }
    return 0;
}

int32_t ProfCannPlugin::ProfReportRegDataFormat(uint16_t level, uint32_t typeId, const char* dataFormat, size_t len)
{
    if (profReportRegDataFormat_ != nullptr) {
        return profReportRegDataFormat_(level, typeId, std::string(dataFormat, len));
    }
    return 0;
}

uint64_t ProfCannPlugin::ProfReportGetHashId(const char* info, size_t len)
{
    uint64_t hashId = 0;
    if (atlsReportGetHashId_ != nullptr) {
        hashId = atlsReportGetHashId_(info, len);
    }
    if (profReportGetHashId_ != nullptr) {
        hashId = profReportGetHashId_(std::string(info, len));
    }
    return hashId;
}

char* ProfCannPlugin::ProfReportGetHashInfo(const uint64_t hashId)
{
    static std::string hashInfo = "";
    if (profReportGetHashInfo_ != nullptr) {
        hashInfo = profReportGetHashInfo_(hashId);
    }
    return const_cast<char*>(hashInfo.c_str());
}

char* ProfCannPlugin::profGetPath()
{
    static std::string path = "";
    if (profGetPath_ != nullptr) {
        path = profGetPath_();
    }
    return const_cast<char*>(path.c_str());
}

int32_t ProfCannPlugin::ProfSetDeviceIdByGeModelIdx(const uint32_t geModelIdx, const uint32_t deviceId)
{
    if (profSetDeviceId_ != nullptr) {
        return profSetDeviceId_(geModelIdx, deviceId);
    } else {
        const std::unique_lock<std::mutex> lock(deviceMapsMutex_);
        deviceIdMaps_.insert(std::make_pair(geModelIdx, deviceId));
    }
    return 0;
}

int32_t ProfCannPlugin::ProfUnSetDeviceIdByGeModelIdx(const uint32_t geModelIdx, const uint32_t deviceId)
{
    if (profUnSetDeviceId_ != nullptr) {
        return profUnSetDeviceId_(geModelIdx, deviceId);
    } else {
        const std::unique_lock<std::mutex> lock(deviceMapsMutex_);
        const auto it = deviceIdMaps_.find(geModelIdx);
        if (it != deviceIdMaps_.end()) {
            deviceIdMaps_.erase(it);
        }
    }
    return 0;
}

bool ProfCannPlugin::ProfCheckCommandLine()
{
    std::unique_lock<std::mutex> envLock(envMutex_);
    // if command line mode, init profiling before notify
    static CHAR_PTR envPtr = nullptr;
    MM_SYS_GET_ENV(MM_ENV_PROFILER_SAMPLECONFIG, envPtr);
    if (envPtr == nullptr) {
        return false;
    }

    MSPROF_LOGI("Get profiler sample config in notify process, init prof api.");
    static bool initFlag = false;
    if (!initFlag) {
        ProfApiInit();
        ProfInitReportBuf(MSPROF_CTRL_INIT_ACL_ENV);
        ProfTxInit();
    }
    return true;
}

int32_t ProfCannPlugin::ProfNotifySetDevice(uint32_t chipId, uint32_t deviceId, bool isOpen)
{
    {
        const std::unique_lock<std::mutex> lock(cachedDeviceStateMutex_);
        uint64_t id = chipId;
        id |= (static_cast<uint64_t>(deviceId) << 32ULL);
        cachedDeviceStates_[id] = isOpen;
    }
    if (atlsSetDevice_ != nullptr) {
        ProfSetDevPara para;
        para.chipId = chipId;
        para.deviceId = deviceId;
        para.isOpen = isOpen;
        atlsSetDevice_(reinterpret_cast<VOID_PTR>(&para), sizeof(ProfSetDevPara));
    }

    if (profNotifySetDevice_ != nullptr) {
        return profNotifySetDevice_(chipId, deviceId, isOpen);
    } else if (isOpen && ProfCheckCommandLine()) {
        if (profNotifySetDevice_ != nullptr) {
            return profNotifySetDevice_(chipId, deviceId, isOpen);
        }
    } else {
        uint64_t id = chipId;
        id |= (static_cast<uint64_t>(deviceId) << 32ULL);
        const std::unique_lock<std::mutex> lock(deviceStateMutex_);
        deviceStates_[id] = isOpen;
    }
    return 0;
}

int32_t ProfCannPlugin::ProfSetStepInfo(const uint64_t indexId, const uint16_t tagId, void* const stream)
{
    if (ProfAPI::ProfRuntimePlugin::instance()->RuntimeApiInit() != PROFILING_SUCCESS) {
        MSPROF_LOGE("Failed to execute RuntimeApiInit.");
        return PROFILING_FAILED;
    }
    const uint64_t modelId = 0xFFFFFFFFU;
    // GeProfInfoType::kStepInfo
    const uint32_t geStepInfoApiType = 65542U;
    const auto beginTime = MsprofSysCycleTime();
    rtError_t ret = ProfAPI::ProfRuntimePlugin::instance()->ProfMarkEx(indexId, modelId, tagId, stream);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }
    const auto endTime = MsprofSysCycleTime();
    return ReportApiInfo(beginTime, endTime, static_cast<uint64_t>(tagId), geStepInfoApiType);
}

int32_t ProfCannPlugin::ReportApiInfo(
    const uint64_t beginTime, const uint64_t endTime, const uint64_t itemId, const uint32_t apiType)
{
    MsprofApi apiInfo{};
    BuildApiInfo({beginTime, endTime}, apiType, itemId, apiInfo);
    const int32_t ret = MsprofReportApi(true, &apiInfo);
    if (ret == PROFILING_FAILED) {
        MSPROF_LOGE(
            "MsprofReportApi interface handle Failed, beginTime is %u, endTime is %u, itemId is %u, apiType is %u",
            beginTime, endTime, itemId, apiType);
        return PROFILING_FAILED;
    }
    return PROFILING_SUCCESS;
}

void ProfCannPlugin::BuildApiInfo(
    const std::pair<uint64_t, uint64_t>& profTime, const uint32_t apiType, const uint64_t itemId, MsprofApi& api)
{
    api.itemId = itemId;
    api.beginTime = profTime.first;
    api.endTime = profTime.second;
    api.type = apiType;
    api.level = MSPROF_REPORT_NODE_LEVEL;
    thread_local const auto tid = mmGetTid();
    api.threadId = static_cast<uint32_t>(tid);
}

int32_t ProfCannPlugin::ProfFinalize()
{
    if (profFinalize_ != nullptr) {
        const int32_t ret = profFinalize_();
        ProfUnInitReportBuf();
        return ret;
    }
    return 0;
}

bool ProfCannPlugin::ProfHostFreqIsEnable()
{
    if (atlsHostFreqIsEnable_ != nullptr) {
        return atlsHostFreqIsEnable_() != 0;
    }
    if (profHostFreqIsEnable_ != nullptr) {
        return profHostFreqIsEnable_();
    }
    return false;
}

void ProfCannPlugin::ProfGetImplInfo(ProfImplInfo& info)
{
    if (profGetImplInfo_ != nullptr) {
        profGetImplInfo_(info);
    }
}

void* TryBatchPopApiBuf(uint32_t aging, size_t& popSize, bool popForce)
{
    return ProfAPI::ProfCannPlugin::instance()->ProfReportBufBatchPop(
        aging, popSize, popForce, static_cast<MsprofApi*>(nullptr));
}

void TryBatchPopApiBufIndexShift(void* popPtr, const size_t popSize)
{
    ProfAPI::ProfCannPlugin::instance()->ProfReportBufBatchPopIndexShift(
        popPtr, popSize, static_cast<MsprofApi*>(nullptr));
}

void* TryBatchPopCompactBuf(uint32_t aging, size_t& popSize, bool popForce)
{
    return ProfAPI::ProfCannPlugin::instance()->ProfReportBufBatchPop(
        aging, popSize, popForce, static_cast<MsprofCompactInfo*>(nullptr));
}

void TryBatchPopCompactBufIndexShift(void* popPtr, const size_t popSize)
{
    ProfAPI::ProfCannPlugin::instance()->ProfReportBufBatchPopIndexShift(
        popPtr, popSize, static_cast<MsprofCompactInfo*>(nullptr));
}

void* TryBatchPopAdditionalBuf(uint32_t aging, size_t& popSize, bool popForce)
{
    return ProfAPI::ProfCannPlugin::instance()->ProfReportBufBatchPop(
        aging, popSize, popForce, static_cast<MsprofAdditionalInfo*>(nullptr));
}

void TryBatchPopAdditionalBufIndexShift(void* popPtr, const size_t popSize)
{
    ProfAPI::ProfCannPlugin::instance()->ProfReportBufBatchPopIndexShift(
        popPtr, popSize, static_cast<MsprofAdditionalInfo*>(nullptr));
}

/**
 * @name  IsReportBufEmpty
 * @brief Static function check if report buffer empty
 */
bool IsReportBufEmpty() { return ProfAPI::ProfCannPlugin::instance()->ProfIfReportBufEmpty(); }

int32_t TryPushAdditionalBuf(uint32_t aging, const VOID_PTR data, uint32_t len)
{
    return ProfAPI::ProfCannPlugin::instance()->ProfReportAdditionalInfo(aging, data, len);
}

int32_t TryMarkEx(uint64_t indexId, uint64_t modelId, uint16_t tagId, VOID_PTR stm)
{
    return ProfAPI::ProfRuntimePlugin::instance()->ProfMarkEx(indexId, modelId, tagId, stm);
}

/**
 * @name  TryPopVariableAdditionalBuf
 * @brief Static function to try pop from variableAdditionalBuffer_
 */
void* TryPopVariableAdditionalBuf(size_t& popSize)
{
    return ProfAPI::ProfCannPlugin::instance()->ProfVarBlockBufBatchPop(popSize);
}

void TryIndexShiftVariableAddBuf(void* popPtr, const size_t popSize)
{
    ProfAPI::ProfCannPlugin::instance()->ProfVarAddBufIndexShift(popPtr, popSize);
}

/********************** devprof interface **********************/
void ProfCannPlugin::ProfInitDevReportBuf()
{
    batchAdditionalBuffer_.Init("adprof");
    ProfRegisterFunc(REPORT_ADPROF_POP, reinterpret_cast<VOID_PTR>(TryPopAdprofBuf));
    ProfRegisterFunc(REPORT_ADPROF_INDEX_SHIFT, reinterpret_cast<VOID_PTR>(TryIndexShiftAdprofBuf));
}

int32_t ProfCannPlugin::ProfReportBatchAdditionalInfo(uint32_t agingFlag, const VOID_PTR data, uint32_t len)
{
    UNUSED(agingFlag);
    return batchAdditionalBuffer_.BatchPush(static_cast<const MsprofAdditionalInfo*>(data), len);
}

size_t ProfCannPlugin::ProfGetBatchReportMaxSize(uint32_t type)
{
    if (type == MSPROF_BATCH_ADDITIONAL_INFO) {
        static size_t maxReportBatchSize = 131072; // 512 * sizeof(MsprofAdditionalInfo)
        return maxReportBatchSize;
    }

    MSPROF_LOGW("Unable to get batch report size of type: %u", type);
    return 0;
}

void* ProfCannPlugin::ProfBatchAddBufPop(size_t& popSize, bool popForce)
{
    return batchAdditionalBuffer_.BatchPop(popSize, popForce);
}

void ProfCannPlugin::ProfBatchAddBufIndexShift(void* popPtr, const size_t popSize)
{
    return batchAdditionalBuffer_.BatchPopBufferIndexShift(popPtr, popSize);
}

int32_t ProfCannPlugin::ProfAdprofCheckFeatureIsOn(uint64_t feature) const
{
    if (profGetFeatureIsOn_ != nullptr) {
        return profGetFeatureIsOn_(feature);
    }
    return 0;
}

int32_t ProfCannPlugin::ProfSubscribeRawData(MsprofRawDataCallback callback) const
{
    if (profSubscribeRawData_ != nullptr) {
        return profSubscribeRawData_(callback);
    }
    MSPROF_LOGW("profSubscribeRawData_ is null");
    return 0;
}

int32_t ProfCannPlugin::ProfUnSubscribeRawData() const
{
    if (profUnSubscribeRawData_ != nullptr) {
        return profUnSubscribeRawData_();
    }
    MSPROF_LOGW("profUnSubscribeRawData_ is null");
    return 0;
}

void ProfCannPlugin::ProfResetInjectionState()
{
    auto& state = GetInjectionState();
    void* aclToolHandle = state.aclToolHandle.exchange(nullptr, std::memory_order_acq_rel);
    state.setInjectionFunc.store(nullptr, std::memory_order_release);
    state.getInjectionFunc.store(nullptr, std::memory_order_release);
    state.hookInitFunc.store(nullptr, std::memory_order_release);
    state.injectionEnabled.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(state.dataCallbackMutex);
        state.pendingDataCallbackType = 0;
        state.pendingDataCallback = nullptr;
        state.pendingDataCallbackReady = false;
    }
    if (aclToolHandle != nullptr) {
        dlclose(aclToolHandle);
    }
}

bool ProfCannPlugin::ProfCheckOpSwitch(uint32_t type, const char* op, size_t len)
{
    if (profCheckOpSwitch_ != nullptr) {
        return profCheckOpSwitch_(type, op, len);
    }
    return false;
}

void* TryPopAdprofBuf(size_t& popSize, bool popForce)
{
    return ProfAPI::ProfCannPlugin::instance()->ProfBatchAddBufPop(popSize, popForce);
}

void TryIndexShiftAdprofBuf(void* popPtr, const size_t popSize)
{
    ProfAPI::ProfCannPlugin::instance()->ProfBatchAddBufIndexShift(popPtr, popSize);
}
} // namespace ProfAPI
