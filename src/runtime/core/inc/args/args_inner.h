/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_ARGS_INNER_H
#define CCE_RUNTIME_ARGS_INNER_H

#include "common/enum_log.hpp"
#include "runtime/base.h"

#include <stddef.h>
#include "base.h"
#include "rts/rts.h"
#include <cstdint>
#include "runtime/rt_inner_task.h"
#include "runtime_handle_guard.h"

typedef struct {
    rtEngineType engineType; // only use for CHIP_DC kernel launch [vector enable]
    uint64_t timeout;        // unit: us
    bool blockTaskPrefetch;  // only use for kernel launch [tiling key sink]
    uint8_t rsv[5];
} rtTaskCfgExInfo_t;

struct TaskCfg {
    uint32_t isBaseValid;
    rtTaskCfgInfo_t base;
    uint32_t isExtendValid;
    rtTaskCfgExInfo_t extend;
};

struct ParaDetail {
    uint32_t type : 1; // 0：normal; 1:place holder
    uint32_t rsv : 31;
    size_t paraOffset;
    size_t paraSize;
    size_t dataOffset; // 仅place holder时有效
    cce::runtime::rtInnerObject handle_;
};

struct CpuKernelSysArgsInfo {
    size_t kernelNameOffset;
    size_t kernelNameSize;
    size_t soNameOffset;
    size_t soNameSize;
};

struct RtArgsHandle {
    void* buffer;
    size_t bufferSize; // buffer总大小
    size_t sysParamSize;
    size_t argsSize; // 当前实际args占用大小，即将来要进行H2D搬运的大小 = args table + place holder指向的数据区大小
    CpuKernelSysArgsInfo cpuKernelSysArgsInfo; // user for cpu kernel launch
    void* funcHandle;
    bool isGotPhBuff;
    bool isProcessedOverflow;
    uint8_t placeHolderNum;
    uint8_t realUserParamNum;
    uint8_t maxUserParamNum;
    uint8_t isFinalized : 1;
    uint8_t isParamUpdating : 1;
    uint8_t rsv1 : 6;
    uint8_t rsv2[2];
    cce::runtime::rtInnerObject handle_;
    ParaDetail para[0];
};

struct ArgsArrayInfo {
    void** argsArray;
    const void* launchFunc; // original func parameter from launch API, for Model RI task caching
};

struct SimtArgsArray {
    rtDim3 gridDim;
    rtDim3 blockDim;
    void** argsArray;
    size_t dynUbufSize;
    const void* launchFunc; // original func parameter from launch API, for Model RI task caching
};

struct SimtArgsHost {
    rtDim3 gridDim;
    rtDim3 blockDim;
    void* hostArgs;
    uint32_t argsSize;
    rtPlaceHolderInfo_t* placeHolderArray;
    uint32_t placeHolderNum;
    size_t dynUbufSize;
    const void* launchFunc; // original func parameter from launch API, for Model RI task caching
};

inline void InitSimtArgsArray(
    SimtArgsArray& input, const rtDim3& gridDim, const rtDim3& blockDim, void** argsArray, const size_t dynUbufSize,
    const void* launchFunc)
{
    input = {gridDim, blockDim, argsArray, dynUbufSize, launchFunc};
}

inline void InitSimtArgsHost(
    SimtArgsHost& input, const rtDim3& gridDim, const rtDim3& blockDim, void* hostArgs, const uint32_t argsSize,
    rtPlaceHolderInfo_t* placeHolderArray, const uint32_t placeHolderNum, const size_t dynUbufSize,
    const void* launchFunc)
{
    input = {gridDim, blockDim, hostArgs, argsSize, placeHolderArray, placeHolderNum, dynUbufSize, launchFunc};
}

enum ArgsType : int32_t {
    RT_ARGS_NON_CPU_EX = 1,
    RT_ARGS_CPU_EX,
    RT_ARGS_HANDLE,
    RT_ARGS_ARRAY,
    RT_SIMT_ARGS_ARRAY,
    RT_SIMT_ARGS_HOST,
    RT_ARGS_MAX
};
RT_ENUM_LOG_DECLARE_IN_NAMESPACE(ArgsTypeToString, ArgsType)

struct RtArgsWithType {
    ArgsType type;
    union {
        rtArgsEx_t* nonCpuArgsInfo;
        rtCpuKernelArgs_t* cpuArgsInfo;
        RtArgsHandle* argHandle;
        ArgsArrayInfo* argsArrayInfo;
        SimtArgsArray* simtArgsArray;
        SimtArgsHost* simtArgsHost;
    } args;
};

namespace cce {
namespace runtime {

template <>
struct RtInnerHandleAccessor<::ParaDetail> {
    static rtInnerObject* Get(::ParaDetail* realObj) { return &realObj->handle_; }
};

template <>
struct RtInnerHandleAccessor<::RtArgsHandle> {
    static rtInnerObject* Get(::RtArgsHandle* realObj) { return &realObj->handle_; }
};

constexpr uint32_t SIMT_IMPLICIT_PARAM_COUNT = 6U;
constexpr uint32_t SIMT_SYNC_COUNTER_SIZE = static_cast<uint32_t>(sizeof(uint64_t));
constexpr uint32_t SIMT_DIM_PARAM_SIZE = SIMT_IMPLICIT_PARAM_COUNT * static_cast<uint32_t>(sizeof(uint32_t));
constexpr uint32_t SIMT_IMPLICIT_PARAM_SIZE = SIMT_SYNC_COUNTER_SIZE + SIMT_DIM_PARAM_SIZE;

inline uint32_t GetSimtLaunchBlockDim(const rtDim3& gridDim)
{
    // The compiler traverses the full logical grid; only the SQE scheduling count is capped.
    // Cap each multiplication so even unvalidated uint32_t dimensions cannot overflow.
    const uint64_t xy = static_cast<uint64_t>(gridDim.x) * static_cast<uint64_t>(gridDim.y);
    const uint64_t cappedXy = (xy > UINT16_MAX) ? UINT16_MAX : xy;
    const uint64_t total = cappedXy * static_cast<uint64_t>(gridDim.z);
    return static_cast<uint32_t>((total > UINT16_MAX) ? UINT16_MAX : total);
}

} // namespace runtime
} // namespace cce

#endif // CCE_RUNTIME_KERNEL_H
