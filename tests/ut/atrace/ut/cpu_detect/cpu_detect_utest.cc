/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include <errno.h>
#include <thread>
#include <future>
#include <unistd.h>
#include <sys/syscall.h>
#include "cpu_detect.h"
#include "cpu_detect_types.h"
#include "cpu_detect_core.h"
#include "mmpa_api.h"
#include "ascend_hal.h"
#include "slog.h"

extern "C" {
extern pid_t g_pid;
extern pid_t CpuDetectCreateProcess(uint32_t timeout);
extern CpudStatus CpuDetectReleaseProcess(pid_t pid);
}

class CpuDetectUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        system("rm -rf " LLT_TEST_DIR "/*");
        system("mkdir -p " LLT_TEST_DIR);
        system("echo [DBG][CpuDetect][`date +%Y-%m-%d-%H-%M-%S`] Start test case");
    }

    virtual void TearDown()
    {
        system("rm -rf " LLT_TEST_DIR "/*");
        system("echo [DBG][CpuDetect][`date +%Y-%m-%d-%H-%M-%S`] End test case");
        GlobalMockObject::verify();
    }

    static void SetUpTestCase() { system("echo [DBG][CpuDetect][`date +%Y-%m-%d-%H-%M-%S`] Start test suite"); }

    static void TearDownTestCase() { system("echo [DBG][CpuDetect][`date +%Y-%m-%d-%H-%M-%S`] End test suite"); }
};

TEST_F(CpuDetectUtest, UtestCpuDetectStart)
{
    // mockcpp on aarch64 cannot properly intercept CpuDetectCreateProcess,
    // skip this test case
    GTEST_SKIP() << "CpuDetectCreateProcess mock not supported on aarch64";
    // CPUD_SUCCESS - mock fork/waitpid instead of CpuDetectProcess to avoid mockcpp issue
    g_pid = 0;
    MOCKER(CpuDetectCreateProcess).stubs().will(returnValue(100));
    MOCKER(waitpid).stubs().will(returnValue(100));
    CpudStatus ret = CpuDetectStart(1);
    EXPECT_EQ(ret, CPUD_SUCCESS);
    EXPECT_EQ(g_pid, 0);

    // CPUD_ERROR_BUSY
    g_pid = 10000;
    ret = CpuDetectStart(1);
    EXPECT_EQ(ret, CPUD_ERROR_BUSY);
    EXPECT_EQ(g_pid, 10000);

    // CPUD_ERROR_CREATE_PROCESS
    g_pid = 0;
    MOCKER(CpuDetectCreateProcess).stubs().will(returnValue(0));
    ret = CpuDetectStart(1);
    EXPECT_EQ(ret, CPUD_ERROR_CREATE_PROCESS);
    EXPECT_EQ(g_pid, 0);
}

TEST_F(CpuDetectUtest, UtestCpuDetectStop)
{
    g_pid = 0;
    CpuDetectStop();

    MOCKER(kill).stubs().will(returnValue(0));

    g_pid = 10000;
    CpuDetectStop();
    EXPECT_EQ(g_pid, 10000);

    GlobalMockObject::verify();
    MOCKER(kill).stubs().will(returnValue(10));

    g_pid = 10000;
    CpuDetectStop();
    EXPECT_EQ(g_pid, 10000);
}

// mockcpp cannot intercept CpuDetectCreateProcess on aarch64, so the waitpid cases call
// CpuDetectReleaseProcess directly (STATIC is empty under _CPU_DETECT_LLT_) and only stub
// waitpid. Stubbing CpuDetectCreateProcess would let CpuDetectStart really fork a detect
// child process on aarch64, which is then never reaped because waitpid is stubbed.
static const pid_t FAKE_DETECT_PID = 10;

static int g_waitpidCallCount = 0;

static pid_t WaitPidEintrThenExit(pid_t pid, int* wstatus, int options)
{
    g_waitpidCallCount++;
    if (g_waitpidCallCount == 1) {
        errno = EINTR;
        return -1;
    }
    errno = 0;
    if (wstatus != NULL) {
        *wstatus = 0;
    }
    return pid;
}

static pid_t WaitPidFailWithEchild(pid_t pid, int* wstatus, int options)
{
    g_waitpidCallCount++;
    errno = ECHILD;
    return -1;
}

static pid_t WaitPidFailThenNoChild(pid_t pid, int* wstatus, int options)
{
    g_waitpidCallCount++;
    if (g_waitpidCallCount == 1) {
        errno = ESRCH;
        return -1;
    }
    errno = 0;
    if (wstatus != NULL) {
        *wstatus = 0;
    }
    return 0;
}

TEST_F(CpuDetectUtest, UtestCpuDetectReleaseProcess_WaitPidEintr)
{
    g_waitpidCallCount = 0;
    MOCKER(waitpid).stubs().will(invoke(WaitPidEintrThenExit));
    CpudStatus ret = CpuDetectReleaseProcess(FAKE_DETECT_PID);
    EXPECT_EQ(ret, CPUD_SUCCESS);
    EXPECT_EQ(g_waitpidCallCount, 2);
}

TEST_F(CpuDetectUtest, UtestCpuDetectReleaseProcess_WaitPidEchild)
{
    g_waitpidCallCount = 0;
    MOCKER(waitpid).stubs().will(invoke(WaitPidFailWithEchild));
    CpudStatus ret = CpuDetectReleaseProcess(FAKE_DETECT_PID);
    EXPECT_EQ(ret, CPUD_FAILURE);
    EXPECT_EQ(g_waitpidCallCount, 1);
}

TEST_F(CpuDetectUtest, UtestCpuDetectReleaseProcess_WaitPidFail)
{
    g_waitpidCallCount = 0;
    MOCKER(waitpid).stubs().will(invoke(WaitPidFailThenNoChild));
    // waitpid returns -1 with errno other than EINTR: no retry, CPUD_FAILURE
    CpudStatus ret = CpuDetectReleaseProcess(FAKE_DETECT_PID);
    EXPECT_EQ(ret, CPUD_FAILURE);
    EXPECT_EQ(g_waitpidCallCount, 1);
    // waitpid returns 0: CPUD_SUCCESS
    ret = CpuDetectReleaseProcess(FAKE_DETECT_PID);
    EXPECT_EQ(ret, CPUD_SUCCESS);
    EXPECT_EQ(g_waitpidCallCount, 2);
}
