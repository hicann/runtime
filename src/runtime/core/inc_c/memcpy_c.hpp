/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_MEMCPY_C_HPP__
#define __CCE_RUNTIME_MEMCPY_C_HPP__

#include "runtime/mem.h"
#include "base.hpp"
#include "stream.hpp"
#include "starsv2_base.hpp"
#include "driver_types.hpp"
namespace cce {
namespace runtime {
void ConvertMappedAddrToDevice(Device* const device, void*& src, rtMemcpyKind_t& kind);
rtError_t GetPtrAttributes(const void* const ptr, rtPtrAttributes_t* const attributes);
rtError_t CheckMemAddrRangeValid(const void* const addr, const uint64_t size);
rtError_t CheckMemCpyAttr(
    const void* const dst, const void* const src, const rtMemcpyBatchAttr& memAttr, rtPtrAttributes_t& dstAttr,
    rtPtrAttributes_t& srcAttr);
struct MemcpyBatchTaskParamsInput;
struct MemcpyCaptureArgs;

rtError_t MemcopyAsyncPtr(
    void* const memcpyAddrInfo, const uint64_t destMax, const uint64_t count, Stream* stm,
    const std::shared_ptr<void>& guardMem, const rtTaskCfgInfo_t* const cfgInfo, const bool isMemcpyDesc);
rtError_t Memcpy2DAsync(
    void* const dst, const uint64_t dstPitch, const void* const src, const uint64_t srcPitch, const uint64_t width,
    const uint64_t height, const rtMemcpyKind_t kind, uint64_t* const realSize, Stream* const stm,
    const uint64_t fixedSize);
rtError_t MemcopyBatchAsync(
    AsyncDmaBatchInfo& batchInfo, uint64_t* const realCnt, uint64_t* const realSize, Stream* const stm,
    const MemcpyBatchTaskParamsInput* const params = nullptr);
rtError_t MemcopyAsync(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t cpySize, const rtMemcpyKind_t kind,
    Stream* const stm, uint64_t* const realSize, const std::shared_ptr<void>& guardMem = nullptr,
    const rtTaskCfgInfo_t* const cfgInfo = nullptr, const rtD2DAddrCfgInfo_t* const addrCfg = nullptr,
    MemcpyCaptureArgs* const captureArgs = nullptr);
rtError_t MemcopyAsyncForUBDma(
    void* const dst, const uint64_t destMax, const void* const src, const uint64_t cpySize, const rtMemcpyKind_t kind,
    Stream* const stm, const rtTaskCfgInfo_t* const cfgInfo = nullptr,
    const rtD2DAddrCfgInfo_t* const addrCfg = nullptr, MemcpyCaptureArgs* const captureArgs = nullptr);
rtError_t MemSetAsync(
    Stream* const stm, void* const ptr, const uint64_t destMax, const uint32_t fillVal, const uint64_t fillCount);
rtError_t SetMemcpyDesc(
    rtMemcpyDesc_t desc, const void* const srcAddr, const void* const dstAddr, const size_t count,
    const Device* const device);

rtError_t BatchSendH2DAsyncTask(
    void** const dsts, const size_t* const destMaxs, void** const srcs, const size_t* const sizes, const size_t count,
    Stream* const stm);
} // namespace runtime
} // namespace cce

#endif
