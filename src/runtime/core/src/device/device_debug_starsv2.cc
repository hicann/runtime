/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "common/enum_log.hpp"
#include "enum_desc.hpp"
#include "device_debug_c.hpp"
#include "program.hpp"
#include "inner_kernel.h"
#include <cinttypes>
#include <map>
#include "context.hpp"
#include "device.hpp"
#include "driver_enum_desc.hpp"
#include "driver.hpp"
#include "error_message_manage.hpp"
#include "osal.hpp"
#include "runtime.hpp"
#include "task.hpp"
#include "type_def.h"

namespace cce {
namespace runtime {

constexpr uint64_t COREDUMP_MEM_SIZE = 4096ULL;

static const std::map<rtDebugMemoryType_t, uint32_t DevProperties::*> debugMemSizeMap = {
    {RT_MEM_TYPE_L0A, &DevProperties::l0ASize}, {RT_MEM_TYPE_L0B, &DevProperties::l0BSize},
    {RT_MEM_TYPE_L0C, &DevProperties::l0CSize}, {RT_MEM_TYPE_L1, &DevProperties::l1Size},
    {RT_MEM_TYPE_UB, &DevProperties::ubSize},
};

constexpr uint32_t MAX_WARP_NUM_PER_VECTOR = 64U;

static rtError_t CheckCoreParam(
    const Device* device, const uint32_t stackType, const uint32_t coreType, const uint32_t coreId)
{
    if ((coreType == RT_CORE_TYPE_AIC) && (stackType == RT_STACK_TYPE_SIMT) &&
        (device->GetDevProperties().cvArchType != DeviceCvArchType::CV_ARCH_INTERGRATION)) {
        RT_LOG(RT_LOG_WARNING, "stackType=%u and coreType=%u are not supported.", stackType, coreType);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    if ((stackType == RT_STACK_TYPE_SIMT) && (device->DevGetTsId() != static_cast<uint32_t>(RT_TSC_ID))) {
        RT_LOG(
            RT_LOG_WARNING, "simt stack snapshot not supported on F die, tsId=%u, coreId=%u.", device->DevGetTsId(),
            coreId);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        ((stackType > RT_STACK_TYPE_SIMT)), RT_ERROR_INVALID_VALUE,
        "Verifying the validity of the compute core type and stack type", StackTypeToString(stackType), "stackType",
        RtFmtMsg("[0, %d]", static_cast<int32_t>(RT_STACK_TYPE_SIMT)));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        ((coreType > RT_CORE_TYPE_AIV)), RT_ERROR_INVALID_VALUE,
        "Verifying the validity of the compute core type and stack type", CoreTypeToString(coreType), "coreType",
        RtFmtMsg("[0, %d]", static_cast<int32_t>(RT_CORE_TYPE_AIV)));

    const uint32_t aicNum = device->GetDevProperties().aicNum;
    const uint32_t aivNum = device->GetDevProperties().aivNum;
    if (coreType == RT_CORE_TYPE_AIC) {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
            (coreId >= aicNum), RT_ERROR_INVALID_VALUE, "Obtaining the stack buffer", coreId,
            RtFmtMsg("[0, %u)", aicNum));
    } else {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
            (coreId >= aivNum), RT_ERROR_INVALID_VALUE, "Obtaining the stack buffer", coreId,
            RtFmtMsg("[0, %u)", aivNum));
    }
    return RT_ERROR_NONE;
}

static uint32_t GetDieOffset(const Device* device, const uint32_t coreType, const uint32_t coreId)
{
    const uint32_t aicNumPerDie = device->GetDevProperties().aicNumPerDie;
    const uint32_t aivNumPerDie = device->GetDevProperties().aivNumPerDie;
    const uint32_t dieId = (coreType == 0U) ? (coreId / aicNumPerDie) : (coreId / aivNumPerDie);
    const uint32_t coreIdOnDie = (coreType == 0U) ? (coreId % aicNumPerDie) : (coreId % aivNumPerDie);
    const uint32_t offsetBase = coreIdOnDie + (aicNumPerDie + aivNumPerDie) * dieId;
    return (coreType == 0U) ? offsetBase : offsetBase + aicNumPerDie;
}

static rtError_t CheckMemoryParam(const rtDebugMemoryParam_t* const param, const DevProperties& properties)
{
    NULL_PTR_RETURN_MSG(param, RT_ERROR_INVALID_VALUE);
    const auto& iter = debugMemSizeMap.find(param->debugMemType);
    if (iter != debugMemSizeMap.end()) {
        const uint64_t boundary = properties.*(iter->second);
        const bool isValid = (param->srcAddr <= boundary) && (param->memLen <= boundary - param->srcAddr);
        COND_RETURN_AND_MSG_OUTER(
            (!isValid), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Reading AI Core local memory",
            "srcAddr or Parameter memLen",
            RtFmtMsg(
                "For debugMemType=%s(%d), srcAddr (0x%" PRIx64 ") plus memLen (%" PRIu64
                " bytes) must not exceed 0x%" PRIx64,
                DebugMemoryTypeName(param->debugMemType), param->debugMemType, param->srcAddr, param->memLen,
                boundary));
    }
    if (param->debugMemType == RT_MEM_TYPE_REGISTER) {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            (param->elementSize == 0U), RT_ERROR_INVALID_VALUE, "Reading AI Core registers", param->elementSize,
            "elementSize", "not equal to 0");
        COND_RETURN_AND_MSG_OUTER(
            (param->memLen % param->elementSize != 0U), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
            "Reading AI Core registers", param->memLen, "memLen",
            RtFmtMsg("The read length is not aligned to the register element size (%u bytes)", param->elementSize));
    }
    if (param->debugMemType == RT_MEM_TYPE_REGISTER_DIRECT) {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            (param->memLen == 0U), RT_ERROR_INVALID_VALUE, "Reading AI Core registers", param->memLen, "memLen",
            RtFmtMsg(
                "not equal to 0 when debugMemType is RT_MEM_TYPE_REGISTER_DIRECT(%d)",
                static_cast<int32_t>(RT_MEM_TYPE_REGISTER_DIRECT)));
    }
    return RT_ERROR_NONE;
}

static RtDebugCmdType GetDebugCmdType(rtDebugMemoryType_t debugMemType)
{
    if (debugMemType == RT_MEM_TYPE_REGISTER) {
        return READ_REGISTER_BY_CURPROCESS;
    } else if (debugMemType == RT_MEM_TYPE_REGISTER_DIRECT) {
        return READ_REGISTER_DIRECT_BY_CURPROCESS;
    } else {
        return READ_LOCAL_MEMORY_BY_CURPROCESS;
    }
}

static rtError_t ConstructReadAICoreSendInfo(
    const Context* ctx, const rtDebugMemoryParam_t* const param, const void* devMem)
{
    uint64_t remainSize = param->memLen;
    uint64_t offset = 0U;
    Driver* const devDrv = ctx->Device_()->Driver_();
    rtError_t ret = RT_ERROR_NONE;
    while (remainSize > 0U) {
        ret = devDrv->MemSetSync(devMem, COREDUMP_MEM_SIZE, 0U, COREDUMP_MEM_SIZE);
        COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "memset fail, ret=%u, addr=%p", ret, devMem);
        RtDebugSendInfo sendInfo = {};
        rtDebugReportInfo_t reportInfo = {};

        sendInfo.reqId = GetDebugCmdType(param->debugMemType);
        sendInfo.isReturn = true;
        sendInfo.dataLen = static_cast<uint32_t>(sizeof(rtStarsLocalMemoryParam_t));
        rtStarsLocalMemoryParam_t* memoryParam = RtPtrToPtr<rtStarsLocalMemoryParam_t*, uint8_t*>(sendInfo.params);
        memoryParam->coreType = param->coreType;
        memoryParam->coreId = param->coreId;
        memoryParam->debugMemType = param->debugMemType; // 读取local mem时，rts枚举取值当前与ts侧的定义一致
        memoryParam->elementSize = param->elementSize;
        memoryParam->srcAddr = param->srcAddr + offset;
        memoryParam->dstAddr = RtPtrToValue(devMem);

        if (remainSize > COREDUMP_MEM_SIZE) {
            memoryParam->memLen = COREDUMP_MEM_SIZE;
            remainSize -= COREDUMP_MEM_SIZE;
        } else {
            memoryParam->memLen = remainSize;
            remainSize = 0U;
        }

        ret = SendAndRecvDebugTask(&sendInfo, &reportInfo, ctx->Device_());
        COND_RETURN_ERROR(
            ret != RT_ERROR_NONE, RT_ERROR_INVALID_VALUE, "Failed to send or receive AI Core debug task, retCode=%#x.",
            ret);
        COND_RETURN_AND_MSG_INNER(
            reportInfo.returnVal != 0U, RT_ERROR_INVALID_VALUE,
            "Failed to read AI Core data on device (device_id=%u). The device returned a nonzero debug response "
            "(returnVal=%u, coreType=%hhu, coreId=%hu, debugMemType=%s(%u), elementSize=%u, memLen=%" PRIu64
            ", srcAddr=0x%" PRIx64 ", dstAddr=0x%" PRIx64 ").",
            ctx->Device_()->Id_(), reportInfo.returnVal, param->coreType, param->coreId,
            DebugMemoryTypeName(param->debugMemType), static_cast<uint32_t>(param->debugMemType),
            memoryParam->elementSize, memoryParam->memLen, memoryParam->srcAddr, memoryParam->dstAddr);
        ret = devDrv->MemCopySync(
            ValueToPtr(param->dstAddr + offset), memoryParam->memLen, devMem, memoryParam->memLen,
            RT_MEMCPY_DEVICE_TO_HOST);
        COND_RETURN_ERROR(
            (ret != RT_ERROR_NONE), ret,
            "mem copy failed, retCode=%#x, dstAddr=0x%llx, srcAddr=%p, "
            "memLen=%llu.",
            ret, param->dstAddr + offset, devMem, memoryParam->memLen);

        offset += memoryParam->memLen;
    }
    return ret;
}

static rtError_t DebugReleaseDevMem(const Context* curCtx)
{
    RtDebugSendInfo sendInfo = {};
    rtDebugReportInfo_t reportInfo = {};
    sendInfo.reqId = RELEASE_COREDUMP_MEMORY;
    sendInfo.isReturn = true;
    const rtError_t ret = SendAndRecvDebugTask(&sendInfo, &reportInfo, curCtx->Device_());
    COND_RETURN_ERROR(
        ret != RT_ERROR_NONE, RT_ERROR_INVALID_VALUE,
        "Failed to send or receive the core dump memory release task, "
        "retCode=%#x.",
        ret);
    COND_RETURN_AND_MSG_INNER(
        reportInfo.returnVal != 0U, RT_ERROR_INVALID_VALUE,
        "Failed to release core dump memory on device (device_id=%u). "
        "The device returned a nonzero debug response (returnVal=%u).",
        curCtx->Device_()->Id_(), reportInfo.returnVal);
    return RT_ERROR_NONE;
}

rtError_t DebugReadAICore(const rtDebugMemoryParam_t* const param, const Device* const device)
{
    UNUSED(device);
    const Runtime* const rt = Runtime::Instance();
    Context* curCtx = rt->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    const Device* curDevice = curCtx->Device_();
    NULL_PTR_RETURN(curDevice, RT_ERROR_DEVICE_NULL);
    COND_RETURN_AND_MSG_OUTER(
        (!curDevice->IsCoredumpEnable()), RT_ERROR_INVALID_VALUE, ErrorCode::EE1018,
        "Reading AI Core registers or local memory",
        "Core dump mode is disabled on the current device. Call the rtDebugSetDumpMode API to enable it");

    rtError_t ret = CheckMemoryParam(param, curDevice->GetDevProperties());
    COND_RETURN_WITH_NOLOG((ret != RT_ERROR_NONE), ret);
    RT_LOG(
        RT_LOG_DEBUG,
        "coreType=%hhu, coreId=%hu, debugMemType=" RT_ENUM_LOG_FORMAT(
            "%u") ", elementSize=%u, memLen=%llu, srcAddr=0x%llx, dstAddr=0x%llx.",
        param->coreType, param->coreId,
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(param->debugMemType), DebugMemoryTypeName(param->debugMemType)),
        param->elementSize, param->memLen, param->srcAddr, param->dstAddr);

    Driver* const devDrv = curDevice->Driver_();
    NULL_PTR_RETURN(devDrv, RT_ERROR_DRV_PTRNULL);
    const uint32_t deviceId = curDevice->Id_();
    void* devMem = nullptr;
    ret = devDrv->DevMemAllocWithBackupFlag(
        &devMem, COREDUMP_MEM_SIZE, RT_MEMORY_HBM, deviceId, DevMemBackupType::SNAPSHOT_OPTIONAL_BACKUP);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "malloc mem fail, ret=%u", ret);
    ScopeGuard guard([&devMem, &devDrv, &deviceId]() {
        (void)devDrv->DevMemFree(devMem, deviceId);
        devMem = nullptr;
    });

    ret = ConstructReadAICoreSendInfo(curCtx, param, devMem);
    COND_RETURN_ERROR((ret != RT_ERROR_NONE), ret, "ReadAICore fail, ret=%u", ret);
    return DebugReleaseDevMem(curCtx);
}

static rtError_t GetSimtStackSharedAddr(const Device* device, uint64_t* simtStkSnapshotUserVaOut)
{
    ts_ctrl_msg_body_t ctrlMsgIn = {};
    ts_ctrl_msg_body_t ctrlMsgAck = {};
    size_t ackSize = sizeof(ts_ctrl_msg_body_t);
    ctrlMsgIn.type = OP_GET_SIMT_STACK_SHARED_ADDR;
    struct tsdrv_ctrl_msg para = {};
    para.tsid = device->DevGetTsId();
    para.msg_len = static_cast<uint32_t>(sizeof(ts_ctrl_msg_body_t));
    para.msg = static_cast<void*>(&ctrlMsgIn);
    COND_RETURN_WARN(&halTsdrvCtl == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "halTsdrvCtl does not exist.");
    const drvError_t drvRet = halTsdrvCtl(
        device->Id_(), TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&para), sizeof(tsdrv_ctrl_msg),
        static_cast<void*>(&ctrlMsgAck), &ackSize);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet),
        "Failed to obtain the shared SIMT stack address via halTsdrvCtl, device_id=%u, ts_id=%u, drvRetCode=%d.",
        device->Id_(), device->DevGetTsId(), static_cast<int32_t>(drvRet));
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, (ackSize < sizeof(ts_simt_stack_snapshot_info_t)), RT_ERROR_DRV_ERR,
        "Failed to obtain the shared SIMT stack address because the driver response is too short, "
        "device_id=%u, ts_id=%u, ackSize=%zu, expectedMinAckSize=%zu, drvRetCode=%d.",
        device->Id_(), device->DevGetTsId(), ackSize, sizeof(ts_simt_stack_snapshot_info_t),
        static_cast<int32_t>(drvRet));
    *simtStkSnapshotUserVaOut = ctrlMsgAck.u.simt_stack_snapshot_info.snapshot_user_va;
    return static_cast<rtError_t>(ctrlMsgAck.u.simt_stack_snapshot_info.snapshot_errcode);
}

rtError_t GetStackBuffer(
    const Program* const programHdl, uint32_t deviceId, const uint32_t stackType, const uint32_t coreType,
    const uint32_t coreId, const void** stack, uint32_t* stackSize, const Device* const device)
{
    UNUSED(device);
    UNUSED(deviceId);
    const Runtime* const rt = Runtime::Instance();
    Context* curCtx = rt->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    const Device* currentDevice = curCtx->Device_();
    NULL_PTR_RETURN(currentDevice, RT_ERROR_DEVICE_NULL);
    const auto ret = CheckCoreParam(currentDevice, stackType, coreType, coreId);
    COND_RETURN_WITH_NOLOG((ret != RT_ERROR_NONE), ret);
    if (stackType == RT_STACK_TYPE_SIMT) {
        const uint32_t simtWarpStkSize = currentDevice->GetSimtWarpStkSize();
        const uint32_t simtDvgWarpStkSize = currentDevice->GetSimtDvgWarpStkSize();
        *stackSize = MAX_WARP_NUM_PER_VECTOR * (simtWarpStkSize + simtDvgWarpStkSize);

        const void* stackPhyBase = currentDevice->GetSimtStackPhyBase();

        if ((stackPhyBase != nullptr) ||
            ((stackPhyBase == nullptr) && !currentDevice->CheckFeatureSupport(TS_FEATURE_SIMT_STK_SHARE))) {
            *stack = ValueToPtr(PtrToValue(stackPhyBase) + (*stackSize) * coreId);
        } else {
            uint64_t simtStkSnapshotUserVa = 0ULL;
            const rtError_t queryRet = GetSimtStackSharedAddr(currentDevice, &simtStkSnapshotUserVa);
            COND_RETURN_ERROR(
                queryRet != RT_ERROR_NONE, queryRet, "get simt stack snapshot fail, retCode=%#x, coreId=%u.", queryRet,
                coreId);
            *stack = ValueToPtr(simtStkSnapshotUserVa + (*stackSize) * coreId);
            RT_LOG(
                RT_LOG_DEBUG, "simt stack snapshot ok, coreId=%u, stackSize=%u, userVa=0x%llx, offsetStack=%p.", coreId,
                *stackSize, simtStkSnapshotUserVa, *stack);
        }
    } else {
        *stackSize = KERNEL_STACK_SIZE_32K;
        const void* stackPhyBase = currentDevice->GetStackPhyBase32k();
        const uint32_t maxMinStackSize = programHdl->GetMaxMinStackSize();
        const uint32_t deviceCustomerStackSize = currentDevice->GetDeviceAllocStackSize();
        if ((deviceCustomerStackSize != 0U) && (maxMinStackSize > KERNEL_STACK_SIZE_32K)) {
            *stackSize = deviceCustomerStackSize;
            stackPhyBase = currentDevice->GetCustomerStackPhyBase();
        }
        *stack = ValueToPtr(PtrToValue(stackPhyBase) + (*stackSize) * GetDieOffset(currentDevice, coreType, coreId));
    }
    RT_LOG(RT_LOG_DEBUG, "coreType=%u, coreId=%u, stackSize=%u", coreType, coreId, *stackSize);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
