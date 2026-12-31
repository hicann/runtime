/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_ACL_API_ERROR_HPP
#define CCE_RUNTIME_ACL_API_ERROR_HPP

#include <cstdint>

#include "acl_api.hpp"
#include "runtime/mem_base.h"

namespace cce {
namespace runtime {

struct RtMemcpyCfgInfo;

class AclApiErrorDecorator final : public AclApi {
public:
    explicit AclApiErrorDecorator(Api* const impl) : AclApi(impl) {}

    rtError_t MemCopySync(
        void* const dst, const uint64_t destMax, const void* const src, const uint64_t count,
        const aclrtMemcpyKind kind, const rtMemcpyKind_t executionKind, const uint32_t checkKind) override;
    rtError_t MemSetSync(
        const void* const devPtr, const uint64_t maxCount, const int32_t value, const uint64_t count) override;
    rtError_t MemCopy2DSync(
        void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
        const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind) override;
    rtError_t MemCopy2DAsync(
        void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch, const uint64_t width,
        const uint64_t height, const aclrtMemcpyKind aclKind, const rtMemcpyKind_t executionKind,
        Stream* const stream) override;
    rtError_t GetAvailEventNum(uint32_t* const eventCount) override;
    rtError_t DeviceGetStreamPriorityRange(int32_t* const leastPriority, int32_t* const greatestPriority) override;
    rtError_t GetFreeStreamNum(uint32_t* const streamCount) override;
    rtError_t GetThreadLastTaskId(uint32_t* const taskId) override;
    rtError_t DevMalloc(
        void** const devPtr, const uint64_t size, const aclrtMemMallocPolicy policy, const uint64_t alignedSize,
        const rtMemType_t type, const uint16_t moduleId) override;
    rtError_t DevMallocCached(
        void** const devPtr, const uint64_t size, const aclrtMemMallocPolicy policy, const uint64_t alignedSize,
        const rtMemType_t type, const uint16_t moduleId) override;
    rtError_t DevMalloc(
        void** const devPtr, const uint64_t size, const aclrtMemMallocPolicy policy, const rtMallocAdvise advise,
        const aclrtMallocConfig* const cfg) override;
    rtError_t PtrGetAttributes(const void* const ptr, aclrtPtrAttributes* const attributes) override;
    rtError_t FlushCache(const uint64_t devPtr, const size_t size) override;
    rtError_t InvalidCache(const uint64_t devPtr, const size_t size) override;
    rtError_t DevFree(void* const devPtr) override;
    rtError_t DeviceSynchronize(const int32_t timeout) override;
    rtError_t MemGetInfoEx(
        const aclrtMemAttr attr, const rtMemInfoType_t executionType, size_t* const free, size_t* const total) override;
    rtError_t GetMemUsageInfo(
        const int32_t deviceId, rtMemUsageInfo_t* const memUsageInfo, const size_t inputNum,
        size_t* const outputNum) override;
    rtError_t CheckMemType(
        void** const addrList, const uint32_t size, const uint32_t memType, uint32_t* const checkResult,
        const uint32_t reserve) override;

    rtError_t MemcpyAsync(
        void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind aclKind,
        rtMemcpyKind_t executionKind, Stream* stm, const rtD2DAddrCfgInfo_t* addrCfg = nullptr,
        const rtMemcpyConfig_t* memcpyConfig = nullptr, const rtTaskCfgInfo_t* cfgInfo = nullptr, bool checkKind = true,
        MemcpyCaptureArgs* captureArgs = nullptr) override;
    rtError_t MemcpyAsyncWithDesc(
        void* desc, Stream* stm, aclrtMemcpyKind aclKind, rtMemcpyKind executionKind) override;

    rtError_t DeviceGetBareTgid(uint32_t* pid) override;

    rtError_t MemRegisterUbSegment(void* addr, size_t size) override;
    rtError_t MemGetHandleForAddressRange(
        void* ptr, size_t size, aclrtMemRangeHandleType handleType, uint64_t flags, void* handle) override;
    rtError_t GetDevice(int32_t* deviceId) override;

    rtError_t MemsetAsync(void* devPtr, uint64_t maxCount, int32_t value, uint64_t count, Stream* stm) override;
    rtError_t MemcpyBatch(
        void** dsts, void** srcs, size_t* sizes, size_t numBatches, rtMemcpyBatchAttr* attrs, size_t* attrsIndexes,
        size_t numAttrs, size_t* failIndex) override;
    rtError_t MemcpyBatchAsync(
        void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t numBatches,
        const rtMemcpyBatchAttr* attrs, const size_t* attrsIndexes, size_t numAttrs, size_t* failIndex,
        Stream* stm) override;
    rtError_t MemsetD32(void* ptr, uint64_t memSize, uint32_t value, uint64_t N) override;
    rtError_t MemsetD32Async(void* ptr, uint64_t memSize, uint32_t value, uint64_t N, Stream* stm) override;
    rtError_t SetMemcpyDesc(
        void* desc, const void* srcAddr, const void* dstAddr, size_t count, aclrtMemcpyKind aclKind,
        rtMemcpyKind executionKind, rtMemcpyConfig_t* config) override;
    rtError_t ReduceAsync(
        void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
        rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm) override;
    rtError_t ReduceAsyncV2(
        void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
        rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm, void* overflowAddr) override;
    rtError_t CtxGetOverflowAddr(void** overflowAddr) override;

    rtError_t DeviceGetLimit(
        const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, uint32_t* const value) override;

    rtError_t DeviceSetLimit(
        const int32_t deviceId, const aclrtDeviceLimit limit, const rtLimitType_t executionLimit,
        const uint32_t value) override;

    rtError_t DeviceGetSuspendConfig(const int32_t deviceId, rtDeviceSuspendConfig* const config) override;

    rtError_t DeviceSetSuspendConfig(
        const int32_t deviceId, const aclrtDeviceSuspendMode mode, const rtDeviceSuspendConfig* const config) override;

    rtError_t DeviceL2CacheFlush() override;

    rtError_t DeviceResumeExecution(const int32_t deviceId, const uint32_t flag) override;

    rtError_t DeviceSuspendExecution(const int32_t deviceId, const uint32_t flag) override;

    rtError_t DeviceTaskAbort(const int32_t deviceId, const uint32_t timeout) override;

    rtError_t EventCreate(Event** const event, const uint64_t flag) override;

    rtError_t EventCreateEx(Event** const event, const uint64_t flag) override;

    rtError_t EventDestroy(Event* event) override;

private:
    rtError_t MemcpyAsyncCheckParam(rtMemcpyKind_t kind, const Stream* stm, aclrtMemcpyKind aclKind) const;
    rtError_t MemcpyAsyncCheckAddrCfg(uint64_t destMax, uint64_t count, const rtD2DAddrCfgInfo_t* addrCfg) const;
    rtError_t MemcpyAsyncCheckExLocation(
        bool checkKind, rtMemcpyKind_t kind, const void* src, const void* dst, aclrtMemcpyKind aclKind) const;
    rtError_t GetMemcpyConfigInfo(
        RtMemcpyCfgInfo* configInfo, const rtMemcpyConfig_t* memcpyConfig, bool isAsync) const;
    rtError_t GetMemcpyConfigAttr(rtMemcpyAttribute_t* attr, RtMemcpyCfgInfo* configInfo) const;
    rtError_t CheckMemcpyCfg(const RtMemcpyCfgInfo* configInfo, bool isAsync) const;
    rtError_t MemcpyAsyncPtr(
        void* memcpyAddrInfo, uint64_t destMax, uint64_t count, Stream* stm, const rtTaskCfgInfo_t* cfgInfo) const;

    rtError_t MemCopy2DCheckParam(
        const void* const dst, const uint64_t dpitch, const void* const src, const uint64_t spitch,
        const uint64_t width, const uint64_t height, const rtMemcpyKind_t executionKind,
        const aclrtMemcpyKind aclKind) const;
    rtError_t GetLocationType(
        const void* const src, const void* const dst, rtMemLocationType& srcLocationType,
        rtMemLocationType& srcRealLocation, rtMemLocationType& dstLocationType,
        rtMemLocationType& dstRealLocation) const;
    rtError_t MemcpyKindAutoCorrect(
        const rtMemLocationType srcLocationType, const rtMemLocationType dstLocationType, rtMemcpyKind_t* kind,
        const aclrtMemcpyKind aclKind) const;
    rtError_t MemcpyAsyncCheckLocation(
        bool checkKind, rtMemcpyKind_t& copyKind, const void* const src, const void* const dst,
        bool isUserRequireToCheckPinnedMem, bool& isD2HorH2DInvolvePageableMemory, const aclrtMemcpyKind aclKind) const;
    rtError_t StreamSynchronize(Stream* const stm, const int32_t timeout) const;
};

} // namespace runtime
} // namespace cce

#endif
