/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "acl/acl.h"
#include "utils.h"

namespace {
constexpr int32_t kDeviceId = 0;
// Match the shared add_custom kernel's block count and element count.
constexpr uint32_t kBlockDim = 8;
constexpr size_t kElementCount = kBlockDim * 2048U;
constexpr size_t kBufferBytes = kElementCount * sizeof(aclFloat16);

struct Batch {
    float left;
    float right;
};
constexpr Batch kBatches[] = {{1.0F, 2.0F}, {2.0F, 3.0F}};

struct MappedBuffer {
    void* host = nullptr;
    void* device = nullptr;
    bool registered = false;
};

struct Resources {
    bool initialized = false;
    bool deviceSet = false;
    bool launchPending = false;
    aclrtStream stream = nullptr;
    aclrtBinHandle binary = nullptr;
    aclrtFuncHandle function = nullptr;
    MappedBuffer left;
    MappedBuffer right;
    MappedBuffer output;
};

int32_t RegisterBuffer(MappedBuffer& buffer)
{
    CHECK_ERROR(aclrtMallocHost(&buffer.host, kBufferBytes));
    CHECK_ERROR(aclrtHostRegister(buffer.host, kBufferBytes, ACL_HOST_REGISTER_MAPPED, &buffer.device));
    buffer.registered = true;
    if (buffer.device == nullptr) {
        ERROR_LOG("Host memory registration did not return a Device mapping address.");
        return -1;
    }
    return 0;
}

int32_t Prepare(Resources& resources, const char* kernelPath)
{
    // Register the three buffers once, before either batch is submitted.
    CHECK_ERROR(aclInit(nullptr));
    resources.initialized = true;
    CHECK_ERROR(aclrtSetDevice(kDeviceId));
    resources.deviceSet = true;
    if (RegisterBuffer(resources.left) != 0 || RegisterBuffer(resources.right) != 0 ||
        RegisterBuffer(resources.output) != 0) {
        return -1;
    }
    CHECK_ERROR(aclrtCreateStream(&resources.stream));
    CHECK_ERROR(aclrtBinaryLoadFromFile(kernelPath, nullptr, &resources.binary));
    CHECK_ERROR(aclrtBinaryGetFunction(resources.binary, "add_custom", &resources.function));
    return 0;
}

int32_t RunBatch(Resources& resources, size_t batchIndex, const Batch& batch)
{
    auto* output = static_cast<aclFloat16*>(resources.output.host);
    std::fill_n(static_cast<aclFloat16*>(resources.left.host), kElementCount, aclFloatToFloat16(batch.left));
    std::fill_n(static_cast<aclFloat16*>(resources.right.host), kElementCount, aclFloatToFloat16(batch.right));
    std::fill_n(output, kElementCount, aclFloatToFloat16(0.0F));

    // The kernel reads and writes the mapped Host memory directly.
    void* args[] = {resources.left.device, resources.right.device, resources.output.device};
    resources.launchPending = true;
    CHECK_ERROR(aclrtLaunchKernelWithHostArgs(
        resources.function, kBlockDim, resources.stream, nullptr, args, sizeof(args), nullptr, 0U));
    CHECK_ERROR(aclrtSynchronizeStream(resources.stream));
    resources.launchPending = false;

    const float sum = batch.left + batch.right;
    const aclFloat16 expected = aclFloatToFloat16(sum);
    for (size_t i = 0; i < kElementCount; ++i) {
        if (output[i] != expected) {
            ERROR_LOG(
                "Batch %zu mismatch at element %zu: got 0x%04x, expected 0x%04x", batchIndex + 1, i,
                static_cast<unsigned int>(output[i]), static_cast<unsigned int>(expected));
            return -1;
        }
    }
    INFO_LOG(
        "Batch %zu: verified %zu FP16 results (%.1f + %.1f = %.1f).", batchIndex + 1, kElementCount, batch.left,
        batch.right, sum);
    return 0;
}

void RecordCleanup(const char* operation, aclError error, int32_t& result)
{
    if (error != ACL_SUCCESS) {
        ERROR_LOG("Cleanup failed: %s returned error code %d", operation, static_cast<int32_t>(error));
        result = -1;
    }
}

void ReleaseBuffer(const MappedBuffer& buffer, int32_t& result)
{
    if (buffer.registered) {
        const aclError error = aclrtHostUnregister(buffer.host);
        RecordCleanup("aclrtHostUnregister", error, result);
        if (error != ACL_SUCCESS) {
            return;
        }
    }
    if (buffer.host != nullptr) {
        RecordCleanup("aclrtFreeHost", aclrtFreeHost(buffer.host), result);
    }
}

void Cleanup(const Resources& resources, int32_t& result)
{
    if (resources.launchPending) {
        const aclError error = aclrtSynchronizeStream(resources.stream);
        RecordCleanup("aclrtSynchronizeStream", error, result);
        if (error != ACL_SUCCESS) {
            // Do not release resources that a running kernel may still access.
            return;
        }
    }
    if (resources.binary != nullptr) {
        RecordCleanup("aclrtBinaryUnLoad", aclrtBinaryUnLoad(resources.binary), result);
    }
    if (resources.stream != nullptr) {
        RecordCleanup("aclrtDestroyStream", aclrtDestroyStream(resources.stream), result);
    }
    ReleaseBuffer(resources.output, result);
    ReleaseBuffer(resources.right, result);
    ReleaseBuffer(resources.left, result);
    if (resources.deviceSet) {
        RecordCleanup("aclrtResetDevice", aclrtResetDevice(kDeviceId), result);
    }
    if (resources.initialized) {
        RecordCleanup("aclFinalize", aclFinalize(), result);
    }
}
} // namespace

int32_t main(int argc, char* argv[])
{
    if (argc != 2 || argv[1][0] != '/') {
        ERROR_LOG("Usage: %s <absolute kernel binary path>", argv[0]);
        return 1;
    }

    Resources resources;
    int32_t result = Prepare(resources, argv[1]);
    for (size_t i = 0; result == 0 && i < sizeof(kBatches) / sizeof(Batch); ++i) {
        result = RunBatch(resources, i, kBatches[i]);
    }
    Cleanup(resources, result);
    if (result != 0) {
        ERROR_LOG("Registered batch add sample failed.");
        return 1;
    }
    INFO_LOG("Both batches verified. Host buffers unregistered and released.");
    return 0;
}
