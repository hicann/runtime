/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include "mockcpp/mockcpp.hpp"
#include "dump_memory.h"
#include "runtime/mem.h"
#include "error_codes/rt_error_codes.h"
#include "adump_pub.h"

using namespace Adx;

class DumpMemoryUtest : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }

private:
};

TEST_F(DumpMemoryUtest, Test_CopyDeviceToHost)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};

    // success
    void* hostMem = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData));
    EXPECT_TRUE(hostMem != nullptr);
    EXPECT_EQ(std::string(reinterpret_cast<char*>(hostMem)), std::string(stubData));
    DumpMemory::FreeHost(hostMem);

    // input nullptr or 0
    void* hostMemNull = DumpMemory::CopyDeviceToHost(nullptr, 0);
    EXPECT_TRUE(hostMemNull == nullptr);

    // rtMallocHost failed.
    rtError_t retError = -1;
    MOCKER(rtMallocHost).stubs().will(returnValue(retError)).then(returnValue(RT_ERROR_NONE));
    hostMemNull = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData));
    EXPECT_TRUE(hostMemNull == nullptr);

    // rtMemcpy failed.
    MOCKER(rtMemcpy).stubs().will(returnValue(retError));
    hostMemNull = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData));
    EXPECT_TRUE(hostMemNull == nullptr);
}

TEST_F(DumpMemoryUtest, Test_CopyHostToDevice)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};

    // success
    void* devMem = DumpMemory::CopyHostToDevice(stubData, sizeof(stubData));
    EXPECT_TRUE(devMem != nullptr);
    EXPECT_EQ(std::string(reinterpret_cast<char*>(devMem)), std::string(stubData));
    DumpMemory::FreeDevice(devMem);

    // input nullptr or 0
    void* devMemNull = DumpMemory::CopyHostToDevice(nullptr, 0);
    EXPECT_TRUE(devMemNull == nullptr);

    // rtMalloc failed.
    rtError_t retError = -1;
    MOCKER(rtMalloc).stubs().will(returnValue(retError)).then(returnValue(RT_ERROR_NONE));
    devMemNull = DumpMemory::CopyHostToDevice(stubData, sizeof(stubData));
    EXPECT_TRUE(devMemNull == nullptr);

    // rtMemcpy failed.
    MOCKER(rtMemcpy).stubs().will(returnValue(retError));
    devMemNull = DumpMemory::CopyHostToDevice(stubData, sizeof(stubData));
    EXPECT_TRUE(devMemNull == nullptr);
}

// 回归测试: CopyHostToDevice 的 rtMemcpy 失败路径必须用 rtFree(释放 device 内存)
// 而非 rtFreeHost(释放 host 内存)。devMem 来自 rtMalloc(RT_MEMORY_HBM),
// 用 rtFreeHost 释放会失败并泄漏 device 内存。
TEST_F(DumpMemoryUtest, Test_CopyHostToDevice_MemcpyFail_ReleaseWithRtFree)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};
    rtError_t retError = -1;

    // 确保 rtMalloc 成功, 不依赖真实 HBM 环境, 以进入 memcpy 失败路径
    MOCKER(rtMalloc).stubs().will(returnValue(RT_ERROR_NONE));
    // malloc 成功, memcpy 失败 -> 进入错误释放路径
    MOCKER(rtMemcpy).stubs().will(returnValue(retError));
    // 期望: 错误路径调用 rtFree(device) 一次, 不调用 rtFreeHost(host)
    MOCKER(rtFree).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER(rtFreeHost).expects(never());

    void* devMemNull = DumpMemory::CopyHostToDevice(stubData, sizeof(stubData));
    EXPECT_TRUE(devMemNull == nullptr);
    // TearDown() 中的 GlobalMockObject::verify() 校验上述 expects 是否满足
}

TEST_F(DumpMemoryUtest, Test_CopyFunctions_NullOrZeroInput)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};

    // null pointer input
    EXPECT_TRUE(DumpMemory::CopyHostToHost(nullptr, sizeof(stubData)) == nullptr);
    EXPECT_TRUE(DumpMemory::CopyPcieThroughToHost(nullptr, sizeof(stubData)) == nullptr);
    EXPECT_TRUE(DumpMemory::CopyDeviceToHostEx(nullptr, sizeof(stubData)) == nullptr);
    EXPECT_TRUE(DumpMemory::CopyHostToDevice(nullptr, sizeof(stubData)) == nullptr);

    // zero size input
    EXPECT_TRUE(DumpMemory::CopyHostToHost(stubData, 0UL) == nullptr);
    EXPECT_TRUE(DumpMemory::CopyPcieThroughToHost(stubData, 0UL) == nullptr);
    EXPECT_TRUE(DumpMemory::CopyDeviceToHostEx(stubData, 0UL) == nullptr);
    EXPECT_TRUE(DumpMemory::CopyHostToDevice(stubData, 0UL) == nullptr);
}

TEST_F(DumpMemoryUtest, Test_CopyDeviceToHostEx_RtMallocHostFailed)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};
    rtError_t retError = -1;
    MOCKER(rtMallocHost).stubs().will(returnValue(retError));
    EXPECT_TRUE(DumpMemory::CopyDeviceToHostEx(stubData, sizeof(stubData)) == nullptr);
}

TEST_F(DumpMemoryUtest, Test_HostMemoryGuardMacro)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};
    void* hostMem = nullptr;
    {
        hostMem = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData));
        EXPECT_TRUE(hostMem != nullptr);
        EXPECT_EQ(std::string(reinterpret_cast<char*>(hostMem)), std::string(stubData));
        HOST_RT_MEMORY_GUARD(hostMem);
    }
    EXPECT_TRUE(hostMem == nullptr);
}

TEST_F(DumpMemoryUtest, Test_DeviceMemoryGuardMacro)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};
    void* devMem = nullptr;
    {
        devMem = DumpMemory::CopyHostToDevice(stubData, sizeof(stubData));
        EXPECT_TRUE(devMem != nullptr);
        EXPECT_EQ(std::string(reinterpret_cast<char*>(devMem)), std::string(stubData));
        DEVICE_RT_MEMORY_GUARD(devMem);
    }
    EXPECT_TRUE(devMem == nullptr);
}

static rtError_t RtMallocHostOkStub(void** hostPtr, uint64_t size, const uint16_t moduleId)
{
    (void)moduleId;
    *hostPtr = std::malloc(static_cast<size_t>(size));
    return *hostPtr != nullptr ? RT_ERROR_NONE : static_cast<rtError_t>(-1);
}

// worker 内首次拷贝失败后重绑 context 重试成功：覆盖 retry 成功日志分支
TEST_F(DumpMemoryUtest, Test_CopyDeviceToHost_RetryAfterRebindSuccess)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};
    DumpMemory::SaveCurrentContext();
    DumpMemory::SetDeviceIdHint(0);
    const rtError_t retError = static_cast<rtError_t>(-1);
    // 首次 rtMallocHost 失败，重试时真实分配内存
    MOCKER(rtMallocHost).stubs().will(returnValue(retError)).then(invoke(RtMallocHostOkStub));
    MOCKER(rtMemcpy).stubs().will(returnValue(RT_ERROR_NONE));
    void* hostMem = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData), 0);
    EXPECT_TRUE(hostMem != nullptr);
    DumpMemory::FreeHost(hostMem);
}

// 地址预校验统一封装：rtMemGetInfoByType 返回 207000（FEATURE_NOT_SUPPORT）时判为不支持，
// CheckDeviceMemory 视为通过（跳过校验由调用方直接尝试拷贝）；其他错误判为非法。
TEST_F(DumpMemoryUtest, Test_CheckDeviceAddr_FeatureNotSupport)
{
    const int32_t addr = 0;
    // 芯片/驱动不支持地址校验接口
    MOCKER(rtMemGetInfoByType).stubs().will(returnValue(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    EXPECT_EQ(DumpMemory::CheckDeviceAddr(0, &addr), DeviceAddrCheckResult::kNotSupported);
    // CheckDeviceMemory 对不支持场景返回成功（不阻断后续拷贝）
    EXPECT_EQ(DumpMemory::CheckDeviceMemory(0, &addr), ADUMP_SUCCESS);
    GlobalMockObject::verify();

    // 其他错误码仍判为地址非法
    MOCKER(rtMemGetInfoByType).stubs().will(returnValue(static_cast<rtError_t>(1)));
    EXPECT_EQ(DumpMemory::CheckDeviceAddr(0, &addr), DeviceAddrCheckResult::kInvalid);
    EXPECT_EQ(DumpMemory::CheckDeviceMemory(0, &addr), ADUMP_FAILED);
    GlobalMockObject::verify();

    // 正常返回且 flag=true 判为合法
    MOCKER(rtMemGetInfoByType).stubs().will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(DumpMemory::CheckDeviceAddr(0, &addr), DeviceAddrCheckResult::kValid);
    EXPECT_EQ(DumpMemory::CheckDeviceMemory(0, &addr), ADUMP_SUCCESS);
}
