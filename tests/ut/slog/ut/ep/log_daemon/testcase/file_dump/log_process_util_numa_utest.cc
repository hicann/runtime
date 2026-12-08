/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"

#include "extra_config.h"
#include "log_process_util.h"
#include "log_system_api.h"
#include "mmpa_api.h"

namespace Adx {
int32_t CreateProcess(const char* fileName, const mmArgvEnv* env, mmProcess* id, int pipefd[2]);
}

namespace {
std::string g_capturedCmd;

int32_t CreateProcessCaptureStub(const char* fileName, const mmArgvEnv* env, mmProcess* id, int pipefd[2])
{
    (void)fileName;
    (void)pipefd;
    g_capturedCmd = reinterpret_cast<const char*>(env->argv[2]);
    *id = 1;
    return EN_OK;
}

// NeedChildNumaBinding() caches its result in a function-local static, so each scenario
// must run in a fresh process to observe the first evaluation under its own access() mock.
// The child reports 0 when the assertion holds, 1 otherwise; the parent asserts on the exit code.
void RunInForkedProcess(void (*scenario)())
{
    pid_t pid = fork();
    ASSERT_GE(pid, 0);
    if (pid == 0) {
        scenario();
        const bool failed = testing::Test::HasFatalFailure() || testing::Test::HasNonfatalFailure();
        GlobalMockObject::reset();
        _exit(failed ? 1 : 0);
    }
    int status = 0;
    ASSERT_EQ(pid, waitpid(pid, &status, 0));
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(0, WEXITSTATUS(status));
}

void NumactlAvailableScenario()
{
    MOCKER(access).stubs().will(returnValue(0));
    MOCKER(Adx::CreateProcess).stubs().will(invoke(CreateProcessCaptureStub));
    MOCKER(mmWaitPid).stubs().will(returnValue(EN_ERR));
    g_capturedCmd.clear();
    ASSERT_EQ(SYS_OK, Adx::AdxCreateProcess("echo hello"));
    ASSERT_NE(std::string::npos, g_capturedCmd.find("} & /usr/bin/numactl --membind=32 echo hello"));
}

void NumactlMissingScenario()
{
    MOCKER(access).stubs().will(returnValue(-1));
    MOCKER(Adx::CreateProcess).stubs().will(invoke(CreateProcessCaptureStub));
    MOCKER(mmWaitPid).stubs().will(returnValue(EN_ERR));
    g_capturedCmd.clear();
    ASSERT_EQ(SYS_OK, Adx::AdxCreateProcess("echo hello"));
    ASSERT_EQ(std::string::npos, g_capturedCmd.find("numactl"));
    ASSERT_NE(std::string::npos, g_capturedCmd.find("} & echo hello"));
}

// numactl is executable but node32 is absent: fall back to the plain command
void Node32MissingScenario()
{
    MOCKER(access).stubs().will(returnValue(0)).then(returnValue(-1));
    MOCKER(Adx::CreateProcess).stubs().will(invoke(CreateProcessCaptureStub));
    MOCKER(mmWaitPid).stubs().will(returnValue(EN_ERR));
    g_capturedCmd.clear();
    ASSERT_EQ(SYS_OK, Adx::AdxCreateProcess("echo hello"));
    ASSERT_EQ(std::string::npos, g_capturedCmd.find("numactl"));
    ASSERT_NE(std::string::npos, g_capturedCmd.find("} & echo hello"));
}
} // namespace

TEST(FileDumpNumaUtest, CommandIsWrappedWithNumactlWhenAvailable) { RunInForkedProcess(NumactlAvailableScenario); }

TEST(FileDumpNumaUtest, CommandFallsBackWithoutNumactlWhenMissing) { RunInForkedProcess(NumactlMissingScenario); }

TEST(FileDumpNumaUtest, CommandFallsBackWhenNode32IsMissing) { RunInForkedProcess(Node32MissingScenario); }
