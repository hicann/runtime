/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"

#include "scd_dl.h"
#include "scd_maps.h"
#include "scd_dwarf.h"
#include "adiag_utils.h"
#include <elf.h>
#include <link.h>
#include "stacktrace_unwind_instr.h"

extern "C" {
typedef struct FDECtrlBlock {
    uintptr_t funcStart;
    void* unwindEntryAddr;
} FDECtrlBlock;
// FDE entry in the binary search table
typedef struct FdeEntry {
    int32_t initLocOffset; // location addr offset relative to eh_frame_hdr addr
    int32_t fdeTableOffset;
} FdeEntry;
typedef struct TraceUnwindEhFrameHdrInfo {
    uint8_t ucVersion;       /* the version of eh_frame_hdr always 1 */
    uint8_t ucEhframeptrEnc; /* the encode type of eh_frame_hdr */
    uint8_t ucFDECountEnc;   /* the encode type of FDE count */
    uint8_t ucTabEnc;        /* the encode type of table */
    uint8_t ucSearchTblFlag; /* the flag of table present 1:present 0:no present */
    uint8_t ucReserved[3];   /* the reserved */
    uintptr_t uvFrameAddr;   /* the start of frame */
    size_t uvFDECount;       /* the num of FDE */
    uintptr_t uvTblStatAddr; /* the table addr */
} TraceUnwindEhFrameHdrInfo;
TraStatus TraceGetEhFrameHdrAddr(uintptr_t pc, ScdDwarf* dwarf);
TraStatus TraceParseFrameHdrAddr(uintptr_t ehFrameHdrAddr, TraceUnwindEhFrameHdrInfo* ehFrameHdrInfo);
TraStatus TraceParseFde(
    ScdDwarf* dwarf, uintptr_t fdeAddr, TraceFrameRegStateInfo* frameRegState, TraceAddrRange* initIns,
    TraceAddrRange* ins);
FdeEntry* TraceSearchFdeOffsetTable(ScdDwarf* dwarf, uintptr_t uvTblStatAddr, uintptr_t pc);
TraStatus TraceCallstackParse(
    ScdDwarf* dwarf, uintptr_t pc, const ScdDwarfStepArgs* args, ScdRegs* regs, TraceFrameRegStateInfo* frameRegState,
    FDECtrlBlock* ctrlBlock);
TraStatus TraceUnwinRegUpdate(
    ScdDwarf* dwarf, TraceFrameRegStateInfo* frameRegState, ScdRegs* regs, const ScdDwarfStepArgs* args);
}

class ScdDwarfUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        dwarf.memory = &memory;
        ScdMemoryInitLocal(&memory);
        system("rm -rf " LLT_TEST_DIR "/*");
        system("mkdir -p " LLT_TEST_DIR);
    }

    virtual void TearDown()
    {
        system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] End test case");
        GlobalMockObject::verify();
        system("rm -rf " LLT_TEST_DIR);
    }

    static void SetUpTestCase() {}

    static void TearDownTestCase() {}
    ScdDwarf dwarf;
    ScdMemory memory;
};

TEST_F(ScdDwarfUtest, TestScdDwarfStep)
{
    ScdRegs regs;
    ScdDwarfStepArgs args;
    uintptr_t pc;
    uintptr_t nextPc;
    TraceUnwindEhFrameHdrInfo ehFrameHdrInfo;
    MOCKER(TraceGetEhFrameHdrAddr).stubs().will(returnValue(TRACE_SUCCESS));
    MOCKER(TraceParseFrameHdrAddr).stubs().will(returnValue(TRACE_FAILURE)).then(returnValue(TRACE_SUCCESS));
    EXPECT_EQ(ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc), TRACE_FAILURE);
    EXPECT_EQ(ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc), TRACE_FAILURE);
    GlobalMockObject::verify();
    MOCKER(TraceGetEhFrameHdrAddr).stubs().will(returnValue(TRACE_SUCCESS));
    ehFrameHdrInfo.ucSearchTblFlag = 1;
    MOCKER(TraceParseFrameHdrAddr)
        .stubs()
        .with(any(), outBoundP(&ehFrameHdrInfo, sizeof(TraceUnwindEhFrameHdrInfo*)))
        .will(returnValue(TRACE_SUCCESS));
    FdeEntry entry = {1, 1};
    MOCKER(TraceSearchFdeOffsetTable).stubs().will(returnValue(&entry));
    MOCKER(TraceCallstackParse).stubs().will(returnValue(TRACE_FAILURE));
    EXPECT_EQ(ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc), TRACE_FAILURE);
    EXPECT_EQ(ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc), TRACE_FAILURE);
    EXPECT_EQ(ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc), TRACE_FAILURE);
}

TEST_F(ScdDwarfUtest, TestTraceCallstackParse)
{
    uintptr_t pc = 5;
    ScdDwarfStepArgs args;
    FDECtrlBlock ctrlBlock;
    ScdRegs regs;
    TraceFrameRegStateInfo frameRegState;
    frameRegState.pc = 1;
    frameRegState.range = 2;
    MOCKER(TraceParseFde)
        .stubs()
        .with(any(), any(), outBoundP(&frameRegState, sizeof(TraceFrameRegStateInfo*)), any(), any())
        .will(returnValue(TRACE_SUCCESS));
    EXPECT_EQ(TraceCallstackParse(&dwarf, pc, &args, &regs, &frameRegState, &ctrlBlock), TRACE_FAILURE);
    GlobalMockObject::verify();

    frameRegState.pc = 4;
    frameRegState.range = 2;
    MOCKER(TraceParseFde)
        .stubs()
        .with(any(), any(), outBoundP(&frameRegState, sizeof(TraceFrameRegStateInfo*)), any(), any())
        .will(returnValue(TRACE_FAILURE))
        .then(returnValue(TRACE_SUCCESS));

    MOCKER(TraceUnwindParseFn)
        .stubs()
        .will(returnValue(TRACE_FAILURE))
        .then(returnValue(TRACE_SUCCESS))
        .then(returnValue(TRACE_FAILURE))
        .then(returnValue(TRACE_SUCCESS));
    MOCKER(TraceUnwinRegUpdate).stubs().will(returnValue(TRACE_FAILURE)).then(returnValue(TRACE_SUCCESS));
    EXPECT_EQ(TraceCallstackParse(&dwarf, pc, &args, &regs, &frameRegState, &ctrlBlock), TRACE_FAILURE);
    EXPECT_EQ(TraceCallstackParse(&dwarf, pc, &args, &regs, &frameRegState, &ctrlBlock), TRACE_FAILURE);
    EXPECT_EQ(TraceCallstackParse(&dwarf, pc, &args, &regs, &frameRegState, &ctrlBlock), TRACE_FAILURE);
    EXPECT_EQ(TraceCallstackParse(&dwarf, pc, &args, &regs, &frameRegState, &ctrlBlock), TRACE_FAILURE);
}
// 缺陷用例：fdeCount 来自不可信的 p_memsz/sh_size，与实际映射大小无关联；
// TraceSearchFdeOffsetTable 二分访问 fdeItem[mid] 必须收敛在映射区内，否则越界读导致 SIGSEGV
TEST_F(ScdDwarfUtest, TestScdDwarfStepFdeCountClamped)
{
    // 构造最小 eh_frame_hdr：version=1, ehframeptrEnc=UDATA4, fdeCountEnc=UDATA4, tabEnc=DATAREL|DATA4
    uint8_t buf[64] = {0};
    buf[0] = 1;    // version
    buf[1] = 0x03; // DW_EH_PE_UDATA4
    buf[2] = 0x03; // DW_EH_PE_UDATA4
    buf[3] = 0x3b; // DW_EH_PE_DATAREL | DW_EH_PE_DATA4
    uint32_t frameAddr = 0x10;
    uint32_t tableCount = 1;
    (void)memcpy_s(&buf[4], sizeof(frameAddr), &frameAddr, sizeof(frameAddr));
    (void)memcpy_s(&buf[8], sizeof(tableCount), &tableCount, sizeof(tableCount));

    memory.data = (uintptr_t)buf;
    memory.size = sizeof(buf);
    dwarf.ehFrameHdrOffset = 0;
    dwarf.loadBias = 0;
    dwarf.fdeCount = 0x1000000; // 模拟 ehFrameHdrSize 超大（来自不可信 p_memsz），远超 64 字节映射

    ScdRegs regs = {0};
    ScdDwarfStepArgs args = {0};
    uintptr_t pc = 0x1234;
    uintptr_t nextPc = 0;
    // 修复后：二分上界收敛到映射区内条目数，解析在表内进行并优雅失败；修复前此处越界读直接 SIGSEGV
    EXPECT_EQ(TRACE_FAILURE, ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc));
}

// 评审意见(P1)复现用例：fdeCount==0（ehFrameHdrSize 为 0~7 时 ScdElfGetFdeNum 为 0）时
// TraceSearchFdeOffsetTable 返回 NULL，ScdDwarfStep 必须优雅失败而不是解引用空指针
TEST_F(ScdDwarfUtest, TestScdDwarfStepFdeCountZeroGracefulFailure)
{
    // 构造合法 eh_frame_hdr 表头，使搜索表标志生效
    uint8_t buf[64] = {0};
    buf[0] = 1;    // version
    buf[1] = 0x03; // DW_EH_PE_UDATA4
    buf[2] = 0x03; // DW_EH_PE_UDATA4
    buf[3] = 0x3b; // DW_EH_PE_DATAREL | DW_EH_PE_DATA4
    uint32_t frameAddr = 0x10;
    uint32_t tableCount = 1;
    (void)memcpy_s(&buf[4], sizeof(frameAddr), &frameAddr, sizeof(frameAddr));
    (void)memcpy_s(&buf[8], sizeof(tableCount), &tableCount, sizeof(tableCount));

    memory.data = (uintptr_t)buf;
    memory.size = sizeof(buf);
    dwarf.ehFrameHdrOffset = 0;
    dwarf.loadBias = 0;
    dwarf.fdeCount = 0; // ScdElfGetFdeNum 对 ehFrameHdrSize<8 的结果

    ScdRegs regs = {0};
    ScdDwarfStepArgs args = {0};
    uintptr_t pc = 0x1234;
    uintptr_t nextPc = 0;
    // 修复前：TraceSearchFdeOffsetTable 返回 NULL 后 ScdDwarfStep 解引用空指针 SIGSEGV
    EXPECT_EQ(TRACE_FAILURE, ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc));
}

// 防御用例：memory 为空时 TraceSearchFdeOffsetTable 必须直接返回 NULL，不得解引用
TEST_F(ScdDwarfUtest, TestTraceSearchFdeOffsetTableNullMemory)
{
    dwarf.memory = NULL;
    uintptr_t tblStatAddr = 0x1000;
    EXPECT_EQ((FdeEntry*)NULL, TraceSearchFdeOffsetTable(&dwarf, tblStatAddr, 0x1234));
}

// 防御用例：fde 表地址落在映射区之外时必须返回 NULL，不得按野地址做二分访问
TEST_F(ScdDwarfUtest, TestTraceSearchFdeOffsetTableTblAddrOutOfRange)
{
    uint8_t buf[64] = {0};
    memory.data = (uintptr_t)buf;
    memory.size = sizeof(buf);
    // 表地址越过映射末尾
    uintptr_t badAddr = (uintptr_t)(buf + sizeof(buf) + 0x100);
    EXPECT_EQ((FdeEntry*)NULL, TraceSearchFdeOffsetTable(&dwarf, badAddr, 0x1234));
    // 表地址低于映射起始
    uintptr_t lowAddr = (uintptr_t)buf - 0x100;
    EXPECT_EQ((FdeEntry*)NULL, TraceSearchFdeOffsetTable(&dwarf, lowAddr, 0x1234));
}

// 检视意见复现用例：ScdDwarfStep 入口日志先解引用 dwarf->memory，memory 为空时进程在防御前崩溃；
// 修复后入口判空必须先于一切解引用，异常调用优雅失败
TEST_F(ScdDwarfUtest, TestScdDwarfStepNullMemoryGracefulFailure)
{
    dwarf.memory = NULL;
    ScdRegs regs = {0};
    ScdDwarfStepArgs args = {0};
    uintptr_t nextPc = 0;
    EXPECT_EQ(TRACE_FAILURE, ScdDwarfStep(&dwarf, &regs, &args, 0x1234, &nextPc));
    EXPECT_EQ(TRACE_FAILURE, ScdDwarfStep(NULL, &regs, &args, 0x1234, &nextPc));
}

// 检视意见复现用例：fde 表项的 fdeTableOffset 指向映射外（含回绕值）时，换算出的 unwind 入口
// 会被 TraceParseFde 按指针解引用，必须在解引用前拦截
TEST_F(ScdDwarfUtest, TestScdDwarfStepUnwindEntryOutOfRangeRejected)
{
    uint8_t buf[64] = {0};
    buf[0] = 1;    // version
    buf[1] = 0x03; // DW_EH_PE_UDATA4
    buf[2] = 0x03; // DW_EH_PE_UDATA4
    buf[3] = 0x3b; // DW_EH_PE_DATAREL | DW_EH_PE_DATA4
    uint32_t frameAddr = 0x10;
    uint32_t tableCount = 1;
    (void)memcpy_s(&buf[4], sizeof(frameAddr), &frameAddr, sizeof(frameAddr));
    (void)memcpy_s(&buf[8], sizeof(tableCount), &tableCount, sizeof(tableCount));
    // 搜索表项 [0]：initLocOffset 任意，fdeTableOffset 指向映射外大偏移
    FdeEntry entry = {0};
    entry.initLocOffset = 0;
    entry.fdeTableOffset = 0x10000; // 远超 64 字节映射
    (void)memcpy_s(&buf[12], sizeof(entry), &entry, sizeof(entry));

    memory.data = (uintptr_t)buf;
    memory.size = sizeof(buf);
    dwarf.ehFrameHdrOffset = 0;
    dwarf.loadBias = 0;
    dwarf.fdeCount = 1;

    ScdRegs regs = {0};
    ScdDwarfStepArgs args = {0};
    uintptr_t pc = 0x1234;
    uintptr_t nextPc = 0;
    // 修复前：unwindEntryAddr 指向映射外并被 TraceParseFde 解引用；修复后此处优雅失败
    EXPECT_EQ(TRACE_FAILURE, ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc));

    // 回绕场景：fdeTableOffset 为负值时经 GetAddrByOffset 换算成映射前的地址，同样必须拦截
    entry.fdeTableOffset = -0x10000;
    (void)memcpy_s(&buf[12], sizeof(entry), &entry, sizeof(entry));
    EXPECT_EQ(TRACE_FAILURE, ScdDwarfStep(&dwarf, &regs, &args, pc, &nextPc));
}
