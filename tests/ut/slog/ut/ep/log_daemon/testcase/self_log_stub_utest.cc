/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"

#include "self_log_stub.h"

#include <fcntl.h>
#include <syslog.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>

// issue #2146：self_log_stub 回显去重契约。同一消息回显超过 SELF_LOG_ECHO_LIMIT 次后只计数，
// ResetErrLog() 汇总一行 suppressed 次数；GetErrLogNum 计数、errLogFile.txt 落盘与内存捕获模式不受影响。
#define ERR_MSG "strcpy_s for device app debug failed"

// stdout 备份用的 fd 复制函数，默认 dup；用例可替换以模拟备份失败
using DupFn = int (*)(int);
static DupFn g_dupBackup = &dup;

// 作用域结束时恢复 stdout 并释放备份描述符
class StdoutRestoreGuard {
public:
    explicit StdoutRestoreGuard(int fd) : savedFd(fd) {}
    ~StdoutRestoreGuard()
    {
        if (savedFd >= 0) {
            std::fflush(stdout);
            (void)dup2(savedFd, STDOUT_FILENO);
            (void)close(savedFd);
        }
    }
    StdoutRestoreGuard(const StdoutRestoreGuard&) = delete;
    StdoutRestoreGuard& operator=(const StdoutRestoreGuard&) = delete;
    int savedFd;
};

class SelfLogStubUtest : public testing::Test {
protected:
    void SetUp() override
    {
        system("rm -rf " PATH_ROOT);
        system("mkdir -p " PATH_ROOT);
        ResetErrLog();
        ResetWarnLog();
        ResetInfoLog();
    }

    void TearDown() override { ResetErrLog(); }

    // stdout 重定向到匿名临时文件执行 body，返回 body 期间回显的文本（self log 桩以 printf 回显）。
    // 备份/重定向失败时不接管 stdout；RAII 守卫保证 body 以任何方式退出都恢复 stdout 并释放描述符
    // （PR #8152 检视意见）。
    static std::string CaptureStdout(const std::function<void()>& body)
    {
        std::FILE* file = std::tmpfile();
        EXPECT_NE(nullptr, file);
        if (file == nullptr) {
            body();
            return "";
        }
        std::fflush(stdout);
        const int savedFd = g_dupBackup(STDOUT_FILENO);
        if (savedFd < 0) {
            std::fclose(file);
            body();
            return "";
        }
        if (dup2(fileno(file), STDOUT_FILENO) != STDOUT_FILENO) {
            std::fclose(file);
            (void)close(savedFd);
            body();
            return "";
        }
        StdoutRestoreGuard guard(savedFd);
        body();
        std::fflush(stdout);
        EXPECT_EQ(STDOUT_FILENO, dup2(guard.savedFd, STDOUT_FILENO));
        EXPECT_EQ(0, close(guard.savedFd));
        guard.savedFd = -1;
        std::string text;
        std::rewind(file);
        char buf[4096];
        size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof(buf), file)) > 0) {
            text.append(buf, n);
        }
        std::fclose(file);
        return text;
    }

    static size_t Count(const std::string& text, const char* needle)
    {
        size_t cnt = 0;
        for (size_t pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + 1)) {
            cnt++;
        }
        return cnt;
    }
};

TEST_F(SelfLogStubUtest, RepeatedErrorEchoIsLimited)
{
    const std::string text = CaptureStdout([]() {
        for (int i = 0; i < 50; i++) {
            LogPrintSelf("[ERROR] %s:%d: %s\n", "file_device_app_monitor.c", 183, ERR_MSG);
        }
    });
    // 回显去重：50 次相同消息只回显 SELF_LOG_ECHO_LIMIT 次
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(text, ERR_MSG));
    // 计数与落盘不受影响
    EXPECT_EQ(50U, GetErrLogNum());
    EXPECT_EQ(50, CheckErrLog(const_cast<char*>(ERR_MSG)));
}

TEST_F(SelfLogStubUtest, ResetErrLogSummarizesSuppressedEcho)
{
    CaptureStdout([]() {
        for (int i = 0; i < 50; i++) {
            LogPrintSelf("[ERROR] %s:%d: %s\n", "file_device_app_monitor.c", 183, ERR_MSG);
        }
    });
    // 用例边界输出一行汇总，随后跟踪表复位
    const std::string summary = CaptureStdout([]() { ResetErrLog(); });
    EXPECT_NE(std::string::npos, summary.find("[SELF_LOG] repeated 48 time(s), echo suppressed: "));
    EXPECT_NE(std::string::npos, summary.find(ERR_MSG));
    const std::string again = CaptureStdout([]() {
        for (int i = 0; i < 50; i++) {
            LogPrintSelf("[ERROR] %s:%d: %s\n", "file_device_app_monitor.c", 183, ERR_MSG);
        }
    });
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(again, ERR_MSG));
    // 复位后再次累积的省略同样在下一个用例边界汇总
    const std::string second = CaptureStdout([]() { ResetErrLog(); });
    EXPECT_NE(std::string::npos, second.find("[SELF_LOG] repeated 48 time(s), echo suppressed: "));
    // 没有被省略的消息不输出汇总
    CaptureStdout([]() { LogPrintSelf("[ERROR] %s:%d: %s\n", "a.c", 1, "once"); });
    const std::string empty = CaptureStdout([]() { ResetErrLog(); });
    EXPECT_EQ(std::string::npos, empty.find("[SELF_LOG]"));
}

TEST_F(SelfLogStubUtest, DistinctMessagesAreTrackedSeparately)
{
    const std::string text = CaptureStdout([]() {
        for (int i = 0; i < 10; i++) {
            LogPrintSelf("[ERROR] %s:%d: %s\n", "file_device_app_monitor.c", 183, "failed for debug");
            LogPrintSelf("[ERROR] %s:%d: %s\n", "file_device_app_monitor.c", 183, "failed for run");
        }
    });
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(text, "failed for debug"));
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(text, "failed for run"));
    const std::string summary = CaptureStdout([]() { ResetErrLog(); });
    EXPECT_EQ(2U, Count(summary, "repeated 8 time(s)"));
}

TEST_F(SelfLogStubUtest, UntrackedMessagesAreAlwaysEchoed)
{
    // 跟踪表满后新消息不去重，保证任何消息都不会被静默丢弃；已跟踪消息仍去重
    const std::string overflowMsg = "overflow message";
    const std::string text = CaptureStdout([&]() {
        for (int i = 0; i < SELF_LOG_ECHO_TRACK_MAX; i++) {
            LogPrintSelf("[ERROR] distinct call site %d\n", i);
        }
        for (int i = 0; i < 10; i++) {
            LogPrintSelf("[ERROR] %s:%d: %s\n", "late.c", 1, overflowMsg.c_str());
        }
        for (int i = 0; i < 10; i++) {
            LogPrintSelf("[ERROR] distinct call site 0\n");
        }
    });
    EXPECT_EQ(10U, Count(text, overflowMsg.c_str()));
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(text, "distinct call site 0\n"));
}

TEST_F(SelfLogStubUtest, ResetSelfLogEchoSummarizesAndResets)
{
    // 不调用 ResetErrLog 的夹具用 ResetSelfLogEcho 做用例边界：输出汇总、清空跟踪表，不影响计数器
    CaptureStdout([]() {
        for (int i = 0; i < 30; i++) {
            LogPrintSelf("[ERROR] %s:%d: %s\n", "lib_load.c", 448, "tracked message");
        }
    });
    const std::string summary = CaptureStdout([]() { ResetSelfLogEcho(); });
    EXPECT_NE(std::string::npos, summary.find("[SELF_LOG] repeated 28 time(s), echo suppressed: "));
    EXPECT_EQ(30U, GetErrLogNum());
    const std::string again = CaptureStdout([]() {
        for (int i = 0; i < 30; i++) {
            LogPrintSelf("[ERROR] %s:%d: %s\n", "lib_load.c", 448, "tracked message");
        }
    });
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(again, "tracked message"));
}

TEST_F(SelfLogStubUtest, ErrLogFileHintPrintedOnceUnderConcurrency)
{
    // LogPrintSelf 可被事件线程与主线程并发调用：ResetErrLog() 后多个线程并发打首条错误，
    // errLogFile= 路径提示（判断并置位需同步）只能出现一次
    constexpr int kThreads = 8;
    constexpr int kPerThread = 200;
    std::atomic<int> started{0};
    std::atomic<bool> go{false};
    const std::string text = CaptureStdout([&]() {
        std::vector<std::thread> threads;
        for (int t = 0; t < kThreads; t++) {
            threads.emplace_back([&]() {
                // 所有线程就位后同时打首条错误，尽量让首次进入错误分支的时机重合
                started.fetch_add(1);
                while (!go.load()) {
                }
                for (int i = 0; i < kPerThread; i++) {
                    LogPrintSelf("[ERROR] %s:%d: %s\n", "concurrent.c", 1, "error from many threads");
                    LogPrintSelf("[WARNING] %s:%d: %s\n", "concurrent.c", 2, "warn from many threads");
                    LogPrintSelf("[INFO] %s:%d: %s\n", "concurrent.c", 3, "info from many threads");
                }
            });
        }
        while (started.load() < kThreads) {
        }
        go.store(true);
        for (auto& th : threads) {
            th.join();
        }
    });
    EXPECT_EQ(1U, Count(text, "errLogFile="));
    // 计数器为原子量：并发自增不丢计（修复前本地 8 轮中 7 轮少计）
    EXPECT_EQ(static_cast<uint32_t>(kThreads * kPerThread), GetErrLogNum());
    EXPECT_EQ(static_cast<uint32_t>(kThreads * kPerThread), GetWarnLogNum());
    EXPECT_EQ(static_cast<uint32_t>(kThreads * kPerThread), GetInfoLogNum());
}

TEST_F(SelfLogStubUtest, StdoutNotTakenOverWhenBackupFails)
{
    // 备份 stdout 失败时不做重定向：body 照常执行，捕获结果为空，之后 stdout 仍可正常使用
    struct RestoreDup {
        DupFn saved;
        ~RestoreDup() { g_dupBackup = saved; }
    } restore{g_dupBackup};
    g_dupBackup = [](int) { return -1; };
    int ran = 0;
    const std::string text = CaptureStdout([&]() {
        ran++;
        printf("backup failed: body still runs\n");
    });
    g_dupBackup = restore.saved;
    EXPECT_EQ(1, ran);
    EXPECT_TRUE(text.empty());
    const std::string probe = CaptureStdout([]() { printf("probe after failure\n"); });
    EXPECT_NE(std::string::npos, probe.find("probe after failure"));
}

#ifdef LLT_DEBUG
TEST_F(SelfLogStubUtest, RepeatedWarnInfoEchoIsLimitedInDebugBuild)
{
    const std::string text = CaptureStdout([]() {
        for (int i = 0; i < 20; i++) {
            LogPrintSelf("[WARNING] %s:%d: %s\n", "event_process_core.c", 238, "can not find handle to delete.");
            LogPrintSelf("[INFO] %s:%d: %s\n", "stackcore_file_monitor.c", 194, "clear stackcore file");
        }
    });
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(text, "can not find handle to delete."));
    EXPECT_EQ(static_cast<size_t>(SELF_LOG_ECHO_LIMIT), Count(text, "clear stackcore file"));
    EXPECT_EQ(20U, GetWarnLogNum());
    EXPECT_EQ(20U, GetInfoLogNum());
}
#endif

TEST_F(SelfLogStubUtest, CaptureModeIsNotAffected)
{
    // 磁盘满 death test 依赖内存捕获按行计数，去重不得作用于捕获路径
    EnableLogCapture();
    for (int i = 0; i < 50; i++) {
        LogPrintSys(LOG_ERR, "(%d)%s:%d: write to file failed\n", 1, "plog_core.c", 266);
    }
    DisableLogCapture();
    EXPECT_EQ(50U, Count(GetLogCaptureBuffer(), "write to file failed"));
    EXPECT_EQ(0, IsLogCaptureOverflow());
}
