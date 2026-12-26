/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "trace_system_api.h"
#include "adiag_print.h"
#include "adiag_utils.h"
#include "trace_types.h"
#include <unistd.h>

STATIC int32_t g_timeDst; // daylight saving time

void* TraceDlopen(const char* libPath, int32_t mode) { return mmDlopen(libPath, mode); }

void* TraceDlsym(void* handle, const char* funcName) { return mmDlsym(handle, funcName); }

int32_t TraceDlclose(void* handle) { return mmDlclose(handle); }

int32_t TraceGetPid(void) { return mmGetPid(); }

int32_t TraceRaise(int32_t signo)
{
#if defined _ADIAG_LLT_
    return 0;
#else
    return raise(signo);
#endif
}

int32_t TraceChmod(const char* dirPath, uint32_t mode) { return chmod(dirPath, mode); }

int32_t TraceChown(const char* dirPath, uint32_t uid, uint32_t gid) { return chown(dirPath, uid, gid); }

STATIC TraStatus TraceConvergeOwnerImpl(const char* path, uint32_t mode, uint32_t uid, uint32_t gid, bool silent)
{
    // Keep silent even for a NULL path (the system calls fail with EFAULT),
    // aligned with the file side, so the crash signal path never logs.
    if (TraceAccess(path, F_OK) != 0) {
        bool created = false;
        if (mkdir(path, mode) == 0) {
            created = true;
        } else if (errno != EEXIST) {
            return TRACE_MKDIR_FAIL;
        }
        if (TraceChmod(path, mode) != 0) {
            // Roll back the directory this call just created: leaving it behind
            // (mode/owner not converged) makes a later retry treat it as an
            // existing directory and "succeed" without converging. Preserve the
            // original errno so the caller logs the chmod failure, not the
            // rmdir cleanup result.
            if (created) {
                int32_t errCode = errno;
                if (rmdir(path) != 0 && !silent) {
                    ADIAG_WAR("rollback rmdir %s failed, strerror=%s.", path, strerror(errno));
                }
                errno = errCode;
            }
            return TRACE_CHMOD_FAIL;
        }
        if (TraceChown(path, uid, gid) != 0) {
            if (created) {
                int32_t errCode = errno;
                if (rmdir(path) != 0 && !silent) {
                    ADIAG_WAR("rollback rmdir %s failed, strerror=%s.", path, strerror(errno));
                }
                errno = errCode;
            }
            return TRACE_CHOWN_FAIL;
        }
        return TRACE_SUCCESS;
    }

    // Keep the owner and permission bits of an existing directory unchanged.
    // Converge the owning group only: chown with uid (uid_t)-1 leaves the
    // owner untouched (root must not rewrite the owner of directories it
    // shares with other users), and the convergence is best-effort, log
    // writing continues when the file system does not support chown.
    if (TraceChown(path, (uint32_t)-1, gid) != 0) {
        if (!silent) {
            ADIAG_WAR(
                "chown existing path %s to gid=%u failed, owner kept unchanged, strerror=%s.", path, gid,
                strerror(AdiagGetErrorCode()));
        }
    }
    return TRACE_SUCCESS;
}

TraStatus TraceMkdir(const char* dirPath, uint32_t mode, uint32_t uid, uint32_t gid)
{
    return TraceConvergeOwnerImpl(dirPath, mode, uid, gid, false);
}

// Async-signal-safe variant for the crash dump path: failures return without
// logging (ADIAG logs are not reentrant and can deadlock inside a signal handler).
TraStatus TraceMkdirSilent(const char* dirPath, uint32_t mode, uint32_t uid, uint32_t gid)
{
    return TraceConvergeOwnerImpl(dirPath, mode, uid, gid, true);
}

int32_t TraceRmdir(const char* pathName) { return mmRmdir(pathName); }

STATIC int32_t
TraceOpenWithOwnerImpl(const char* filePath, int32_t flag, uint32_t mode, uint32_t uid, uint32_t gid, bool silent)
{
    bool newFile = TraceAccess(filePath, F_OK) != 0;
    int32_t fd = -1;
    if (newFile) {
        // Claim the creation exclusively: another process (e.g. the crash
        // dumper) may create the same path between TraceAccess and open. With
        // O_EXCL that race degrades to the existing-file branch instead of
        // letting this call unlink a file it did not create on rollback.
        // Always pass the mode argument: a two-argument open() with O_CREAT is
        // rejected by the glibc fortify runtime check.
        fd = open(filePath, (int32_t)O_CREAT | (int32_t)O_EXCL | flag, mode);
        if (fd < 0) {
            if (errno != EEXIST) {
                return fd;
            }
            newFile = false;
            fd = open(filePath, flag & ~(int32_t)O_CREAT);
        }
    } else {
        // For an existing file O_CREAT is a no-op and mode is ignored by the
        // kernel, so the best-effort semantics below stay unchanged.
        fd = open(filePath, (int32_t)O_CREAT | flag, mode);
    }
    if (fd < 0) {
        return fd;
    }
    errno = 0;
    if (fchmod(fd, mode) != 0) {
        if (!newFile) {
            if (!silent) {
                ADIAG_WAR(
                    "fchmod existing file %s to mode=%o failed, strerror=%s.", filePath, mode,
                    strerror(AdiagGetErrorCode()));
            }
            return fd;
        }
        // Remove the just-created file: leaving it behind (owner/mode not
        // converged) makes a later retry treat it as an existing file and
        // "succeed" without ever converging to the requested owner. Preserve
        // the original errno so the caller reports the fchmod failure, not
        // the close/unlink cleanup result.
        int32_t errCode = errno;
        (void)close(fd);
        (void)unlink(filePath);
        if (!silent) {
            ADIAG_WAR(
                "create file %s failed to set mode=%o, errno=%d, strerror=%s.", filePath, mode, (int)errCode,
                strerror(errCode));
        }
        errno = errCode;
        return -1;
    }
    errno = 0;
    // New file: set the requested owner strictly. Existing file: converge the
    // owning group only, uid (uid_t)-1 keeps the file owner unchanged, aligned
    // with the directory-only convergence above.
    if (fchown(fd, newFile ? (uid_t)uid : (uid_t)-1, gid) != 0) {
        if (!newFile) {
            if (!silent) {
                ADIAG_WAR(
                    "fchown existing file %s to gid=%u failed, owner kept unchanged, strerror=%s.", filePath, gid,
                    strerror(AdiagGetErrorCode()));
            }
            return fd;
        }
        // Same rollback and errno preservation as the fchmod failure above.
        int32_t errCode = errno;
        (void)close(fd);
        (void)unlink(filePath);
        if (!silent) {
            ADIAG_WAR(
                "create file %s failed to set uid=%u, gid=%u, errno=%d, strerror=%s.", filePath, uid, gid, (int)errCode,
                strerror(errCode));
        }
        errno = errCode;
        return -1;
    }
    return fd;
}

int32_t TraceOpenWithOwner(const char* filePath, int32_t flag, uint32_t mode, uint32_t uid, uint32_t gid)
{
    return TraceOpenWithOwnerImpl(filePath, flag, mode, uid, gid, false);
}

int32_t TraceOpenWithOwnerSilent(const char* filePath, int32_t flag, uint32_t mode, uint32_t uid, uint32_t gid)
{
    return TraceOpenWithOwnerImpl(filePath, flag, mode, uid, gid, true);
}

void TraceClose(int32_t* fd)
{
    if ((fd == NULL) || (*fd < 0)) {
        return;
    }

    (void)close(*fd);
    *fd = -1;
}

/**
 * @brief      get string of env
 * @param[in]  env:       environment value obtained from the environment variable
 * @param[out] buf:       buffer to save string
 * @param[in]  len:       buffer length
 * @return     TraStatus
 */
TraStatus TraceHandleEnvString(const char* env, char* buf, uint32_t len)
{
    ADIAG_CHK_NULL_PTR(buf, return TRACE_FAILURE);
    if ((env == NULL) || (strlen(env) == 0U) || (strlen(env) > (size_t)len)) {
        ADIAG_WAR("Environment variable is null or the length exceeds %u.", len);
        return TRACE_FAILURE;
    }

    int32_t ret = strcpy_s(buf, (size_t)len, env);
    ADIAG_CHK_EXPR_ACTION(
        ret != EOK, return TRACE_FAILURE, "strcpy env string failed, ret=%d, strerr=%s.", ret,
        strerror(AdiagGetErrorCode()));
    return TRACE_SUCCESS;
}

int32_t TraceRealPath(const char* path, char* realPath, int32_t realPathLen)
{
    return mmRealPath(path, realPath, realPathLen);
}

int32_t TraceAccess(const char* path, int32_t mode) { return mmAccess2(path, mode); }

int32_t TraceCreateTaskWithThreadAttr(
    TraceThread* threadHandle, const TraceUserBlock* funcBlock, const TraceThreadAttr* threadAttr)
{
    return mmCreateTaskWithThreadAttr(threadHandle, funcBlock, threadAttr);
}

int32_t TraceJoinTask(TraceThread* threadHandle) { return mmJoinTask(threadHandle); }

int32_t TraceSetThreadName(const char* threadName) { return mmSetCurrentThreadName(threadName); }

int32_t TraceGetTimeOfDay(TraceTimeVal* timeVal, TraceTimeZone* timeZone) { return mmGetTimeOfDay(timeVal, timeZone); }

int32_t TraceLocalTimeR(const time_t* timep, struct tm* result) { return mmLocalTimeR(timep, result); }

int32_t TraceSocket(int32_t sockFamily, int32_t type, int32_t protocol) { return mmSocket(sockFamily, type, protocol); }

int32_t TraceBind(int32_t sockFd, TraceSockAddr* addr, size_t addrLen)
{
    return mmBind((mmSockHandle)sockFd, (mmSockAddr*)addr, (mmSocklen_t)addrLen);
}

int32_t TraceCloseSocket(int32_t sockFd) { return mmCloseSocket((mmSockHandle)sockFd); }

int32_t TraceConnect(int32_t sockFd, struct sockaddr* addr, size_t addrLen)
{
    return mmConnect((mmSockHandle)sockFd, (mmSockAddr*)addr, (mmSocklen_t)addrLen);
}

STATIC INLINE int32_t IsLeapYear(int32_t year)
{
    // years can be divisible by 4, but not by 100, or years can be divisible by 400
    return ((((year % 4) == 0) && ((year % 100) != 0)) || ((year % 400) == 0)) ? 1 : 0;
}

/**
 * @brief       get local time string from timestamp, must be reentrant, cannot print msg
 * @param [out] timeInfo:   local time struct
 * @param [in]  sec:        seconds from 1970/1/1
 * @param [in]  timeZone:   current time zone
 * @param [in]  dst:        daylight time
 * @return      void
 */
STATIC void CalLocalTime(struct tm* timeInfo, time_t sec, time_t timeZone, int32_t dst)
{
    const time_t oneMin = 60;          // 1m: 60s
    const time_t oneHour = 3600;       // 1h: 3600s
    const time_t oneDay = 86400;       // 24h: 86400s
    const time_t oneYear = 365;        // 365 days

    time_t realSec = sec - timeZone;   // Adjust for timezone
    realSec += oneHour * dst;          // Adjust for daylight time
    time_t days = realSec / oneDay;    // Days passed since epoch
    time_t seconds = realSec % oneDay; // Remaining seconds

    timeInfo->tm_isdst = dst;
    timeInfo->tm_hour = (int32_t)(seconds / oneHour);
    timeInfo->tm_min = (int32_t)((seconds % oneHour) / oneMin);
    timeInfo->tm_sec = (int32_t)((seconds % oneHour) % oneMin);

    // 1/1/1970 was a Thursday, that is, day 4 from the POV of the tm structure * where sunday = 0,
    // so to calculate the day of the week we have to add 4 * and take the modulo by 7.
    timeInfo->tm_wday = (int32_t)((days + 4) % 7); // start from Thursday
    // Calculate the current year
    timeInfo->tm_year = 1970; // start from 1970
    while (1) {
        // Leap years have one day more
        time_t yearDays = oneYear + (time_t)IsLeapYear(timeInfo->tm_year);
        if (yearDays > days) {
            break;
        }
        days -= yearDays;
        timeInfo->tm_year++;
    }
    timeInfo->tm_yday = (int32_t)days; // Number of day of the current year

    // We need to calculate in which month and day of the month we are. To do *,
    // so we need to skip days according to how many days there are in each * month,
    // and adjust for the leap year that has one more day in February.
    int32_t mDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}; // days of month: 31, 30, 28/29
    mDays[1] += IsLeapYear(timeInfo->tm_year);                            // leap year

    timeInfo->tm_mon = 0;
    while (days >= mDays[timeInfo->tm_mon]) {
        days -= mDays[timeInfo->tm_mon];
        timeInfo->tm_mon++;
    }

    timeInfo->tm_mon++;                    // Add 1 since our 'month' is zero-based
    timeInfo->tm_mday = (int32_t)days + 1; // Add 1 since our 'days' is zero-based
}

/**
 * @brief       init daylight saving time
 * @return      TraStatus
 */
TraStatus TraceTimeDstInit(void)
{
    TraceTimeVal timeVal = {0, 0};
    struct tm tmInfo;
    (void)memset_s(&tmInfo, sizeof(tmInfo), 0, sizeof(tmInfo));
    // sync time zone
    tzset();
    if (TraceGetTimeOfDay(&timeVal, NULL) != TRACE_SUCCESS) {
        ADIAG_ERR("get time of day failed, errno=%s.", strerror(AdiagGetErrorCode()));
        return TRACE_FAILURE;
    }
    const time_t sec = timeVal.tv_sec;
    if (TraceLocalTimeR(&sec, &tmInfo) != TRACE_SUCCESS) {
        ADIAG_ERR("get local time failed, errno=%s.", strerror(AdiagGetErrorCode()));
        return TRACE_FAILURE;
    }

    g_timeDst = tmInfo.tm_isdst;
    return TRACE_SUCCESS;
}

/**
 * @brief       get local time string from timestamp, must be reentrant, cannot print msg
 * @param [in]  timestamp:        timestamp
 * @param [out] buffer:           buffer to save timestamp str
 * @param [in]  bufSize:          size of buffer
 * @return      TraStatus
 */
TraStatus TimestampToStr(uint64_t timestamp, char* buffer, uint32_t bufSize)
{
    uint64_t tmpTime = (timestamp / SEC_TO_NS) & (uint64_t)LONG_MAX;
    time_t secTime = (time_t)tmpTime;
    uint64_t microTime = timestamp % SEC_TO_NS;
    struct tm now;
    CalLocalTime(&now, secTime, (time_t)timezone, g_timeDst);

    int32_t err = sprintf_s(
        buffer, bufSize, "%04ld-%02d-%02d %02d:%02d:%02d.%03llu.%03llu ", now.tm_year, now.tm_mon, now.tm_mday,
        now.tm_hour, now.tm_min, now.tm_sec, (microTime / TIME_ONE_THOUSAND_MS) / TIME_ONE_THOUSAND_MS,
        (microTime / TIME_ONE_THOUSAND_MS) % TIME_ONE_THOUSAND_MS);
    if (err == -1) {
        return TRACE_RING_BUFFER_SPRINTF_FAILED;
    }
    return TRACE_SUCCESS;
}

/**
 * @brief       get local time string from timestamp, must be reentrant, cannot print msg
 * @param [in]  timestamp:        timestamp
 * @param [out] buffer:           buffer to save timestamp str
 * @param [in]  bufSize:          size of buffer
 * @return      TraStatus
 */
TraStatus TimestampToFileStr(uint64_t timestamp, char* buffer, uint32_t bufSize)
{
    uint64_t tmpTime = (timestamp / SEC_TO_NS) & (uint64_t)LONG_MAX;
    time_t secTime = (time_t)tmpTime;
    uint64_t microTime = timestamp % SEC_TO_NS;
    struct tm now;
    CalLocalTime(&now, secTime, (time_t)timezone, g_timeDst);

    int32_t err = sprintf_s(
        buffer, bufSize, "%04ld%02d%02d%02d%02d%02d%03llu%03llu", now.tm_year, now.tm_mon, now.tm_mday, now.tm_hour,
        now.tm_min, now.tm_sec, (microTime / TIME_ONE_THOUSAND_MS) / TIME_ONE_THOUSAND_MS,
        (microTime / TIME_ONE_THOUSAND_MS) % TIME_ONE_THOUSAND_MS);
    if (err == -1) {
        return TRACE_RING_BUFFER_SPRINTF_FAILED;
    }
    return TRACE_SUCCESS;
}

/**
 * @brief       get the offset between local time and UTC
 * @param [out] offset:         offset, unit:minute
 * @return      TraStatus
 */
TraStatus TraceGetTimeOffset(int32_t* offset)
{
    TraceTimeVal tv = {0};
    struct tm localTime = {0};

    if (TraceGetTimeOfDay(&tv, NULL) != TRACE_SUCCESS) {
        return TRACE_FAILURE;
    }
    time_t utcTime = tv.tv_sec;
    if (localtime_r(&utcTime, &localTime) == NULL) {
        return TRACE_FAILURE;
    }
    const int32_t secToMin = 60;
    *offset = (int32_t)(localTime.tm_gmtoff / secToMin);
    return TRACE_SUCCESS;
}
