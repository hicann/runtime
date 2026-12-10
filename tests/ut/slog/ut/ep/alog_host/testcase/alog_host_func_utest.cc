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
using namespace std;
using namespace testing;

#include <dlfcn.h>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>
#include "slog.h"
#include "plog.h"
#include "acl_log.h"
#include "alog_pub.h"
#include "slog_api.h"
#include "plog_drv.h"
#include "plog_thread.h"
#include "plog_file_mgr.h"
#include "self_log_stub.h"
#include "dlog_drv.h"
#include "ascend_hal_stub.h"
#include "system_api_stub.h"
#include "plog_driver_api.h"
#include "plog_stub.h"
#include "alog_to_slog.h"
#include "plog_to_dlog.h"

extern "C" {
void DlogFree(void);
void DlogInit(void);
int32_t ProcessLogInit(void);
int32_t ProcessLogFree(void);
int32_t IsSocketConnected(void);
// external linkage under _LOG_UT_ (STATIC is empty): only called by the recv
// thread, which makes it a thread-safe mock target
LogStatus DlogReportSendStartMsg(int32_t devId, uintptr_t* session);

extern bool g_dlogLevelChanged;
extern int32_t g_plogSyncMode;
}

class EP_ALOG_HOST_FUNC_UTEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        system("rm -rf " PATH_ROOT "/*");
        MOCKER(dlopen).stubs().will(invoke(logDlopen));
        MOCKER(dlclose).stubs().will(invoke(logDlclose));
        MOCKER(dlsym).stubs().will(invoke(logDlsym));
        g_dlogLevelChanged = false;
        g_plogSyncMode = 0;

        ResetErrLog();
        system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] Start test case");
    }

    virtual void TearDown()
    {
        EXPECT_EQ(0, GetErrLogNum());
        system("rm -rf " PATH_ROOT "/*");
        system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] End test case");
        GlobalMockObject::verify();
    }

    static void SetUpTestCase()
    {
        system("rm -rf " PATH_ROOT);
        system("mkdir -p " PATH_ROOT);
        system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] Start test suite");
    }

    static void TearDownTestCase()
    {
        system("rm -rf " PATH_ROOT);
        system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] End test suite");
    }

public:
    static void DlogConstructor()
    {
        DlogInit();
        (void)ProcessLogInit();
    }

    static void DlogDestructor()
    {
        (void)ProcessLogFree();
        DlogFree();
    }

    bool DlogCheckPrint() {}

    int DlogCmdGetIntRet(const char* path, const char* cmd)
    {
        char resultFile[200] = {0};
        sprintf(resultFile, "%s/EP_ALOG_HOST_FUNC_STEST_cmd_result.txt", path);

        char cmdToFile[400] = {0};
        sprintf(cmdToFile, "%s > %s", cmd, resultFile);
        system(cmdToFile);
        char buf[100] = {0};
        FILE* fp = fopen(resultFile, "r");
        if (fp == NULL) {
            return 0;
        }
        int size = fread(buf, 1, 100, fp);
        fclose(fp);
        if (size == 0) {
            return 0;
        }
        return atoi(buf);
    }

    int32_t DlogCheckHostPrintNum(const char* path, const char* dir)
    {
        char plogPath[200] = {0};
        sprintf(plogPath, "%s/%s/plog", path, dir);
        // 目录不存在，日志数量为 0
        if (access(plogPath, F_OK) != 0) {
            printf("dir does not exist.");
            return 0;
        }

        char cmd[200] = {0};
        sprintf(cmd, "ls -lR %s/%s/plog/* | grep \"^-\" | wc -l", path, dir);
        int32_t ret = DlogCmdGetIntRet(path, cmd);
        if (ret == 1) {
            sprintf(cmd, "wc -l %s/%s/plog/* | awk '{print $1}'", path, dir);
            ret = DlogCmdGetIntRet(path, cmd);
        } else {
            sprintf(cmd, "wc -l %s/%s/plog/* | grep total | awk '{print $1}'", path, dir);
            ret = DlogCmdGetIntRet(path, cmd);
        }
        return ret;
    }

    bool DlogCheckDevicePrintNum(const char* path, int32_t devId, const char* dir, int32_t num)
    {
        char devLogPath[200] = {0};
        sprintf(devLogPath, "%s/%s/device-%d", path, dir, devId);
        // 目录不存在，日志数量为 0
        if (access(devLogPath, F_OK) != 0) {
            printf("dir does not exist.");
            return (num == 0) ? true : false;
        }

        char cmd[200] = {0};
        sprintf(cmd, "ls -lR %s/* | grep \"^-\" | wc -l", devLogPath);

        int ret = DlogCmdGetIntRet(path, cmd);
        if (ret == 1) {
            sprintf(cmd, "wc -l %s/* | awk '{print $1}'", devLogPath);
            ret = DlogCmdGetIntRet(path, cmd);
        } else {
            sprintf(cmd, "wc -l %s/* | grep total | awk '{print $1}'", devLogPath);
            ret = DlogCmdGetIntRet(path, cmd);
        }

        if (ret != num) {
            printf("log num=%d.\n", ret);
            return false;
        }
        return true;
    }

    bool DlogCheckFileValue() {}
};

// host日志落盘
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLog)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    Dlog(SLOG | DEBUG_LOG_MASK, DLOG_ERROR, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint] test for mask_debug, error_level.");
    dlog_error(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    dlog_warn(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    dlog_info(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    dlog_debug(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    dlog_error(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    dlog_warn(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    dlog_info(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    dlog_debug(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    // 打印 DLOG_ERROR | SECURITY_LOG_MASK

    // 打印 DLOG_WARN | SECURITY_LOG_MASK

    // 打印 DLOG_INFO | SECURITY_LOG_MASK

    // 打印 DLOG_DEBUG | SECURITY_LOG_MASK

    // 打印 EVENT

    // 打印 STDOUT

    // 释放
    DlogDestructor();
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 5);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 3);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// host日志通过接口打屏
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLogInterface_Stdout)
{
    // 初始化
    DlogConstructor();
    // 打印 DLOG_ERROR | STDOUT_LOG_MASK
    DlogRecord(
        SLOG | STDOUT_LOG_MASK, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_stdout, error_level.");
    // 打印 DLOG_WARN | STDOUT_LOG_MASK
    DlogRecord(
        SLOG | STDOUT_LOG_MASK, DLOG_WARN,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_stdout, warn_level.");
    // 打印 DLOG_INFO | STDOUT_LOG_MASK
    DlogRecord(
        SLOG | STDOUT_LOG_MASK, DLOG_INFO,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_stdout, info_level.");
    // 打印 DLOG_DEBUG | STDOUT_LOG_MASK
    DlogRecord(
        SLOG | STDOUT_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_stdout, debug_level.");

    // 释放
    DlogDestructor();
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 0);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 0);
    EXPECT_EQ(0, GetErrLogNum());
}

// host日志通过接口落盘
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLogInterface)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    DlogRecord(
        SLOG | DEBUG_LOG_MASK, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    DlogRecord(
        SLOG | DEBUG_LOG_MASK, DLOG_WARN,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    DlogRecord(
        SLOG | DEBUG_LOG_MASK, DLOG_INFO,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    DlogRecord(
        SLOG | DEBUG_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    DlogRecord(
        SLOG | RUN_LOG_MASK, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    DlogRecord(
        SLOG | RUN_LOG_MASK, DLOG_WARN, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    DlogRecord(
        SLOG | RUN_LOG_MASK, DLOG_INFO, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    DlogRecord(
        SLOG | RUN_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    // 释放
    DlogDestructor();
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 4);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 3);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// host日志落盘
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLogForC)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_ERROR, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_WARN,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_INFO,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_WARN, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_INFO, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    // 释放
    DlogDestructor();
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 4);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 3);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// host日志通过接口落盘
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLogForCInterface)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    DlogRecordForC(
        SLOG | DEBUG_LOG_MASK, DLOG_ERROR, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    DlogRecordForC(
        SLOG | DEBUG_LOG_MASK, DLOG_WARN,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    DlogRecordForC(
        SLOG | DEBUG_LOG_MASK, DLOG_INFO,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    DlogRecordForC(
        SLOG | DEBUG_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    DlogRecordForC(
        SLOG | RUN_LOG_MASK, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    DlogRecordForC(
        SLOG | RUN_LOG_MASK, DLOG_WARN, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    DlogRecordForC(
        SLOG | RUN_LOG_MASK, DLOG_INFO, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    DlogRecordForC(
        SLOG | RUN_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    // 释放
    DlogDestructor();
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 4);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 3);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// host日志落盘——DlogFlush
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLog_DlogFlush)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_ERROR, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_WARN,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_INFO,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    DlogForC(
        SLOG | DEBUG_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_WARN, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_INFO, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    DlogForC(
        SLOG | RUN_LOG_MASK, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    DlogFlush();

    // 释放
    DlogDestructor();
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 4);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 3);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// host日志落盘——ASCEND_WORK_PATH
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLog_WorkPath)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_WORK_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 向debug目录下打印日志
    dlog_error(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_debug, error_level.");
    dlog_warn(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_debug, warn_level.");
    dlog_info(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_debug, info_level.");
    dlog_debug(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_debug, debug_level.");

    // 向run目录下打印日志
    dlog_error(
        SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_run, error_level.");
    dlog_warn(
        SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_run, warn_level.");
    dlog_info(
        SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_run, info_level.");
    dlog_debug(
        SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_run, debug_level.");
    dlog_event(
        SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_WorkPath] test for mask_run, debug_event.");

    // 释放
    DlogDestructor();

    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT "/log", "debug"), 4);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT "/log", "run"), 4);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_WORK_PATH");
}

// host日志落盘——ASCEND_WORK_PATH & ASCEND_PROCESS_LOG_PATH
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLog_ProcessLogPath_WorkPath)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    setenv("ASCEND_WORK_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 向debug目录下打印日志
    dlog_error(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_debug, error_level.");
    dlog_warn(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_debug, warn_level.");
    dlog_info(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_debug, info_level.");
    dlog_debug(
        SLOG | DEBUG_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_debug, debug_level.");

    // 向run目录下打印日志
    dlog_error(
        SLOG | RUN_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_run, error_level.");
    dlog_warn(
        SLOG | RUN_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_run, warn_level.");
    dlog_info(
        SLOG | RUN_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_run, info_level.");
    dlog_debug(
        SLOG | RUN_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_run, debug_level.");
    dlog_event(
        SLOG | RUN_LOG_MASK,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog_ProcessLogPath_WorkPath] test for mask_run, debug_event.");

    // 释放
    DlogDestructor();

    // ASCEND_PROCESS_LOG_PATH优先级更高
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT "/log", "debug"), 0);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT "/log", "run"), 0);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 4);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 4);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    unsetenv("ASCEND_WORK_PATH");
}

// device日志回传落盘
static std::atomic<int> g_drvBufReadCnt = 0;

static int readEndMsgCounted(void* session, int devId, char** buf, unsigned int* bufLen, unsigned int timeout)
{
    g_drvBufReadCnt++;
    return readEndMsg(session, devId, buf, bufLen, timeout);
}

static int readDeviceMsgCounted(void* session, int devId, char** buf, unsigned int* bufLen, unsigned int timeout)
{
    g_drvBufReadCnt++;
    return readDeviceMsg(session, devId, buf, bufLen, timeout);
}

// 确定性等待：轮询接收线程完成第 target 次 DrvBufRead（上限 2s），替代固定 sleep
static void WaitDeviceLogRead(int target)
{
    for (int i = 0; (i < 2000) && (g_drvBufReadCnt.load() < target); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_DeviceLog)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    setenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT", "1000", 1);
    DlogConstructor();

    int32_t devId = 0;
    g_drvBufReadCnt = 0;
    MOCKER(DrvBufRead).expects(exactly(2)).will(invoke(readEndMsgCounted));
    EXPECT_EQ(SYS_OK, DlogReportStart(devId, 0));
    WaitDeviceLogRead(1);
    DlogReportStop(devId);

    EXPECT_EQ(SYS_OK, DlogReportStart(devId, 0));
    WaitDeviceLogRead(2);
    DlogReportStop(devId);

    DlogDestructor();
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 0);
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "run"), 0);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    unsetenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT");
}

// issue 1371: hdc建链(session connect + send START)移入接收线程后，
// 建链失败不允许阻塞 DlogReportStart，DlogReportStop 仍同步退出。
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_DeviceLog_ConnectFailNotBlockStart)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // mock DlogReportSendStartMsg (external linkage under _LOG_UT_): it is only
    // called by the recv thread, so mockcpp's not-thread-safe dispatcher stays
    // out of the concurrent region (Stop's SendEndMsg path stays unmocked)
    MOCKER(DlogReportSendStartMsg).stubs().will(returnValue((int)LOG_FAILURE));
    EXPECT_EQ(SYS_OK, DlogReportStart(0, 0));
    DlogReportStop(0);

    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// issue 1371 检视回归：首次建链失败线程退出并自标记，后续 Start 能重建线程
static std::atomic<int> g_sendStartMsgCnt = 0;

static LogStatus SendStartMsgFailCounted(int32_t devId, uintptr_t* session)
{
    (void)devId;
    (void)session;
    g_sendStartMsgCnt++;
    return LOG_FAILURE;
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_DeviceLog_LinkFailThenRestart)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    g_sendStartMsgCnt = 0;
    MOCKER(DlogReportSendStartMsg).stubs().will(invoke(SendStartMsgFailCounted));
    EXPECT_EQ(SYS_OK, DlogReportStart(0, 0));
    for (int i = 0; (i < 5000) && (PlogThreadGetStatus(0) != (int8_t)THREAD_STATUS_WAIT_EXIT); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ((int8_t)THREAD_STATUS_WAIT_EXIT, PlogThreadGetStatus(0));
    EXPECT_EQ(1, g_sendStartMsgCnt.load());

    // 死线程被显式识别并回收（否则第二次 Start 命中"已启动"分支不重建）
    EXPECT_FALSE(PlogThreadSingleTask(0));

    EXPECT_EQ(SYS_OK, DlogReportStart(0, 0));
    for (int i = 0; (i < 5000) && (g_sendStartMsgCnt.load() < 2); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    // 重建线程再次尝试建链（调用数递增证明线程被重建而非复用旧状态）
    EXPECT_EQ(2, g_sendStartMsgCnt.load());
    DlogReportStop(0);

    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// issue 1371 检视回归：worker 退出但建链在途标记残留时，Stop 有界返回不死循环
static std::atomic<bool> g_plogStuckMarkDone = false;

static void* PlogStuckMarkThread(void* args)
{
    (void)args;
    (void)PlogThreadBeginLinkSetup(0); // 模拟未来缺陷：取许可后未清标记即退出
    g_plogStuckMarkDone = true;
    return NULL;
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, PlogThreadMarkWaitExitStuckMark)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    g_plogStuckMarkDone = false;
    ThreadArgs args = {0, 0};
    EXPECT_EQ(LOG_SUCCESS, PlogThreadCreate(0, &args, PlogStuckMarkThread));
    for (int i = 0; (i < 5000) && !g_plogStuckMarkDone.load(); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // 标记残留 + worker 已退出：Stop 须从等待中恢复并返回，而不是永久自旋
    DlogReportStop(0);

    ResetErrLog();
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// issue 1371 检视回归：plog 建链门控——运行中许可通过，release 后许可关闭
static void* PlogNoopThread(void*) { return NULL; }

static void PlogNoopStop(int32_t) { return; }

TEST_F(EP_ALOG_HOST_FUNC_UTEST, PlogThreadLinkSetupGate)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    ThreadArgs args = {0, 0};
    EXPECT_EQ(LOG_SUCCESS, PlogThreadCreate(0, &args, PlogNoopThread));

    EXPECT_TRUE(PlogThreadBeginLinkSetup(0));
    PlogThreadEndLinkSetup(0);

    PlogThreadRelease(0, PlogNoopStop, true);
    EXPECT_FALSE(PlogThreadBeginLinkSetup(0));

    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// issue 1371 环境验证 coredump 回归：plog 初始化失败（线程池未分配）时，
// DlogReportStart 必须与旧代码一致返回 SYS_ERROR 且不崩溃，Stop 安全空跑
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_DeviceLog_PoolNotInited)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);

    MOCKER(DrvGetPlatformInfo).stubs().will(returnValue(-1));
    DlogConstructor(); // platform 获取失败 -> PlogDeviceMgrInit 不执行，线程池为 NULL

    EXPECT_EQ(SYS_ERROR, DlogReportStart(0, 0));
    DlogReportStop(0);

    DlogDestructor();
    // 平台获取失败注入路径按预期产生 ERROR 日志，重置计数避免 TearDown 误报
    ResetErrLog();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// 老化阈值 DEFAULT_MAX_HOST_FILE_SIZE 为 20MB 且无环境变量可调，
// 按每行约百余字节需十几万行才会触发轮转。UT 只需验证老化逻辑，
// 故调小 maxFileSize，使千行级别即可触发，避免单个用例耗时数分钟。
static void PlogShrinkHostMaxFileSize(uint32_t maxFileSize)
{
    PlogFileMgrInfo* fileList = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fileList);
    for (int32_t i = (int32_t)DEBUG_LOG; i < (int32_t)LOG_TYPE_NUM; i++) {
        fileList->hostLogList[i].maxFileSize = maxFileSize;
    }
}

// plog日志老化
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogAge_HostFile)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    setenv("ASCEND_HOST_LOG_FILE_NUM", "1", 1);
    DlogConstructor();
    PlogShrinkHostMaxFileSize(4096U);

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    for (int i = 0; i < 1000; i++) {
        dlog_error(
            SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, error_level.");
    }
    // 释放
    DlogDestructor();
    // 老化生效时旧文件被删除，剩余行数应少于打印总数
    EXPECT_LT(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 1000);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    unsetenv("ASCEND_HOST_LOG_FILE_NUM");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogAge_HostFileFailed)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    setenv("ASCEND_HOST_LOG_FILE_NUM", "1", 1);
    DlogConstructor();
    PlogShrinkHostMaxFileSize(4096U);
    MOCKER(ToolUnlink).stubs().will(returnValue(-1));

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    for (int i = 0; i < 1000; i++) {
        dlog_error(
            SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, error_level.");
    }
    // 释放
    DlogDestructor();
    // 删除文件失败时老化不生效，所有行数应全部保留
    EXPECT_EQ(DlogCheckHostPrintNum(PATH_ROOT, "debug"), 1000);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    unsetenv("ASCEND_HOST_LOG_FILE_NUM");
}

// 日志级别控制
// dlog_getlevel、dlog_setlevel不支持掩码，默认为debug_level
TEST_F(EP_ALOG_HOST_FUNC_UTEST, dlog_setlevel_ByIntf)
{
    // 初始化级别
    int32_t enableEvent = -1;
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_NULL, 0));

    // 设置全局日志级别，对全局（global、debug）及所有模块（debug）生效
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_ERROR, 0));
    // 校验设置结果
    EXPECT_EQ(SYS_ERROR, dlog_getlevel(-1, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(0, enableEvent);

    // 恢复级别至初始化
    enableEvent = -1;
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_NULL, 0));

    // 设置模块日志级别，对该模块debug生效
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG, DLOG_ERROR, 0));
    // 校验设置结果
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD, &enableEvent));
    EXPECT_EQ(SYS_ERROR, dlog_getlevel(-1, &enableEvent));
    EXPECT_EQ(0, enableEvent);

    // 恢复级别至初始化
    enableEvent = -1;
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_NULL, 0));

    // 设置模块调试日志级别，对该模块debug生效
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG | DEBUG_LOG_MASK, DLOG_ERROR, 0));
    // 校验设置结果
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD, &enableEvent));
    EXPECT_EQ(SYS_ERROR, dlog_getlevel(-1, &enableEvent));
    EXPECT_EQ(0, enableEvent);

    // 恢复级别至初始化
    enableEvent = -1;
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_NULL, 0));

    // 设置模块运行日志级别（暂不支持），对该模块debug生效
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG | RUN_LOG_MASK, DLOG_ERROR, 0));
    // 校验设置结果
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD, &enableEvent));
    EXPECT_EQ(SYS_ERROR, dlog_getlevel(-1, &enableEvent));
    EXPECT_EQ(0, enableEvent);

    // 恢复级别至初始化
    enableEvent = -1;
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_NULL, 0));

    // 设置模块日志级别，不带掩码默认对该模块debug生效
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG, DLOG_ERROR, 0));
    // 校验设置结果
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(SLOG, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD | RUN_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(IDEDD, &enableEvent));
    EXPECT_EQ(SYS_ERROR, dlog_getlevel(-1, &enableEvent));
    EXPECT_EQ(0, enableEvent);

    // 恢复级别至初始化
    enableEvent = -1;
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_NULL, 0));
    // 设置小核模块日志级别
    EXPECT_EQ(SYS_OK, dlog_setlevel(ISP, DLOG_ERROR, 0));
    // 校验设置结果
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(ISP | DEBUG_LOG_MASK, &enableEvent));
    EXPECT_EQ(DLOG_NULL, dlog_getlevel(SLOG | DEBUG_LOG_MASK, &enableEvent));

    // 恢复级别至初始化
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_ERROR, 1));
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, PlogWriteDeviceLogNull)
{
    char msg[1024] = {0};
    PlogDeviceLogInfo info = {0};
    EXPECT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    EXPECT_EQ(LOG_SUCCESS, PlogWriteDeviceLog(msg, &info));
    PlogFileMgrExit();
}

// registration/unregistration is unified in dlog_drv.c and driven by
// DlogInit / DlogFree on both host and device sides.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogRegisterToDriver)
{
    DlogResetDriverLog();
    DlogConstructor(); /* DlogInit registers via halCtl (RUN_LOG first) */

    SetDrvCrlCmd(HAL_CTL_REGISTER_LOG_OUT_HANDLE);
    DlogResetDriverLog();
    DlogInitDriverLog(); /* re-register falls back to the generic handle */

    DlogDestructor();    /* DlogFree unregisters via HAL_CTL_UNREGISTER_LOG_OUT_HANDLE */
    EXPECT_EQ(0, GetErrLogNum());
}

// unregister must be idempotent and safe without a prior register,
// since the level-dispatch path may run either side of it.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogUnregisterFromDriverIsSafe)
{
    DlogResetDriverLog();
    DlogConstructor();

    // Unregister with no register in this cycle.
    DlogUnregisterDriverLog();
    DlogUnregisterDriverLog();

    // Setting a level after unregister must not crash or report an error. The
    // driver-side symbol is absent here, so this exercises the NOT_SUPPORT path.
    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_ERROR, 0));

    DlogDestructor();
    EXPECT_EQ(0, GetErrLogNum());
}

// UNIFIEDBUS module is a valid module id and its level round-trips.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogSetLevelForUbModule)
{
    DlogConstructor();
    int32_t enableEvent = 0;

    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_ERROR, 0));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(UNIFIEDBUS, &enableEvent));

    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_DEBUG, 0));
    EXPECT_EQ(DLOG_DEBUG, dlog_getlevel(UNIFIEDBUS, &enableEvent));

    DlogDestructor();
}

// UNIFIEDBUS reuses discarded id 15, so INVALID_MODULE_ID stays at 76. Guards
// against a regression that would shift the sentinel or accept an out-of-range id.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogSetLevelModuleIdBoundary)
{
    DlogConstructor();

    EXPECT_EQ(SYS_ERROR, dlog_setlevel(INVALID_MODULE_ID, DLOG_ERROR, 0));
    EXPECT_EQ(SYS_ERROR, dlog_setlevel(INVALID_MODULE_ID + 1, DLOG_ERROR, 0));
    EXPECT_EQ(SYS_OK, dlog_setlevel(INVALID_MODULE_ID - 1, DLOG_ERROR, 0));

    DlogDestructor();
}

// UNIFIEDBUS occupies the previously-discarded slot 15, so no existing module
// may shift. A misaligned DEFINE_MODULE_LEVEL table would leak levels across modules.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogModuleLevelTableStaysAligned)
{
    DlogConstructor();
    int32_t enableEvent = 0;

    // Neighbours of the reused slot, plus the tail of the table.
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG, DLOG_DEBUG, 0));
    EXPECT_EQ(SYS_OK, dlog_setlevel(HIXL, DLOG_INFO, 0));
    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_ERROR, 0));
    EXPECT_EQ(SYS_OK, dlog_setlevel(DEVMM, DLOG_WARN, 0));
    EXPECT_EQ(SYS_OK, dlog_setlevel(ADETECT, DLOG_WARN, 0));

    // Each must read back its own level, not a neighbour's.
    EXPECT_EQ(DLOG_DEBUG, dlog_getlevel(SLOG, &enableEvent));
    EXPECT_EQ(DLOG_INFO, dlog_getlevel(HIXL, &enableEvent));
    EXPECT_EQ(DLOG_ERROR, dlog_getlevel(UNIFIEDBUS, &enableEvent));
    EXPECT_EQ(DLOG_WARN, dlog_getlevel(DEVMM, &enableEvent));
    EXPECT_EQ(DLOG_WARN, dlog_getlevel(ADETECT, &enableEvent));

    DlogDestructor();
}

// Level dispatch toward the driver must tolerate an unresolved
// drv_log_set_module_log_level symbol (driver has not shipped it yet).
// Compatibility scenario of issue 1128: an older or chip-specific driver
// package keeps working but lacks the interface, so the skip must be
// reported as an INFO "not supported" notice - never as WARN/ERROR noise
// in the system log.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogSetLevelDispatchNoDriverSymbol)
{
    DlogConstructor();
    ResetWarnLog();
    ResetInfoLog();

    // DRV and UNIFIEDBUS go down the driver path; ALL_MODULE fans out to both.
    EXPECT_EQ(SYS_OK, dlog_setlevel(DRV, DLOG_WARN, 0));
    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_WARN, 0));
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_WARN, 0));
    // A module the driver does not own must be a no-op on that path.
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG, DLOG_WARN, 0));

    // A driver that simply lacks the interface must not produce any warning,
    // and each driver-path dispatch must declare the feature unsupported.
    EXPECT_EQ(0, GetWarnLogNum());
    EXPECT_EQ(3U, GetInfoLogNum());
    DlogDestructor();
    EXPECT_EQ(0, GetErrLogNum());
}

// The level change must actually reach the driver symbol. Records every
// drv_log_set_module_log_level call so the module fan-out can be asserted.
namespace {
struct DrvLevelCall {
    int32_t level;
    int32_t mods[8];
    int32_t size;
};
std::vector<DrvLevelCall> g_drvLevelCalls;

int32_t RecordDrvSetModuleLogLevel(int32_t level, int32_t* moduleIds, int32_t size)
{
    DrvLevelCall call = {level, {0}, size};
    for (int32_t i = 0; (i < size) && (i < 8); i++) {
        call.mods[i] = moduleIds[i];
    }
    g_drvLevelCalls.push_back(call);
    return 0;
}
} // namespace

TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogSetLevelReachesDriverAdapter)
{
    DlogResetDriverLog();
    SetDrvLevelSymbol(RecordDrvSetModuleLogLevel);
    DlogConstructor();

    // A single driver-owned module forwards exactly that module.
    g_drvLevelCalls.clear();
    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_ERROR, 0));
    ASSERT_EQ(1U, g_drvLevelCalls.size());
    EXPECT_EQ(DLOG_ERROR, g_drvLevelCalls[0].level);
    EXPECT_EQ(1, g_drvLevelCalls[0].size);
    EXPECT_EQ(UNIFIEDBUS, g_drvLevelCalls[0].mods[0]);

    g_drvLevelCalls.clear();
    EXPECT_EQ(SYS_OK, dlog_setlevel(DRV, DLOG_INFO, 0));
    ASSERT_EQ(1U, g_drvLevelCalls.size());
    EXPECT_EQ(DLOG_INFO, g_drvLevelCalls[0].level);
    EXPECT_EQ(1, g_drvLevelCalls[0].size);
    EXPECT_EQ(DRV, g_drvLevelCalls[0].mods[0]);

    // ALL_MODULE fans out to both driver-owned modules in one call.
    g_drvLevelCalls.clear();
    EXPECT_EQ(SYS_OK, dlog_setlevel(-1, DLOG_WARN, 0));
    ASSERT_EQ(1U, g_drvLevelCalls.size());
    EXPECT_EQ(DLOG_WARN, g_drvLevelCalls[0].level);
    EXPECT_EQ(2, g_drvLevelCalls[0].size);
    EXPECT_EQ(DRV, g_drvLevelCalls[0].mods[0]);
    EXPECT_EQ(UNIFIEDBUS, g_drvLevelCalls[0].mods[1]);

    // A module the driver does not own must not reach the driver at all.
    g_drvLevelCalls.clear();
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG, DLOG_DEBUG, 0));
    EXPECT_EQ(0U, g_drvLevelCalls.size());

    // A rejected level must not reach the driver either.
    g_drvLevelCalls.clear();
    EXPECT_EQ(SYS_ERROR, dlog_setlevel(UNIFIEDBUS, DLOG_NULL + 1, 0));
    EXPECT_EQ(0U, g_drvLevelCalls.size());

    // DLOG_NULL (4) is a valid level and must be forwarded: the driver converts it
    // to ERROR before handing it to UNIFIEDBUS, since UNIFIEDBUS has no "print nothing" level.
    g_drvLevelCalls.clear();
    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_NULL, 0));
    ASSERT_EQ(1U, g_drvLevelCalls.size());
    EXPECT_EQ(DLOG_NULL, g_drvLevelCalls[0].level);
    EXPECT_EQ(1, g_drvLevelCalls[0].size);
    EXPECT_EQ(UNIFIEDBUS, g_drvLevelCalls[0].mods[0]);

    DlogDestructor();
    SetDrvLevelSymbol(nullptr);
}

// with the module level at DLOG_NULL, records still must not be written
// locally - the driver silences UNIFIEDBUS upstream, and log drops anything that arrives.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, UbLogNotWrittenWhenLevelIsNull)
{
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    EXPECT_EQ(SYS_OK, dlog_setlevel(UNIFIEDBUS, DLOG_NULL, 0));
    for (int i = 0; i < 10; i++) {
        dlog_error(UNIFIEDBUS | DEBUG_LOG_MASK, "ub record that must not be written.");
        dlog_warn(UNIFIEDBUS | DEBUG_LOG_MASK, "ub record that must not be written.");
        dlog_info(UNIFIEDBUS | DEBUG_LOG_MASK, "ub record that must not be written.");
        dlog_debug(UNIFIEDBUS | DEBUG_LOG_MASK, "ub record that must not be written.");
    }

    DlogDestructor();

    EXPECT_EQ(0, DlogCheckHostPrintNum(PATH_ROOT, "debug"));
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogWriteDeviceLog)
{
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 确定性等待读取完成（10 条日志 + 1 条 END）后再析构，避免 DlogDestructor
    // 的 WAIT_EXIT 标记早于接收线程建链，导致门控拒绝后 0 次读取
    g_drvBufReadCnt = 0;
    MOCKER(DrvBufRead).expects(atLeast(1)).will(invoke(readDeviceMsgCounted));
    EXPECT_EQ(SYS_OK, DlogReportStart(0, 0));
    for (int i = 0; (i < 15000) && (g_drvBufReadCnt.load() < 11); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    DlogDestructor();
    EXPECT_TRUE(DlogCheckDevicePrintNum(PATH_ROOT, 0, "debug", 10));
    EXPECT_TRUE(DlogCheckDevicePrintNum(PATH_ROOT, 0, "run", 0));
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

static int32_t GetLogLossNum(char* msg)
{
    char resultFile[200] = {0};
    sprintf(resultFile, "%s/LogLossResult.txt", PATH_ROOT);
    char cmd[200] = {0};
    sprintf(cmd, "cat %s/LogFile.txt | grep -a \"%s\" | awk '{print $(NF-4)}' > %s", PATH_ROOT, msg, resultFile);
    system(cmd);
    char buf[MSG_LENGTH] = {0};
    FILE* fp = fopen(resultFile, "r");
    if (fp == NULL) {
        return false;
    }
    int32_t num = 0;
    while (fgets(buf, MSG_LENGTH, fp) != NULL) {
        num += atoi(buf);
        (void)memset_s(buf, MSG_LENGTH, 0, MSG_LENGTH);
    }
    return num;
}

// host日志触发缓冲区满
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLogBuffFull)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "3", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    int32_t num = 6000;
    for (int i = 0; i < num; i++) {
        dlog_error(
            SLOG | DEBUG_LOG_MASK,
            "[EP_ALOG_HOST_FUNC_STEST][DlogPrint_HostLogBuffFull] test for mask_debug, error_level[%d].", i);
    }
    for (int i = 0; i < num; i++) {
        dlog_info(
            SLOG | RUN_LOG_MASK,
            "[EP_ALOG_HOST_FUNC_STEST][DlogPrint_HostLogBuffFull] test for mask_run, info_level[%d].", i);
    }

    for (int i = 0; i < num; i++) {
        dlog_info(
            SLOG | SECURITY_LOG_MASK,
            "[EP_ALOG_HOST_FUNC_STEST][DlogPrint_HostLogBuffFull] test for mask_security, info_level[%d].", i);
    }

    // 释放
    DlogDestructor();
    int32_t debugLoss = GetLogLossNum("debug log loss num");
    int32_t runLoss = GetLogLossNum("run log loss num");
    int32_t securityLoss = GetLogLossNum("security log loss num");
    printf("log loss num debug : %d.\n", debugLoss);
    printf("log loss num run : %d.\n", runLoss);
    printf("log loss num security : %d.\n", securityLoss);
    EXPECT_LT(0, debugLoss + runLoss + securityLoss);
    EXPECT_EQ(num, DlogCheckHostPrintNum(PATH_ROOT, "debug") + debugLoss);
    EXPECT_EQ(num, DlogCheckHostPrintNum(PATH_ROOT, "run") + runLoss);
    EXPECT_EQ(num, DlogCheckHostPrintNum(PATH_ROOT, "security") + securityLoss);

    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

// host日志触发缓冲区满
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLogBuffFullSyncEnv)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "3", 1);
    setenv("ASCEND_LOG_SYNC_SAVE", "1", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    int32_t num = 6000;
    for (int i = 0; i < num; i++) {
        dlog_error(
            SLOG | DEBUG_LOG_MASK,
            "[EP_ALOG_HOST_FUNC_STEST][DlogPrint_HostLogBuffFull] test for mask_debug, error_level[%d].", i);
    }
    for (int i = 0; i < num; i++) {
        dlog_info(
            SLOG | RUN_LOG_MASK,
            "[EP_ALOG_HOST_FUNC_STEST][DlogPrint_HostLogBuffFull] test for mask_run, info_level[%d].", i);
    }

    for (int i = 0; i < num; i++) {
        dlog_info(
            SLOG | SECURITY_LOG_MASK,
            "[EP_ALOG_HOST_FUNC_STEST][DlogPrint_HostLogBuffFull] test for mask_security, info_level[%d].", i);
    }

    // 释放
    DlogDestructor();
    int32_t debugLoss = GetLogLossNum("debug log loss num");
    int32_t runLoss = GetLogLossNum("run log loss num");
    int32_t securityLoss = GetLogLossNum("security log loss num");
    printf("log loss num debug : %d.\n", debugLoss);
    printf("log loss num run : %d.\n", runLoss);
    printf("log loss num security : %d.\n", securityLoss);
    EXPECT_EQ(0, debugLoss + runLoss + securityLoss);
    EXPECT_EQ(num, DlogCheckHostPrintNum(PATH_ROOT, "debug") + debugLoss);
    EXPECT_EQ(num, DlogCheckHostPrintNum(PATH_ROOT, "run") + runLoss);
    EXPECT_EQ(num, DlogCheckHostPrintNum(PATH_ROOT, "security") + securityLoss);

    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_LOG_SYNC_SAVE");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AlogPrint_HostLogInterface)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_WARN,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_INFO,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_WARN, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_INFO, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    // 释放
    DlogDestructor();
    EXPECT_EQ(4, DlogCheckHostPrintNum(PATH_ROOT, "debug"));
    EXPECT_EQ(3, DlogCheckHostPrintNum(PATH_ROOT, "run"));
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AlogCheckDebugLogLevelInterface)
{
    // global debug
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    for (uint32_t i = 0; i < INVLID_MOUDLE_ID + 1; i++) { // invalid module id use global level
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_DEBUG));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_INFO));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_WARN));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
    }

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");

    // global info
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "1", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    for (uint32_t i = 0; i < INVLID_MOUDLE_ID + 1; i++) {
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_DEBUG));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_INFO));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_WARN));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
    }

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");

    // global warning
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "2", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    for (uint32_t i = 0; i < INVLID_MOUDLE_ID + 1; i++) {
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_DEBUG));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_INFO));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_WARN));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
    }

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");

    // global error
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "3", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    for (uint32_t i = 0; i < INVLID_MOUDLE_ID + 1; i++) {
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_DEBUG));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_INFO));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_WARN));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
    }

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");

    // global error
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "4", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    for (uint32_t i = 0; i < INVLID_MOUDLE_ID + 1; i++) {
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_DEBUG));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_INFO));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_WARN));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_ERROR));
    }

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");

    // global error, module debug
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "3", 1);
    setenv("ASCEND_MODULE_LOG_LEVEL", "SLOG=0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    for (uint32_t i = 0; i < INVLID_MOUDLE_ID + 1; i++) {
        if (i == SLOG) {
            EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_DEBUG));
            EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_INFO));
            EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_WARN));
            EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
            continue;
        }
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_DEBUG));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_INFO));
        EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_WARN));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
    }

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_MODULE_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");

    // global debug, module warning
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_MODULE_LOG_LEVEL", "SLOG=2", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    for (uint32_t i = 0; i < INVLID_MOUDLE_ID + 1; i++) {
        if (i == SLOG) {
            EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_DEBUG));
            EXPECT_EQ(0, AlogCheckDebugLevel(i, DLOG_INFO));
            EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_WARN));
            EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
            continue;
        }
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_DEBUG));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_INFO));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_WARN));
        EXPECT_EQ(1, AlogCheckDebugLevel(i, DLOG_ERROR));
    }

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_MODULE_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

static void CallAcllogVaList(int32_t moduleId, int32_t level, const char* fmt, ...)
{
    va_list list;
    va_start(list, fmt);
    acllogVaList(moduleId, level, fmt, list);
    va_end(list);
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogCheckDebugLogLevelInterface)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "1", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    EXPECT_EQ(0, acllogCheckDebugLevel(0xff00, DLOG_DEBUG));
    EXPECT_EQ(1, acllogCheckDebugLevel(0xff00, DLOG_INFO));
    EXPECT_EQ(1, acllogCheckDebugLevel(0xff00, DLOG_ERROR));
    EXPECT_EQ(1, acllogCheckDebugLevel(0xffff, DLOG_WARN));
    EXPECT_EQ(1, acllogCheckDebugLevel(0xffff, DLOG_ERROR));
    EXPECT_EQ(1, acllogCheckDebugLevel(SLOG, DLOG_ERROR));
    EXPECT_EQ(0, acllogCheckDebugLevel(0xff00, DLOG_NULL + 1));
    EXPECT_EQ(0, acllogCheckDebugLevel(0xff00 | DEBUG_LOG_MASK, DLOG_INFO));
    EXPECT_EQ(0, acllogCheckDebugLevel(0xff00 | DEBUG_LOG_MASK, DLOG_ERROR));
    EXPECT_EQ(0, acllogCheckDebugLevel(SLOG | DEBUG_LOG_MASK, DLOG_ERROR));
    EXPECT_EQ(0, acllogCheckDebugLevel(0xff00 | RUN_LOG_MASK, DLOG_INFO));
    EXPECT_EQ(0, acllogCheckDebugLevel(0xff00 | RUN_LOG_MASK, DLOG_ERROR));
    EXPECT_EQ(0, acllogCheckDebugLevel(0x1 | RUN_LOG_MASK, DLOG_INFO));

    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogPrintUserModuleId)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    acllogRecord(0xff00, DLOG_INFO, "user module log %d", 1);
    CallAcllogVaList(0xffff, DLOG_WARN, "user va log %d", 2);
    acllogRecord(0xff00 | DEBUG_LOG_MASK, DLOG_INFO, "user module debug log %d", 3);
    CallAcllogVaList(0xffff | DEBUG_LOG_MASK, DLOG_WARN, "user va debug log %d", 4);

    DlogDestructor();
    EXPECT_EQ(4, DlogCheckHostPrintNum(PATH_ROOT, "debug"));
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogPrintUserModuleIdToRunLogWithMask)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    const int32_t runLogModuleId = 0xff00 | RUN_LOG_MASK;
    acllogRecord(runLogModuleId, DLOG_INFO, "user module run log %d", 1);
    CallAcllogVaList(runLogModuleId, DLOG_WARN, "user va run log %d", 2);

    DlogDestructor();
    EXPECT_EQ(0, DlogCheckHostPrintNum(PATH_ROOT, "debug"));
    EXPECT_EQ(2, DlogCheckHostPrintNum(PATH_ROOT, "run"));
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogPrintInternalModuleIdToRunLogWithMask)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    const int32_t runLogModuleId = GE | RUN_LOG_MASK;
    acllogRecord(runLogModuleId, DLOG_INFO, "internal module run log %d", 1);

    DlogDestructor();
    EXPECT_EQ(0, DlogCheckHostPrintNum(PATH_ROOT, "debug"));
    EXPECT_EQ(1, DlogCheckHostPrintNum(PATH_ROOT, "run"));
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogInvalidModuleId_NegativeOne)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // moduleId=-1 为负数，非法入参，应拒绝记录并在系统日志打印原因
    acllogRecord(-1, DLOG_INFO, "invalid module id %d", -1);
    CallAcllogVaList(-1, DLOG_WARN, "invalid module id %d", -1);

    DlogDestructor();

    // 非法 moduleId 不应产生主机日志
    // 若未修复，-1 会被 MODULE_ID_MASK 截断并产生日志
    EXPECT_EQ(0, DlogCheckHostPrintNum(PATH_ROOT, "debug"));

    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogInvalidModuleId_Overflow65536)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // moduleId=65536(0x10000) 超过上限 65535，非法入参，应拒绝记录并在系统日志打印原因
    acllogRecord(0x10000, DLOG_INFO, "invalid module id %d", 65536);
    CallAcllogVaList(0x10000, DLOG_WARN, "invalid module id %d", 65536);

    DlogDestructor();

    // 非法 moduleId 不应产生主机日志
    // 若未修复，65536 会被 MODULE_ID_MASK(0xFFFF) 截断为模块 0 并产生日志
    EXPECT_EQ(0, DlogCheckHostPrintNum(PATH_ROOT, "debug"));

    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogValidModuleId_Baseline)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // moduleId=0xff00(65280) 为合法用户模块，应正常记录
    acllogRecord(0xff00, DLOG_INFO, "valid module log %d", 0xff00);

    DlogDestructor();

    // 合法 moduleId 应产生 1 条主机日志
    EXPECT_EQ(1, DlogCheckHostPrintNum(PATH_ROOT, "debug"));

    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogInvalidModuleId)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    // moduleId 超过上限 65535 或为负数，均为非法入参，应拒绝记录并在系统日志打印原因
    acllogRecord(0x10000, DLOG_INFO, "invalid module id %d", 1);
    CallAcllogVaList(0x20000, DLOG_WARN, "invalid module id %d", 2);
    acllogRecord(-1, DLOG_INFO, "invalid module id %d", 3);
    CallAcllogVaList(-2, DLOG_WARN, "invalid module id %d", 4);
    // 合法 moduleId 仍可正常记录，回归正常路径
    acllogRecord(0xff00, DLOG_INFO, "valid module log");

    DlogDestructor();

    // 非法 moduleId 不应产生主机日志，仅合法 moduleId 产生 1 条；
    // 若未修复，0x10000/0x20000 会被 MODULE_ID_MASK 截断为模块 0 并产生额外日志（共 3 条）
    EXPECT_EQ(1, DlogCheckHostPrintNum(PATH_ROOT, "debug"));

    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}

TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogAllInterface)
{
    // 初始化
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "0", 1);
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    DlogInner(0, DLOG_INFO, "test log interface");
    DlogErrorInner(0, "test log interface");
    DlogWarnInner(0, "test log interface");
    DlogInfoInner(0, "test log interface");
    DlogDebugInner(0, "test log interface");
    DlogEventInner(0, "test log interface");

    KeyValue stKeyValue[1];
    stKeyValue[0].kname = "game";
    stKeyValue[0].value = "over";
    DlogWithKVInner(0, DLOG_INFO, stKeyValue, 1, "test log interface");

    DlogRecord(0, DLOG_INFO, "test log interface");
    va_list list;
    DlogVaList(0, DLOG_INFO, "test log interface", list);

    DlogInnerForC(0, DLOG_INFO, "test log interface");
    DlogWithKVInnerForC(0, DLOG_INFO, stKeyValue, 1, "test log interface");
    DlogRecordForC(0, DLOG_INFO, "test log interface");

    // 释放
    DlogDestructor();
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    EXPECT_EQ(11, DlogCheckHostPrintNum(PATH_ROOT, "debug"));
    EXPECT_EQ(1, DlogCheckHostPrintNum(PATH_ROOT, "run"));
    EXPECT_EQ(0, DlogCheckHostPrintNum(PATH_ROOT, "security"));
}

// host日志落盘
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_HostLogWithUnifiedSwitch)
{
    SetUnifiedSwitch(true);
    // 初始化
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();
    DlogReportInitialize();
    DlogReportStart(0, 0);

    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    Dlog(SLOG | DEBUG_LOG_MASK, DLOG_ERROR, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint] test for mask_debug, error_level.");
    dlog_error(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    dlog_warn(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    dlog_info(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    dlog_debug(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    dlog_error(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    dlog_warn(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    dlog_info(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    dlog_debug(SLOG | RUN_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    EXPECT_EQ(1, AlogCheckDebugLevel(SLOG, DLOG_ERROR));
    // 打印 DLOG_ERROR | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, error_level.");

    // 打印 DLOG_WARN | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_WARN,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, warn_level.");

    // 打印 DLOG_INFO | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_INFO,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, info_level.");

    // 打印 DLOG_DEBUG | DEBUG_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_DEBUG, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_debug, debug_level.");

    // 打印 DLOG_ERROR | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_ERROR,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, error_level.");

    // 打印 DLOG_WARN | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_WARN, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, warn_level.");

    // 打印 DLOG_INFO | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_INFO, "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, info_level.");

    // 打印 DLOG_DEBUG | RUN_LOG_MASK
    AlogRecord(
        SLOG, DLOG_TYPE_RUN, DLOG_DEBUG,
        "[EP_ALOG_HOST_FUNC_UTEST][DlogPrint_HostLog] test for mask_run, debug_level.");

    DlogReportStop(0);
    DlogReportFinalize();
    // 释放
    DlogDestructor();
    EXPECT_EQ(17, GetSlogFuncCallCount(DLOG_VA_LIST));
    EXPECT_EQ(1, GetPlogFuncCallCount(DLOG_REPORT_INITIALIZE));
    EXPECT_EQ(1, GetPlogFuncCallCount(DLOG_REPORT_FINALIZE));
    EXPECT_EQ(1, GetPlogFuncCallCount(DLOG_REPORT_START));
    EXPECT_EQ(1, GetPlogFuncCallCount(DLOG_REPORT_STOP));
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    SetUnifiedSwitch(false);
}
TEST_F(EP_ALOG_HOST_FUNC_UTEST, AcllogCheckDebugLevelWithUnifiedLog)
{
    setenv("ASCEND_GLOBAL_LOG_LEVEL", "3", 1);
    SetUnifiedSwitch(false);
    DlogConstructor();
    DlogDestructor();

    setenv("ASCEND_GLOBAL_LOG_LEVEL", "1", 1);
    SetUnifiedSwitch(true);
    DlogConstructor();

    EXPECT_EQ(1, acllogCheckDebugLevel(0xff00, DLOG_INFO));

    DlogDestructor();
    SetUnifiedSwitch(false);
    unsetenv("ASCEND_GLOBAL_LOG_LEVEL");
}
// The deferred transfer must run at the first API entry, BEFORE the entry's
// forwarding check falls through to the local write path: a process whose
// write path is delegated (plog transferred, no local write callback) must
// forward even its very first log line. Without the entry-level attempt the
// first write falls into the local socket/shm path (DlogInitMsgType reads the
// slogd shmem, CreatSocket connects to slogd) instead of the plog sink of the
// resolved library.
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogPrint_FirstWriteForwardedAfterTransfer)
{
    SetUnifiedSwitch(true);

    // No DlogConstructor here: the first API call must resolve the write path
    // on its own, exactly like a process that logs before any explicit init.
    const int32_t forwardedBefore = GetSlogFuncCallCount(DLOG_VA_LIST);
    dlog_error(SLOG | DEBUG_LOG_MASK, "[EP_ALOG_HOST_FUNC_UTEST][FirstWrite] must be forwarded.");
    EXPECT_EQ(forwardedBefore + 1, GetSlogFuncCallCount(DLOG_VA_LIST));

    // The misroute this guards against marks the local socket connected on
    // the way to slogd; a forwarded first write never touches it.
    EXPECT_EQ(FALSE, IsSocketConnected());

    DlogDestructor();
    SetUnifiedSwitch(false);
}

// Concurrency smoke test: several writers and a level setter hammering the
// write path at once, verifying no crash and a sane level system afterwards.
// The level flips use a non-driver-owned module on purpose: the
// driver-dispatch path resolves its symbol through the mocked dlsym, and
// mockcpp's dispatcher is not thread-safe, so it must stay out of the threaded
// region. The dispatch path's own locking (dlog_drv.c mutexes) is covered by
// review and by the single-threaded dispatch tests above; concurrent DlogFree
// is out of scope because teardown-vs-logger is serialized by the same locks
// (unregister-before-free plus the write-lock callback checks).
TEST_F(EP_ALOG_HOST_FUNC_UTEST, DlogConcurrentWriteAndSetLevel)
{
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    DlogConstructor();

    std::atomic<bool> stop(false);
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; i++) {
        threads.emplace_back([&stop]() {
            while (!stop.load()) {
                dlog_error(SLOG | DEBUG_LOG_MASK, "[ConcurrencyStress] writer line.");
                dlog_info(SLOG | DEBUG_LOG_MASK, "[ConcurrencyStress] writer line.");
            }
        });
    }
    threads.emplace_back([&stop]() {
        while (!stop.load()) {
            (void)dlog_setlevel(SLOG, DLOG_DEBUG, 0);
            (void)dlog_setlevel(SLOG, DLOG_ERROR, 0);
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    stop.store(true);
    for (auto& t : threads) {
        t.join();
    }

    // The level system must still be consistent after the hammering.
    int32_t enableEvent = 0;
    EXPECT_EQ(SYS_OK, dlog_setlevel(SLOG, DLOG_INFO, 0));
    EXPECT_EQ(DLOG_INFO, dlog_getlevel(SLOG, &enableEvent));
    EXPECT_EQ(0, GetErrLogNum());

    DlogDestructor();
    unsetenv("ASCEND_PROCESS_LOG_PATH");
}
