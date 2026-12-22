/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef PROF_CANN_PLUGIN_H
#define PROF_CANN_PLUGIN_H
#include <atomic>
#include <vector>
#include <map>
#include <functional>
#include <memory>
#include "singleton/singleton.h"
#include "prof_plugin.h"
#include "prof_utils.h"
#include "queue/host_report_buffer.h"
#include "queue/block_buffer.h"
#include "queue/variable_block_buffer.h"
#include "prof_report_api.h"
#include "prof_runtime_plugin.h"
#include "prof_common.h"

namespace ProfAPI {
using namespace analysis::dvvp::common::queue;
constexpr char MS_PROF_API_INIT_PROF[] = "msProfInit";
constexpr int ADDITIONAL_INFO_BODY_LENGTH = 232;
constexpr int STANDARD_ADDITIONAL_INFO_LENGTH = 256;
constexpr int MAX_VARIABLE_DATA_LENGTH = 65536;

using ProfInitFunc = int32_t (*)(uint32_t type, void* data, uint32_t dataLen);
using ProfStartFunc = int32_t (*)(uint32_t dataType, const void* data, uint32_t length);
using ProfStopFunc = int32_t (*)(uint32_t dataType, const void* data, uint32_t length);
using ProfSetConfigFunc = int32_t (*)(uint32_t configType, const char* config, size_t configLength);
using ProfRegisterCallbackFunc = int32_t (*)(uint32_t moduleId, ProfCommandHandle handle);
/* host-side only: excluded from the ascend031 build so libprofapi.so does not grow */
#ifndef ascend031
using ProfUnRegisterCallbackFunc = int32_t (*)(uint32_t moduleId, ProfCommandHandle handle);
#endif
using ProfReportDataFunc = int32_t (*)(uint32_t moduleId, uint32_t type, void* data, uint32_t len);
using ProfSetDeviceIdFunc = int32_t (*)(const uint32_t geModelIdx, const uint32_t deviceId);
using ProfNotifySetDeviceFunc = int32_t (*)(uint32_t chipId, uint32_t deviceId, bool isOpen);
using ProfFinalizeFunc = int32_t (*)();
using ProfGetImplInfoFunc = void (*)(ProfImplInfo& info);
using ProfApiBatchBufPopFunc = void (*)(const ProfApiBatchBufPopCallback func);
using ProfApiBatchBufIndexShiftFunc = void (*)(const ProfApiBatchBufIndexShiftCallback func);
using ProfCompactBatchBufPopFunc = void (*)(const ProfCompactBatchBufPopCallback func);
using ProfCompactBatchBufIndexShiftFunc = void (*)(const ProfCompactBatchBufIndexShiftCallback func);
using ProfAdditionalBatchBufPopFunc = void (*)(const ProfAdditionalBatchBufPopCallback func);
using ProfAdditionalBatchBufIndexShiftFunc = void (*)(const ProfAdditionalBatchBufIndexShiftCallback func);
using ProfReportBufEmptyFunc = void (*)(const ProfReportBufEmptyCallback func);
using ProfAdditionalBufPushFunc = void (*)(const ProfAdditionalBufPushCallback func);
using ProfMarkExFunc = void (*)(const ProfMarkExCallback func);
using ProfSetStreamIdentityFunc = void (*)(const ProfStreamIdentityCallback func);
using ProfBatchAddBufPopFunc = void* (*)(const ProfBatchAddBufPopCallback func);
using ProfBatchAddBufIndexShiftFunc = void (*)(const ProfBatchAddBufIndexShiftCallBack func);
using ProfGetFeatureIsOnFunc = int32_t (*)(uint64_t feature);
using ProfImplInitMstxInjectionFunc = void (*)(const ProfRegisterMstxFuncCallback func);
using ProfSubscribeRawDataFunc = int32_t (*)(MsprofRawDataCallback callback);
using ProfUnSubscribeRawDataFunc = int32_t (*)();
using ProfRegisterDataCallbackFunc = int32_t (*)(uint32_t type, void* callback);

using ProfVarAddBlockBufPopFunc = void* (*)(const ProfVarAddBlockBufPopCallback func);
using ProfVarAddBufIndexShiftFunc = void* (*)(const ProfVarAddBufIndexShiftCallBack func);

using ProfSetCommandFunc = int32_t (*)(VOID_PTR command, uint32_t len);
using ProfCheckOpSwitchFunc = bool (*)(uint32_t type, const char* op, size_t len);

struct InjectionState;

class ProfCannPlugin : public ProfPlugin, public analysis::dvvp::common::singleton::Singleton<ProfCannPlugin> {
public:
    ProfCannPlugin();
    void ProfApiInit();

    int32_t ProfInit(uint32_t type, void* data, uint32_t dataLen) override;
    int32_t ProfStart(uint32_t dataType, const void* data, uint32_t length) override;
    int32_t ProfStop(uint32_t dataType, const void* data, uint32_t length) override;
    int32_t ProfSetConfig(uint32_t configType, const char* config, size_t configLength) override;
    int32_t ProfRegisterCallback(uint32_t moduleId, ProfCommandHandle handle) override;
#ifndef ascend031
    int32_t ProfUnRegisterCallback(uint32_t moduleId, ProfCommandHandle handle);
#endif
    int32_t ProfReportData(uint32_t moduleId, uint32_t type, void* data, uint32_t len) override;
    int32_t ProfReportApi(uint32_t agingFlag, const MsprofApi* api) override;
    int32_t ProfReportEvent(uint32_t agingFlag, const MsprofEvent* event) override;
    int32_t ProfReportCompactInfo(uint32_t agingFlag, const VOID_PTR data, uint32_t len) override;
    int32_t ProfReportAdditionalInfo(uint32_t agingFlag, const VOID_PTR data, uint32_t length) override;
    int32_t ProfReportRegTypeInfo(uint16_t level, uint32_t typeId, const char* typeName, size_t len) override;
    int32_t ProfReportRegDataFormat(uint16_t level, uint32_t typeId, const char* dataFormat, size_t len) override;
    uint64_t ProfReportGetHashId(const char* info, size_t len) override;
    char* ProfReportGetHashInfo(const uint64_t hashId) override;
    char* profGetPath() override;
    int32_t ProfSetDeviceIdByGeModelIdx(const uint32_t geModelIdx, const uint32_t deviceId) override;
    int32_t ProfUnSetDeviceIdByGeModelIdx(const uint32_t geModelIdx, const uint32_t deviceId) override;
    int32_t ProfNotifySetDevice(uint32_t chipId, uint32_t deviceId, bool isOpen) override;
    int32_t ProfSetStepInfo(const uint64_t indexId, const uint16_t tagId, void* const stream) override;
    int32_t ReportApiInfo(
        const uint64_t beginTime, const uint64_t endTime, const uint64_t itemId, const uint32_t apiType);
    void BuildApiInfo(
        const std::pair<uint64_t, uint64_t>& profTime, const uint32_t apiType, const uint64_t itemId, MsprofApi& api);
    int32_t ProfFinalize() override;
    bool ProfHostFreqIsEnable() override;
    void ProfGetImplInfo(ProfImplInfo& info);
    size_t ProfInitReportBufSize(uint32_t type);
    void ProfInitReportBuf(uint32_t type = 0);
    void ProfUnInitReportBuf();
    bool ProfIfReportBufEmpty();
    void* ProfReportBufBatchPop(uint32_t aging, size_t& popSize, bool popForce, MsprofApi* /*tag*/);
    void* ProfReportBufBatchPop(uint32_t aging, size_t& popSize, bool popForce, MsprofCompactInfo* /*tag*/);
    void* ProfReportBufBatchPop(uint32_t aging, size_t& popSize, bool popForce, MsprofAdditionalInfo* /*tag*/);
    void ProfReportBufBatchPopIndexShift(void* popPtr, const size_t popSize, MsprofApi* /*tag*/);
    void ProfReportBufBatchPopIndexShift(void* popPtr, const size_t popSize, MsprofCompactInfo* /*tag*/);
    void ProfReportBufBatchPopIndexShift(void* popPtr, const size_t popSize, MsprofAdditionalInfo* /*tag*/);
    void ProfTxInit();
    bool ProfCheckCommandLine();

    void* ProfVarBlockBufBatchPop(size_t& popSize);
    void ProfVarAddBufIndexShift(void* popPtr, const size_t popSize);

    // devprof
    int32_t ProfReportBatchAdditionalInfo(uint32_t agingFlag, const VOID_PTR data, uint32_t len) override;
    size_t ProfGetBatchReportMaxSize(uint32_t type) override;
    void* ProfBatchAddBufPop(size_t& popSize, bool popForce);
    void ProfBatchAddBufIndexShift(void* popPtr, const size_t popSize);
    void ProfInitDevReportBuf();
    int32_t ProfAdprofCheckFeatureIsOn(uint64_t feature) const;
    int32_t ProfSubscribeRawData(MsprofRawDataCallback callback) const;
    int32_t ProfUnSubscribeRawData() const;
    int32_t ProfSetInjectionFunc(uint32_t type, void* func);
    int32_t ProfInjectionInitialize();
    void* ProfGetInjectionFunc(uint32_t type);
    void ProfResetInjectionState();
    int32_t ProfRegisterDataCallback(uint32_t type, void* callback);

    int32_t ProfSetProfCommand(VOID_PTR command, uint32_t len);
    bool ProfCheckOpSwitch(uint32_t type, const char* op, size_t len);
    int32_t RegisterProfileCallback(int32_t callbackType, VOID_PTR callback, uint32_t len);
    ~ProfCannPlugin() override;

private:
    InjectionState& GetInjectionState();
    void ProfRegisterFunc(uint32_t type, void* func);
    void LoadProfInfo();
    int32_t SyncComputeDataCallback();
    std::atomic<void*> msProfLibHandle_{nullptr};
    std::map<uint32_t, uint32_t> deviceIdMaps_;   // (moduleId, deviceId)
    std::mutex deviceMapsMutex_;
    std::map<uint64_t, bool> deviceStates_;       // id is deviceid << 32 | chipid;
    std::map<uint64_t, bool> cachedDeviceStates_; // id is deviceid << 32 | chipid;
    std::mutex deviceStateMutex_;
    std::mutex cachedDeviceStateMutex_;
    std::mutex envMutex_;

    void LoadProfApi();
    void LoadProfCoreApi();
    void LoadProfReportApi();
    void LoadProfBufferApi();
    void LoadProfRawDataApi();
    void LoadProfExtendedApi();

    int32_t RegisterProfileCallbackForAtls(int32_t callbackType, VOID_PTR callback);
    void ProfNotifyCachedDevice();
    PTHREAD_ONCE_T profApiLoadFlag_;
    ProfInitFunc profInit_{nullptr};
    ProfStartFunc profStart_{nullptr};
    ProfStopFunc profStop_{nullptr};
    ProfSetConfigFunc profSetConfig_{nullptr};
    ProfRegisterCallbackFunc profRegisterCallback_{nullptr};
#ifndef ascend031
    ProfUnRegisterCallbackFunc profUnRegisterCallback_{nullptr};
#endif
    ProfReportDataFunc profReportData_{nullptr};
    ProfReportRegTypeInfoFunc profReportRegTypeInfo_{nullptr};
    ProfReportRegDataFormatFunc profReportRegDataFormat_{nullptr};
    ProfReportGetHashIdFunc profReportGetHashId_{nullptr};
    ProfReportGetHashInfoFunc profReportGetHashInfo_{nullptr};
    ProfGetPathFunc profGetPath_{nullptr};
    ProfSetDeviceIdFunc profSetDeviceId_{nullptr};
    ProfSetDeviceIdFunc profUnSetDeviceId_{nullptr};
    ProfNotifySetDeviceFunc profNotifySetDevice_{nullptr};
    ProfFinalizeFunc profFinalize_{nullptr};
    ProfHostFreqIsEnableFunc profHostFreqIsEnable_{nullptr};
    HostReportBuffer apiBuffer_{sizeof(MsprofApi)};
    HostReportBuffer compactBuffer_{sizeof(MsprofCompactInfo)};
    HostReportBuffer additionalBuffer_{sizeof(MsprofAdditionalInfo)};
    ProfGetImplInfoFunc profGetImplInfo_{nullptr};
    ProfApiBatchBufPopFunc profApiBatchBufPop_{nullptr};
    ProfApiBatchBufIndexShiftFunc profApiBatchBufIndexShift_{nullptr};
    ProfCompactBatchBufPopFunc profCompactBatchBufPop_{nullptr};
    ProfCompactBatchBufIndexShiftFunc profCompactBatchBufIndexShift_{nullptr};
    ProfAdditionalBatchBufPopFunc profAdditionalBatchBufPop_{nullptr};
    ProfAdditionalBatchBufIndexShiftFunc profAdditionalBatchBufIndexShift_{nullptr};
    ProfReportBufEmptyFunc profReportBufEmpty_{nullptr};
    ProfAdditionalBufPushFunc profAdditionalBufPush_{nullptr};
    ProfMarkExFunc profMarkEx_{nullptr};
    ProfSetStreamIdentityFunc profSetStreamIdentity_{nullptr};

    BlockBuffer<MsprofAdditionalInfo> batchAdditionalBuffer_{};
    ProfBatchAddBufPopFunc profBatchAddBufPop_{nullptr};
    ProfBatchAddBufIndexShiftFunc profBatchAddBufIndexShift_{nullptr};
    ProfGetFeatureIsOnFunc profGetFeatureIsOn_{nullptr};
    ProfImplInitMstxInjectionFunc profImplInitMstxInjection_{nullptr};
    ProfSubscribeRawDataFunc profSubscribeRawData_{nullptr};
    ProfUnSubscribeRawDataFunc profUnSubscribeRawData_{nullptr};
    ProfRegisterDataCallbackFunc profRegisterDataCallback_{nullptr};

    VariableBlockBuffer variableAdditionalBuffer_{};
    ProfVarAddBlockBufPopFunc profVarAddBlockBufPop_{nullptr};
    ProfVarAddBufIndexShiftFunc profVarAddBlockBufIndexShift_{nullptr};

    ProfSetCommandFunc profSetProfCommand_{nullptr};
    ProfCheckOpSwitchFunc profCheckOpSwitch_{nullptr};
    std::unique_ptr<InjectionState> injectionState_;

    // for atls tools callback
    MsprofSetDeviceHandle atlsSetDevice_{nullptr};
    AtlsReportApiFunc atlsReportApi_{nullptr};
    AtlsReportEventFunc atlsReportEvent_{nullptr};
    AtlsReportCompactInfoFunc atlsReportCompactInfo_{nullptr};
    AtlsReportAdditionalInfoFunc atlsReportAdditionalInfo_{nullptr};
    AtlsReportRegTypeInfoFunc atlsReportRegTypeInfo_{nullptr};
    AtlsReportGetHashIdFunc atlsReportGetHashId_{nullptr};
    AtlsHostFreqIsEnableFunc atlsHostFreqIsEnable_{nullptr};
};

void* TryBatchPopApiBuf(uint32_t aging, size_t& popSize, bool popForce);
void TryBatchPopApiBufIndexShift(void* popPtr, const size_t popSize);
void* TryBatchPopCompactBuf(uint32_t aging, size_t& popSize, bool popForce);
void TryBatchPopCompactBufIndexShift(void* popPtr, const size_t popSize);
void* TryBatchPopAdditionalBuf(uint32_t aging, size_t& popSize, bool popForce);
void TryBatchPopAdditionalBufIndexShift(void* popPtr, const size_t popSize);
bool IsReportBufEmpty();
int32_t TryPushAdditionalBuf(uint32_t aging, const VOID_PTR data, uint32_t len);
int32_t TryMarkEx(uint64_t indexId, uint64_t modelId, uint16_t tagId, void* stm);
void* TryPopAdprofBuf(size_t& popSize, bool popForce);
void TryIndexShiftAdprofBuf(void* popPtr, const size_t popSize);

void* TryPopVariableAdditionalBuf(size_t& popSize);
void TryIndexShiftVariableAddBuf(void* popPtr, const size_t popSize);
} // namespace ProfAPI
#endif
