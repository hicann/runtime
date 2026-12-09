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
#include <string.h>

static uint32_t g_errLogNum = 0;
static uint32_t g_warnLogNum = 0;
static uint32_t g_infoLogNum = 0;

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

void LogPrintSys(int priority, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    char msg[MSG_LENGTH] = {0};
    (void)vsnprintf(msg, sizeof(msg), format, args);
    va_end(args);
    if (priority == LOG_ERR) {
        g_errLogNum++;
    }
    if (priority == LOG_WARNING) {
        g_warnLogNum++;
    }
    if (priority == LOG_INFO) {
        g_infoLogNum++;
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
        printf("[ERROR] ");
        printf(msg);
        return;
    }
#ifdef LLT_DEBUG
    char logFile[200] = {0};
    sprintf(logFile, "%s/LogFile.txt", PATH_ROOT);
    FILE* fp = fopen(logFile, "aw");
    if (fp != NULL) {
        fseek(fp, 0, SEEK_END);
        if (priority == LOG_WARNING) {
            fwrite(msg, strlen(msg), 1, fp);
            printf("[WARNING] ");
        } else if (priority == LOG_INFO) {
            fwrite(msg, strlen(msg), 1, fp);
            printf("[INFO] ");
        }
        fclose(fp);
    } else {
        // fopen 失败时保持回显语义：前缀与正文照常上屏，仅跳过落盘。
        if (priority == LOG_WARNING) {
            printf("[WARNING] ");
        } else if (priority == LOG_INFO) {
            printf("[INFO] ");
        }
    }
    printf(msg);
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
        g_errLogNum++;
        char errLogFile[200] = {0};
        sprintf(errLogFile, "%s/errLogFile.txt", PATH_ROOT);
        printf("errLogFile=%s\n", errLogFile);
        FILE* errFileFp = fopen(errLogFile, "aw");
        if (errFileFp == NULL) {
            printf("fopen failed, msg=%s\n", msg);
            return;
        }
        fseek(errFileFp, 0, SEEK_END);
        fwrite(msg, MSG_LENGTH, 1, errFileFp);
        fclose(errFileFp);
        printf("[ERROR] ");
        printf(msg);
    }
    if (strncmp(msg, "[WARNING]", 9U) == 0) {
        g_warnLogNum++;
    }
    if (strncmp(msg, "[INFO]", 6U) == 0) {
        g_infoLogNum++;
    }
#ifdef LLT_DEBUG
    printf(msg);
#endif
}

uint32_t GetErrLogNum(void) { return g_errLogNum; }

uint32_t GetWarnLogNum(void) { return g_warnLogNum; }

uint32_t GetInfoLogNum(void) { return g_infoLogNum; }

void ResetErrLog(void)
{
    g_errLogNum = 0;
    if (access(PATH_ROOT "/errLogFile.txt", F_OK) == 0) {
        system("rm " PATH_ROOT "/errLogFile.txt");
    }
    if (access(PATH_ROOT "/errLogFile_cmd_result.txt", F_OK) == 0) {
        system("rm " PATH_ROOT "/errLogFile_cmd_result.txt");
    }
}

void ResetWarnLog(void) { g_warnLogNum = 0; }

void ResetInfoLog(void) { g_infoLogNum = 0; }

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
