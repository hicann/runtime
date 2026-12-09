/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <array>
#include <cstddef>
#include <cstdint>

#include "acl/acl.h"
#include "utils.h"

namespace {
constexpr char kKernelName[] = "CalibrateReadings";
constexpr int32_t kDeviceId = 0;
constexpr uint32_t kReadingCount = 1000U;
constexpr uint32_t kThreadsPerBlock = 128U;
constexpr uint32_t kBlockCount = (kReadingCount + kThreadsPerBlock - 1U) / kThreadsPerBlock;
constexpr int32_t kFirstReading = 1200;
constexpr int32_t kOffset = -17;
constexpr size_t kReadingBytes = kReadingCount * sizeof(int32_t);

using Readings = std::array<int32_t, kReadingCount>;

struct KernelArgs {
    const int32_t* input;
    int32_t* output;
    uint32_t count;
    int32_t offset;
};

// The contiguous Host buffer follows the kernel signature without padding.
static_assert(offsetof(KernelArgs, output) == sizeof(void*));
static_assert(offsetof(KernelArgs, count) == 2U * sizeof(void*));
static_assert(offsetof(KernelArgs, offset) == 2U * sizeof(void*) + sizeof(uint32_t));
static_assert(sizeof(KernelArgs) == 2U * sizeof(void*) + sizeof(uint32_t) + sizeof(int32_t));

struct RuntimeResources {
    bool initialized = false;
    bool deviceSet = false;
    aclrtBinHandle binary = nullptr;
    void* input = nullptr;
    void* arrayOutput = nullptr;
    void* hostOutput = nullptr;
    aclrtStream stream = nullptr;
};

int32_t InitializeRuntime(const char* kernelPath, RuntimeResources& resources)
{
    // Bind the device, load the kernel binary, and allocate the input and independent outputs.
    CHECK_ERROR(aclInit(nullptr));
    resources.initialized = true;
    CHECK_ERROR(aclrtSetDevice(kDeviceId));
    resources.deviceSet = true;
    CHECK_ERROR(aclrtBinaryLoadFromFile(kernelPath, nullptr, &resources.binary));
    CHECK_ERROR(aclrtMalloc(&resources.input, kReadingBytes, ACL_MEM_MALLOC_HUGE_FIRST));
    CHECK_ERROR(aclrtMalloc(&resources.arrayOutput, kReadingBytes, ACL_MEM_MALLOC_HUGE_FIRST));
    CHECK_ERROR(aclrtMalloc(&resources.hostOutput, kReadingBytes, ACL_MEM_MALLOC_HUGE_FIRST));
    CHECK_ERROR(aclrtCreateStream(&resources.stream));
    return 0;
}

int32_t LaunchCalibration(const Readings& input, const RuntimeResources& resources)
{
    // Upload the readings and clear both outputs so that any unwritten element fails verification.
    CHECK_ERROR(aclrtMemcpy(resources.input, kReadingBytes, input.data(), kReadingBytes, ACL_MEMCPY_HOST_TO_DEVICE));
    CHECK_ERROR(aclrtMemset(resources.arrayOutput, kReadingBytes, 0, kReadingBytes));
    CHECK_ERROR(aclrtMemset(resources.hostOutput, kReadingBytes, 0, kReadingBytes));
    aclrtFuncHandle function = nullptr;
    CHECK_ERROR(aclrtBinaryGetFunction(resources.binary, kKernelName, &function));
    const dim3 gridDim(kBlockCount, 1U, 1U);
    const dim3 blockDim(kThreadsPerBlock, 1U, 1U);

    // Launch with an array of Host addresses, one for each parameter value.
    KernelArgs arrayArgs{
        static_cast<const int32_t*>(resources.input), static_cast<int32_t*>(resources.arrayOutput), kReadingCount,
        kOffset};
    void* args[] = {&arrayArgs.input, &arrayArgs.output, &arrayArgs.count, &arrayArgs.offset};
    CHECK_ERROR(aclrtLaunchSIMTKernelWithArgsArray(function, gridDim, blockDim, 0, resources.stream, nullptr, args));

    // Launch the same kernel with a contiguous Host argument buffer. The Device pointers need no placeholders.
    KernelArgs hostArgs{
        static_cast<const int32_t*>(resources.input), static_cast<int32_t*>(resources.hostOutput), kReadingCount,
        kOffset};
    CHECK_ERROR(aclrtLaunchSIMTKernelWithHostArgs(
        function, gridDim, blockDim, 0, resources.stream, nullptr, &hostArgs, sizeof(hostArgs), nullptr, 0));
    CHECK_ERROR(aclrtSynchronizeStream(resources.stream));
    return 0;
}

int32_t VerifyReadings(const char* launchMethod, const void* deviceOutput, const Readings& input)
{
    // Compare every reading against the Host reference.
    Readings actual{};
    CHECK_ERROR(aclrtMemcpy(actual.data(), kReadingBytes, deviceOutput, kReadingBytes, ACL_MEMCPY_DEVICE_TO_HOST));
    for (uint32_t index = 0; index < kReadingCount; ++index) {
        const int32_t expected = input[index] + kOffset;
        if (actual[index] != expected) {
            ERROR_LOG("%s: reading %u is %d, expected %d.", launchMethod, index, actual[index], expected);
            return -1;
        }
    }
    return 0;
}

int32_t RunCalibration(const char* kernelPath, RuntimeResources& resources)
{
    if (InitializeRuntime(kernelPath, resources) != 0) {
        return -1;
    }
    Readings input{};
    for (uint32_t index = 0; index < kReadingCount; ++index) {
        input[index] = kFirstReading + static_cast<int32_t>(index);
    }
    if (LaunchCalibration(input, resources) != 0) {
        return -1;
    }
    if (VerifyReadings("aclrtLaunchSIMTKernelWithArgsArray", resources.arrayOutput, input) != 0) {
        return -1;
    }
    return VerifyReadings("aclrtLaunchSIMTKernelWithHostArgs", resources.hostOutput, input);
}

void RecordCleanupError(const char* operation, aclError error, int32_t& result)
{
    if (error != ACL_SUCCESS) {
        ERROR_LOG("%s failed, error code %d.", operation, static_cast<int32_t>(error));
        if (result == 0) {
            result = -1;
        }
    }
}

int32_t ReleaseResources(const RuntimeResources& resources, int32_t result)
{
    // Wait for any previously queued kernel on failure, then release resources in reverse order.
    if (resources.stream != nullptr) {
        if (result != 0) {
            RecordCleanupError("aclrtSynchronizeStream", aclrtSynchronizeStream(resources.stream), result);
        }
        RecordCleanupError("aclrtDestroyStreamForce", aclrtDestroyStreamForce(resources.stream), result);
    }
    if (resources.hostOutput != nullptr) {
        RecordCleanupError("aclrtFree(hostOutput)", aclrtFree(resources.hostOutput), result);
    }
    if (resources.arrayOutput != nullptr) {
        RecordCleanupError("aclrtFree(arrayOutput)", aclrtFree(resources.arrayOutput), result);
    }
    if (resources.input != nullptr) {
        RecordCleanupError("aclrtFree(input)", aclrtFree(resources.input), result);
    }
    if (resources.binary != nullptr) {
        RecordCleanupError("aclrtBinaryUnLoad", aclrtBinaryUnLoad(resources.binary), result);
    }
    if (resources.deviceSet) {
        RecordCleanupError("aclrtResetDeviceForce", aclrtResetDeviceForce(kDeviceId), result);
    }
    if (resources.initialized) {
        RecordCleanupError("aclFinalize", aclFinalize(), result);
    }
    return result;
}
} // namespace

int32_t main(int32_t argc, char* argv[])
{
    if (argc != 2) {
        ERROR_LOG("Usage: %s <absolute_kernel_binary_path>", argv[0]);
        return -1;
    }
    RuntimeResources resources;
    const int32_t result = RunCalibration(argv[1], resources);
    if (ReleaseResources(resources, result) != 0) {
        return -1;
    }
    INFO_LOG("Both SIMT launch methods verified %u calibrated readings.", kReadingCount);
    return 0;
}
