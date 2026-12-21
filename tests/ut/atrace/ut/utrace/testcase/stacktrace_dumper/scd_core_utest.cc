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

#include "scd_core.h"
#include "scd_process.h"
#include "stacktrace_err_code.h"
#include "stacktrace_logger.h"
#include <string>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
int32_t ScdCoreMain(int32_t argc, const char** argv);
TraStatus ScdInitLogCat(const ScdProcessArgs* args);
void ScdReleaseLogCat(const ScdProcessArgs* args);
}

class ScdCoreUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        system("rm -rf " LLT_TEST_DIR "/*");
        system("mkdir -p " LLT_TEST_DIR);
    }

    virtual void TearDown()
    {
        system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] End test case");
        GlobalMockObject::verify();
        system("rm -rf " LLT_TEST_DIR);
    }

    static void SetUpTestCase() {}

    static void TearDownTestCase() {}
};

TEST_F(ScdCoreUtest, TestScdCoreMain)
{
    const char* argValue[] = {"./asc_dumper"};
    const char** argv = (const char**)&argValue;
    auto argc = sizeof(argv) / sizeof(argv[0]);
    TraStatus ret = TRACE_FAILURE;

    MOCKER(ScdUtilReadStdin).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdCoreMain(argc, argv);
    EXPECT_EQ(SCD_ERR_CODE_READ_STDIN, ret);
    GlobalMockObject::verify();

    MOCKER(ScdUtilReadStdin).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(access).stubs().will(returnValue(0));
    MOCKER(ScdProcessDump).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdCoreMain(argc, argv);
    EXPECT_EQ(SCD_ERR_CODE_SUCCESS, ret);
    GlobalMockObject::verify();

    MOCKER(ScdUtilReadStdin).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(access).stubs().will(returnValue(-1));
    ret = ScdCoreMain(argc, argv);
    EXPECT_EQ(SCD_ERR_CODE_WAIT_DIR, ret);
    GlobalMockObject::verify();

    MOCKER(ScdUtilReadStdin).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(access).stubs().will(returnValue(0));
    MOCKER(StacktraceLogInit).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdCoreMain(argc, argv);
    EXPECT_EQ(SCD_ERR_CODE_INIT_LOGCAT, ret);
    GlobalMockObject::verify();

    MOCKER(ScdUtilReadStdin).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(access).stubs().will(returnValue(0));
    MOCKER(ScdProcessDump).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdCoreMain(argc, argv);
    EXPECT_EQ(SCD_ERR_CODE_DUMP_INFO, ret);
    GlobalMockObject::verify();
}

TEST_F(ScdCoreUtest, TestScdCoreReleaseLogCatUsesArgsOwner)
{
    // The logcat output must keep the owner resolved by the crashing process
    // (passed via ScdProcessArgs) instead of the dumper process's own
    // getuid()/getgid(). This exercises the real release path: ScdInitLogCat
    // stores args->uid/gid together with the output path, and ScdReleaseLogCat
    // writes the logcat with that owner. Non-root runners use the process
    // itself so fchown succeeds; a root runner (uid/gid 0) uses 1000 so the
    // expected owner differs from getuid()/getgid() and a regression back to
    // the dumper process's own ids fails the assertions below.
    const uint32_t ownedUid = (getuid() != 0) ? (uint32_t)getuid() : 1000U;
    const uint32_t ownedGid = (getegid() != 0) ? (uint32_t)getegid() : 1000U;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    ScdProcessArgs args = {0};
    args.handleType = SCD_DUMP_THREADS_TXT;
    args.uid = ownedUid;
    args.gid = ownedGid;
    ASSERT_EQ(EOK, strncpy_s(args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR)));
    ASSERT_EQ(EOK, strncpy_s(args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName)));

    ASSERT_EQ(TRACE_SUCCESS, ScdInitLogCat(&args));

    ScdReleaseLogCat(&args);

    const std::string txtPath = std::string(LLT_TEST_DIR) + "/" + fileName + ".txt";
    struct stat st = {};
    ASSERT_EQ(0, stat(txtPath.c_str(), &st));
    EXPECT_EQ(ownedUid, static_cast<uint32_t>(st.st_uid));
    EXPECT_EQ(ownedGid, static_cast<uint32_t>(st.st_gid));
    EXPECT_EQ(static_cast<mode_t>(0640), st.st_mode & 0777);
}