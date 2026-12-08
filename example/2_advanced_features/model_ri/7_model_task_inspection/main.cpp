/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include "acl/acl.h"
#include "utils.h"

namespace {
constexpr int32_t DEVICE_ID = 0;
constexpr size_t BUFFER_BYTES = 4096;
constexpr uint8_t SOURCE_BYTE = 0x5A;
constexpr uint8_t EMPTY_BYTE = 0;

struct Resources {
    bool initialized = false;
    bool deviceSet = false;
    void* source = nullptr;
    void* primary = nullptr;
    void* backup = nullptr;
    aclrtStream stream = nullptr;
    aclmdlRI primaryOnly = nullptr;
    aclmdlRI withBackup = nullptr;
};

int32_t Initialize(Resources& resources)
{
    // Prepare the input and two result buffers on one device.
    CHECK_ERROR(aclInit(nullptr));
    resources.initialized = true;
    CHECK_ERROR(aclrtSetDevice(DEVICE_ID));
    resources.deviceSet = true;
    CHECK_ERROR(aclrtMalloc(&resources.source, BUFFER_BYTES, ACL_MEM_MALLOC_NORMAL_ONLY));
    CHECK_ERROR(aclrtMalloc(&resources.primary, BUFFER_BYTES, ACL_MEM_MALLOC_NORMAL_ONLY));
    CHECK_ERROR(aclrtMalloc(&resources.backup, BUFFER_BYTES, ACL_MEM_MALLOC_NORMAL_ONLY));
    CHECK_ERROR(aclrtCreateStream(&resources.stream));
    CHECK_ERROR(aclrtMemset(resources.source, BUFFER_BYTES, SOURCE_BYTE, BUFFER_BYTES));
    return 0;
}

int32_t RecordCopies(const Resources& resources, bool includeBackup)
{
    CHECK_ERROR(aclrtMemcpyAsync(
        resources.primary, BUFFER_BYTES, resources.source, BUFFER_BYTES, ACL_MEMCPY_DEVICE_TO_DEVICE,
        resources.stream));
    if (includeBackup) {
        CHECK_ERROR(aclrtMemcpyAsync(
            resources.backup, BUFFER_BYTES, resources.source, BUFFER_BYTES, ACL_MEMCPY_DEVICE_TO_DEVICE,
            resources.stream));
    }
    return 0;
}

int32_t CaptureCopyGraph(const Resources& resources, bool includeBackup, aclmdlRI& model)
{
    // Close the capture on the same stream even if task submission fails.
    CHECK_ERROR(aclmdlRICaptureBegin(resources.stream, ACL_MODEL_RI_CAPTURE_MODE_THREAD_LOCAL));
    const int32_t recordResult = RecordCopies(resources, includeBackup);
    CHECK_ERROR(aclmdlRICaptureEnd(resources.stream, &model));
    return recordResult;
}

int32_t InspectTasks(aclmdlRI model, const char* name, uint32_t& taskCount)
{
    // Query the required capacity, then fetch the complete model-wide task list.
    CHECK_ERROR(aclmdlRIGetTasks(model, nullptr, &taskCount));
    if (taskCount == 0) {
        ERROR_LOG("%s graph has no tasks", name);
        return -1;
    }

    std::vector<aclmdlRITask> tasks(taskCount, nullptr);
    uint32_t written = taskCount;
    CHECK_ERROR(aclmdlRIGetTasks(model, tasks.data(), &written));
    if (written != taskCount || std::find(tasks.begin(), tasks.end(), nullptr) != tasks.end()) {
        ERROR_LOG("%s graph returned an incomplete task list (expected %u, wrote %u)", name, taskCount, written);
        return -1;
    }
    INFO_LOG("%s graph task count = %u", name, written);
    return 0;
}

int32_t VerifyBuffer(const void* buffer, uint8_t expected, const char* name)
{
    std::array<uint8_t, BUFFER_BYTES> host{};
    CHECK_ERROR(aclrtMemcpy(host.data(), host.size(), buffer, BUFFER_BYTES, ACL_MEMCPY_DEVICE_TO_HOST));
    for (size_t offset = 0; offset < host.size(); ++offset) {
        if (host[offset] != expected) {
            ERROR_LOG(
                "%s buffer byte %zu expected 0x%02X, got 0x%02X", name, offset, static_cast<unsigned int>(expected),
                static_cast<unsigned int>(host[offset]));
            return -1;
        }
    }
    return 0;
}

int32_t ExecuteAndVerify(const Resources& resources, aclmdlRI model, bool includeBackup)
{
    // Clear both outputs before each replay so earlier results cannot satisfy the check.
    CHECK_ERROR(aclrtMemset(resources.primary, BUFFER_BYTES, EMPTY_BYTE, BUFFER_BYTES));
    CHECK_ERROR(aclrtMemset(resources.backup, BUFFER_BYTES, EMPTY_BYTE, BUFFER_BYTES));
    CHECK_ERROR(aclmdlRIExecuteAsync(model, resources.stream));
    CHECK_ERROR(aclrtSynchronizeStream(resources.stream));
    const uint8_t expectedBackup = includeBackup ? SOURCE_BYTE : EMPTY_BYTE;
    if (VerifyBuffer(resources.primary, SOURCE_BYTE, "Primary") != 0 ||
        VerifyBuffer(resources.backup, expectedBackup, "Backup") != 0) {
        return -1;
    }
    INFO_LOG(
        "%s graph verified %zu bytes per buffer (primary=0x%02X, backup=0x%02X)",
        includeBackup ? "Backup-enabled" : "Primary-only", BUFFER_BYTES, static_cast<unsigned int>(SOURCE_BYTE),
        static_cast<unsigned int>(expectedBackup));
    return 0;
}

int32_t Run(Resources& resources)
{
    if (Initialize(resources) != 0 || CaptureCopyGraph(resources, false, resources.primaryOnly) != 0 ||
        CaptureCopyGraph(resources, true, resources.withBackup) != 0) {
        return -1;
    }

    // Require the optional backup to add visible tasks before executing either graph.
    uint32_t primaryTasks = 0;
    uint32_t backupTasks = 0;
    if (InspectTasks(resources.primaryOnly, "Primary-only", primaryTasks) != 0 ||
        InspectTasks(resources.withBackup, "Backup-enabled", backupTasks) != 0) {
        return -1;
    }
    if (backupTasks <= primaryTasks) {
        ERROR_LOG("Backup-enabled graph must contain more tasks than the primary-only graph");
        return -1;
    }
    if (ExecuteAndVerify(resources, resources.primaryOnly, false) != 0) {
        return -1;
    }
    return ExecuteAndVerify(resources, resources.withBackup, true);
}

void RecordCleanup(const char* operation, aclError error, int32_t& result)
{
    if (error != ACL_SUCCESS) {
        ERROR_LOG("Cleanup failed for %s with error code %d", operation, static_cast<int32_t>(error));
        result = -1;
    }
}

void Cleanup(const Resources& resources, int32_t& result)
{
    // Wait for pending work and release resources in reverse order.
    if (resources.stream != nullptr) {
        RecordCleanup("aclrtSynchronizeStream", aclrtSynchronizeStream(resources.stream), result);
    }
    if (resources.withBackup != nullptr) {
        RecordCleanup("aclmdlRIDestroy(withBackup)", aclmdlRIDestroy(resources.withBackup), result);
    }
    if (resources.primaryOnly != nullptr) {
        RecordCleanup("aclmdlRIDestroy(primaryOnly)", aclmdlRIDestroy(resources.primaryOnly), result);
    }
    if (resources.stream != nullptr) {
        RecordCleanup("aclrtDestroyStream", aclrtDestroyStream(resources.stream), result);
    }
    if (resources.backup != nullptr) {
        RecordCleanup("aclrtFree(backup)", aclrtFree(resources.backup), result);
    }
    if (resources.primary != nullptr) {
        RecordCleanup("aclrtFree(primary)", aclrtFree(resources.primary), result);
    }
    if (resources.source != nullptr) {
        RecordCleanup("aclrtFree(source)", aclrtFree(resources.source), result);
    }
    if (resources.deviceSet) {
        RecordCleanup("aclrtResetDeviceForce", aclrtResetDeviceForce(DEVICE_ID), result);
    }
    if (resources.initialized) {
        RecordCleanup("aclFinalize", aclFinalize(), result);
    }
}
} // namespace

int32_t main()
{
    Resources resources;
    int32_t result = Run(resources);
    Cleanup(resources, result);
    if (result != 0) {
        return 1;
    }
    INFO_LOG("Graph task inspection and output verification passed");
    return 0;
}
