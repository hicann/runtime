/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef EXCEPTION_DUMPER_H
#define EXCEPTION_DUMPER_H
#include <string>
#include <mutex>
#include <deque>
#include "runtime/rt.h"
#include "adump_pub.h"
#include "dump_operator.h"
#include "dump_setting.h"
#include "adump_api.h"
#include "exception_info_common.h" // ExceptionRegInfo（入口单次取数透传）
#include "path.h"
#include "exception_info_common.h"

namespace Adx {
class ExceptionDumper {
public:
    ExceptionDumper() = default;
    ~ExceptionDumper();
    int32_t ExceptionDumperInit(DumpType dumpType, const DumpConfig& dumpConfig);
    inline bool GetExceptionStatus() const;
    inline bool GetArgsExceptionStatus() const;
    inline bool GetCoredumpStatus() const;
    void SetDumpPath(const std::string& dumpPath);
    std::string CreateExtraDumpPath();
    std::string CreateDeviceDumpPath(uint32_t deviceId) const;
    const char* GetExtraDumpCPath() const;
    void AddDumpOperator(const OperatorInfo& opInfo);
    void AddDumpOperatorV2(const OperatorInfoV2& opInfo);
    int32_t DelDumpOperator(uint32_t deviceId, uint32_t streamId);
    int32_t DumpException(const rtExceptionInfo& exception);
    int32_t GetExceptionDumpPath(std::string& path);
    int32_t SaveExceptionInfo(
        const std::string& fileName, const std::string& userTag, const std::vector<TensorInfo>& tensors);
    void ExceptionModeDowngrade();
    bool IsRepeatEnableException(DumpType type, const DumpConfig& dumpConfig);
    bool IsEnabledExceptionDump() const;
    int32_t RegisterExceptionDumpCallback(ExceptionDumpCallback callback);
    int32_t UnregisterExceptionDumpCallback(ExceptionDumpCallback callback);

#ifdef __ADUMP_LLT
    void Reset();
#endif

private:
    std::string CreateDumpPath(Path& dumpPath) const;
    bool FindExceptionOperator(const rtExceptionInfo& exception, DumpOperator& excOp);
    // pcie through 根因检测入口：DumpException 门控前调用，未开 dump 也执行。
    // regInfo 由 DumpException 入口统一取数引用传入（全链单次取数）。
    // preloadedArgs 是检测阶段加载的异常 args（加载成功时经 regInfo 交给落盘路径复用）。
    void DetectPcieThroughBeforeGate(
        const rtExceptionInfo& exception, ExceptionRegInfo& regInfo, DumpArgs& preloadedArgs);
    int32_t DumpArgsException(
        const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo);
    int32_t DumpArgsExceptionInner(
        const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo);
    int32_t DumpArgsExceptionDefault(
        const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo);
    int32_t DumpArgsExceptionFastRecovery(const rtExceptionInfo& exception) const;

    int32_t InvokeCallbacks(
        const rtExceptionInfo& exception, const ExceptionRegInfo& regInfo, std::vector<ExceptionDumpInfo>& dumpInfos,
        ExceptionDumpMode& finalMode);
    void DumpCallbackData(
        const rtExceptionInfo& exception, const std::vector<ExceptionDumpInfo>& dumpInfos, const std::string& dumpPath,
        const ExceptionRegInfo& regInfo);
    int32_t DumpNormalException(
        const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo);
    int32_t DumpNormalExceptionDefault(
        const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo);
    int32_t DumpDetailException(
        const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo);
    int32_t DumpExceptionWithCallbacks(
        const rtExceptionInfo& exception, const std::string& dumpPath, const ExceptionRegInfo& regInfo,
        int32_t (ExceptionDumper::*defaultDump)(const rtExceptionInfo&, const std::string&, const ExceptionRegInfo&));
    // 在符号化(DumpErrorSymbols)之前，提前同步把 _host.o 落盘，供后续按错误 PC 解析源码行使用。best-effort。
    // 返回真实落盘路径（超长名为哈希路径）供符号化消费；前置跳过/失败返回空串，由调用方回退按算子名推导。
    std::string DumpHostKernelBinBeforeSymbolize(const rtExceptionInfo& exception, const std::string& dumpPath) const;
    int32_t LoadTensorPluginLib();
    bool InitArgsExceptionMemory() const;
    std::string GetDumpSceneName() const;
    void Exit() const;
    bool coredumpStatus_{false};
    bool coredumpEnableComplete_{true};
    bool exceptionStatus_{false};
    bool argsExceptionStatus_{false};
    bool destructionFlag_{false};
    std::string dumpPath_;
    std::string extraDumpPath_;
    DumpSetting setting_;
    mutable std::mutex mutex_;
    std::deque<DumpOperator> agingOperators_;
    std::map<uint32_t, std::map<uint32_t, std::deque<DumpOperator>>> residentOperators_;
    std::vector<ExceptionDumpCallback> callbacks_;
    std::recursive_mutex callbackMutex_;
};

inline bool ExceptionDumper::GetExceptionStatus() const { return exceptionStatus_; }

inline bool ExceptionDumper::GetArgsExceptionStatus() const { return argsExceptionStatus_; }

inline bool ExceptionDumper::GetCoredumpStatus() const { return coredumpStatus_; }
} // namespace Adx
#endif // EXCEPTION_DUMPER_H
