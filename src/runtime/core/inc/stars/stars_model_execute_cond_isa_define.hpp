/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef __CCE_RUNTIME_STARS_MODEL_EXECUTE_COND_ISA_DEFINE_HPP__
#define __CCE_RUNTIME_STARS_MODEL_EXECUTE_COND_ISA_DEFINE_HPP__

#include "stars_base_cond_isa_define.hpp"
#include "stars_cond_isa_struct.hpp"

namespace cce {
namespace runtime {

#pragma pack(push)
#pragma pack(1)
struct RtStarsModelExeScanSqAdapt {
    RtStarsCondOpLHWI lhwi1; // load SqArr array address as the immediate to R1
    RtStarsCondOpLLWI llwi1;
    RtStarsCondOpLHWI lhwi2; // load sqMax sa immediate to R4
    RtStarsCondOpLLWI llwi2;
};

struct RtStarsSubModelExeScanSqAdapt {
    RtStarsCondOpLoadImm loadImmSqAddr;
    RtStarsCondOpLoadImm loadImmSqCountAddr;
    RtStarsCondOpNop nop1;
    RtStarsCondOpNop nop2;
};

struct RtStarsModelExeScanSq {
    // this is a goto lable: ScanSqArrInit
    RtStarsCondOpImm addi1; // ADDI, Assignment 0 to R2. As an sqArrAddr index
    // this is a goto lable: ScanSqArr
    union {
        RtStarsModelExeScanSqAdapt rootModelAdapt;
        RtStarsSubModelExeScanSqAdapt subModelAdapt;
    } u;
    RtStarsCondOpLHWI lhwi3;      // load goto instr num as a immediate to R5
    RtStarsCondOpLLWI llwi3;
    RtStarsCondOpSystemCsr csrrw; // set goto instr num to jump_pc reg
    RtStarsCondOpBranch bgeu;     // if sqArrAddr index >= sqMax, go to ScanHeadSqArrInit
    RtStarsCondOpImmSLLI slli;    // R2 left 3 bit is offset and assigned to the R3
    RtStarsCondOpOp add;          // get cur sq id addr r4=(r1+3)
    RtStarsCondOpLoad ldr;        // read cur sq id, r3 is cur sq id
};

struct RtStarsModelExeCheckSqFsm {
    RtStarsCondOpLHWI lhwi0;      // LHWI/LLWI: load sq fsm cfg address as the immediate to R4
    RtStarsCondOpLLWI llwi0;
    RtStarsCondOpLHWI lhwi1;      // LHWI/LLWI: read immd reg va cfg mask
    RtStarsCondOpLLWI llwi1;
    RtStarsCondOpSystemCsr csrrc; // CSRRW: cfg use PA CSR_AXI_USER_REG
    RtStarsCondOpStore sw;        // write_value sqid to sq fsm cfg addr
    RtStarsCondOpLHWI lhwi2;      // LHWI/LLWI: load sq fsm cfg address as the immediate to R4
    RtStarsCondOpLLWI llwi2;
    RtStarsCondOpLoad ldr;        // read fsm status
    RtStarsCondOpLHWI lhwi3;      // LHWI/LLWI: read immd reg va cfg mask
    RtStarsCondOpLLWI llwi3;
    RtStarsCondOpSystemCsr csrrs; // CSRRW: cfg use PA CSR_AXI_USER_REG

    RtStarsCondOpImm addi;
    RtStarsCondOpImm andi1;
    RtStarsCondOpOp xor1;
    RtStarsSetCsrJumpPc jumpPc0;
    RtStarsCondOpLoop loop0;

    RtStarsCondOpImmSLLI srli1;
    RtStarsCondOpImm andi2;
    RtStarsSetCsrJumpPc jumpPc1;
    RtStarsCondOpLoop loop;

    RtStarsSetCsrJumpPc jumpPc2;
    RtStarsCondOpBranch bne; // BNE: if sq fsm status is not equal idle(0), goto error
};

struct RtStarsModelExeCheckSqDisable {
    RtStarsCondOpImmSLLI slli1;    // SLLI: R3 is the sqid get offset R5 : R3 << 3.
    RtStarsCondOpLHWI lhwi1;       // LHWI/LLWI : read the starting addr of the virtual addr array to R4
    RtStarsCondOpLLWI llwi1;
    RtStarsCondOpOp add1;          // ADD : ADD : get "sq virtual addr" addr:  virtual addr arry head + sqid * 8
    RtStarsCondOpLoad ldr1;        // LD_R: read sq simaple virutual addr from R4 to R4
    RtStarsCondOpLHWI lhwi3;       // LHWI/LLWI: load goto instr num as a immediate to R5
    RtStarsCondOpLLWI llwi3;
    RtStarsCondOpSystemCsr csrrw1; // CSRRW: set goto instr num to jump_pc reg
    RtStarsCondOpBranch beq1;      // BNE: sq Virtual Addr = 0 go to error
    RtStarsCondOpLoad ldr2;        // LD_R: read sq head to R1,  from R4 + offset(STARS_SIMPLE_SQ_HEAD_OFFSET)
    RtStarsCondOpImmSLLI slli2;    // SLLI/SRLI: get sq enable flag: R1<<31, then R1>>63
    RtStarsCondOpImmSLLI srli2;
    RtStarsCondOpLHWI lhwi4;       // LHWI/LLWI: load goto instr num as a immediate to r5
    RtStarsCondOpLLWI llwi4;
    RtStarsCondOpSystemCsr csrrw2; // set goto instr num to jump_pc reg
    RtStarsCondOpBranch beq2;      // BEQ: if sq enable flag is disable(0), goto setSqHead0
};

struct RtStarsModelExeCheckSqHeadTail {
    RtStarsCondOpLoad ldr1;       // LD_R: read sq head to R5,  from R4 + offset(STARS_SIMPLE_SQ_HEAD_OFFSET)
    RtStarsCondOpImmSLLI slli1;   // SLLI/SRLI: get sq head r5: r5<<48, then r5>>48
    RtStarsCondOpImmSLLI srli1;
    RtStarsCondOpLoad ldr2;       // LD_R: read sq tail to R1, from R4 + offset(STARS_SIMPLE_SQ_TAIL_OFFSET)
    RtStarsCondOpImmSLLI slli2;   // SLLI/SRLI: get sq tail r1: r1<<48, then r1>>48
    RtStarsCondOpImmSLLI srli2;
    RtStarsCondOpOp xor1;         // XOR: head is equal tail R1 =R1^R5
    RtStarsCondOpLHWI lhwi1;      // LHWI/LLWI: load goto instr num as a immediate to R5
    RtStarsCondOpLLWI llwi1;
    RtStarsCondOpSystemCsr csrrw; // CSRRW: set goto instr num to jump_pc reg
    RtStarsCondOpBranch bne;      // BNE: head is not equal tail, R1 is not equal R0, goto error
};

struct RtStarsModelExeDeactiveSq {
    RtStarsCondOpStore sw;          // SW: write_value 0U to STARS_P0_SQ_CFG5, deactive the sq
    RtStarsCondOpStreamGotoR gotoR; // GOTO_R: R4 set sq head is 0U
};

struct rtStarsModelExeScanHeadSq_t {
    // there is a goto label: ScanHeadSqArrInit
    RtStarsCondOpImm addi1; // ADDI, Assignment 0 to R2. As an headSqArrAddr index
    // there is a goto label: ScanHeadSqArr
    RtStarsCondOpLHWI lhwi1;      // LHWI/LLWI: load headSqArr array address as the immediate to R11
    RtStarsCondOpLLWI llwi1;
    RtStarsCondOpLHWI lhwi2;      // LHWI/LLWI: load headsqMax sa immediate to R4
    RtStarsCondOpLLWI llwi2;
    RtStarsCondOpLHWI lhwi3;      // LHWI/LLWI: load goto instr num as a immediate to R5
    RtStarsCondOpLLWI llwi3;
    RtStarsCondOpSystemCsr csrrw; // CSRRW: set goto instr num to jump_pc reg
    RtStarsCondOpBranch bgeu;     // BGEU: if headSqArrAddr index >= sqMax, go to End
    RtStarsCondOpImmSLLI slli;    // slli:R2 left 3 bit is offset and assigned to the R3
    RtStarsCondOpOp add;          // ADD: get cur sq id addr r4=(r1+3)  r4 is cur sq id addr
    RtStarsCondOpLoad ldr;        // LD_R: read cur sq id, r3 is cur sq id
};

struct RtStarsModelExeActiveSqAdapt {
    RtStarsCondOpLHWI lhwi1; // LHWI/LLWI: load stream svm base addr sa immediate to R4
    RtStarsCondOpLLWI llwi1;
};

struct RtStarsSubModelExeActiveSqAdapt {
    RtStarsCondOpLoadImm loadImmSvmAddr;
    RtStarsCondOpNop loadSvmAddrNop;
};

struct RtStarsModelExeActiveSq {
    RtStarsCondOpImmSLLI slli; // SLLI: get stream svm addr offset R3 left 3 bit is offset and assigned to the r5
    RtStarsCondOpImm addi0;    // ADDI, r2,headSqArrAddr index++
    union {
        RtStarsModelExeActiveSqAdapt rootModelAdapt;
        RtStarsSubModelExeActiveSqAdapt subModelAdapt;
    } u;
    RtStarsCondOpOp add;                // ADD: r5 is addr saving stream svm addr
    RtStarsCondOpLoad ldr1;             // LD_R: get stream svm addr r4
    RtStarsCondOpLoad ldr2;             // LD_R: get cnt in stream svm addr to r5
    RtStarsCondOpImm addi1;             // ADDI: r5, cnt++
    RtStarsCondOpStore sh;              // SH: save cnt r5 to r4
    RtStarsCondOpStreamActiveR activeR; // Active_R: acitive sq r3
    RtStarsCondOpLHWI lhwi2;            // LHWI/LLWI: load goto instr num as a immediate to r4
    RtStarsCondOpLLWI llwi2;
    RtStarsCondOpSystemCsr csrrw1;      // CSRRW: set goto instr num to jump_pc reg
    RtStarsCondOpBranch beq;            // BEQ: goto scanHeadSqArr
};

struct RtStarsModelExeExeErrInstr {
    RtStarsCondOpErrorInstr err;
};

struct RtStarsModelExeCheckSqErrInstr {
    RtStarsCondOpLHWI lhwi0;
    RtStarsCondOpLLWI llwi0;
    RtStarsCondOpStore swdfx;
    uint32_t err = 0;
};

struct RtStarsModelExeExeEndInstr {
    RtStarsCondOpNop nop;
};

struct RtStarsModelExeAddTimes {
    union {
        struct {
            RtStarsCondOpLoadImm loadExecTimesAddr;
            RtStarsCondOpImm addi;
            RtStarsCondOpLHWI lhwi;
            RtStarsCondOpLLWI llwi;
            RtStarsCondOpStore sd;
        } instrs;
        struct {
            RtStarsCondOpNop nop0;
            RtStarsCondOpNop nop1;
            RtStarsCondOpNop nop2;
            RtStarsCondOpNop nop3;
            RtStarsCondOpNop nop4;
            RtStarsCondOpNop nop5;
            RtStarsCondOpNop nop6;
        } nops;
    } u;
};

// model execute func call
/*
 * 1910b tiny无法访问条件算子指令中的虚拟地址，需要在内核驱动中将虚拟地址转换为物理地址
 * 修改此结构体时，需要内核驱动同步适配
 */
struct RtStarsModelExeFuncCall {
    RtStarsModelExeAddTimes addModelExecTimes;
    RtStarsModelExeScanSq scanSq;
    RtStarsModelExeCheckSqFsm checkSqFsm;
    RtStarsModelExeCheckSqDisable checkSqDisable;
    RtStarsModelExeCheckSqHeadTail checkSqHeadTail;
    RtStarsModelExeDeactiveSq deactiveSq;
    RtStarsModelExeActiveSq activeHeadSq;
    RtStarsModelExeCheckSqErrInstr checkSqDisableErrInstr;
    RtStarsModelExeCheckSqErrInstr checkSqHeadTailErrInstr;
    RtStarsModelExeExeErrInstr errInstr;
    RtStarsModelExeExeEndInstr endInstr;
};

// model execute func call
struct rtStarsModelExeFuncCallPara_t {
    uint64_t funcCallAddr;
    uint64_t headSqArrAddr;
    uint64_t headSqArrMax;
    uint64_t streamSvmArrAddr;
    uint64_t streamSvmArrMax;
    uint64_t sqFsmSelBasAddr;
    uint64_t sqVirtualAddr;
    uint64_t dfxAddr;
    uint64_t modelExecTimesAddr;
    uint16_t sqHeadOffset;
    uint16_t sqTailOffset;
    // 模型执行的指令 = 前处理(自定义) + RtStarsModelExeFuncCall，deltaOffset = size(前处理的指令) / sizeof(uint32_t)
    uint64_t deltaOffset;
    bool isCondTaskModelExec;
    uint16_t sqStateOffset;
    uint16_t funcCallInstrSize;
    uint16_t checkSqStateInstrSize;
    /* use to construct jump instruction */
    uint16_t endInstrDistance;
    uint16_t checkSqFsmInstrDistance;
    uint16_t checkSqDisableErrInstrDistance;
    uint16_t checkSqHeadTailErrInstrDistance;
    uint16_t scanSqInstrDistance;
    uint16_t errInstrDistance;
    uint16_t deactiveSqGotoRInstrDistance;
};

struct RtStarsPivalueModifyFuncCall {
    RtStarsCondOpImm addi1;  // ADDI, Assignment 0 to R2. As an piValueArrAddr index

    RtStarsCondOpLHWI lhwi1; // load piValueArrAddr array address as the immediate to R1
    RtStarsCondOpLLWI llwi1;

    RtStarsCondOpLHWI lhwi2; // load piValueArr length sa immediate to R4
    RtStarsCondOpLLWI llwi2;

    RtStarsCondOpLHWI lhwi3; // load goto instr num as a immediate to R5
    RtStarsCondOpLLWI llwi3;

    RtStarsCondOpSystemCsr csrrw; // set goto instr num to jump_pc reg
    RtStarsCondOpBranch bgeu;     // if piValueArrAddr index >= length piValueArr, go to ScanHeadSqArrInit

    RtStarsCondOpImmSLLI slli;    // R2 left 3 bit is offset and assigned to the R3

    RtStarsCondOpOp add;          // ADD: get cur pi value addr r4=(r1+3)  r4 is cur pi value addr

    RtStarsCondOpLoad ldr1;       // LD_R: get stream svm addr r4

    RtStarsCondOpLHWI lhwi4;
    RtStarsCondOpLLWI llwi4;
    RtStarsCondOpOp add1;

    RtStarsCondOpLoad ldr2;   // read cur pi value, r3 is cur pi value

    RtStarsCondOpStore swdfx; // 记录当前的pi值

    RtStarsCondOpLHWI lhwi5;
    RtStarsCondOpLLWI llwi5;
    RtStarsCondOpOp and1;

    RtStarsCondOpLHWI lhwi6;
    RtStarsCondOpLLWI llwi6;
    RtStarsCondOpOp and2;

    RtStarsCondOpLoad ldr3; // read cur pi value, r4 is cur value_add0

    RtStarsCondOpOp add2;

    RtStarsCondOpLHWI lhwi7;
    RtStarsCondOpLLWI llwi7;
    RtStarsCondOpOp and3;

    RtStarsCondOpOp or1;

    RtStarsCondOpStore sh;   // SH: save cnt r5 to r4

    RtStarsCondOpImm addi3;  // ADDI, r2, piValueArrAddr index++

    RtStarsCondOpLHWI lhwi8; // LHWI/LLWI: load goto instr num as a immediate to r4
    RtStarsCondOpLLWI llwi8;

    RtStarsCondOpSystemCsr csrrw2; // CSRRW: set goto instr num to jump_pc reg
    RtStarsCondOpBranch beq;       // BEQ: goto scanHeadSqArr

    RtStarsCondOpNop nop;
};

// Refresh DWQE PI values once per replay, before MODEL_EXECUTE activates the graph streams.
struct DwqePiRefreshInstr {
    RtStarsCondOpLHWI infoHi;          // LHWI loads the high bits of the UbDwqePiInfo device address into R5.
    RtStarsCondOpLLWI infoLo;          // LLWI loads the low bits to complete the address in R5.
    RtStarsCondOpLoad loadPiAddr;      // LDR loads info.currentPiAddr into R1.
    RtStarsCondOpLoadImm loadCount;    // LHU loads the 64-bit WQE count, info.count, into R3.
    RtStarsCondOpLoad loadArray;       // LDR loads info.wqePiAddrArray into R4.
    RtStarsCondOpLoad loadPi;          // LDR loads the Jetty's current_pi from [R1] into R2.

    RtStarsCondOpImmSLLI countToBytes; // SLLI converts the count in R3 to bytes (8 bytes per entry).
    RtStarsCondOpOp calcArrayEnd;      // ADD sets R3 to the address just past the last array entry.
    RtStarsSetCsrJumpPc jumpToLoop;    // Sets jump_pc to the loop entry at loadFieldAddr.

    // Loop entry. R4 points to the current array entry.
    RtStarsCondOpLoad loadFieldAddr; // LDR loads the WQE's sqe_bb_idx address from [R4] into R5.
    RtStarsCondOpImm incPi;          // ADDI increments the PI in R2 for this WQE.
    RtStarsCondOpStore writeField;   // SH writes the low 16 bits of R2 to sqe_bb_idx at [R5].
    RtStarsCondOpImm nextEntry;      // ADDI advances R4 by 8 bytes to the next entry.
    RtStarsCondOpBranch loop;        // BLTU jumps to loadFieldAddr while R4 is below the array end in R3.

    RtStarsCondOpStore savePi;       // SH saves the low 16 bits of the last PI to current_pi at [R1].
};
#pragma pack(pop)

} // namespace runtime
} // namespace cce
#endif
