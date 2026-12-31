/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_ACL_API_HPP
#define CCE_RUNTIME_ACL_API_HPP

#include "runtime/rt_inner_device.h"
#include "runtime/dev.h"
#include <cstdint>

#include "acl_rt.h"
#include "runtime/mem.h"
#include "runtime/rt_external_mem.h"
#include "runtime/mem.h"

namespace cce {
namespace runtime {

class Api;
class Stream;
class Event;
struct rtD2DAddrCfgInfo_t;
struct MemcpyCaptureArgs;

class AclApi {
public:
    virtual ~AclApi() = default;

    AclApi(const AclApi&) = delete;
    AclApi& operator=(const AclApi&) = delete;
    AclApi(AclApi&&) = delete;
    AclApi& operator=(AclApi&&) = delete;

    virtual rtError_t MemCopySync(
        void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind kind,
        rtMemcpyKind_t executionKind, uint32_t checkKind) = 0;
    virtual rtError_t MemSetSync(const void* devPtr, uint64_t maxCount, int32_t value, uint64_t count) = 0;
    virtual rtError_t MemCopy2DSync(
        void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
        aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind) = 0;
    virtual rtError_t MemCopy2DAsync(
        void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
        aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind, Stream* stream) = 0;
    virtual rtError_t GetAvailEventNum(uint32_t* const eventCount) = 0;
    virtual rtError_t DeviceGetStreamPriorityRange(int32_t* const leastPriority, int32_t* const greatestPriority) = 0;
    virtual rtError_t GetFreeStreamNum(uint32_t* const streamCount) = 0;
    virtual rtError_t GetThreadLastTaskId(uint32_t* const taskId) = 0;
    virtual rtError_t DevMalloc(
        void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, uint64_t alignedSize, rtMemType_t type,
        uint16_t moduleId) = 0;
    virtual rtError_t DevMallocCached(
        void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, uint64_t alignedSize, rtMemType_t type,
        uint16_t moduleId) = 0;
    virtual rtError_t DevMalloc(
        void** devPtr, uint64_t size, aclrtMemMallocPolicy policy, rtMallocAdvise advise,
        const aclrtMallocConfig* cfg) = 0;
    virtual rtError_t PtrGetAttributes(const void* ptr, aclrtPtrAttributes* attributes) = 0;
    virtual rtError_t FlushCache(uint64_t devPtr, size_t size) = 0;
    virtual rtError_t InvalidCache(uint64_t devPtr, size_t size) = 0;
    virtual rtError_t DevFree(void* devPtr) = 0;
    virtual rtError_t DeviceSynchronize(int32_t timeout = -1) = 0;
    virtual rtError_t MemGetInfoEx(aclrtMemAttr attr, rtMemInfoType_t executionType, size_t* free, size_t* total) = 0;
    virtual rtError_t GetMemUsageInfo(
        int32_t deviceId, rtMemUsageInfo_t* memUsageInfo, size_t inputNum, size_t* outputNum) = 0;
    virtual rtError_t CheckMemType(
        void** addrList, uint32_t size, uint32_t memType, uint32_t* checkResult, uint32_t reserve) = 0;

    virtual rtError_t MemcpyAsync(
        void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind aclKind,
        rtMemcpyKind_t executionKind, Stream* stm, const rtD2DAddrCfgInfo_t* addrCfg = nullptr,
        const rtMemcpyConfig_t* memcpyConfig = nullptr, const rtTaskCfgInfo_t* cfgInfo = nullptr, bool checkKind = true,
        MemcpyCaptureArgs* captureArgs = nullptr) = 0;
    virtual rtError_t MemcpyAsyncWithDesc(
        void* desc, Stream* stm, aclrtMemcpyKind aclKind, rtMemcpyKind executionKind) = 0;

    virtual rtError_t DeviceGetBareTgid(uint32_t* pid) = 0;

    virtual rtError_t MemRegisterUbSegment(void* addr, size_t size) = 0;
    virtual rtError_t MemGetHandleForAddressRange(
        void* ptr, size_t size, aclrtMemRangeHandleType handleType, uint64_t flags, void* handle) = 0;
    virtual rtError_t GetDevice(int32_t* deviceId) = 0;

    virtual rtError_t MemsetAsync(void* devPtr, uint64_t maxCount, int32_t value, uint64_t count, Stream* stm) = 0;
    virtual rtError_t MemcpyBatch(
        void** dsts, void** srcs, size_t* sizes, size_t numBatches, rtMemcpyBatchAttr* attrs, size_t* attrsIndexes,
        size_t numAttrs, size_t* failIndex) = 0;
    virtual rtError_t MemcpyBatchAsync(
        void** dsts, const size_t* destMaxs, void** srcs, const size_t* sizes, size_t numBatches,
        const rtMemcpyBatchAttr* attrs, const size_t* attrsIndexes, size_t numAttrs, size_t* failIndex,
        Stream* stm) = 0;
    virtual rtError_t MemsetD32(void* ptr, uint64_t memSize, uint32_t value, uint64_t N) = 0;
    virtual rtError_t MemsetD32Async(void* ptr, uint64_t memSize, uint32_t value, uint64_t N, Stream* stm) = 0;
    virtual rtError_t SetMemcpyDesc(
        void* desc, const void* srcAddr, const void* dstAddr, size_t count, aclrtMemcpyKind aclKind,
        rtMemcpyKind executionKind, rtMemcpyConfig_t* config) = 0;
    virtual rtError_t ReduceAsync(
        void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
        rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm) = 0;
    virtual rtError_t ReduceAsyncV2(
        void* dst, const void* src, uint64_t count, aclrtReduceKind aclKind, aclDataType aclType,
        rtRecudeKind_t executionKind, rtDataType_t executionType, Stream* stm, void* overflowAddr) = 0;
    virtual rtError_t CtxGetOverflowAddr(void** overflowAddr) = 0;

    virtual rtError_t DeviceGetLimit(
        const aclrtDeviceLimit limit, const rtLimitType_t executionLimit, uint32_t* const value) = 0;

    virtual rtError_t DeviceSetLimit(
        const int32_t deviceId, const aclrtDeviceLimit limit, const rtLimitType_t executionLimit,
        const uint32_t value) = 0;

    virtual rtError_t DeviceGetSuspendConfig(const int32_t deviceId, rtDeviceSuspendConfig* const config) = 0;

    virtual rtError_t DeviceSetSuspendConfig(
        const int32_t deviceId, const aclrtDeviceSuspendMode mode, const rtDeviceSuspendConfig* const config) = 0;

    virtual rtError_t DeviceL2CacheFlush() = 0;

    virtual rtError_t DeviceResumeExecution(const int32_t deviceId, const uint32_t flag) = 0;

    virtual rtError_t DeviceSuspendExecution(const int32_t deviceId, const uint32_t flag) = 0;

    virtual rtError_t DeviceTaskAbort(const int32_t deviceId, const uint32_t timeout) = 0;

    virtual rtError_t EventCreate(Event** const event, const uint64_t flag) = 0;

    virtual rtError_t EventCreateEx(Event** const event, const uint64_t flag) = 0;

    virtual rtError_t EventDestroy(Event* event) = 0;

    static AclApi* Instance();
    void SetImpl(Api* const impl) { impl_ = impl; }
    Api* GetImpl() const { return impl_; }

protected:
    explicit AclApi(Api* const impl) : impl_(impl) {}

    Api* impl_;
};

} // namespace runtime
} // namespace cce

#endif
