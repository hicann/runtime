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
#include <csignal>
#include <algorithm>
#include <atomic>
#include <vector>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>
#include <mockcpp/mockcpp.hpp>
#include "prof_acl_mgr.h"
#include "singleton/singleton.h"
#include "msprofiler_impl.h"
#include "msprof_reporter.h"
#include "osal.h"

using namespace Msprofiler::Api;
using ProfSignalHandler = void (*)(int);

// 用于把 watcher 线程的 grace loop 加速跑完，避免真睡 2s
static int32_t OsalSleepNoopStub(uint32_t /*ms*/) { return 0; }

static int32_t OsalSleepFastStub(uint32_t /*ms*/)
{
    usleep(1000);
    return 0;
}

static std::atomic<uint32_t> g_flushAllModuleCount{0};

static void CountFlushAllModule() { g_flushAllModuleCount.fetch_add(1, std::memory_order_release); }

static std::atomic<uint32_t> g_setModeToOffCount{0};

static void CountSetModeToOff() { g_setModeToOffCount.fetch_add(1, std::memory_order_release); }

static bool WaitForSetModeToOff()
{
    constexpr uint32_t WAIT_TIMEOUT_MS = 2000;
    constexpr uint32_t POLL_INTERVAL_US = 1000;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(WAIT_TIMEOUT_MS);
    while (g_setModeToOffCount.load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < deadline) {
        usleep(POLL_INTERVAL_US);
    }
    return g_setModeToOffCount.load(std::memory_order_acquire) > 0;
}

class SigintHandlerUtest : public testing::Test {
protected:
    void SetUp() override
    {
        savedSigintHandler_ = signal(SIGINT, SIG_IGN);
        signal(SIGINT, savedSigintHandler_);
        ProfAclMgr::instance()->UnInit();
    }
    void TearDown() override
    {
        GlobalMockObject::verify();
        ProfAclMgr::instance()->UnInit();
        signal(SIGINT, savedSigintHandler_);
    }

private:
    ProfSignalHandler savedSigintHandler_ = SIG_DFL;
};

static void CustomerSigHandler(int signum) { (void)signum; }

static std::atomic<bool> g_customSigHandlerCalled{false};
static std::atomic<bool> g_finalizeCalled{false};
static std::atomic<bool> g_handlerCalledBeforeFinalize{false};
static std::atomic<bool> g_finalizeEntered{false};
static std::atomic<bool> g_releaseFinalize{false};
static std::mutex g_unInitMtx;
static std::condition_variable g_unInitCv;
static bool g_unInitStarted = false;
static void CustomerSigHandlerWithFlag(int /*signum*/) { g_customSigHandlerCalled = true; }

static void CustomerSigHandlerAfterFinalize(int /*signum*/)
{
    g_handlerCalledBeforeFinalize = !g_finalizeCalled.load();
    g_customSigHandlerCalled = true;
}

static int32_t FinalizeAndSetFlag()
{
    g_finalizeCalled = true;
    return 0;
}

static int32_t FinalizeWaitForUnInit()
{
    g_finalizeEntered = true;
    while (!g_releaseFinalize.load()) {
        usleep(1000);
    }
    return 0;
}

TEST_F(SigintHandlerUtest, RegisterSignalHandlerTwice)
{
    signal(SIGINT, CustomerSigHandler);

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;

    mgr->Init();
    ProfSignalHandler firstInstalled = signal(SIGINT, SIG_IGN);
    EXPECT_NE(firstInstalled, CustomerSigHandler);
    EXPECT_NE(firstInstalled, SIG_DFL);
    signal(SIGINT, firstInstalled);

    mgr->Init();
    ProfSignalHandler secondInstalled = signal(SIGINT, SIG_IGN);
    EXPECT_EQ(firstInstalled, secondInstalled);
    signal(SIGINT, secondInstalled);

    mgr->UnInit();
    ProfSignalHandler restored = signal(SIGINT, CustomerSigHandler);
    EXPECT_EQ(restored, CustomerSigHandler);
}

TEST_F(SigintHandlerUtest, SigintWatcherThreadCallsMsprofFinalize)
{
    g_customSigHandlerCalled = false;
    g_finalizeCalled = false;
    g_handlerCalledBeforeFinalize = false;
    signal(SIGINT, CustomerSigHandlerAfterFinalize);

    MOCKER(OsalSleep).stubs().will(invoke(OsalSleepNoopStub));

    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(invoke(FinalizeAndSetFlag));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    raise(SIGINT);

    int waitMs = 0;
    while (!g_customSigHandlerCalled && waitMs < 500) {
        usleep(1000);
        waitMs++;
    }
    EXPECT_TRUE(g_customSigHandlerCalled) << "CustomerSigHandlerAfterFinalize was not called after finalize";
    EXPECT_TRUE(g_finalizeCalled.load());
    EXPECT_FALSE(g_handlerCalledBeforeFinalize.load());

    mgr->UnInit();
}

TEST_F(SigintHandlerUtest, SystemModeSigintHandlerSkipsWatcherFinalizeAndRedelivery)
{
    g_customSigHandlerCalled = false;
    g_finalizeCalled = false;
    signal(SIGINT, CustomerSigHandlerWithFlag);

    MOCKER(OsalSleep).stubs().will(invoke(OsalSleepNoopStub));
    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(invoke(FinalizeAndSetFlag));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->InitSystemMode();
    raise(SIGINT);

    int waitMs = 0;
    while (waitMs < 20) {
        usleep(1000);
        waitMs++;
    }
    EXPECT_FALSE(g_finalizeCalled.load());
    EXPECT_FALSE(g_customSigHandlerCalled.load());
    EXPECT_EQ(analysis::dvvp::common::error::PROFILING_SUCCESS, mgr->FinishSystemMode());
    EXPECT_TRUE(g_finalizeCalled.load());
    EXPECT_FALSE(g_customSigHandlerCalled.load());

    ProfSignalHandler restored = signal(SIGINT, CustomerSigHandlerWithFlag);
    EXPECT_EQ(restored, CustomerSigHandlerWithFlag);
}

TEST_F(SigintHandlerUtest, SystemModeFinishFinalizesBeforeRestoringHandler)
{
    g_customSigHandlerCalled = false;
    g_finalizeCalled = false;
    signal(SIGINT, CustomerSigHandlerWithFlag);

    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(invoke(FinalizeAndSetFlag));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->InitSystemMode();

    EXPECT_EQ(analysis::dvvp::common::error::PROFILING_SUCCESS, mgr->FinishSystemMode());
    EXPECT_TRUE(g_finalizeCalled.load());
    EXPECT_FALSE(g_customSigHandlerCalled.load());

    ProfSignalHandler restored = signal(SIGINT, SIG_IGN);
    EXPECT_EQ(restored, CustomerSigHandlerWithFlag);
    signal(SIGINT, SIG_DFL);
}

TEST_F(SigintHandlerUtest, SigintWatcherSkipsRedeliveryWhenUnInitRunsDuringFinalize)
{
    g_customSigHandlerCalled = false;
    g_finalizeEntered = false;
    g_releaseFinalize = false;
    {
        std::lock_guard<std::mutex> lock(g_unInitMtx);
        g_unInitStarted = false;
    }
    signal(SIGINT, CustomerSigHandlerWithFlag);

    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(invoke(FinalizeWaitForUnInit));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();
    raise(SIGINT);

    while (!g_finalizeEntered.load()) {
        usleep(1000);
    }
    std::thread uninitThread([mgr]() {
        {
            std::lock_guard<std::mutex> lock(g_unInitMtx);
            g_unInitStarted = true;
        }
        g_unInitCv.notify_one();
        mgr->UnInit();
    });
    {
        std::unique_lock<std::mutex> lock(g_unInitMtx);
        ASSERT_TRUE(g_unInitCv.wait_for(lock, std::chrono::seconds(1), [] { return g_unInitStarted; }));
    }
    g_releaseFinalize = true;
    uninitThread.join();

    EXPECT_FALSE(g_customSigHandlerCalled.load());
}

TEST_F(SigintHandlerUtest, UnregisterSigalHandlerRestoresOldHandler)
{
    signal(SIGINT, CustomerSigHandler);

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();
    mgr->UnInit();

    ProfSignalHandler restored = signal(SIGINT, CustomerSigHandler);
    EXPECT_EQ(restored, CustomerSigHandler) << "SIGINT handler should be restored to CustomerSigHandler";
}

TEST_F(SigintHandlerUtest, SigintWatcherThreadExitsOnUnregister)
{
    signal(SIGINT, CustomerSigHandler);

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();
    mgr->UnInit();

    SUCCEED();
}

TEST_F(SigintHandlerUtest, ProfNotifySetDeviceSkipsCmdlineRestartWhenSigintShuttingDown)
{
    signal(SIGINT, CustomerSigHandler);
    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(returnValue(0));
    MOCKER_CPP(&Analysis::Dvvp::ProfilerCommon::ProfInitIfCommandLine).expects(never());

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    raise(SIGINT);
    EXPECT_TRUE(mgr->IsSigintShutdownInProgress());
    EXPECT_EQ(MSPROF_ERROR_NONE, Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(0, 0, true));

    mgr->UnInit();
}

TEST_F(SigintHandlerUtest, ProfReportDataSkipsReportsDuringSigintShutdown)
{
    signal(SIGINT, SIG_IGN);
    MOCKER(OsalSleep).stubs().will(invoke(OsalSleepNoopStub));
    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(returnValue(0));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();
    raise(SIGINT);

    EXPECT_EQ(
        analysis::dvvp::common::error::PROFILING_SUCCESS,
        Analysis::Dvvp::ProfilerCommon::ProfReportData(MSPROF_MODULE_MSPROF, 0, nullptr, 0));
    mgr->UnInit();
    signal(SIGINT, SIG_DFL);
}

TEST_F(SigintHandlerUtest, UnregisterSignalHandlerRestoresSIGIGN)
{
    // 验证：当初始信号处理器是 SIG_IGN 时，
    // 注册 ProfAclMgr 信号处理器后，注销时能正确恢复为 SIG_IGN

    signal(SIGINT, SIG_IGN);

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    mgr->UnInit();

    ProfSignalHandler restored = signal(SIGINT, SIG_IGN);
    EXPECT_EQ(restored, SIG_IGN) << "SIGINT handler should be restored to SIG_IGN";
}

TEST_F(SigintHandlerUtest, UnregisterSignalHandlerRestoresSIGDFL)
{
    // 验证：当初始信号处理器是 SIG_DFL 时，
    // 注册 ProfAclMgr 信号处理器后，注销时能正确恢复为 SIG_DFL

    signal(SIGINT, SIG_DFL);

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    mgr->UnInit();

    ProfSignalHandler restored = signal(SIGINT, SIG_DFL);
    EXPECT_EQ(restored, SIG_DFL) << "SIGINT handler should be restored to SIG_DFL";
}

// 覆盖修改 1：newSigHandler 在原 handler 为 SIG_IGN 时
// 仅设标志位、不转发，进程不被默认终止行为影响。
TEST_F(SigintHandlerUtest, NewSigHandlerSkipsForwardingForSIG_IGN)
{
    signal(SIGINT, SIG_IGN);
    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(returnValue(0));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    raise(SIGINT);
    // 标志位被设：说明 newSigHandler 第一行执行；进程仍存活说明
    // SIG_IGN 短路分支正确（没有走默认终止）
    EXPECT_TRUE(mgr->IsSigintShutdownInProgress());

    mgr->UnInit();
    signal(SIGINT, SIG_DFL);
}

// 覆盖修改 1：newSigHandler 在原 handler 为 SIG_DFL 时
// 仅设标志位、不转发；watcher 线程之后会处理实际退出。
TEST_F(SigintHandlerUtest, NewSigHandlerSkipsForwardingForSIG_DFL)
{
    signal(SIGINT, SIG_DFL);
    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle).stubs().will(returnValue(0));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    raise(SIGINT);
    EXPECT_TRUE(mgr->IsSigintShutdownInProgress());

    mgr->UnInit();
    signal(SIGINT, SIG_DFL);
}

// 覆盖修改 3：MsprofFinalizeHandle 中
// IsSigintShutdownInProgress() 守门的 drain 分支判定条件。
TEST_F(SigintHandlerUtest, IsSigintShutdownInProgressGatesDrainBranch)
{
    signal(SIGINT, CustomerSigHandler);

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    // 注册前/初始：标志位为 0
    EXPECT_FALSE(mgr->IsSigintShutdownInProgress());

    // 触发 SIGINT：标志位置为 1，drain 分支条件满足
    raise(SIGINT);
    EXPECT_TRUE(mgr->IsSigintShutdownInProgress());

    // UnInit 复位标志：drain 分支条件不再满足
    mgr->UnInit();
    EXPECT_FALSE(mgr->IsSigintShutdownInProgress());

    signal(SIGINT, SIG_DFL);
}

// 覆盖修改 2：SigintWatcherThread 的 fallback 路径（line 324-327）。
// 通过 stub OsalSleep 让 grace loop 立即跑满 200 圈，进入 fallback 分支，
// 验证 ProfAclMgr::MsprofFinalizeHandle 被调到（mockcpp expects 在 verify 时校验）。
TEST_F(SigintHandlerUtest, WatcherFallbackInvokesMsprofFinalizeWhenAppDoesNotTeardown)
{
    // SIG_IGN 让 newSigHandler 走"不转发"分支，进程不被 SIGINT 终止
    signal(SIGINT, SIG_IGN);

    // 关键：把 OsalSleep stub 成立即返回，watcher 线程的 wait + grace 循环
    // 共 ~210 圈在毫秒级内自然走完，不会被 UnInit 提前唤醒
    MOCKER(OsalSleep).stubs().will(invoke(OsalSleepNoopStub));
    // expects(atLeast(1)) 断言 fallback 路径调到了 MsprofFinalizeHandle，
    // 在 TearDown 的 GlobalMockObject::verify() 校验失败
    MOCKER_CPP(&ProfAclMgr::MsprofFinalizeHandle)
        .expects(atLeast(1))
        .will(returnValue(static_cast<int32_t>(MSPROF_ERROR_NONE)));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    raise(SIGINT);

    // OsalSleep 已被 stub 立即返回，watcher 应在毫秒级内进入 fallback 分支并
    // 调用 MsprofFinalizeHandle。给 200ms 真实等待让线程调度完成。
    usleep(200 * 1000);

    mgr->UnInit();
    signal(SIGINT, SIG_DFL);
}

// 覆盖修改 3：MsprofFinalizeHandle 中 drain body（line 2194-2196）的
// OsalSleep + Msprof::Engine::FlushAllModule 两条语句被实际执行。
// watcher 的 fallback finalize 会真实走一遍 drain；等它执行完最后一条语句
// SetModeToOff 后再由主线程调用，两次 finalize 串行，不并发释放资源。
TEST_F(SigintHandlerUtest, MsprofFinalizeHandleRunsDrainBranchUnderSigintShutdown)
{
    signal(SIGINT, SIG_IGN);
    g_flushAllModuleCount = 0;
    g_setModeToOffCount = 0;

    // 防止 drain 分支真睡 1s，同时也让 watcher 线程不真睡
    MOCKER(OsalSleep).stubs().will(invoke(OsalSleepFastStub));
    // watcher fallback finalize 走真实实现：DoFinalizeHandle 末尾 1 次 +
    // drain body 1 次，共 2 次；主线程再调一次，总数 4。
    MOCKER_CPP(&Msprof::Engine::FlushAllModule).stubs().will(invoke(CountFlushAllModule));
    // SetModeToOff 是 finalize 的最后一条语句（:2890），计数桩用于确认
    // watcher 已走到函数末尾，之后只剩 return。
    MOCKER_CPP(&ProfAclMgr::SetModeToOff).stubs().will(invoke(CountSetModeToOff));

    auto* mgr = ProfAclMgr::instance();
    mgr->isReady_ = true;
    mgr->Init();

    // 先置 CMD 再 raise，避免 watcher 在 raise 后读到 OFF 而提前 return，
    // SIG_IGN 保证进程不会被信号终止。
    mgr->SetModeToCmd();
    raise(SIGINT);
    ASSERT_TRUE(mgr->IsSigintShutdownInProgress());

    // 等 watcher 执行完 finalize 最后一条语句，避免与资源释放尾码并发
    ASSERT_TRUE(WaitForSetModeToOff()) << "watcher fallback finalize did not reach the end";

    // watcher 的 finalize 已结束，主线程调用覆盖 drain 分支
    mgr->SetModeToCmd();
    EXPECT_EQ(MSPROF_ERROR_NONE, mgr->MsprofFinalizeHandle());
    EXPECT_EQ(4, g_flushAllModuleCount.load());

    // SetModeToOff 已被计数桩替换，这里直接复位，避免 WORK_MODE_CMD 泄漏给后续用例
    mgr->mode_ = WORK_MODE_OFF;
    mgr->UnInit();

    signal(SIGINT, SIG_DFL);
}

namespace {
// 本用例使用的通知设备号。
constexpr uint32_t kNotifyTestDevId = 5U;

// notify open/close 的重复轮数。
constexpr int32_t kNotifyCycleCount = 2;

bool IsActiveNotifyDevice(uint32_t devId)
{
    std::vector<uint32_t> activeDevices;
    (void)ProfAclMgr::instance()->GetAllActiveDevices(activeDevices);
    return std::find(activeDevices.begin(), activeDevices.end(), devId) != activeDevices.end();
}
} // namespace

// 标志未置位时，notify 的 open/close 照常生效。
TEST_F(SigintHandlerUtest, ProfNotifySetDeviceWorksAcrossRepeatedNotifyCycles)
{
    EXPECT_FALSE(analysis::dvvp::common::singleton::Singleton<ProfAclMgr>::destroyed());
    for (int32_t cycle = 0; cycle < kNotifyCycleCount; ++cycle) {
        EXPECT_EQ(MSPROF_ERROR_NONE, Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(0, kNotifyTestDevId, true));
        EXPECT_FALSE(analysis::dvvp::common::singleton::Singleton<ProfAclMgr>::destroyed());
        EXPECT_TRUE(IsActiveNotifyDevice(kNotifyTestDevId));

        EXPECT_EQ(MSPROF_ERROR_NONE, Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(0, kNotifyTestDevId, false));
        EXPECT_FALSE(analysis::dvvp::common::singleton::Singleton<ProfAclMgr>::destroyed());
        EXPECT_FALSE(IsActiveNotifyDevice(kNotifyTestDevId));
    }
}

namespace {
// 子进程退出码：0 表示全部导出接口均按预期短路。
#ifdef MSPROF_UT_GCOV_ENABLED
extern "C" void __gcov_dump(void);
#endif

constexpr int32_t kGuardChildExitSuccess = 0;
constexpr int32_t kGuardChildExitInterfaceReturnedError = 42;
constexpr int32_t kGuardChildExitUnexpected = 43;

// 子进程内析构 ProfAclMgr 单例后依次调用各导出接口。
void DestroyProfAclMgrThenCallGuardedInterfaces()
{
    ProfAclMgr* mgr = ProfAclMgr::instance();
    mgr->~ProfAclMgr();
    const bool destroyed = analysis::dvvp::common::singleton::Singleton<ProfAclMgr>::destroyed();
    const bool allSkipped =
        Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(0, kNotifyTestDevId, true) == MSPROF_ERROR_NONE &&
        Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(0, kNotifyTestDevId, false) == MSPROF_ERROR_NONE &&
        Analysis::Dvvp::ProfilerCommon::ProfNotifySetDeviceForDynProf(0, kNotifyTestDevId, true) == MSPROF_ERROR_NONE &&
        MsprofNotifySetDevice(0, kNotifyTestDevId, true) == MSPROF_ERROR_NONE &&
        MsprofInit(MSPROF_CTRL_INIT_ACL_JSON, nullptr, 0) == MSPROF_ERROR_NONE && MsprofFinalize() == MSPROF_ERROR_NONE;
#ifdef MSPROF_UT_GCOV_ENABLED
    __gcov_dump(); // 子进程 _exit 前落盘 gcov 计数
#endif
    // 用 _exit 退出，避免已手动析构的单例被静态析构再次销毁。
    _exit(destroyed && allSkipped ? kGuardChildExitSuccess : kGuardChildExitInterfaceReturnedError);
}
} // namespace

// 单例析构后，notify / init / finalize 导出接口直接返回，不访问已析构对象。
TEST_F(SigintHandlerUtest, GuardedInterfacesSkipWhenSingletonDestroyed)
{
    EXPECT_FALSE(analysis::dvvp::common::singleton::Singleton<ProfAclMgr>::destroyed());
    EXPECT_EQ(MSPROF_ERROR_NONE, MsprofFinalize());
    pid_t pid = fork();
    if (pid == 0) {
        DestroyProfAclMgrThenCallGuardedInterfaces();
        _exit(kGuardChildExitUnexpected);
    }
    ASSERT_GT(pid, 0);
    int32_t status = 0;
    ASSERT_EQ(pid, waitpid(pid, &status, 0));
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(kGuardChildExitSuccess, WEXITSTATUS(status));
    EXPECT_FALSE(analysis::dvvp::common::singleton::Singleton<ProfAclMgr>::destroyed());
    EXPECT_FALSE(IsActiveNotifyDevice(kNotifyTestDevId));
}
