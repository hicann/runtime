/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <thread>
#include "log/adx_log.h"
#include "dump_manager.h"
#include "sys_utils.h"
#include "dump_args.h"
#include "dump_tensor_plugin.h"
#include "dump_core.h"
#include "dump_memory.h"
#include "exception_dumper.h"
#include "adump_platform_manager.h"

namespace Adx {
namespace {
// Timeout Threshod For Fast Recovery
constexpr uint32_t TIMEOUT_THRESHOLD = 500U;
} // namespace

int32_t ExceptionDumper::LoadTensorPluginLib()
{
    // no tensor use the plugin feature
    return DumpTensorPlugin::Instance().InitPluginLib();
}

int32_t ExceptionDumper::DumpArgsException(
    const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo)
{
    // 不支持快恢的平台不按超时阈值跳过，直接走正常 L0 异常 dump
    const auto* plat = ExceptionDumpManager::Get();
    if ((plat != nullptr) && !plat->IsSupportFastRecovery()) {
        IDE_LOGI("Platform does not support fast recovery, skip timeout check and dump args exception.");
        return DumpArgsExceptionInner(exception, dumpPath, regInfo);
    }

    // L0 exception dump: support fast recovery
    uint32_t timeout = 0;
    rtError_t ret = rtGetOpExecuteTimeoutV2(&timeout);
    if (ret != ACL_RT_SUCCESS) {
        IDE_LOGE("Get operator timeout failed, ret: %d", ret);
    } else {
        IDE_LOGI("Get operator timeout %ums", timeout);
        if (timeout < TIMEOUT_THRESHOLD) {
            IDE_LOGE("Operator timeout %ums, enable fast recovery, not dump data to file.", timeout);
            return DumpArgsExceptionFastRecovery(exception);
        }
    }

    return DumpArgsExceptionInner(exception, dumpPath, regInfo);
}

int32_t ExceptionDumper::DumpArgsExceptionFastRecovery(const rtExceptionInfo& exception) const
{
    IDE_CTRL_VALUE_WARN(
        ExceptionInfoCommon::IsSupportDefaultExceptionDump(exception), return ADUMP_FAILED,
        "Exception does not support default dump.");
    // copy exception and other data for thread because of RTS free item after exception callback
    void* exceptionCopy = DumpMemory::CopyHostToHost(&exception, sizeof(rtExceptionInfo));
    if (exceptionCopy == nullptr) {
        IDE_LOGE("Copy rtExceptionInfo failed.");
        return ADUMP_FAILED;
    }
    std::thread([exceptionCopy]() {
        DumpArgs args;
        rtExceptionInfo* exceptionPtr = static_cast<rtExceptionInfo*>(exceptionCopy);
        rtError_t ret = rtSetDevice(exceptionPtr->deviceid);
        if (ret != ADUMP_SUCCESS) {
            IDE_LOGE("Execute rtSetDevice on device %u failed with result %d", exceptionPtr->deviceid, ret);
        }
        // only print args information but not dump to file
        if (args.LoadArgsExceptionInfo(*exceptionPtr) != ADUMP_SUCCESS) {
            IDE_LOGE("Fast recovery LoadArgsExceptionInfo failed.");
        }
        void* exceptionFree = static_cast<void*>(exceptionPtr);
        DumpMemory::FreeHost(exceptionFree);
    }).detach();
    return ADUMP_SUCCESS;
}

int32_t ExceptionDumper::DumpDetailException(
    const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo)
{
    IDE_CTRL_VALUE_WARN(
        ExceptionInfoCommon::IsSupportDefaultExceptionDump(exception), return ADUMP_FAILED,
        "Exception does not support default dump.");
    if (coredumpEnableComplete_) {
        std::lock_guard<std::mutex> lock(mutex_);
        DumpCore core(dumpPath, exception.deviceid);
        // regInfo（入口单次取数）传入：dump_core 内的符号化复用同一份逐核 errReg。
        if (core.DumpCoreFile(exception, regInfo) != ADUMP_SUCCESS) {
            return ADUMP_FAILED;
        }
        // exit the process after detail exception dump
        Exit();
    } else {
        IDE_CTRL_VALUE_WARN(
            LoadTensorPluginLib() == ADUMP_SUCCESS, return ADUMP_FAILED, "Load tensor custom plugin failed.");
        // detail exception dump downgrade to L0 exception dump
        return DumpArgsException(exception, dumpPath, regInfo);
    }
    return ADUMP_SUCCESS;
}
} // namespace Adx
