/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "self_log_stub.h"
#include "log_print.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

// issue #2146（PR #8152 检视意见）：LogPrintSelf/LogPrintSys 可被事件线程与主线程并发调用，
// 计数器为原子量，避免裸自增在并发下丢计（slog UT 有 88 处精确计数断言）。
static atomic_uint g_errLogNum = 0;
static atomic_uint g_warnLogNum = 0;
static atomic_uint g_infoLogNum = 0;

// ---------------------------------------------------------------------------
// issue #2047 问题2：stdout 内存捕获模式（默认关闭）。
// plog 的 flush 线程与主线程会并发调用 LogPrintSys，缓冲追加与开关访问用互斥锁保护，
// 避免引入与原 printf（glibc 内部有锁）不同的交错风险。
// ---------------------------------------------------------------------------
#define LOG_CAPTURE_BUF_MAX (256U * 1024U)
static char g_logCaptureBuf[LOG_CAPTURE_BUF_MAX] = {0};
static size_t g_logCaptureLen = 0;
static int g_logCaptureEnabled = 0;
static int g_logCaptureOverflow = 0;
static pthread_mutex_t g_logCaptureMutex = PTHREAD_MUTEX_INITIALIZER;

static void AppendLogCaptureInner(const char* data, size_t len)
{
    if (g_logCaptureLen + len >= sizeof(g_logCaptureBuf)) {
        // 溢出不静默丢弃：置标志供 IsLogCaptureOverflow 查询，调用方据此判定断言是否完整
        // （flush 阶段产生的 "write to file failed"/"flush host log wrong" 恰位于缓冲尾部，
        // 静默丢尾会把这些断言误报为被测行为失败）。
        g_logCaptureOverflow = 1;
        return;
    }
    (void)memcpy(g_logCaptureBuf + g_logCaptureLen, data, len);
    g_logCaptureLen += len;
    g_logCaptureBuf[g_logCaptureLen] = '\0';
}

void AppendLogCapture(const char* data, size_t len)
{
    if ((data == NULL) || (len == 0U)) {
        return;
    }
    (void)pthread_mutex_lock(&g_logCaptureMutex);
    if (g_logCaptureEnabled) {
        AppendLogCaptureInner(data, len);
    }
    (void)pthread_mutex_unlock(&g_logCaptureMutex);
}

void EnableLogCapture(void)
{
    (void)pthread_mutex_lock(&g_logCaptureMutex);
    g_logCaptureLen = 0;
    g_logCaptureBuf[0] = '\0';
    g_logCaptureEnabled = 1;
    g_logCaptureOverflow = 0;
    (void)pthread_mutex_unlock(&g_logCaptureMutex);
}

void DisableLogCapture(void)
{
    (void)pthread_mutex_lock(&g_logCaptureMutex);
    g_logCaptureEnabled = 0;
    (void)pthread_mutex_unlock(&g_logCaptureMutex);
}

// 契约：返回内部可变缓冲首地址，调用方须先 DisableLogCapture 冻结缓冲（写入侧在锁内检查
// 使能标志，Disable 与读取之间的锁序保证之后无并发写），再读取内容。
const char* GetLogCaptureBuffer(void) { return g_logCaptureBuf; }

int IsLogCaptureOverflow(void)
{
    int overflow = 0;
    (void)pthread_mutex_lock(&g_logCaptureMutex);
    overflow = g_logCaptureOverflow;
    (void)pthread_mutex_unlock(&g_logCaptureMutex);
    return overflow;
}

static int IsLogCaptureEnabled(void)
{
    int enabled = 0;
    (void)pthread_mutex_lock(&g_logCaptureMutex);
    enabled = g_logCaptureEnabled;
    (void)pthread_mutex_unlock(&g_logCaptureMutex);
    return enabled;
}

// ---------------------------------------------------------------------------
// issue #2146：自日志回显去重。事件线程与 mock 持续失败会让同一调用点的消息每拍重复，
// 回显只保留每条不同消息的前 SELF_LOG_ECHO_LIMIT 次，之后仅计数，由 ResetErrLog() 汇总。
// 跟踪表按消息全文（截断到 SELF_LOG_ECHO_KEY_LEN）区分；表满后新消息不去重，保证不丢回显。
// 只影响终端回显：计数器、errLogFile.txt 落盘与内存捕获模式均不受影响。
// 用 pthread 互斥锁保护跟踪表（LogPrintSelf 可被事件线程与主线程并发调用）。
// ---------------------------------------------------------------------------
#define SELF_LOG_ECHO_KEY_LEN 255

typedef struct {
    char key[SELF_LOG_ECHO_KEY_LEN + 1];
    uint32_t echoed;
    uint32_t suppressed;
} SelfLogEchoTrack;

static SelfLogEchoTrack g_selfLogEchoTrack[SELF_LOG_ECHO_TRACK_MAX];
static uint32_t g_selfLogEchoTrackNum = 0;
static pthread_mutex_t g_selfLogEchoMutex = PTHREAD_MUTEX_INITIALIZER;
static int g_selfLogEchoExitRegistered = 0;
// errLogFile= 路径提示是否已回显：LogPrintSelf 可被多线程并发调用，判断并置位在 g_selfLogEchoMutex 内完成，
// ResetErrLog() 重建 errLogFile.txt 时复位，每个用例的首条错误回显一次
static int g_errLogFilePrinted = 0;

static void SelfLogEchoReportAndReset(void);

// 进程退出兜底：没有调用 ResetErrLog()/ResetSelfLogEcho() 的套件，其被省略的回显次数在退出前汇总
static void SelfLogEchoExitReport(void) { SelfLogEchoReportAndReset(); }

// 返回 1 表示本次消息需要回显
static int SelfLogEchoShouldPrint(const char* msg)
{
    int shouldPrint = 0;
    (void)pthread_mutex_lock(&g_selfLogEchoMutex);
    uint32_t idx = 0;
    for (idx = 0; idx < g_selfLogEchoTrackNum; idx++) {
        if (strncmp(g_selfLogEchoTrack[idx].key, msg, SELF_LOG_ECHO_KEY_LEN) == 0) {
            break;
        }
    }
    if (idx == g_selfLogEchoTrackNum) {
        if (g_selfLogEchoTrackNum >= SELF_LOG_ECHO_TRACK_MAX) {
            // 跟踪表已满：新消息不去重
            shouldPrint = 1;
        } else {
            if (!g_selfLogEchoExitRegistered) {
                g_selfLogEchoExitRegistered = 1;
                (void)atexit(SelfLogEchoExitReport);
            }
            size_t len = strlen(msg);
            if (len > SELF_LOG_ECHO_KEY_LEN) {
                len = SELF_LOG_ECHO_KEY_LEN;
            }
            (void)memcpy(g_selfLogEchoTrack[idx].key, msg, len);
            g_selfLogEchoTrack[idx].key[len] = '\0';
            g_selfLogEchoTrack[idx].echoed = 0;
            g_selfLogEchoTrack[idx].suppressed = 0;
            g_selfLogEchoTrackNum++;
        }
    }
    if (idx < g_selfLogEchoTrackNum) {
        if (g_selfLogEchoTrack[idx].echoed < SELF_LOG_ECHO_LIMIT) {
            g_selfLogEchoTrack[idx].echoed++;
            shouldPrint = 1;
        } else {
            g_selfLogEchoTrack[idx].suppressed++;
        }
    }
    (void)pthread_mutex_unlock(&g_selfLogEchoMutex);
    return shouldPrint;
}

// 用例边界：输出上一用例被省略的重复次数，并清空跟踪表
static void SelfLogEchoReportAndReset(void)
{
    (void)pthread_mutex_lock(&g_selfLogEchoMutex);
    for (uint32_t i = 0; i < g_selfLogEchoTrackNum; i++) {
        if (g_selfLogEchoTrack[i].suppressed > 0) {
            printf(
                "[SELF_LOG] repeated %u time(s), echo suppressed: %s", g_selfLogEchoTrack[i].suppressed,
                g_selfLogEchoTrack[i].key);
            size_t keyLen = strlen(g_selfLogEchoTrack[i].key);
            if ((keyLen == 0) || (g_selfLogEchoTrack[i].key[keyLen - 1] != '\n')) {
                printf("\n");
            }
        }
    }
    g_selfLogEchoTrackNum = 0;
    (void)pthread_mutex_unlock(&g_selfLogEchoMutex);
}

void ResetSelfLogEcho(void) { SelfLogEchoReportAndReset(); }

void LogPrintSys(int priority, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    char msg[MSG_LENGTH] = {0};
    (void)vsnprintf(msg, sizeof(msg), format, args);
    va_end(args);
    if (priority == LOG_ERR) {
        (void)atomic_fetch_add(&g_errLogNum, 1);
    }
    if (priority == LOG_WARNING) {
        (void)atomic_fetch_add(&g_warnLogNum, 1);
    }
    if (priority == LOG_INFO) {
        (void)atomic_fetch_add(&g_infoLogNum, 1);
    }
    if (IsLogCaptureEnabled()) {
        // 捕获模式：回显内容（前缀+msg）进内存缓冲，跳过终端 printf 与文件落盘。
        if (priority == LOG_ERR) {
            AppendLogCapture("[ERROR] ", sizeof("[ERROR] ") - 1U);
        } else if (priority == LOG_WARNING) {
            AppendLogCapture("[WARNING] ", sizeof("[WARNING] ") - 1U);
        } else if (priority == LOG_INFO) {
            AppendLogCapture("[INFO] ", sizeof("[INFO] ") - 1U);
        }
        AppendLogCapture(msg, strlen(msg));
        return;
    }
    if (priority == LOG_ERR) {
        char errLogFile[200] = {0};
        sprintf(errLogFile, "%s/errLogFile.txt", PATH_ROOT);
        FILE* errFileFp = fopen(errLogFile, "aw");
        // issue #2047 问题2：磁盘满/inode 耗尽时 fopen 可能失败，判空防止 fseek(NULL) 崩溃；
        // 落盘失败仅跳过文件写，stdout 回显（断言依赖路径）保持不变。
        if (errFileFp != NULL) {
            fseek(errFileFp, 0, SEEK_END);
            fwrite(msg, strlen(msg), 1, errFileFp);
            fclose(errFileFp);
        }
        if (SelfLogEchoShouldPrint(msg)) {
            printf("[ERROR] ");
            printf(msg);
        }
        return;
    }
#ifdef LLT_DEBUG
    const int shouldPrint = SelfLogEchoShouldPrint(msg);
    char logFile[200] = {0};
    sprintf(logFile, "%s/LogFile.txt", PATH_ROOT);
    FILE* fp = fopen(logFile, "aw");
    if (fp != NULL) {
        fseek(fp, 0, SEEK_END);
        if (priority == LOG_WARNING) {
            fwrite(msg, strlen(msg), 1, fp);
            if (shouldPrint) {
                printf("[WARNING] ");
            }
        } else if (priority == LOG_INFO) {
            fwrite(msg, strlen(msg), 1, fp);
            if (shouldPrint) {
                printf("[INFO] ");
            }
        }
        fclose(fp);
    } else {
        // fopen 失败时保持回显语义：前缀与正文照常上屏，仅跳过落盘。
        if (!shouldPrint) {
            return;
        }
        if (priority == LOG_WARNING) {
            printf("[WARNING] ");
        } else if (priority == LOG_INFO) {
            printf("[INFO] ");
        }
    }
    if (shouldPrint) {
        printf(msg);
    }
#endif
}

void LogPrintSelf(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    char msg[MSG_LENGTH] = {0};
    (void)vsnprintf(msg, sizeof(msg), format, args);
    va_end(args);
    char* ret = strstr(msg, "[ERROR]");
    if (ret != NULL) {
        (void)atomic_fetch_add(&g_errLogNum, 1);
        char errLogFile[200] = {0};
        sprintf(errLogFile, "%s/errLogFile.txt", PATH_ROOT);
        // issue #2146：路径为编译期常量，每条错误重复回显只放大日志量（洪泛用例单进程 10 万行），
        // 每个用例仅首条错误回显一次；判断并置位需同步（PR #8152 检视意见），printf 放在锁外；落盘与计数不变。
        int printHint = 0;
        (void)pthread_mutex_lock(&g_selfLogEchoMutex);
        if (g_errLogFilePrinted == 0) {
            g_errLogFilePrinted = 1;
            printHint = 1;
        }
        (void)pthread_mutex_unlock(&g_selfLogEchoMutex);
        if (printHint) {
            printf("errLogFile=%s\n", errLogFile);
        }
        FILE* errFileFp = fopen(errLogFile, "aw");
        if (errFileFp == NULL) {
            if (SelfLogEchoShouldPrint(msg)) {
                printf("fopen failed, msg=%s\n", msg);
            }
            return;
        }
        fseek(errFileFp, 0, SEEK_END);
        fwrite(msg, MSG_LENGTH, 1, errFileFp);
        fclose(errFileFp);
        if (SelfLogEchoShouldPrint(msg)) {
            printf("[ERROR] ");
            printf(msg);
        }
        // issue #2146：错误分支已回显，需在此返回；否则 LLT_DEBUG 下函数尾部再回显一遍，
        // 每条错误重复两行（洪泛用例单进程 10 万行的主要放大器之一）。
        return;
    }
    if (strncmp(msg, "[WARNING]", 9U) == 0) {
        (void)atomic_fetch_add(&g_warnLogNum, 1);
    }
    if (strncmp(msg, "[INFO]", 6U) == 0) {
        (void)atomic_fetch_add(&g_infoLogNum, 1);
    }
#ifdef LLT_DEBUG
    if (SelfLogEchoShouldPrint(msg)) {
        printf(msg);
    }
#endif
}

uint32_t GetErrLogNum(void) { return atomic_load(&g_errLogNum); }

uint32_t GetWarnLogNum(void) { return atomic_load(&g_warnLogNum); }

uint32_t GetInfoLogNum(void) { return atomic_load(&g_infoLogNum); }

void ResetErrLog(void)
{
    // 用例边界（各 fixture 的 SetUp 调用）：先汇总上一用例被省略的重复回显
    SelfLogEchoReportAndReset();
    (void)pthread_mutex_lock(&g_selfLogEchoMutex);
    g_errLogFilePrinted = 0; // errLogFile.txt 即将删除重建，路径提示按用例重新回显一次
    (void)pthread_mutex_unlock(&g_selfLogEchoMutex);
    atomic_store(&g_errLogNum, 0);
    if (access(PATH_ROOT "/errLogFile.txt", F_OK) == 0) {
        system("rm " PATH_ROOT "/errLogFile.txt");
    }
    if (access(PATH_ROOT "/errLogFile_cmd_result.txt", F_OK) == 0) {
        system("rm " PATH_ROOT "/errLogFile_cmd_result.txt");
    }
}

void ResetWarnLog(void) { atomic_store(&g_warnLogNum, 0); }

void ResetInfoLog(void) { atomic_store(&g_infoLogNum, 0); }

int32_t CheckErrLog(char* msg)
{
    char resultFile[200] = {0};
    sprintf(resultFile, "%s/errLogFile_cmd_result.txt", PATH_ROOT);
    char cmd[200] = {0};
    sprintf(cmd, "cat %s/errLogFile.txt", PATH_ROOT);
    sprintf(cmd, "cat %s/errLogFile.txt | grep -a \"%s\" | wc -l > %s", PATH_ROOT, msg, resultFile);
    system(cmd);

    char buf[MSG_LENGTH] = {0};
    FILE* fp = fopen(resultFile, "r");
    if (fp == NULL) {
        return false;
    }
    int size = fread(buf, 1, MSG_LENGTH, fp);
    fclose(fp);
    if (size == 0) {
        return 0;
    } else {
        return atoi(buf);
    }
}
