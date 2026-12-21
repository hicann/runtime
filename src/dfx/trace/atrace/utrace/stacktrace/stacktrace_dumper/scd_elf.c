/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "scd_elf.h"
#include <elf.h>
#include <link.h>
#include <sys/types.h>
#include "adiag_utils.h"
#include "scd_log.h"
#include "scd_dwarf.h"

#define SCD_ELF_FDE_ENTRY_SIZE 8U
#define SCD_ELF_SH_NAME_LENGTH 128U
#define SCD_UINTPTR_MAX ((uintptr_t)(-1))
#define SCD_PF_X ((uint32_t)(PF_X))
// ELF 程序头/节头数量上界：SHN_LORESERVE(0xff00) 起为保留/扩展编号区（真实数量存于节头 0，本实现不支持），
// 正常共享库即使 -ffunction-sections 也远小于该值；表项越界由 ScdElfCheckTableRange 兜底
#define SCD_ELF_MAX_PHNUM SHN_LORESERVE
#define SCD_ELF_MAX_SHNUM SHN_LORESERVE

#if defined(__LP64__)
#define SCD_ELF_NATIVE_CLASS ELFCLASS64
#else
#define SCD_ELF_NATIVE_CLASS ELFCLASS32
#endif

uintptr_t ScdElfGetLoadBias(const ScdElf* elf) { return elf->loadBias; }

size_t ScdElfGetFdeNum(const ScdElf* elf) { return elf->ehFrameHdrSize / SCD_ELF_FDE_ENTRY_SIZE; }

/**
 * @brief       get function info based on pc
 * @param [in]  elf:        elf info
 * @param [in]  pc:         program counter
 * @param [out] funcName:   function name
 * @param [in]  len:        function name buffer length
 * @param [out] funcOffset: function offset in file
 * @return      NA
 */
void ScdElfGetFunctionInfo(ScdElf* elf, uintptr_t pc, char* funcName, size_t len, size_t* funcOffset)
{
    SCD_CHK_PTR_ACTION(elf, return);
    SCD_CHK_PTR_ACTION(funcName, return);
    SCD_CHK_PTR_ACTION(funcOffset, return);
    struct ListHead* pos = NULL;
    struct AdiagListNode* node = NULL;
    ScdDlSymbol* symbols = NULL;
    char buf[SCD_FUNC_NAME_LENGTH] = {0};
    // traverse all symbol section to find function symbol
    LIST_FOR_EACH(pos, &elf->symbolList.list)
    {
        node = LIST_ENTRY(pos, struct AdiagListNode, list);
        if (node == NULL) {
            return;
        }
        symbols = (ScdDlSymbol*)node->data;
        for (size_t offset = symbols->symOffset; offset < symbols->symEnd; offset += symbols->symEntrySize) {
            ElfW(Sym)* sym = (ElfW(Sym)*)ScdMemoryGetAddr(elf->memory, offset, sizeof(ElfW(Sym)));
            if (sym == NULL) {
                break;
            }
            // filter function symbol
            if ((sym->st_shndx == SHN_UNDEF) || (ELF64_ST_TYPE(sym->st_info) != STT_FUNC)) {
                continue;
            }

            size_t startOffset = sym->st_value + elf->memory->data + elf->loadBias;
            size_t endOffset = startOffset + sym->st_size;
            if ((pc < startOffset) || (pc >= endOffset)) {
                continue;
            }
            // st_name is the offset of symbol name in string table
            size_t strOffset = symbols->strOffset + sym->st_name;
            if (strOffset >= symbols->strEnd) {
                continue;
            }

            if (ScdMemoryReadString(
                    elf->memory, strOffset, buf, SCD_MIN(SCD_FUNC_NAME_LENGTH, symbols->strEnd - strOffset)) == 0) {
                continue;
            }

            errno_t err = memcpy_s(funcName, len, buf, SCD_MIN(strlen(buf) + 1U, len));
            if (err != EOK) {
                SCD_DLOG_ERR("memcpy_s failed, err=%d.", (int32_t)err);
                return;
            }
            *funcOffset = pc - startOffset;
            return;
        }
    }
}

TraStatus ScdElfStep(ScdElf* elf, uintptr_t pc, ScdRegs* regs, bool isFirstStack)
{
    if (elf->ehFrameHdrOffset == 0) {
        STACKTRACE_LOG_RUN("elf of pc(0x%llx) does not have eh_frame_hdr section.", pc);
        return TRACE_FAILURE;
    }
    ScdDwarf dwarf = {0};
    const ScdDwarfStepArgs args = {ScdRegsGetSp(regs), SCD_UINTPTR_MAX, isFirstStack};
    dwarf.memory = elf->memory;
    dwarf.ehFrameHdrOffset = elf->ehFrameHdrOffset;
    dwarf.loadBias = elf->loadBias;
    SCD_DLOG_DBG("dwarf.ehFrameHdrOffset = 0x%llx, dwarf.loadBias = 0x%llx.", dwarf.ehFrameHdrOffset, dwarf.loadBias);
    dwarf.fdeCount = ScdElfGetFdeNum(elf);
    uintptr_t nextPc = 0;
    // when the address read from the elf file is compared with the address in the memory, bias offset is required
    // pc is the address in the memory, so it needs to be subtracted by the bias offset
    TraStatus ret = ScdDwarfStep(&dwarf, regs, &args, pc - dwarf.loadBias, &nextPc);
    // ScdDwarfStep does not write *nextPc on failure paths, only update pc after a successful step
    if (ret == TRACE_SUCCESS) {
        ScdRegsSetPc(regs, nextPc);
    }
    return ret;
}

STATIC TraStatus ScdElfParseProgramHeaders(ScdElf* elf, ElfW(Ehdr) * ehdr)
{
    size_t phSize = (size_t)ehdr->e_phnum * (size_t)ehdr->e_phentsize;
    for (size_t i = 0; i < phSize; i += ehdr->e_phentsize) {
        ElfW(Phdr)* phdr = (ElfW(Phdr)*)ScdMemoryGetAddr(elf->memory, ehdr->e_phoff + i, sizeof(ElfW(Phdr)));
        SCD_CHK_PTR_ACTION(phdr, return TRACE_FAILURE);

        switch (phdr->p_type) {
            case PT_LOAD:
                if ((phdr->p_flags & SCD_PF_X) == 0) {
                    continue;
                }
                if (elf->loadBiasSave == false) {
                    elf->loadBias = phdr->p_vaddr - phdr->p_offset;
                    elf->loadBiasSave = true;
                }
                break;
            case PT_GNU_EH_FRAME:
                // p_offset/p_memsz 来自不可信文件，必须限制在实际映射范围内，否则后续按其遍历会越界
                // 越界时跳过采集并继续解析其余段，可恢复分支使用 WARN
                if ((phdr->p_offset > elf->memory->size) || (phdr->p_memsz > elf->memory->size - phdr->p_offset)) {
                    SCD_DLOG_WAR(
                        "eh_frame_hdr out of memory range, p_offset=%lu, p_memsz=%lu bytes, memory size=%zu bytes.",
                        (unsigned long)phdr->p_offset, (unsigned long)phdr->p_memsz, elf->memory->size);
                    break;
                }
                elf->ehFrameHdrOffset = phdr->p_offset;
                elf->ehFrameHdrSize = phdr->p_memsz;
                elf->ehFrameHdrLoadBias = phdr->p_vaddr - phdr->p_offset;
                break;
            case PT_DYNAMIC:
                if ((phdr->p_offset > elf->memory->size) || (phdr->p_memsz > elf->memory->size - phdr->p_offset)) {
                    SCD_DLOG_WAR(
                        "dynamic out of memory range, p_offset=%lu, p_memsz=%lu bytes, memory size=%zu bytes.",
                        (unsigned long)phdr->p_offset, (unsigned long)phdr->p_memsz, elf->memory->size);
                    break;
                }
                elf->dynamicOffset = phdr->p_offset;
                elf->dynamicSize = phdr->p_memsz;
                break;
            default:
                break;
        }
    }
    return TRACE_SUCCESS;
}

STATIC TraStatus ScdElfGetStringSectionHeader(ScdElf* elf, ElfW(Ehdr) * ehdr, size_t* secOffset, size_t* secSize)
{
    ElfW(Shdr)* shdr = ScdMemoryGetAddr(
        elf->memory, ehdr->e_shoff + (uintptr_t)ehdr->e_shstrndx * (uintptr_t)ehdr->e_shentsize, sizeof(ElfW(Shdr)));
    if (shdr == NULL) {
        SCD_DLOG_ERR("read memory failed, get string table section header failed.");
        return TRACE_FAILURE;
    }
    *secOffset = shdr->sh_offset;
    *secSize = shdr->sh_size;
    return TRACE_SUCCESS;
}

STATIC void ScdElfHandleNote(ScdElf* elf, ElfW(Shdr) * shdr, size_t secOffset, size_t secSize)
{
    if (shdr->sh_name >= secSize) {
        return;
    }
    char name[SCD_ELF_SH_NAME_LENGTH] = {0};
    if (ScdMemoryReadString(elf->memory, secOffset + shdr->sh_name, name, sizeof(name)) == 0) {
        return;
    }
    if (strcmp(name, ".note.gnu.build-id") == 0) {
        elf->buildIdOffset = shdr->sh_offset;
        elf->buildIdSize = shdr->sh_size;
    }
    return;
}

STATIC TraStatus ScdElfHandleDynsym(ScdElf* elf, ElfW(Ehdr) * ehdr, ElfW(Shdr) * shdr)
{
    if (shdr->sh_link >= ehdr->e_shnum) {
        return TRACE_SUCCESS;
    }
    // sh_entsize/sh_size 来自不可信文件：entsize 为 0 或与 Sym 大小不一致时，
    // ScdElfGetFunctionInfo 的 offset += symEntrySize 遍历会错位或死循环（sh_size 非零时永不终止）
    if ((shdr->sh_entsize != sizeof(ElfW(Sym))) || (shdr->sh_size % shdr->sh_entsize != 0) ||
        (shdr->sh_offset > elf->memory->size) || (shdr->sh_size > elf->memory->size - shdr->sh_offset)) {
        SCD_DLOG_ERR(
            "invalid symbol table, sh_offset=%lu, sh_size=%lu bytes, memory size=%zu bytes, sh_entsize=%lu "
            "(expect %zu bytes).",
            (unsigned long)shdr->sh_offset, (unsigned long)shdr->sh_size, elf->memory->size,
            (unsigned long)shdr->sh_entsize, sizeof(ElfW(Sym)));
        return TRACE_FAILURE;
    }
    ElfW(Shdr)* strShdr = (ElfW(Shdr)*)ScdMemoryGetAddr(
        elf->memory, ehdr->e_shoff + (uintptr_t)shdr->sh_link * (uintptr_t)ehdr->e_shentsize, sizeof(ElfW(Shdr)));
    SCD_CHK_PTR_ACTION(strShdr, return TRACE_FAILURE);

    if (strShdr->sh_type != SHT_STRTAB) {
        return TRACE_SUCCESS;
    }
    ScdDlSymbol* symbol = (ScdDlSymbol*)AdiagMalloc(sizeof(ScdDlSymbol));
    SCD_CHK_PTR_ACTION(symbol, return TRACE_FAILURE);

    symbol->symOffset = shdr->sh_offset;
    symbol->symEnd = shdr->sh_offset + shdr->sh_size;
    symbol->symEntrySize = shdr->sh_entsize;
    symbol->strOffset = strShdr->sh_offset;
    symbol->strEnd = strShdr->sh_offset + strShdr->sh_size;

    AdiagStatus adiagRet = AdiagListInsert(&elf->symbolList, symbol);
    if (adiagRet != ADIAG_SUCCESS) {
        SCD_DLOG_ERR("add symbol to list failed.");
        ADIAG_SAFE_FREE(symbol);
        return TRACE_FAILURE;
    }
    return TRACE_SUCCESS;
}

STATIC TraStatus ScdElfHandleProgbits(ScdElf* elf, ElfW(Shdr) * shdr, size_t secOffset, size_t secSize)
{
    if (shdr->sh_name >= secSize) {
        return TRACE_SUCCESS;
    }
    char name[SCD_ELF_SH_NAME_LENGTH] = {0};
    if (ScdMemoryReadString(elf->memory, secOffset + shdr->sh_name, name, sizeof(name)) == 0) {
        SCD_DLOG_ERR("read memory failed, get SHT_PROGBITS section failed.");
        return TRACE_FAILURE;
    }
    // sh_offset/sh_size 来自不可信文件，必须限制在实际映射范围内
    if ((shdr->sh_offset > elf->memory->size) || (shdr->sh_size > elf->memory->size - shdr->sh_offset)) {
        // 可恢复分支：跳过本 section 继续解析，与本 PR 其他同类分支一致使用 WARN
        SCD_DLOG_WAR(
            "section %s out of memory range, sh_offset=%lu, sh_size=%lu bytes, memory size=%zu bytes.", name,
            (unsigned long)shdr->sh_offset, (unsigned long)shdr->sh_size, elf->memory->size);
        return TRACE_SUCCESS;
    }
    if (strcmp(name, ".eh_frame") == 0) {
        elf->ehFrameOffset = shdr->sh_offset;
        elf->ehFrameSize = shdr->sh_size;
        elf->ehFrameLoadBias = shdr->sh_addr - shdr->sh_offset;
    } else if (strcmp(name, ".eh_frame_hdr") == 0 && elf->ehFrameHdrOffset == 0) {
        elf->ehFrameHdrOffset = shdr->sh_offset;
        elf->ehFrameHdrSize = shdr->sh_size;
        elf->ehFrameHdrLoadBias = shdr->sh_addr - shdr->sh_offset;
    } else {
        ;
    }
    return TRACE_SUCCESS;
}

STATIC TraStatus ScdElfParseSectionHeaders(ScdElf* elf, ElfW(Ehdr) * ehdr)
{
    size_t secOffset = 0;
    size_t secSize = 0;
    // get section header entry that contains the section names
    if (ehdr->e_shstrndx < ehdr->e_shnum) {
        if (ScdElfGetStringSectionHeader(elf, ehdr, &secOffset, &secSize) != TRACE_SUCCESS) {
            return TRACE_FAILURE;
        }
    }
    size_t ehSize = (size_t)ehdr->e_shnum * (size_t)ehdr->e_shentsize;
    for (size_t i = ehdr->e_shentsize; i < ehSize; i += ehdr->e_shentsize) {
        ElfW(Shdr)* shdr = (ElfW(Shdr)*)ScdMemoryGetAddr(elf->memory, ehdr->e_shoff + i, sizeof(ElfW(Shdr)));
        if (shdr == NULL) {
            SCD_DLOG_ERR("read memory failed, get section[%zu] failed.", i);
            return TRACE_FAILURE;
        }
        switch (shdr->sh_type) {
            case SHT_NOTE: {
                ScdElfHandleNote(elf, shdr, secOffset, secSize);
                break;
            }
            case SHT_SYMTAB:
            case SHT_DYNSYM: {
                if (ScdElfHandleDynsym(elf, ehdr, shdr) != TRACE_SUCCESS) {
                    return TRACE_FAILURE;
                }
                break;
            }
            case SHT_PROGBITS: {
                if (ScdElfHandleProgbits(elf, shdr, secOffset, secSize) != TRACE_SUCCESS) {
                    return TRACE_FAILURE;
                }
                break;
            }
            default:
                break;
        }
    }
    return TRACE_SUCCESS;
}

// EI_CLASS 取值转可读名称，用于日志定位（ELFCLASSNONE=0/ELFCLASS32=1/ELFCLASS64=2，其余为垃圾数据）
STATIC const char* ScdElfClassName(uint8_t eiClass)
{
    switch (eiClass) {
        case ELFCLASSNONE:
            return "ELFCLASSNONE";
        case ELFCLASS32:
            return "ELFCLASS32";
        case ELFCLASS64:
            return "ELFCLASS64";
        default:
            return "UNKNOWN";
    }
}

STATIC TraStatus ScdElfCheckValid(ElfW(Ehdr) * ehdr)
{
    // check magic
    if (strncmp((const char*)ehdr->e_ident, (const char*)ELFMAG, SELFMAG) != 0) {
        SCD_DLOG_ERR("elf valid check failed, ehdr->e_ident = %s.", ehdr->e_ident);
        return TRACE_FAILURE;
    }

    // EI_CLASS 必须与本机位数一致，否则按本机结构体解析会错位读取
    if (ehdr->e_ident[EI_CLASS] != SCD_ELF_NATIVE_CLASS) {
        SCD_DLOG_ERR(
            "elf class mismatch, ei_class=%s(%u), expect=%s(%u).", ScdElfClassName(ehdr->e_ident[EI_CLASS]),
            ehdr->e_ident[EI_CLASS], ScdElfClassName(SCD_ELF_NATIVE_CLASS), SCD_ELF_NATIVE_CLASS);
        return TRACE_FAILURE;
    }

    // 程序头表遍历按 sizeof(Phdr) 步进，e_phentsize 不一致会错位解析
    if ((ehdr->e_phnum != 0) && (ehdr->e_phentsize != sizeof(ElfW(Phdr)))) {
        SCD_DLOG_ERR("invalid e_phentsize=%u bytes, expect=%zu bytes.", ehdr->e_phentsize, sizeof(ElfW(Phdr)));
        return TRACE_FAILURE;
    }
    // 节头表遍历按 sizeof(Shdr) 步进，e_shentsize 不一致会错位解析
    if ((ehdr->e_shnum != 0) && (ehdr->e_shentsize != sizeof(ElfW(Shdr)))) {
        SCD_DLOG_ERR("invalid e_shentsize=%u bytes, expect=%zu bytes.", ehdr->e_shentsize, sizeof(ElfW(Shdr)));
        return TRACE_FAILURE;
    }
    // PN_XNUM 仅是程序头数的扩展哨兵（真实数量存放在节头 0），按固定字段无法安全解析，直接拒绝
    if (ehdr->e_phnum == PN_XNUM) {
        SCD_DLOG_ERR("unexpected PN_XNUM, e_phnum=%u.", ehdr->e_phnum);
        return TRACE_FAILURE;
    }
    // e_shnum 的扩展哨兵是 0：e_shnum == 0 且 e_shoff != 0 表示真实节数存放在节头 0 的 sh_size，
    // 本实现不支持扩展计数，直接拒绝；e_shnum == 0 且 e_shoff == 0 表示确无节头表，正常通过
    if ((ehdr->e_shnum == 0) && (ehdr->e_shoff != 0)) {
        SCD_DLOG_ERR(
            "extended section count is not supported, e_shnum=0, e_shoff=%llu bytes.",
            (unsigned long long)ehdr->e_shoff);
        return TRACE_FAILURE;
    }
    if ((ehdr->e_phnum > SCD_ELF_MAX_PHNUM) || (ehdr->e_shnum > SCD_ELF_MAX_SHNUM)) {
        SCD_DLOG_ERR(
            "phnum/shnum out of range, e_phnum=%u (max %u), e_shnum=%u (max %u).", ehdr->e_phnum, SCD_ELF_MAX_PHNUM,
            ehdr->e_shnum, SCD_ELF_MAX_SHNUM);
        return TRACE_FAILURE;
    }
    if (ehdr->e_shstrndx != SHN_UNDEF && ehdr->e_shstrndx >= ehdr->e_shnum) {
        SCD_DLOG_ERR("invalid e_shstrndx=%u, e_shnum=%u.", ehdr->e_shstrndx, ehdr->e_shnum);
        return TRACE_FAILURE;
    }

    return TRACE_SUCCESS;
}

/*
 * 回绕安全校验表项范围：off + count * entSize 必须整体落在 [0, memory->size] 内。
 * 直接用 off + count * entSize 比较在 64 位下会回绕绕过检查。
 */
STATIC TraStatus ScdElfCheckTableRange(const ScdMemory* memory, uintptr_t off, uint64_t count, size_t entSize)
{
    if (count == 0) {
        return TRACE_SUCCESS; // 无表项时不校验偏移
    }
    if (off > memory->size) {
        SCD_DLOG_ERR("table offset out of range, off=%lu, memory size=%zu bytes.", (unsigned long)off, memory->size);
        return TRACE_FAILURE;
    }
    size_t avail = memory->size - off;
    if ((entSize == 0) || (count > avail / entSize)) {
        SCD_DLOG_ERR(
            "table entry out of range, off=%lu, count=%llu, entSize=%zu bytes, available=%zu bytes.",
            (unsigned long)off, (unsigned long long)count, entSize, avail);
        return TRACE_FAILURE;
    }
    return TRACE_SUCCESS;
}

STATIC TraStatus ScdElfParse(ScdElf* elf)
{
    // get ELF header
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)ScdMemoryGetAddr(elf->memory, 0, sizeof(ElfW(Ehdr)));
    SCD_CHK_PTR_ACTION(ehdr, return TRACE_FAILURE);

    TraStatus ret = ScdElfCheckValid(ehdr);
    if (ret != TRACE_SUCCESS) {
        return TRACE_FAILURE;
    }

    // e_phoff/e_shoff 来自不可信文件，回绕安全校验表范围，防止回绕指针绕过后续边界检查
    ret = ScdElfCheckTableRange(elf->memory, ehdr->e_phoff, ehdr->e_phnum, ehdr->e_phentsize);
    if (ret != TRACE_SUCCESS) {
        return TRACE_FAILURE;
    }
    ret = ScdElfCheckTableRange(elf->memory, ehdr->e_shoff, ehdr->e_shnum, ehdr->e_shentsize);
    if (ret != TRACE_SUCCESS) {
        return TRACE_FAILURE;
    }

    ret = ScdElfParseProgramHeaders(elf, ehdr);
    if (ret != TRACE_SUCCESS) {
        return TRACE_FAILURE;
    }

    ret = ScdElfParseSectionHeaders(elf, ehdr);
    if (ret != TRACE_SUCCESS) {
        return TRACE_FAILURE;
    }

    return TRACE_SUCCESS;
}

/**
 * @brief       load elf info from memory
 * @param [in]  elf:       elf info
 * @param [in]  pid:       process id
 * @param [in]  memory:    dynamic library memory
 * @return      TraStatus
 */
TraStatus ScdElfLoad(ScdElf* elf, int32_t pid, ScdMemory* memory)
{
    SCD_CHK_PTR_ACTION(elf, return TRACE_FAILURE);
    elf->pid = pid;
    elf->memory = memory;

    TraStatus ret = ScdElfParse(elf);
    if (ret != TRACE_SUCCESS) {
        return TRACE_FAILURE;
    }

    return TRACE_SUCCESS;
}

/**
 * @brief       init elf info
 * @param [in]  elf:       elf info
 * @return      TraStatus
 */
TraStatus ScdElfInit(ScdElf* elf)
{
    (void)memset_s(elf, sizeof(ScdElf), 0, sizeof(ScdElf));
    elf->loadBiasSave = false;
    return AdiagListInit(&elf->symbolList);
}

/**
 * @brief       uinit elf info
 * @param [in]  elf:       elf info
 * @return      NA
 */
void ScdElfUninit(ScdElf* elf)
{
    ScdDlSymbol* node = (ScdDlSymbol*)AdiagListTakeOut(&elf->symbolList);
    while (node != NULL) {
        ADIAG_SAFE_FREE(node);
        node = (ScdDlSymbol*)AdiagListTakeOut(&elf->symbolList);
    }
}
