/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/**
 * @file  plog_coverage_utest.cc
 * @brief Coverage-focused unit tests for plog_file_mgr.c (host/device log
 *        write pipeline, file rotation, env-based init) and plog_drv.c
 *        (HDC client/session/platform/buf read-write helpers).
 */

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"

#include "self_log_stub.h"
#include "plog_file_mgr.h"
#include "plog_drv.h"
#include "plog_driver_api.h"
#include "dlog_attr.h"
#include "plog_stub.h"
#include "ascend_hal_stub.h"
#include "system_api_stub.h"
#include "securec.h"
#include "log_common.h"
#include "log_file_util.h"

#include <string>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>

using namespace std;
using namespace testing;

/* g_platform is file-static in plog_drv.c (STATIC is empty under _LOG_UT_),
 * exposed here so each test can reset the platform-info cache. */
extern "C" {
extern uint32_t g_platform;
bool CheckPathValid(const char* ppath);
bool DlogIsGroupMember(uint32_t gid);
}

/* ──────────────────────────────────────────────────────────────────────── *
 *  Part A: plog_file_mgr.c coverage
 * ──────────────────────────────────────────────────────────────────────── */
class PlogFileMgrCovUtest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
        system("rm -rf " PATH_ROOT);
        system("mkdir -p " PATH_ROOT);
        system("echo [DBG][TEST] Start PlogFileMgrCov suite");
    }

    static void TearDownTestCase()
    {
        system("rm -rf " PATH_ROOT);
        unsetenv("ASCEND_PROCESS_LOG_PATH");
        system("echo [DBG][TEST] End PlogFileMgrCov suite");
    }

    virtual void SetUp()
    {
        (void)memset_s(m_originCwd, sizeof(m_originCwd), 0, sizeof(m_originCwd));
        (void)getcwd(m_originCwd, sizeof(m_originCwd));
        system("rm -rf " PATH_ROOT "/*");
        setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
        ResetErrLog();
    }

    virtual void TearDown()
    {
        PlogFileMgrExit();
        // restore cwd/env for subsequent cases even when a test aborts midway
        if (m_originCwd[0] != '\0') {
            (void)chdir(m_originCwd);
        }
        unsetenv("ASCEND_WORK_PATH");
        setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
        GlobalMockObject::verify();
    }

    char m_originCwd[TOOL_MAX_PATH] = {0};
};

static int CountFilesInDir(const char* dir)
{
    char cmd[300] = {0};
    char resFile[300] = {0};
    (void)snprintf_s(resFile, sizeof(resFile), sizeof(resFile) - 1U, "%s/cov_count.txt", PATH_ROOT);
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "ls -lR %s 2>/dev/null | grep -c '^-'", dir);
    (void)snprintf_s(
        cmd, sizeof(cmd), sizeof(cmd) - 1U, "ls -lR %s 2>/dev/null | grep '^-' | wc -l > %s", dir, resFile);
    (void)system(cmd);
    FILE* fp = fopen(resFile, "r");
    if (fp == NULL) {
        return 0;
    }
    char buf[32] = {0};
    (void)fread(buf, 1, sizeof(buf) - 1U, fp);
    (void)fclose(fp);
    return atoi(buf);
}

/* issue #2056: count self-log lines matching a message. This branch has no
 * #2047 capture stub yet, so messages are counted from the LLT_DEBUG LogFile.txt
 * mirror that self_log_stub writes for every WARN/INFO. */
static int CountSelfLogMsg(const char* logFile, const char* sub)
{
    std::ifstream f(logFile);
    if (!f.is_open()) {
        return 0;
    }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    int count = 0;
    size_t pos = 0;
    while ((pos = text.find(sub, pos)) != std::string::npos) {
        count++;
        pos++;
    }
    return count;
}

/* TC: write host logs of every type; exercises PlogWriteFile -> PlogMkdir
 * (debug/security/run + plog subdir creation) -> PlogWrite -> PlogGetFileName
 * (fileNum==0 new-file path) -> PlogCreateNewFileName -> PlogFilePathSplice ->
 * PlogGetFileOfSize (realpath+fopen+stat) -> open/write/chmod. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_AllTypes_Success)
{
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());

    char msg[128] = "coverage host log line";
    uint32_t len = (uint32_t)strlen(msg);
    EXPECT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, len));
    EXPECT_EQ(LOG_SUCCESS, PlogWriteHostLog(SECURITY_LOG, msg, len));
    EXPECT_EQ(LOG_SUCCESS, PlogWriteHostLog(RUN_LOG, msg, len));

    char debugDir[300] = {0};
    char secDir[300] = {0};
    char runDir[300] = {0};
    (void)snprintf_s(debugDir, sizeof(debugDir), sizeof(debugDir) - 1U, "%s/debug/plog", PATH_ROOT);
    (void)snprintf_s(secDir, sizeof(secDir), sizeof(secDir) - 1U, "%s/security/plog", PATH_ROOT);
    (void)snprintf_s(runDir, sizeof(runDir), sizeof(runDir) - 1U, "%s/run/plog", PATH_ROOT);
    EXPECT_GE(CountFilesInDir(debugDir), 1);
    EXPECT_GE(CountFilesInDir(secDir), 1);
    EXPECT_GE(CountFilesInDir(runDir), 1);
}

/* TC: invalid-parameter guards of PlogWriteHostLog. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_InvalidParams)
{
    char msg[16] = "x";
    // before init -> g_plogFileList is NULL
    ASSERT_EQ(nullptr, PlogGetFileMgrInfo());
    EXPECT_EQ(LOG_FAILURE, PlogWriteHostLog(DEBUG_LOG, msg, 1));

    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    EXPECT_EQ(LOG_FAILURE, PlogWriteHostLog(DEBUG_LOG, NULL, 1));   // null msg
    EXPECT_EQ(LOG_FAILURE, PlogWriteHostLog(DEBUG_LOG, msg, 0));    // zero len
    EXPECT_EQ(LOG_FAILURE, PlogWriteHostLog(-1, msg, 1));           // logType < DEBUG_LOG
    EXPECT_EQ(LOG_FAILURE, PlogWriteHostLog(LOG_TYPE_NUM, msg, 1)); // logType >= LOG_TYPE_NUM
}

/* TC: file rotation. With a tiny maxFileSize and maxFileNum, repeated writes
 * exercise: archive+fsync of the full file, currIndex increment and modulo
 * wrap, the fileNum==maxFileNum delete-current-file path, and the archive
 * chmod loop. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_FileRotation)
{
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    // shrink limits so rotation triggers immediately
    fl->hostLogList[DEBUG_LOG].maxFileSize = 4; // 4 bytes
    fl->hostLogList[DEBUG_LOG].maxFileNum = 2;

    char msg[4] = "AB";
    uint32_t len = 2;
    for (int i = 0; i < 4; i++) { // 4 writes -> at least one delete + wrap
        EXPECT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, len));
    }
    char debugDir[300] = {0};
    (void)snprintf_s(debugDir, sizeof(debugDir), sizeof(debugDir) - 1U, "%s/debug/plog", PATH_ROOT);
    // rotation keeps at most maxFileNum active files
    EXPECT_GE(CountFilesInDir(debugDir), 1);
}

/* TC: PlogGetFileOfSize fopen-fail path. An existing file chmod'd to 0000
 * makes fopen("r") fail (fp==NULL) so the fsync/archive block is skipped. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_FopenFailPath)
{
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    // maxFileSize smaller than payload so rotation triggers even when the
    // stat-read fopen fails (filesize stays 0).
    fl->hostLogList[DEBUG_LOG].maxFileSize = 1;

    char msg[4] = "AB";
    // first write creates the file
    ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, 2));
    // strip all permissions from the just-created file so fopen("r") fails
    char cmd[300] = {0};
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "chmod 000 %s/debug/plog/* 2>/dev/null", PATH_ROOT);
    (void)system(cmd);
    // second write hits fp==NULL branch in PlogGetFileOfSize; rotation still
    // creates a fresh file so the write succeeds.
    EXPECT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, 2));
    ResetErrLog();
}

/* TC: device log write success + invalid params. */
TEST_F(PlogFileMgrCovUtest, WriteDeviceLog_SuccessAndInvalid)
{
    char msg[64] = "device log line";
    ASSERT_EQ(nullptr, PlogGetFileMgrInfo());
    EXPECT_EQ(LOG_FAILURE, PlogWriteDeviceLog(msg, NULL));      // null info before init
    PlogDeviceLogInfo badInfo = {0};
    EXPECT_EQ(LOG_FAILURE, PlogWriteDeviceLog(NULL, &badInfo)); // null msg before init

    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());

    PlogDeviceLogInfo info = {0};
    info.len = (uint32_t)strlen(msg);
    info.deviceId = 0;
    info.logType = DEBUG_LOG;
    EXPECT_EQ(LOG_SUCCESS, PlogWriteDeviceLog(msg, &info));

    // invalid params after init
    EXPECT_EQ(LOG_FAILURE, PlogWriteDeviceLog(NULL, &info)); // null msg
    EXPECT_EQ(LOG_FAILURE, PlogWriteDeviceLog(msg, NULL));   // null info
    info.slogFlag = 1;
    EXPECT_EQ(LOG_FAILURE, PlogWriteDeviceLog(msg, &info));  // slogFlag==1
    info.slogFlag = 0;
    info.deviceId = (uint32_t)MAX_DEV_NUM + 1U;              // deviceId > deviceNum
    EXPECT_EQ(LOG_FAILURE, PlogWriteDeviceLog(msg, &info));
    info.deviceId = 0;
    info.logType = LOG_TYPE_NUM; // out of range -> defaults to DEBUG_LOG, success
    EXPECT_EQ(LOG_SUCCESS, PlogWriteDeviceLog(msg, &info));
    char devDir[300] = {0};
    (void)snprintf_s(devDir, sizeof(devDir), sizeof(devDir) - 1U, "%s/debug/device-0", PATH_ROOT);
    EXPECT_GE(CountFilesInDir(devDir), 1);
}

/* TC: PlogGetHostFileNum env parsing via ASCEND_HOST_LOG_FILE_NUM. */
TEST_F(PlogFileMgrCovUtest, FileMgrInit_HostLogFileNumEnv)
{
    const char* envName = "ASCEND_HOST_LOG_FILE_NUM";
    // valid value
    setenv(envName, "5", 1);
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    EXPECT_EQ(5, PlogGetFileMgrInfo()->hostLogList[DEBUG_LOG].maxFileNum);
    PlogFileMgrExit();
    // below minimum -> default
    setenv(envName, "0", 1);
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    EXPECT_EQ(10, PlogGetFileMgrInfo()->hostLogList[DEBUG_LOG].maxFileNum);
    PlogFileMgrExit();
    // above maximum -> default
    setenv(envName, "2000", 1);
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    EXPECT_EQ(10, PlogGetFileMgrInfo()->hostLogList[DEBUG_LOG].maxFileNum);
    PlogFileMgrExit();
    // non-numeric -> default
    setenv(envName, "abc", 1);
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    EXPECT_EQ(10, PlogGetFileMgrInfo()->hostLogList[DEBUG_LOG].maxFileNum);
    PlogFileMgrExit();
    unsetenv(envName);
}

/* TC: PlogGetEnvPath ASCEND_WORK_PATH fallback path. */
TEST_F(PlogFileMgrCovUtest, FileMgrInit_WorkPathFallback)
{
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    setenv("ASCEND_WORK_PATH", PATH_ROOT, 1);
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    EXPECT_NE(nullptr, strstr(fl->rootPath, "log"));
    // restore for subsequent tests
    unsetenv("ASCEND_WORK_PATH");
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
}

/* TC: PlogGetEnvPath ASCEND_WORK_PATH multi-level relative path (issue #937):
 * a non-existent multi-level relative path must be created under the current
 * working directory and host logs must fall under <cwd>/wk1/wk2/log, not the
 * truncated <cwd>/wk1/log. */
TEST_F(PlogFileMgrCovUtest, FileMgrInit_WorkPathMultiLevelRelative)
{
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    char tmpCwd[300] = {0};
    char cmd[300] = {0};
    (void)snprintf_s(tmpCwd, sizeof(tmpCwd), sizeof(tmpCwd) - 1U, "%s/plog_relpath_wk", PATH_ROOT);
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "rm -rf %s && mkdir -p %s", tmpCwd, tmpCwd);
    EXPECT_EQ(0, system(cmd));
    EXPECT_EQ(0, chdir(tmpCwd));

    setenv("ASCEND_WORK_PATH", "wk1/wk2", 1);
    EXPECT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    EXPECT_NE(nullptr, fl);
    if (fl != nullptr) {
        EXPECT_NE(nullptr, strstr(fl->rootPath, "/wk1/wk2/log"));
    }

    char msg[64] = "issue937 multi-level relative work path";
    EXPECT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));
    char debugDir[300] = {0};
    (void)snprintf_s(debugDir, sizeof(debugDir), sizeof(debugDir) - 1U, "%s/wk1/wk2/log/debug/plog", tmpCwd);
    EXPECT_GE(CountFilesInDir(debugDir), 1);

    // cleanup: exit file manager, restore cwd and env; TearDown enforces the
    // same restoration even if a check above aborts the test
    PlogFileMgrExit();
    unsetenv("ASCEND_WORK_PATH");
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    EXPECT_EQ(0, chdir(m_originCwd));
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "rm -rf %s", tmpCwd);
    (void)system(cmd);
}

/* TC: LogMkdirRecur creates a non-existent multi-level relative path under
 * the current working directory, level by level, and keeps the absolute-path
 * behaviour unchanged. */
TEST_F(PlogFileMgrCovUtest, LogMkdirRecur_RelativeMultiLevel)
{
    char tmpCwd[300] = {0};
    char cmd[300] = {0};
    (void)snprintf_s(tmpCwd, sizeof(tmpCwd), sizeof(tmpCwd) - 1U, "%s/plog_mkdir_recur", PATH_ROOT);
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "rm -rf %s && mkdir -p %s", tmpCwd, tmpCwd);
    EXPECT_EQ(0, system(cmd));
    EXPECT_EQ(0, chdir(tmpCwd));

    EXPECT_EQ(SUCCESS, LogMkdirRecur("mr1/mr2/mr3"));
    struct stat st = {0};
    EXPECT_EQ(0, stat("mr1/mr2/mr3", &st));
    EXPECT_TRUE(S_ISDIR(st.st_mode));

    char absDir[300] = {0};
    (void)snprintf_s(absDir, sizeof(absDir), sizeof(absDir) - 1U, "%s/abs1/abs2", tmpCwd);
    EXPECT_EQ(SUCCESS, LogMkdirRecur(absDir));
    EXPECT_EQ(0, stat(absDir, &st));
    EXPECT_TRUE(S_ISDIR(st.st_mode));

    // cleanup (also enforced by TearDown)
    EXPECT_EQ(0, chdir(m_originCwd));
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "rm -rf %s", tmpCwd);
    (void)system(cmd);
}

/* TC: GetValidPath ENOENT fallback (LogBuildAbsolutePath): rebuilds the full
 * absolute path without dropping components, copies absolute paths as-is,
 * rejects paths containing ".." and oversize cwd+path combinations instead of
 * silently truncating them. ToolRealPath/CheckPathValid are mocked so the
 * fallback branches are reached without racing on a deleted directory. */
TEST_F(PlogFileMgrCovUtest, GetValidPath_EnoentFallback)
{
    char path[TOOL_MAX_PATH] = {0};
    char validPath[TOOL_MAX_PATH] = {0};
    char expect[TOOL_MAX_PATH] = {0};

    // relative path fallback: validPath == <cwd>/relx
    (void)snprintf_s(path, sizeof(path), sizeof(path) - 1U, "relx");
    errno = ENOENT;
    MOCKER(CheckPathValid).stubs().will(returnValue(true));
    MOCKER(ToolRealPath).stubs().will(returnValue(SYS_ERROR));
    EXPECT_EQ(SYS_OK, GetValidPath(path, (int32_t)sizeof(path), validPath, (int32_t)sizeof(validPath)));
    GlobalMockObject::reset();
    char cwd[TOOL_MAX_PATH] = {0};
    EXPECT_NE(nullptr, getcwd(cwd, sizeof(cwd)));
    (void)snprintf_s(expect, sizeof(expect), sizeof(expect) - 1U, "%s/relx", cwd);
    EXPECT_STREQ(expect, validPath);

    // absolute path fallback: copied as-is
    (void)snprintf_s(path, sizeof(path), sizeof(path) - 1U, "%s/absfb", PATH_ROOT);
    errno = ENOENT;
    MOCKER(CheckPathValid).stubs().will(returnValue(true));
    MOCKER(ToolRealPath).stubs().will(returnValue(SYS_ERROR));
    EXPECT_EQ(SYS_OK, GetValidPath(path, (int32_t)sizeof(path), validPath, (int32_t)sizeof(validPath)));
    GlobalMockObject::reset();
    EXPECT_STREQ(path, validPath);

    // path containing a ".." component is rejected
    (void)snprintf_s(path, sizeof(path), sizeof(path) - 1U, "a/../b");
    errno = ENOENT;
    MOCKER(CheckPathValid).stubs().will(returnValue(true));
    MOCKER(ToolRealPath).stubs().will(returnValue(SYS_ERROR));
    EXPECT_EQ(SYS_ERROR, GetValidPath(path, (int32_t)sizeof(path), validPath, (int32_t)sizeof(validPath)));
    GlobalMockObject::reset();

    // "a..b" is a normal component, not a parent-directory reference
    (void)snprintf_s(path, sizeof(path), sizeof(path) - 1U, "a..b");
    errno = ENOENT;
    MOCKER(CheckPathValid).stubs().will(returnValue(true));
    MOCKER(ToolRealPath).stubs().will(returnValue(SYS_ERROR));
    EXPECT_EQ(SYS_OK, GetValidPath(path, (int32_t)sizeof(path), validPath, (int32_t)sizeof(validPath)));
    GlobalMockObject::reset();
    (void)snprintf_s(expect, sizeof(expect), sizeof(expect) - 1U, "%s/a..b", cwd);
    EXPECT_STREQ(expect, validPath);

    // oversize cwd+path is rejected instead of silently truncated
    (void)memset_s(path, sizeof(path), 'a', TOOL_MAX_PATH - 6U);
    errno = ENOENT;
    MOCKER(CheckPathValid).stubs().will(returnValue(true));
    MOCKER(ToolRealPath).stubs().will(returnValue(SYS_ERROR));
    EXPECT_EQ(SYS_ERROR, GetValidPath(path, (int32_t)sizeof(path), validPath, (int32_t)sizeof(validPath)));
    GlobalMockObject::reset();
}

/* TC: issue #1112 ASCEND_LOG_GID — DlogGetGid env override at attr init.
 * Full fallback matrix is proven here (ep links the real ToolGetUserGroupId,
 * unlike log_slogd_utest whose stub is a no-op). */
TEST_F(PlogFileMgrCovUtest, DlogGetGid_EnvOverride)
{
    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
    EXPECT_EQ((uint32_t)getgid(), DlogGetGid()); /* baseline: primary group */

    setenv("ASCEND_LOG_GID", "abc", 1);
    DlogInitGlobalAttr();
    EXPECT_EQ((uint32_t)getgid(), DlogGetGid()); /* invalid value falls back */

    setenv("ASCEND_LOG_GID", "12345", 1);
    DlogInitGlobalAttr();
    if (geteuid() == 0) {
        EXPECT_EQ(12345U, DlogGetGid());             /* root bypasses membership check */
    } else {
        EXPECT_EQ((uint32_t)getgid(), DlogGetGid()); /* non-member falls back */
    }

    setenv("ASCEND_LOG_GID", "4294967295", 1);
    DlogInitGlobalAttr();
    EXPECT_EQ((uint32_t)getgid(), DlogGetGid());

    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
    EXPECT_EQ((uint32_t)getgid(), DlogGetGid()); /* restored */
}

/* TC: issue #2056 — an invalid ASCEND_LOG_GID is warned once at attr init;
 * the per-call chown re-parse stays silent (issue observed 9 prints). */
TEST_F(PlogFileMgrCovUtest, EnvGidInvalidWarnOnlyAtAttrInit)
{
    char path[300] = {0};
    char logFile[300] = {0};
    (void)snprintf_s(path, sizeof(path), sizeof(path) - 1U, "%s/issue2056_chown", PATH_ROOT);
    (void)snprintf_s(logFile, sizeof(logFile), sizeof(logFile) - 1U, "%s/LogFile.txt", PATH_ROOT);
    auto chownNineTimes = [&path]() {
        for (int i = 0; i < 9; i++) {
            int fd = open(path, O_CREAT | O_WRONLY, 0644);
            ASSERT_GE(fd, 0) << "iter=" << i;
            (void)close(fd);
            EXPECT_EQ(SYS_OK, ToolChownPath(path)) << "iter=" << i;
            (void)unlink(path);
        }
    };

    setenv("ASCEND_LOG_GID", "abc", 1);
    (void)unlink(logFile);
    DlogInitGlobalAttr();
    EXPECT_EQ(1, CountSelfLogMsg(logFile, "invalid ASCEND_LOG_GID")); /* attr init warns exactly once */
    EXPECT_EQ((uint32_t)getgid(), DlogGetGid());                      /* invalid value falls back */
    uint32_t warnBefore = GetWarnLogNum();
    chownNineTimes();
    EXPECT_EQ(warnBefore, GetWarnLogNum()); /* the chown path adds no new warn */
    EXPECT_EQ(1, CountSelfLogMsg(logFile, "invalid ASCEND_LOG_GID"));

    /* non-member gid: scenario-specific message, still exactly one init warn */
    setenv("ASCEND_LOG_GID", "4294967294", 1);
    if (geteuid() == 0) { /* root bypasses the membership check, force the non-member path */
        MOCKER(DlogIsGroupMember).stubs().will(returnValue(false));
    }
    (void)unlink(logFile);
    DlogInitGlobalAttr();
    GlobalMockObject::reset();
    EXPECT_EQ(1, CountSelfLogMsg(logFile, "is not a group of current user"));
    EXPECT_EQ(0, CountSelfLogMsg(logFile, "invalid ASCEND_LOG_GID")); /* message stays distinct */
    EXPECT_EQ((uint32_t)getgid(), DlogGetGid());                      /* non-member value falls back */
    warnBefore = GetWarnLogNum();
    chownNineTimes();
    EXPECT_EQ(warnBefore, GetWarnLogNum()); /* the chown path adds no new warn */
    EXPECT_EQ(1, CountSelfLogMsg(logFile, "is not a group of current user"));

    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr(); /* restored for later cases */
}

/* TC: issue #1112 ASCEND_LOG_GID end-to-end. A valid env gid (a group the
 * user belongs to; as root any gid, choosing a non-default one so the change
 * is observable) applies to both plog directories (LogMkdir -> ToolChownPath)
 * and log files (PlogChownPath -> DlogGetGid), while uid and mode stay put. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_EnvGidFileAndDir)
{
    gid_t envGid = (geteuid() == 0) ? (gid_t)1 : (gid_t)getgid();
    char gidStr[16] = {0};
    (void)snprintf_s(gidStr, sizeof(gidStr), sizeof(gidStr) - 1U, "%u", (unsigned)envGid);
    setenv("ASCEND_LOG_GID", gidStr, 1);
    DlogInitGlobalAttr(); /* production flow: attr init happens before first write */
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());

    char msg[64] = "issue1112 env gid log";
    ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));

    struct stat st = {0};
    char dir[300] = {0};
    (void)snprintf_s(dir, sizeof(dir), sizeof(dir) - 1U, "%s/debug/plog", PATH_ROOT);
    ASSERT_EQ(0, stat(dir, &st));
    EXPECT_EQ(envGid, st.st_gid);
    EXPECT_EQ(0750U, (unsigned)(st.st_mode & 0777));
    EXPECT_EQ((uid_t)getuid(), st.st_uid);

    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    PlogFileList* list = &fl->hostLogList[DEBUG_LOG];
    char file[600] = {0};
    (void)snprintf_s(
        file, sizeof(file), sizeof(file) - 1U, "%s/%s", list->aucFilePath, list->aucFileName[list->currIndex]);
    ASSERT_EQ(0, stat(file, &st));
    EXPECT_EQ(envGid, st.st_gid);
    EXPECT_EQ(0640U, (unsigned)(st.st_mode & 0777));
    EXPECT_EQ((uid_t)getuid(), st.st_uid);

    /* cleanup: restore attr state for subsequent suites */
    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
}

/* TC: issue #1112 review (Major) — ASCEND_LOG_GID must also converge the
 * ownership of ALREADY-EXISTING plog directories: on upgrade or a second run
 * the log tree exists with the old (primary) group; with the env set, the next
 * run must chown the existing tree to the env gid, otherwise the target group
 * cannot traverse the 0750 dirs to reach the new 0640 log files.
 * Phase 1 creates the tree without the env (legacy state), phase 2 re-inits
 * and writes with the env set, then asserts every tree level converged. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_EnvGidConvergeExistingDirs)
{
    gid_t envGid = (geteuid() == 0) ? (gid_t)1 : (gid_t)getgid();
    char gidStr[16] = {0};
    (void)snprintf_s(gidStr, sizeof(gidStr), sizeof(gidStr) - 1U, "%u", (unsigned)envGid);

    /* phase 1: legacy run without the env — tree created with the primary group */
    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    char msg[64] = "issue1112 converge phase1";
    ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));
    PlogFileMgrExit();

    /* phase 2: run with the env set — existing tree must converge to env gid */
    setenv("ASCEND_LOG_GID", gidStr, 1);
    DlogInitGlobalAttr();
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    (void)snprintf_s(msg, sizeof(msg), sizeof(msg) - 1U, "issue1112 converge phase2");
    ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));

    struct stat st = {0};
    char rootDir[300] = {0};
    char debugDir[300] = {0};
    char plogDir[300] = {0};
    (void)snprintf_s(rootDir, sizeof(rootDir), sizeof(rootDir) - 1U, "%s", PATH_ROOT);
    (void)snprintf_s(debugDir, sizeof(debugDir), sizeof(debugDir) - 1U, "%s/debug", PATH_ROOT);
    (void)snprintf_s(plogDir, sizeof(plogDir), sizeof(plogDir) - 1U, "%s/debug/plog", PATH_ROOT);
    ASSERT_EQ(0, stat(rootDir, &st));
    EXPECT_EQ(envGid, st.st_gid);
    ASSERT_EQ(0, stat(debugDir, &st));
    EXPECT_EQ(envGid, st.st_gid);
    ASSERT_EQ(0, stat(plogDir, &st));
    EXPECT_EQ(envGid, st.st_gid);

    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    PlogFileList* list = &fl->hostLogList[DEBUG_LOG];
    char file[600] = {0};
    (void)snprintf_s(
        file, sizeof(file), sizeof(file) - 1U, "%s/%s", list->aucFilePath, list->aucFileName[list->currIndex]);
    ASSERT_EQ(0, stat(file, &st));
    EXPECT_EQ(envGid, st.st_gid);

    /* cleanup: restore attr state for subsequent suites */
    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
}

/* TC: issue #1112 review round3 (Major) — an invalid ASCEND_LOG_GID must NOT
 * converge the legacy tree: dirs once owned by a valid env gid keep that gid
 * when the next run misconfigures the value (parse/member check fails), so
 * the established "invalid value keeps default behaviour" semantics is not
 * broken by the convergence path. Files do fall back on every write via
 * PlogChownPath (pre-existing behaviour), only directories are protected. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_EnvGidInvalidKeepExistingDirs)
{
    gid_t legacyGid = (geteuid() == 0) ? (gid_t)1 : (gid_t)getgid();
    char gidStr[16] = {0};
    (void)snprintf_s(gidStr, sizeof(gidStr), sizeof(gidStr) - 1U, "%u", (unsigned)legacyGid);

    /* phase 1: valid env gid — tree created and owned by it */
    setenv("ASCEND_LOG_GID", gidStr, 1);
    DlogInitGlobalAttr();
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    char msg[64] = "issue1112 keepdirs phase1";
    ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));
    PlogFileMgrExit();

    /* phase 2: misconfigured value — legacy dirs must keep the legacy gid */
    setenv("ASCEND_LOG_GID", "abc", 1);
    DlogInitGlobalAttr();
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    (void)snprintf_s(msg, sizeof(msg), sizeof(msg) - 1U, "issue1112 keepdirs phase2");
    ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));

    struct stat st = {0};
    char debugDir[300] = {0};
    char plogDir[300] = {0};
    (void)snprintf_s(debugDir, sizeof(debugDir), sizeof(debugDir) - 1U, "%s/debug", PATH_ROOT);
    (void)snprintf_s(plogDir, sizeof(plogDir), sizeof(plogDir) - 1U, "%s/debug/plog", PATH_ROOT);
    ASSERT_EQ(0, stat(debugDir, &st));
    EXPECT_EQ(legacyGid, st.st_gid);
    ASSERT_EQ(0, stat(plogDir, &st));
    EXPECT_EQ(legacyGid, st.st_gid);

    /* cleanup: restore attr state for subsequent suites */
    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
}

/* TC: issue #1112 ASCEND_LOG_GID invalid value — behaviour identical to the
 * pre-feature baseline: dirs and files keep the process primary group. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_EnvGidInvalidFallback)
{
    setenv("ASCEND_LOG_GID", "abc", 1);
    DlogInitGlobalAttr();
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());

    char msg[64] = "issue1112 invalid env gid log";
    ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));

    struct stat st = {0};
    char dir[300] = {0};
    (void)snprintf_s(dir, sizeof(dir), sizeof(dir) - 1U, "%s/debug/plog", PATH_ROOT);
    ASSERT_EQ(0, stat(dir, &st));
    EXPECT_EQ((gid_t)getgid(), st.st_gid);

    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    PlogFileList* list = &fl->hostLogList[DEBUG_LOG];
    char file[600] = {0};
    (void)snprintf_s(
        file, sizeof(file), sizeof(file) - 1U, "%s/%s", list->aucFilePath, list->aucFileName[list->currIndex]);
    ASSERT_EQ(0, stat(file, &st));
    EXPECT_EQ((gid_t)getgid(), st.st_gid);

    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
}

/* TC: issue #1112 negative-number family — signed parse must reject negatives
 * that strtoul would wrap to small positives; all fall back to the primary group. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_EnvGidNegativeFamilyFallback)
{
    const char* negatives[] = {
        "-1",
        "-99999999999999",       /* int64-range negative */
        "-18446744073709551611", /* wraps to 5 under strtoul */
        "-18446744073709551615", /* wraps to 1 under strtoul */
        "-9223372036854775809",  /* just below int64 min */
    };
    for (size_t i = 0; i < sizeof(negatives) / sizeof(negatives[0]); i++) {
        /* fresh tree per value so the directory-creation path is exercised */
        system("rm -rf " PATH_ROOT "/*");
        setenv("ASCEND_LOG_GID", negatives[i], 1);
        DlogInitGlobalAttr();
        ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());

        char msg[64] = "issue1112 negative family log";
        ASSERT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));

        struct stat st = {0};
        char dir[300] = {0};
        (void)snprintf_s(dir, sizeof(dir), sizeof(dir) - 1U, "%s/debug/plog", PATH_ROOT);
        ASSERT_EQ(0, stat(dir, &st)) << "env=" << negatives[i];
        EXPECT_EQ((gid_t)getgid(), st.st_gid) << "env=" << negatives[i];

        PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
        ASSERT_NE(nullptr, fl);
        PlogFileList* list = &fl->hostLogList[DEBUG_LOG];
        char file[600] = {0};
        (void)snprintf_s(
            file, sizeof(file), sizeof(file) - 1U, "%s/%s", list->aucFilePath, list->aucFileName[list->currIndex]);
        ASSERT_EQ(0, stat(file, &st)) << "env=" << negatives[i];
        EXPECT_EQ((gid_t)getgid(), st.st_gid) << "env=" << negatives[i];

        PlogFileMgrExit();
    }
    unsetenv("ASCEND_LOG_GID");
    DlogInitGlobalAttr();
}

/* TC: ASCEND_WORK_PATH as a non-existent multi-level absolute path is created
 * and logs fall under the configured path. */
TEST_F(PlogFileMgrCovUtest, FileMgrInit_WorkPathAbsoluteMultiLevel)
{
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    char absRoot[300] = {0};
    (void)snprintf_s(absRoot, sizeof(absRoot), sizeof(absRoot) - 1U, "%s/plog_abspath_wk/wk1/wk2", PATH_ROOT);
    setenv("ASCEND_WORK_PATH", absRoot, 1);
    EXPECT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    EXPECT_NE(nullptr, fl);
    if (fl != nullptr) {
        EXPECT_NE(nullptr, strstr(fl->rootPath, "/plog_abspath_wk/wk1/wk2/log"));
    }

    // cleanup (also enforced by TearDown)
    PlogFileMgrExit();
    unsetenv("ASCEND_WORK_PATH");
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
}

/* TC: ASCEND_WORK_PATH longer than MAX_FILEDIR_LEN (255) must be rejected
 * instead of being silently truncated into a wrong rootPath; the manager
 * falls back to the default home path. The overlong directory is created in
 * advance so that CheckPathValid/realpath succeed and the truncation point
 * of PlogGetEnvPath is actually reached. */
TEST_F(PlogFileMgrCovUtest, FileMgrInit_WorkPathTooLongFallbackDefault)
{
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    // PATH_ROOT(38) + "/toolong_" + 240*'a' = 287 bytes > MAX_FILEDIR_LEN(255)
    char longRoot[TOOL_MAX_PATH] = {0};
    char cmd[TOOL_MAX_PATH] = {0};
    (void)snprintf_s(longRoot, sizeof(longRoot), sizeof(longRoot) - 1U, "%s/toolong_", PATH_ROOT);
    (void)memset_s(longRoot + strlen(longRoot), sizeof(longRoot) - strlen(longRoot), 'a', 240U);
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "mkdir -p %s", longRoot);
    EXPECT_EQ(0, system(cmd));
    setenv("ASCEND_WORK_PATH", longRoot, 1);

    EXPECT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    EXPECT_NE(nullptr, fl);
    if (fl != nullptr) {
        EXPECT_NE(nullptr, strstr(fl->rootPath, "ascend"));
        EXPECT_EQ(nullptr, strstr(fl->rootPath, "toolong_"));
    }

    // cleanup (also enforced by TearDown)
    PlogFileMgrExit();
    unsetenv("ASCEND_WORK_PATH");
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
    (void)snprintf_s(cmd, sizeof(cmd), sizeof(cmd) - 1U, "rm -rf %s", longRoot);
    (void)system(cmd);
}

/* TC: ASCEND_WORK_PATH within MAX_FILEDIR_LEN keeps using the env path. */
TEST_F(PlogFileMgrCovUtest, FileMgrInit_WorkPathNearLimitAccepted)
{
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    // PATH_ROOT(38) + "/ok_" + 190*'b' = 232 bytes, plus "/log/" fits 255
    char nearRoot[TOOL_MAX_PATH] = {0};
    (void)snprintf_s(nearRoot, sizeof(nearRoot), sizeof(nearRoot) - 1U, "%s/ok_", PATH_ROOT);
    (void)memset_s(nearRoot + strlen(nearRoot), sizeof(nearRoot) - strlen(nearRoot), 'b', 190U);
    setenv("ASCEND_WORK_PATH", nearRoot, 1);

    EXPECT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    EXPECT_NE(nullptr, fl);
    if (fl != nullptr) {
        EXPECT_NE(nullptr, strstr(fl->rootPath, "/ok_"));
    }

    // cleanup (also enforced by TearDown)
    PlogFileMgrExit();
    unsetenv("ASCEND_WORK_PATH");
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
}

/* TC: PlogInitRootPath default home-directory path when no env is set. */
TEST_F(PlogFileMgrCovUtest, FileMgrInit_DefaultHomePath)
{
    unsetenv("ASCEND_PROCESS_LOG_PATH");
    unsetenv("ASCEND_WORK_PATH");
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    EXPECT_NE(nullptr, strstr(fl->rootPath, "ascend"));
    setenv("ASCEND_PROCESS_LOG_PATH", PATH_ROOT, 1);
}

/* TC: PlogFileMgrExit is safe when not initialised. */
TEST_F(PlogFileMgrCovUtest, FileMgrExit_NullListSafe)
{
    ASSERT_EQ(nullptr, PlogGetFileMgrInfo());
    PlogFileMgrExit(); // must not crash
    EXPECT_EQ(nullptr, PlogGetFileMgrInfo());
}

/* TC: PlogWriteDeviceLog "device log file list is null" guard. */
TEST_F(PlogFileMgrCovUtest, WriteDeviceLog_DeviceLogListNull)
{
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    PlogFileList* saved = fl->deviceLogList[DEBUG_LOG];
    fl->deviceLogList[DEBUG_LOG] = NULL; // force the null-list branch
    PlogDeviceLogInfo info = {0};
    info.len = 4;
    info.deviceId = 0;
    info.logType = DEBUG_LOG;
    char msg[8] = "dev";
    EXPECT_EQ(LOG_FAILURE, PlogWriteDeviceLog(msg, &info));
    fl->deviceLogList[DEBUG_LOG] = saved; // restore so Exit can free it
}

/* TC: PlogReinitFileHeadsForChild skips deviceLogList entries that are NULL. */
TEST_F(PlogFileMgrCovUtest, ReinitForChild_DeviceLogListNull)
{
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    PlogFileMgrInfo* fl = PlogGetFileMgrInfo();
    ASSERT_NE(nullptr, fl);
    PlogFileList* saved = fl->deviceLogList[SECURITY_LOG];
    fl->deviceLogList[SECURITY_LOG] = NULL;
    PlogReinitFileHeadsForChild();           // covers the NULL `continue` branch
    fl->deviceLogList[SECURITY_LOG] = saved; // restore for clean Exit
}

/* TC: PlogChownPath failure path inside PlogWrite. fchown to a foreign uid
 * (as non-root) fails, exercising the chown-error log without aborting. */
TEST_F(PlogFileMgrCovUtest, WriteHostLog_ChownFail)
{
    ASSERT_EQ(LOG_SUCCESS, PlogFileMgrInit());
    // 直接让 fchown 失败即可覆盖该分支。
    // 不可改为打桩 DlogGetUid/DlogGetGid：其返回值还被 socket 路径的
    // getpwuid 使用，伪造 uid 会使该路径反复重试，导致用例挂死。
    MOCKER(fchown).stubs().will(returnValue(-1));
    char msg[16] = "chown fail test";
    EXPECT_EQ(LOG_SUCCESS, PlogWriteHostLog(DEBUG_LOG, msg, (uint32_t)strlen(msg)));
    ResetErrLog();
}

/* ──────────────────────────────────────────────────────────────────────── *
 *  Part B: plog_drv.c coverage
 * ──────────────────────────────────────────────────────────────────────── */
class PlogDrvCovUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        system("rm -rf " PATH_ROOT "/*");
        system("mkdir -p " PATH_ROOT); // LogPrintSys writes PATH_ROOT/LogFile.txt
        MOCKER(dlopen).stubs().will(invoke(logDlopen));
        MOCKER(dlclose).stubs().will(invoke(logDlclose));
        MOCKER(dlsym).stubs().will(invoke(logDlsym));
        g_platform = PLATFORM_INVALID_VALUE; // reset platform-info cache
        ResetErrLog();
        ASSERT_EQ(0, DrvFunctionsInit());
    }

    virtual void TearDown()
    {
        (void)DrvFunctionsUninit();
        GlobalMockObject::verify();
    }

    static void SetUpTestCase()
    {
        system("rm -rf " PATH_ROOT);
        system("mkdir -p " PATH_ROOT);
    }

    static void TearDownTestCase() { system("rm -rf " PATH_ROOT); }
};

/* --- DrvClientCreate / DrvClientRelease --- */
TEST_F(PlogDrvCovUtest, DrvClientCreate_Success)
{
    HDC_CLIENT client = NULL;
    EXPECT_EQ(0, DrvClientCreate(&client, 0));
    EXPECT_NE(nullptr, client);
}

TEST_F(PlogDrvCovUtest, DrvClientCreate_NullClient) { EXPECT_EQ(-1, DrvClientCreate(NULL, 0)); }

TEST_F(PlogDrvCovUtest, DrvClientCreate_CreateFailed)
{
    MOCKER(drvHdcClientCreate).stubs().will(returnValue((drvError_t)DRV_ERROR_BUSY));
    HDC_CLIENT client = NULL;
    EXPECT_EQ(-1, DrvClientCreate(&client, 0));
}

TEST_F(PlogDrvCovUtest, DrvClientCreate_NullHdcClient)
{
    // mock returns success but leaves the out-param NULL -> null-client guard
    MOCKER(drvHdcClientCreate).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    HDC_CLIENT client = NULL;
    EXPECT_EQ(-1, DrvClientCreate(&client, 0));
}

TEST_F(PlogDrvCovUtest, DrvClientRelease_NullAndSuccess)
{
    EXPECT_EQ(0, DrvClientRelease(NULL));
    HDC_CLIENT client = (HDC_CLIENT)1;
    EXPECT_EQ(0, DrvClientRelease(client));
}

TEST_F(PlogDrvCovUtest, DrvClientRelease_BusyRetryLoop)
{
    // mock ToolSleep so the 30-iteration busy loop does not stall
    MOCKER(ToolSleep).stubs().will(returnValue(0));
    MOCKER(drvHdcClientDestroy).stubs().will(returnValue((drvError_t)DRV_ERROR_CLIENT_BUSY));
    HDC_CLIENT client = (HDC_CLIENT)1;
    EXPECT_EQ(0, DrvClientRelease(client)); // always returns 0
}

/* --- DrvSessionInit / DrvSessionRelease --- */
TEST_F(PlogDrvCovUtest, DrvSessionInit_Success)
{
    HDC_CLIENT client = (HDC_CLIENT)1;
    HDC_SESSION session = NULL;
    EXPECT_EQ(0, DrvSessionInit(client, &session, 0));
    EXPECT_NE(nullptr, session);
}

TEST_F(PlogDrvCovUtest, DrvSessionInit_InvalidParams)
{
    HDC_CLIENT client = (HDC_CLIENT)1;
    HDC_SESSION session = NULL;
    EXPECT_EQ(-1, DrvSessionInit(NULL, &session, 0));                  // null client
    EXPECT_EQ(-1, DrvSessionInit(client, NULL, 0));                    // null session
    EXPECT_EQ(-1, DrvSessionInit(client, &session, -1));               // devId < 0
    EXPECT_EQ(-1, DrvSessionInit(client, &session, HOST_MAX_DEV_NUM)); // devId >= max
}

TEST_F(PlogDrvCovUtest, DrvSessionInit_ConnectFailed)
{
    MOCKER(drvHdcSessionConnect).stubs().will(returnValue((drvError_t)DRV_ERROR_SOCKET_CONNECT));
    HDC_CLIENT client = (HDC_CLIENT)1;
    HDC_SESSION session = NULL;
    EXPECT_EQ(-1, DrvSessionInit(client, &session, 0));
}

TEST_F(PlogDrvCovUtest, DrvSessionInit_SetRefFailed)
{
    MOCKER(drvHdcSetSessionReference).stubs().will(returnValue((drvError_t)DRV_ERROR_INNER_ERR));
    HDC_CLIENT client = (HDC_CLIENT)1;
    HDC_SESSION session = NULL;
    EXPECT_EQ(-1, DrvSessionInit(client, &session, 0));
}

TEST_F(PlogDrvCovUtest, DrvSessionRelease_NullAndSuccessAndFail)
{
    EXPECT_EQ(-1, DrvSessionRelease(NULL));
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(0, DrvSessionRelease(session));
    MOCKER(drvHdcSessionClose).stubs().will(returnValue((drvError_t)DRV_ERROR_SOCKET_CLOSE));
    EXPECT_EQ(-1, DrvSessionRelease(session));
}

/* --- DrvGetPlatformInfo --- */
TEST_F(PlogDrvCovUtest, DrvGetPlatformInfo_NullInfo) { EXPECT_EQ(-1, DrvGetPlatformInfo(NULL)); }

TEST_F(PlogDrvCovUtest, DrvGetPlatformInfo_FetchAndCache)
{
    unsigned int info = PLATFORM_INVALID_VALUE;
    // first call: cache empty -> fetches via the real loaded stub (HOST_SIDE)
    EXPECT_EQ(0, DrvGetPlatformInfo(&info));
    EXPECT_EQ(HOST_SIDE, info);
    // second call: cache hit -> returns cached value without calling driver
    info = PLATFORM_INVALID_VALUE;
    EXPECT_EQ(0, DrvGetPlatformInfo(&info));
    EXPECT_EQ(HOST_SIDE, info);
}

TEST_F(PlogDrvCovUtest, DrvGetPlatformInfo_GetFailed)
{
    MOCKER(drvGetPlatformInfo).stubs().will(returnValue((drvError_t)DRV_ERROR_BUSY));
    unsigned int info = PLATFORM_INVALID_VALUE;
    EXPECT_EQ(-1, DrvGetPlatformInfo(&info));
}

static drvError_t PlatInfoInvalidStub(uint32_t* info)
{
    if (info != NULL) {
        *info = 999; // neither DEVICE_SIDE nor HOST_SIDE
    }
    return DRV_ERROR_NONE;
}

TEST_F(PlogDrvCovUtest, DrvGetPlatformInfo_InvalidPlatform)
{
    MOCKER(drvGetPlatformInfo).stubs().will(invoke(PlatInfoInvalidStub));
    unsigned int info = PLATFORM_INVALID_VALUE;
    EXPECT_EQ(-1, DrvGetPlatformInfo(&info));
}

/* --- DrvGetDevNum --- */
TEST_F(PlogDrvCovUtest, DrvGetDevNum_SuccessAndFail)
{
    unsigned int num = 0;
    EXPECT_EQ(0, DrvGetDevNum(&num));
    EXPECT_EQ(1U, num);
    // NOTE: DrvGetDevNum(NULL) is intentionally NOT tested: the production code
    // dereferences `num` without a NULL guard, so passing NULL would crash.
    MOCKER(drvGetDevNum).stubs().will(returnValue((drvError_t)DRV_ERROR_INNER_ERR));
    EXPECT_EQ(-1, DrvGetDevNum(&num));
}

/* --- DrvBufWrite --- */
TEST_F(PlogDrvCovUtest, DrvBufWrite_SinglePacket)
{
    HDC_SESSION session = (HDC_SESSION)1;
    const char* buf = "hello plog";
    EXPECT_EQ(0, DrvBufWrite(session, buf, strlen(buf)));
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_MultiPacket)
{
    HDC_SESSION session = (HDC_SESSION)1;
    string big(600000, 'X'); // larger than HDC max segment -> subcontract
    EXPECT_EQ(0, DrvBufWrite(session, big.data(), big.size()));
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_InvalidParams)
{
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(-1, DrvBufWrite(NULL, "x", 1));
    EXPECT_EQ(-1, DrvBufWrite(session, NULL, 1));
    EXPECT_EQ(-1, DrvBufWrite(session, "x", 0));
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_CapacityFailed)
{
    MOCKER(drvHdcGetCapacity).stubs().will(returnValue((drvError_t)DRV_ERROR_BUSY));
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(-1, DrvBufWrite(session, "x", 1));
}

static drvError_t CapInvalidStub(struct drvHdcCapacity* capacity)
{
    if (capacity != NULL) {
        capacity->maxSegment = 0; // invalid
    }
    return DRV_ERROR_NONE;
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_CapacityInvalid)
{
    MOCKER(drvHdcGetCapacity).stubs().will(invoke(CapInvalidStub));
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(-1, DrvBufWrite(session, "x", 1));
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_AllocMsgFailed)
{
    MOCKER(drvHdcAllocMsg).stubs().will(returnValue((drvError_t)DRV_ERROR_NO_RESOURCES));
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(-1, DrvBufWrite(session, "x", 1));
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_AddBufferFailed)
{
    MOCKER(drvHdcAddMsgBuffer).stubs().will(returnValue((drvError_t)DRV_ERROR_INNER_ERR));
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(-1, DrvBufWrite(session, "x", 1));
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_SendFailed)
{
    MOCKER(halHdcSend).stubs().will(returnValue((drvError_t)DRV_ERROR_SEND_MESG));
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(-1, DrvBufWrite(session, "abcdef", 6));
}

TEST_F(PlogDrvCovUtest, DrvBufWrite_ReuseFailed)
{
    MOCKER(drvHdcReuseMsg).stubs().will(returnValue((drvError_t)DRV_ERROR_INNER_ERR));
    HDC_SESSION session = (HDC_SESSION)1;
    EXPECT_EQ(-1, DrvBufWrite(session, "abcdef", 6));
}

/* --- DrvBufRead --- */
struct CovRecvPkt {
    DataPacket hdr;
    char data[16];
};
static struct CovRecvPkt g_covPkt;

static drvError_t GetMsgBufSingle(struct drvHdcMsg* msg, int idx, char** pBuf, int* pLen)
{
    (void)msg;
    (void)idx;
    *pBuf = (char*)&g_covPkt;
    *pLen = (int)sizeof(g_covPkt);
    return DRV_ERROR_NONE;
}

static int g_covMultiCall = 0;
static drvError_t GetMsgBufMulti(struct drvHdcMsg* msg, int idx, char** pBuf, int* pLen)
{
    (void)msg;
    (void)idx;
    *pBuf = (char*)&g_covPkt;
    *pLen = (int)sizeof(g_covPkt);
    if (g_covMultiCall == 0) {
        g_covPkt.hdr.isLast = (char)(~DATA_LAST_PACKET);
    } else {
        g_covPkt.hdr.isLast = (char)DATA_LAST_PACKET;
    }
    g_covMultiCall++;
    return DRV_ERROR_NONE;
}

static int g_covPktLen = 0; // controlled recv length for length-validation cases
static drvError_t GetMsgBufCtrlLen(struct drvHdcMsg* msg, int idx, char** pBuf, int* pLen)
{
    (void)msg;
    (void)idx;
    *pBuf = (char*)&g_covPkt;
    *pLen = g_covPktLen;
    return DRV_ERROR_NONE;
}

static void PrepCovPkt(const char* data, unsigned int dataLen, char isLast)
{
    (void)memset_s(&g_covPkt, sizeof(g_covPkt), 0, sizeof(g_covPkt));
    g_covPkt.hdr.dataLen = dataLen;
    g_covPkt.hdr.isLast = isLast;
    g_covPkt.hdr.type = LOG_LITTLE_PACKAGE;
    if (dataLen > 0) {
        (void)memcpy_s(g_covPkt.data, sizeof(g_covPkt.data), data, dataLen);
    }
}

TEST_F(PlogDrvCovUtest, DrvBufRead_InvalidParams)
{
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_INVALID_PARAM, DrvBufRead(NULL, 0, &buf, &len, 1));
    EXPECT_EQ(LOG_INVALID_PARAM, DrvBufRead(session, 0, NULL, &len, 1));
    EXPECT_EQ(LOG_INVALID_PARAM, DrvBufRead(session, 0, &buf, NULL, 1));
    EXPECT_EQ(LOG_INVALID_PARAM, DrvBufRead(session, -1, &buf, &len, 1));
    EXPECT_EQ(LOG_INVALID_PARAM, DrvBufRead(session, HOST_MAX_DEV_NUM, &buf, &len, 1));
}

TEST_F(PlogDrvCovUtest, DrvBufRead_SuccessSinglePacket)
{
    PrepCovPkt("test", 4, (char)DATA_LAST_PACKET);
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(invoke(GetMsgBufSingle));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_SUCCESS, DrvBufRead(session, 0, &buf, &len, 100));
    EXPECT_EQ(4U, len);
    free(buf);
}

TEST_F(PlogDrvCovUtest, DrvBufRead_SuccessMultiPacket)
{
    g_covMultiCall = 0;
    PrepCovPkt("aaaa", 4, (char)(~DATA_LAST_PACKET)); // first packet not-last
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(invoke(GetMsgBufMulti));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_SUCCESS, DrvBufRead(session, 0, &buf, &len, 100));
    EXPECT_EQ(8U, len); // two 4-byte packets
    free(buf);
}

TEST_F(PlogDrvCovUtest, DrvBufRead_AllocMsgFailed)
{
    MOCKER(drvHdcAllocMsg).stubs().will(returnValue((drvError_t)DRV_ERROR_NO_RESOURCES));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_NE(LOG_SUCCESS, DrvBufRead(session, 0, &buf, &len, 100));
}

TEST_F(PlogDrvCovUtest, DrvBufRead_RecvErrorMapping)
{
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    // chain: each DrvBufRead triggers exactly one Recv call (errors goto
    // READ_ERROR immediately, so the recv loop runs once per call).
    MOCKER(halHdcRecv)
        .stubs()
        .will(returnValue((drvError_t)DRV_ERROR_SOCKET_CLOSE))
        .then(returnValue((drvError_t)DRV_ERROR_NON_BLOCK))
        .then(returnValue((drvError_t)DRV_ERROR_WAIT_TIMEOUT))
        .then(returnValue((drvError_t)DRV_ERROR_BUSY));
    EXPECT_EQ(LOG_SESSION_CLOSE, DrvBufRead(session, 0, &buf, &len, 1));
    EXPECT_EQ(LOG_FAILURE, DrvBufRead(session, 0, &buf, &len, 1));
    EXPECT_EQ(LOG_SESSION_RECV_TIMEOUT, DrvBufRead(session, 0, &buf, &len, 1));
    EXPECT_EQ(LOG_FAILURE, DrvBufRead(session, 0, &buf, &len, 1));
}

TEST_F(PlogDrvCovUtest, DrvBufRead_GetMsgBufferFailed)
{
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(returnValue((drvError_t)DRV_ERROR_INNER_ERR));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_FAILURE, DrvBufRead(session, 0, &buf, &len, 100));
}

TEST_F(PlogDrvCovUtest, DrvBufRead_GetMsgBufferNullBuf)
{
    // stub leaves pBuf NULL -> "(drvErr != NONE) || (pBuf == NULL)" guard fires.
    // READ_ERROR returns the last drvErr (NONE), which DrvBufRead maps to SUCCESS.
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_SUCCESS, DrvBufRead(session, 0, &buf, &len, 100));
}

TEST_F(PlogDrvCovUtest, DrvBufRead_ReuseFailed)
{
    PrepCovPkt("test", 4, (char)DATA_LAST_PACKET);
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(invoke(GetMsgBufSingle));
    MOCKER(drvHdcReuseMsg).stubs().will(returnValue((drvError_t)DRV_ERROR_INNER_ERR));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_FAILURE, DrvBufRead(session, 0, &buf, &len, 100));
}

/* --- length validation of untrusted HDC DataPacket (issue #1484, CWE-125) --- */
TEST_F(PlogDrvCovUtest, DrvBufRead_PktLenOverflow)
{
    // peer claims 256 bytes of data but only 28 bytes were actually received:
    // dataLen must be validated against the driver-reported pBufLen
    PrepCovPkt("test", 4, (char)DATA_LAST_PACKET);
    g_covPkt.hdr.dataLen = 0x100;
    g_covPktLen = (int)sizeof(g_covPkt);
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(invoke(GetMsgBufCtrlLen));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_FAILURE, DrvBufRead(session, 0, &buf, &len, 100));
    EXPECT_EQ(NULL, buf);
}

TEST_F(PlogDrvCovUtest, DrvBufRead_PktHdrTooShort)
{
    // recv length smaller than the fixed DataPacket header: no header field may be read
    PrepCovPkt("test", 4, (char)DATA_LAST_PACKET);
    g_covPktLen = 4; // < sizeof(DataPacket)
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(invoke(GetMsgBufCtrlLen));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_FAILURE, DrvBufRead(session, 0, &buf, &len, 100));
    EXPECT_EQ(NULL, buf);
}

TEST_F(PlogDrvCovUtest, DrvBufRead_PktLenExactBoundary)
{
    // tightly packed peer packet: pBufLen == offsetof(DataPacket, data) + dataLen
    PrepCovPkt("test", 4, (char)DATA_LAST_PACKET);
    g_covPktLen = 9 + 4; // offsetof(DataPacket, data) + dataLen
    MOCKER(halHdcRecv).stubs().will(returnValue((drvError_t)DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(invoke(GetMsgBufCtrlLen));
    HDC_SESSION session = (HDC_SESSION)1;
    char* buf = NULL;
    unsigned int len = 0;
    EXPECT_EQ(LOG_SUCCESS, DrvBufRead(session, 0, &buf, &len, 100));
    EXPECT_EQ(4U, len);
    free(buf);
}
