/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef TEST_RUNTIME_STUB_H
#define TEST_RUNTIME_STUB_H

#include "runtime/base.h"
#include "runtime/mem.h"
#include "runtime/runtime/stream.h"

// 设置流状态桩的返回值：rtStreamGetCaptureInfo 返回 captureStatus，rtStreamGetFlags 返回 streamFlags
void SetStubStreamState(rtStreamCaptureStatus captureStatus, uint32_t streamFlags);
// rtMemcpyEx 的默认实现，供需要在统计调用的同时保持默认拷贝行为的用例转调。
rtError_t rtMemcpyExDefault(void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtMemcpyKind_t kind);

// 捕获态模型句柄桩：rtStreamGetCaptureInfo 返回的 captureMdl
void SetStubCaptureModel(rtModel_t mdl);

// 获取流状态桩的当前返回值
void GetStubStreamState(rtStreamCaptureStatus& captureStatus, uint32_t& streamFlags);

void SetStubCcMode(int32_t mode, rtError_t result);

// 模拟当前线程 context 所属设备号（pcie through 缓存键对齐校验用），默认 0
void SetStubDeviceId(int32_t devId);

// pcie through AddrRange 桩：设置 rtHostGetDevicePointerAddrRange 的返回码/区间数/区间值
void SetStubPcieThroughAddrRange(rtError_t ret, uint32_t count, uintptr_t start, uintptr_t end);
void SetStubCcModeForDevice(int32_t deviceId, int32_t mode, rtError_t result);
uint32_t GetStubCcModeQueryCount();

// 回调注册桩：取回最近一次注册的流状态/图销毁回调（UT 断言注册行为与手动触发回收用）
rtStreamStateCallback GetStubStreamStateCallback();
rtCallback_t GetStubModelDestroyCallback();

// 图销毁注册桩扩展：注册计数/失败注入/手动触发回调（UT 校验 (model,fn) 去重幂等与擦除复用）
void ResetStubModelDestroyRegister();
uint32_t GetStubModelDestroyRegisterCount();
void SetStubModelDestroyRegisterResult(rtError_t result);
void InvokeStubModelDestroyCallback();

#endif // TEST_RUNTIME_STUB_H
