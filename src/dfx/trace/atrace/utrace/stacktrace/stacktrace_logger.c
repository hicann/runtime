/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "stacktrace_logger.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "trace_system_api.h"
#include "scd_util.h"

#define STACKTRACE_LOG_TITLE_SIZE 32U
#define STACKTRACE_LOG_MAX_NUM 200
#define STACKTRACE_LOG_SIZE 128U

#define AO_F_ADD(ptr, value) ((__typeof__(*(ptr)))__sync_fetch_and_add((ptr), (value)))

typedef struct {
    char title[STACKTRACE_LOG_TITLE_SIZE];
    char path[SCD_MAX_FULLPATH_LEN + 1U];
    uint32_t uid; // owner uid for logcat output, set together with path
    uint32_t gid; // owner gid for logcat output, set together with path
    volatile int32_t logIndex;
    char logContent[STACKTRACE_LOG_MAX_NUM][STACKTRACE_LOG_SIZE];
} StacktraceLogMgr;

STATIC StacktraceLogMgr* g_stackLogMgr = NULL;

void StacktraceLogSetPathSuffix(const char* path, const char* name, const char* suffix, uint32_t uid, uint32_t gid)
{
    if (g_stackLogMgr == NULL) {
        return;
    }
    if ((strstr(path, "../") != NULL) || (strstr(name, "../") != NULL)) {
        LOGE("file path [%s] or file name [%s] is not allowed", path, name);
        return;
    }
    int32_t ret =
        snprintf_s(g_stackLogMgr->path, SCD_MAX_FULLPATH_LEN + 1U, SCD_MAX_FULLPATH_LEN, "%s/%s%s", path, name, suffix);
    if (ret == -1) {
        LOGE("snprintf_s file path failed");
        return;
    }
    g_stackLogMgr->uid = uid;
    g_stackLogMgr->gid = gid;
}

void StacktraceLogSetPath(const char* path, const char* name, uint32_t uid, uint32_t gid)
{
    StacktraceLogSetPathSuffix(path, name, ".txt", uid, gid);
}

void StacktraceLogInner(const char* format, ...)
{
    if (g_stackLogMgr == NULL) {
        return;
    }
    if (g_stackLogMgr->logIndex >= STACKTRACE_LOG_MAX_NUM) {
        return;
    }
    int32_t writeIdx = AO_F_ADD(&g_stackLogMgr->logIndex, 1);
    if (writeIdx >= STACKTRACE_LOG_MAX_NUM) {
        return;
    }

    va_list args;
    va_start(args, format);
    (void)vsnprintf_s(g_stackLogMgr->logContent[writeIdx], STACKTRACE_LOG_SIZE, STACKTRACE_LOG_SIZE, format, args);
    va_end(args);
}

// Async-signal-safe write loop for the crash signal path: plain write/close
// only, no SCD_DLOG_ERR logging (vsnprintf/printf are not reentrant and can
// deadlock inside a signal handler). Dumper child process keeps the logging
// ScdUtilWrite* helpers via silent=false.
STATIC size_t StacktraceWriteSilent(int32_t fd, const void* data, size_t len)
{
    const char* buf = (const char*)data;
    size_t done = 0;
    while (done < len) {
        ssize_t ret = write(fd, buf + done, len - done);
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            return done;
        }
        done += (size_t)ret;
    }
    return done;
}

void StackcoreLogSaveWithFlagSilent(uint32_t flag)
{
    if (g_stackLogMgr == NULL) {
        return;
    }

    int32_t fd = TraceOpenWithOwnerSilent(g_stackLogMgr->path, flag, 0640, g_stackLogMgr->uid, g_stackLogMgr->gid);
    if (fd < 0) {
        // Signal path: return silently (LOGE is printf-based and not reentrant).
        return;
    }

    (void)StacktraceWriteSilent(fd, g_stackLogMgr->title, strlen(g_stackLogMgr->title));
    // Same trailing newline as the dumper-side ScdUtilWriteTitle, so the
    // first STACKTRACE_LOG_RUN line never glues onto the title line.
    (void)StacktraceWriteSilent(fd, "\n", 1U);
    int32_t logNum = g_stackLogMgr->logIndex;
    if (logNum > STACKTRACE_LOG_MAX_NUM) {
        logNum = STACKTRACE_LOG_MAX_NUM;
    }
    for (int32_t i = 0; i < logNum; i++) {
        (void)StacktraceWriteSilent(fd, g_stackLogMgr->logContent[i], strlen(g_stackLogMgr->logContent[i]));
    }
    (void)StacktraceWriteSilent(fd, "\n", 1U);
    TraceClose(&fd);
}

void StackcoreLogSaveWithFlag(uint32_t flag)
{
    if (g_stackLogMgr == NULL) {
        return;
    }

    // Dumper child process (ScdReleaseLogCat): normal process context, keep
    // the silent open (no convergence warnings on failure) plus logging write
    // helpers for diagnosability.
    int32_t fd = TraceOpenWithOwnerSilent(g_stackLogMgr->path, flag, 0640, g_stackLogMgr->uid, g_stackLogMgr->gid);
    if (fd < 0) {
        LOGE("open log file \"%s\" failed, fd=%d.", g_stackLogMgr->path, fd);
        return;
    }

    ScdUtilWriteTitle(fd, g_stackLogMgr->title);
    int32_t logNum = g_stackLogMgr->logIndex;
    if (logNum > STACKTRACE_LOG_MAX_NUM) {
        logNum = STACKTRACE_LOG_MAX_NUM;
    }
    for (int32_t i = 0; i < logNum; i++) {
        (void)ScdUtilWrite(fd, g_stackLogMgr->logContent[i], strlen(g_stackLogMgr->logContent[i]));
    }
    ScdUtilWriteNewLine(fd);
    TraceClose(&fd);
}

void StackcoreLogSave(void)
{
    StackcoreLogSaveWithFlagSilent((uint32_t)O_CREAT | (uint32_t)O_RDWR | (uint32_t)O_APPEND);
}

TraStatus StacktraceLogInit(const char* title)
{
    g_stackLogMgr = AdiagMalloc(sizeof(StacktraceLogMgr));
    if (g_stackLogMgr == NULL) {
        LOGE("malloc for stacktrace log failed, strerr=%s.", strerror(AdiagGetErrorCode()));
        return TRACE_FAILURE;
    }
    // Default to the process owner until StacktraceLogSetPath provides the
    // resolved uid/gid together with the output path.
    g_stackLogMgr->uid = getuid();
    g_stackLogMgr->gid = getgid();
    errno_t err = strcpy_s(g_stackLogMgr->title, STACKTRACE_LOG_TITLE_SIZE, title);
    STACK_CHK_EXPR_ACTION(
        err != EOK, return TRACE_FAILURE, "strcpy_s failed, result=%d, strerr=%s.", (int32_t)err,
        strerror(AdiagGetErrorCode()));
    return TRACE_SUCCESS;
}

void StackcoreLogExit(void)
{
    if (g_stackLogMgr != NULL) {
        ADIAG_SAFE_FREE(g_stackLogMgr);
    }
}
