/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "trace_attr.h"
#include "adiag_print.h"
#include "adiag_utils.h"
#include "trace_driver_api.h"
#include "trace_system_api.h"

#define DEFAULT_ENV_TIMEOUT 0           // timeout default is 0
#define MAX_ENV_TIMEOUT (3 * 60 * 1000) // max timeout 180s
#define LOG_ENV_ASCEND_LOG_GID "ASCEND_LOG_GID"
#define MAX_LOG_GID (UINT32_MAX - 1U)

STATIC TraceInnerAttr g_traceAttr = {0};

#ifdef ATRACE_API
STATIC bool g_traceAttrLogGidConfigured = false;
#endif

#ifdef ATRACE_API
STATIC bool TraceAttrIsGroupMember(uint32_t gid)
{
    if (geteuid() == 0) {
        return true;
    }
    if ((gid == (uint32_t)getgid()) || (gid == (uint32_t)getegid())) {
        return true;
    }
    int32_t groupNum = getgroups(0, NULL);
    if (groupNum <= 0) {
        return false;
    }
    gid_t* groupList = (gid_t*)AdiagMalloc((size_t)groupNum * sizeof(gid_t));
    if (groupList == NULL) {
        return false;
    }
    bool isMember = false;
    if (getgroups(groupNum, groupList) == groupNum) {
        for (int32_t i = 0; i < groupNum; i++) {
            if ((uint32_t)groupList[i] == gid) {
                isMember = true;
                break;
            }
        }
    }
    AdiagFree(groupList);
    return isMember;
}
#endif

STATIC void TraceAttrInitLogGid(void)
{
#ifdef ATRACE_API
    g_traceAttrLogGidConfigured = false;
#endif
#ifndef ATRACE_API
    g_traceAttr.systemAttr.gid = getgid();
    return;
#else
    const char* env = getenv(LOG_ENV_ASCEND_LOG_GID);
    if (env == NULL) {
        g_traceAttr.systemAttr.gid = getgid();
        ADIAG_INF(
            "env %s is not set, use process primary group %u.", LOG_ENV_ASCEND_LOG_GID, g_traceAttr.systemAttr.gid);
        return;
    }

    errno = 0;
    char* endPtr = NULL;
    unsigned long value = strtoul(env, &endPtr, 10);
    if ((env == endPtr) || (*endPtr != '\0') || (errno == ERANGE) || (value > MAX_LOG_GID)) {
        ADIAG_RUN_INF(
            "invalid %s(%s), expect an unsigned integer gid in [0, %u], use process primary group.",
            LOG_ENV_ASCEND_LOG_GID, env, MAX_LOG_GID);
        g_traceAttr.systemAttr.gid = getgid();
        return;
    }
    uint32_t gid = (uint32_t)value;
    if (!TraceAttrIsGroupMember(gid)) {
        g_traceAttr.systemAttr.gid = getgid();
        ADIAG_RUN_INF(
            "%s(%u) is not a group of current user, expect a gid of current user's groups, use process primary group.",
            LOG_ENV_ASCEND_LOG_GID, gid);
        return;
    }
    g_traceAttrLogGidConfigured = true;
    g_traceAttr.systemAttr.gid = gid;
    ADIAG_RUN_INF("set atrace gid by env %s(%u).", LOG_ENV_ASCEND_LOG_GID, gid);
#endif
}

STATIC void TraceAttrPlatformInit(void)
{
    g_traceAttr.systemAttr.platform = PLATFORM_INVALID_VALUE;
    TraStatus ret = TraceDriverInit();
    if (ret != TRACE_SUCCESS) {
        return;
    }

    uint32_t platform = PLATFORM_INVALID_VALUE;
    ret = TraceDrvGetPlatformInfo(&platform);
    if (ret != TRACE_SUCCESS) {
        return;
    }

    uint32_t devNum = 0;
    ret = TraceDrvGetDevNum(&devNum);
    if (ret != TRACE_SUCCESS) {
        return;
    }

    if ((platform == PLATFORM_HOST_SIDE) && (devNum != 0)) {
        g_traceAttr.systemAttr.platform = PLATFORM_HOST_SIDE; // EP host
    } else {
        g_traceAttr.systemAttr.platform = platform;
    }
}

#ifdef ATRACE_HOST
STATIC uint32_t TraceAttrGetPlatform(void) { return g_traceAttr.systemAttr.platform; }
#endif

/**
 * @brief       check cpu-only trace feature is supported or not.
 *              On the general server (pure cpu) scene, only the cann package is installed
 *              without driver/firmware, dlopen driver fails and platform stays invalid.
 *              In this case the cpu-only features (write trace log, stacktrace) are still
 *              supported; only the device side is not supported.
 * @return      true for support, false for not support
 */
bool AtraceCheckSupported(void)
{
#ifdef ATRACE_HOST
    if (TraceAttrGetPlatform() == PLATFORM_DEVICE_SIDE) {
        return false;
    }
#endif
    return true;
}

/**
 * @brief       check the device-interacting trace feature is supported or not.
 *              Only the host side with a real npu device can interact with device.
 *              On the general server (pure cpu) scene the platform is invalid, so the
 *              device-interacting features (AtraceReportStart/AtraceReportStop) are not supported.
 * @return      true for support, false for not support
 */
bool AtraceCheckDeviceSupported(void)
{
#ifdef ATRACE_HOST
    if (TraceAttrGetPlatform() != PLATFORM_HOST_SIDE) {
        return false;
    }
#endif
    return true;
}

STATIC TraStatus TraceAttrIdInit(void)
{
    g_traceAttr.systemAttr.pid = getpid();
    uint32_t uid = getuid();
    const struct passwd* userInfo = getpwuid(uid);
    if (userInfo != NULL) {
        g_traceAttr.systemAttr.uid = userInfo->pw_uid;
        g_traceAttr.systemAttr.gid = userInfo->pw_gid;
        g_traceAttr.systemAttr.pgid = getpgrp();
        return TRACE_SUCCESS;
    }
    ADIAG_ERR("get uid and gid failed, uid=%u, strerr=%s.", uid, strerror(AdiagGetErrorCode()));
    return TRACE_FAILURE;
}

STATIC TraStatus TraceAttrTimeInit(void)
{
    AdiagStatus ret = TraceTimeDstInit();
    ADIAG_CHK_EXPR_ACTION(ret != ADIAG_SUCCESS, return TRACE_FAILURE, "init time DST failed, ret=%d.", ret);
    ret = TimestampToFileStr(GetRealTime(), g_traceAttr.systemAttr.timeStamp, TIMESTAMP_MAX_LENGTH);
    ADIAG_CHK_EXPR_ACTION(ret != ADIAG_SUCCESS, return TRACE_FAILURE, "get timestamp string failed, ret=%d.", ret);
    return TRACE_SUCCESS;
}

STATIC void TraceAttrEnvInit(void)
{
    TraceAttrInitLogGid();
    g_traceAttr.systemAttr.envTimeout = DEFAULT_ENV_TIMEOUT;
    const char* env = NULL;
    MM_SYS_GET_ENV(MM_ENV_ASCEND_LOG_DEVICE_FLUSH_TIMEOUT, (env));
    if (env == NULL) {
        ADIAG_INF(
            "doesn't set env ASCEND_LOG_DEVICE_FLUSH_TIMEOUT, use default timeout=%dms.",
            g_traceAttr.systemAttr.envTimeout);
        return;
    }

    int32_t value = -1;
    if ((AdiagStrToInt(env, &value) == TRACE_SUCCESS) && (value <= MAX_ENV_TIMEOUT) && (value >= 0)) {
        ADIAG_INF("set timeout %dms by env ASCEND_LOG_DEVICE_FLUSH_TIMEOUT.", g_traceAttr.systemAttr.envTimeout);
        g_traceAttr.systemAttr.envTimeout = value;
    } else {
        ADIAG_WAR(
            "env ASCEND_LOG_DEVICE_FLUSH_TIMEOUT(%s) is invalid, valid range is [0, %d], use default timeout=%dms.",
            env, MAX_ENV_TIMEOUT, g_traceAttr.systemAttr.envTimeout);
    }
}

int32_t TraceGetTimeout(void) { return g_traceAttr.systemAttr.envTimeout; }

int32_t TraceAttrGetPid(void) { return g_traceAttr.systemAttr.pid; }

int32_t TraceAttrGetPgid(void) { return g_traceAttr.systemAttr.pgid; }

const char* TraceAttrGetTime(void) { return (const char*)g_traceAttr.systemAttr.timeStamp; }

uint32_t TraceAttrGetUid(void) { return g_traceAttr.systemAttr.uid; }

uint32_t TraceAttrGetGid(void) { return g_traceAttr.systemAttr.gid; }

#ifdef ATRACE_API
bool TraceAttrIsLogGidConfigured(void) { return g_traceAttrLogGidConfigured; }
#endif

TraStatus TraceSetGlobalAttr(const TraceGlobalAttr* attr)
{
    if (attr == NULL) {
        return TRACE_FAILURE;
    }
    g_traceAttr.userAttr.saveMode = attr->saveMode;
    g_traceAttr.userAttr.deviceId = attr->deviceId;
    g_traceAttr.userAttr.pid = attr->pid;
    ADIAG_INF(
        "set global attr successfully, saveMode=%u, device id=%u, pid=%u.", attr->saveMode, attr->deviceId, attr->pid);
    return TRACE_SUCCESS;
}

uint8_t TraceAttrGetSaveMode(void) { return g_traceAttr.userAttr.saveMode; }

uint8_t TraceAttrGetGlobalDevId(void) { return g_traceAttr.userAttr.deviceId; }

uint32_t TraceAttrGetGlobalPid(void) { return g_traceAttr.userAttr.pid; }

TraStatus TraceAttrInit(void)
{
    TraceAttrPlatformInit();

    if (!AtraceCheckSupported()) {
        return TRACE_SUCCESS;
    }
    TraStatus ret = TraceAttrIdInit();
    if (ret != TRACE_SUCCESS) {
        ADIAG_ERR("init attr id failed.");
        return TRACE_FAILURE;
    }

    ret = TraceAttrTimeInit();
    if (ret != TRACE_SUCCESS) {
        ADIAG_ERR("init attr time failed.");
        return TRACE_FAILURE;
    }

    TraceAttrEnvInit();
    ADIAG_INF("attr init successfully, timeout=%dms.", g_traceAttr.systemAttr.envTimeout);
    return TRACE_SUCCESS;
}

void TraceAttrExit(void) { TraceDriverExit(); }
