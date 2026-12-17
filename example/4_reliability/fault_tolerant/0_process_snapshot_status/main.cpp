/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <chrono>
#include <cstdint>
#include <thread>
#include <unistd.h>

#include "acl/acl.h"
#include "acl/error_codes/rt_error_codes.h"
#include "utils.h"

constexpr int32_t kDeviceId = 0;
constexpr int32_t kThreadIdAttempts = 10;
constexpr auto kThreadIdRetryDelay = std::chrono::milliseconds(50);

static aclError QuerySnapshotThreadId(int pid, int* threadId)
{
    aclError status = aclrtSnapshotProcessGetRestoreThreadId(pid, threadId);
    for (int32_t attempt = 1; status == ACL_ERROR_RT_INTERNAL_ERROR && attempt < kThreadIdAttempts; ++attempt) {
        std::this_thread::sleep_for(kThreadIdRetryDelay);
        status = aclrtSnapshotProcessGetRestoreThreadId(pid, threadId);
    }
    return status;
}

static int32_t InspectSnapshotStatus()
{
    const int pid = getpid();
    aclrtProcessState state = ACL_RT_PROCESS_STATE_FAILED;
    CHECK_ERROR(aclrtSnapshotProcessGetState(pid, &state));
    if (state != ACL_RT_PROCESS_STATE_RUNNING) {
        ERROR_LOG("Expected the current process to be running, got snapshot state %d.", static_cast<int>(state));
        return -1;
    }

    int threadId = 0;
    CHECK_ERROR(QuerySnapshotThreadId(pid, &threadId));
    if (threadId <= 0) {
        ERROR_LOG("Invalid snapshot service thread ID: %d", threadId);
        return -1;
    }
    INFO_LOG("Process %d is RUNNING. Snapshot service thread ID: %d", pid, threadId);
    return 0;
}

static int32_t RunOnDevice()
{
    CHECK_ERROR(aclrtSetDevice(kDeviceId));
    const int32_t result = InspectSnapshotStatus();
    CHECK_ERROR(aclrtResetDevice(kDeviceId));
    return result;
}

int32_t main()
{
    CHECK_ERROR(aclInit(nullptr));
    const int32_t result = RunOnDevice();
    CHECK_ERROR(aclFinalize());
    if (result == 0) {
        INFO_LOG("Process snapshot status sample passed.");
    }
    return result;
}
