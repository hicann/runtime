/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "driver/ascend_hal.h"
#include "acc_error_info.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include <stdalign.h>
#define private public
#define protected public
#include "runtime.hpp"
#include "task.hpp"
#include "stream_c.hpp"
#include "task_recycle.hpp"
#include "ccu_task.hpp"
#include "device/device_error_proc.hpp"
#include "device_error_proc_c.hpp"
#include "thread_local_container.hpp"
#include "stars_david.hpp"
#include "stream_sqcq_manage.hpp"
#include "runtime_task_manager.h"
#include "model_execute_task.h"
#include "rt_unwrap.h"
#undef private
#undef protected

using namespace testing;
using namespace cce::runtime;

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

namespace {
const std::vector<uint64_t> ARCH9201_ERROR_TYPES = {
    AICORE_ERROR, AIVECTOR_ERROR,      WAIT_TIMEOUT_ERROR, SDMA_ERROR,         AICPU_ERROR,          DVPP_ERROR,
    SQE_ERROR,    FUSION_KERNEL_ERROR, CCU_ERROR,          AICORE_TIMEOUT_DFX, NOCORE_TIMEOUT_ERROR,
};

const std::vector<uint64_t> ARCH9201_REPRESENTATIVE_ERRORS = {
    CUBE_INVLD_INPUT,
    MTE_NDDMA_CACHE_ECC,
    VEC_ERR_BIU_RESP_ERR_T0,
    SU_IFU_BUS_ERR_T0,
    FIXP_BIU_RDWR_RESP,
    SC_BUS_RESP_TIMEOUT_ERR,
    L1_L0A_RDWR_CFLT,
    // arch9201-only entries now accessible via unified map
    CUBE_ERR_L0A_RDWR_CFLT,
    CUBE_INSTR_UNDEF,
    MTE_L0A_RDWR_CFLT,
    MTE_OFFSET_MISALIGN,
    L1_DWS_PAD_CONF_ERR,
    L1_ERR_FIFO_PARITY,
    SC_CNT_SW_BUS_ERR,
    SU_IFU_BUS_PTY_ERR,
    SU_IC_ECC_REPEAT_ERR,
    VEC_ERR_SC_CFG_PARITY_T0,
};

// 初始化 ringbuffer（带 elementSize），返回首个 element 起始地址
RingBufferElementInfo* InitRingBuffer(
    DevRingBufferCtlInfo* ctlInfo, uint32_t tail, uint32_t elementSize = RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID)
{
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    ctlInfo->tail = tail;
    ctlInfo->head = 0;
    ctlInfo->magic = RINGBUFFER_MAGIC;
    ctlInfo->ringBufferLen = RINGBUFFER_LEN;
    ctlInfo->elementSize = elementSize;
    uintptr_t infoAddr = reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo);
    return reinterpret_cast<RingBufferElementInfo*>(infoAddr);
}

void CleanupErrorProc(DeviceErrorProc* errorProc, Device* device)
{
    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

// --- ost task error 测试 stub ---
uint32_t g_printErrCnt = 0;
void PrintErrorInfoStub(TaskInfo* taskInfo, const uint32_t devId)
{
    UNUSED(taskInfo);
    UNUSED(devId);
    g_printErrCnt++;
}

uint32_t g_callCnt = 0;
void TaskFailCallBackStub(const uint32_t, const uint32_t, const uint32_t, const uint32_t, const Device* const, bool)
{
    g_callCnt++;
}

void TaskFailCallFusionStub(rtExceptionInfo_t* exceptionInfo)
{
    UNUSED(exceptionInfo);
    g_callCnt++;
}

// TaskFailCallBackForFusionKernelTask 计数 stub
void TaskFailCallBackForFusionKernelTaskStub(
    const TaskInfo* const, const uint32_t, const StarsDeviceErrorInfo* const, rtFusionExType_t)
{
    g_callCnt++;
}

class AiCoreTaskSyncCheckStateGuard {
public:
    AiCoreTaskSyncCheckStateGuard(Device* const device, const bool enabled)
        : device_(device), originalEnabled_(device->IsAiCoreTaskSyncCheckEnabled())
    {
        device_->SetAiCoreTaskSyncCheckEnabled(enabled);
    }

    ~AiCoreTaskSyncCheckStateGuard() { device_->SetAiCoreTaskSyncCheckEnabled(originalEnabled_); }

private:
    Device* const device_;
    const bool originalEnabled_;
};
} // namespace

// ============================================================================
// Test fixture: 设置 CHIP_CLOUD_V5 (arch9201) 作为芯片类型
// ============================================================================
class Arch9201ErrorProcTest : public testing::Test {
protected:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtSetDevice(0);
    }

    virtual void TearDown()
    {
        rtDeviceReset(0);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        GlobalMockObject::verify();
    }
};

class Arch920xAiCoreSyncMatchErrorProcTest : public Arch9201ErrorProcTest,
                                             public testing::WithParamInterface<rtChipType_t> {};

// ============================================================================
// 1. 错误映射表注册 + 错误 bit 查询纯函数验证
//    覆盖：arch9201 映射表非空且含代表性错误码、10个处理函数全部注册、
//          arch9201 与 david 注册表独立且 AICORE 处理函数不同、
//          ProcessDavidStarsCoreErrorMapInfo 对 SC/CUBE/VEC bit 及无 bit 默认描述
// ============================================================================
TEST_F(Arch9201ErrorProcTest, ErrorMapRegistrationAndBitLookup)
{
    // --- 错误映射表与处理函数注册验证 ---
    const auto* errorMap = GetDavidErrorMapInfo();
    ASSERT_NE(errorMap, nullptr);
    EXPECT_FALSE(errorMap->empty());
    for (const auto errCode : ARCH9201_REPRESENTATIVE_ERRORS) {
        auto it = errorMap->find(errCode);
        EXPECT_NE(it, errorMap->end()) << "missing error code: " << errCode;
        EXPECT_FALSE(it->second.empty());
    }

    const auto& funcMap = GetErrorProcFuncMap(CHIP_CLOUD_V5);
    EXPECT_EQ(funcMap.size(), ARCH9201_ERROR_TYPES.size());
    for (const auto errType : ARCH9201_ERROR_TYPES) {
        EXPECT_NE(funcMap.find(errType), funcMap.end()) << "missing error type: " << errType;
    }

    // arch9201 与 david 共享统一 error map，但 AICORE 处理函数不同
    const auto* davidMap = GetDavidErrorMapInfo();
    ASSERT_NE(davidMap, nullptr);
    EXPECT_FALSE(davidMap->empty());
    EXPECT_EQ(davidMap, errorMap); // unified map is shared
    const auto& davidFuncMap = GetErrorProcFuncMap(CHIP_DAVID);
    auto davidIt = davidFuncMap.find(AICORE_ERROR);
    auto arch9201It = funcMap.find(AICORE_ERROR);
    ASSERT_NE(davidIt, davidFuncMap.end());
    ASSERT_NE(arch9201It, funcMap.end());
    EXPECT_NE(davidIt->second, arch9201It->second);

    // david 和 arch9201 各自有独立的 bit mask
    const auto* davidBitMask = GetDavidErrorBitMask(CHIP_DAVID);
    ASSERT_NE(davidBitMask, nullptr);
    const auto* arch9201BitMask = GetDavidErrorBitMask(CHIP_CLOUD_V5);
    ASSERT_NE(arch9201BitMask, nullptr);
    // arch9201 独有的 CUBE_ERR_L0A_RDWR_CFLT(bit0) 在 david mask 中为0，arch9201 mask 中为1
    uint32_t cubeBit0 = (1U << static_cast<uint32_t>(CUBE_ERR_L0A_RDWR_CFLT - RINGBUFFER_CUBE_ERROR_OFFSET));
    EXPECT_EQ(static_cast<uint32_t>(davidBitMask->cubeMask) & cubeBit0, 0U);
    EXPECT_NE(static_cast<uint32_t>(arch9201BitMask->cubeMask) & cubeBit0, 0U);
    // david 独有的 SU_CCU_CALL_DEPTH_OVRFLW_T0(bit1) 在 arch9201 mask 中为0，david mask 中为1
    uint32_t suBit1 = (1U << static_cast<uint32_t>(SU_CCU_CALL_DEPTH_OVRFLW_T0 - RINGBUFFER_SU_ERROR_OFFSET));
    EXPECT_NE(static_cast<uint32_t>(davidBitMask->suMask) & suBit1, 0U);
    EXPECT_EQ(static_cast<uint32_t>(arch9201BitMask->suMask) & suBit1, 0U);

    // --- ProcessDavidStarsCoreErrorMapInfo 错误 bit 查询 ---
    auto checkBit = [](uint64_t DavidOneCoreErrorInfo::*field, uint64_t errCode, uint64_t offset) {
        DavidOneCoreErrorInfo coreErrInfo = {};
        coreErrInfo.*field = (1ULL << (errCode - offset));
        std::string errorString;
        std::string errorCode;
        ProcessDavidStarsCoreErrorMapInfo(&coreErrInfo, errorString, errorCode, CHIP_CLOUD_V5);
        EXPECT_FALSE(errorString.empty());
    };

    checkBit(&DavidOneCoreErrorInfo::scError, SC_BUS_RESP_TIMEOUT_ERR, RINGBUFFER_SC_ERROR_OFFSET);
    checkBit(&DavidOneCoreErrorInfo::cubeError, CUBE_INVLD_INPUT, RINGBUFFER_CUBE_ERROR_OFFSET);
    checkBit(&DavidOneCoreErrorInfo::vecError, VEC_ERR_BIU_RESP_ERR_T0, RINGBUFFER_VEC_ERROR_OFFSET);

    // 无错误 bit 时返回默认描述
    DavidOneCoreErrorInfo coreErrInfo = {};
    std::string errorString;
    std::string errorCode;
    ProcessDavidStarsCoreErrorMapInfo(&coreErrInfo, errorString, errorCode, CHIP_CLOUD_V5);
    EXPECT_EQ(errorString, "timeout or trap error.");
}

TEST_P(Arch920xAiCoreSyncMatchErrorProcTest, SyncMismatchDetailsAreIncludedInCoreErrorLog)
{
    rtSetDevice(1);
    Device* const device = Runtime::Instance()->DeviceRetain(1, 0);
    ASSERT_NE(device, nullptr);
    device->SetChipType(GetParam());
    DeviceErrorProc* const errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* const ctlInfo = static_cast<DevRingBufferCtlInfo*>(malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE));
    ASSERT_NE(ctlInfo, nullptr);

    RingBufferElementInfo* const info = InitRingBuffer(ctlInfo, 2U);
    StarsDeviceErrorInfoRingBuffer* const errorInfo = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
    info->errorType = AICORE_ERROR;
    errorInfo->u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
    errorInfo->u.davidCoreErrorInfo.comm.coreNum = 2U;
    errorInfo->u.davidCoreErrorInfo.info[0U].coreId = 0U;
    errorInfo->u.davidCoreErrorInfo.info[0U].subErrType = 4U;
    errorInfo->u.davidCoreErrorInfo.info[1U].coreId = 1U;
    errorInfo->u.davidCoreErrorInfo.info[1U].subErrType = 5U;

    RingBufferElementInfo* const extInfo = reinterpret_cast<RingBufferElementInfo*>(
        reinterpret_cast<uintptr_t>(info) + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID);
    DavidCoreErrorInfoExt* const extData = reinterpret_cast<DavidCoreErrorInfoExt*>(extInfo + 1);
    extInfo->errorType = AICORE_EXT_ERROR;
    extData->comm.coreNum = 2U;
    const uint32_t syncPayloadSize =
        static_cast<uint32_t>(offsetof(DavidOneCoreErrorInfoExt, rsv) - offsetof(DavidOneCoreErrorInfoExt, aicCond));
    extData->info[0U].coreId = 0U;
    extData->info[0U].validSize = syncPayloadSize;
    extData->info[0U].aicoreSyncSetWait = 1ULL << 16U;
    extData->info[0U].aicoreSyncSetWaitReg = 0U;
    extData->info[1U].coreId = 1U;
    extData->info[1U].validSize = syncPayloadSize;
    extData->info[1U].aicoreSyncCrossCore = 0x5U;

    {
        AiCoreTaskSyncCheckStateGuard syncCheckGuard(device, true);
        ClearLastDlogRecordLine();
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0U, 2U), RT_ERROR_NONE);
    }
    EXPECT_TRUE(DlogRecordContains("AI Core synchronization mismatch: set/wait residue from scalar pipe to mte4 pipe"));
    EXPECT_TRUE(DlogRecordContains("AI Core cross-core synchronization mismatch: residue_bitmap=0x5"));
    EXPECT_FALSE(DlogRecordContains("subErrStr:"));

    free(ctlInfo);
    CleanupErrorProc(errorProc, device);
    rtDeviceReset(1);
}

INSTANTIATE_TEST_SUITE_P(
    Arch920xChips, Arch920xAiCoreSyncMatchErrorProcTest, testing::Values(CHIP_CLOUD_V5, CHIP_CLOUD_V6));

// ============================================================================
// 2. ProcessStarv2OneElementInRingBuffer 全路径 + 无效输入合并验证
//    覆盖：单 core AICORE（suErrInfo 全零安全访问）、多 core AICORE（suErrInfo 非零 + second pcStart）、
//          AIVECTOR 错误、FUSION_KERNEL_ERROR + Ext（base+aicExt+aivExt）合并、
//          elementSize=0 无效输入（ProcessStarv2OneElementInRingBuffer + ProcessReportRingBuffer）
// ============================================================================
TEST_F(Arch9201ErrorProcTest, ProcessStarv2OneElement_AllPathsAndInvalidInput)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    ASSERT_NE(ctlInfo, nullptr);

    // --- 单 core AICORE：suErrInfo 全零，验证 PrintDavidCoreInfo 不越界访问 suErrInfo[3] ---
    {
        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 1);
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
        errorInfo->u.davidCoreErrorInfo.comm.coreNum = 1;
        errorInfo->u.davidCoreErrorInfo.info[0].coreId = 1;
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1), RT_ERROR_NONE);
    }

    // --- 多 core AICORE：suErrInfo 全段非零 + second pcStart 非零 ---
    {
        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 1);
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = AICORE_ERROR;
        errorInfo->u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
        errorInfo->u.davidCoreErrorInfo.comm.coreNum = 2;
        errorInfo->u.davidCoreErrorInfo.info[0].coreId = 1;
        errorInfo->u.davidCoreErrorInfo.info[1].coreId = 2;
        for (uint32_t i = 0; i < 2; i++) {
            errorInfo->u.davidCoreErrorInfo.info[i].suErrInfo[0] = 0xABCD;
            errorInfo->u.davidCoreErrorInfo.info[i].suErrInfo[1] = 0x1234;
            errorInfo->u.davidCoreErrorInfo.info[i].suErrInfo[2] = 0x5678;
            errorInfo->u.davidCoreErrorInfo.info[i].suErrInfo[3] = 0x9ABC;
            errorInfo->u.davidCoreErrorInfo.info[i].ostTaskOneCore[0].pcStart = 0x1000;
            errorInfo->u.davidCoreErrorInfo.info[i].ostTaskOneCore[1].pcStart = 0x2000;
            errorInfo->u.davidCoreErrorInfo.info[i].ostTaskOneCore[1].rtsqId = 1;
            errorInfo->u.davidCoreErrorInfo.info[i].ostTaskOneCore[1].taskId = 2;
        }
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1), RT_ERROR_NONE);
    }

    // --- AIVECTOR 错误：vecError 设置错误 bit ---
    {
        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 1);
        StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
        info->errorType = AIVECTOR_ERROR;
        errorInfo->u.davidCoreErrorInfo.comm.type = AIVECTOR_ERROR;
        errorInfo->u.davidCoreErrorInfo.comm.coreNum = 1;
        errorInfo->u.davidCoreErrorInfo.info[0].coreId = 5;
        errorInfo->u.davidCoreErrorInfo.info[0].vecError =
            (1ULL << (VEC_ERR_BIU_RESP_ERR_T0 - RINGBUFFER_VEC_ERROR_OFFSET));
        std::string expectedErrorString;
        std::string expectedErrorCode;
        ProcessDavidStarsCoreErrorMapInfo(
            &(errorInfo->u.davidCoreErrorInfo.info[0]), expectedErrorString, expectedErrorCode, CHIP_CLOUD_V5);
        ClearLastDlogRecordLine();
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1), RT_ERROR_NONE);
        EXPECT_TRUE(DlogRecordContains("errorStr: " + expectedErrorString));
    }

    // --- FUSION_KERNEL_ERROR + Ext 合并：base + aicExt + aivExt 三段 element ---
    {
        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 3);
        uintptr_t infoAddr = reinterpret_cast<uintptr_t>(info);

        StarsDeviceErrorInfoRingBuffer* rbErr = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = FUSION_KERNEL_ERROR;
        rbErr->u.fusionKernelErrorInfo.aicError = 1;
        rbErr->u.fusionKernelErrorInfo.aivError = 1;
        rbErr->u.fusionKernelErrorInfo.aicInfo.comm.type = AICORE_ERROR;
        rbErr->u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 2;
        rbErr->u.fusionKernelErrorInfo.aicInfo.info[0].coreId = 5;
        rbErr->u.fusionKernelErrorInfo.aicInfo.info[1].coreId = 25;
        rbErr->u.fusionKernelErrorInfo.aivInfo.comm.type = AIVECTOR_ERROR;
        rbErr->u.fusionKernelErrorInfo.aivInfo.comm.coreNum = 2;
        rbErr->u.fusionKernelErrorInfo.aivInfo.info[0].coreId = 7;
        rbErr->u.fusionKernelErrorInfo.aivInfo.info[1].coreId = 27;

        // AIC ext
        RingBufferElementInfo* aicExtInfo =
            reinterpret_cast<RingBufferElementInfo*>(infoAddr + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID);
        DavidCoreErrorInfoExt* aicExtData = reinterpret_cast<DavidCoreErrorInfoExt*>(aicExtInfo + 1);
        aicExtInfo->errorType = AICORE_EXT_ERROR;
        aicExtData->comm.coreNum = 2;
        aicExtData->info[1].coreId = 25;
        aicExtData->info[1].validSize = sizeof(aicExtData->info[1].aicCond);
        aicExtData->info[1].aicCond = 0x1234U;

        // AIV ext
        RingBufferElementInfo* aivExtInfo =
            reinterpret_cast<RingBufferElementInfo*>(infoAddr + 2 * RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID);
        DavidCoreErrorInfoExt* aivExtData = reinterpret_cast<DavidCoreErrorInfoExt*>(aivExtInfo + 1);
        aivExtInfo->errorType = AIVECTOR_EXT_ERROR;
        aivExtData->comm.coreNum = 2;
        aivExtData->info[1].coreId = 27;
        aivExtData->info[1].validSize = sizeof(aivExtData->info[1].aicCond);
        aivExtData->info[1].aicCond = 0x9abcU;

        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 3), RT_ERROR_NONE);
    }

    // --- 无效输入：elementSize=0 ---
    InitRingBuffer(ctlInfo, 1, 0);
    EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1), RT_ERROR_INVALID_VALUE);

    DevRingBufferCtlInfo stackCtlInfo = {RINGBUFFER_MAGIC, 0U, 1U, RINGBUFFER_LEN, 0U, 0U, 0U};
    uint16_t errorStreamId = 0;
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    EXPECT_EQ(errorProc->ProcessReportRingBuffer(&stackCtlInfo, driver, &errorStreamId), RT_ERROR_INVALID_VALUE);

    free(ctlInfo);
    CleanupErrorProc(errorProc, device);
    rtDeviceReset(1);
}

// ============================================================================
// 3. ProcessStarv2OneElementInRingBuffer 全路径验证
//    覆盖：AICORE 3 core（含 isConcurrentExe、ostTaskOneCore 两组）→ PrintErrorInfo(1) + RT_ERROR_NONE、
//          AICPU 错误 → 仅 PrintErrorInfo(1) 不触发回调、
//          FUSION_KERNEL_ERROR → PrintErrorInfo(1) + 子任务 aicError 处理、
//          AICORE + FUSION_KERNEL task type → PrintErrorInfo(1) + TaskFailCallBackForFusionKernelTask(3)
// ============================================================================
TEST_F(Arch9201ErrorProcTest, ProcessStarv2OneElement_AicoreAicpuFusionError)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    ASSERT_NE(ctlInfo, nullptr);

    MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t streamHandle = nullptr;
    rtStreamCreate(&streamHandle, 0);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    constexpr uint16_t firstRtsqId = 100U;
    constexpr uint16_t secondRtsqId = 101U;
    constexpr uint32_t firstStreamId = UINT16_MAX - 2U;
    constexpr uint32_t secondStreamId = UINT16_MAX - 1U;
    StreamSqCqManage* const streamSqCqManage = device->GetStreamSqCqManage();
    ASSERT_NE(streamSqCqManage, nullptr);
    ASSERT_TRUE(streamSqCqManage->sqIdToStreamIdMap_.emplace(firstRtsqId, firstStreamId).second);
    ASSERT_TRUE(streamSqCqManage->sqIdToStreamIdMap_.emplace(secondRtsqId, secondStreamId).second);

    uint32_t mappedStreamId = UINT32_MAX;
    EXPECT_EQ(streamSqCqManage->GetStreamIdBySqId(firstRtsqId, mappedStreamId), RT_ERROR_NONE);
    EXPECT_EQ(mappedStreamId, firstStreamId);
    EXPECT_EQ(streamSqCqManage->GetStreamIdBySqId(secondRtsqId, mappedStreamId), RT_ERROR_NONE);
    EXPECT_EQ(mappedStreamId, secondStreamId);

    // --- AICORE 3 core：Ext寄存器合并 + PrintErrorInfo(1) + RT_ERROR_NONE ---
    {
        constexpr uint16_t errorStreamId = 123U;
        constexpr uint32_t taskSn = 456U;
        constexpr uint64_t vecErrInfoT06 = 0x1122334400000000ULL;
        TaskInfo taskInfo = {};
        taskInfo.stream = stream;
        taskInfo.type = TS_TASK_TYPE_KERNEL_AIVEC;
        taskInfo.taskSn = taskSn;
        MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&taskInfo));
        MOCKER(TaskFailCallBack).stubs().will(returnValue(&taskInfo));
        MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
        MOCKER(PrintErrorInfo).stubs().will(invoke(PrintErrorInfoStub));

        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 2);
        StarsDeviceErrorInfoRingBuffer* rbErr = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = AICORE_ERROR;
        rbErr->u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
        rbErr->u.davidCoreErrorInfo.comm.coreNum = 3;
        rbErr->u.davidCoreErrorInfo.comm.streamId = errorStreamId;
        rbErr->u.davidCoreErrorInfo.info[0].coreId = 0;
        rbErr->u.davidCoreErrorInfo.info[0].vecErrInfo[0] = 0x11U;
        rbErr->u.davidCoreErrorInfo.info[0].vecErrInfo[1] = 0x22U;
        rbErr->u.davidCoreErrorInfo.info[0].vecErrInfo[2] = 0x33U;
        rbErr->u.davidCoreErrorInfo.info[0].isConcurrentExe = 0;
        rbErr->u.davidCoreErrorInfo.info[0].ostTaskOneCore[0] = {firstRtsqId, 0, 0x100};
        rbErr->u.davidCoreErrorInfo.info[0].ostTaskOneCore[1] = {secondRtsqId, 0, 0x200};
        rbErr->u.davidCoreErrorInfo.info[1].coreId = 1;
        rbErr->u.davidCoreErrorInfo.info[1].isConcurrentExe = 1;
        rbErr->u.davidCoreErrorInfo.info[1].ostTaskOneCore[0] = {firstRtsqId, 0, 0x300};
        rbErr->u.davidCoreErrorInfo.info[1].ostTaskOneCore[1] = {secondRtsqId, 1, 0x400};
        rbErr->u.davidCoreErrorInfo.info[2].coreId = 2;
        rbErr->u.davidCoreErrorInfo.info[2].isConcurrentExe = 0;
        rbErr->u.davidCoreErrorInfo.info[2].ostTaskOneCore[0] = {firstRtsqId, 1, 0x500};
        rbErr->u.davidCoreErrorInfo.info[2].ostTaskOneCore[1] = {0, 0, 0};

        uintptr_t extAddr = reinterpret_cast<uintptr_t>(info) + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;
        RingBufferElementInfo* extInfo = reinterpret_cast<RingBufferElementInfo*>(extAddr);
        DavidCoreErrorInfoExt* extData = reinterpret_cast<DavidCoreErrorInfoExt*>(extInfo + 1);
        extInfo->errorType = AICORE_EXT_ERROR;
        extData->comm.coreNum = 3;
        extData->info[0].coreId = 0;
        extData->info[0].validSize = sizeof(extData->info[0].aicCond) + sizeof(extData->info[0].vecErrInfoT06);
        extData->info[0].aicCond = 0x55667788U;
        extData->info[0].vecErrInfoT06 = vecErrInfoT06;

        const std::pair<uint32_t, uint32_t> exceptionRegKey = {
            static_cast<uint32_t>(stream->GetExposedStreamId()), taskSn};
        auto& exceptionRegMap = device->GetExceptionRegMap();
        (void)exceptionRegMap.erase(exceptionRegKey);
        g_printErrCnt = 0;
        g_callCnt = 0;
        ClearLastDlogRecordLine();
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 2, 1), RT_ERROR_NONE);
        EXPECT_EQ(g_printErrCnt, 1U);
        EXPECT_EQ(g_callCnt, 0U);
        EXPECT_TRUE(DlogRecordContains("vec error info: 0x11,0x22,0x33,0x1122334400000000"));
        EXPECT_TRUE(DlogRecordContains("aic cond: 0x55667788"));

        const auto regIt = exceptionRegMap.find(exceptionRegKey);
        EXPECT_NE(regIt, exceptionRegMap.end());
        if ((regIt != exceptionRegMap.end()) && (!regIt->second.empty())) {
            EXPECT_EQ(regIt->second[0].errReg[RT_V200_VEC_ERR_INFO_T0_6], 0x11223344U);
        }
        EXPECT_EQ(exceptionRegMap.erase(exceptionRegKey), 1U);
    }

    // --- AICPU：仅 PrintErrorInfo(1)，不触发回调 ---
    {
        TaskInfo taskInfo = {};
        taskInfo.stream = stream;
        MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&taskInfo));
        MOCKER(PrintErrorInfo).stubs().will(invoke(PrintErrorInfoStub));

        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 1);
        StarsDeviceErrorInfoRingBuffer* rbErr = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = AICPU_ERROR;
        rbErr->u.aicpuErrorInfo.comm.type = AICPU_ERROR;
        rbErr->u.aicpuErrorInfo.comm.streamId = 0;
        rbErr->u.aicpuErrorInfo.comm.taskId = 0;

        g_printErrCnt = 0;
        g_callCnt = 0;
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1, 1), RT_ERROR_NONE);
        EXPECT_EQ(g_printErrCnt, 1U);
        EXPECT_EQ(g_callCnt, 0U);
    }

    // --- FUSION_KERNEL_ERROR：PrintErrorInfo(1)，子任务 aicError 处理 ---
    {
        TaskInfo taskInfo = {};
        taskInfo.stream = stream;
        taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
        MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&taskInfo));
        MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
        MOCKER(PrintErrorInfo).stubs().will(invoke(PrintErrorInfoStub));

        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 1);
        StarsDeviceErrorInfoRingBuffer* rbErr = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = FUSION_KERNEL_ERROR;
        rbErr->u.fusionKernelErrorInfo.comm.type = FUSION_KERNEL_ERROR;
        rbErr->u.fusionKernelErrorInfo.aicError = 1;
        rbErr->u.fusionKernelErrorInfo.aicInfo.comm.type = AICORE_ERROR;
        rbErr->u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 2;
        rbErr->u.fusionKernelErrorInfo.aicInfo.info[0].coreId = 5;
        rbErr->u.fusionKernelErrorInfo.aicInfo.info[1].coreId = 25;

        g_printErrCnt = 0;
        g_callCnt = 0;
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1, 1), RT_ERROR_NONE);
        EXPECT_EQ(g_printErrCnt, 1U);
        EXPECT_EQ(g_callCnt, 0U);
    }

    // --- AICORE + FUSION_KERNEL task type → PrintErrorInfo(1) + TaskFailCallBackForFusionKernelTask(3) ---
    {
        TaskInfo taskInfo = {};
        taskInfo.stream = stream;
        taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
        taskInfo.u.fusionKernelTask.sqeSubType = 0;
        MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&taskInfo));
        MOCKER(GetTaskInfo).stubs().will(returnValue(&taskInfo));
        MOCKER(PrintErrorInfo).stubs().will(invoke(PrintErrorInfoStub));
        MOCKER(TaskFailCallBackForFusionKernelTask).stubs().will(invoke(TaskFailCallBackForFusionKernelTaskStub));

        RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 1);
        StarsDeviceErrorInfoRingBuffer* rbErr = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
        info->errorType = AICORE_ERROR;
        rbErr->u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
        rbErr->u.davidCoreErrorInfo.comm.coreNum = 2;
        rbErr->u.davidCoreErrorInfo.info[0].coreId = 0;
        rbErr->u.davidCoreErrorInfo.info[0].isConcurrentExe = 0;
        rbErr->u.davidCoreErrorInfo.info[0].ostTaskOneCore[0] = {firstRtsqId, 0, 0x100};
        rbErr->u.davidCoreErrorInfo.info[0].ostTaskOneCore[1] = {secondRtsqId, 0, 0x200};
        rbErr->u.davidCoreErrorInfo.info[1].coreId = 1;
        rbErr->u.davidCoreErrorInfo.info[1].isConcurrentExe = 1;
        rbErr->u.davidCoreErrorInfo.info[1].ostTaskOneCore[0] = {firstRtsqId, 0, 0x300};
        rbErr->u.davidCoreErrorInfo.info[1].ostTaskOneCore[1] = {secondRtsqId, 1, 0x400};

        g_printErrCnt = 0;
        g_callCnt = 0;
        EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1, 1), RT_ERROR_NONE);
        EXPECT_EQ(g_printErrCnt, 1U);
        EXPECT_EQ(g_callCnt, 3U);
    }

    EXPECT_EQ(streamSqCqManage->sqIdToStreamIdMap_.erase(firstRtsqId), 1U);
    EXPECT_EQ(streamSqCqManage->sqIdToStreamIdMap_.erase(secondRtsqId), 1U);
    rtStreamDestroy(streamHandle);
    free(ctlInfo);
    CleanupErrorProc(errorProc, device);
    rtDeviceReset(1);
}

TEST_F(Arch9201ErrorProcTest, AicAndModelCompletionCallbacks)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    ASSERT_NE(device, nullptr);

    MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t streamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&streamHandle, 0), RT_ERROR_NONE);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    MOCKER(PrintErrorInfo).stubs();
    MOCKER(TaskFailCallBack).stubs().will(invoke(TaskFailCallBackStub));
    g_callCnt = 0U;

    TaskInfo aicTask = {};
    aicTask.stream = stream;
    aicTask.type = TS_TASK_TYPE_KERNEL_AICORE;
    aicTask.errorCode = TS_ERROR_AICORE_MTE_ERROR;
    aicTask.mte_error = TS_ERROR_AICORE_MTE_ERROR;
    const auto aicComplete = g_taskFuncArrays[device->GetChipType()].doCompleteSuccFunc[aicTask.type];
    ASSERT_NE(aicComplete, nullptr);
    EXPECT_EQ(aicComplete, g_taskFuncArrays[device->GetChipType()].doCompleteSuccFunc[TS_TASK_TYPE_KERNEL_AIVEC]);
    aicComplete(&aicTask, device->Id_());
    EXPECT_EQ(g_callCnt, 0U);
    EXPECT_EQ(aicTask.mte_error, 0U);
    EXPECT_EQ(stream->GetErrCode(), TS_ERROR_AICORE_MTE_ERROR);

    TaskInfo modelTask = {};
    modelTask.stream = stream;
    modelTask.type = TS_TASK_TYPE_MODEL_EXECUTE;
    modelTask.errorCode = TS_MODEL_STREAM_EXE_FAILED;
    modelTask.u.modelExecuteTaskInfo.errorStreamId = stream->Id_();
    modelTask.u.modelExecuteTaskInfo.errorTaskId = 1U;

    TaskInfo faultTask = {};
    faultTask.stream = stream;
    faultTask.type = TS_TASK_TYPE_KERNEL_AICORE;
    faultTask.typeName = "AICORE";
    MOCKER(GetRealReportFaultTaskForModelExecuteTask).stubs().will(returnValue(&faultTask));

    const auto doComplete = g_taskFuncArrays[device->GetChipType()].doCompleteSuccFunc[TS_TASK_TYPE_MODEL_EXECUTE];
    ASSERT_EQ(doComplete, &Arch920xDoCompleteSuccessForModelExecuteTask);
    Complete(&modelTask, device->Id_());
    EXPECT_EQ(g_callCnt, 0U);
    EXPECT_EQ(faultTask.errorCode, TS_MODEL_STREAM_EXE_FAILED);

    faultTask.type = TS_TASK_TYPE_KERNEL_AIVEC;
    faultTask.typeName = "AIVEC";
    Complete(&modelTask, device->Id_());
    EXPECT_EQ(g_callCnt, 0U);

    faultTask.type = TS_TASK_TYPE_KERNEL_AICPU;
    faultTask.typeName = "AICPU";
    Complete(&modelTask, device->Id_());
    EXPECT_EQ(g_callCnt, 1U);

    EXPECT_EQ(rtStreamDestroy(streamHandle), RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(Arch9201ErrorProcTest, ProcessStarv2OneElement_OstTaskInvalidStreamMapping)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    ASSERT_NE(ctlInfo, nullptr);

    MOCKER(StreamNopTask).stubs().will(returnValue(RT_ERROR_NONE));
    rtStream_t streamHandle = nullptr;
    rtStreamCreate(&streamHandle, 0);
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    constexpr uint16_t invalidStreamRtsqId = 102U;
    constexpr uint16_t unmappedRtsqId = 103U;
    constexpr uint32_t invalidStreamId = UINT16_MAX;
    StreamSqCqManage* const streamSqCqManage = device->GetStreamSqCqManage();
    ASSERT_NE(streamSqCqManage, nullptr);
    ASSERT_TRUE(streamSqCqManage->sqIdToStreamIdMap_.emplace(invalidStreamRtsqId, invalidStreamId).second);

    uint32_t mappedStreamId = UINT32_MAX;
    EXPECT_EQ(streamSqCqManage->GetStreamIdBySqId(invalidStreamRtsqId, mappedStreamId), RT_ERROR_NONE);
    EXPECT_EQ(mappedStreamId, invalidStreamId);
    EXPECT_EQ(streamSqCqManage->GetStreamIdBySqId(unmappedRtsqId, mappedStreamId), RT_ERROR_STREAM_NOT_EXIST);

    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_FUSION_KERNEL;
    MOCKER_CPP(&TaskFactory::GetTask).stubs().will(returnValue(&taskInfo));
    MOCKER(GetTaskInfo)
        .expects(exactly(2))
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::eq(true))
        .will(returnValue(&taskInfo));
    MOCKER(PrintErrorInfo).stubs().will(invoke(PrintErrorInfoStub));
    MOCKER(TaskFailCallBackForFusionKernelTask).expects(never());

    RingBufferElementInfo* info = InitRingBuffer(ctlInfo, 1);
    StarsDeviceErrorInfoRingBuffer* rbErr = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
    info->errorType = AICORE_ERROR;
    rbErr->u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
    rbErr->u.davidCoreErrorInfo.comm.coreNum = 1;
    rbErr->u.davidCoreErrorInfo.info[0].coreId = 0;
    rbErr->u.davidCoreErrorInfo.info[0].ostTaskOneCore[0] = {invalidStreamRtsqId, 0, 0x100};
    rbErr->u.davidCoreErrorInfo.info[0].ostTaskOneCore[1] = {unmappedRtsqId, 1, 0x200};

    g_printErrCnt = 0;
    EXPECT_EQ(errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1, 1), RT_ERROR_NONE);
    EXPECT_EQ(g_printErrCnt, 1U);

    EXPECT_EQ(streamSqCqManage->sqIdToStreamIdMap_.erase(invalidStreamRtsqId), 1U);
    rtStreamDestroy(streamHandle);
    free(ctlInfo);
    CleanupErrorProc(errorProc, device);
    rtDeviceReset(1);
}
