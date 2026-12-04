/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*
 * This sample demonstrates synchronous device-to-device memory copy from devPtrA to devPtrB.
 */

#include "acl/acl.h"
#include "kernel_func/kernel_ops.h"
#include "utils.h"
#include <cstdio>

int32_t main()
{
    CHECK_ERROR(aclInit(nullptr));
    int32_t deviceId = 0;
    CHECK_ERROR(aclrtSetDevice(deviceId));
    aclrtStream stream = nullptr;
    CHECK_ERROR(aclrtCreateStream(&stream));

    // Allocate memory on the device
    uint64_t size = 1 * 1024 * 1024;
    int* devPtrA;
    int* devPtrB;
    CHECK_ERROR(aclrtMalloc((void**)&devPtrA, size, ACL_MEM_MALLOC_HUGE_FIRST));
    INFO_LOG("Allocate memory on the device memory %p successfully", devPtrA);

    CHECK_ERROR(aclrtMalloc((void**)&devPtrB, size, ACL_MEM_MALLOC_HUGE_FIRST));
    INFO_LOG("Allocate memory on the device memory %p successfully", devPtrB);

    // Write the data to the virtual address devPtrA
    constexpr uint32_t blockDim = 1;
    int writeValue = 123;
    WriteDo(blockDim, stream, devPtrA, writeValue);
    CHECK_ERROR(aclrtSynchronizeStream(stream));
    INFO_LOG("Write the data %d to the virtual memory %p", writeValue, devPtrA);

    // Copy memory from address devPtrA to address devPtrB synchronously
    CHECK_ERROR(aclrtMemcpy(devPtrB, size, devPtrA, size, ACL_MEMCPY_DEVICE_TO_DEVICE));
    INFO_LOG("Copy memory from memory %p to memory %p", devPtrA, devPtrB);

    // Read the value at address devPtrB
    ReadDo(blockDim, stream, devPtrB);
    CHECK_ERROR(aclrtSynchronizeStream(stream));

    // Release resource of the device
    aclrtDestroyStreamForce(stream);
    aclrtFree(devPtrA);
    aclrtFree(devPtrB);
    aclrtResetDeviceForce(deviceId);
    aclFinalize();
    return 0;
}
