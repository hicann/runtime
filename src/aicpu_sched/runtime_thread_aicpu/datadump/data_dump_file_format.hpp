/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef RUNTIME_THREAD_AICPU_DATA_DUMP_FILE_FORMAT_HPP
#define RUNTIME_THREAD_AICPU_DATA_DUMP_FILE_FORMAT_HPP

#include <cstdint>

namespace cce {
namespace runtime_thread_aicpu {
namespace datadump {
namespace file_format {

constexpr uint32_t VERSION = 0U;
constexpr uint32_t MAGIC = 0x5A5A5A5AU;

enum class DescriptorType : uint32_t {
    INPUT = 4U,
    OUTPUT = 5U,
};

enum class TensorFieldType : uint32_t {
    SHAPE = 0U,
    ORIGINAL_SHAPE = 1U,
    ORIGINAL_NAME = 2U,
};

// Data type values consumed by the Nano dump file parser.
enum class DataType : int32_t {
    DT_FLOAT = 0,
    DT_FLOAT16 = 1,
    DT_INT8 = 2,
    DT_INT32 = 3,
    DT_UINT8 = 4,
    DT_INT16 = 6,
    DT_UINT16 = 7,
    DT_UINT32 = 8,
    DT_INT64 = 9,
    DT_UINT64 = 10,
    DT_DOUBLE = 11,
    DT_BOOL = 12,
    DT_STRING = 13,
    DT_DUAL_SUB_INT8 = 14,
    DT_DUAL_SUB_UINT8 = 15,
    DT_COMPLEX64 = 16,
    DT_COMPLEX128 = 17,
    DT_QINT8 = 18,
    DT_QINT16 = 19,
    DT_QINT32 = 20,
    DT_QUINT8 = 21,
    DT_QUINT16 = 22,
    DT_RESOURCE = 23,
    DT_STRING_REF = 24,
    DT_DUAL = 25,
    DT_VARIANT = 26,
    DT_BF16 = 27,
    DT_UNDEFINED = 28,
    DT_INT4 = 29,
    DT_UINT1 = 30,
    DT_INT2 = 31,
    DT_UINT2 = 32,
    DT_MAX = 33,
};

#pragma pack(push, 1)

struct TlvHeader {
    uint32_t type;
    uint32_t length;
};

struct ListPrefix {
    uint32_t count;
};

struct InputDescPrefix {
    int32_t dataType;
    int32_t format;
    int32_t addressType;
    uint64_t address;
    uint64_t offset;
    uint64_t size;
    uint32_t nestedLength;
};

struct OutputDescPrefix {
    int32_t dataType;
    int32_t format;
    int32_t addressType;
    int32_t originalIndex;
    int32_t originalDataType;
    int32_t originalFormat;
    uint64_t address;
    uint64_t offset;
    uint64_t size;
    uint32_t nestedLength;
};

#pragma pack(pop)

static_assert(sizeof(TlvHeader) == 8U, "DataDump file TLV header layout changed");
static_assert(sizeof(ListPrefix) == 4U, "DataDump file list prefix layout changed");
static_assert(sizeof(InputDescPrefix) == 40U, "DataDump file input prefix layout changed");
static_assert(sizeof(OutputDescPrefix) == 52U, "DataDump file output prefix layout changed");

} // namespace file_format
} // namespace datadump
} // namespace runtime_thread_aicpu
} // namespace cce

#endif
