/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef RUNTIME_THREAD_AICPU_DATA_DUMP_FILE_ENCODER_HPP
#define RUNTIME_THREAD_AICPU_DATA_DUMP_FILE_ENCODER_HPP

#include <cstdint>
#include <vector>

#include "aicpu_sched/runtime_thread_aicpu_plugin.h"
#include "data_dump_file_format.hpp"
#include "data_dump_types.hpp"

namespace cce {
namespace runtime_thread_aicpu {
namespace datadump {

constexpr uint32_t DATA_DUMP_FILE_MAGIC = file_format::MAGIC;
constexpr uint32_t DATA_DUMP_FILE_VERSION = file_format::VERSION;

struct DataDumpFileDescriptors {
    std::vector<uint8_t> inputs;
    std::vector<uint8_t> outputs;
};

RuntimeThreadAicpuStatus EncodeDataDumpFileDescriptors(
    const OpDumpInfo& op, const std::vector<uint64_t>& inputAddresses, const std::vector<uint64_t>& outputAddresses,
    DataDumpFileDescriptors& descriptors);

} // namespace datadump
} // namespace runtime_thread_aicpu
} // namespace cce

#endif
