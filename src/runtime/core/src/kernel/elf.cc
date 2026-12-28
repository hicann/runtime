/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "enum_desc.hpp"
#include "elf.hpp"
#include "common/api_enum_log.hpp"
#include <cstdlib>
#include "securec.h"
#include "logger.hpp"
#include "error_message_manage.hpp"
#include "runtime.hpp"
#include "context.hpp"
#include "driver.hpp"
#include "fatbin_arch_map.hpp"

namespace {
constexpr int32_t ELF_SUCCESS = 0;
constexpr int32_t ELF_FAIL = 1;
const std::string ELF_SECTION_DATA = ".data";
const std::string ELF_SECTION_PREFIX_ASCEND_META = ".ascend.meta.";
const std::string ELF_SECTION_ASCEND_META = ".ascend.meta";
const std::string ELF_SECTION_ASCEND_STACK_SIZE_RECORD = ".ascend.stack.size.record";
const std::string ELF_SECTION_MIX_KERNEL_AIV = "_mix_aiv";
const std::string ELF_SECTION_MIX_KERNEL_AIC = "_mix_aic";

bool ShouldInitSimdAssertFifo(const uint32_t metaFlag)
{
    if ((metaFlag & KERNEL_ASSERT_PRINT_FIFO_ADDR_BIT) == 0U) {
        return false;
    }
    // SIMD ASSERT 与 SIMD PRINT 共用 FIFO，SIMT PRINT 使用独立的 FIFO。
    if ((metaFlag & KERNEL_PRINT_FIFO_ADDR_BIT) != 0U) {
        return false;
    }
    return true;
}

static const char_t* g_functionMetaTypeStr[] = {
    "RT_FUNCTION_TYPE_INVALID",                  // 0
    "RT_FUNCTION_TYPE_KERNEL_TYPE",              // 1
    "RT_FUNCTION_TYPE_CROSS_CORE",               // 2
    "RT_FUNCTION_TYPE_MIX_TASK_RATION",          // 3
    "RT_FUNCTION_TYPE_DFX_TYPE",                 // 4
    "RT_FUNCTION_TYPE_DFX_ARG_INFO",             // 5
    "RT_FUNCTION_TYPE_L0_EXCEPTION_DFX_IS_TIK",  // 6
    "RT_FUNCTION_TYPE_COMPILER_ALLOC_UB_SIZE",   // 7
    "RT_FUNCTION_TYPE_SU_STACK_SIZE",            // 8
    "RT_FUNCTION_TYPE_SIMT_WARP_STACK_SIZE",     // 9
    "RT_FUNCTION_TYPE_SIMT_DVG_WARP_STACK_SIZE", // 10
    "RT_FUNCTION_TYPE_EARLY_START_ENABLE",       // 11
    "RT_FUNCTION_TYPE_AIV_TYPE_FLAG",            // 12
    "RT_FUNCTION_TYPE_DETERMINISTIC_INFO",       // 13
    "RT_FUNCTION_TYPE_FUNCTION_ENTRY_INFO",      // 14
    "RT_FUNCTION_TYPE_BLOCK_DIM_INFO",           // 15
    "RT_FUNCTION_TYPE_PARAM_SUMMARY",            // 16
    "RT_FUNCTION_TYPE_PARAM_INFO",               // 17
    "RT_FUNCTION_TYPE_SCHED_MODE_INFO",          // 18
    "unknown(19)",                               // 19
    "unknown(20)",                               // 20
    "RT_FUNCTION_TYPE_COMPAT_MODE",              // 21
};

static std::string GetFunctionMetaTypeStr(const uint16_t type)
{
    if ((type == 0U) || (type > RT_FUNCTION_TYPE_COMPAT_MODE)) {
        return "unknown(" + std::to_string(type) + ")";
    }
    return g_functionMetaTypeStr[type];
}
} // namespace

namespace cce {
namespace runtime {
static int32_t GetFileHeader(rtElfData* const elfData);
static __THREAD_LOCAL__ uint64_t (*GetByte)(const uint8_t[], const int32_t) = nullptr;

bool IsFatBinary(const void* const data, const uint64_t length)
{
    static const uint8_t magic[] = {'f', 'a', 't', 'b', 'i', 'n'};
    return (length >= sizeof(magic)) && (memcmp(data, magic, sizeof(magic)) == 0);
}

rtError_t GetElfFromFatBinary(const void*& data, uint64_t& length)
{
    COND_RETURN_AND_MSG_OUTER(
        length < sizeof(FatBinaryHeader), RT_ERROR_INVALID_VALUE, ErrorCode::EE1014,
        "Fatbin data is shorter than its header");
    const FatBinaryHeader& fatHeader = *RtPtrToPtr<const FatBinaryHeader*>(data);
    COND_RETURN_AND_MSG_OUTER(
        fatHeader.size > length - sizeof(fatHeader), RT_ERROR_INVALID_VALUE, ErrorCode::EE1014,
        RtFmtMsg(
            "Fatbin payload size exceeds the input buffer length, payloadSize=%" PRIu64 ", availableSize=%" PRIu64,
            fatHeader.size, length - sizeof(fatHeader)));
    DevProperties props{};
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    const rtError_t error = GET_DEV_PROPERTIES(chipType, props);
    ERROR_RETURN(error, "Get device properties for fatbin failed, ret=%#x.", error);
    const uint32_t targetArch = GetFatbinArch(props.npuArch);
    COND_RETURN_AND_MSG_OUTER(
        targetArch == 0U, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006, "Loading an operator binary",
        RtFmtMsg("NPU architecture %" PRId64, props.npuArch),
        "The NPU architecture has no fatbin architecture mapping");

    const uint8_t* entry = static_cast<const uint8_t*>(data) + sizeof(fatHeader);
    uint64_t remaining = fatHeader.size;
    while (remaining >= sizeof(DeviceElfHeader)) {
        const DeviceElfHeader& header = *RtPtrToPtr<const DeviceElfHeader*>(entry);
        COND_RETURN_AND_MSG_OUTER(
            (header.size != sizeof(header)) || (header.aligned_data_size > remaining - sizeof(header)),
            RT_ERROR_INVALID_VALUE, ErrorCode::EE1014,
            RtFmtMsg(
                "Invalid device ELF header or size in fatbin, offset=%" PRIu64 ", headerSize=%u, "
                "alignedDataSize=%" PRIu64 ", remaining=%" PRIu64,
                fatHeader.size - remaining + sizeof(fatHeader), header.size, header.aligned_data_size, remaining));
        if (header.sm_arch == targetArch) {
            const uint8_t* const elf = entry + header.size;
            COND_RETURN_AND_MSG_OUTER(
                (header.aligned_data_size < sizeof(Elf64_External_Ehdr)) || (elf[0] != 0x7FU) || (elf[1] != 'E') ||
                    (elf[2] != 'L') || (elf[3] != 'F') || (elf[EI_CLASS] != ELFCLASS64),
                RT_ERROR_INVALID_VALUE, ErrorCode::EE1014,
                RtFmtMsg(
                    "Invalid ELF64 payload size or magic in fatbin, entryOffset=%" PRIu64 ", alignedDataSize=%" PRIu64
                    ", entryArch=%#x",
                    fatHeader.size - remaining + sizeof(fatHeader), header.aligned_data_size, header.sm_arch));
            data = elf;
            length = header.aligned_data_size;
            return RT_ERROR_NONE;
        }
        const uint64_t entrySize = static_cast<uint64_t>(header.size) + header.aligned_data_size;
        entry += entrySize;
        remaining -= entrySize;
    }
    RT_LOG_OUTER_MSG_IMPL(
        ErrorCode::EE1014,
        RtFmtMsg(
            "%s, remaining=%" PRIu64 ", npuArch=%" PRId64 ", targetArch=%#x",
            (remaining == 0ULL) ? "No matching ELF found in fatbin" : "Truncated device ELF header in fatbin",
            remaining, props.npuArch, targetArch));
    return RT_ERROR_INVALID_VALUE;
}

uint64_t ByteGetBigEndian(const uint8_t field[], const int32_t size)
{
    uint64_t ret = 0UL;

    switch (size) {
        case 1:
            ret = static_cast<uint64_t>(*field);
            break;
        case 2:
            ret = (static_cast<uint64_t>(field[1U])) | ((static_cast<uint64_t>(field[0U])) << 8U); // shift 8 bit
            break;
        case 3:
            ret = (static_cast<uint64_t>(field[2U])) | ((static_cast<uint64_t>(field[1U])) << 8U) |
                  ((static_cast<uint64_t>(field[0U])) << 16U);
            break;
        case 4:
            ret = (static_cast<uint64_t>(field[3U])) | ((static_cast<uint64_t>(field[2U])) << 8U) |
                  ((static_cast<uint64_t>(field[1U])) << 16U) | ((static_cast<uint64_t>(field[0U])) << 24U);
            break;
        case 5:
            ret = (static_cast<uint64_t>(field[4U])) | ((static_cast<uint64_t>(field[3U])) << 8U) |
                  ((static_cast<uint64_t>(field[2U])) << 16U) | ((static_cast<uint64_t>(field[1U])) << 24U) |
                  ((static_cast<uint64_t>(field[0U])) << 32U);
            break;
        case 6:
            ret = (static_cast<uint64_t>(field[5U])) | ((static_cast<uint64_t>(field[4U])) << 8U) |
                  ((static_cast<uint64_t>(field[3U])) << 16U) | ((static_cast<uint64_t>(field[2U])) << 24U) |
                  ((static_cast<uint64_t>(field[1U])) << 32U) | ((static_cast<uint64_t>(field[0U])) << 40U);
            break;
        case 7:
            ret = (static_cast<uint64_t>(field[6U])) | ((static_cast<uint64_t>(field[5U])) << 8U) |
                  ((static_cast<uint64_t>(field[4U])) << 16U) | ((static_cast<uint64_t>(field[3U])) << 24U) |
                  ((static_cast<uint64_t>(field[2U])) << 32U) | ((static_cast<uint64_t>(field[1U])) << 40U) |
                  ((static_cast<uint64_t>(field[0U])) << 48U);
            break;
        case 8:
            ret = (static_cast<uint64_t>(field[7U])) | ((static_cast<uint64_t>(field[6U])) << 8U) |
                  ((static_cast<uint64_t>(field[5U])) << 16U) | ((static_cast<uint64_t>(field[4U])) << 24U) |
                  ((static_cast<uint64_t>(field[3U])) << 32U) | ((static_cast<uint64_t>(field[2U])) << 40U) |
                  ((static_cast<uint64_t>(field[1U])) << 48U) | ((static_cast<uint64_t>(field[0U])) << 56U);
            break;
        default:
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "ByteGetBigEndian failed because value %d for size is invalid.", size);
            break;
    }

    return ret;
}

uint64_t ByteGetLittleEndian(const uint8_t field[], const int32_t size)
{
    uint64_t ret = 0UL;

    switch (size) {
        case 1:
            ret = static_cast<uint64_t>(*field);
            break;
        case 2:
            ret = (static_cast<uint64_t>(field[0U])) | ((static_cast<uint64_t>(field[1U])) << 8U); // shift 8 bit
            break;
        case 3:
            ret = (static_cast<uint64_t>(field[0U])) | ((static_cast<uint64_t>(field[1U])) << 8U) |
                  ((static_cast<uint64_t>(field[2U])) << 16U);
            break;
        case 4:
            ret = (static_cast<uint64_t>(field[0U])) | ((static_cast<uint64_t>(field[1U])) << 8U) |
                  ((static_cast<uint64_t>(field[2U])) << 16U) | ((static_cast<uint64_t>(field[3U])) << 24U);
            break;
        case 5:
            ret = (static_cast<uint64_t>(field[0U])) | ((static_cast<uint64_t>(field[1U])) << 8U) |
                  ((static_cast<uint64_t>(field[2U])) << 16U) | ((static_cast<uint64_t>(field[3U])) << 24U) |
                  ((static_cast<uint64_t>(field[4U])) << 32U);
            break;
        case 6: /* Fall through.  */
            ret = (static_cast<uint64_t>(field[0U])) | ((static_cast<uint64_t>(field[1U])) << 8U) |
                  ((static_cast<uint64_t>(field[2U])) << 16U) | ((static_cast<uint64_t>(field[3U])) << 24U) |
                  ((static_cast<uint64_t>(field[4U])) << 32U) | ((static_cast<uint64_t>(field[5U])) << 40U);
            break;
        case 7:
            ret = (static_cast<uint64_t>(field[0U])) | ((static_cast<uint64_t>(field[1U])) << 8U) |
                  ((static_cast<uint64_t>(field[2U])) << 16U) | ((static_cast<uint64_t>(field[3U])) << 24U) |
                  ((static_cast<uint64_t>(field[4U])) << 32U) | ((static_cast<uint64_t>(field[5U])) << 40U) |
                  ((static_cast<uint64_t>(field[6U])) << 48U);
            break;
        case 8:
            ret = (static_cast<uint64_t>(field[0U])) | ((static_cast<uint64_t>(field[1U])) << 8U) |
                  ((static_cast<uint64_t>(field[2U])) << 16U) | ((static_cast<uint64_t>(field[3U])) << 24U) |
                  ((static_cast<uint64_t>(field[4U])) << 32U) | ((static_cast<uint64_t>(field[5U])) << 40U) |
                  ((static_cast<uint64_t>(field[6U])) << 48U) | ((static_cast<uint64_t>(field[7U])) << 56U);
            break;
        default:
            RT_LOG_INNER_MSG(RT_LOG_ERROR, "ByteGetLittleEndian failed because value %d for size is invalid.", size);
            break;
    }

    return ret;
}

std::unique_ptr<char_t[]> GetStringTableCopy(const char_t* const src, const uint64_t size)
{
    /* Check for overflow. */
    if (size > ((~(static_cast<uint64_t>(0)) - 1ULL))) {
        return nullptr;
    }

    /* + 1 so that we can '\0' terminate invalid string table sections.  */
    std::unique_ptr<char_t[]> strTbl(new (std::nothrow) char_t[size + 1UL]);
    if (strTbl == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, size + 1UL, "new");
        return nullptr;
    }

    char_t* const stringTbl = strTbl.get();
    stringTbl[size] = '\0';
    const errno_t ret = memcpy_s(stringTbl, size, src, size);
    if (ret != EOK) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR,
            "memcpy_s failed for string table, dest=%p, dest_max=%" PRIu64 ", src=%p, count=%" PRIu64 ", retCode=%d.",
            stringTbl, size, src, size, ret);
        return nullptr;
    }
    return strTbl;
}

int32_t Get64bitSectionHeaders(rtElfData* const elfData)
{
    if (elfData == nullptr) {
        return ELF_FAIL;
    }
    Elf64_External_Shdr* shdrs = nullptr;
    Elf_Internal_Shdr* internalShdrs = nullptr;
    uint32_t i;
    const uint32_t size = elfData->elf_header.e_shentsize;
    const uint32_t num = elfData->elf_header.e_shnum;

    if ((elfData->elf_header.e_shstrndx != static_cast<uint32_t>(SHN_UNDEF)) &&
        (elfData->elf_header.e_shstrndx >= num)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014, "The value " + std::to_string(elfData->elf_header.e_shstrndx) +
                                   " of e_shstrndx in the operator binary ELF file header is invalid. The valid value "
                                   "range is [0, " +
                                   std::to_string(num) + "), or SHN_UNDEF");
        return ELF_FAIL;
    }

    /* Cope with unexpected section header sizes.  */
    if ((size == 0U) || (num == 0U) || (num > ((~(static_cast<uint64_t>(0))) / size))) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014, "The value " + std::to_string(size) + " of e_shentsize or the value " +
                                   std::to_string(num) +
                                   " of e_shnum in the operator binary ELF file header is incorrect. The expected "
                                   "value complies with the following rule: "
                                   "both e_shentsize and e_shnum are not 0, and the product of the values of e_shnum "
                                   "and e_shentsize cannot be greater than the maximum value of uint64_t");
        return ELF_FAIL;
    }

    if (size != sizeof(*shdrs)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014, "The value " + std::to_string(size) +
                                   " of e_shentsize in the operator binary ELF file header must be equal to the size " +
                                   std::to_string(sizeof(*shdrs)) + " of the ELF section header");
        return ELF_FAIL;
    }

    shdrs = RtPtrToPtr<Elf64_External_Shdr*>(elfData->obj_ptr_origin + elfData->elf_header.e_shoff);
    if (shdrs == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014, "The ELF section header address in the operator binary ELF file header cannot be empty");
        return ELF_FAIL;
    }

    elfData->section_headers = new (std::nothrow) Elf_Internal_Shdr[num];
    if (elfData->section_headers == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(Elf_Internal_Shdr) * num, "new");
        return ELF_FAIL;
    }

    internalShdrs = elfData->section_headers;
    for (i = 0U; (i < num) && (GetByte != nullptr); i++) {
        const uint64_t objOffset = RtPtrToValue(shdrs + (i + 1)) - RtPtrToValue(elfData->obj_ptr_origin);
        if (objOffset > elfData->obj_size) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1014,
                RtFmtMsg(
                    "The end offset of section header %u (%" PRIu64 " bytes) exceeds the ELF object size "
                    "(%" PRIu64 " bytes)",
                    i, objOffset, elfData->obj_size));
            return ELF_FAIL;
        }

        internalShdrs->sh_name = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(shdrs[i].sh_name), 4));
        internalShdrs->sh_type = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(shdrs[i].sh_type), 4));
        internalShdrs->sh_flags = GetByte(static_cast<const uint8_t*>(shdrs[i].sh_flags), 8);
        internalShdrs->sh_addr = GetByte(static_cast<const uint8_t*>(shdrs[i].sh_addr), 8);
        internalShdrs->sh_size = GetByte(static_cast<const uint8_t*>(shdrs[i].sh_size), 8);
        internalShdrs->sh_entsize = GetByte(static_cast<const uint8_t*>(shdrs[i].sh_entsize), 8);
        internalShdrs->sh_link = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(shdrs[i].sh_link), 8));
        internalShdrs->sh_info = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(shdrs[i].sh_info), 8));
        internalShdrs->sh_offset = GetByte(static_cast<const uint8_t*>(shdrs[i].sh_offset), 8);
        internalShdrs->sh_addralign = GetByte(static_cast<const uint8_t*>(shdrs[i].sh_addralign), 8);
        if (internalShdrs->sh_link > num) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1014, "The value " + std::to_string(internalShdrs->sh_link) +
                                       " of sh_link in the section ranked " + std::to_string(i) +
                                       " is invalid. The valid value range is [0, " + std::to_string(num) + "]");
            return ELF_FAIL;
        }
        internalShdrs++;
    }

    return ELF_SUCCESS;
}

std::unique_ptr<Elf_Internal_Sym[]> Get64bitElfSymbols(
    const rtElfData* const elfData, const Elf_Internal_Shdr* const section, uint64_t* const numSymsReturn)
{
    if ((elfData == nullptr) || (section == nullptr) || (numSymsReturn == nullptr)) {
        return nullptr;
    }

    uint64_t number;
    Elf64_External_Sym* esyms = nullptr;
    Elf_Internal_Sym* psym = nullptr;
    uint32_t j;
    *numSymsReturn = 0UL;

    if (section->sh_size == 0ULL) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014, "The value 0 of section->sh_size is invalid. The valid value must be greater than 0");
        return nullptr;
    }

    /* Run some sanity checks first.  */
    if ((section->sh_entsize == 0ULL) || (section->sh_entsize > section->sh_size)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014, "The value " + std::to_string(section->sh_entsize) +
                                   " of section->sh_entsize is invalid. The valid value range is (0, " +
                                   std::to_string(section->sh_size) + "]");
        return nullptr;
    }
    number = section->sh_size / section->sh_entsize;

    if ((number * sizeof(Elf64_External_Sym)) > (section->sh_size + 1ULL)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014,
            "The value " + std::to_string(section->sh_size) +
                " of section->sh_size is invalid. The valid value must be greater than or equal to " +
                std::to_string(number * sizeof(Elf64_External_Sym) - 1));
        return nullptr;
    }

    esyms = RtPtrToPtr<Elf64_External_Sym*>(elfData->obj_ptr_origin + section->sh_offset);
    if (esyms == nullptr) {
        RT_LOG(RT_LOG_ERROR, "esyms is null");
        return nullptr;
    }

    std::unique_ptr<Elf_Internal_Sym[]> isyms(new (std::nothrow) Elf_Internal_Sym[number]);
    if (isyms == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(Elf_Internal_Sym) * number, "new");
        return nullptr;
    }

    psym = isyms.get();
    for (j = 0U; (j < number) && (GetByte != nullptr); j++) {
        const uint64_t objOffset = RtPtrToValue(esyms + (j + 1)) - RtPtrToValue(elfData->obj_ptr_origin);
        if (objOffset > elfData->obj_size) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1014,
                RtFmtMsg(
                    "The end offset of symbol table entry %u (%" PRIu64 " bytes) exceeds the ELF object size "
                    "(%" PRIu64 " bytes)",
                    j, objOffset, elfData->obj_size));
            return nullptr;
        }

        psym->st_name = GetByte(static_cast<const uint8_t*>(esyms[j].st_name), 4);
        psym->st_info = static_cast<uint8_t>(GetByte(static_cast<const uint8_t*>(esyms[j].st_info), 1));
        psym->st_other = static_cast<uint8_t>(GetByte(static_cast<const uint8_t*>(esyms[j].st_other), 1));
        psym->st_shndx = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(esyms[j].st_shndx), 2));
        psym->st_value = GetByte(static_cast<const uint8_t*>(esyms[j].st_value), 8);
        psym->st_size = GetByte(static_cast<const uint8_t*>(esyms[j].st_size), 8);
        psym->st_target_internal = 0U;
        psym++;
    }

    *numSymsReturn = number;

    return isyms;
}

static bool CheckKernelAttr(const Elf_Internal_Sym* const pSym)
{
    return (
        (ELF_ST_TYPE(pSym->st_info) == static_cast<uint32_t>(STT_FUNC)) &&
        (ELF_ST_BIND(pSym->st_info) == static_cast<uint32_t>(STB_GLOBAL)) &&
        (ELF_STV_TYPE(pSym->st_other) != static_cast<uint32_t>(STV_HIDDEN)) && (pSym->st_name != 0ULL));
}

static uint32_t GetSymbolName(
    const char_t* stringTab, const Elf_Internal_Sym* const psym, const uint64_t numSyms, rtElfData* const elfData)
{
    uint64_t si;
    const Elf_Internal_Sym* internalSym = psym;
    Runtime* rtInstance = Runtime::Instance();
    COND_RETURN_ERROR(rtInstance == nullptr, RT_ERROR_INSTANCE_NULL, "Runtime instance is null");
    if (stringTab == nullptr) {
        return RT_ERROR_NONE;
    }
    for (si = 0; si < numSyms; si++) {
        if (ELF_ST_TYPE(internalSym->st_info) == STT_OBJECT) {
            if (internalSym->st_shndx >= elfData->elf_header.e_shnum) {
                return RT_ERROR_NONE;
            }
            std::string symbol;
            (void)symbol.assign(stringTab + internalSym->st_name);
            char_t* src = elfData->obj_ptr_origin;
            Elf_Internal_Shdr* internalShdr = elfData->section_headers + internalSym->st_shndx;
            RT_LOG(
                RT_LOG_DEBUG, "st_name=%s, st_value=%llu, size=%llu, idx=%u", stringTab + internalSym->st_name,
                internalSym->st_value, internalSym->st_size, internalSym->st_shndx);
            rtInstance->ExeCallbackFillFunc(
                symbol,
                static_cast<void*>(src + internalSym->st_value + internalShdr->sh_offset - internalShdr->sh_addr),
                static_cast<uint32_t>(internalSym->st_size));
        }
        internalSym++;
    }
    return RT_ERROR_NONE;
}

rtError_t RefreshSymbolAddress(rtElfData* elfData)
{
    Runtime* rtInstance = Runtime::Instance();
    Context* const curCtx = rtInstance->CurrentContext();
    if (curCtx == nullptr) {
        return RT_ERROR_NONE;
    }
    const uint32_t drvDeviceId = static_cast<uint32_t>(curCtx->Device_()->Id_());
    Driver* const curDrv = curCtx->Device_()->Driver_();
    uint64_t sourceAddr = 0;
    if (((elfData->ascendMetaFlag & KERNEL_PRINT_FIFO_ADDR_BIT) != 0) &&
        (elfData->symbolAddr.g_sysPrintFifoSpace != nullptr)) {
        uint64_t* addr = elfData->symbolAddr.g_sysPrintFifoSpace;
        const rtError_t error = curCtx->Device_()->GetPrintFifoAddrAndCreateThread(&sourceAddr, PRINT_SIMD);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Get printf fifo space address failed.");
        *addr = sourceAddr;
        RT_LOG(RT_LOG_DEBUG, "Set global variable address in binary, g_sysPrintFifoSpace=%p, addr=%p", *addr, addr);
    }
    if (((elfData->ascendMetaFlag & KERNEL_FFTS_ADDR_BIT) != 0) && (elfData->symbolAddr.g_sysFftsAddr != nullptr)) {
        uint64_t* addr = elfData->symbolAddr.g_sysFftsAddr;
        uint32_t sourceAddrLen = 0;
        const rtError_t error = curDrv->GetC2cCtrlAddr(drvDeviceId, &sourceAddr, &sourceAddrLen);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Get ffts address failed.");
        *addr = sourceAddr;
        RT_LOG(RT_LOG_DEBUG, "Set global variable address in binary, g_sysFftsAddr=%p, addr=%p", *addr, addr);
    }
    if (((elfData->ascendMetaFlag & KERNEL_SYSTEM_RUN_CFG_ADDR_BIT) != 0) &&
        (elfData->symbolAddr.g_opL2CacheHintCfg != nullptr)) {
        uint64_t* addr = elfData->symbolAddr.g_opL2CacheHintCfg;
        const rtError_t error = curDrv->GetL2CacheOffset(drvDeviceId, &sourceAddr);
        // stars v2不支持该特性，但仍需处理其他符号。
        if (error != RT_ERROR_FEATURE_NOT_SUPPORT) {
            COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Get L2Cache address failed.");
            *addr = sourceAddr;
            RT_LOG(RT_LOG_DEBUG, "Set global variable address in binary, g_opL2CacheHintCfg=%p, addr=%p", *addr, addr);
        }
    }
    if (((elfData->ascendMetaFlag & KERNEL_SIMT_PRINT_FIFO_ADDR_BIT) != 0) &&
        (elfData->symbolAddr.g_sysSimtPrintFifoSpace != nullptr)) {
        uint64_t* addr = elfData->symbolAddr.g_sysSimtPrintFifoSpace;
        const rtError_t error = curCtx->Device_()->GetPrintFifoAddrAndCreateThread(&sourceAddr, PRINT_SIMT);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Get simt printf fifo space address failed.");
        *addr = sourceAddr;
        RT_LOG(RT_LOG_DEBUG, "Set global variable address in binary, g_sysSimtPrintFifoSpace=%p, addr=%p", *addr, addr);
    }
    if (ShouldInitSimdAssertFifo(elfData->ascendMetaFlag) && (elfData->symbolAddr.g_sysPrintFifoSpace != nullptr)) {
        uint64_t* addr = elfData->symbolAddr.g_sysPrintFifoSpace;
        const rtError_t error = curCtx->Device_()->GetPrintSimdAddress(&sourceAddr);
        COND_RETURN_ERROR_MSG_INNER(error != RT_ERROR_NONE, error, "Get printf fifo space address failed.");
        *addr = sourceAddr;
        RT_LOG(RT_LOG_DEBUG, "Set global variable address in binary, g_sysPrintFifoSpace=%p, addr=%p", *addr, addr);
    }

    if (((elfData->ascendMetaFlag & KERNEL_USER_BUFF_ADDR_BIT) != 0U) &&
        (elfData->symbolAddr.g_sysCV11CompatCV12WorkSpace != nullptr)) {
        uint64_t* addr = elfData->symbolAddr.g_sysCV11CompatCV12WorkSpace;
        sourceAddr = curCtx->Device_()->GetUserBufAddr();
        *addr = sourceAddr;
        RT_LOG(
            RT_LOG_DEBUG, "Set global variable address in binary, g_sysCV11CompatCV12WorkSpace=0x%" PRIx64 ", addr=%p",
            *addr, addr);
    }
    return RT_ERROR_NONE;
}

void SetSymbolAddress(
    const char_t* stringTab, const Elf_Internal_Sym* const psym, const uint64_t numSyms, rtElfData* const elfData)
{
    uint64_t si = 0;
    const Elf_Internal_Sym* internalSym = psym;

    for (si = 0; si < numSyms; si++) {
        if (ELF_ST_TYPE(internalSym->st_info) == STT_OBJECT) {
            if (internalSym->st_shndx >= elfData->elf_header.e_shnum) {
                return;
            }
            std::string symbol;
            (void)symbol.assign(stringTab + internalSym->st_name);
            char_t* src = elfData->obj_ptr_origin;
            Elf_Internal_Shdr* internalShdr = elfData->section_headers + internalSym->st_shndx;
            uint64_t* addr =
                RtPtrToPtr<uint64_t*>(src + internalSym->st_value + internalShdr->sh_offset - internalShdr->sh_addr);
            uint64_t offsetInCopiedContent = RtPtrToValue(addr) - RtPtrToValue(src) - elfData->text_offset;
            RT_LOG(
                RT_LOG_DEBUG,
                "STT_OBJECT symbol=%s, offset_in_copied=%llu, size=%llu, st_value=%llu, sh_offset=%llu, sh_addr=%llu, "
                "text_offset=%llu",
                symbol.c_str(), offsetInCopiedContent, internalSym->st_size, internalSym->st_value,
                internalShdr->sh_offset, internalShdr->sh_addr, elfData->text_offset);
            if (ELF_ST_BIND(internalSym->st_info) == static_cast<uint32_t>(STB_GLOBAL)) {
                elfData->globalSymbolMap[symbol] = {offsetInCopiedContent, internalSym->st_size};
            }
            if (((elfData->ascendMetaFlag & KERNEL_PRINT_FIFO_ADDR_BIT) != 0) && (symbol == "g_sysPrintFifoSpace")) {
                // 维侧空间地址
                elfData->symbolAddr.g_sysPrintFifoSpace = addr;
                RT_LOG(RT_LOG_DEBUG, "Parse Elf, &g_sysPrintFifoSpace=%p", addr);
            }
            if (((elfData->ascendMetaFlag & KERNEL_ASSERT_PRINT_FIFO_ADDR_BIT) != 0U) &&
                (symbol == "g_sysPrintFifoSpace")) {
                // assert和printf共用一个空间
                elfData->symbolAddr.g_sysPrintFifoSpace = addr;
                RT_LOG(RT_LOG_DEBUG, "Parse Elf, assert g_sysPrintFifoSpace addr=%p", addr);
            }
            if (((elfData->ascendMetaFlag & KERNEL_FFTS_ADDR_BIT) != 0) && (symbol == "g_sysFftsAddr")) {
                // FFTS 硬同步地址
                elfData->symbolAddr.g_sysFftsAddr = addr;
                RT_LOG(RT_LOG_DEBUG, "Parse Elf, &g_sysFftsAddr=%p", addr);
            }
            if (((elfData->ascendMetaFlag & KERNEL_SYSTEM_RUN_CFG_ADDR_BIT) != 0) && (symbol == "g_opL2CacheHintCfg")) {
                // 双页表地址
                elfData->symbolAddr.g_opL2CacheHintCfg = addr;
                RT_LOG(RT_LOG_DEBUG, "Parse Elf, &g_opL2CacheHintCfg=%p", addr);
            }
            if (((elfData->ascendMetaFlag & KERNEL_SIMT_PRINT_FIFO_ADDR_BIT) != 0) &&
                (symbol == "g_sysSimtPrintFifoSpace")) {
                // SIMT维侧空间地址
                elfData->symbolAddr.g_sysSimtPrintFifoSpace = addr;
                RT_LOG(RT_LOG_DEBUG, "Parse Elf, &g_sysSimtPrintFifoSpace=%p", addr);
            }
            if (((elfData->ascendMetaFlag & KERNEL_USER_BUFF_ADDR_BIT) != 0U) &&
                (symbol == "g_sysCV11CompatCV12WorkSpace")) {
                // 用户缓冲区地址
                elfData->symbolAddr.g_sysCV11CompatCV12WorkSpace = addr;
                RT_LOG(RT_LOG_DEBUG, "Parse Elf, g_sysCV11CompatCV12WorkSpace=%p", addr);
            }
        }
        internalSym++;
    }
}

static uint32_t GetFuncNum(const Elf_Internal_Sym* const psym, const uint64_t numSyms)
{
    uint32_t si;
    uint32_t funcNum = 0U;

    const Elf_Internal_Sym* internalSym = psym;
    for (si = 0U; si < numSyms; si++) {
        if (ELF_ST_TYPE(internalSym->st_info) == static_cast<uint32_t>(STT_FUNC)) {
            funcNum++;
        }
        internalSym++;
    }

    return funcNum;
}

static void ElfParseKernelArgNum(const uint8_t* const buf, ElfKernelInfo* tlvInfo)
{
    ElfTlvHead* tlvHead = (ElfTlvHead*)buf;
    uint16_t tlvLength = static_cast<uint16_t>(
        GetByte(RtPtrToPtr<const uint8_t*>(&(tlvHead->length)), static_cast<int32_t>(sizeof(uint16_t))));
    if (tlvLength == 0U) {
        return;
    }

    const uint8_t* curBuf = buf + sizeof(ElfTlvHead);
    uint16_t remainLen = tlvLength - static_cast<uint16_t>(sizeof(ElfTlvHead));

    uint16_t tlvType;
    uint16_t argNum = 1U; // reserve for overflow
    while (remainLen > sizeof(ElfTlvHead)) {
        tlvHead = (ElfTlvHead*)curBuf;
        // Attention: this is special, should use ByteGetBigEndian, do not use GetByte
        tlvType = static_cast<uint16_t>(
            ByteGetBigEndian(RtPtrToPtr<const uint8_t*>(&(tlvHead->type)), static_cast<int32_t>(sizeof(uint16_t))));
        tlvLength = static_cast<uint16_t>(
            ByteGetBigEndian(RtPtrToPtr<const uint8_t*>(&(tlvHead->length)), static_cast<int32_t>(sizeof(uint16_t))));
        tlvLength *= 8U; // this is special

        if ((sizeof(ElfTlvHead) + tlvLength) > remainLen) {
            break;
        }

        if (tlvType == static_cast<uint16_t>(RT_FUNCTION_TYPE_DFX_ARG_INFO)) {
            argNum++;
        }
        curBuf = curBuf + sizeof(ElfTlvHead) + tlvLength;
        remainLen = remainLen - static_cast<uint16_t>(sizeof(ElfTlvHead) + tlvLength);
    }

    tlvInfo->userArgsNum = argNum;
}

static void SetMetaFlag(rtElfData* const elfData, uint32_t type)
{
    // 校验保证位操作在合法范围，32位表示u32左移位数上限
    COND_RETURN_VOID((type == 0U || type > 32U), "Invalid elf binary addr type=%u!", type);

    RT_LOG(RT_LOG_INFO, "Set elf binary addr type=%u", type);
    const uint32_t bit = (1U << (type - 1U));
    elfData->ascendMetaFlag |= bit;
}

static void ElfParseBinaryTlvInfo(rtElfData* const elfData, uint16_t tlvType, const uint8_t* buf)
{
    const ElfBinaryAddrInfo* addrInfo = nullptr;
    uint32_t type = 0;

    switch (static_cast<uint32_t>(tlvType)) {
        case RT_BINARY_TYPE_BIN_VERSION:
            break;
        case RT_BINARY_TYPE_RUNTIME_IMPLICIT_INFO:
            addrInfo = RtPtrToPtr<const ElfBinaryAddrInfo*>(buf);
            type = addrInfo->type;
            SetMetaFlag(elfData, type);
            break;
        case RT_BINARY_TYPE_ICACHE_PRELOAD_FLAG: {
            const ElfBinaryMetaIcachePreloadFlag* flagInfo = RtPtrToPtr<const ElfBinaryMetaIcachePreloadFlag*>(buf);
            const uint16_t preloadFlag = static_cast<uint16_t>(GetByte(
                RtPtrToPtr<const uint8_t*>(&(flagInfo->icachePreloadFlag)), sizeof(flagInfo->icachePreloadFlag)));
            if (preloadFlag == 1U) {
                elfData->icachePreloadFlag = 1U;
            }
            RT_LOG(RT_LOG_DEBUG, "Set icache preload flag=%u", preloadFlag);
            break;
        }
        default:
            break;
    }
}

static void ElfParseParamSummary(const uint8_t* buf, ElfKernelInfo* tlvInfo)
{
    const ElfParamSummary* paramSummary = RtPtrToPtr<const ElfParamSummary*>(buf);
    tlvInfo->paramCount =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramSummary->paraNums)), sizeof(uint32_t)));
    tlvInfo->paramTotalSize = GetByte(RtPtrToPtr<const uint8_t*>(&(paramSummary->paramTotalSize)), sizeof(uint64_t));
    tlvInfo->hasParamSummary = true;
    RT_LOG(RT_LOG_INFO, "paramCount=%u, paramTotalSize=%llu bytes.", tlvInfo->paramCount, tlvInfo->paramTotalSize);
}

static void ElfParseParamInfo(const uint8_t* buf, ElfKernelInfo* tlvInfo)
{
    const ElfParamInfo* paramInfo = RtPtrToPtr<const ElfParamInfo*>(buf);

    ElfParamInfo info{};
    info.head.type =
        static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->head.type)), sizeof(uint16_t)));
    info.head.length =
        static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->head.length)), sizeof(uint16_t)));
    info.info.index =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.index)), sizeof(uint32_t)));
    info.info.ordinal =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.ordinal)), sizeof(uint32_t)));
    info.info.offset =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.offset)), sizeof(uint32_t)));
    info.info.size =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.size)), sizeof(uint32_t)));
    info.info.align =
        static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.align)), sizeof(uint16_t)));
    info.info.paramType =
        static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.paramType)), sizeof(uint16_t)));
    info.info.spaceIndex =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.spaceIndex)), sizeof(uint32_t)));
    info.info.spaceType =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.spaceType)), sizeof(uint32_t)));
    info.info.space =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.space)), sizeof(uint32_t)));
    info.info.resv =
        static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(paramInfo->info.resv)), sizeof(uint32_t)));

    tlvInfo->cachedParamInfos.push_back(info);
    RT_LOG(
        RT_LOG_DEBUG, "Cache param info: ordinal=%u, offset=%u, size=%u, align=%u, paramType=%u, spaceIndex=%u.",
        info.info.ordinal, info.info.offset, info.info.size, info.info.align, info.info.paramType,
        info.info.spaceIndex);
}

static rtError_t ElfParseTlvInfo(uint16_t tlvType, const uint8_t* buf, ElfKernelInfo* tlvInfo)
{
    const ElfFuncTypeInfo* typeInfo = nullptr;
    const ElfKernelSyncInfo* syncInfo = nullptr;
    const ElfTaskRationInfo* taskRationInfo = nullptr;
    const ElfKernelAivTypeInfo* aivTypeInfo = nullptr;
    const ElfKernelReportSzInfo* reportSzInfo = nullptr;
    const ElfKernelMinStackSizeInfo* minStackSizeInfo = nullptr;
    const ElfKernelEarlyStartInfo* earlyStartInfo = nullptr;
    const ElfKernelFunctionEntryInfo* functionEntryInfo = nullptr;
    const ElfKernelSchedModeInfo* schedModeInfo = nullptr;
    uint16_t tlvLength = 0U;

    switch (static_cast<int32_t>(tlvType)) {
        case RT_FUNCTION_TYPE_KERNEL_TYPE:
            typeInfo = RtPtrToPtr<const ElfFuncTypeInfo*>(buf);
            tlvInfo->funcType =
                static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(typeInfo->funcType)), sizeof(uint32_t)));
            break;
        case RT_FUNCTION_TYPE_CROSS_CORE:
            syncInfo = RtPtrToPtr<const ElfKernelSyncInfo*>(buf);
            tlvInfo->crossCoreSync = static_cast<uint32_t>(
                GetByte(RtPtrToPtr<const uint8_t*>(&(syncInfo->crossCoreSync)), sizeof(uint32_t)));
            break;
        case RT_FUNCTION_TYPE_MIX_TASK_RATION:
            taskRationInfo = RtPtrToPtr<const ElfTaskRationInfo*>(buf);
            tlvInfo->taskRation[0] = static_cast<uint16_t>(
                GetByte(RtPtrToPtr<const uint8_t*>(&(taskRationInfo->taskRation[0])), sizeof(uint16_t)));
            tlvInfo->taskRation[1] = static_cast<uint16_t>(
                GetByte(RtPtrToPtr<const uint8_t*>(&(taskRationInfo->taskRation[1])), sizeof(uint16_t)));
            break;
        case RT_FUNCTION_TYPE_DFX_TYPE:
            ElfParseKernelArgNum(buf, tlvInfo);
            break;
        case RT_FUNCTION_TYPE_AIV_TYPE_FLAG:
            aivTypeInfo = RtPtrToUnConstPtr<ElfKernelAivTypeInfo*>(RtPtrToPtr<const ElfKernelAivTypeInfo*>(buf));
            tlvInfo->kernelVfType =
                static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(aivTypeInfo->aivType)), sizeof(uint32_t)));
            RT_LOG(RT_LOG_INFO, "kernelVfType=%u", tlvInfo->kernelVfType);
            break;
        case RT_FUNCTION_TYPE_COMPILER_ALLOC_UB_SIZE:
            reportSzInfo = RtPtrToPtr<const ElfKernelReportSzInfo*>(buf);
            tlvInfo->shareMemSize = static_cast<uint32_t>(
                GetByte(RtPtrToPtr<const uint8_t*>(&(reportSzInfo->shareMemSize)), sizeof(uint32_t)));
            RT_LOG(RT_LOG_INFO, "shareMemSize=%u bytes.", tlvInfo->shareMemSize);
            break;
        case RT_FUNCTION_TYPE_SU_STACK_SIZE:
            minStackSizeInfo = RtPtrToPtr<const ElfKernelMinStackSizeInfo*>(buf);
            tlvLength = static_cast<uint16_t>(GetByte(
                RtPtrToPtr<const uint8_t*, const uint16_t*>(&(minStackSizeInfo->head.length)),
                static_cast<int32_t>(sizeof(uint16_t))));
            tlvInfo->minStackSize = static_cast<uint32_t>(
                GetByte(RtPtrToPtr<const uint8_t*, const uint32_t*>(&(minStackSizeInfo->minStackSize)), tlvLength));
            RT_LOG(RT_LOG_INFO, "tlvLength=%u bytes, minStackSize=%u bytes.", tlvLength, tlvInfo->minStackSize);
            break;
        case RT_FUNCTION_TYPE_EARLY_START_ENABLE:
            earlyStartInfo = RtPtrToPtr<const ElfKernelEarlyStartInfo*>(buf);
            tlvInfo->earlyStartEnable =
                (static_cast<uint32_t>(GetByte(
                     RtPtrToPtr<const uint8_t*, const uint32_t*>(&(earlyStartInfo->earlyStartEnable)),
                     sizeof(uint32_t))) == 1U);
            break;
        case RT_FUNCTION_TYPE_COMPAT_MODE: {
            const ElfKernelCompatModeInfo* const compatModeInfo = RtPtrToPtr<const ElfKernelCompatModeInfo*>(buf);
            tlvLength = static_cast<uint16_t>(
                GetByte(RtPtrToPtr<const uint8_t*>(&(compatModeInfo->head.length)), sizeof(uint16_t)));
            tlvInfo->compatMode =
                (tlvLength >= sizeof(compatModeInfo->compatMode)) ?
                    static_cast<uint32_t>(
                        GetByte(RtPtrToPtr<const uint8_t*>(&(compatModeInfo->compatMode)), sizeof(uint32_t))) :
                    0U;
            break;
        }
        case RT_FUNCTION_TYPE_FUNCTION_ENTRY_INFO:
            functionEntryInfo = RtPtrToPtr<const ElfKernelFunctionEntryInfo*>(buf);
            tlvLength = static_cast<uint16_t>(GetByte(
                RtPtrToPtr<const uint8_t*, const uint16_t*>(&(functionEntryInfo->head.length)),
                static_cast<int32_t>(sizeof(uint16_t))));
            tlvInfo->functionEntryFlag = functionEntryInfo->flag;
            tlvInfo->isSupportFuncEntry = true;
            tlvInfo->functionEntry = functionEntryInfo->functionEntry;
            RT_LOG(
                RT_LOG_INFO, "tlvLength=%u, isSupportFuncEntry=%d, functionEntryFlag=%u, functionEntry=%" PRIu64 ".",
                tlvLength, tlvInfo->isSupportFuncEntry, tlvInfo->functionEntryFlag, tlvInfo->functionEntry);
            break;
        case RT_FUNCTION_TYPE_SCHED_MODE_INFO:
            schedModeInfo = RtPtrToPtr<const ElfKernelSchedModeInfo*>(buf);
            tlvLength = static_cast<uint16_t>(GetByte(
                RtPtrToPtr<const uint8_t*, const uint16_t*>(&(schedModeInfo->head.length)),
                static_cast<int32_t>(sizeof(uint16_t))));
            tlvInfo->schedMode = static_cast<uint32_t>(
                GetByte(RtPtrToPtr<const uint8_t*, const uint32_t*>(&(schedModeInfo->schedMode)), tlvLength));
            RT_LOG(RT_LOG_INFO, "tlvLength=%u, schedMode=%u.", tlvLength, tlvInfo->schedMode);
            break;
        case RT_FUNCTION_TYPE_PARAM_SUMMARY:
            ElfParseParamSummary(buf, tlvInfo);
            break;
        case RT_FUNCTION_TYPE_PARAM_INFO:
            ElfParseParamInfo(buf, tlvInfo);
            break;
        default:
            break;
    }

    return RT_ERROR_NONE;
}

void GetKernelTlvInfo(const uint8_t* buf, uint32_t bufLen, ElfKernelInfo* tlvInfo)
{
    uint32_t remainLen = bufLen;
    ElfTlvHead* tlvHead;
    uint16_t tlvType;
    uint16_t tlvLength;
    const uint8_t* curBuf = buf;

    while (remainLen > sizeof(ElfTlvHead)) {
        tlvHead = (ElfTlvHead*)curBuf;
        tlvType = static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(tlvHead->type)), sizeof(uint16_t)));
        tlvLength = static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(tlvHead->length)), sizeof(uint16_t)));
        if ((sizeof(ElfTlvHead) + tlvLength) > remainLen) {
            break;
        }

        if (ElfParseTlvInfo(tlvType, curBuf, tlvInfo) != RT_ERROR_NONE) {
            break;
        }

        curBuf = curBuf + sizeof(ElfTlvHead) + tlvLength;
        remainLen = remainLen - (sizeof(ElfTlvHead) + tlvLength);
    }

    return;
}

void ParseElfStackInfoHeader(rtElfData* const elfData)
{
    const uint64_t elfVersion = elfData->elf_header.e_version;
    const uint32_t stackType = static_cast<uint32_t>(GET_STACK_TYPE(elfVersion));
    if (GET_VERSION_MAGIC(elfVersion) != ELF_VERSION_MAGIC) {
        RT_LOG(RT_LOG_EVENT, "Check elf version does not match, elfVersion=%llu.", elfVersion);
        return;
    }

    if ((stackType != KERNEL_STACK_TYPE_16K) && (stackType != KERNEL_STACK_TYPE_32K)) {
        RT_LOG(RT_LOG_EVENT, "Check elf stack type does not match, stackType=%u.", stackType);
        return;
    }

    uint64_t stackSize = KERNEL_STACK_SIZE_32K;
    if (stackType == KERNEL_STACK_TYPE_16K) {
        stackSize = KERNEL_STACK_SIZE_16K;
    }

    elfData->stackSize = stackSize;

    return;
}

void ParseElfBinaryMetaInfo(rtElfData* const elfData, const uint8_t* buf, uint64_t bufLen, const std::string& stringTab)
{
    if (stringTab.compare(ELF_SECTION_ASCEND_META) != 0) {
        return;
    }

    uint64_t remainLen = bufLen;
    const uint8_t* curBuf = buf;

    while (remainLen > sizeof(ElfTlvHead)) {
        const ElfTlvHead* tlvHead = RtPtrToPtr<const ElfTlvHead*>(curBuf);
        const uint16_t tlvType =
            static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(tlvHead->type)), sizeof(uint16_t)));
        const uint16_t tlvLength =
            static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(tlvHead->length)), sizeof(uint16_t)));
        if ((sizeof(ElfTlvHead) + tlvLength) > remainLen) {
            break;
        }

        ElfParseBinaryTlvInfo(elfData, tlvType, curBuf);
        curBuf = curBuf + sizeof(ElfTlvHead) + tlvLength;
        remainLen = remainLen - (sizeof(ElfTlvHead) + tlvLength);
    }

    RT_LOG(RT_LOG_INFO, "section name = %s, flag=%u.", stringTab.c_str(), elfData->ascendMetaFlag);
    return;
}

void ParseElfStackInfoFromSection(rtElfData* const elfData, const uint8_t* buf, uint32_t bufLen)
{
    if ((bufLen < sizeof(uint64_t)) || ((bufLen % sizeof(uint64_t)) != 0U)) {
        RT_LOG(RT_LOG_ERROR, "invalid bufLen=%u, min=%zu, multiple=%zu.", bufLen, sizeof(uint64_t), sizeof(uint64_t));
        return;
    }

    const uint64_t stackSize = static_cast<uint64_t>(GetByte(buf, sizeof(uint64_t)));
    if ((stackSize != KERNEL_STACK_SIZE_16K) && (stackSize != KERNEL_STACK_SIZE_32K)) {
        RT_LOG(
            RT_LOG_EVENT, "invalid stackSize=%lluB, expected=%uB or %uB.", static_cast<unsigned long long>(stackSize),
            KERNEL_STACK_SIZE_16K, KERNEL_STACK_SIZE_32K);
        return;
    }

    const uint32_t size = bufLen / static_cast<uint32_t>(sizeof(uint64_t));

    for (uint32_t index = 1U; index < size; index++) {
        const uint8_t* curBuf = buf + index * sizeof(uint64_t);
        const uint64_t stackSizeTemp = static_cast<uint64_t>(GetByte(curBuf, sizeof(uint64_t)));
        if (stackSizeTemp != stackSize) {
            RT_LOG(RT_LOG_ERROR, "stack size is invalid, stackSize=%llu, expect size=%llu", stackSizeTemp, stackSize);
            return;
        }
    }

    elfData->stackSize = stackSize;

    return;
}

static void KernelMetaInfoInit(RtKernelMetaInfo* const kernelMetaInfo)
{
    kernelMetaInfo->funcType = static_cast<uint32_t>(KERNEL_FUNCTION_TYPE_INVALID);
    kernelMetaInfo->crossCoreSync = static_cast<uint32_t>(FUNC_NO_USE_SYNC);
    kernelMetaInfo->taskRation = DEFAULT_TASK_RATION;
    kernelMetaInfo->kernelVfType = 0U;
    kernelMetaInfo->shareMemSize = 0U;
    kernelMetaInfo->dfxAddr = nullptr;
    kernelMetaInfo->dfxSize = 0U;
    kernelMetaInfo->elfDataFlag = 0;
    kernelMetaInfo->functionEntry = 0UL;
    kernelMetaInfo->funcEntryType = KernelFunctionEntryType::KERNEL_TYPE_TILING_KEY;
    kernelMetaInfo->schedMode = static_cast<uint32_t>(RT_SCHEM_MODE_NORMAL);
    kernelMetaInfo->userArgsNum = USER_ARGS_MAX_NUM;
    kernelMetaInfo->earlyStartEnable = false;
    kernelMetaInfo->compatMode = 0U;
    kernelMetaInfo->minStackSize = 0U;
    kernelMetaInfo->paramInfos = nullptr;
    kernelMetaInfo->paramCount = 0U;
    kernelMetaInfo->paramTotalSize = 0ULL;
    kernelMetaInfo->hasParamSummary = false;
}

static void kernelInfoInit(rtElfData* const elfData, Elf_Internal_Shdr* section, ElfKernelInfo* const kernelInfo)
{
    kernelInfo->cachedParamInfos.clear();
    kernelInfo->funcType = static_cast<uint32_t>(KERNEL_FUNCTION_TYPE_INVALID);
    kernelInfo->crossCoreSync = static_cast<uint32_t>(FUNC_NO_USE_SYNC);
    kernelInfo->taskRation[0] = 0U; // init value 0
    kernelInfo->taskRation[1] = 0U; // init value 0
    kernelInfo->kernelVfType = 0U;
    kernelInfo->shareMemSize = 0U;
    kernelInfo->dfxAddr = (RtPtrToPtr<uint8_t*>(elfData->obj_ptr_origin) + section->sh_offset);
    kernelInfo->dfxSize = static_cast<uint16_t>(section->sh_size);
    kernelInfo->elfDataFlag = static_cast<int32_t>(elfData->elf_header.e_ident[EI_DATA]);
    kernelInfo->earlyStartEnable = false;
    kernelInfo->compatMode = 0U;
    kernelInfo->functionEntry = 0U;
    kernelInfo->functionEntryFlag = KERNEL_FUNCTION_ENTRY_DISABLE;
    kernelInfo->isSupportFuncEntry = false;
    kernelInfo->schedMode = static_cast<uint32_t>(RT_SCHEM_MODE_NORMAL);
    kernelInfo->userArgsNum = USER_ARGS_MAX_NUM;
    kernelInfo->paramCount = 0U;
    kernelInfo->paramTotalSize = 0ULL;
    kernelInfo->hasParamSummary = false;
}

static void ParseKernelMetaData(
    rtElfData* const elfData, Elf_Internal_Shdr* section, std::map<std::string, ElfKernelInfo*>& kernelInfoMap)
{
    std::unique_ptr<char_t[]> strTab = nullptr;

    const Elf_Internal_Shdr* const stringSec = elfData->section_headers + elfData->elf_header.e_shstrndx;
    if (stringSec->sh_size == 0ULL) {
        return;
    }

    if (((stringSec->sh_offset + stringSec->sh_size) > elfData->obj_size) ||
        (stringSec->sh_offset > elfData->obj_size) || (stringSec->sh_size > elfData->obj_size)) {
        RT_LOG(
            RT_LOG_ERROR, "sh_offset:%" PRIu64 ", sh_size:%" PRIu64 ", obj_size:%" PRIu64 ".", stringSec->sh_offset,
            stringSec->sh_size, elfData->obj_size);
        return;
    }

    strTab = GetStringTableCopy(elfData->obj_ptr_origin + stringSec->sh_offset, stringSec->sh_size);
    if (strTab == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Get String Table failed");
        return;
    }
    // sh_name has beed checked in get_dynamic_section
    const std::string stringTab = std::string(strTab.get() + section->sh_name);
    if (stringTab.compare(ELF_SECTION_DATA) == 0) {
        elfData->dataFlag = true;
        RT_LOG(RT_LOG_INFO, "dataFlag=%u", elfData->dataFlag);
    }
    RT_LOG(RT_LOG_INFO, "section name = %s.", stringTab.c_str());
    if (stringTab.find(ELF_SECTION_PREFIX_ASCEND_META) != std::string::npos) {
        std::string kernelName;
        const size_t kernelNameLen = stringTab.size() - ELF_SECTION_PREFIX_ASCEND_META.size();
        if (unlikely((kernelNameLen >= static_cast<size_t>(NAME_MAX_LENGTH))) || (kernelNameLen == 0U)) {
            RT_LOG(
                RT_LOG_WARNING, "kernel_name=%s is too long or is empty, skip it",
                stringTab.substr(ELF_SECTION_PREFIX_ASCEND_META.size()).c_str());
            return;
        }

        ElfKernelInfo* const kernelInfo = new (std::nothrow) ElfKernelInfo();
        if (kernelInfo == nullptr) {
            return;
        }

        kernelInfoInit(elfData, section, kernelInfo);
        GetKernelTlvInfo(
            (RtPtrToPtr<uint8_t*>(elfData->obj_ptr_origin) + section->sh_offset),
            static_cast<uint32_t>(section->sh_size), kernelInfo);

        (void)kernelName.assign(stringTab.substr(ELF_SECTION_PREFIX_ASCEND_META.size()));
        if (kernelInfo->kernelVfType == 0U) {
            kernelInfo->shareMemSize = 0U;
        }
        kernelInfoMap[kernelName] = kernelInfo;
        RT_LOG(
            RT_LOG_INFO,
            "kernel_name=%s, ration[0]=%u, ration[1]=%u, "
            "dfxAddr=0x%llx, dfxSize=%u bytes, "
            "funcType=" RT_ENUM_LOG_FORMAT(
                "%u") ", crossCoreSync=%u, kernelVfType=%u, shareMemSize=%u bytes, minStackSize=%u bytes, "
                      "earlyStartEnable=%d, isSupportFuncEntry=%d, functionEntryFlag=%u, functionEntry=%" PRIu64 ".",
            kernelName.c_str(), kernelInfo->taskRation[0], kernelInfo->taskRation[1], RtPtrToValue(kernelInfo->dfxAddr),
            kernelInfo->dfxSize,
            RT_ENUM_LOG_VALUE(
                static_cast<uint32_t>(kernelInfo->funcType),
                (kernelInfo->funcType < KERNEL_FUNCTION_TYPE_MAX ?
                     KernelFunctionTypeToString(static_cast<KernelFunctionType>(kernelInfo->funcType)) :
                     "UNKNOWN")),
            kernelInfo->crossCoreSync, kernelInfo->kernelVfType, kernelInfo->shareMemSize, kernelInfo->minStackSize,
            kernelInfo->earlyStartEnable, kernelInfo->isSupportFuncEntry, kernelInfo->functionEntryFlag,
            kernelInfo->functionEntry);
    } else if (stringTab.find(ELF_SECTION_ASCEND_STACK_SIZE_RECORD) != std::string::npos) {
        ParseElfStackInfoFromSection(
            elfData, (RtPtrToPtr<uint8_t*>(elfData->obj_ptr_origin) + section->sh_offset),
            static_cast<uint32_t>(section->sh_size));
    } else {
        ParseElfBinaryMetaInfo(
            elfData, (RtPtrToPtr<uint8_t*>(elfData->obj_ptr_origin) + section->sh_offset), section->sh_size, stringTab);
    }

    return;
}

static void KernelInfoMapRelease(std::map<std::string, ElfKernelInfo*>& kernelInfoMap)
{
    for (auto iter = kernelInfoMap.begin(); iter != kernelInfoMap.end(); ++iter) {
        ElfKernelInfo* const kernelInfo = iter->second;
        if (kernelInfo != nullptr) {
            delete kernelInfo;
        }
    }
}

uint32_t GetRatioEnum(ElfKernelInfo* elfKernelInfo)
{
    std::map<std::string, Ratio> ratioMap{
        {"1:2", RATION_TYPE_ONE_RATIO_TWO},
        {"2:1", RATION_TYPE_TWO_RATIO_ONE},
        {"1:1", RATION_TYPE_ONE_RATIO_ONE},
        {"1:0", RATION_TYPE_ONE_RATIO_ZERO},
        {"0:1", RATION_TYPE_ZERO_RATIO_ONE}};

    std::string rationKey =
        std::to_string(elfKernelInfo->taskRation[0]) + ":" + std::to_string(elfKernelInfo->taskRation[1]);

    auto it = ratioMap.find(rationKey);
    if (it == ratioMap.end()) {
        RT_LOG(
            RT_LOG_ERROR, "Invalid cubeRatio=%u, vectorRatio=%u, supported cube:vector ratios=[1:2,2:1,1:1,1:0,0:1].",
            elfKernelInfo->taskRation[0], elfKernelInfo->taskRation[1]);
        return RATION_TYPE_MAX;
    }

    return it->second;
}

rtError_t ConvertTaskRation(ElfKernelInfo* elfKernelInfo, uint32_t& taskRation)
{
    if (elfKernelInfo == nullptr) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "elfKernelInfo is null");
        return RT_ERROR_INVALID_VALUE;
    }

    std::vector<uint32_t> targetFuncTypeList;
    rtError_t result = RT_ERROR_NONE;
    uint32_t ratioEnum = GetRatioEnum(elfKernelInfo);
    RT_LOG(
        RT_LOG_DEBUG, "functionType=" RT_ENUM_LOG_FORMAT("%u") ", ratioValue=" RT_ENUM_LOG_FORMAT("%u"),
        RT_ENUM_LOG_VALUE(
            static_cast<uint32_t>(elfKernelInfo->funcType),
            (elfKernelInfo->funcType < KERNEL_FUNCTION_TYPE_MAX ?
                 KernelFunctionTypeToString(static_cast<KernelFunctionType>(elfKernelInfo->funcType)) :
                 "UNKNOWN")),
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(ratioEnum), RatioToString(static_cast<Ratio>(ratioEnum))));
    switch (ratioEnum) {
        case RATION_TYPE_ONE_RATIO_TWO:
            taskRation = 2U;
            break;
        case RATION_TYPE_TWO_RATIO_ONE:
            taskRation = 2U;
            break;
        case RATION_TYPE_ONE_RATIO_ONE:
            taskRation = 1U;
            break;
        case RATION_TYPE_ONE_RATIO_ZERO:
            taskRation = 0U;
            break;
        case RATION_TYPE_ZERO_RATIO_ONE:
            taskRation = 0U;
            break;
        default:
            result = RT_ERROR_INVALID_VALUE;
            break;
    }
    return result;
}

rtError_t UpdateKernelsMinStackSizeInfo(RtKernel* const kernels, const ElfKernelInfo* const elfKernelInfo)
{
    const Runtime* const rtInstance = Runtime::Instance();
    if (!IS_SUPPORT_CHIP_FEATURE(
            rtInstance->GetChipType(), RtOptionalFeatureType::RT_FEATURE_KERNEL_META_TYPE_SU_STACK_SIZE)) {
        return RT_ERROR_NONE;
    }

    const uint32_t customerStackSize = rtInstance->GetDeviceCustomerStackSize();
    RtKernelMetaInfo* const metaInfo = &(kernels->metaInfo);

    metaInfo->minStackSize = elfKernelInfo->minStackSize;
    if (metaInfo->minStackSize > customerStackSize) {
        RT_LOG(
            RT_LOG_ERROR,
            "kernel_name:%s min stack size is %u bytes, larger than current process configured stack size %u bytes. "
            "Please modify aclInit json, and reboot process.",
            kernels->name, metaInfo->minStackSize, customerStackSize);
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

rtError_t SetKernelFunctionEntry(RtKernel* const kernels, const ElfKernelInfo* const elfKernelInfo)
{
    RtKernelMetaInfo* const metaInfo = &(kernels->metaInfo);
    if (!elfKernelInfo->isSupportFuncEntry) {
        metaInfo->funcEntryType = KernelFunctionEntryType::KERNEL_TYPE_TILING_KEY;
        return RT_ERROR_NONE;
    }
    const uint8_t functionEntryFlag = elfKernelInfo->functionEntryFlag;
    if (functionEntryFlag == 0U) {
        metaInfo->functionEntry = elfKernelInfo->functionEntry;
        metaInfo->funcEntryType = KernelFunctionEntryType::KERNEL_TYPE_FUNCTION_ENTRY;
    } else if (functionEntryFlag == KERNEL_FUNCTION_ENTRY_DISABLE) {
        metaInfo->funcEntryType = KernelFunctionEntryType::KERNEL_TYPE_NOT_SUPPORT_FUNCTION_ENTRY;
    } else {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Kernel function meta info error, kernel name=%s, functionEntryFlag=%u.", kernels->name,
            functionEntryFlag);
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

static rtError_t SetKernelSchedMode(RtKernel* const kernels, const ElfKernelInfo* const elfKernelInfo)
{
    COND_RETURN_ERROR(
        elfKernelInfo->schedMode >= RT_SCHEM_MODE_END, RT_ERROR_INVALID_VALUE,
        "Unsupported schedMode: %u, valid range is [0, %d)", elfKernelInfo->schedMode, RT_SCHEM_MODE_END);
    RtKernelMetaInfo* const metaInfo = &(kernels->metaInfo);
    metaInfo->schedMode = elfKernelInfo->schedMode;
    return RT_ERROR_NONE;
}

static rtError_t UpdateCachedParamInfos(
    RtKernelMetaInfo* metaInfo, const ElfKernelInfo* kernelInfo, const char* kernelName)
{
    metaInfo->hasParamSummary = kernelInfo->hasParamSummary;
    if (!kernelInfo->hasParamSummary || (kernelInfo->paramCount == 0U)) {
        return RT_ERROR_NONE;
    }

    if (kernelInfo->cachedParamInfos.size() != kernelInfo->paramCount) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014,
            RtFmtMsg(
                "The cached parameter count %zu of kernel %s does not match the declared parameter count %u",
                kernelInfo->cachedParamInfos.size(), kernelName, kernelInfo->paramCount));
        return RT_ERROR_INVALID_VALUE;
    }

    if (kernelInfo->paramTotalSize > UINT32_MAX) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014, RtFmtMsg(
                                   "The total parameter size %" PRIu64 " of kernel %s exceeds the maximum of %u bytes",
                                   kernelInfo->paramTotalSize, kernelName, UINT32_MAX));
        return RT_ERROR_INVALID_VALUE;
    }

    metaInfo->paramInfos = std::shared_ptr<ElfParamInfo[]>(new (std::nothrow) ElfParamInfo[kernelInfo->paramCount]());
    if (metaInfo->paramInfos == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ElfParamInfo) * kernelInfo->paramCount, "new");
        RT_LOG(
            RT_LOG_ERROR, "Failed to allocate memory for paramInfos, kernel_name=%s, paramCount=%u.", kernelName,
            kernelInfo->paramCount);
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    for (const auto& cachedInfo : kernelInfo->cachedParamInfos) {
        const auto& info = cachedInfo.info;
        if ((info.offset > kernelInfo->paramTotalSize) || (info.size > kernelInfo->paramTotalSize - info.offset)) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1014,
                RtFmtMsg(
                    "Parameter %u of kernel %s with offset %u and size %u is outside the parameter buffer of "
                    "%" PRIu64 " bytes",
                    info.ordinal, kernelName, info.offset, info.size, kernelInfo->paramTotalSize));
            return RT_ERROR_INVALID_VALUE;
        }
        if (info.ordinal < kernelInfo->paramCount) {
            metaInfo->paramInfos[info.ordinal] = cachedInfo;
            RT_LOG(
                RT_LOG_DEBUG, "Restore cached param info: kernel_name=%s, ordinal=%u, offset=%u, size=%u.", kernelName,
                info.ordinal, info.offset, info.size);
        } else {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1014,
                RtFmtMsg(
                    "The cached parameter ordinal %u of kernel %s is outside the valid range [0, %u)", info.ordinal,
                    kernelName, kernelInfo->paramCount));
            RT_LOG(
                RT_LOG_ERROR,
                "Restore cached param info failed: kernel_name=%s, error ordinal=%u, offset=%u, size=%u, "
                "maxParamCount=%u.",
                kernelName, info.ordinal, info.offset, info.size, kernelInfo->paramCount);
            return RT_ERROR_INVALID_VALUE;
        }
    }

    metaInfo->paramCount = kernelInfo->paramCount;
    metaInfo->paramTotalSize = kernelInfo->paramTotalSize;
    return RT_ERROR_NONE;
}

rtError_t UpdateKernelsInfo(
    std::map<std::string, ElfKernelInfo*>& kernelInfoMap, RtKernel* const kernels, rtElfData* const elfData)
{
    const uint32_t kernelNum = elfData->kernel_num;
    if (kernelInfoMap.empty()) {
        return RT_ERROR_NONE;
    }

    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    const bool isSupportKernelTaskRation =
        IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_KERNEL_TASK_RATION);
    for (uint32_t index = 0U; index < kernelNum; index++) {
        const auto iter = kernelInfoMap.find(std::string(kernels[index].name));
        if (iter == kernelInfoMap.end()) {
            RT_LOG(RT_LOG_WARNING, "kernel_name=%s get kernel type failed.", kernels[index].name);
            continue;
        }

        RtKernelMetaInfo* const metaInfo = &(kernels[index].metaInfo);
        metaInfo->dfxAddr = iter->second->dfxAddr;
        metaInfo->dfxSize = iter->second->dfxSize;
        metaInfo->elfDataFlag = iter->second->elfDataFlag;
        metaInfo->funcType = iter->second->funcType;
        metaInfo->userArgsNum = iter->second->userArgsNum;
        metaInfo->crossCoreSync = iter->second->crossCoreSync;
        // default task ratio for task ration MIX_AIC_AIV_MAIN_AIC/MIX_AIC_AIV_MAIN_AIV
        metaInfo->taskRation = Runtime::Instance()->GetCurChipProperties().defaultTaskRatio;
        metaInfo->kernelVfType = iter->second->kernelVfType;
        metaInfo->shareMemSize = iter->second->shareMemSize;
        metaInfo->earlyStartEnable = iter->second->earlyStartEnable;
        metaInfo->compatMode = iter->second->compatMode;

        /* update kernel params info */
        rtError_t error = UpdateCachedParamInfos(metaInfo, iter->second, kernels[index].name);
        COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error)

        /* update minStackSize */
        error = UpdateKernelsMinStackSizeInfo(&(kernels[index]), iter->second);
        COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

        /* update funcEntry */
        error = SetKernelFunctionEntry(&(kernels[index]), iter->second);
        COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

        /* update schedMode */
        error = SetKernelSchedMode(&(kernels[index]), iter->second);
        COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

        RT_LOG(
            RT_LOG_INFO,
            // clang-format off
            "update meta info, kernel_name=%s, dfxAddr=0x%llx, dfxSize=%u, funcType=" RT_ENUM_LOG_FORMAT("%u")
            ", elfDataFlag=%d, userArgsNum=%hu, crossCoreSync=%u, kernelVfType=%u, shareMemSize=%u, "
            "minStackSize=%u, funcEntryType=" RT_ENUM_LOG_FORMAT("%u") ", functionEntry=%lu, schedMode="
            RT_ENUM_LOG_FORMAT("%u") ", taskRation_0=%hu, taskRation_1=%hu, hasParamSummary=%d, "
            "paramCount=%u, paramTotalSize=%llu, earlyStartEnable=%d.",
            // clang-format on
            kernels[index].name, metaInfo->dfxAddr, metaInfo->dfxSize,
            RT_ENUM_LOG_VALUE(metaInfo->funcType, KernelFunctionTypeToString(metaInfo->funcType)),
            metaInfo->elfDataFlag, metaInfo->userArgsNum, metaInfo->crossCoreSync, metaInfo->kernelVfType,
            metaInfo->shareMemSize, metaInfo->minStackSize,
            RT_ENUM_LOG_VALUE(
                static_cast<uint32_t>(metaInfo->funcEntryType),
                KernelFunctionEntryTypeToString(metaInfo->funcEntryType)),
            metaInfo->functionEntry,
            RT_ENUM_LOG_VALUE(metaInfo->schedMode, RtSchemModeTypeToString(metaInfo->schedMode)),
            iter->second->taskRation[0], iter->second->taskRation[1], metaInfo->hasParamSummary, metaInfo->paramCount,
            metaInfo->paramTotalSize, metaInfo->earlyStartEnable);

        // section no taskRation && not support mix ratio
        if (((iter->second->taskRation[0] == 0U) && (iter->second->taskRation[1] == 0U)) ||
            (!isSupportKernelTaskRation)) {
            continue;
        }
        error = ConvertTaskRation(iter->second, metaInfo->taskRation);
        ERROR_RETURN(
            error,
            "parse ratio failed, kernel_name=%s, funcType=%u, "
            "taskRation_0=%hu, taskRation_1=%hu.",
            kernels[index].name, metaInfo->funcType, iter->second->taskRation[0], iter->second->taskRation[1]);
    }

    return RT_ERROR_NONE;
}

static void KernelNameFree(RtKernel* const kernels, uint32_t kernelNum)
{
    for (uint32_t i = 0; i < kernelNum; ++i) {
        DELETE_A(kernels[i].name);
    }
}

static void ParseSymbols(
    const char_t* stringTab, const Elf_Internal_Sym* const psym, const uint64_t numSyms, rtElfData* const elfData)
{
    // ExeCallback
    (void)GetSymbolName(stringTab, psym, numSyms, elfData);
    // Set Symbol
    (void)SetSymbolAddress(stringTab, psym, numSyms, elfData);
}

RtKernel* GetKernels(rtElfData* const elfData)
{
    NULL_PTR_RETURN_MSG(elfData, nullptr);
    Elf_Internal_Shdr* section = nullptr;
    uint32_t index;
    uint32_t funcNum = 0U;
    uint32_t kernelNum = 0U;

    section = elfData->section_headers;
    for (index = 0U; index < elfData->elf_header.e_shnum; index++) {
        uint32_t si;
        std::unique_ptr<char_t[]> strTab = nullptr;
        uint64_t strTabSize = 0UL;
        char_t* stringTab = nullptr;

        if ((section->sh_type != static_cast<uint32_t>(SHT_SYMTAB)) || (section->sh_entsize == 0ULL)) {
            section++;
            continue;
        }

        uint64_t numSyms = 0UL;
        const std::unique_ptr<Elf_Internal_Sym[]> symTab = Get64bitElfSymbols(elfData, section, &numSyms);
        if (symTab == nullptr) {
            RT_LOG(RT_LOG_ERROR, "Get 64bit elf symbols failed");
            section++;
            continue;
        }

        const Elf_Internal_Shdr* const stringSec = elfData->section_headers + section->sh_link;
        if (stringSec->sh_size != 0ULL) {
            if (((stringSec->sh_offset + stringSec->sh_size) > elfData->obj_size) ||
                (stringSec->sh_offset > elfData->obj_size) || (stringSec->sh_size > elfData->obj_size)) {
                RT_LOG(
                    RT_LOG_ERROR, "sh_offset:%" PRIu64 ", sh_size:%" PRIu64 ", obj_size:%" PRIu64 ".",
                    stringSec->sh_offset, stringSec->sh_size, elfData->obj_size);
                return nullptr;
            }

            strTab = GetStringTableCopy(elfData->obj_ptr_origin + stringSec->sh_offset, stringSec->sh_size);
            if (strTab != nullptr) {
                strTabSize = stringSec->sh_size;
                stringTab = strTab.get();
            }
        }
        ParseSymbols(stringTab, symTab.get(), numSyms, elfData);
        funcNum = GetFuncNum(symTab.get(), numSyms);
        if (funcNum < 1U) {
            RT_LOG(RT_LOG_ERROR, "funcNum=%u is invalid, expected at least 1.", funcNum);
            return nullptr;
        }

        RtKernel* const kernels = new (std::nothrow) RtKernel[funcNum]();
        if (kernels == nullptr) {
            RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(RtKernel) * funcNum, "new");
            return kernels;
        }

        elfData->func_num = funcNum;

        Elf_Internal_Sym* psym = symTab.get();
        for (si = 0U; si < numSyms; si++) {
            if (!(CheckKernelAttr(psym) && (stringTab != nullptr))) {
                psym++;
                continue;
            }
            if (psym->st_name > stringSec->sh_size) {
                KernelNameFree(kernels, kernelNum);
                delete[] kernels;
                return nullptr;
            }
            const size_t len = strnlen(stringTab + psym->st_name, static_cast<size_t>(NAME_MAX_LENGTH));
            if (len == static_cast<size_t>(NAME_MAX_LENGTH)) {
                RT_LOG(RT_LOG_WARNING, "kernel_name exceeds 4k, skip it, kernel_name=%s", stringTab + psym->st_name);
                psym++;
                continue;
            }
            kernels[kernelNum].name = new (std::nothrow) char[len + 1U];
            if (kernels[kernelNum].name == nullptr) {
                RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, len + 1U, "new");
                KernelNameFree(kernels, kernelNum);
                delete[] kernels;
                return nullptr;
            }
            (void)memset_s(kernels[kernelNum].name, len + 1U, 0, len + 1U);
            const errno_t rc = strncpy_s(kernels[kernelNum].name, len + 1U, stringTab + psym->st_name, strTabSize);
            COND_LOG_WARN(
                rc != EOK, "strncpy_s failed, size=%zu, strTabSize=%u, retCode=%d.", len + 1U, strTabSize, rc);
            kernels[kernelNum].offset = static_cast<int32_t>(psym->st_value);
            kernels[kernelNum].length = static_cast<int32_t>(psym->st_size);

            /* metaInfo init */
            KernelMetaInfoInit(&(kernels[kernelNum].metaInfo));
            RT_LOG(
                RT_LOG_DEBUG, "kernel_name=%s, offset=%d, length=%" PRIu64 ", stackSize=%llu,",
                stringTab + psym->st_name, kernels[kernelNum].offset, psym->st_size, elfData->stackSize);
            kernelNum++;
            psym++;
        }
        elfData->kernel_num = kernelNum;
        return kernels;
    }
    return nullptr;
}

static void ProcessDynamicSection(
    rtElfData* const elfData, const Elf_Internal_Shdr* const dynamicSection, const char_t* const dynamicStrings,
    const uint64_t dynamicStringsLength)
{
    if (elfData == nullptr) {
        return;
    }
    if ((dynamicStrings == nullptr) || (dynamicStringsLength == 0ULL)) {
        return;
    }
    if ((dynamicSection == nullptr) || (dynamicSection->sh_size == 0ULL)) {
        return;
    }

    Elf64_External_Dyn* const eDyn =
        RtPtrToPtr<Elf64_External_Dyn*>(elfData->obj_ptr_origin + dynamicSection->sh_offset);

    if ((GetByte == nullptr) || (dynamicSection->sh_offset > elfData->obj_size) ||
        (dynamicSection->sh_size > elfData->obj_size) ||
        ((dynamicSection->sh_offset + dynamicSection->sh_size) > elfData->obj_size)) {
        RT_LOG(
            RT_LOG_ERROR, "sh_offset:%" PRIu64 ", sh_size:%" PRIu64 ", obj_size:%" PRIu64 ".",
            dynamicSection->sh_offset, dynamicSection->sh_size, elfData->obj_size);

        return;
    }

    Elf64_External_Dyn* ext = nullptr;
    uint64_t tag = static_cast<uint64_t>(DT_NULL);
    for (ext = eDyn; RtPtrToPtr<char_t*>(ext + 1) <= (RtPtrToPtr<char_t*>(eDyn) + dynamicSection->sh_size); ext++) {
        tag = GetByte(static_cast<const uint8_t*>(ext->d_tag), 8);
        if ((tag == static_cast<uint64_t>(DT_NULL)) || (tag == static_cast<uint64_t>(DT_SONAME))) {
            break;
        }
    }

    if (tag == static_cast<uint64_t>(DT_SONAME)) {
        const uint64_t val = GetByte(static_cast<const uint8_t*>(ext->dUn.d_val), 8);
        elfData->so_name = dynamicStrings + val;
    }
}

static void get_dynamic_section(
    const char_t* const base, const Elf_Internal_Shdr* const section, const char_t* const stringTable,
    const uint64_t stringTableLength, const char_t** const dynamicStrings, uint64_t* const dynamicStringsLength,
    const Elf_Internal_Shdr** const dynamicSection)
{
    if ((stringTable != nullptr) && (section->sh_name < stringTableLength)) {
        const char_t* const sectionName = stringTable + section->sh_name;
        static const std::string DYNSTR(".dynstr");
        static const std::string DYNNAMIC(".dynamic");
        if ((section->sh_type == static_cast<uint32_t>(SHT_STRTAB)) && (DYNSTR.compare(sectionName) == 0)) {
            *dynamicStrings = base + section->sh_offset;
            *dynamicStringsLength = section->sh_size;
        } else if ((section->sh_type == static_cast<uint32_t>(SHT_DYNAMIC)) && (DYNNAMIC.compare(sectionName) == 0)) {
            *dynamicSection = section;
        } else {
            // no operation
        }
    }
}

static int32_t GetStringTable(
    const rtElfData* const elfData, std::unique_ptr<char_t[]>& stringTable, uint64_t* const stringTableLength)
{
    if ((elfData->elf_header.e_shstrndx != static_cast<uint32_t>(SHN_UNDEF)) &&
        (elfData->elf_header.e_shstrndx < elfData->elf_header.e_shnum)) {
        const Elf_Internal_Shdr* const section = elfData->section_headers + elfData->elf_header.e_shstrndx;

        if (section->sh_size != 0ULL) {
            if (((section->sh_offset + section->sh_size) > elfData->obj_size) ||
                (section->sh_offset > elfData->obj_size) || (section->sh_size > elfData->obj_size)) {
                RT_LOG(
                    RT_LOG_ERROR, "sh_offset:%" PRIu64 ", sh_size:%" PRIu64 ", obj_size:%" PRIu64 ".",
                    section->sh_offset, section->sh_size, elfData->obj_size);
                return ELF_FAIL;
            }

            stringTable = GetStringTableCopy(elfData->obj_ptr_origin + section->sh_offset, section->sh_size);
            *stringTableLength = section->sh_size;
        }
    }

    return ELF_SUCCESS;
}

/* Dump the symbol table.  */
static RtKernel* ProcessSymbolTable(rtElfData* const elfData)
{
    Elf_Internal_Shdr* section = nullptr;

    uint32_t i;
    std::unique_ptr<char_t[]> strTbl = nullptr;
    uint64_t strTblSize = 0UL;
    char_t* stringTbl = nullptr;

    const char_t* dynamicStrings = nullptr;
    uint64_t dynamicStringsLength = 0UL;
    const Elf_Internal_Shdr* dynamicSection = nullptr;
    std::map<std::string, ElfKernelInfo*> kernelInfoMap;

    elfData->section_headers = nullptr;
    if (Get64bitSectionHeaders(elfData) == ELF_FAIL) {
        RT_LOG(RT_LOG_ERROR, "Get 64bit section headers failed");
        return nullptr;
    }

    // accuire string_table and string_table_length
    if (GetStringTable(elfData, strTbl, &strTblSize) == ELF_FAIL) {
        RT_LOG(RT_LOG_ERROR, "Get String Table failed");
        return nullptr;
    }

    if (strTbl != nullptr) {
        stringTbl = strTbl.get();
    }

    section = elfData->section_headers;
    for (i = 0U; i < elfData->elf_header.e_shnum; i++) {
        if (section == nullptr) {
            continue;
        }
        if (((section->sh_flags & 0x2ULL) != 0ULL) && (section->sh_size > 0ULL)) {
            if (elfData->text_offset == 0ULL) {
                elfData->text_offset = section->sh_offset;
            }
            if ((MAX_UINT64_NUM - section->sh_size) < (section->sh_offset - elfData->text_offset)) {
                RT_LOG_OUTER_MSG_IMPL(
                    ErrorCode::EE1014,
                    "The value " + std::to_string(section->sh_offset + section->sh_size - elfData->text_offset) +
                        " of elfData->text_size is invalid. The valid value range is (0, " +
                        std::to_string(static_cast<uint64_t>(MAX_UINT64_NUM)) + "]");
                KernelInfoMapRelease(kernelInfoMap);
                return nullptr;
            }
            elfData->text_size = section->sh_offset + section->sh_size - elfData->text_offset;
        }
        get_dynamic_section(
            elfData->obj_ptr_origin, section, stringTbl, strTblSize, &dynamicStrings, &dynamicStringsLength,
            &dynamicSection);

        if ((section->sh_type == static_cast<uint32_t>(SHT_PROGBITS)) ||
            (section->sh_type == static_cast<uint32_t>(SHT_NOTE))) {
            ParseKernelMetaData(elfData, section, kernelInfoMap);
        }
        section++;
    }

    const Runtime* const rtInstance = Runtime::Instance();
    const rtChipType_t chipType = rtInstance->GetChipType();
    if ((elfData->stackSize == 0ULL) &&
        IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_KERNEL_ELF_INCLUDE_STACK_SIZE)) {
        ParseElfStackInfoHeader(elfData);
    }

    ProcessDynamicSection(elfData, dynamicSection, dynamicStrings, dynamicStringsLength);

    RtKernel* const kernels = GetKernels(elfData);
    if (kernels != nullptr) {
        std::function<void()> const errReleaseKernels = [&kernels, &elfData, &kernelInfoMap]() {
            KernelNameFree(kernels, elfData->kernel_num);
            delete[] kernels;
            KernelInfoMapRelease(kernelInfoMap);
        };
        ScopeGuard kernelsGuard(errReleaseKernels);
        if (UpdateKernelsInfo(kernelInfoMap, kernels, elfData) != RT_ERROR_NONE) {
            return nullptr;
        }
        kernelsGuard.ReleaseGuard();
    }
    KernelInfoMapRelease(kernelInfoMap);
    return kernels;
}

static void SetGetByteFunc(const rtElfData* const elfData)
{
    switch (static_cast<int32_t>(elfData->elf_header.e_ident[EI_DATA])) {
        case ELFDATANONE:
        case ELFDATA2LSB:
            GetByte = &ByteGetLittleEndian;
            break;
        case ELFDATA2MSB:
            GetByte = &ByteGetBigEndian;
            break;
        default:
            GetByte = &ByteGetLittleEndian;
            break;
    }
}

static int32_t GetFileHeader(rtElfData* const elfData)
{
    errno_t ret = memcpy_s(
        elfData->elf_header.e_ident, static_cast<size_t>(EI_NIDENT), elfData->obj_ptr, static_cast<size_t>(EI_NIDENT));
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, ret != EOK, ELF_FAIL,
        "memcpy_s failed for elf_header.e_ident, dest=%p, dest_max=%zu, src=%p, count=%zu, retCode=%d.",
        elfData->elf_header.e_ident, static_cast<size_t>(EI_NIDENT), elfData->obj_ptr, static_cast<size_t>(EI_NIDENT),
        ret);
    elfData->obj_ptr += EI_NIDENT;

    /* Determine how to read the rest of the header.  */
    SetGetByteFunc(elfData);

    /* For now we only support 64 bit ELF objects.  */
    const bool is32bitElf = (static_cast<int32_t>(elfData->elf_header.e_ident[EI_CLASS]) != ELFCLASS64);

    /* Read in the rest of the header.  */
    if (is32bitElf) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1014, "The ELF file must be a 64-bit file");
        return ELF_FAIL;
    } else {
        const size_t tmpSize = sizeof(Elf64_External_Ehdr) - static_cast<size_t>(EI_NIDENT);
        uint8_t hdr[tmpSize];
        ret = memcpy_s(&hdr[0], tmpSize, elfData->obj_ptr, tmpSize);
        COND_RETURN_ERROR_MSG_CALL(
            ERR_MODULE_SYSTEM, ret != EOK, ELF_FAIL,
            "memcpy_s failed for ELF header, dest=%p, dest_max=%zu, src=%p, count=%zu, retCode=%d.", &hdr[0], tmpSize,
            elfData->obj_ptr, tmpSize, ret);
        elfData->obj_ptr += tmpSize;
        elfData->elf_header.e_type = static_cast<uint16_t>(GetByte(static_cast<const uint8_t*>(&hdr[0]), 2));
        elfData->elf_header.e_machine = static_cast<uint16_t>(GetByte(static_cast<const uint8_t*>(hdr + 2), 2));
        elfData->elf_header.e_version = GetByte(static_cast<const uint8_t*>(hdr + 4), 4);
        elfData->elf_header.e_entry = GetByte(static_cast<const uint8_t*>(hdr + 8), 8);
        elfData->elf_header.e_phoff = GetByte(static_cast<const uint8_t*>(hdr + 16), 8);
        elfData->elf_header.e_shoff = GetByte(static_cast<const uint8_t*>(hdr + 24), 8);
        elfData->elf_header.e_flags = GetByte(static_cast<const uint8_t*>(hdr + 32), 4);
        elfData->elf_header.e_ehsize = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(hdr + 36), 2));
        elfData->elf_header.e_phentsize = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(hdr + 38), 2));
        elfData->elf_header.e_phnum = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(hdr + 40), 2));
        elfData->elf_header.e_shentsize = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(hdr + 42), 2));
        elfData->elf_header.e_shnum = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(hdr + 44), 2));
        elfData->elf_header.e_shstrndx = static_cast<uint32_t>(GetByte(static_cast<const uint8_t*>(hdr + 46), 2));
    }
    return ELF_SUCCESS;
}

static void ProcessSymbolTableGetOffset(rtElfData* elfData, uint32_t* offset)
{
    Elf_Internal_Shdr* section = nullptr;
    uint32_t i;

    elfData->section_headers = nullptr;
    if (Get64bitSectionHeaders(elfData) == ELF_FAIL) {
        RT_LOG(RT_LOG_ERROR, "Get 64bit section headers failed");
    }

    if (elfData->section_headers == nullptr) {
        return;
    }
    section = elfData->section_headers;
    for (i = 0U; i < elfData->elf_header.e_shnum; i++) {
        if (section == nullptr) {
            continue;
        }
        if (((section->sh_flags & 0x2ULL) != 0ULL) && (section->sh_size > 0ULL) && (elfData->text_offset == 0ULL)) {
            elfData->text_offset = section->sh_offset;
        }
        section++;
    }

    *offset = static_cast<uint32_t>(elfData->text_offset);
    return;
}

RtKernel* ProcessObject(char_t* const objBuf, rtElfData* const elfData)
{
    if (objBuf == nullptr) {
        RT_LOG(RT_LOG_ERROR, "read ELF buffer failed");
        return nullptr;
    }
    elfData->obj_ptr = objBuf;
    elfData->obj_ptr_origin = objBuf;
    elfData->section_headers = nullptr;
    elfData->kernel_num = 0U;
    elfData->stackSize = 0ULL;

    if (GetFileHeader(elfData) == ELF_FAIL) {
        RT_LOG(RT_LOG_ERROR, "read object header failed");
        return nullptr;
    }

    RtKernel* const kernels = ProcessSymbolTable(elfData);
    return kernels;
}

int32_t GetEhSizeOffset(void* const elfData, const uint32_t elfLen, uint32_t* offset)
{
    rtElfData* elfDataF = new (std::nothrow) rtElfData();

    if (elfDataF == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(rtElfData), "new");
        return ELF_FAIL;
    }

    elfDataF->obj_ptr = static_cast<char_t*>(elfData);
    elfDataF->obj_ptr_origin = static_cast<char_t*>(elfData);
    elfDataF->section_headers = nullptr;
    elfDataF->obj_size = elfLen;

    if (GetFileHeader(elfDataF) == ELF_FAIL) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Read object header failed.");
        if (elfDataF->section_headers != nullptr) {
            DELETE_A(elfDataF->section_headers);
            elfDataF->section_headers = nullptr;
        }
        DELETE_O(elfDataF);
        elfDataF = nullptr;
        return ELF_FAIL;
    }

    ProcessSymbolTableGetOffset(elfDataF, offset);
    RT_LOG(RT_LOG_INFO, "Get Elf offset = %u", *offset);

    if (elfDataF->section_headers != nullptr) {
        delete[] elfDataF->section_headers;
        elfDataF->section_headers = nullptr;
    }
    delete elfDataF;
    elfDataF = nullptr;

    return ELF_SUCCESS;
}

static rtError_t GetMetaSection(
    const rtElfData* const elfData, Elf_Internal_Shdr*& section, const std::string& targetSection)
{
    const Elf_Internal_Shdr* const stringSec = elfData->section_headers + elfData->elf_header.e_shstrndx;

    if (stringSec->sh_size == 0ULL) {
        return RT_ERROR_INVALID_VALUE;
    }
    if ((stringSec->sh_offset > elfData->obj_size) || (stringSec->sh_size > elfData->obj_size) ||
        ((stringSec->sh_offset + stringSec->sh_size) > elfData->obj_size)) {
        RT_LOG(
            RT_LOG_ERROR, "sh_offset:%" PRIu64 ", sh_size:%" PRIu64 ", obj_size:%" PRIu64 ".", stringSec->sh_offset,
            stringSec->sh_size, elfData->obj_size);
        return RT_ERROR_INVALID_VALUE;
    }

    std::unique_ptr<char_t[]> strTab = nullptr;
    strTab = GetStringTableCopy(elfData->obj_ptr_origin + stringSec->sh_offset, stringSec->sh_size);
    if (strTab == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Get String Table failed!");
        return RT_ERROR_INVALID_VALUE;
    }

    Elf_Internal_Shdr* curSection = elfData->section_headers;
    for (size_t i = 0U; i < elfData->elf_header.e_shnum; i++) {
        if (curSection == nullptr) {
            continue;
        }
        // sh_name has beed checked in get_dynamic_section
        const std::string stringTab = std::string(strTab.get() + curSection->sh_name);
        if (stringTab.compare(targetSection) == 0) {
            section = curSection;
            break;
        }
        curSection++;
    }

    if (section == nullptr) {
        RT_LOG(RT_LOG_WARNING, "Get meta section %s failed!", targetSection.c_str());
        return RT_ERROR_INVALID_VALUE;
    }
    return RT_ERROR_NONE;
}

std::vector<std::pair<void*, uint32_t>> GetMetaInfo(
    const rtElfData* const elfData, const Elf_Internal_Shdr* const metaSection, const uint16_t type)
{
    SetGetByteFunc(elfData);
    std::vector<std::pair<void*, uint32_t>> out;
    uint64_t remainLen = metaSection->sh_size;
    uint8_t* curBuf = RtPtrToPtr<uint8_t*>(elfData->obj_ptr_origin) + metaSection->sh_offset;

    while (remainLen > sizeof(ElfTlvHead)) {
        const ElfTlvHead* tlvHead = RtPtrToPtr<const ElfTlvHead*>(curBuf);
        const uint16_t tlvType =
            static_cast<uint16_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(tlvHead->type)), sizeof(uint16_t)));
        const uint32_t tlvLength =
            static_cast<uint32_t>(GetByte(RtPtrToPtr<const uint8_t*>(&(tlvHead->length)), sizeof(uint16_t)));
        if ((sizeof(ElfTlvHead) + tlvLength) > remainLen) {
            break;
        }
        RT_LOG(RT_LOG_DEBUG, "Get meta info segment, type=%u, size=%u, target type=%u", tlvType, tlvLength, type);
        if (tlvType == type) {
            out.push_back({curBuf + sizeof(ElfTlvHead), tlvLength});
        }
        curBuf = curBuf + sizeof(ElfTlvHead) + tlvLength;
        remainLen = remainLen - (sizeof(ElfTlvHead) + tlvLength);
    }

    return out;
}

rtError_t GetBinaryMetaNum(const rtElfData* const elfData, const uint16_t type, size_t* numOfMeta)
{
    NULL_PTR_RETURN(elfData, RT_ERROR_INVALID_VALUE);
    // 若查询的meta type超过rts定义的范围，返回错误码并打印warning日志，调用端判断版本配套关系
    COND_RETURN_WARN(
        (type >= RT_BINARY_TYPE_MAX), RT_ERROR_FEATURE_NOT_SUPPORT, "Binary meta type=%u is invalid.", type);

    Elf_Internal_Shdr* section = nullptr;
    const rtError_t error = GetMetaSection(elfData, section, ELF_SECTION_ASCEND_META);
    // 不存在.ascend.meta段
    if (error != RT_ERROR_NONE) {
        *numOfMeta = 0U;
        return RT_ERROR_NONE;
    }

    auto metaInfo = GetMetaInfo(elfData, section, type);
    *numOfMeta = metaInfo.size();
    return RT_ERROR_NONE;
}

rtError_t GetBinaryMetaInfo(
    const rtElfData* const elfData, const uint16_t type, const size_t numOfMeta, void** data, const size_t* dataSize)
{
    NULL_PTR_RETURN(elfData, RT_ERROR_INVALID_VALUE);
    COND_RETURN_WARN(
        (type >= RT_BINARY_TYPE_MAX), RT_ERROR_FEATURE_NOT_SUPPORT, "Binary meta type=%u is invalid.", type);

    Elf_Internal_Shdr* section = nullptr;
    const rtError_t error = GetMetaSection(elfData, section, ELF_SECTION_ASCEND_META);
    // 不存在.ascend.meta段
    if ((error != RT_ERROR_NONE) && (numOfMeta == 0U)) {
        return RT_ERROR_NONE;
    }
    ERROR_RETURN_MSG_INNER(
        error, "Get meta section failed, meta type=%s, numOfMeta=%zu, ret=%d.", BinaryMetaTypeToString(type).c_str(),
        numOfMeta, error);

    auto metaInfo = GetMetaInfo(elfData, section, type);
    // numOfMeta为0不需要特殊处理
    if (metaInfo.size() != numOfMeta) {
        RT_LOG_OUTER_MSG_INVALID_PARAM_WITH_DESC(
            "Obtaining the metadata of the operator binary file", numOfMeta, metaInfo.size());
        return RT_ERROR_INVALID_VALUE;
    }

    for (size_t i = 0U; i < numOfMeta; i++) {
        if (dataSize[i] != metaInfo[i].second) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1003, "Obtaining the metadata of the operator binary file", dataSize[i],
                "dataSize[" + std::to_string(i) + "]", metaInfo[i].second);
            return RT_ERROR_INVALID_VALUE;
        }

        const errno_t ret = memcpy_s(data[i], dataSize[i], metaInfo[i].first, metaInfo[i].second);
        COND_RETURN_ERROR_MSG_CALL(
            ERR_MODULE_SYSTEM, ret != EOK, ELF_FAIL,
            "memcpy_s failed for metaInfo, dest=%p, dest_max=%zu, src=%p, count=%u, retCode=%d.", data[i], dataSize[i],
            metaInfo[i].first, metaInfo[i].second, ret);

        RT_LOG(RT_LOG_INFO, "Get meta info segment, type=%u, size=%zu", type, dataSize[i]);
    }
    return RT_ERROR_NONE;
}

static rtError_t GetMetaInfoInternal(
    const rtElfData* const elfData, const std::string& kernelName, const uint16_t type,
    std::vector<std::pair<void*, uint32_t>>& metaInfo)
{
    NULL_PTR_RETURN(elfData, RT_ERROR_INVALID_VALUE);
    if ((type == 0U) || ((type > RT_FUNCTION_TYPE_SCHED_MODE_INFO) && (type != RT_FUNCTION_TYPE_COMPAT_MODE))) {
        const std::string typeStr = GetFunctionMetaTypeStr(type);
        RT_LOG(RT_LOG_WARNING, "Meta type %s is invalid.", typeStr.c_str());
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    const std::string targetSection = ELF_SECTION_PREFIX_ASCEND_META + kernelName;
    Elf_Internal_Shdr* section = nullptr;
    const rtError_t error = GetMetaSection(elfData, section, targetSection);
    const rtError_t errorAic = GetMetaSection(elfData, section, targetSection + ELF_SECTION_MIX_KERNEL_AIC);
    const rtError_t errorAiv = GetMetaSection(elfData, section, targetSection + ELF_SECTION_MIX_KERNEL_AIV);
    if ((error != RT_ERROR_NONE) && (errorAic != RT_ERROR_NONE) && (errorAiv != RT_ERROR_NONE)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014,
            "Failed to obtain the meta section of operator " + kernelName + " from the binary file of the operator");
        return error;
    }

    metaInfo = GetMetaInfo(elfData, section, type);
    if (metaInfo.empty()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014,
            "Failed to find the meta information of the " + GetFunctionMetaTypeStr(type) +
                " type from the binary file of the operator. The kernel name of the corresponding operator is " +
                kernelName);
        return RT_ERROR_INVALID_VALUE;
    }

    return RT_ERROR_NONE;
}

rtError_t GetFunctionMetaInfo(
    const rtElfData* const elfData, const std::string& kernelName, const uint16_t type, void* data,
    const uint32_t length)
{
    std::vector<std::pair<void*, uint32_t>> metaInfo;
    const rtError_t error = GetMetaInfoInternal(elfData, kernelName, type, metaInfo);
    if (error != RT_ERROR_NONE) {
        return error;
    }

    if (length != metaInfo[0].second) {
        RT_LOG_OUTER_MSG_INVALID_PARAM_WITH_DESC(
            "Obtaining the kernel function metadata from the operator binary data", length, metaInfo[0].second);
        return RT_ERROR_INVALID_VALUE;
    }
    const errno_t ret = memcpy_s(data, length, metaInfo[0].first, metaInfo[0].second);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, ret != EOK, ELF_FAIL,
        "memcpy_s failed for metaInfo, dest=%p, dest_max=%u, src=%p, count=%u, retCode=%d.", data, length,
        metaInfo[0].first, metaInfo[0].second, ret);
    return RT_ERROR_NONE;
}

rtError_t GetFunctionMetaInfoSize(
    const rtElfData* const elfData, const std::string& kernelName, const uint16_t type, size_t* size)
{
    std::vector<std::pair<void*, uint32_t>> metaInfo;
    const rtError_t error = GetMetaInfoInternal(elfData, kernelName, type, metaInfo);
    if (error != RT_ERROR_NONE) {
        return error;
    }

    *size = static_cast<size_t>(metaInfo[0].second);
    return RT_ERROR_NONE;
}

rtError_t CheckAicpuSoPrintfTlv(const void* data, uint64_t size, bool& hasPrintf)
{
    RT_LOG(RT_LOG_DEBUG, "Start to check aicpu so print tlv.");
    hasPrintf = false;
    if ((data == nullptr) || (size == 0U)) {
        return RT_ERROR_INVALID_VALUE;
    }

    rtElfData elfData;
    elfData.obj_ptr = const_cast<char_t*>(static_cast<const char_t*>(data));
    elfData.obj_ptr_origin = elfData.obj_ptr;
    elfData.section_headers = nullptr;
    elfData.obj_size = size;

    if (GetFileHeader(&elfData) == ELF_FAIL) {
        RT_LOG(RT_LOG_WARNING, "CheckAicpuSoPrintfTlv: GetFileHeader failed.");
        return RT_ERROR_INVALID_VALUE;
    }

    if (Get64bitSectionHeaders(&elfData) == ELF_FAIL) {
        DELETE_A(elfData.section_headers);
        RT_LOG(RT_LOG_WARNING, "CheckAicpuSoPrintfTlv: Get64bitSectionHeaders failed.");
        return RT_ERROR_INVALID_VALUE;
    }

    std::unique_ptr<char_t[]> strTbl;
    uint64_t strTblSize = 0U;
    if (GetStringTable(&elfData, strTbl, &strTblSize) == ELF_FAIL) {
        DELETE_A(elfData.section_headers);
        RT_LOG(RT_LOG_WARNING, "CheckAicpuSoPrintfTlv: GetStringTable failed.");
        return RT_ERROR_INVALID_VALUE;
    }
    const char_t* const stringTbl = (strTbl != nullptr) ? strTbl.get() : nullptr;

    constexpr uint16_t PRINTF_TLV_TYPE = 4U; // RT_FUNCTION_TYPE_DFX_TYPE
    constexpr uint32_t PRINTF_TLV_VALUE = 6U;
    for (uint32_t i = 0U; i < elfData.elf_header.e_shnum; i++) {
        const Elf_Internal_Shdr* const section = &elfData.section_headers[i];
        if (stringTbl == nullptr) {
            break;
        }
        if (section->sh_name >= strTblSize) {
            RT_LOG(
                RT_LOG_WARNING, "CheckAicpuSoPrintfTlv: section name offset %u exceeds string table size %" PRIu64 ".",
                section->sh_name, strTblSize);
            continue;
        }
        const std::string secName(stringTbl + section->sh_name);
        if (secName != ELF_SECTION_ASCEND_META) {
            continue;
        }

        const auto result = GetMetaInfo(&elfData, section, PRINTF_TLV_TYPE);
        for (const auto& item : result) {
            if (item.second == sizeof(uint32_t)) {
                uint32_t value = 0U;
                if (memcpy_s(&value, sizeof(uint32_t), item.first, sizeof(uint32_t)) == EOK) {
                    if (value == PRINTF_TLV_VALUE) {
                        hasPrintf = true;
                        RT_LOG(RT_LOG_INFO, "AICPU SO has printf TLV.");
                        break;
                    }
                }
            }
        }
        break;
    }

    DELETE_A(elfData.section_headers);
    return RT_ERROR_NONE;
}
} // namespace runtime
} // namespace cce
