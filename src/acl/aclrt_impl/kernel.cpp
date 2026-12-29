/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "acl_rt_impl.h"
#include <cinttypes>
#include <map>
#include "securec.h"
#include "runtime/kernel.h"
#include "runtime/rts/rts_kernel.h"
#include "runtime/inner_kernel.h"
#include "runtime/rt_stars_define.h"
#include "runtime/rts/rts_stars.h"
#include "runtime/rts/rts_model.h"
#include "runtime/rt_inner_task.h"
#include "common/log_inner.h"
#include "common/error_codes_inner.h"
#include "common/prof_reporter.h"
#include "common/resource_statistics.h"
#include "acl/acl_api_enum_log.hpp"
#include "acl_rt_kernel_dispatch.h"
namespace {
static const std::map<aclDataType, rtRandomNumDataType> kMapDataType = {
    {ACL_INT32, RT_RANDOM_NUM_DATATYPE_INT32},   {ACL_INT64, RT_RANDOM_NUM_DATATYPE_INT64},
    {ACL_UINT32, RT_RANDOM_NUM_DATATYPE_UINT32}, {ACL_UINT64, RT_RANDOM_NUM_DATATYPE_UINT64},
    {ACL_BF16, RT_RANDOM_NUM_DATATYPE_BF16},     {ACL_FLOAT16, RT_RANDOM_NUM_DATATYPE_FP16},
    {ACL_FLOAT, RT_RANDOM_NUM_DATATYPE_FP32},
};

}

#ifdef __cplusplus
extern "C" {
#endif

aclrtBinary aclrtCreateBinaryImpl(const void* data, size_t dataLen)
{
    ACL_ADD_APPLY_TOTAL_COUNT(acl::ACL_STATISTICS_CREATE_DESTROY_ALLOCATOR_BINARY_DESC);
    ACL_LOG_INFO("start to execute aclrtCreateBinary");
    ACL_REQUIRES_NOT_NULL_RET_NULL_INPUT_REPORT(data);

    rtDevBinary_t* binaryDesc = new (std::nothrow) rtDevBinary_t();
    ACL_CHECK_MALLOC_RESULT_REPORT_RET(binaryDesc, sizeof(rtDevBinary_t), "new", nullptr);

    binaryDesc->magic = 0U;
    binaryDesc->version = 0U;
    binaryDesc->data = data;
    binaryDesc->length = static_cast<uint64_t>(dataLen);

    ACL_ADD_APPLY_SUCCESS_COUNT(acl::ACL_STATISTICS_CREATE_DESTROY_ALLOCATOR_BINARY_DESC);
    return binaryDesc;
}

aclError aclrtDestroyBinaryImpl(aclrtBinary binary)
{
    ACL_ADD_RELEASE_TOTAL_COUNT(acl::ACL_STATISTICS_CREATE_DESTROY_ALLOCATOR_BINARY_DESC);
    ACL_LOG_INFO("start to execute aclrtDestroyBinary");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binary);

    delete reinterpret_cast<rtDevBinary_t*>(binary);

    ACL_ADD_RELEASE_SUCCESS_COUNT(acl::ACL_STATISTICS_CREATE_DESTROY_ALLOCATOR_BINARY_DESC);
    return ACL_SUCCESS;
}

aclError aclrtBinaryLoadImpl(const aclrtBinary binary, aclrtBinHandle* binHandle)
{
    ACL_ADD_APPLY_TOTAL_COUNT(acl::ACL_STATISTICS_LOAD_UNLOAD_BINARY);
    ACL_LOG_INFO("start to execute aclrtBinaryLoad");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binary);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    rtDevBinary_t* bin = reinterpret_cast<rtDevBinary_t*>(binary);
    ACL_REQUIRES_RTS_OK(rtBinaryLoadWithoutTilingKey(bin->data, bin->length, binHandle));

    ACL_ADD_APPLY_SUCCESS_COUNT(acl::ACL_STATISTICS_LOAD_UNLOAD_BINARY);
    return ACL_SUCCESS;
}

aclError aclrtBinaryUnLoadImpl(aclrtBinHandle binHandle)
{
    ACL_ADD_RELEASE_TOTAL_COUNT(acl::ACL_STATISTICS_LOAD_UNLOAD_BINARY);
    ACL_LOG_INFO("start to execute aclrtBinaryUnLoad");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);

    ACL_REQUIRES_RTS_OK(rtBinaryUnLoad(binHandle));

    ACL_ADD_RELEASE_SUCCESS_COUNT(acl::ACL_STATISTICS_LOAD_UNLOAD_BINARY);
    return ACL_SUCCESS;
}

aclError aclrtBinaryGetFunctionImpl(const aclrtBinHandle binHandle, const char* kernelName, aclrtFuncHandle* funcHandle)
{
    ACL_LOG_INFO("start to execute aclrtBinaryGetFunction");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(kernelName);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);

    // currently not support multi kernel, so tilingKey always use 0
    ACL_REQUIRES_RTS_OK(rtsFuncGetByName(binHandle, kernelName, funcHandle));

    return ACL_SUCCESS;
}

aclError aclrtBinaryEnumerateFunctionsImpl(
    aclrtBinHandle const binHandle, aclrtFuncHandle* funcHandles, uint32_t numFunctions)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtBinaryEnumerateFunctions);
    ACL_LOG_INFO("start to execute aclrtBinaryEnumerateFunctions");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    // when numFunctions is 0, no function handle is written and funcHandles can be null
    if (numFunctions == 0U) {
        ACL_LOG_INFO("successfully execute aclrtBinaryEnumerateFunctions, numFunctions is 0");
        return ACL_SUCCESS;
    }
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandles);

    ACL_REQUIRES_RTS_OK(rtBinaryEnumerateFunctions(binHandle, funcHandles, numFunctions));

    ACL_LOG_INFO("successfully execute aclrtBinaryEnumerateFunctions");
    return ACL_SUCCESS;
}

aclError aclmdlRITaskDisableImpl(aclmdlRITask task)
{
    ACL_PROFILING_REG(acl::AclProfType::AclmdlRITaskDisable);
    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(rtModelTaskDisable(static_cast<rtTask_t>(task)), rtModelTaskDisable);
    return ACL_SUCCESS;
}

aclError aclmdlRITaskEnableImpl(aclmdlRITask task)
{
    ACL_PROFILING_REG(acl::AclProfType::AclmdlRITaskEnable);
    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(rtModelTaskEnable(static_cast<rtTask_t>(task)), rtModelTaskEnable);
    return ACL_SUCCESS;
}

aclError aclmdlRITaskGetEnabledImpl(aclmdlRITask task, uint32_t* isEnabled)
{
    ACL_PROFILING_REG(acl::AclProfType::AclmdlRITaskGetEnabled);
    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(
        rtModelTaskGetEnabled(static_cast<rtTask_t>(task), isEnabled), rtModelTaskGetEnabled);
    return ACL_SUCCESS;
}

aclError aclrtLaunchKernelImpl(
    aclrtFuncHandle funcHandle, uint32_t numBlocks, const void* argsData, size_t argsSize, aclrtStream stream)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtLaunchKernel);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsData);
    ACL_CHECK_INVALID_PARAM_WITH_REASON(
        argsSize > static_cast<size_t>(UINT32_MAX), argsSize, "must be no greater than UINT32_MAX");

    rtArgsEx_t argsInfo = {};
    argsInfo.args = const_cast<void*>(argsData);
    argsInfo.argsSize = static_cast<uint32_t>(argsSize);
    argsInfo.isNoNeedH2DCopy = 1U;

    const rtError_t rtErr = rtLaunchKernelByFuncHandleV3(funcHandle, numBlocks, &argsInfo, stream, nullptr);
    if (rtErr != RT_ERROR_NONE) {
        if (rtErr == ACL_ERROR_RT_INVALID_HANDLE) {
            ACL_LOG_WARN("rtLaunchKernelByFuncHandleV3 funcHandle is invalid, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_INVALID_HANDLE;
        } else {
            return ACL_GET_ERRCODE_RTS(rtErr);
        }
    }
    return ACL_SUCCESS;
}

aclError aclrtBinaryLoadFromFileImpl(const char* binPath, aclrtBinaryLoadOptions* options, aclrtBinHandle* binHandle)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtBinaryLoadFromFile);
    ACL_LOG_INFO("start to execute aclrtBinaryLoadFromFile, binPath[%s]", binPath);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binPath);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    const rtLoadBinaryConfig_t* rt_options = nullptr;
    if (options != nullptr) {
        rt_options = reinterpret_cast<rtLoadBinaryConfig_t*>(options);
    }
    ACL_REQUIRES_RTS_OK(rtsBinaryLoadFromFile(binPath, rt_options, binHandle));
    return ACL_SUCCESS;
}

aclError aclrtBinaryGetDevAddressImpl(const aclrtBinHandle binHandle, void** binAddr, size_t* binSize)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtBinaryGetDevAddress);
    ACL_LOG_INFO("start to execute aclrtBinaryGetDevAddress");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binAddr);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binSize);
    uint32_t tempBinSize = 0U;

    const auto rtErr = rtsBinaryGetDevAddress(binHandle, binAddr, &tempBinSize);
    if (rtErr != RT_ERROR_NONE) {
        ACL_LOG_WARN("get bin address failed, runtime result = %d", rtErr);
        return ACL_GET_ERRCODE_RTS(rtErr);
    }
    *binSize = static_cast<size_t>(tempBinSize);
    ACL_LOG_INFO("successfully execute aclrtBinaryGetDevAddress");
    return ACL_SUCCESS;
}

aclError aclrtBinaryGetFunctionByEntryImpl(aclrtBinHandle binHandle, uint64_t funcEntry, aclrtFuncHandle* funcHandle)
{
    ACL_LOG_INFO("start to execute aclrtBinaryGetFunctionByEntry");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);

    ACL_REQUIRES_RTS_OK(rtsFuncGetByEntry(binHandle, funcEntry, funcHandle));
    return ACL_SUCCESS;
}

aclError aclrtBinaryGetFunctionCountImpl(aclrtBinHandle const binHandle, uint32_t* count)
{
    ACL_LOG_INFO("start to execute aclrtBinaryGetFunctionCount");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(count);

    ACL_REQUIRES_RTS_OK(rtBinaryGetFunctionCount(binHandle, count));
    return ACL_SUCCESS;
}

aclError aclrtBinaryGetGlobalImpl(aclrtBinHandle binHandle, const char* name, void** dptr, size_t* size)
{
    ACL_LOG_INFO("start to execute aclrtBinaryGetGlobal");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(name);
    if ((dptr == nullptr) && (size == nullptr)) {
        ACL_LOG_ERROR("[Check][dptr,size]dptr and size cannot both be null.");
        acl::AclErrorLogManager::ReportInputError(
            acl::INVALID_NULL_POINTER_AT_SAME_TIME_MSG, {"func", "param"}, {"aclrtBinaryGetGlobal", "dptr and size"});
        return ACL_ERROR_INVALID_PARAM;
    }

    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(rtBinaryGetGlobal(binHandle, name, dptr, size), rtBinaryGetGlobal);
    ACL_LOG_INFO("execute aclrtBinaryGetGlobal success, name=%s", name);
    return ACL_SUCCESS;
}

aclError aclrtGetFuncBySymbolImpl(const void* symbol, aclrtFuncHandle* funcHandle)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtGetFuncBySymbol);
    ACL_LOG_INFO("start to execute aclrtGetFuncBySymbol");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(symbol);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);

    ACL_REQUIRES_RTS_OK(rtGetFuncBySymbol(symbol, funcHandle));
    return ACL_SUCCESS;
}

aclError aclrtGetFunctionAddrImpl(const void* func, void** aicAddr, void** aivAddr)
{
    ACL_LOG_INFO("start to execute aclrtGetFunctionAddr");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(aicAddr);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(aivAddr);

    ACL_REQUIRES_RTS_OK(rtsFuncGetAddr(func, aicAddr, aivAddr));
    return ACL_SUCCESS;
}

aclError aclrtGetFunctionSizeImpl(const void* func, size_t* aicSize, size_t* aivSize)
{
    ACL_REQUIRES_RTS_OK(rtFuncGetSize(func, aicSize, aivSize));
    return ACL_SUCCESS;
}

aclError aclrtLaunchKernelWithConfigImpl(
    aclrtFuncHandle funcHandle, uint32_t numBlocks, aclrtStream stream, aclrtLaunchKernelCfg* cfg,
    aclrtArgsHandle argsHandle, void* reserve)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtLaunchKernelWithConfig);
    ACL_LOG_INFO("Start to execute aclrtLaunchKernelWithConfig");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_POSITIVE_REPORT(numBlocks);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);
    ACL_CHECK_INVALID_PARAM_NO_VALUE(
        reserve == nullptr, "reserve", "reserve is a reserved parameter and must be nullptr");

    rtKernelLaunchCfg_t* rt_cfg = nullptr;
    if (cfg != nullptr) {
        rt_cfg = reinterpret_cast<rtKernelLaunchCfg_t*>(cfg);
    }
    const auto rtErr = rtsLaunchKernelWithConfig(funcHandle, numBlocks, stream, rt_cfg, argsHandle, reserve);
    if (rtErr != RT_ERROR_NONE) {
        if (rtErr == ACL_ERROR_RT_INVALID_HANDLE) {
            ACL_LOG_WARN("Launch kernel with config funcHandle is invalid, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_INVALID_HANDLE;
        } else {
            return ACL_GET_ERRCODE_RTS(rtErr);
        }
    }
    return ACL_SUCCESS;
}

aclError aclmdlRITaskGetParamsImpl(aclmdlRITask task, aclmdlRITaskParams* params)
{
    ACL_PROFILING_REG(acl::AclProfType::AclmdlRITaskGetParams);
    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(
        rtModelTaskGetParams(static_cast<rtTask_t>(task), reinterpret_cast<rtTaskParams*>(params)),
        rtModelTaskGetParams);
    return ACL_SUCCESS;
}

aclError aclmdlRITaskSetParamsImpl(aclmdlRITask task, aclmdlRITaskParams* params)
{
    ACL_PROFILING_REG(acl::AclProfType::AclmdlRITaskSetParams);
    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(
        rtModelTaskSetParams(static_cast<rtTask_t>(task), reinterpret_cast<rtTaskParams*>(params)),
        rtModelTaskSetParams);
    return ACL_SUCCESS;
}

aclError aclmdlRIKernelTaskGetAttributeImpl(
    aclmdlRITask task, aclrtLaunchKernelAttrId attrId, aclrtLaunchKernelAttrValue* attrValue)
{
    ACL_PROFILING_REG(acl::AclProfType::aclmdlRIKernelTaskGetAttribute);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(task);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(attrValue);
    ACL_REQUIRES_RTS_OK(rtModelKernelTaskGetAttribute(
        static_cast<rtTask_t>(task), static_cast<rtLaunchKernelAttrId>(attrId),
        reinterpret_cast<rtLaunchKernelAttrVal_t*>(attrValue)));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsInitImpl(aclrtFuncHandle funcHandle, aclrtArgsHandle* argsHandle)
{
    ACL_LOG_INFO("Start to execute aclrtKernelArgsInit");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsInit(funcHandle, argsHandle));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsInitByUserMemImpl(
    aclrtFuncHandle funcHandle, aclrtArgsHandle argsHandle, void* userHostMem, size_t actualArgsSize)
{
    ACL_LOG_INFO("Start to execute aclrtKernelArgsInitByUserMem");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(userHostMem);
    ACL_REQUIRES_POSITIVE_REPORT(actualArgsSize);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsInitByUserMem(funcHandle, argsHandle, userHostMem, actualArgsSize));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsGetMemSizeImpl(aclrtFuncHandle funcHandle, size_t userArgsSize, size_t* actualArgsSize)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtKernelArgsGetMemSize);
    ACL_LOG_INFO("Start to execute aclrtKernelArgsGetMemSize");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(actualArgsSize);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsGetMemSize(funcHandle, userArgsSize, actualArgsSize));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsGetHandleMemSizeImpl(aclrtFuncHandle funcHandle, size_t* memSize)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtKernelArgsGetHandleMemSize);
    ACL_LOG_INFO("Start to execute aclrtKernelArgsGetHandleMemSize");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(memSize);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsGetHandleMemSize(funcHandle, memSize));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsAppendImpl(
    aclrtArgsHandle argsHandle, void* param, size_t paramSize, aclrtParamHandle* paramHandle)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtKernelArgsAppend);
    ACL_LOG_INFO("Start to execute aclrtKernelArgsAppend");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(param);
    ACL_REQUIRES_POSITIVE_REPORT(paramSize);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(paramHandle);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsAppend(argsHandle, param, paramSize, paramHandle));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsAppendPlaceHolderImpl(aclrtArgsHandle argsHandle, aclrtParamHandle* paramHandle)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtKernelArgsAppendPlaceHolder);
    ACL_LOG_INFO("Start to execute aclrtKernelArgsAppendPlaceHolder");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(paramHandle);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsAppendPlaceHolder(argsHandle, paramHandle));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsGetPlaceHolderBufferImpl(
    aclrtArgsHandle argsHandle, aclrtParamHandle paramHandle, size_t dataSize, void** bufferAddr)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtKernelArgsGetPlaceHolderBuffer);
    ACL_LOG_INFO("Start to execute aclrtKernelArgsGetPlaceHolderBuffer");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(paramHandle);
    ACL_REQUIRES_POSITIVE_REPORT(dataSize);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(bufferAddr);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsGetPlaceHolderBuffer(argsHandle, paramHandle, dataSize, bufferAddr));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsParaUpdateImpl(
    aclrtArgsHandle argsHandle, aclrtParamHandle paramHandle, void* param, size_t paramSize)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtKernelArgsParaUpdate);
    ACL_LOG_INFO("Start to execute aclrtKernelArgsParaUpdate");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(paramHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(param);
    ACL_REQUIRES_POSITIVE_REPORT(paramSize);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsParaUpdate(argsHandle, paramHandle, param, paramSize));
    return ACL_SUCCESS;
}

aclError aclrtKernelArgsFinalizeImpl(aclrtArgsHandle argsHandle)
{
    ACL_LOG_INFO("Start to execute aclrtKernelArgsFinalize");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsHandle);

    ACL_REQUIRES_RTS_OK(rtsKernelArgsFinalize(argsHandle));
    return ACL_SUCCESS;
}

aclError aclrtGetThreadLastTaskIdImpl(uint32_t* taskId)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtGetThreadLastTaskId);
    ACL_LOG_DEBUG("start to execute aclrtGetThreadLastTaskId");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(taskId);
    ACL_REQUIRES_OK(cce::runtime::AclGetThreadLastTaskId(taskId));
    return ACL_SUCCESS;
}

aclError aclrtGetThreadLastTaskIdAndStreamIdImpl(uint32_t* taskId, uint32_t* streamId)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtGetThreadLastTaskIdAndStreamId);
    ACL_LOG_DEBUG("start to execute aclrtGetThreadLastTaskIdAndStreamId");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(taskId);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(streamId);
    ACL_REQUIRES_RTS_OK(rtGetTaskIdAndStreamID(taskId, streamId));
    return ACL_SUCCESS;
}

aclError aclrtGetFunctionNameImpl(const void* func, uint32_t maxLen, char* name)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtGetFunctionName);
    ACL_LOG_DEBUG("start to execute aclrtGetFunctionName, maxLen is [%u]", maxLen);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(name);
    ACL_REQUIRES_RTS_OK(rtsFuncGetName(func, maxLen, name));
    return ACL_SUCCESS;
}

aclError aclrtBinaryLoadFromDataImpl(
    const void* data, size_t length, const aclrtBinaryLoadOptions* options, aclrtBinHandle* binHandle)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtBinaryLoadFromData);
    ACL_LOG_DEBUG("start to execute aclrtBinaryLoadFromData, length is [%zu]", length);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(data);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(binHandle);
    ACL_REQUIRES_RTS_OK(rtsBinaryLoadFromData(
        data, length, reinterpret_cast<const rtLoadBinaryConfig_t*>(options), static_cast<rtBinHandle*>(binHandle)));
    return ACL_SUCCESS;
}

aclError aclrtRegisterCpuFuncImpl(
    const aclrtBinHandle handle, const char* funcName, const char* kernelName, aclrtFuncHandle* funcHandle)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtRegisterCpuFunc);
    ACL_LOG_DEBUG("start to execute aclrtRegisterCpuFunc");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(handle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcName);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(kernelName);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_RTS_OK(rtsRegisterCpuFunc(
        static_cast<rtBinHandle>(handle), funcName, kernelName, static_cast<rtFuncHandle*>(funcHandle)));
    return ACL_SUCCESS;
}

aclError aclrtCmoWaitBarrierImpl(aclrtBarrierTaskInfo* taskInfo, aclrtStream stream, uint32_t flag)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtCmoWaitBarrier);
    ACL_LOG_DEBUG("start to execute aclrtCmoWaitBarrier, flag is [%u]", flag);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(taskInfo);
    ACL_CHECK_INVALID_VALUE_WITH_EXPECT_RET(flag == 0U, flag, "0", ACL_ERROR_INVALID_PARAM);
    if ((taskInfo->barrierNum == 0U) || (taskInfo->barrierNum > ACL_RT_CMO_MAX_BARRIER_NUM)) {
        ACL_LOG_ERROR(
            "[Check][taskInfo]param taskInfo is invalid, taskInfo->barrierNum must be in range (0, %d]",
            ACL_RT_CMO_MAX_BARRIER_NUM);
        const std::string barrierNumVal = std::to_string(taskInfo->barrierNum);
        const std::string expect = acl::AclErrorLogManager::FormatStr("(0, %d]", ACL_RT_CMO_MAX_BARRIER_NUM);
        std::string funcName = acl::AclErrorLogManager::GetFuncNameWithoutImplSuffix(__func__);
        acl::AclErrorLogManager::ReportInputError(
            acl::INVALID_VALUE_MSG, std::vector<const char*>({"func", "value", "param", "expect"}),
            std::vector<const char*>(
                {funcName.c_str(), barrierNumVal.c_str(), "taskInfo->barrierNum", expect.c_str()}));
        return ACL_ERROR_INVALID_PARAM;
    }
    rtBarrierTaskInfo_t rtTaskInfo;
    rtTaskInfo.logicIdNum = taskInfo->barrierNum;
    for (size_t i = 0U; i < taskInfo->barrierNum; i++) {
        rtTaskInfo.cmoInfo[i].cmoType =
            static_cast<uint16_t>(taskInfo->cmoInfo[i].cmoType) +
            (static_cast<uint16_t>(RT_CMO_PREFETCH) - static_cast<uint16_t>(ACL_RT_CMO_TYPE_PREFETCH));
        rtTaskInfo.cmoInfo[i].logicId = taskInfo->cmoInfo[i].barrierId;
    }
    ACL_REQUIRES_RTS_OK(rtsLaunchBarrierTask(&rtTaskInfo, static_cast<rtStream_t>(stream), flag));
    return ACL_SUCCESS;
}

aclError aclrtLaunchKernelV2Impl(
    aclrtFuncHandle funcHandle, uint32_t numBlocks, const void* argsData, size_t argsSize, aclrtLaunchKernelCfg* cfg,
    aclrtStream stream)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtLaunchKernelV2);
    ACL_LOG_INFO("Start to execute aclrtLaunchKernelV2");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(argsData);
    ACL_CHECK_INVALID_PARAM_WITH_REASON(
        argsSize > static_cast<size_t>(UINT32_MAX), argsSize, "must be no greater than UINT32_MAX");

    rtKernelLaunchCfg_t* rt_cfg = nullptr;
    if (cfg != nullptr) {
        rt_cfg = reinterpret_cast<rtKernelLaunchCfg_t*>(cfg);
    }

    const rtError_t rtErr = rtsLaunchKernelWithDevArgs(
        funcHandle, numBlocks, stream, rt_cfg, argsData, static_cast<uint32_t>(argsSize), nullptr);
    if (rtErr != RT_ERROR_NONE) {
        if (rtErr == ACL_ERROR_RT_INVALID_HANDLE) {
            ACL_LOG_WARN("rtsLaunchKernelWithDevArgs funcHandle is invalid, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_INVALID_HANDLE;
        } else {
            return ACL_GET_ERRCODE_RTS(rtErr);
        }
    }

    return ACL_SUCCESS;
}

aclError aclrtLaunchKernelWithHostArgsImpl(
    aclrtFuncHandle funcHandle, uint32_t numBlocks, aclrtStream stream, aclrtLaunchKernelCfg* cfg, void* hostArgs,
    size_t argsSize, aclrtPlaceHolderInfo* placeHolderArray, size_t placeHolderNum)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtLaunchKernelWithHostArgs);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(funcHandle);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(hostArgs);
    ACL_CHECK_INVALID_PARAM_WITH_REASON(
        argsSize > static_cast<size_t>(UINT32_MAX), argsSize, "must be no greater than UINT32_MAX");
    ACL_LOG_INFO("start to execute aclrtLaunchKernelWithHostArgsImpl");
    rtKernelLaunchCfg_t* rt_cfg = nullptr;
    rtPlaceHolderInfo_t* rt_placeHolderArray = nullptr;
    if (cfg != nullptr) {
        rt_cfg = reinterpret_cast<rtKernelLaunchCfg_t*>(cfg);
    }

    if (placeHolderArray != nullptr) {
        rt_placeHolderArray = reinterpret_cast<rtPlaceHolderInfo_t*>(placeHolderArray);
    }

    const rtError_t rtErr = rtsLaunchKernelWithHostArgs(
        funcHandle, numBlocks, stream, rt_cfg, hostArgs, static_cast<uint32_t>(argsSize), rt_placeHolderArray,
        placeHolderNum);
    if (rtErr != RT_ERROR_NONE) {
        if (rtErr == ACL_ERROR_RT_INVALID_HANDLE) {
            ACL_LOG_WARN("rtsLaunchKernelWithHostArgs funcHandle is invalid, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_INVALID_HANDLE;
        } else {
            return ACL_GET_ERRCODE_RTS(rtErr);
        }
    }

    return ACL_SUCCESS;
}

aclError aclrtLaunchKernelWithArgsArrayImpl(
    void* func, uint32_t numBlocks, aclrtStream stream, aclrtLaunchKernelCfg* cfg, void** args)
{
    ACL_PROFILING_REG_WITH_KERNEL_NAME(acl::AclProfType::AclrtLaunchKernelWithArgsArray);
    ACL_LOG_INFO("Start to execute aclrtLaunchKernelWithArgsArray");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);
    ACL_REQUIRES_POSITIVE_REPORT(numBlocks);

    rtKernelLaunchCfg_t* rt_cfg = nullptr;
    if (cfg != nullptr) {
        rt_cfg = reinterpret_cast<rtKernelLaunchCfg_t*>(cfg);
    }

    const rtError_t rtErr = rtLaunchKernelWithArgsArray(func, numBlocks, stream, rt_cfg, args);
    if (rtErr != ACL_RT_SUCCESS) {
        if (rtErr == ACL_ERROR_RT_INVALID_HANDLE) {
            ACL_LOG_WARN("rtLaunchKernelWithArgsArray func is invalid, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_INVALID_HANDLE;
        } else if (rtErr == ACL_ERROR_RT_FEATURE_NOT_SUPPORT) {
            ACL_LOG_WARN("rtLaunchKernelWithArgsArray does not support, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
        } else {
            return ACL_GET_ERRCODE_RTS(rtErr);
        }
    }
    return ACL_SUCCESS;
}

aclError aclrtLaunchSIMTKernelWithArgsArrayImpl(
    void* func, dim3 gridDim, dim3 blockDim, size_t dynUbufSize, aclrtStream stream, aclrtLaunchKernelCfg* cfg,
    void** args)
{
    ACL_PROFILING_REG_WITH_KERNEL_NAME(acl::AclProfType::AclrtLaunchSIMTKernelWithArgsArray);
    ACL_LOG_INFO("Start to execute aclrtLaunchSIMTKernelWithArgsArray");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);

    rtDim3 rtGridDim = {gridDim.x, gridDim.y, gridDim.z};
    rtDim3 rtBlockDim = {blockDim.x, blockDim.y, blockDim.z};
    rtKernelLaunchCfg_t* rt_cfg = reinterpret_cast<rtKernelLaunchCfg_t*>(cfg);
    const rtError_t rtErr =
        rtLaunchSIMTKernelWithArgsArray(func, rtGridDim, rtBlockDim, dynUbufSize, stream, rt_cfg, args);
    if (rtErr != ACL_RT_SUCCESS) {
        if (rtErr == ACL_ERROR_RT_INVALID_HANDLE) {
            ACL_LOG_WARN("rtLaunchSIMTKernelWithArgsArray func is invalid, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_INVALID_HANDLE;
        } else if (rtErr == ACL_ERROR_RT_FEATURE_NOT_SUPPORT) {
            ACL_LOG_WARN("rtLaunchSIMTKernelWithArgsArray is not supported, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
        } else {
            return ACL_GET_ERRCODE_RTS(rtErr);
        }
    }
    return ACL_SUCCESS;
}

aclError aclrtGetFloatOverflowStatusImpl(void* outputAddr, uint64_t outputSize, aclrtStream stream)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtGetFloatOverflowStatus);
    ACL_LOG_INFO("start to execute aclrtGetFloatOverflowStatus, outputSize = %" PRIu64, outputSize);
    ACL_REQUIRES_RTS_OK(rtsGetFloatOverflowStatus(outputAddr, outputSize, static_cast<rtStream_t>(stream)));
    ACL_LOG_INFO("successfully execute aclrtGetFloatOverflowStatus");
    return ACL_SUCCESS;
}

aclError aclrtLaunchSIMTKernelWithHostArgsImpl(
    void* func, dim3 gridDim, dim3 blockDim, size_t dynUbufSize, aclrtStream stream, aclrtLaunchKernelCfg* cfg,
    void* hostArgs, size_t argsSize, aclrtPlaceHolderInfo* placeHolderArray, size_t placeHolderNum)
{
    ACL_PROFILING_REG_WITH_KERNEL_NAME(acl::AclProfType::AclrtLaunchSIMTKernelWithHostArgs);
    ACL_LOG_INFO("Start to execute aclrtLaunchSIMTKernelWithHostArgs");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(hostArgs);
    ACL_REQUIRES_POSITIVE_REPORT(argsSize);
    ACL_CHECK_INVALID_PARAM_WITH_REASON(
        argsSize > static_cast<size_t>(UINT32_MAX), argsSize, "must be no greater than UINT32_MAX");

    rtDim3 rtGridDim = {gridDim.x, gridDim.y, gridDim.z};
    rtDim3 rtBlockDim = {blockDim.x, blockDim.y, blockDim.z};
    rtKernelLaunchCfg_t* rtCfg = reinterpret_cast<rtKernelLaunchCfg_t*>(cfg);
    rtPlaceHolderInfo_t* rtPlaceHolder = reinterpret_cast<rtPlaceHolderInfo_t*>(placeHolderArray);
    const rtError_t rtErr = rtLaunchSIMTKernelWithHostArgs(
        func, rtGridDim, rtBlockDim, dynUbufSize, stream, rtCfg, hostArgs, static_cast<uint32_t>(argsSize),
        rtPlaceHolder, static_cast<uint32_t>(placeHolderNum));
    if (rtErr != ACL_RT_SUCCESS) {
        if (rtErr == ACL_ERROR_RT_INVALID_HANDLE) {
            ACL_LOG_WARN("rtLaunchSIMTKernelWithHostArgs func is invalid, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_INVALID_HANDLE;
        } else if (rtErr == ACL_ERROR_RT_FEATURE_NOT_SUPPORT) {
            ACL_LOG_WARN("rtLaunchSIMTKernelWithHostArgs is not supported, runtime result = %d.", rtErr);
            return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
        } else {
            return ACL_GET_ERRCODE_RTS(rtErr);
        }
    }
    return ACL_SUCCESS;
}

aclError aclrtResetFloatOverflowStatusImpl(aclrtStream stream)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtResetFloatOverflowStatus);
    ACL_LOG_INFO("start to execute aclrtResetFloatOverflowStatus");
    ACL_REQUIRES_RTS_OK(rtsResetFloatOverflowStatus(static_cast<rtStream_t>(stream)));
    ACL_LOG_INFO("successfully execute aclrtResetFloatOverflowStatus");
    return ACL_SUCCESS;
}

aclError aclrtNpuGetFloatOverFlowStatusImpl(
    void* outputAddr, uint64_t outputSize, uint32_t checkMode, aclrtStream stream)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtNpuGetFloatOverFlowStatus);
    ACL_LOG_INFO("start to execute aclrtNpuGetFloatOverFlowStatus, outputSize = %" PRIu64, outputSize);
    ACL_REQUIRES_RTS_OK(
        rtsNpuGetFloatOverFlowStatus(outputAddr, outputSize, checkMode, static_cast<rtStream_t>(stream)));
    ACL_LOG_INFO("successfully execute aclrtNpuGetFloatOverFlowStatus");
    return ACL_SUCCESS;
}

aclError aclrtNpuClearFloatOverFlowStatusImpl(uint32_t checkMode, aclrtStream stream)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtNpuClearFloatOverFlowStatus);
    ACL_LOG_INFO("start to execute aclrtNpuClearFloatOverFlowStatus");
    ACL_REQUIRES_RTS_OK(rtsNpuClearFloatOverFlowStatus(checkMode, static_cast<rtStream_t>(stream)));
    ACL_LOG_INFO("successfully execute aclrtNpuClearFloatOverFlowStatus");
    return ACL_SUCCESS;
}

aclError aclrtGetHardwareSyncAddrImpl(void** addr)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtGetHardwareSyncAddr);
    ACL_REQUIRES_RTS_OK(rtsGetHardwareSyncAddr(addr));
    return ACL_SUCCESS;
}

aclError aclrtRandomNumAsyncImpl(const aclrtRandomNumTaskInfo* taskInfo, const aclrtStream stream, void* reserve)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtRandomNumAsync);
    ACL_LOG_INFO("start to execute aclrtRandomNumAsync");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(taskInfo);
    aclDataType type = taskInfo->dataType;
    if (kMapDataType.count(type) == 0) {
        const std::string typeDesc = acl::AclErrorLogManager::FormatStr(
            RT_ENUM_LOG_FORMAT("%d"),
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(type), cce::runtime::AclApiDataTypeToString(type)));
        ACL_LOG_ERROR("[Check][param]param dataType [%s] is invalid.", typeDesc.c_str());
        std::string funcName = acl::AclErrorLogManager::GetFuncNameWithoutImplSuffix(__func__);
        acl::AclErrorLogManager::ReportInputError(
            acl::INVALID_PARAM_REASON_MSG, std::vector<const char*>({"func", "value", "param", "reason"}),
            std::vector<const char*>(
                {funcName.c_str(), typeDesc.c_str(), "taskInfo->dataType",
                 "The data type is currently not supported"}));
        return ACL_ERROR_INVALID_PARAM;
    }
    rtRandomNumTaskInfo_t rtTaskInfo = {};
    const auto ret = memcpy_s(&rtTaskInfo, sizeof(rtTaskInfo), taskInfo, sizeof(*taskInfo));
    if (ret != EOK) {
        ACL_LOG_ERROR("copy random task info failed, result = %d", ret);
        return ACL_ERROR_FAILURE;
    }
    rtTaskInfo.dataType = kMapDataType.at(type);
    ACL_REQUIRES_RTS_OK(rtsLaunchRandomNumTask(&rtTaskInfo, static_cast<rtStream_t>(stream), reserve));
    ACL_LOG_INFO("successfully execute aclrtRandomNumAsync");
    return ACL_SUCCESS;
}

aclError aclrtTaskUpdateAsyncImpl(
    aclrtStream taskStream, uint32_t taskId, aclrtTaskUpdateInfo* info, aclrtStream execStream)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtTaskUpdateAsync);
    ACL_LOG_INFO("start to execute aclrtTaskUpdateAsync");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(info);
    ACL_REQUIRES_RTS_OK(rtsLaunchUpdateTask(
        static_cast<rtStream_t>(taskStream), taskId, static_cast<rtStream_t>(execStream),
        reinterpret_cast<rtTaskUpdateCfg_t*>(info)));
    ACL_LOG_INFO("successfully execute aclrtTaskUpdateAsync");
    return ACL_SUCCESS;
}

aclError aclrtCacheLastTaskOpInfoImpl(const void* const infoPtr, const size_t infoSize)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtCacheLastTaskOpInfo);
    ACL_LOG_INFO("start to execute aclrtCacheLastTaskOpInfo");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(infoPtr);
    ACL_REQUIRES_POSITIVE_REPORT(infoSize);

    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(rtCacheLastTaskOpInfo(infoPtr, infoSize), rtCacheLastTaskOpInfo);
    ACL_LOG_INFO("successfully execute aclrtCacheLastTaskOpInfo");
    return ACL_SUCCESS;
}

aclError aclrtCacheLastTaskExtendInfoImpl(const char* const extendInfoPtr, const size_t infoSize)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtCacheLastTaskExtendInfo);
    ACL_LOG_INFO("start to execute aclrtCacheLastTaskExtendInfo");

    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(rtCacheLastTaskExtendInfo(extendInfoPtr, infoSize), rtCacheLastTaskExtendInfo);
    ACL_LOG_INFO("successfully execute aclrtCacheLastTaskExtendInfo");
    return ACL_SUCCESS;
}

aclError aclrtGetFunctionAttributeImpl(const void* func, aclrtFuncAttribute attrType, int64_t* attrValue)
{
    ACL_PROFILING_REG(acl::AclProfType::AclrtGetFunctionAttribute);
    ACL_LOG_INFO("start to execute aclrtGetFunctionAttribute");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(attrValue);

    ACL_REQUIRES_RTS_OK(rtFunctionGetAttribute(func, static_cast<rtFuncAttribute>(attrType), attrValue));

    ACL_LOG_INFO("successfully execute aclrtGetFunctionAttribute");
    return ACL_SUCCESS;
}

aclError aclmdlRITaskGetSeqIdImpl(aclmdlRITask task, uint32_t* id)
{
    ACL_PROFILING_REG(acl::AclProfType::AclmdlRITaskGetSeqId);

    ACL_REQUIRES_RTS_OK(rtTaskGetSeqId(static_cast<rtTask_t>(task), id));
    return ACL_SUCCESS;
}

aclError aclrtFunctionGetBinaryImpl(const void* func, aclrtBinHandle* binHandle)
{
    ACL_REQUIRES_RTS_OK(rtFunctionGetBinary(func, binHandle));
    return ACL_SUCCESS;
}

aclError aclrtFunctionGetParamCountImpl(const void* func, size_t* paramCount)
{
    ACL_LOG_INFO("start to execute aclrtFunctionGetParamCount");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(paramCount);
    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(rtFunctionGetParamCount(func, paramCount), rtFunctionGetParamCount);
    ACL_LOG_INFO("successfully execute aclrtFunctionGetParamCount, paramCount=%zu.", *paramCount);
    return ACL_SUCCESS;
}

aclError aclrtFunctionGetParamInfoImpl(const void* func, size_t paramIndex, size_t* paramOffset, size_t* paramSize)
{
    ACL_LOG_INFO("start to execute aclrtFunctionGetParamInfo, paramIndex=%zu.", paramIndex);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);
    if ((paramOffset == nullptr) && (paramSize == nullptr)) {
        ACL_LOG_ERROR("[Check][paramOffset,paramSize]paramOffset and paramSize cannot both be null.");
        acl::AclErrorLogManager::ReportInputError(
            acl::INVALID_NULL_POINTER_AT_SAME_TIME_MSG, {"func", "param"},
            {"aclrtFunctionGetParamInfo", "paramOffset and paramSize"});
        return ACL_ERROR_INVALID_PARAM;
    }
    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(
        rtFunctionGetParamInfo(func, paramIndex, paramOffset, paramSize), rtFunctionGetParamInfo);
    ACL_LOG_INFO("successfully execute aclrtFunctionGetParamInfo.");
    return ACL_SUCCESS;
}

aclError aclrtFunctionGetAvailDynUbufPerBlockImpl(const void* func, uint32_t flags, size_t* dynamicUbufSize)
{
    ACL_LOG_INFO("start to execute aclrtFunctionGetAvailDynUbufPerBlock.");
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(func);
    ACL_REQUIRES_NOT_NULL_WITH_INPUT_REPORT(dynamicUbufSize);
    ACL_REQUIRES_PARAM_EQUAL_REPORT(flags, 0U);

    ACL_REQUIRES_RTS_OK_WARN_NOT_SUPPORT(
        rtFunctionGetAvailDynUbufPerBlock(func, flags, dynamicUbufSize), rtFunctionGetAvailDynUbufPerBlock);
    ACL_LOG_INFO("successfully execute aclrtFunctionGetAvailDynUbufPerBlock, dynamicUbufSize=%zu.", *dynamicUbufSize);
    return ACL_SUCCESS;
}

aclError aclmdlRITaskGetTypeImpl(aclmdlRITask task, aclmdlRITaskType* type)
{
    ACL_PROFILING_REG(acl::AclProfType::AclmdlRITaskGetType);

    ACL_REQUIRES_RTS_OK(rtTaskGetType(static_cast<rtTask_t>(task), reinterpret_cast<rtTaskType*>(type)));

    return ACL_SUCCESS;
}
#ifdef __cplusplus
}
#endif
