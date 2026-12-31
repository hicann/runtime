/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_STARS_COND_ISA_HELPER_HPP__
#define __CCE_RUNTIME_STARS_COND_ISA_HELPER_HPP__

#include <cstddef>
#include "stars_cond_isa_define.hpp"
#include "stars_cond_isa_struct.hpp"
#include "stars.hpp"
#include "runtime/base.h"

namespace cce {
namespace runtime {

rtError_t ConstructTimestampTaskFc(RtStarsTimestampTaskFc& fc, const RtStarsTimestampFcPara& fcPara, uint32_t& fcSize);

void ConstrucModelExeScanSq(rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeScanSq& scanSq);
void ConstrucModelExeCheckSqFsm(rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeCheckSqFsm& checkSqFsm);
void ConstrucModelExeCheckSqDisable(
    rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeCheckSqDisable& checkSqDisable);
void ConstrucModelExeCheckSqHeadTail(
    const rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeCheckSqHeadTail& checkSqHeadTail);
void ConstrucModelExeDeactiveSq(RtStarsModelExeDeactiveSq& deactiveSq);
void ConstrucModelExeActiveHeadSq(rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeActiveSq& activeHeadSq);
void ConstrucModelExeCheckSqDisableErrInstr(
    const rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeCheckSqErrInstr& errInstr);
void ConstrucModelExeCheckSqHeadTailErrInstr(
    const rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeCheckSqErrInstr& errInstr);
void ConstrucModelExeErrInstr(RtStarsModelExeExeErrInstr& errInstr);
void ConstrucModelExeAddTimes(const rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeAddTimes& addTimes);
void ConstrucModelExeEndInstrr(RtStarsModelExeExeEndInstr& endInstr);
void ConstrucModelExeFuncCall(rtStarsModelExeFuncCallPara_t& funcCallPara, RtStarsModelExeFuncCall& funcCall);
void ConstructStreamActiveFc(
    RtStarsStreamActiveFc& fc, const rtStarsStreamActiveFcPara_t& fcPara, const uint32_t offsetStart);
void ConstructStreamSwitchFc(rtStarsStreamSwitchFc_t& fc, const rtStarsStreamSwitchFcPara_t& fcPara);
void ConstructStreamSwitchExFc(rtStarsStreamSwitchExFc_t& fc, const rtStarsStreamSwitchExFcPara_t& fcPara);
void ConstructLabelSwitchByIndexFc(
    rtStarsLabelSwitchByIndexFc_t& fc, const rtStarsLabelSwitchByIndexFcPara_t& fcPara,
    const uint16_t currentStreamSqId);
void ConstructMemWaitValueInstr2WithDynamicProf(
    RtStarsMemWaitValueLastInstrFcWithDynamicProf& fc, const RtStarsMemWaitValueInstrFcParaWithDynamicProf& fcPara);
void ConstructMemWaitValueInstr2ExWithDynamicProf(
    RtStarsMemWaitValueLastInstrFcExWithDynamicProf& fc, const RtStarsMemWaitValueInstrFcParaWithDynamicProf& fcPara);
void ConstructMemWaitValueInstr2(RtStarsMemWaitValueLastInstrFc& fc, const RtStarsMemWaitValueInstrFcPara& fcPara);
void ConstructMemWaitValueInstr2Ex(RtStarsMemWaitValueLastInstrFcEx& fc, const RtStarsMemWaitValueInstrFcPara& fcPara);
void ConvertOpToReverseOp(const rtStarsCondIsaBranchFunc3_t branchFunc, rtStarsCondIsaBranchFunc3_t& reverseBranchFunc);

void ConstructRdmaPiValueModifyInstr(
    uint64_t piValueArrAddr, uint64_t piValueVecLength, uint64_t dfxAddr, RtStarsPivalueModifyFuncCall& fc);

void ConstructDwqePiRefreshInstr(uint64_t infoAddr, DwqePiRefreshInstr& instr, uint64_t instrOffset = 0U);

void ConstructNop(RtStarsCondOpNop& nop);

void ConstructLoad(
    const rtStarsCondIsaRegister_t rs1Reg, const uint16_t imd, const rtStarsCondIsaRegister_t dstReg,
    const rtStarsCondIsaLoadFunc3_t func3, RtStarsCondOpLoad& load);

void ConstructLoadImm(
    const rtStarsCondIsaRegister_t dstReg, const uint64_t addr, const rtStarsCondIsaLoadImmFunc3_t func3,
    RtStarsCondOpLoadImm& loadImm);

void ConstructOpImmAndi(
    const rtStarsCondIsaRegister_t rs1Reg, const rtStarsCondIsaRegister_t dstReg, const uint32_t immd,
    const RtStarsCondIsaOpImmFunc3 func3, RtStarsCondOpImm& opImmAndi);

void ConstructOpImmSlli(
    const rtStarsCondIsaRegister_t rs1Reg, const rtStarsCondIsaRegister_t dstReg, const uint8_t shamt,
    const RtStarsCondIsaOpImmFunc3 func3, const rtStarsCondIsaOpImmFunc7_t func7, RtStarsCondOpImmSLLI& opImmSlli);

void ConstructOpOp(
    const rtStarsCondIsaRegister_t rs1Reg, const rtStarsCondIsaRegister_t rs2Reg, const rtStarsCondIsaRegister_t dstReg,
    const rtStarsCondIsaOpFunc3_t func3, const RtStarsCondIsaOpFunc7 func7, RtStarsCondOpOp& opOp);

void ConstructLHWI(const rtStarsCondIsaRegister_t dstReg, const uint64_t immd, RtStarsCondOpLHWI& opLHWI);

void ConstructLLWI(const rtStarsCondIsaRegister_t dstReg, const uint64_t immd, RtStarsCondOpLLWI& opLLWI);

void ConstructBranch(
    const rtStarsCondIsaRegister_t rs1Reg, const rtStarsCondIsaRegister_t rs2Reg,
    const rtStarsCondIsaBranchFunc3_t func3, const uint8_t instrOffset, RtStarsCondOpBranch& opBranch);

void ConstructLoop(
    const rtStarsCondIsaRegister_t rs1Reg, const uint16_t delayCycle, const uint8_t instrOffset,
    RtStarsCondOpLoop& opLoop);

void ConstructActiveI(
    const rtStarsCondIsaRegister_t dstReg, const uint16_t activeStreamSqId, RtStarsCondOpStreamActiveI& opActiveI);

void ConstructDeActiveI(
    const rtStarsCondIsaRegister_t dstReg, const uint16_t deActiveStreamSqId,
    RtStarsCondOpStreamDeActiveI& opDeActiveI);

void ConstructActiveR(
    const rtStarsCondIsaRegister_t rs1Reg, const rtStarsCondIsaRegister_t dstReg,
    RtStarsCondOpStreamActiveR& opActiveR);
void ConstructDeActiveR(
    const rtStarsCondIsaRegister_t rs1Reg, const rtStarsCondIsaRegister_t dstReg,
    RtStarsCondOpStreamDeActiveR& opDeActiveR);

void ConstructGotoI(
    const rtStarsCondIsaRegister_t dstReg, const uint16_t activeStreamSqId, const uint16_t head,
    RtStarsCondOpStreamGotoI& opGotoI);

void ConstructGotoR(
    const rtStarsCondIsaRegister_t sr1Reg, const rtStarsCondIsaRegister_t dstReg, RtStarsCondOpStreamGotoR& opGotoR);

void ConvertConditionToBranchFunc3(
    const rtCondition_t condition, rtStarsCondIsaBranchFunc3_t& func3, bool& isNeedReverseCmpReg);

void ConstructStore(
    const rtStarsCondIsaRegister_t addrReg, const rtStarsCondIsaRegister_t valReg, const uint16_t immdOffset,
    const RtStarsCondIsaStoreFunc3 func3, RtStarsCondOpStore& opStore);

void ConstructSystemCsr(
    const rtStarsCondIsaRegister_t srReg, const rtStarsCondIsaRegister_t dstReg, const rtStarsCondCsrRegister_t csrReg,
    const rtStarsCondIsaSystemFunc3_t func3, RtStarsCondOpSystemCsr& opCsr);

void ConstructFuncCall(
    const rtStarsCondIsaRegister_t rs1Reg, const rtStarsCondIsaRegister_t rs2Reg, RtStarsCondOpFuncCall& opFuncCall);

void ConstructErrorInstr(RtStarsCondOpErrorInstr& opErrInstr);

rtCondition_t GetNotCondition(const rtCondition_t condition);

void ConstructGetSqFsmStateFcI(
    const rtStarsCondIsaRegister_t sqFsmStateReg, const rtStarsCondIsaRegister_t sqIdReg,
    const rtStarsCondIsaRegister_t maskReg, const uint32_t sqId, const uint64_t addr,
    RtStarsGetSqFsmStateI& getSqFsmState);

void ConstructSetJumpPcFc(
    const rtStarsCondIsaRegister_t offsetReg, const uint64_t offset, RtStarsSetCsrJumpPc& setCsrJumpPc);

void ConstructSetCqeStatus(
    const rtStarsCondIsaRegister_t srReg, const rtStarsCondIsaRegister_t dstReg, RtStarsSetCqeStatus& setCqeStatus);

void ConstructGetSqEnableFcI(
    const rtStarsCondIsaRegister_t sqEnableReg, const uint64_t addr, RtStarsGetSqEnableI& getSqEnable);

void ConstructGetSqHeadAndTailFcI(
    const rtStarsCondIsaRegister_t headReg, const rtStarsCondIsaRegister_t tailReg, const uint64_t tailAddr,
    const uint64_t headAddr, RtStarsGetSqHeadAndTailI& getSqheadAndTail);

void ConstructDisableStreamFcI(
    const rtStarsCondIsaRegister_t addrReg, const uint64_t addr, RtStarsDisableStreamI& disableStream);

void ConstructAddStreamActiveTimesFcI(
    const rtStarsCondIsaRegister_t svmAddrReg, const rtStarsCondIsaRegister_t valReg, const uint64_t svmAddr,
    RtStarsAddStreamActiveTimes& addStreamActiveTimes);

void ConstructLabelSwitchByIdxCheckFc(
    const uint64_t indexPtr, const uint32_t maxVal, const uint64_t addr,
    RtStarsLabelSwitchByIdxCheck& labelSwitchByIdx);

void ConstructSwitchGetSqHeadAndTailFcI(
    const rtStarsCondIsaRegister_t headReg, const rtStarsCondIsaRegister_t tailReg,
    const rtStarsCondIsaRegister_t addrReg, RtStarsSwitchGetSqHeadAndTailI& getSqheadAndTail,
    const rtStarsLabelSwitchByIndexFcPara_t& fcPara);
void ConstructSwitchGetSqVirtualAddrFcI(
    const rtStarsCondIsaRegister_t sqIdReg, const rtStarsCondIsaRegister_t sqVirtualAddrReg,
    const uint64_t deviceMemForVirAddr, rtStarsLabelSwitchByIndexFc_t& labelSwitchByIdxFc);

void ConstructSwitchGetSqEnableFcI(
    const rtStarsCondIsaRegister_t sqEnableReg, const rtStarsCondIsaRegister_t sqAddrReg,
    RtStarsSwitchGetSqEnableI& getSqEnable);

void ConstructSwitchDisableStreamFcI(
    const rtStarsCondIsaRegister_t addrReg, RtStarsSwitchDisableStreamI& disableStream);

void ConstructAddExecTimesFc(const uint64_t indexPtr, const uint64_t labelInfoPtr, RtStarsAddExecTimesFc& fc);

void ConstructCondStoreCurModelPara(
    uint64_t dfxAddr, uint64_t headSqArrPtrArrAddr, uint64_t modelSqCountArrAddr, uint64_t streamSvmPtrArrAddr,
    RtStarsCondStoreCurModelPara& storePara);

void ConstructSubmodelOffset(RtStarsCaptureCondSubModelOffset& subModelOffset);

void ConstructSwitchCondSetupBranch(rtStarsCaptureCondFcPara_t& para, RtStarsCaptureSwitchCondSetupBranch& setupBranch);
void TransParaToModelExecuteFuncCallPara(rtStarsCaptureCondFcPara_t& para, rtStarsModelExeFuncCallPara_t& modelPara);
void ConstructIfCondSetupBranch(rtStarsCaptureCondFcPara_t& para, RtStarsIfCondSetupBranchFc& setupBranch);
void ConstructWhileCondSetupBranch(rtStarsCaptureCondFcPara_t& para, RtStarsWhileCondSetupBranchFc& setupBranch);

template <typename CondFc>
void ConstructCondTaskGotoNextSqe(rtStarsCaptureCondFcPara_t& para, CondFc& fc)
{
    constexpr rtStarsCondIsaRegister_t r0 = RT_STARS_COND_ISA_REGISTER_R0;
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3;
    constexpr rtStarsCondIsaRegister_t r4 = RT_STARS_COND_ISA_REGISTER_R4;

    ConstructLoadImm(r3, para.sqIdMemAddr, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD, fc.gotoNextSqe.loadSqId);

    ConstructLHWI(r4, static_cast<uint64_t>(para.sqHeadNext), fc.gotoNextSqe.lhwiHead);
    ConstructLLWI(r4, static_cast<uint64_t>(para.sqHeadNext), fc.gotoNextSqe.llwiHead);
    ConstructOpImmSlli(
        r4, r4, 16U, RT_STARS_COND_ISA_OP_IMM_FUNC3_SLLI, RT_STARS_COND_ISA_OP_IMM_FUNC7_SLLI, fc.gotoNextSqe.slliHead);
    ConstructOpOp(r3, r4, r3, RT_STARS_COND_ISA_OP_FUNC3_OR, RT_STARS_COND_ISA_OP_FUNC7_OR, fc.gotoNextSqe.orHead);
    ConstructGotoR(r3, r2, fc.gotoNextSqe.gotoSkip);

    const uint64_t endOffset = offsetof(CondFc, nop) / sizeof(uint32_t);
    ConstructSetJumpPcFc(r1, endOffset, fc.gotoNextSqe.jumpPcToEnd);
    ConstructBranch(
        r0, r0, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, static_cast<uint8_t>(endOffset), fc.gotoNextSqe.branchToEnd);

    const uint32_t* const cmd = RtPtrToPtr<const uint32_t*>(&fc.gotoNextSqe);
    if (CheckLogLevel(static_cast<int32_t>(RUNTIME), DLOG_DEBUG) == 1) {
        RT_LOG(RT_LOG_DEBUG, "construct cond task goto next sqe, offset=%u", endOffset);
        for (size_t i = 0UL; i < (sizeof(RtStarsCaptureCondGotoNextSqe) / sizeof(uint32_t)); i++) {
            RT_LOG(RT_LOG_DEBUG, "construct cond task goto next sqe, instr[%zu]=0x%08x", i, cmd[i]);
        }
    }
}

void ConstructCaptureIfCondFc(rtStarsCaptureCondFcPara_t& para, RtStarsCaptureIfCondFc& fc);

void ConstructCaptureWhileCondFc(rtStarsCaptureCondFcPara_t& para, RtStarsCaptureWhileCondFc& fc);

void ConstructCaptureSwitchCondFc(rtStarsCaptureCondFcPara_t& para, RtStarsCaptureSwitchCondFc& fc);

template <typename T>
void ConstructGetFloatStatusInstr(const uint64_t svmAddr, const uint64_t svmSize, T& sqe)
{
    (void)svmSize;
    // TSFW patches llwi.immdLow; preserve the layout on both v100 and David.
    static_assert(sizeof(T) == 64U, "Float status must use one SQE");
    static_assert(offsetof(T, ldi) == 16U, "TSFW requires the original LD_I offset");
    static_assert(offsetof(T, llwi) == 24U, "TSFW requires the original LLWI offset");

    constexpr rtStarsCondIsaRegister_t r0 = RT_STARS_COND_ISA_REGISTER_R0;
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;
    constexpr rtStarsCondIsaRegister_t r3 = RT_STARS_COND_ISA_REGISTER_R3;
    constexpr size_t instrBegin = offsetof(T, ldi);
    constexpr uint8_t storeOffset = (offsetof(T, sdOverflowCnt) - instrBegin) / sizeof(uint32_t);
    constexpr uint8_t loopOffset = (offsetof(T, addNextAddr) - instrBegin) / sizeof(uint32_t);

    // Words 0-3: read the pointer once and leave the status for TSFW to patch.
    ConstructLoadImm(r1, svmAddr, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD, sqe.ldi);
    ConstructLLWI(r2, 0U, sqe.llwi);

    // Words 4-5: only a nonzero pointer can reach any SD.
    ConstructBranch(r1, r0, RT_STARS_COND_ISA_BRANCH_FUNC3_BNE, storeOffset, sqe.bneNonZero);
    ConstructErrorInstr(sqe.err);

    // Words 6-10: write the status and clear the remaining 56 bytes.
    ConstructStore(r1, r2, 0U, RT_STARS_COND_ISA_STORE_FUNC3_SD, sqe.sdOverflowCnt);
    ConstructOpImmAndi(r1, r3, 56U, RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI, sqe.addEndAddr);
    ConstructOpImmAndi(r1, r1, 8U, RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI, sqe.addNextAddr);
    ConstructStore(r1, r0, 0U, RT_STARS_COND_ISA_STORE_FUNC3_SD, sqe.sdZero);
    ConstructBranch(r1, r3, RT_STARS_COND_ISA_BRANCH_FUNC3_BNE, loopOffset, sqe.bneNext);

    // Word 11: pad the instruction area to the full SQE.
    ConstructNop(sqe.nop);
}

template <typename T>
void ConstructFunctionCallInstr(const uint64_t funcAddr, const uint64_t funcCallSize, T& sqe)
{
    constexpr rtStarsCondIsaRegister_t r1 = RT_STARS_COND_ISA_REGISTER_R1;
    constexpr rtStarsCondIsaRegister_t r2 = RT_STARS_COND_ISA_REGISTER_R2;

    // load Func_call instructions address as a immediate to r1
    ConstructLHWI(r1, funcAddr, sqe.lhwi1);
    ConstructLLWI(r1, funcAddr, sqe.llwi1);

    // load the memory size of func_call instructions as a immediate to r2
    ConstructLHWI(r2, funcCallSize, sqe.lhwi2);
    ConstructLLWI(r2, funcCallSize, sqe.llwi2);

    // Construct func_call instruction
    ConstructFuncCall(r1, r2, sqe.funcCall);

    // NOP
    for (RtStarsCondOpNop& nop : sqe.nop) {
        ConstructNop(nop);
    }
}

} // namespace runtime
} // namespace cce

#endif // __CCE_RUNTIME_STARS_COND_ISA_HELPER_HPP__
