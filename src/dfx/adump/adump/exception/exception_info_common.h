/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef EXCEPTION_INFO_COMMON_H
#define EXCEPTION_INFO_COMMON_H

#include <string>
#include "runtime/rt.h"

namespace Adx {

class DumpArgs;

// 异常现场的入口单次取数结果，沿 dump 调用链以 const 引用透传。
struct ExceptionRegInfo {
    uint32_t coreNum;
    rtExceptionErrRegInfo_t* errRegInfo;
    // 入口（pcie through 预检）已从 device 拷回的异常 args；为空表示没有，消费方自行加载。
    // 非拥有指针，指向调用链入口的栈对象，仅在单次异常处理内有效。
    // 不加默认成员初始化器：C++11 下会让本结构体不再是聚合体。构造点统一用 ExceptionRegInfo{}
    // 值初始化（全部成员置 0），需要显式赋值的用 ExceptionRegInfo{coreNum, errReg, nullptr}。
    DumpArgs* preloadedArgs;
};

enum class KernelMixType { NONE, AIC, AIV };

class ExceptionInfoCommon {
public:
    static int32_t GetExceptionInfo(const rtExceptionInfo& exception, rtExceptionArgsInfo_t& exceptionArgsInfo);
    static int32_t GetExceptionRegInfo(const rtExceptionInfo& exception, ExceptionRegInfo& exceptionRegInfo);
    static int32_t GetBinDataFromHandle(rtBinHandle binHandle, std::string& binData, uint32_t& binSize);
    static std::string GetExceptionTaskTypeName(const rtExceptionInfo& exception);
    static bool IsSupportExceptionDump(const rtExceptionInfo& exception);
    static bool IsSupportDefaultExceptionDump(const rtExceptionInfo& exception);
    static std::string GetKernelNameWithoutMixSuffix(const std::string& kernelName);
    static std::string GetExceptionKernelName(const rtExceptionInfo& exception);
    static int32_t GetKernelDeviceAddr(rtBinHandle binHandle, void*& devAddr);
    static KernelMixType GetKernelMixType(const std::string& kernelName);
};
} // namespace Adx
#endif
