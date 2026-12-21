/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"

#include "scd_elf.h"
#include "scd_regs.h"
#include "scd_dwarf.h"
#include "scd_memory.h"
#include <string.h>
#include <elf.h>
#include <link.h>

namespace {
constexpr uintptr_t SCD_UT_TEST_PC = 0x4000000ULL;              // 测试用当前帧 PC
constexpr uintptr_t SCD_UT_SENTINEL_PC = 0x1234567890abcdefULL; // 哨兵 PC，用于检测失败路径是否污染寄存器上下文
constexpr size_t SCD_UT_EH_FRAME_HDR_OFFSET = 0x1000U; // 非零 eh_frame_hdr 偏移
constexpr size_t SCD_UT_EH_FRAME_HDR_SIZE = 0x40U;     // eh_frame_hdr 大小
} // namespace

class ScdElfUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        elf.ehFrameHdrOffset = SCD_UT_EH_FRAME_HDR_OFFSET;
        elf.ehFrameHdrSize = SCD_UT_EH_FRAME_HDR_SIZE;
        ScdRegsSetPc(&regs, SCD_UT_SENTINEL_PC);
    }

    virtual void TearDown() { GlobalMockObject::verify(); }

    ScdElf elf = {0};
    ScdRegs regs = {0};
};

// 缺陷用例：ScdDwarfStep 失败路径不写 nextPc 出参，ScdElfStep 不得使用未初始化的 nextPc 污染寄存器上下文
TEST_F(ScdElfUtest, TestScdElfStepDwarfFailureKeepsPc)
{
    // 模拟失败路径：直接返回 TRACE_FAILURE，不写 nextPc 出参
    MOCKER(ScdDwarfStep).stubs().will(returnValue(TRACE_FAILURE));
    EXPECT_EQ(ScdElfStep(&elf, SCD_UT_TEST_PC, &regs, false), TRACE_FAILURE);
    // 失败路径不得修改寄存器上下文中的 PC
    EXPECT_EQ(ScdRegsGetPc(&regs), SCD_UT_SENTINEL_PC);
}

// 正常路径：ScdDwarfStep 成功写出 nextPc，ScdElfStep 更新 PC
TEST_F(ScdElfUtest, TestScdElfStepDwarfSuccessUpdatesPc)
{
    uintptr_t nextPc = 0x5000ULL;
    MOCKER(ScdDwarfStep)
        .stubs()
        .with(any(), any(), any(), any(), outBoundP(&nextPc, sizeof(uintptr_t)))
        .will(returnValue(TRACE_SUCCESS));
    EXPECT_EQ(ScdElfStep(&elf, SCD_UT_TEST_PC, &regs, true), TRACE_SUCCESS);
    EXPECT_EQ(ScdRegsGetPc(&regs), nextPc);
}

// 终止语义：ScdDwarfStep 成功且 nextPc 为 0，ScdElfStep 应将 PC 置 0（调用方依赖 PC==0 停止回溯）
TEST_F(ScdElfUtest, TestScdElfStepDwarfSuccessZeroPc)
{
    uintptr_t nextPc = 0;
    MOCKER(ScdDwarfStep)
        .stubs()
        .with(any(), any(), any(), any(), outBoundP(&nextPc, sizeof(uintptr_t)))
        .will(returnValue(TRACE_SUCCESS));
    EXPECT_EQ(ScdElfStep(&elf, SCD_UT_TEST_PC, &regs, false), TRACE_SUCCESS);
    EXPECT_EQ(ScdRegsGetPc(&regs), 0U);
}

// 早退路径：无 eh_frame_hdr 段时直接失败，不应调用 ScdDwarfStep
TEST_F(ScdElfUtest, TestScdElfStepNoEhFrameHdr)
{
    elf.ehFrameHdrOffset = 0;
    MOCKER(ScdDwarfStep).expects(never());
    EXPECT_EQ(ScdElfStep(&elf, SCD_UT_TEST_PC, &regs, false), TRACE_FAILURE);
}

namespace {
constexpr size_t SCD_UT_ELF_BUF_SIZE = 512U;
constexpr int32_t SCD_UT_ELF_PID = 1;

// 构造仅含合法 magic 的最小 ELF 头，字段默认值均为安全值
static void UtElfHeaderInit(ElfW(Ehdr) * ehdr)
{
    (void)memset_s(ehdr, sizeof(ElfW(Ehdr)), 0, sizeof(ElfW(Ehdr)));
    (void)memcpy_s(ehdr->e_ident, sizeof(ehdr->e_ident), ELFMAG, SELFMAG);
    // 与被测代码 SCD_ELF_NATIVE_CLASS 保持同一来源：非 LP64 构建下取 ELFCLASS32，避免用例语义反转
    ehdr->e_ident[EI_CLASS] = (sizeof(void*) == 8U) ? ELFCLASS64 : ELFCLASS32;
    ehdr->e_ident[EI_DATA] = ELFDATA2LSB;
    ehdr->e_phentsize = sizeof(ElfW(Phdr));
    ehdr->e_shentsize = sizeof(ElfW(Shdr));
    ehdr->e_phnum = 0;
    ehdr->e_shnum = 0;
    ehdr->e_shstrndx = SHN_UNDEF;
}

static void UtElfMemoryInit(ScdMemory* memory, uint8_t* buf, size_t size)
{
    ScdMemoryInitLocal(memory);
    memory->data = (uintptr_t)buf;
    memory->size = size;
}
} // namespace

// 缺陷用例：e_phoff=0xFFFFFFFFFFFFFFF8 使 offset+sizeof(Phdr) 64 位回绕成小值，绕过边界检查后解引用 data-8 野指针
TEST_F(ScdElfUtest, TestScdElfLoadPhoffWraparoundRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_phnum = 1;
    ehdr->e_phoff = (uint64_t)0 - (uint64_t)sizeof(ElfW(Phdr)) + 48U; // +sizeof(Phdr) 后回绕为 48

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：e_shoff 回绕后指向 ELF 头自身，section 头解析读取错位数据
TEST_F(ScdElfUtest, TestScdElfLoadShoffWraparoundRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 2;
    ehdr->e_shstrndx = SHN_UNDEF;
    ehdr->e_shoff = (uint64_t)0 - (uint64_t)sizeof(ElfW(Shdr)); // +sizeof(Shdr) 后回绕为 0

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：e_phentsize 与本机 Phdr 大小不一致时按错误步长遍历程序头表
TEST_F(ScdElfUtest, TestScdElfLoadPhentsizeMismatchRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_phnum = 1;
    ehdr->e_phentsize = 48; // != sizeof(ElfW(Phdr))
    ehdr->e_phoff = 64;

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：EI_CLASS 与本机位数不一致（32 位 ELF 头喂给 64 位解析器）
TEST_F(ScdElfUtest, TestScdElfLoadClassMismatchRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_ident[EI_CLASS] = (sizeof(void*) == 8U) ? ELFCLASS32 : ELFCLASS64; // 与本机相反的位宽

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 正常路径：合法最小 ELF 应解析成功，避免校验过严误伤
TEST_F(ScdElfUtest, TestScdElfLoadMinimalValidSucceeds)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_SUCCESS, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：PT_GNU_EH_FRAME 的 p_offset/p_memsz 超出文件实际大小，不得采集为 eh_frame_hdr 范围
TEST_F(ScdElfUtest, TestScdElfLoadEhFrameHdrRangeChecked)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_phnum = 1;
    ehdr->e_phoff = 64;
    ElfW(Phdr)* phdr = (ElfW(Phdr)*)&buf[64];
    phdr->p_type = PT_GNU_EH_FRAME;
    phdr->p_offset = 8;
    phdr->p_memsz = 0x10000; // 8 + 0x10000 远超 512 字节文件

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_SUCCESS, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    EXPECT_EQ(0U, elf.ehFrameHdrOffset);
    ScdElfUninit(&elf);
}

// 正常路径：范围内的 PT_GNU_EH_FRAME 应被正常采集
TEST_F(ScdElfUtest, TestScdElfLoadEhFrameHdrInRangeCaptured)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_phnum = 1;
    ehdr->e_phoff = 64;
    ElfW(Phdr)* phdr = (ElfW(Phdr)*)&buf[64];
    phdr->p_type = PT_GNU_EH_FRAME;
    phdr->p_offset = 128;
    phdr->p_memsz = 64; // 128 + 64 <= 512

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_SUCCESS, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    EXPECT_EQ(128U, elf.ehFrameHdrOffset);
    EXPECT_EQ(64U, elf.ehFrameHdrSize);
    ScdElfUninit(&elf);
}

// 缺陷用例：e_shentsize 与本机 Shdr 大小不一致时按错误步长遍历节头表
TEST_F(ScdElfUtest, TestScdElfLoadShentsizeMismatchRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 2;
    ehdr->e_shentsize = 32; // != sizeof(ElfW(Shdr))
    ehdr->e_shoff = 64;

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：PN_XNUM 表示真实数量存于节头 0，固定字段无法安全解析，必须拒绝
TEST_F(ScdElfUtest, TestScdElfLoadPnXnumRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_phnum = PN_XNUM;

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：e_phnum/e_shnum 超过保留区上界，异常数据直接拒绝
TEST_F(ScdElfUtest, TestScdElfLoadPhnumShnumRangeRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 0xfff0U; // > SHN_LORESERVE(0xff00)

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：e_shstrndx 超出节头数量，字符串表索引非法
TEST_F(ScdElfUtest, TestScdElfLoadShstrndxRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 2;
    ehdr->e_shoff = 64;
    ehdr->e_shstrndx = 5; // >= e_shnum

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：EI_CLASS 为 ELFCLASSNONE（0）时按本机结构体解析会错位，同时覆盖类名映射的 NONE 分支
TEST_F(ScdElfUtest, TestScdElfLoadClassNoneRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_ident[EI_CLASS] = ELFCLASSNONE;

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 缺陷用例：PT_DYNAMIC 的 p_offset/p_memsz 超出文件实际大小时跳过采集，解析整体仍成功
TEST_F(ScdElfUtest, TestScdElfLoadDynamicRangeChecked)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_phnum = 1;
    ehdr->e_phoff = 64;
    ElfW(Phdr)* phdr = (ElfW(Phdr)*)&buf[64];
    phdr->p_type = PT_DYNAMIC;
    phdr->p_offset = 8;
    phdr->p_memsz = 0x10000; // 8 + 0x10000 远超 512 字节文件

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_SUCCESS, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    EXPECT_EQ(0U, elf.dynamicOffset);
    ScdElfUninit(&elf);
}

// 缺陷用例：SHT_PROGBITS 节的 sh_offset/sh_size 超出文件实际大小时跳过采集，解析整体仍成功
TEST_F(ScdElfUtest, TestScdElfLoadProgbitsRangeChecked)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 3;
    ehdr->e_shoff = 64;
    ehdr->e_shstrndx = 1; // 节 1 作为字符串表
    // 节 1：字符串表，内容 "\0.eh_frame"
    ElfW(Shdr)* strShdr = (ElfW(Shdr)*)&buf[128];
    strShdr->sh_type = SHT_STRTAB;
    strShdr->sh_offset = 0x150;
    strShdr->sh_size = 32;
    (void)memcpy_s(&buf[0x150], sizeof(buf) - 0x150, ".eh_frame", strlen(".eh_frame"));
    // 节 2：越界的 SHT_PROGBITS
    ElfW(Shdr)* progbitsShdr = (ElfW(Shdr)*)&buf[192];
    progbitsShdr->sh_type = SHT_PROGBITS;
    progbitsShdr->sh_name = 1;       // 指向 ".eh_frame"
    progbitsShdr->sh_offset = 8;
    progbitsShdr->sh_size = 0x10000; // 8 + 0x10000 远超 512 字节文件

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_SUCCESS, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    EXPECT_EQ(0U, elf.ehFrameOffset);
    ScdElfUninit(&elf);
}

// 缺陷用例：e_shoff 在映射范围内但表项数量超出剩余空间，回绕安全校验必须拒绝
TEST_F(ScdElfUtest, TestScdElfLoadTableEntryRangeRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 2;
    ehdr->e_shoff = 448; // avail = 512 - 448 = 64，仅容纳 1 个 Shdr
    ehdr->e_shstrndx = SHN_UNDEF;

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 检视意见复现用例：e_shnum == 0 且 e_shoff != 0 表示真实节数在节头 0（扩展计数），不是"无节头表"，
// 之前会被静默当作无节表处理；修复后显式拒绝
TEST_F(ScdElfUtest, TestScdElfLoadExtendedShnumRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 0;
    ehdr->e_shoff = 64; // 扩展计数：真实节数存放在节头 0 的 sh_size

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}

// 检视意见复现用例：符号表 sh_entsize 为 0（且 sh_size 非零）会让符号遍历 offset += 0 永不前进，
// 修复前挂死、修复后解析失败
TEST_F(ScdElfUtest, TestScdElfLoadSymtabZeroEntsizeRejected)
{
    uint8_t buf[SCD_UT_ELF_BUF_SIZE] = {0};
    ElfW(Ehdr)* ehdr = (ElfW(Ehdr)*)buf;
    UtElfHeaderInit(ehdr);
    ehdr->e_shnum = 3;
    ehdr->e_shoff = 64;
    ehdr->e_shstrndx = 1;
    // 节 1：字符串表
    ElfW(Shdr)* strShdr = (ElfW(Shdr)*)&buf[128];
    strShdr->sh_type = SHT_STRTAB;
    strShdr->sh_offset = 0x150;
    strShdr->sh_size = 32;
    // 节 2：SYMTAB，sh_link=1 指向字符串表，sh_entsize=0 且 sh_size 非零
    ElfW(Shdr)* symShdr = (ElfW(Shdr)*)&buf[192];
    symShdr->sh_type = SHT_SYMTAB;
    symShdr->sh_link = 1;
    symShdr->sh_info = 0;
    symShdr->sh_offset = 0x180;
    symShdr->sh_size = 24;
    symShdr->sh_entsize = 0;

    ScdMemory memory;
    UtElfMemoryInit(&memory, buf, sizeof(buf));
    ScdElfInit(&elf);
    EXPECT_EQ(TRACE_FAILURE, ScdElfLoad(&elf, SCD_UT_ELF_PID, &memory));
    ScdElfUninit(&elf);
}
