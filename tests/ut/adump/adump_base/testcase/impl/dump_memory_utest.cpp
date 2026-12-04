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

using namespace Adx;

class DumpMemoryUtest : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }

private:
};

namespace {
// EnsureDeviceBound 末级兜底（rtSetDevice 之后）回验用的桩。
// device 号取一个不会出现在 context 分槽里的值：SaveCurrentContext 按 rtGetDevice 的
// 返回值分槽，而本文件所有用例里该桩恒为 0，故这个号的分槽必为空，用例稳定走到末级兜底，
// 不会被其它用例留下的分槽状态短路。
constexpr int32_t kUnboundDevId = 63;

// rtCtxGetCurrent 桩：首次返回空 context（快路径不命中），之后返回非空（供末级回验）。
int32_t g_ctxGetCurrentCalls = 0;
rtError_t NullThenValidCtxStub(rtContext_t* ctx)
{
    if (ctx != nullptr) {
        ++g_ctxGetCurrentCalls;
        *ctx = (g_ctxGetCurrentCalls == 1) ? nullptr : reinterpret_cast<rtContext_t>(0x1);
    }
    return RT_ERROR_NONE;
}

// rtGetDevice 桩：恒回填 g_stubCurrentDevice，用来构造"设备号没切过去"。
int32_t g_stubCurrentDevice = 0;
rtError_t ReturnStubDeviceStub(int32_t* devId)
{
    if (devId != nullptr) {
        *devId = g_stubCurrentDevice;
    }
    return RT_ERROR_NONE;
}

// 并发请求不同的设备号：worker 的绑定只认任务自带的 devId 快照，不读任何进程级共享提示。
// 两个任务交错投递（A=7 号、B=9 号），worker 必须分别为两个任务各做一次设备绑定，
// 且每次绑定用的都是该任务自己的号——若还存在"后到者覆盖全局 hint"的口径，
// 先投递的任务就会被后到者改成同一张卡（下面的断言会看到重复的号）。
int32_t g_boundDevIds[4] = {-1, -1, -1, -1};
int32_t g_boundDevIdCount = 0;
rtError_t RecordBoundDevIdStub(int32_t devId)
{
    if (g_boundDevIdCount < 4) {
        g_boundDevIds[g_boundDevIdCount] = devId;
    }
    ++g_boundDevIdCount;
    g_stubCurrentDevice = devId; // rtSetDevice 真的切过去，末级回验才能通过
    return RT_ERROR_NONE;
}

// rtCtxGetCurrent 桩：恒回填非空 context，让"快路径"只在设备号也一致时才成立。
rtError_t AlwaysValidCtxStub(rtContext_t* ctx)
{
    if (ctx != nullptr) {
        *ctx = reinterpret_cast<rtContext_t>(0x1);
    }
    return RT_ERROR_NONE;
}
} // namespace

// rtSetDevice 成功但当前设备号仍停在别的卡：末级兜底必须判失败，不能把"切了设备号"
// 当成"拿到了目标卡的 context"——否则后续 D2H 会在错误 context 下读目标卡地址（跨卡读），
// 或 rtMallocHost 报 context 为空、落盘写等长零占位。
TEST_F(DumpMemoryUtest, Test_EnsureDeviceBound_RtSetDeviceOkButDeviceNotSwitched)
{
    g_ctxGetCurrentCalls = 0;
    g_stubCurrentDevice = 0; // 切完仍停在 0 号卡，不是请求的卡
    MOCKER(rtCtxGetCurrent).stubs().will(invoke(NullThenValidCtxStub));
    MOCKER(rtGetDevice).stubs().will(invoke(ReturnStubDeviceStub));
    MOCKER(rtSetDevice).stubs().will(returnValue(static_cast<rtError_t>(RT_ERROR_NONE)));
    EXPECT_FALSE(DumpMemory::EnsureDeviceBound(kUnboundDevId));
}

// 对照：回验时设备号回到请求的卡，同一条兜底路径应判成功。
TEST_F(DumpMemoryUtest, Test_EnsureDeviceBound_RtSetDeviceOkAndDeviceMatches)
{
    g_ctxGetCurrentCalls = 0;
    g_stubCurrentDevice = kUnboundDevId;
    MOCKER(rtCtxGetCurrent).stubs().will(invoke(NullThenValidCtxStub));
    MOCKER(rtGetDevice).stubs().will(invoke(ReturnStubDeviceStub));
    MOCKER(rtSetDevice).stubs().will(returnValue(static_cast<rtError_t>(RT_ERROR_NONE)));
    EXPECT_TRUE(DumpMemory::EnsureDeviceBound(kUnboundDevId));
}

// fork 之后子进程里父进程的拷贝 worker 线程并不存在：atfork 子回调会把 started/ready
// 复位，此后首个 D2H 必须能自己把 worker 重新拉起来，而不是一直等到调用方降级。
// 直接 fork 的用例在流水线上不可离线验证（子进程卡在等待上会被 alarm 结束，
// 走降级又会 exit 1，两种形态都不反映实现是否真的重建了 worker），
// 这里用 ResetCopyWorkerForTest 复现 atfork 子回调的复位，再断言随后的拷贝成功。
TEST_F(DumpMemoryUtest, Test_CopyDeviceToHost_RestartsWorkerAfterForkState)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};
    DumpMemory::SaveCurrentContext();
    void* beforeMem = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData));
    ASSERT_TRUE(beforeMem != nullptr);
    DumpMemory::FreeHost(beforeMem);

    // 等价于 fork 后子进程的状态：线程不存在，started/ready 复位
    DumpMemory::ResetCopyWorkerForTest();
    void* afterMem = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData));
    ASSERT_TRUE(afterMem != nullptr); // 修复前：一直读不到就绪标志，走零占位降级返回 nullptr
    EXPECT_EQ(std::string(reinterpret_cast<char*>(afterMem)), std::string(stubData));
    DumpMemory::FreeHost(afterMem);
}

// 任务自带 devId 是恢复绑定的唯一来源（不再有进程级共享 hint）：两个任务先后按 7/9 投递，
// worker 必须分别按各自任务的号做绑定——若还有"后到者覆盖全局值"的口径，先投递的任务
// 会被改成和后者同一张卡（下面的断言就会看到两个 9 或两个 7）。
TEST_F(DumpMemoryUtest, Test_CopyDeviceToHost_TaskSnapshotDrivesBindingPerRequest)
{
    char stubData[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', '\0'};
    DumpMemory::SaveCurrentContext();
    g_boundDevIds[0] = g_boundDevIds[1] = g_boundDevIds[2] = g_boundDevIds[3] = -1;
    g_boundDevIdCount = 0;
    g_stubCurrentDevice = 0; // 起始停在 0 号卡：与任务 7/9 都不一致，只能靠按任务号绑定
    MOCKER(rtCtxGetCurrent).stubs().will(invoke(AlwaysValidCtxStub));
    MOCKER(rtGetDevice).stubs().will(invoke(ReturnStubDeviceStub));
    MOCKER(rtSetDevice).stubs().will(invoke(RecordBoundDevIdStub));

    void* memA = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData), 7);
    void* memB = DumpMemory::CopyDeviceToHost(stubData, sizeof(stubData), 9);
    EXPECT_TRUE(memA != nullptr);
    EXPECT_TRUE(memB != nullptr);
    ASSERT_GE(g_boundDevIdCount, 2); // 两个任务各绑定一次，都没有走"快路径已绑好"的假命中
    EXPECT_EQ(g_boundDevIds[0], 7);  // 先投递的任务用的是它自己的号
    EXPECT_EQ(g_boundDevIds[1], 9);
    if (memA != nullptr) {
        DumpMemory::FreeHost(memA);
    }
    if (memB != nullptr) {
        DumpMemory::FreeHost(memB);
    }
}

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