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
#include "atrace_api.h"
#include "tracer_core.h"
#include "stacktrace_signal.h"
#include "trace_attr.h"
#include "adiag_list.h"
#include "adiag_utils.h"
#include "trace_system_api.h"
#include <cerrno>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

class TraceUtilUtest : public testing::Test {
protected:
    static void SetUpTestCase() {}
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
    static void TearDownTestCase() {}
};

TEST_F(TraceUtilUtest, AdiagListInit)
{
    struct AdiagList list;
    AdiagStatus ret = AdiagListInit(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    ret = AdiagListDestroy(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);
}

TEST_F(TraceUtilUtest, TraceListInsertOne)
{
    struct AdiagList list;
    AdiagStatus ret = AdiagListInit(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    char node[] = "node1";
    ret = AdiagListInsert(&list, node);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    ret = AdiagListRemove(&list, node);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    ret = AdiagListDestroy(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);
}

TEST_F(TraceUtilUtest, TraceListInsertTwo)
{
    struct AdiagList list;
    AdiagStatus ret = AdiagListInit(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    char node[] = "node1";
    ret = AdiagListInsert(&list, node);
    EXPECT_EQ(ret, ADIAG_SUCCESS);
    ret = AdiagListInsert(&list, node);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    ret = AdiagListRemoveAll(&list, node, NULL);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    ret = AdiagListDestroy(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);
}

TEST_F(TraceUtilUtest, TraceListInsertFailed)
{
    MOCKER(AdiagMalloc).stubs().will(returnValue((void*)NULL));
    struct AdiagList list;
    AdiagStatus ret = AdiagListInit(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);

    char node[] = "node1";
    ret = AdiagListInsert(&list, node);
    EXPECT_EQ(ret, ADIAG_FAILURE);

    ret = AdiagListDestroy(&list);
    EXPECT_EQ(ret, ADIAG_SUCCESS);
}

TEST_F(TraceUtilUtest, TestAdiagQuickSort)
{
    int32_t arraySize = 9;
    int32_t array[arraySize] = {5, 8, 1, 3, 7, 9, 2, 6, 4};
    int32_t expectArray[arraySize] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    AdiagQuickSort(array, 0, arraySize - 1);
    for (int32_t i = 0; i < arraySize; i++) {
        EXPECT_EQ(expectArray[i], array[i]);
    }
}

TEST_F(TraceUtilUtest, TestAdiagQuickSortFailed)
{
    int32_t arraySize = 9;
    int32_t array[arraySize] = {5, 8, 1, 3, 7, 9, 2, 6, 4};
    AdiagQuickSort(array, 0, 1024);
    for (int32_t i = 0; i < arraySize; i++) {
        EXPECT_EQ(array[i], array[i]);
    }
}

TEST_F(TraceUtilUtest, TestAdiagStrToInt)
{
    AdiagStatus ret = ADIAG_FAILURE;
    int32_t value = 0;
    long long num = INT32_MAX;
    char str[30] = {0};
    (void)sprintf(str, "%lld", num);

    ret = AdiagStrToInt(NULL, &value);
    EXPECT_EQ(ADIAG_FAILURE, ret);

    ret = AdiagStrToInt("123456", NULL);
    EXPECT_EQ(ADIAG_FAILURE, ret);

    ret = AdiagStrToInt(str, &value);
    EXPECT_EQ(ADIAG_SUCCESS, ret);
    EXPECT_EQ(num, value);
}

TEST_F(TraceUtilUtest, AdiagListForEachTraverseFailed)
{
    struct AdiagList list;
    AdiagStatus ret = AdiagListInit(&list);
    EXPECT_EQ(ADIAG_SUCCESS, ret);
    MOCKER(AdiagLockGet).expects(never());
    AdiagListForEachTraverse(&list, NULL, NULL);
    AdiagListForEachTraverse(NULL, (const AdiagListTraverseFunc)1, NULL);
}

TEST_F(TraceUtilUtest, TestTraceDriverApi)
{
    MOCKER(TraceDlclose).stubs().will(returnValue(-1));
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    TraceAttrExit();
}

namespace {
int TraceMkdirPermissionDenied(const char*, mode_t)
{
    errno = EACCES;
    return -1;
}
} // namespace

TEST_F(TraceUtilUtest, TestTraceMkdir)
{
    MOCKER(access).expects(once()).will(returnValue(-1));
    MOCKER(mkdir).expects(once()).will(invoke(TraceMkdirPermissionDenied));
    MOCKER(chmod).expects(never());
    MOCKER(chown).expects(never());
    EXPECT_EQ(TRACE_MKDIR_FAIL, TraceMkdir("/tmp/trace-util-ut", 0750U, 0U, 0U));
}

TEST_F(TraceUtilUtest, TestTraceMkdirChmodFailed)
{
    // chmod failed: the directory created by this call must be rolled back so
    // a later retry starts from a clean state instead of treating the leftover
    // (unconverged) directory as an existing one.
    MOCKER(access).expects(once()).will(returnValue(-1));
    MOCKER(mkdir).expects(once()).will(returnValue(0));
    MOCKER(chmod).expects(once()).will(returnValue(-1));
    MOCKER(rmdir).expects(once()).will(returnValue(0));
    MOCKER(chown).expects(never());
    EXPECT_EQ(TRACE_CHMOD_FAIL, TraceMkdir("/tmp/trace-util-ut", 0750U, 0U, 0U));
}

TEST_F(TraceUtilUtest, TestTraceMkdirChownFailed)
{
    MOCKER(access).expects(once()).will(returnValue(-1));
    MOCKER(mkdir).expects(once()).will(returnValue(0));
    MOCKER(chmod).expects(once()).will(returnValue(0));
    MOCKER(chown).expects(once()).will(returnValue(-1));
    // chown failed: same rollback requirement as the chmod failure above.
    MOCKER(rmdir).expects(once()).will(returnValue(0));
    EXPECT_EQ(TRACE_CHOWN_FAIL, TraceMkdir("/tmp/trace-util-ut", 0750U, 0U, 0U));
}

TEST_F(TraceUtilUtest, TestTraceMkdirRollbackLeavesNoLeftover)
{
    // End-to-end rollback: a fresh path whose chmod fails must not leave the
    // directory behind, and a following retry on the clean path succeeds and
    // converges normally (no "existing directory" shortcut from leftovers).
    const std::string dir = "/tmp/trace-util-rollback-ut";
    ASSERT_EQ(0, system(("rm -rf " + dir).c_str()));

    // Only chmod is stubbed: access, mkdir and rmdir run for real, so the
    // directory is really created and the rollback really removes it; the
    // assertions below fail if the rollback is dropped.
    MOCKER(chmod).stubs().will(returnValue(-1));
    EXPECT_EQ(TRACE_CHMOD_FAIL, TraceMkdir(dir.c_str(), 0750U, getuid(), getgid()));
    GlobalMockObject::verify();
    EXPECT_NE(0, access(dir.c_str(), F_OK)) << "failed mkdir must roll back the created directory";

    // Retry without mocks: the path is clean, so this run creates and
    // converges the directory from scratch.
    EXPECT_EQ(TRACE_SUCCESS, TraceMkdir(dir.c_str(), 0750U, getuid(), getgid()));
    struct stat st = {};
    ASSERT_EQ(0, stat(dir.c_str(), &st));
    EXPECT_EQ(static_cast<mode_t>(0750), st.st_mode & 0777);
    EXPECT_EQ(getgid(), st.st_gid);
    ASSERT_EQ(0, system(("rm -rf " + dir).c_str()));
}

TEST_F(TraceUtilUtest, TestTraceMkdirExistingDirConvergesOwner)
{
    const std::string dir = "/tmp/trace-util-owner-ut";
    ASSERT_EQ(0, system(("mkdir -p " + dir + " && chmod 0700 " + dir).c_str()));
    EXPECT_EQ(TRACE_SUCCESS, TraceMkdir(dir.c_str(), 0750U, getuid(), getgid()));

    struct stat st = {};
    ASSERT_EQ(0, stat(dir.c_str(), &st));
    EXPECT_EQ(static_cast<mode_t>(0700), st.st_mode & 0777);
    EXPECT_EQ(getuid(), st.st_uid);
    EXPECT_EQ(getgid(), st.st_gid);
    ASSERT_EQ(0, system(("rm -rf " + dir).c_str()));
}

TEST_F(TraceUtilUtest, TestTraceOpenWithOwnerSuccessAndFailed)
{
    // Unique path, removed up front: a leftover file from an earlier run or
    // an aborted case would silently route the failure injections into the
    // existing-file best-effort branch instead of the strict new-file branch.
    const std::string file = "/tmp/trace-open-owner-" + std::to_string(getpid());
    ASSERT_EQ(0, system(("rm -f " + file).c_str()));

    int32_t fd = TraceOpenWithOwner(file.c_str(), O_CREAT | O_WRONLY | O_APPEND, 0640, getuid(), getgid());
    ASSERT_GE(fd, 0);

    struct stat st = {};
    ASSERT_EQ(0, fstat(fd, &st));
    EXPECT_EQ(static_cast<mode_t>(0640), st.st_mode & 0777);
    EXPECT_EQ(getuid(), st.st_uid);
    EXPECT_EQ(getgid(), st.st_gid);
    ASSERT_EQ(0, close(fd));

    MOCKER(fchmod).stubs().will(returnValue(-1));
    fd = TraceOpenWithOwner(file.c_str(), O_WRONLY | O_APPEND, 0640, getuid(), getgid());
    EXPECT_GE(fd, 0);
    close(fd);
    GlobalMockObject::verify();

    MOCKER(fchown).stubs().will(returnValue(-1));
    fd = TraceOpenWithOwner(file.c_str(), O_WRONLY | O_APPEND, 0640, getuid(), getgid());
    EXPECT_GE(fd, 0);
    close(fd);
    GlobalMockObject::verify();

    ASSERT_EQ(0, system(("rm -f " + file).c_str()));
}

static int TraceFchmodFailWithErrno(int32_t fd, uint32_t mode)
{
    (void)fd;
    (void)mode;
    errno = EACCES;
    return -1;
}

static int TraceFchownFailWithErrno(int32_t fd, uint32_t uid, uint32_t gid)
{
    (void)fd;
    (void)uid;
    (void)gid;
    errno = EPERM;
    return -1;
}

TEST_F(TraceUtilUtest, TestTraceOpenWithOwnerNewFileRollbackOnFchmodFailed)
{
    // Strict new-file branch: fchmod failure on a fresh file must close and
    // unlink it, return -1, and preserve errno (the cleanup close/unlink must
    // not overwrite the real failure reason), so a later retry starts clean.
    const std::string file = "/tmp/trace-open-owner-fchmod-" + std::to_string(getpid());
    ASSERT_EQ(0, system(("rm -f " + file).c_str()));

    MOCKER(fchmod).stubs().will(invoke(TraceFchmodFailWithErrno));
    int32_t fd = TraceOpenWithOwner(file.c_str(), O_CREAT | O_WRONLY | O_APPEND, 0640, getuid(), getgid());
    EXPECT_EQ(-1, fd);
    EXPECT_EQ(EACCES, errno) << "errno of the failed fchmod must survive the close/unlink cleanup";
    GlobalMockObject::verify();
    EXPECT_NE(0, access(file.c_str(), F_OK)) << "failed create must roll back the new file";
}

TEST_F(TraceUtilUtest, TestTraceOpenWithOwnerNewFileRollbackOnFchownFailed)
{
    // Same rollback and errno-preservation requirement for the fchown failure.
    const std::string file = "/tmp/trace-open-owner-fchown-" + std::to_string(getpid());
    ASSERT_EQ(0, system(("rm -f " + file).c_str()));

    MOCKER(fchown).stubs().will(invoke(TraceFchownFailWithErrno));
    int32_t fd = TraceOpenWithOwner(file.c_str(), O_CREAT | O_WRONLY | O_APPEND, 0640, getuid(), getgid());
    EXPECT_EQ(-1, fd);
    EXPECT_EQ(EPERM, errno) << "errno of the failed fchown must survive the close/unlink cleanup";
    GlobalMockObject::verify();
    EXPECT_NE(0, access(file.c_str(), F_OK)) << "failed create must roll back the new file";
}
