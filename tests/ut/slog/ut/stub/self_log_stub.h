/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef SELF_LOG_STUB_H
#define SELF_LOG_STUB_H
#include "log_print.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

uint32_t GetErrLogNum(void);
uint32_t GetWarnLogNum(void);
uint32_t GetInfoLogNum(void);
void ResetErrLog(void);
void ResetWarnLog(void);
void ResetInfoLog(void);
int32_t CheckErrLog(char* msg);

// issue #2047 问题2：stdout 内存捕获模式。diskfull death test 需要捕获维测回显做内容断言，
// 原实现经 printf 回显 + stdout 重定向到真实文件再 grep，对运行机磁盘余量敏感。
// 开启后 LogPrintSys 的回显与落盘替换为追加内存缓冲（等价原回显内容），断言侧按行计数。
// 默认关闭，不改变其他用例行为。
// 契约：GetLogCaptureBuffer 返回内部可变缓冲首地址，读取前必须先 DisableLogCapture 冻结缓冲
// （写入侧在锁内检查使能标志，Disable 与读取之间的锁序保证无并发写）；
// 缓冲溢出时不静默丢尾，通过 IsLogCaptureOverflow 暴露，调用方应据此判定断言完整性。
void EnableLogCapture(void);
void DisableLogCapture(void);
const char* GetLogCaptureBuffer(void);
void AppendLogCapture(const char* data, size_t len);
int IsLogCaptureOverflow(void);

// issue #2146：自日志回显去重。洪泛用例里同一调用点的消息随事件线程每拍重复（单进程 1.3 万行），
// 回显只保留每条不同消息的前 SELF_LOG_ECHO_LIMIT 次，之后仅计数；ResetErrLog()（用例边界）为
// 上一用例输出 "[SELF_LOG] repeated N time(s), echo suppressed: ..." 汇总行。
// 跟踪表最多记录 SELF_LOG_ECHO_TRACK_MAX 条不同消息，表满后新消息不去重，保证任何消息不被静默丢弃。
// GetErrLogNum/GetWarnLogNum/GetInfoLogNum 计数、errLogFile.txt 落盘与内存捕获模式不受影响。
// 不调用 ResetErrLog() 的夹具在 SetUp 调用 ResetSelfLogEcho() 作为用例边界；未边界的套件由进程退出时的
// atexit 汇总兜底，保证被省略的回显次数不会随进程退出丢失。
void ResetSelfLogEcho(void);
#define SELF_LOG_ECHO_LIMIT 2
#define SELF_LOG_ECHO_TRACK_MAX 64

#ifdef __cplusplus
}
#endif

#endif
