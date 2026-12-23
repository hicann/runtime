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
        void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind kind,
        rtMemcpyKind_t executionKind, uint32_t checkKind) override;
    rtError_t MemSetSync(const void* devPtr, uint64_t maxCount, int32_t value, uint64_t count) override;
    rtError_t MemCopy2DSync(
        void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
        aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind) override;
    rtError_t MemCopy2DAsync(
        void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
        aclrtMemcpyKind aclKind, rtMemcpyKind_t executionKind, Stream* stream) override;
    rtError_t GetAvailEventNum(uint32_t* const eventCount) override;
    rtError_t DeviceGetStreamPriorityRange(int32_t* const leastPriority, int32_t* const greatestPriority) override;
    rtError_t GetFreeStreamNum(uint32_t* const streamCount) override;

    rtError_t MemcpyAsync(
        void* dst, uint64_t destMax, const void* src, uint64_t count, aclrtMemcpyKind aclKind,
        rtMemcpyKind_t executionKind, Stream* stm, const rtD2DAddrCfgInfo_t* addrCfg = nullptr,
        const rtMemcpyConfig_t* memcpyConfig = nullptr, const rtTaskCfgInfo_t* cfgInfo = nullptr, bool checkKind = true,
        MemcpyCaptureArgs* captureArgs = nullptr) override;
    rtError_t MemcpyAsyncWithDesc(
        void* desc, Stream* stm, aclrtMemcpyKind aclKind, rtMemcpyKind executionKind) override;

private:
    rtError_t MemcpyAsyncCheckParam(rtMemcpyKind_t kind, const Stream* stm, aclrtMemcpyKind aclKind) const;
    rtError_t MemcpyAsyncCheckAddrCfg(uint64_t destMax, uint64_t count, const rtD2DAddrCfgInfo_t* addrCfg) const;
    rtError_t MemcpyAsyncCheckExLocation(
        bool checkKind, rtMemcpyKind_t kind, const void* src, const void* dst, aclrtMemcpyKind aclKind) const;
    rtError_t GetMemcpyConfigInfo(RtMemcpyCfgInfo* configInfo, const rtMemcpyConfig_t* memcpyConfig, bool isAsync);
    rtError_t GetMemcpyConfigAttr(rtMemcpyAttribute_t* attr, RtMemcpyCfgInfo* configInfo) const;
    rtError_t CheckMemcpyCfg(const RtMemcpyCfgInfo* configInfo, bool isAsync) const;
    rtError_t MemcpyAsyncPtr(
        void* memcpyAddrInfo, uint64_t destMax, uint64_t count, Stream* stm, const rtTaskCfgInfo_t* cfgInfo,
        bool isMemcpyDesc);

    rtError_t MemCopy2DCheckParam(
        const void* dst, uint64_t dpitch, const void* src, uint64_t spitch, uint64_t width, uint64_t height,
        rtMemcpyKind_t executionKind, aclrtMemcpyKind aclKind) const;
    rtError_t GetLocationType(
        const void* src, const void* dst, rtMemLocationType& srcLocationType, rtMemLocationType& srcRealLocation,
        rtMemLocationType& dstLocationType, rtMemLocationType& dstRealLocation) const;
    rtError_t MemcpyKindAutoCorrect(
        rtMemLocationType srcLocationType, rtMemLocationType dstLocationType, rtMemcpyKind_t* kind,
        aclrtMemcpyKind aclKind) const;
    rtError_t MemcpyAsyncCheckLocation(
        bool checkKind, rtMemcpyKind_t& copyKind, const void* src, const void* dst, bool isUserRequireToCheckPinnedMem,
        bool& isD2HorH2DInvolvePageableMemory, aclrtMemcpyKind aclKind) const;
    rtError_t StreamSynchronize(Stream* const stm, const int32_t timeout);
};

} // namespace runtime
} // namespace cce

#endif
