/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "securec.h"
#include <map>
#include <vector>
#include "log/adx_log.h"
#include "dump_common.h"
#include "runtime/rt.h"
#include "runtime/mem.h"
#include "rts/rts_device.h"
#include "rts/rts_stream.h"
#include "rts/rts_kernel.h"
#include "rts/rts_snapshot.h"
#include "rt_inner_dfx.h"
#include "aprof_pub.h"
#include "inner_kernel.h"
#include "rt_inner_model.h"
#include "rt_inner_stream.h"
#include "rt_inner_task.h"
#include "acl/acl.h"

#ifndef UNUSED
#define UNUSED(x)  \
    do {           \
        (void)(x); \
    } while (0)
#endif

static constexpr rtError_t RT_ERROR_STUB_FAILURE = -1;
static constexpr rtError_t RT_ERROR_INVALID_VALUE = 1;
static constexpr uint32_t LOCAL_DEV_NUM = 8;
static std::vector<rtDeviceStateCallback> g_deviceCallBackList;
std::vector<void*> g_exceptionRegInfoList;
static rtStreamCaptureStatus g_stubCaptureStatus = RT_STREAM_CAPTURE_STATUS_ACTIVE;
static rtModel_t g_stubCaptureMdl = nullptr;
static uint32_t g_stubStreamFlags = 0U;
static int32_t g_stubCcMode = 0;
static rtError_t g_stubCcModeResult = RT_ERROR_NONE;
static int32_t g_stubCcDeviceId = -1;
static uint32_t g_stubCcModeQueryCount = 0U;
// 模拟当前线程 context 所属设备号（pcie through 缓存键对齐校验用），默认 0。
static int32_t g_stubDeviceId = 0;

void SetStubStreamState(rtStreamCaptureStatus captureStatus, uint32_t streamFlags)
{
    g_stubCaptureStatus = captureStatus;
    g_stubStreamFlags = streamFlags;
}

void SetStubCaptureModel(rtModel_t mdl) { g_stubCaptureMdl = mdl; }

void GetStubStreamState(rtStreamCaptureStatus& captureStatus, uint32_t& streamFlags)
{
    captureStatus = g_stubCaptureStatus;
    streamFlags = g_stubStreamFlags;
}

void SetStubCcMode(int32_t mode, rtError_t result)
{
    g_stubCcMode = mode;
    g_stubCcModeResult = result;
    g_stubCcDeviceId = -1;
    g_stubCcModeQueryCount = 0U;
}

void SetStubCcModeForDevice(int32_t deviceId, int32_t mode, rtError_t result)
{
    g_stubCcDeviceId = deviceId;
    g_stubCcMode = mode;
    g_stubCcModeResult = result;
    g_stubCcModeQueryCount = 0U;
}

extern "C" int32_t rtDeviceGetCcMode(int32_t devId, int32_t* mode)
{
    g_stubCcModeQueryCount++;
    if ((mode == nullptr) || (g_stubCcModeResult != RT_ERROR_NONE)) {
        return g_stubCcModeResult;
    }
    *mode = ((g_stubCcDeviceId < 0) || (g_stubCcDeviceId == devId)) ? g_stubCcMode : 0;
    return RT_ERROR_NONE;
}

uint32_t GetStubCcModeQueryCount() { return g_stubCcModeQueryCount; }

rtError_t rtGetDevice(int32_t* devId)
{
    if (devId == nullptr) {
        return RT_ERROR_STUB_FAILURE;
    }
    *devId = g_stubDeviceId;
    return RT_ERROR_NONE;
}

void SetStubDeviceId(int32_t devId) { g_stubDeviceId = devId; }

rtError_t rtGetTaskIdAndStreamID(uint32_t* taskId, uint32_t* streamId)
{
    if (taskId == nullptr || streamId == nullptr) {
        return RT_ERROR_STUB_FAILURE;
    }
    *taskId = 0;
    *streamId = 0;
    return RT_ERROR_NONE;
}

rtError_t rtMalloc(void** devPtr, uint64_t size, rtMemType_t type, const uint16_t moduleId)
{
    (void)type;
    (void)moduleId;
    if (devPtr == nullptr || size == 0) {
        return RT_ERROR_STUB_FAILURE;
    }

    *devPtr = malloc(size);
    return *devPtr != nullptr ? RT_ERROR_NONE : RT_ERROR_STUB_FAILURE;
    ;
}

rtError_t rtFree(void* devPtr)
{
    if (devPtr == nullptr) {
        return RT_ERROR_NONE;
    }
    free(devPtr);
    return RT_ERROR_NONE;
}

rtError_t rtMallocHost(void** hostPtr, uint64_t size, const uint16_t moduleId)
{
    (void)moduleId;
    if (hostPtr == nullptr || size == 0) {
        return RT_ERROR_STUB_FAILURE;
    }

    *hostPtr = malloc(size);
    return *hostPtr != nullptr ? RT_ERROR_NONE : RT_ERROR_STUB_FAILURE;
}

rtError_t rtFreeHost(void* hostPtr)
{
    if (hostPtr == nullptr) {
        return RT_ERROR_NONE;
    }
    free(hostPtr);
    return RT_ERROR_NONE;
}

// ===== pcie through AddrRange 桩（判向/检测 UT 用）：可设区间与返回码 =====
#include "rt_inner_mem.h"
namespace {
thread_local rtError_t g_stubAddrRangeRet = RT_ERROR_NONE;
thread_local uint32_t g_stubAddrRangeCount = 0U;
thread_local rtAddrRange g_stubAddrRanges[4] = {};
} // namespace

void SetStubPcieThroughAddrRange(rtError_t ret, uint32_t count, uintptr_t start, uintptr_t end)
{
    g_stubAddrRangeRet = ret;
    // count 与写入容量同界夹紧（写入循环夹到 4 时 count 须同步），
    // rtHostGetDevicePointerAddrRange 读循环以 count 为界时越界读 g_stubAddrRanges[4+]。
    g_stubAddrRangeCount = (count < 4U) ? count : 4U;
    for (uint32_t i = 0U; i < g_stubAddrRangeCount; i++) {
        g_stubAddrRanges[i].startAddr = reinterpret_cast<void*>(start);
        g_stubAddrRanges[i].endAddr = reinterpret_cast<void*>(end);
    }
}

rtError_t rtHostGetDevicePointerAddrRange(rtAddrRange* addrRange, uint32_t* count)
{
    if (count == nullptr) {
        return RT_ERROR_STUB_FAILURE;
    }
    if (addrRange == nullptr) {
        *count = g_stubAddrRangeCount; // 两段式第一段：回 count
        return g_stubAddrRangeRet;
    }
    if (*count < g_stubAddrRangeCount) {
        return RT_ERROR_STUB_FAILURE;
    }
    for (uint32_t i = 0U; i < g_stubAddrRangeCount; i++) {
        addrRange[i] = g_stubAddrRanges[i];
    }
    *count = g_stubAddrRangeCount;
    return g_stubAddrRangeRet;
}

rtError_t rtMemcpy(void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtMemcpyKind_t kind)
{
    (void)destMax;
    (void)kind;
    if (dst == nullptr || src == nullptr) {
        return RT_ERROR_STUB_FAILURE;
    }
    memcpy_s(dst, destMax, src, cnt);
    return RT_ERROR_NONE;
}

rtError_t rtMemcpyExDefault(void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtMemcpyKind_t kind)
{
    (void)destMax;
    (void)kind;
    if (dst == nullptr || src == nullptr) {
        return RT_ERROR_STUB_FAILURE;
    }
    int ret = memcpy_s(dst, destMax, src, cnt);
    if (ret != 0) {
        return RT_ERROR_STUB_FAILURE;
    }
    return RT_ERROR_NONE;
}

rtError_t rtMemcpyEx(void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtMemcpyKind_t kind)
{
    return rtMemcpyExDefault(dst, destMax, src, cnt, kind);
}

rtError_t rtGetExceptionRegInfo(
    const rtExceptionInfo_t* const exceptionInfo, rtExceptionErrRegInfo_t** exceptionErrRegInfo, uint32_t* num)
{
    if (exceptionErrRegInfo == nullptr || num == nullptr) {
        return RT_ERROR_STUB_FAILURE;
    }
    if (*exceptionErrRegInfo != nullptr) {
        return RT_ERROR_NONE;
    }
    rtExceptionErrRegInfo_t* regInfo = nullptr;
    size_t size = sizeof(rtExceptionErrRegInfo_t);
    regInfo = (rtExceptionErrRegInfo_t*)malloc(size);
    if (regInfo == nullptr) {
        return RT_ERROR_STUB_FAILURE;
    }
    g_exceptionRegInfoList.push_back(regInfo);
    int ret = memset_s(regInfo, size, 0, size);
    if (ret != 0) {
        return RT_ERROR_STUB_FAILURE;
    }
    regInfo->coreId = 1;
    regInfo->coreType = rtCoreType_t::RT_CORE_TYPE_AIC;
    regInfo->errReg[RT_V100_AIC_ERR_0] = 0x00000700;
    regInfo->errReg[RT_V100_AIC_ERR_1] = 0x00000704;
    regInfo->errReg[RT_V100_AIC_ERR_2] = 0x00000760;
    regInfo->errReg[RT_V100_AIC_ERR_3] = 0x00000764;
    regInfo->errReg[RT_V100_AIC_ERR_4] = 0x00000780;
    regInfo->errReg[RT_V100_AIC_ERR_5] = 0x00000790;
    regInfo->errReg[RT_V100_BIU_ERR_0] = 0x00000710;
    regInfo->errReg[RT_V100_BIU_ERR_1] = 0x00000714;
    regInfo->errReg[RT_V100_CCU_ERR_0] = 0x00000718;
    regInfo->errReg[RT_V100_CCU_ERR_1] = 0x0000071C;
    regInfo->errReg[RT_V100_IFU_ERR_0] = 0x00000728;
    regInfo->errReg[RT_V100_IFU_ERR_1] = 0x0000072C;
    regInfo->errReg[RT_V100_MTE_ERR_0] = 0x00000730;
    regInfo->errReg[RT_V100_MTE_ERR_1] = 0x00000734;
    regInfo->errReg[RT_V100_VEC_ERR_0] = 0x00000738;
    regInfo->errReg[RT_V100_VEC_ERR_1] = 0x0000073C;
    regInfo->errReg[RT_V100_FIXP_ERR_0] = 0x0000078C;
    regInfo->errReg[RT_V100_FIXP_ERR_1] = 0x000007C8;
    regInfo->errReg[RT_V100_CUBE_ERR_0] = 0x00000720;
    *exceptionErrRegInfo = regInfo;
    *num = 1;
    return RT_ERROR_NONE;
}

rtError_t rtCpuKernelLaunchWithFlag(
    const void* soName, const void* kernelName, uint32_t blockDim, const rtArgsEx_t* argsInfo, rtSmDesc_t* smDesc,
    rtStream_t stm, uint32_t flags)
{
    (void)soName;
    (void)kernelName;
    (void)blockDim;
    (void)argsInfo;
    (void)smDesc;
    (void)stm;
    (void)flags;
    return RT_ERROR_NONE;
}

rtError_t rtStreamSynchronize(rtStream_t stm)
{
    (void)stm;
    return RT_ERROR_NONE;
}

rtError_t rtRegTaskFailCallbackByModule(const char_t* moduleName, rtTaskFailCallback callback)
{
    (void)moduleName;
    (void)callback;
    return RT_ERROR_NONE;
}

rtError_t rtCtxGetCurrent(rtContext_t* context)
{
    *context = reinterpret_cast<rtContext_t>(0x1);
    return RT_ERROR_NONE;
}

rtError_t rtCtxSetCurrent(rtContext_t context)
{
    (void)context;
    return RT_ERROR_NONE;
}

rtError_t rtCtxCreate(rtContext_t* context, uint32_t flags, int32_t devId)
{
    *context = (rtContext_t)0x5f;
    (void)flags;
    (void)devId;
    return RT_ERROR_NONE;
}

rtError_t rtCtxDestroy(rtContext_t context)
{
    (void)context;
    return (rtError_t)-1;
}

rtError_t rtSetTaskFailCallback(rtTaskFailCallback callback) { return RT_ERROR_NONE; }

rtError_t rtStreamSynchronizeWithTimeout(rtStream_t stm, int32_t timeout)
{
    if (stm == (rtStream_t)0x5F) {
        return RT_ERROR_STUB_FAILURE;
    }
    return RT_ERROR_NONE;
}

rtError_t rtRegDeviceStateCallbackEx(
    const char_t* regName, rtDeviceStateCallback callback, const rtDevCallBackDir_t notifyPos)
{
    (void)regName;
    (void)notifyPos;
    g_deviceCallBackList.push_back(callback);
    return RT_ERROR_NONE;
}

// ===== 流状态/图销毁回调桩：记录注册供 UT 断言，默认成功 =====
namespace {
rtStreamStateCallback g_stubStreamStateCb = nullptr;
rtCallback_t g_stubModelDestroyCb = nullptr;
} // namespace

rtError_t rtRegStreamStateCallback(const char_t* regName, const rtStreamStateCallback callback)
{
    (void)regName;
    g_stubStreamStateCb = callback;
    return RT_ERROR_NONE;
}

namespace {
uint32_t g_stubModelDestroyRegisterCount = 0U;
rtError_t g_stubModelDestroyRegisterResult = 0;
void* g_stubModelDestroyRegisterPtr = nullptr;
rtModel_t g_stubModelDestroyRegisterMdl = nullptr;
} // namespace
rtError_t rtModelDestroyRegisterCallback(rtModel_t mdl, rtCallback_t fn, void* ptr)
{
    g_stubModelDestroyRegisterCount++;
    g_stubModelDestroyRegisterMdl = mdl;
    g_stubModelDestroyRegisterPtr = ptr;
    g_stubModelDestroyCb = fn;
    return g_stubModelDestroyRegisterResult;
}
void ResetStubModelDestroyRegister()
{
    g_stubModelDestroyRegisterCount = 0U;
    g_stubModelDestroyRegisterResult = 0;
    g_stubModelDestroyRegisterPtr = nullptr;
    g_stubModelDestroyRegisterMdl = nullptr;
}
uint32_t GetStubModelDestroyRegisterCount() { return g_stubModelDestroyRegisterCount; }
void SetStubModelDestroyRegisterResult(rtError_t result) { g_stubModelDestroyRegisterResult = result; }
void InvokeStubModelDestroyCallback()
{
    if ((g_stubModelDestroyCb != nullptr) && (g_stubModelDestroyRegisterPtr != nullptr)) {
        g_stubModelDestroyCb(g_stubModelDestroyRegisterPtr);
    }
}

rtStreamStateCallback GetStubStreamStateCallback() { return g_stubStreamStateCb; }
rtCallback_t GetStubModelDestroyCallback() { return g_stubModelDestroyCb; }

rtError_t rtStreamCreateWithFlags(rtStream_t* stm, int32_t priority, uint32_t flags)
{
    *stm = (rtStream_t)0x5f;
    (void)priority;
    (void)flags;
    return RT_ERROR_NONE;
}

rtError_t rtAicpuKernelLaunchExWithArgs(
    const uint32_t kernelType, const char_t* const opName, const uint32_t blockDim, const rtAicpuArgsEx_t* argsInfo,
    rtSmDesc_t* const smDesc, const rtStream_t stm, const uint32_t flags)
{
    (void)kernelType;
    (void)opName;
    (void)blockDim;
    (void)argsInfo;
    (void)smDesc;
    (void)stm;
    (void)flags;
    return RT_ERROR_NONE;
}

rtError_t rtStreamGetSqid(const rtStream_t stream, uint32_t* sqId)
{
    (void)stream;
    *sqId = 100;
    return RT_ERROR_NONE;
}

rtError_t rtStreamGetCqid(const rtStream_t stm, uint32_t* cqId, uint32_t* logicCqId)
{
    (void)stm;
    *cqId = 100;
    *logicCqId = 100;
    return RT_ERROR_NONE;
}

rtError_t rtDevBinaryRegister(const rtDevBinary_t* bin, rtBinHandle* binHandle)
{
    (void)bin;
    *binHandle = (rtBinHandle)0x5f;
    return RT_ERROR_NONE;
}

rtError_t rtSetDevice(int32_t device)
{
    for (const auto& callback : g_deviceCallBackList) {
        callback(device, true);
    }
    return RT_ERROR_NONE;
}

rtError_t rtDeviceReset(int32_t device)
{
    for (const auto& callback : g_deviceCallBackList) {
        callback(device, false);
    }
    return RT_ERROR_NONE;
}

rtError_t rtGetAddrByFun(const void* stubFunc, void** addr)
{
    (void)stubFunc;
    *addr = (void*)0x5f;
    return RT_ERROR_NONE;
}

rtError_t rtFunctionRegister(
    void* binHandle, const void* stubFunc, const char_t* stubName, const void* kernelInfoExt, uint32_t funcMode)
{
    (void)binHandle;
    (void)stubFunc;
    (void)stubName;
    (void)kernelInfoExt;
    (void)funcMode;
    return RT_ERROR_NONE;
}

rtError_t rtStreamDestroy(rtStream_t stream)
{
    (void)stream;
    return RT_ERROR_NONE;
}

rtError_t rtBinaryUnLoad(rtBinHandle binHandle)
{
    (void)binHandle;
    return RT_ERROR_NONE;
}

rtError_t rtGetSocVersion(char* version, const uint32_t maxLen)
{
    const char* lltSocVersion = std::getenv("ADX_LLT_SOC_VERSION");
    if (lltSocVersion != nullptr && strlen(lltSocVersion) > 0) {
        memcpy(version, lltSocVersion, strlen(lltSocVersion) + 1);
    } else {
        const char* socVersion = "Ascend910B1";
        memcpy(version, socVersion, strlen(socVersion) + 1);
    }
    return RT_ERROR_NONE;
}

rtError_t rtGetStreamId(rtStream_t stream, int32_t* streamId)
{
    *streamId = 10;
    return RT_ERROR_NONE;
}

rtError_t rtMemGetInfoByType(const int32_t devId, const rtMemType_t type, rtMemInfo_t* const info)
{
    if (devId == (LOCAL_DEV_NUM - 1)) {
        return RT_ERROR_STUB_FAILURE;
    }

    if (type == RT_MEM_INFO_TYPE_ADDR_CHECK) {
        info->addrInfo.flag = true;
    }

    return RT_ERROR_NONE;
}

rtError_t rtGetMaxStreamAndTask(uint32_t streamType, uint32_t* maxStrCount, uint32_t* maxTaskCount)
{
    *maxStrCount = 100;
    *maxTaskCount = 100;
    return RT_ERROR_NONE;
}

rtError_t rtGetDeviceCount(int32_t* cnt)
{
    *cnt = LOCAL_DEV_NUM;
    return RT_ERROR_NONE;
}

rtError_t rtGetDeviceIDs(uint32_t* devices, uint32_t len)
{
    for (size_t i = 0; i < len; ++i) {
        devices[i] = i;
    }

    return RT_ERROR_NONE;
}

rtError_t rtGetDeviceStatus(const int32_t devId, rtDevStatus_t* const status) { return RT_ERROR_NONE; }

rtError_t rtGetDeviceInfo(uint32_t deviceId, int32_t moduleType, int32_t infoType, int64_t* val)
{
    return RT_ERROR_NONE;
}

rtError_t rtGetRunMode(rtRunMode* runMode)
{
    *runMode = RT_RUN_MODE_OFFLINE;
    return RT_ERROR_NONE;
}

rtError_t rtDebugSetDumpMode(const uint64_t mode)
{
    if (mode == RT_DEBUG_DUMP_ON_EXCEPTION) {
        return RT_ERROR_NONE;
    }

    return RT_ERROR_STUB_FAILURE;
}

rtError_t rtDebugGetStalledCore(rtDbgCoreInfo_t* const coreInfo)
{
    coreInfo->aicBitmap0 = 2;  // 1
    coreInfo->aicBitmap1 = 8;
    coreInfo->aivBitmap0 = 4;  // 25+2
    coreInfo->aivBitmap1 = 12; // 25+64+2 25+64+3
    return RT_ERROR_NONE;
}

void MockerRegister(const rtDebugMemoryParam_t* const param)
{
    char* dstAddr = reinterpret_cast<char*>(param->dstAddr);
    uint64_t regAddr = 0;
    uint32_t regNum = param->memLen / param->elementSize;
    for (uint32_t i = 0; i < regNum; ++i) {
        regAddr = param->srcAddr + i;
        memcpy_s(dstAddr + i * param->elementSize, param->elementSize, &regAddr, param->elementSize);
    }
}

rtError_t rtDebugReadAICore(rtDebugMemoryParam_t* const param)
{
    char* dstAddr = reinterpret_cast<char*>(param->dstAddr);
    void* srcAddr = reinterpret_cast<char*>(param->srcAddr);
    if (param->coreType == Adx::CORE_TYPE_AIC) {
        switch (param->debugMemType) {
            case RT_MEM_TYPE_L0A:
                sprintf_s(dstAddr, param->memLen, "L0A data, core id: %u", param->coreId);
                break;
            case RT_MEM_TYPE_L0B:
                sprintf_s(dstAddr, param->memLen, "L0B data, core id: %u", param->coreId);
                break;
            case RT_MEM_TYPE_L0C:
                sprintf_s(dstAddr, param->memLen, "L0C data, core id: %u", param->coreId);
                break;
            case RT_MEM_TYPE_UB:
                return -1;
            case RT_MEM_TYPE_L1:
                sprintf_s(dstAddr, param->memLen, "L1 data, core id: %u", param->coreId);
                break;
            case RT_MEM_TYPE_DCACHE:
            case RT_MEM_TYPE_ICACHE:
                memcpy_s(dstAddr, param->memLen, srcAddr, param->memLen);
                break;
            case RT_MEM_TYPE_REGISTER:
                MockerRegister(param);
                break;
            default:
                break;
        }
    } else if (param->coreType == Adx::CORE_TYPE_AIV) {
        switch (param->debugMemType) {
            case RT_MEM_TYPE_L0A:
            case RT_MEM_TYPE_L0B:
            case RT_MEM_TYPE_L0C:
            case RT_MEM_TYPE_L1:
                return -1;
            case RT_MEM_TYPE_UB:
                sprintf_s(dstAddr, param->memLen, "UB data, core id: %u", param->coreId);
                break;
            case RT_MEM_TYPE_DCACHE:
            case RT_MEM_TYPE_ICACHE:
                memcpy_s(dstAddr, param->memLen, srcAddr, param->memLen);
                break;
            case RT_MEM_TYPE_REGISTER:
                MockerRegister(param);
                break;
            default:
                break;
        }
    } else {
        return -1;
    }
    return RT_ERROR_NONE;
}

rtError_t rtGetBinBuffer(const rtBinHandle binHandle, const rtBinBufferType_t type, void** bin, uint32_t* binSize)
{
    if (type == RT_BIN_HOST_ADDR || type == RT_BIN_DEVICE_ADDR) {
        static std::string b = "bin stub data";
        if (binHandle == nullptr) {
            *bin = (void*)b.c_str();
            *binSize = b.size();
            return RT_ERROR_NONE;
        }
        // 对于假指针，返回静态数据而不是尝试解析指针
        *bin = (void*)b.c_str();
        *binSize = b.size();
        return RT_ERROR_NONE;
    }
    return RT_ERROR_STUB_FAILURE;
}

std::map<uint32_t, std::string> g_stackData;

extern "C" rtError_t rtGetStackBuffer(
    rtBinHandle binHandle, uint32_t deviceId, const uint32_t stackType, const uint32_t coreType, const uint16_t coreId,
    const void** stack, uint32_t* stackSize)
{
    UNUSED(deviceId);
    UNUSED(stackType);
    if (coreType == 0) { // aic
        g_stackData[coreId] = std::string("core type ") + std::to_string(coreType) + std::string(" core id ") +
                              std::to_string(coreId) + " stack data";
        *stack = (void*)g_stackData[coreId].data();
        *stackSize = g_stackData[coreId].size();
        return RT_ERROR_NONE;
    } else if (coreType == 1) { // aiv
        g_stackData[coreId + 25] = std::string("core type ") + std::to_string(coreType) + std::string(" core id ") +
                                   std::to_string(coreId) + " stack data";
        *stack = (void*)g_stackData[coreId + 25].data();
        *stackSize = g_stackData[coreId + 25].size();
        return RT_ERROR_NONE;
    }
    return RT_ERROR_STUB_FAILURE;
}

rtError_t rtsDeviceGetCapability(int32_t deviceId, int32_t devFeatureType, int32_t* val)
{
    if (devFeatureType == RT_FEATURE_SYSTEM_TASKID_BIT_WIDTH) {
        *val = 16; // OBP:16, David:32
    }
    return RT_ERROR_NONE;
}

uint32_t g_opTimeout = 18 * 60 * 1000; // default 18 minute

rtError_t rtSetOpExecuteTimeOutWithMs(uint32_t timeout)
{
    g_opTimeout = timeout;
    return RT_ERROR_NONE;
}

rtError_t rtGetOpExecuteTimeoutV2(uint32_t* const timeout)
{
    *timeout = g_opTimeout;
    return RT_ERROR_NONE;
}

rtError_t rtSetKernelDfxInfoCallback(rtKernelDfxInfoType type, rtKernelDfxInfoProFunc func) { return RT_ERROR_NONE; }

rtError_t rtRegisterParseDfxInfoFunc(rtParseDfxInfoFunc func) { return RT_ERROR_NONE; }

rtError_t rtProfRegisterCtrlCallback(uint32_t moduleId, rtProfCtrlHandle callback) { return RT_ERROR_NONE; }

int32_t MsprofRegisterCallback(uint32_t moduleId, ProfCommandHandle handle) { return 0; }

uint64_t MsprofSysCycleTime(void) { return 1000U; }

int32_t MsprofReportAdditionalInfo(uint32_t nonPersistantFlag, const VOID_PTR data, uint32_t length) { return 0; }

// Stream capture info
rtError_t rtStreamGetCaptureInfo(rtStream_t stream, rtStreamCaptureStatus* const status, rtModel_t* captureMdl)
{
    UNUSED(stream);
    if (status == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *status = g_stubCaptureStatus;
    if (captureMdl != nullptr) {
        *captureMdl = g_stubCaptureMdl;
    }
    return RT_ERROR_NONE;
}

// Stream flags
rtError_t rtStreamGetFlags(const rtStream_t stm, uint32_t* flags)
{
    UNUSED(stm);
    if (flags == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *flags = g_stubStreamFlags;
    return RT_ERROR_NONE;
}

// ACL Stream operations (mapping to rt functions)
aclError aclrtStreamGetId(rtStream_t stream, int32_t* streamId)
{
    if (streamId == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    *streamId = 1;
    return ACL_SUCCESS;
}

aclError aclrtGetThreadLastTaskId(uint32_t* taskId)
{
    if (taskId == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    *taskId = 1;
    return ACL_SUCCESS;
}

aclError aclrtGetDevice(int32_t* deviceId)
{
    if (deviceId == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    *deviceId = 0;
    return ACL_SUCCESS;
}

// ACL Event operations
aclError aclrtRecordEvent(aclrtEvent event, aclrtStream stream)
{
    if (event == nullptr || stream == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    return ACL_SUCCESS;
}

aclError aclrtStreamWaitEvent(aclrtStream stream, aclrtEvent event)
{
    if (stream == nullptr || event == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    return ACL_SUCCESS;
}

// ACL Host function launch
aclError aclrtLaunchHostFunc(aclrtStream stream, aclrtHostFunc fn, void* args)
{
    if (stream == nullptr || fn == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    // Execute the host function synchronously for testing
    fn(args);
    return ACL_SUCCESS;
}

// ACL Event create/destroy
aclError aclrtCreateEventExWithFlag(aclrtEvent* event, uint32_t flag)
{
    if (event == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    *event = reinterpret_cast<aclrtEvent>(0x1);
    return ACL_SUCCESS;
}

aclError aclrtDestroyEvent(aclrtEvent event)
{
    if (event == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    return ACL_SUCCESS;
}

// ACL Stream create/destroy
aclError aclrtCreateStream(rtStream_t* stream)
{
    if (stream == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    *stream = reinterpret_cast<rtStream_t>(0x1);
    return ACL_SUCCESS;
}

aclError aclrtDestroyStream(rtStream_t stream)
{
    if (stream == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    return ACL_SUCCESS;
}

// RT Stream operations stubs
rtError_t rtsStreamGetId(rtStream_t stm, int32_t* streamId)
{
    if (streamId == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *streamId = 1;
    return RT_ERROR_NONE;
}

rtError_t rtsGetThreadLastTaskId(uint32_t* taskId)
{
    if (taskId == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *taskId = 1;
    return RT_ERROR_NONE;
}

rtError_t rtEventCreateExWithFlag(rtEvent_t* evt, uint32_t flag)
{
    (void)flag;
    if (evt == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *evt = reinterpret_cast<rtEvent_t>(0x1);
    return RT_ERROR_NONE;
}

rtError_t rtStreamCreate(rtStream_t* stm, int32_t priority)
{
    (void)priority;
    if (stm == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *stm = reinterpret_cast<rtStream_t>(0x1);
    return RT_ERROR_NONE;
}

rtError_t rtEventRecord(rtEvent_t evt, rtStream_t stm)
{
    if (evt == nullptr || stm == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

rtError_t rtStreamWaitEvent(rtStream_t stm, rtEvent_t evt)
{
    if (stm == nullptr || evt == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

rtError_t rtsLaunchHostFunc(rtStream_t stm, const rtCallback_t callBackFunc, void* const fnData)
{
    if (stm == nullptr || callBackFunc == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    callBackFunc(fnData);
    return RT_ERROR_NONE;
}

rtError_t rtEventDestroy(rtEvent_t evt)
{
    if (evt == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

rtError_t rtSnapShotCallbackRegister(rtSnapShotStage stage, rtSnapShotCallBack callback, void* args)
{
    return RT_ERROR_NONE;
}

rtError_t rtBinaryGetFunctionByName(rtBinHandle binHandle, const char* kernelName, rtFuncHandle* funcHandle)
{
    (void)binHandle;
    (void)kernelName;
    if (funcHandle == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *funcHandle = (rtFuncHandle)0x5f;
    return RT_ERROR_NONE;
}

rtError_t rtsBinaryGetDevAddress(const rtBinHandle binHandle, void** bin, uint32_t* binSize)
{
    (void)binHandle;
    if (bin == nullptr || binSize == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *bin = nullptr;
    *binSize = 0;
    return RT_ERROR_NONE;
}

rtError_t rtGetFuncHandleFromExceptionInfo(const rtExceptionInfo_t* info, rtFuncHandle* func)
{
    (void)info;
    if (func == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *func = (rtFuncHandle)0x5f;
    return RT_ERROR_NONE;
}

rtError_t rtsFuncGetName(const void* func, const uint32_t maxLen, char* const name)
{
    (void)func;
    if (name == nullptr || maxLen == 0) {
        return RT_ERROR_INVALID_VALUE;
    }
    name[0] = '\0';
    return RT_ERROR_NONE;
}

rtError_t rtsFuncGetAddr(const void* func, void** aicAddr, void** aivAddr)
{
    (void)func;
    if (aicAddr != nullptr) {
        *aicAddr = nullptr;
    }
    if (aivAddr != nullptr) {
        *aivAddr = nullptr;
    }
    return RT_ERROR_NONE;
}

rtError_t rtFunctionGetMetaInfoSize(rtFuncHandle funcHandle, rtFunctionMetaType type, size_t* size)
{
    (void)funcHandle;
    (void)type;
    if (size == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *size = 16;
    return RT_ERROR_NONE;
}

rtError_t rtFunctionGetMetaInfo(
    const rtFuncHandle funcHandle, const rtFunctionMetaType type, void* data, const uint32_t length)
{
    (void)funcHandle;
    (void)type;
    (void)length;
    if (data == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

// 会话设备号 → 用户逻辑设备号的换算桩：默认恒等（未设可见设备列时两套编号相同）。
// 要模拟可见设备列映射，用 MOCKER 覆盖即可。
rtError_t rtGetUserDevIdByLogicDevId(const int32_t logicDevId, int32_t* const userDevId)
{
    if (userDevId == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    *userDevId = logicDevId;
    return RT_ERROR_NONE;
}
