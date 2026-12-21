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

#include "adiag_utils.h"
#include "trace_system_api.h"

#include "atrace_stackcore_api.h"
#include "scd_layout.h"
#include "scd_process.h"
#include "scd_threads.h"
#include "scd_thread.h"
#include "scd_frames.h"
#include "scd_frame.h"
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <fcntl.h>

extern "C" {
TraStatus ScdProcessInit(ScdProcess** process, ScdProcessArgs* args);
TraStatus ScdProcessRecordInfo(int32_t fd, const ScdProcess* pro);
TraStatus ScdProcessRecordProcInfo(int32_t fd, pid_t pid, const char* name);
}

static std::string BuildNestedPathForAbsLength(const std::string& basePath, size_t targetAbsLen)
{
    std::string path = basePath + "/scd_long_path_ut";
    if (targetAbsLen < path.size()) {
        return "";
    }
    const std::string segment = "/segment_for_stacktrace";
    while (path.size() + segment.size() <= targetAbsLen) {
        path += segment;
    }
    if (path.size() < targetAbsLen) {
        path += "/";
        path += std::string(targetAbsLen - path.size(), 'x');
    }
    return path;
}

TEST(ScdProcessPathHelperTest, BuildNestedPathRejectsLongBasePath)
{
    const std::string basePath = "/tmp";
    const size_t tooShortForInitialDir = basePath.size() + strlen("/scd_long_path_ut") - 1U;
    EXPECT_TRUE(BuildNestedPathForAbsLength(basePath, tooShortForInitialDir).empty());
}

class ScdProcessUtest : public testing::Test {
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

TEST_F(ScdProcessUtest, TestScdProcessInit)
{
    ScdProcessArgs arg = {0};
    TraStatus ret = TRACE_FAILURE;

    // malloc failed
    MOCKER(AdiagMalloc).stubs().will(returnValue((void*)NULL));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // memcpy_s failed
    MOCKER(memcpy_s).stubs().will(returnValue(-1));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // maps init failed
    MOCKER(ScdMapsInit).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // threads init failed
    MOCKER(ScdThreadsInit).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();
}

TEST_F(ScdProcessUtest, TestScdProcessLoad)
{
    ScdProcessArgs arg = {0};
    TraStatus ret = TRACE_FAILURE;

    // load maps failed
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // load process info failed
    MOCKER(ScdThreadsLoadInfo).stubs().will(returnValue(TRACE_FAILURE));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // load frames failed
    MOCKER(ScdThreadsLoadFrames).stubs().will(returnValue(TRACE_FAILURE));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();
}

TEST_F(ScdProcessUtest, TestScdProcessDump)
{
    ScdProcessArgs arg = {0};
    TraStatus ret = TRACE_FAILURE;

    // load threads failed
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // load process failed
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();
}

TEST_F(ScdProcessUtest, TestScdProcessParseCore)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    EXPECT_NE((ScdProcess*)0, tmpProcess);
    tmpProcess->shdrUsed = true;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    char binPath[256] = {LLT_TEST_DIR "/stackcore_tracer_11_49324_python3.8_20241107094559638058.bin"};
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    EXPECT_GE(fd, 0);
    close(fd);
    uint32_t len = strlen(binPath);
    TraStatus ret = TRACE_FAILURE;

    ret = ScdProcessParseCore(binPath, TRACE_MAX_PATH);
    EXPECT_EQ(TRACE_FAILURE, ret);

    ret = ScdProcessParseCore(binPath, 0);
    EXPECT_EQ(TRACE_FAILURE, ret);

    MOCKER(access).stubs().will(returnValue(-1));
    ret = ScdProcessParseCore(binPath, len);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    MOCKER(access).stubs().will(returnValue(0));
    ret = ScdProcessParseCore(LLT_TEST_DIR "/stackcore_tracer_11_49324_python3.8_20241107094559638058.txt", len);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // realpath failed
    MOCKER(TraceRealPath).stubs().will(returnValue(-1));
    ret = ScdProcessParseCore(binPath, len);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // read core file failed
    MOCKER(ScdLayoutRead).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdProcessParseCore(binPath, len);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // record to txt failed
    MOCKER(access).stubs().will(returnValue(0)).then(returnValue(-1));
    MOCKER(ScdSectionRecord).stubs().will(returnValue(TRACE_FAILURE));
    ret = ScdProcessParseCore(binPath, len);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // remove txt file failed
    MOCKER(remove).stubs().will(returnValue(-1));
    ret = ScdProcessParseCore(binPath, len);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();

    free(tmpProcess);
}

TEST_F(ScdProcessUtest, TestAtraceStackcoreParse)
{
    const char binPath[] = LLT_TEST_DIR "/stackcore_not_exist.bin";
    TraStatus ret = AtraceStackcoreParse(binPath, strlen(binPath));
    EXPECT_EQ(TRACE_FAILURE, ret);
}

TEST_F(ScdProcessUtest, TestScdProcessRecordTxt)
{
    ScdProcessArgs arg = {0};
    arg.pid = getpid();
    arg.crashTid = gettid();
    arg.handleType = SCD_DUMP_THREADS_TXT;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    strncpy_s(arg.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(arg.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    TraStatus ret = TRACE_FAILURE;

    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();
}

TEST_F(ScdProcessUtest, TestScdProcessDump_NonZeroUidGidCreatesOwnedFile)
{
    // Non-zero uid/gid makes ScdProcessCreateFile take the TraceOpenWithOwner
    // branch. Pick a value chown() accepts on any runner: the process itself
    // for non-root, or an arbitrary value as root.
    const uint32_t ownedUid = (getuid() != 0) ? (uint32_t)getuid() : 1000U;
    const uint32_t ownedGid = (getegid() != 0) ? (uint32_t)getegid() : 1000U;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    const std::string txtPath = std::string(LLT_TEST_DIR) + "/" + fileName + ".txt";
    struct stat st = {};
    TraStatus ret = TRACE_FAILURE;

    ScdProcessArgs arg = {0};
    arg.pid = getpid();
    arg.crashTid = gettid();
    arg.handleType = SCD_DUMP_THREADS_TXT;
    arg.uid = ownedUid;
    arg.gid = ownedGid;
    strncpy_s(arg.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(arg.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();

    // The dumped txt file is owned by the requested uid/gid and its mode is
    // set explicitly by fchmod, independent of the runner's umask.
    ASSERT_EQ(0, stat(txtPath.c_str(), &st));
    EXPECT_EQ(ownedUid, static_cast<uint32_t>(st.st_uid));
    EXPECT_EQ(ownedGid, static_cast<uint32_t>(st.st_gid));
    EXPECT_EQ(static_cast<mode_t>(0640), st.st_mode & 0777);

    // Contrast: zero uid/gid keeps the legacy open() path, so the dumped file
    // keeps the process default owner.
    ASSERT_EQ(0, remove(txtPath.c_str()));
    ScdProcessArgs legacyArg = {0};
    legacyArg.pid = getpid();
    legacyArg.crashTid = gettid();
    legacyArg.handleType = SCD_DUMP_THREADS_TXT;
    strncpy_s(legacyArg.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(legacyArg.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&legacyArg);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();

    ASSERT_EQ(0, stat(txtPath.c_str(), &st));
    EXPECT_EQ(static_cast<uint32_t>(getuid()), static_cast<uint32_t>(st.st_uid));
    EXPECT_EQ(static_cast<uint32_t>(getegid()), static_cast<uint32_t>(st.st_gid));
}

TEST_F(ScdProcessUtest, TestScdProcessRecordProcInfo)
{
    int32_t fd = 1;
    int32_t pid = getpid();
    TraStatus ret = TRACE_FAILURE;

    ret = ScdProcessRecordProcInfo(fd, pid, "test");
    EXPECT_EQ(TRACE_SUCCESS, ret);
}

TEST_F(ScdProcessUtest, TestScdProcessCreateFile_Failed)
{
    ScdProcessArgs arg = {0};
    arg.pid = getpid();
    arg.crashTid = gettid();
    arg.handleType = SCD_DUMP_THREADS_TXT;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    strncpy_s(arg.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(arg.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    TraStatus ret = TRACE_FAILURE;

    // access failed
    MOCKER(access).stubs().will(returnValue(-1));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // snprintf failed
    MOCKER(vsnprintf_s).stubs().will(returnValue(-1));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // open failed
    auto mocker = reinterpret_cast<int (*)(char*, int)>(open);
    MOCKER(mocker).stubs().will(returnValue(-1));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // realpath failed
    MOCKER(TraceRealPath).stubs().will(returnValue(1));
    MOCKER(AdiagGetErrorCode).stubs().will(returnValue(0));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();
}

TEST_F(ScdProcessUtest, TestScdProcessDump_LongFilePathCreatesTxt)
{
    const size_t longPathLen = 360U;
    std::string longPath = BuildNestedPathForAbsLength(LLT_TEST_DIR, longPathLen);
    ASSERT_FALSE(longPath.empty());
    std::string mkdirCmd = "mkdir -p " + longPath;
    ASSERT_EQ(0, system(mkdirCmd.c_str()));

    ScdProcessArgs arg = {0};
    arg.pid = getpid();
    arg.crashTid = gettid();
    arg.handleType = SCD_DUMP_THREADS_TXT;
    const char fileName[] = "stackcore_tracer_long_path";
    ASSERT_EQ(EOK, strncpy_s(arg.filePath, SCD_MAX_FILEPATH_LEN + 1U, longPath.c_str(), longPath.size()));
    ASSERT_EQ(EOK, strncpy_s(arg.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName)));

    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsRecord).stubs().will(returnValue(TRACE_SUCCESS));
    EXPECT_EQ(TRACE_SUCCESS, ScdProcessDump(&arg));
    GlobalMockObject::verify();

    std::string txtPath = longPath + "/" + fileName + ".txt";
    EXPECT_EQ(0, access(txtPath.c_str(), F_OK));
}

TEST_F(ScdProcessUtest, TestScdProcessRecordInfo_Failed)
{
    ScdProcess pro = {0};
    TraStatus ret = TRACE_FAILURE;
    int32_t fd = open("/dev/null", O_RDWR);
    EXPECT_GE(fd, 0);

    MOCKER(popen).stubs().will(returnValue((FILE*)NULL));
    ret = ScdProcessRecordInfo(fd, &pro);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();

    MOCKER(vsnprintf_s).stubs().will(returnValue(-1));
    ret = ScdProcessRecordInfo(fd, &pro);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();

    MOCKER(ScdUtilWrite).stubs().will(returnValue((size_t)0));
    ret = ScdProcessRecordInfo(fd, &pro);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();

    // release
    close(fd);
}

TEST_F(ScdProcessUtest, TestScdProcessRecordInfo_snprintf_Failed)
{
    ScdProcess pro = {0};
    TraStatus ret = TRACE_FAILURE;
    int32_t fd = open("/dev/null", O_RDWR);
    EXPECT_GE(fd, 0);

    int32_t callNum = 10;
    for (int32_t i = 0; i < callNum; i++) {
        MOCKER(vsnprintf_s).stubs().will(repeat(0, i)).then(returnValue(-1));
        ret = ScdProcessRecordInfo(fd, &pro);
        EXPECT_EQ(TRACE_SUCCESS, ret);
        GlobalMockObject::verify();
    }

    // release
    close(fd);
}

TEST_F(ScdProcessUtest, TestScdProcessRecordStack_Failed)
{
    ScdProcessArgs arg = {0};
    arg.pid = getpid();
    arg.crashTid = gettid();
    arg.handleType = SCD_DUMP_THREADS_TXT;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    strncpy_s(arg.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(arg.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    TraStatus ret = TRACE_FAILURE;

    MOCKER(ScdThreadsRecord).stubs().will(returnValue(TRACE_FAILURE));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();
}

TEST_F(ScdProcessUtest, TestScdProcessRecordCore)
{
    ScdProcessArgs arg = {0};
    arg.pid = getpid();
    arg.crashTid = gettid();
    arg.handleType = SCD_DUMP_THREADS_BIN;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    strncpy_s(arg.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(arg.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    TraStatus ret = TRACE_FAILURE;

    // create bin file failed
    MOCKER(access).stubs().will(returnValue(-1));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    // write bin file failed
    MOCKER(ScdLayoutWrite).stubs().will(returnValue(TRACE_FAILURE));
    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    MOCKER(ScdMapsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(ScdThreadsLoad).stubs().will(returnValue(TRACE_SUCCESS));
    ret = ScdProcessDump(&arg);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    GlobalMockObject::verify();
}

TraStatus ScdFramesLoad_stub(ScdFrames* frames, ScdMaps* maps, ScdRegs* regs)
{
    (void)regs;
    (void)maps;
    // 1. create new frame
    ScdMap map = {.nameLength = strlen("libtest.so"), .name = "libtest.so"};
    uintptr_t pc = 0;
    uintptr_t sp = 1;
    uintptr_t fp = 2;
    ScdFrame* frame = ScdFrameCreate(&map, pc, sp, fp);
    EXPECT_NE((ScdFrame*)NULL, frame);
    frame->num = frames->framesNum;
    frame->tid = frames->tid;

    TraStatus ret = AdiagListInsert(&frames->frameList, frame);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    return TRACE_SUCCESS;
}

static int32_t g_errIdx = 0;
static bool g_errFlag = false;
size_t ScdUtilWrite_stub(int32_t fd, const void* data, size_t len)
{
    g_errFlag = false;
    static int32_t count = 0;
    if (count == g_errIdx) {
        count = 0;
        g_errFlag = true;
        return (size_t)-1;
    }
    count++;
    return len;
}

TEST_F(ScdProcessUtest, TestScdSectionStackRecord)
{
    int32_t pid = getpid();
    int32_t crashTid = gettid();
    ucontext_t uc = {0};
    TraStatus ret = TRACE_FAILURE;
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    EXPECT_NE((ScdProcess*)0, tmpProcess);
    tmpProcess->shdrUsed = true;
    tmpProcess->args.pid = pid;
    tmpProcess->args.crashTid = crashTid;
    char fileName[256] = {"stackcore_tracer_11_49324_python3.8_20241107094559638058"};
    strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    ret = ScdThreadsInit(&tmpProcess->thds, pid, crashTid, &uc);
    EXPECT_EQ(TRACE_SUCCESS, ret);

    ret = ScdThreadsLoad(&tmpProcess->thds);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    MOCKER(ScdFramesLoad).stubs().will(invoke(ScdFramesLoad_stub));
    ScdMaps maps = {0};
    ret = ScdThreadsLoadFrames(&tmpProcess->thds, &maps);
    EXPECT_EQ(TRACE_SUCCESS, ret);

    char binPath[256] = {LLT_TEST_DIR "/stackcore_tracer_11_49324_python3.8_20241107094559638058.bin"};
    int32_t fd = open(binPath, O_RDWR | O_CREAT, 0640);
    EXPECT_GE(fd, 0);
    // write bin success
    ret = ScdLayoutWrite(fd, tmpProcess);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    close(fd);

    // read bin success
    ScdProcess* readPoint = NULL;
    ret = ScdLayoutRead(&readPoint, binPath);
    EXPECT_EQ(TRACE_SUCCESS, ret);
    EXPECT_NE((ScdProcess*)NULL, readPoint);

    char txtPath[256] = {LLT_TEST_DIR "/stackcore_tracer_11_49324_python3.8_20241107094559638058.txt"};
    fd = open(txtPath, O_RDWR | O_CREAT, 0640);
    EXPECT_GE(fd, 0);

    // write txt success
    ret = ScdSectionRecord(fd, readPoint, SCD_SECTION_STACK);
    EXPECT_EQ(TRACE_SUCCESS, ret);

    // write txt failed
    MOCKER(vsnprintf_s).stubs().will(returnValue(-1));
    ret = ScdSectionRecord(fd, readPoint, SCD_SECTION_STACK);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    MOCKER(vsnprintf_s).stubs().will(returnValue(0)).then(returnValue(-1));
    ret = ScdSectionRecord(fd, readPoint, SCD_SECTION_STACK);
    EXPECT_EQ(TRACE_FAILURE, ret);
    GlobalMockObject::verify();

    int32_t testNum = 10;
    for (int32_t i = 0; i < testNum; i++) {
        g_errIdx = i;
        MOCKER(ScdUtilWrite).stubs().will(invoke(ScdUtilWrite_stub));
        MOCKER(ScdUtilWriteNewLine).stubs();
        ret = ScdSectionRecord(fd, readPoint, SCD_SECTION_STACK);
        if (g_errFlag) {
            EXPECT_EQ(TRACE_FAILURE, ret);
        } else {
            EXPECT_EQ(TRACE_SUCCESS, ret);
        }
        GlobalMockObject::verify();
    }

    // release resource
    free(readPoint);
    ScdThreadsUninit(&tmpProcess->thds);
    free(tmpProcess);
}

// 缺陷用例：ScdLayoutRead 未校验 fileSize>=sizeof(ScdProcess)，任意 16 字节 .bin 强转 ScdProcess* 后深偏移读全部越界
TEST_F(ScdProcessUtest, TestScdProcessParseCoreShortFileRejected)
{
    const char binPath[] = LLT_TEST_DIR "/stackcore_short.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    const char data[16] = "0123456789abcde";
    EXPECT_EQ(16, ScdUtilWrite(fd, data, sizeof(data)));
    close(fd);

    // 修复后：文件小于 ScdProcess 结构体，解析必须失败而不是越界读堆
    TraStatus ret = ScdProcessParseCore(binPath, strlen(binPath));
    EXPECT_EQ(TRACE_FAILURE, ret);
    (void)remove(binPath);
}

// 缺陷用例：.bin 内 shdr 字段（offset/num/entSize/totalSize）来自不可信文件，
// 必须先做范围校验再用于指针运算，恶意段应被跳过而不是越界读
TEST_F(ScdProcessUtest, TestScdProcessParseCoreMaliciousShdrSanitized)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    EXPECT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_1_1_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    // 恶意 section：offset 超出文件、num 超大，修复前 ScdSectionStackRecord 会做 pro+0x100000 越界读
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_STACK, strlen(SCD_SECTION_STACK));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_LIST;
    tmpProcess->shdr[0].offset = 0x100000; // 远超 sizeof(ScdProcess)
    tmpProcess->shdr[0].num = 0x1000;
    tmpProcess->shdr[0].entSize = (uint32_t)sizeof(ScdFrame);
    tmpProcess->shdr[0].totalSize = tmpProcess->shdr[0].num * tmpProcess->shdr[0].entSize;
    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_1_1_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    // 修复后：恶意 shdr 被判非法跳过，解析优雅完成；修复前此处越界读可能 SIGSEGV
    TraStatus ret = ScdProcessParseCore(binPath, strlen(binPath));
    EXPECT_EQ(TRACE_SUCCESS, ret);
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 正常路径：范围内合法 section（文件包含 header 区外的有效数据）应被正常渲染
TEST_F(ScdProcessUtest, TestScdProcessParseCoreValidSectionRecorded)
{
    const size_t extraBytes = 8U;
    const size_t fileSize = sizeof(ScdProcess) + extraBytes;
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(fileSize);
    EXPECT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, fileSize, 0, fileSize);
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_2_2_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_FD;
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 1;
    tmpProcess->shdr[0].entSize = (uint32_t)extraBytes;
    tmpProcess->shdr[0].totalSize = (uint32_t)extraBytes;
    const char payload[8] = "mapdata";
    (void)memcpy_s((char*)tmpProcess + sizeof(ScdProcess), extraBytes, payload, extraBytes);
    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_2_2_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(fileSize, ScdUtilWrite(fd, tmpProcess, fileSize));
    close(fd);

    TraStatus ret = ScdProcessParseCore(binPath, strlen(binPath));
    EXPECT_EQ(TRACE_SUCCESS, ret);

    // 仅校验返回值不足以覆盖"合法段被误判丢弃"（ScdProcessRecordTxt 恒返回 SUCCESS），
    // 回读渲染结果确认段内容确实被写出
    char txtPath[256] = LLT_TEST_DIR "/stackcore_tracer_2_2_ut_2026.txt";
    int32_t txtFd = open(txtPath, O_RDONLY);
    EXPECT_GE(txtFd, 0);
    char txtBuf[4096] = {0};
    ssize_t readLen = read(txtFd, txtBuf, sizeof(txtBuf) - 1U);
    close(txtFd);
    EXPECT_GT(readLen, 0);
    EXPECT_NE((char*)NULL, strstr(txtBuf, "mapdata"));
    (void)remove(binPath);
    (void)remove(txtPath);
    AdiagFree(tmpProcess);
}

// 评审意见(P2)复现用例：段名为 "[stack]" 但 type=FD、entSize=1 的恶意段可绕过校验，
// ScdSectionStackRecord 会按 ScdFrame 解析 1 字节数据造成越界读；修复后该段必须被跳过
TEST_F(ScdProcessUtest, TestScdProcessParseCoreStackNamedFdSectionSanitized)
{
    const size_t extraBytes = 8U;
    const size_t fileSize = sizeof(ScdProcess) + extraBytes;
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(fileSize);
    EXPECT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, fileSize, 0, fileSize);
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_3_3_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    // name="[stack]" 但 type=FD 且 entSize=1：修复前通过校验后按 ScdFrame 越界读
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_STACK, strlen(SCD_SECTION_STACK));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_FD;
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 1;
    tmpProcess->shdr[0].entSize = 1; // 远小于 sizeof(ScdFrame)
    tmpProcess->shdr[0].totalSize = 1;
    const char payload[9] = "stackdat";
    (void)memcpy_s((char*)tmpProcess + sizeof(ScdProcess), extraBytes, payload, extraBytes);
    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_3_3_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(fileSize, ScdUtilWrite(fd, tmpProcess, fileSize));
    close(fd);

    // 修复后：该段被判非法跳过，解析不崩溃且优雅完成
    TraStatus ret = ScdProcessParseCore(binPath, strlen(binPath));
    EXPECT_EQ(TRACE_SUCCESS, ret);
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

/*
 * ScdSectionCheckValid 各失败分支的覆盖用例：
 * 构造含非法 shdr 字段的 .bin（文件大小合法），ScdLayoutSanitize 必须将非法段置 use=false 跳过，
 * 解析整体仍优雅完成（TRACE_SUCCESS），而不是按恶意字段做指针运算。
 */
// 分支：offset < sizeof(ScdProcess)
TEST_F(ScdProcessUtest, TestScdProcessParseCoreSectionOffsetBelowHeaderRejected)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_4_1_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_FD;
    tmpProcess->shdr[0].offset = 0; // < sizeof(ScdProcess)
    tmpProcess->shdr[0].num = 1;
    tmpProcess->shdr[0].entSize = 8;
    tmpProcess->shdr[0].totalSize = 8;

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_1_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 分支：entSize == 0
TEST_F(ScdProcessUtest, TestScdProcessParseCoreSectionEntSizeZeroRejected)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_4_2_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_FD;
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 1;
    tmpProcess->shdr[0].entSize = 0; // 零步长
    tmpProcess->shdr[0].totalSize = 0;

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_2_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 分支：num * entSize != totalSize
TEST_F(ScdProcessUtest, TestScdProcessParseCoreSectionSizeInconsistentRejected)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_4_3_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_FD;
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 2;
    tmpProcess->shdr[0].entSize = 8;
    tmpProcess->shdr[0].totalSize = 8; // 2 * 8 != 8

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_3_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 分支：LIST 段 entSize != sizeof(ScdFrame)
TEST_F(ScdProcessUtest, TestScdProcessParseCoreListEntSizeMismatchRejected)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_4_4_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_LIST;
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 1;
    tmpProcess->shdr[0].entSize = 8; // != sizeof(ScdFrame)
    tmpProcess->shdr[0].totalSize = 8;

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_4_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 分支：FD 段 num != 1
TEST_F(ScdProcessUtest, TestScdProcessParseCoreFdNumNotOneRejected)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_4_5_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_FD;
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 2; // FD 段恒为单条目
    tmpProcess->shdr[0].entSize = 8;
    tmpProcess->shdr[0].totalSize = 16;

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_5_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 分支：type 既非 LIST 也非 FD
TEST_F(ScdProcessUtest, TestScdProcessParseCoreSectionTypeInvalidRejected)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_4_6_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = (ScdShdrType)99; // 未支持的段类型
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 1;
    tmpProcess->shdr[0].entSize = 8;
    tmpProcess->shdr[0].totalSize = 8;

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_6_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 分支：totalSize 超出文件内 offset 之后的剩余空间
TEST_F(ScdProcessUtest, TestScdProcessParseCoreSectionSizeOutOfFileRejected)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    tmpProcess->shdrUsed = true;
    const char fileName[32] = "stackcore_tracer_4_7_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));
    tmpProcess->shdr[0].use = true;
    (void)strncpy_s(tmpProcess->shdr[0].name, SCD_SECTION_NAME_LEN, SCD_SECTION_MAPS, strlen(SCD_SECTION_MAPS));
    tmpProcess->shdr[0].type = SCD_SHDR_TYPE_FD;
    // 文件仅含 ScdProcess 本体：offset == fileSize，totalSize 无处安放
    tmpProcess->shdr[0].offset = (uint32_t)sizeof(ScdProcess);
    tmpProcess->shdr[0].num = 1;
    tmpProcess->shdr[0].entSize = 8;
    tmpProcess->shdr[0].totalSize = 8;

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_7_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}

// 分支：shdrUsed 为假时复位 thds/maps 链表，防止渲染遍历文件内野指针链表
TEST_F(ScdProcessUtest, TestScdProcessParseCoreNoShdrUsedResetsLists)
{
    ScdProcess* tmpProcess = (ScdProcess*)AdiagMalloc(sizeof(ScdProcess));
    ASSERT_NE((ScdProcess*)0, tmpProcess);
    (void)memset_s(tmpProcess, sizeof(ScdProcess), 0, sizeof(ScdProcess));
    // 不设置 shdrUsed / shdr[].use：sanitize 结束时必须复位链表
    const char fileName[32] = "stackcore_tracer_4_8_ut_2026";
    (void)strncpy_s(tmpProcess->args.filePath, SCD_MAX_FILEPATH_LEN + 1U, LLT_TEST_DIR, strlen(LLT_TEST_DIR));
    (void)strncpy_s(tmpProcess->args.fileName, SCD_MAX_FILENAME_LEN + 1U, fileName, strlen(fileName));

    char binPath[256] = LLT_TEST_DIR "/stackcore_tracer_4_8_ut_2026.bin";
    int32_t fd = open(binPath, O_CREAT | O_RDWR | O_TRUNC, 0640);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(sizeof(ScdProcess), ScdUtilWrite(fd, tmpProcess, sizeof(ScdProcess)));
    close(fd);

    EXPECT_EQ(TRACE_SUCCESS, ScdProcessParseCore(binPath, strlen(binPath)));
    (void)remove(binPath);
    AdiagFree(tmpProcess);
}
