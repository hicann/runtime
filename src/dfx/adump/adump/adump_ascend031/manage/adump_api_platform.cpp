/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <atomic>
#include "acl_dump.h"
#include "log/adx_log.h"
#include "adump_api.h"
#include "dump_manager.h"

namespace Adx {
uint64_t g_chunk[RING_CHUNK_SIZE + MAX_TENSOR_NUM] = {0};
namespace {
std::atomic<uint64_t> g_writeIdx{0};
std::atomic<uint32_t> g_atomicIndex{0x2000};
} // namespace

void* AdumpGetSizeInfoAddr(uint32_t space, uint32_t& atomicIndex)
{
    if (space > MAX_TENSOR_NUM) {
        return nullptr;
    }

    atomicIndex = g_atomicIndex.fetch_add(1, std::memory_order_relaxed);
    auto nextWriteCursor = g_writeIdx.fetch_add(space);
    return g_chunk + (nextWriteCursor % RING_CHUNK_SIZE);
}

int32_t AdumpRegisterCallback(uint32_t moduleId, AdumpCallback enableFunc, AdumpCallback disableFunc)
{
    return DumpManager::Instance().RegisterCallback(moduleId, enableFunc, disableFunc);
}
} // namespace Adx

/**
 * @ingroup AscendCL
 * @brief Get dump path by dump type. DATA_DUMP/OVERFLOW_DUMP return the configured
 *        data dump path; exception dump types are not supported on this platform
 *        and return NULL.
 *
 * @retval path for success
 * @retval NULL for failed
 */
const char* acldumpGetPath(acldumpType dumpType)
{
    switch (dumpType) {
        case acldumpType::DATA_DUMP:
        case acldumpType::OVERFLOW_DUMP:
            return Adx::DumpManager::Instance().GetDataDumpPath();
        default:
            return nullptr;
    }
}

/**
 * @ingroup AscendCL
 * @brief Save custom exception info to the Exception Dump path. Not supported on this platform.
 * @retval ACL_ERROR_FAILURE Not supported.
 */
aclError acldumpSaveExceptionInfo(
    const char* fileName, const char* userTag, const acldumpTensorInfo* tensors, size_t tensorCount)
{
    UNUSED(fileName);
    UNUSED(userTag);
    UNUSED(tensors);
    UNUSED(tensorCount);
    return ACL_ERROR_FAILURE;
}

/**
 * @ingroup AscendCL
 * @brief Get the Exception Dump root path. Not supported on this platform.
 * @retval ACL_ERROR_FAILURE Not supported.
 */
aclError acldumpGetExceptionInfoPath(char* path, size_t maxLen)
{
    UNUSED(path);
    UNUSED(maxLen);
    return ACL_ERROR_FAILURE;
}
