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
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include <cstdlib>
#include <stdalign.h>
#include <thread>
#include <vector>
#define private public
#define protected public
#include "runtime.hpp"
#include "model.hpp"
#include "raw_device.hpp"
#include "module.hpp"
#include "notify.hpp"
#include "event.hpp"
#include "task_info.hpp"
#include "ffts_task.h"
#include "device/device_error_proc.hpp"
#include "device_error_proc_c.hpp"
#include "program.hpp"
#include "uma_arg_loader.hpp"
#include "npu_driver.hpp"
#include "ctrl_res_pool.hpp"
#include "stream_sqcq_manage.hpp"
#include "logic_sq_manage.hpp"
#include "logic_sq.hpp"
#include "task_res_da.hpp"
#include "davinci_kernel_task.h"
#include "api_impl.hpp"
#include "aicpu_err_msg.hpp"
#include "profiler.hpp"
#include "thread_local_container.hpp"
#include "stars_david.hpp"
#include "rt_unwrap.h"
#undef private
#undef protected
#include "rdma_task.h"
#include "device_sq_cq_pool.hpp"
#include "sq_addr_memory_pool.hpp"
#include "dev_simt_stack_checker.hpp"
#include "utils/capability.hpp"
#include "context.hpp"
#include "device_debug_c.hpp"
#include "inner_kernel.h"
#include "errcode_manage.hpp"
#include "platform/platform_info.h"
#include "platform_manager_v2.h"

using namespace testing;
using namespace cce::runtime;

rtError_t CheckFusionKernelErrorInfoStub(
    const StarsDeviceErrorInfo* const info, const uint64_t errorNumber, const Device* const dev,
    const DeviceErrorProc* const insPtr)
{
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aicInfo.info[1].coreId, 25U);
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aicInfo.info[1].aicCond, 0x1234U);
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aicInfo.info[1].vecErrInfoT06, 0x1234567800000000ULL);
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aicInfo.info[1].rsvExt[0], 0x13579BDFU);
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aivInfo.info[1].coreId, 27U);
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aivInfo.info[1].aicCond, 0x9abcU);
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aivInfo.info[1].vecErrInfoT06, 0x9ABCDEF000000000ULL);
    EXPECT_EQ(info->u.fusionKernelErrorInfo.aivInfo.info[1].rsvExt[0], 0x13579BDFU);
    return RT_ERROR_NONE;
}

class DeviceTestDavid : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp() { rtSetDevice(0); }

    virtual void TearDown()
    {
        rtDeviceReset(0);
        GlobalMockObject::verify();
    }

public:
    Device* device_ = nullptr;
    Stream* stream_ = nullptr;
    Engine* engine_ = nullptr;
    rtStream_t streamHandle_ = 0;
    static void* binHandle_;
    static char function_;
    static uint32_t binary_[32];
};

static void InitStarv2ExtRingBufferCtl(DevRingBufferCtlInfo* ctlInfo, uint32_t tail)
{
    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    ctlInfo->tail = tail;
    ctlInfo->head = 0;
    ctlInfo->magic = RINGBUFFER_MAGIC;
    ctlInfo->ringBufferLen = RINGBUFFER_LEN;
    ctlInfo->elementSize = RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;
}

static void FillFusionKernelBase(RingBufferElementInfo* info)
{
    StarsDeviceErrorInfoRingBuffer* errorInfo = reinterpret_cast<StarsDeviceErrorInfoRingBuffer*>(info + 1);
    info->errorType = FUSION_KERNEL_ERROR;
    errorInfo->u.fusionKernelErrorInfo.aicError = 1;
    errorInfo->u.fusionKernelErrorInfo.aivError = 1;
    errorInfo->u.fusionKernelErrorInfo.aicInfo.comm.type = AICORE_ERROR;
    errorInfo->u.fusionKernelErrorInfo.aicInfo.comm.coreNum = 2;
    errorInfo->u.fusionKernelErrorInfo.aicInfo.info[0].coreId = 5;
    errorInfo->u.fusionKernelErrorInfo.aicInfo.info[1].coreId = 25;
    errorInfo->u.fusionKernelErrorInfo.aivInfo.comm.type = AIVECTOR_ERROR;
    errorInfo->u.fusionKernelErrorInfo.aivInfo.comm.coreNum = 2;
    errorInfo->u.fusionKernelErrorInfo.aivInfo.info[0].coreId = 7;
    errorInfo->u.fusionKernelErrorInfo.aivInfo.info[1].coreId = 27;
}

static void FillStarv2CoreExt(
    RingBufferElementInfo* info, rtErrorType errorType, uint32_t coreIndex, uint32_t coreId, uint64_t aicCond,
    uint64_t vecErrInfoT06)
{
    DavidCoreErrorInfoExt* extData = reinterpret_cast<DavidCoreErrorInfoExt*>(info + 1);
    info->errorType = errorType;
    extData->comm.coreNum = coreIndex + 1U;
    extData->info[coreIndex].coreId = coreId;
    extData->info[coreIndex].validSize = static_cast<uint32_t>(
        offsetof(DavidOneCoreErrorInfoExt, rsv) + sizeof(extData->info[coreIndex].rsv[0]) -
        offsetof(DavidOneCoreErrorInfoExt, aicCond));
    extData->info[coreIndex].aicCond = aicCond;
    extData->info[coreIndex].vecErrInfoT06 = vecErrInfoT06;
    extData->info[coreIndex].rsv[0] = 0x13579BDFU;
}

TEST_F(DeviceTestDavid, STARS_CORE_Normal_0)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    EXPECT_NE(ctlInfo, nullptr);
    if (ctlInfo == nullptr) {
        return;
    }

    memset_s(ctlInfo, DEVICE_ERROR_EXT_RINGBUFFER_SIZE, 0, DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    ctlInfo->tail = 1;
    ctlInfo->head = 0;
    ctlInfo->magic = RINGBUFFER_MAGIC;
    ctlInfo->ringBufferLen = RINGBUFFER_LEN;

    // element size is invalid
    rtError_t error = errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    // init element size
    ctlInfo->elementSize = RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;
    uint64_t oneElementLen = sizeof(StarsDeviceErrorInfo) + sizeof(RingBufferElementInfo);
    uintptr_t infoAddr =
        reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo) + ctlInfo->head * oneElementLen;
    RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
    StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
    info->errorType = AICORE_ERROR;
    errorInfo->u.davidCoreErrorInfo.comm.type = AICORE_ERROR;
    errorInfo->u.davidCoreErrorInfo.comm.coreNum = 1;
    errorInfo->u.davidCoreErrorInfo.info[0].coreId = 1;
    errorInfo->u.davidCoreErrorInfo.info[0].scError = 0x6;
    error = errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    errorInfo->u.davidCoreErrorInfo.comm.type = AIVECTOR_ERROR;
    errorInfo->u.davidCoreErrorInfo.comm.coreNum = 2;
    errorInfo->u.davidCoreErrorInfo.comm.exceptionSlotId = 3;
    errorInfo->u.davidCoreErrorInfo.comm.dieId = 4;
    errorInfo->u.davidCoreErrorInfo.info[0].coreId = 5;
    errorInfo->u.davidCoreErrorInfo.info[0].vecError = 0x6;
    errorInfo->u.davidCoreErrorInfo.info[1].coreId = 25;

    error = errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(ctlInfo);

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTestDavid, FUSION_KERNEL_Merge_Base_WithStarv2Ext)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo* ctlInfo = (DevRingBufferCtlInfo*)malloc(DEVICE_ERROR_EXT_RINGBUFFER_SIZE);
    EXPECT_NE(ctlInfo, nullptr);
    if (ctlInfo == nullptr) {
        return;
    }

    InitStarv2ExtRingBufferCtl(ctlInfo, 3);

    uintptr_t infoAddr = reinterpret_cast<uintptr_t>(ctlInfo) + sizeof(DevRingBufferCtlInfo);
    RingBufferElementInfo* info = (RingBufferElementInfo*)infoAddr;
    FillFusionKernelBase(info);

    uintptr_t aicExtAddr = infoAddr + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;
    RingBufferElementInfo* aicExtInfo = (RingBufferElementInfo*)aicExtAddr;
    FillStarv2CoreExt(aicExtInfo, AICORE_EXT_ERROR, 1U, 25, 0x1234U, 0x1234567800000000ULL);

    uintptr_t aivExtAddr = aicExtAddr + RINGBUFFER_EXT_ONE_ELEMENT_LENGTH_ON_DAVID;
    RingBufferElementInfo* aivExtInfo = (RingBufferElementInfo*)aivExtAddr;
    FillStarv2CoreExt(aivExtInfo, AIVECTOR_EXT_ERROR, 1U, 27, 0x9abcU, 0x9ABCDEF000000000ULL);

    MOCKER(ProcessDavidStarsFusionKernelErrorInfo).stubs().will(invoke(CheckFusionKernelErrorInfoStub));
    rtError_t error = errorProc->ProcessStarv2OneElementInRingBuffer(ctlInfo, 0, 3);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(ctlInfo);

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTestDavid, ProcessReportRingBuffer_Test)
{
    uint16_t errorStreamId;
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    DevRingBufferCtlInfo ctlInfo = {RINGBUFFER_MAGIC, 0U, 1U, RINGBUFFER_LEN, 0U, 0U, 0U};
    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);

    // element size is error.
    rtError_t error = errorProc->ProcessReportRingBuffer(&ctlInfo, driver, &errorStreamId);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    errorProc->deviceRingBufferAddr_ = nullptr;
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTestDavid, SqeErrorUsesSourcePositionFromLogicSq)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    Device* const device = context->Device_();
    LogicSqManage* const manager = device->GetLogicSqManage();
    ASSERT_NE(manager, nullptr);

    rtStream_t handle = nullptr;
    ASSERT_EQ(rtStreamCreate(&handle, 0), RT_ERROR_NONE);
    const ScopeGuard streamGuard([&handle]() { (void)rtStreamDestroy(handle); });
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(handle);
    ASSERT_NE(stream, nullptr);
    if (stream->posToTaskIdMap_ == nullptr) {
        ASSERT_EQ(stream->AllocPosToTaskIdMap(), RT_ERROR_NONE);
    }
    auto* const taskRes = static_cast<TaskResManageDavid*>(stream->taskResMang_);
    ASSERT_NE(taskRes, nullptr);
    uint32_t taskPos = 0U;
    TaskInfo* task = nullptr;
    ASSERT_EQ(taskRes->AllocTaskInfoAndPos(1U, taskPos, &task), RT_ERROR_NONE);
    const ScopeGuard taskGuard([taskRes, taskPos]() { (void)taskRes->RecycleTaskInfo(taskPos, 1U); });
    ASSERT_NE(task, nullptr);
    task->stream = stream;

    LogicSq* logicSq = nullptr;
    ASSERT_EQ(manager->CreateLogicSq(logicSq), RT_ERROR_NONE);
    ASSERT_NE(logicSq, nullptr);
    const ScopeGuard logicSqGuard([manager, logicSq]() { manager->FreeLogicSq(logicSq->Id_()); });
    constexpr uint16_t rtsqId = 200U;
    constexpr uint16_t hwPos = 17U;
    constexpr uint16_t sourcePos = 11U;
    ASSERT_LT(sourcePos, stream->posToTaskIdMapSize_);
    task->pos = sourcePos;
    stream->posToTaskIdMap_[sourcePos] = task->id;
    ASSERT_EQ(manager->BindRtsqToLogicSq(rtsqId, logicSq->Id_()), RT_ERROR_NONE);
    logicSq->SetHwPosMapping(hwPos, static_cast<uint32_t>(stream->Id_()), sourcePos);

    StarsDeviceErrorInfo info = {};
    RingBufferElementInfo element = {};
    element.errorType = SQE_ERROR;
    element.sqId = rtsqId;
    DeviceErrorProc errorProc(device);
    auto& sqeError = info.u.sqeErrorInfo;
    sqeError.sqId = rtsqId;
    sqeError.sqHead = hwPos;
    // The handler must find the task using the RTSQ ID and head when the source fields are unavailable.
    sqeError.streamId = UINT16_MAX;
    sqeError.taskId = UINT16_MAX;
    stream->SetSoftWareSqEnable();
    const ScopeGuard softwareSqGuard([stream]() { stream->isSoftwareSqEnable_ = false; });
    errorProc.ProcessStarsRingBufferErrorInfo(&element, false, &info);
    EXPECT_NE(task->isRingbufferGet, 0U);
    EXPECT_EQ(sqeError.sqHead, hwPos);

    task->isRingbufferGet = 0U;
    sqeError.sqHead = hwPos + 1U;
    sqeError.streamId = static_cast<uint16_t>(stream->Id_());
    sqeError.taskId = sourcePos;
    errorProc.ProcessStarsRingBufferErrorInfo(&element, false, &info);
    EXPECT_EQ(task->isRingbufferGet, 0U);

    manager->UnbindRtsqFromLogicSq(rtsqId);
    errorProc.ProcessStarsRingBufferErrorInfo(&element, false, &info);
    EXPECT_NE(task->isRingbufferGet, 0U);
}

TEST_F(DeviceTestDavid, AllocSqRegVirtualAddr)
{
    rtSetDevice(1);
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(1, 0);
    DeviceSqCqPool* deviceSqCqPool = device->GetDeviceSqCqManage();
    rtError_t expectRet = 1;
    uint64_t sqRegVirtualAddr = 2U;

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::GetSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&DeviceSqCqPool::SetSqRegVirtualAddrToDevice).stubs().will(returnValue(expectRet));
    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::UnmapSqRegVirtualAddrBySqid)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    rtError_t ret = deviceSqCqPool->AllocSqRegVirtualAddr(1U, sqRegVirtualAddr);
    EXPECT_EQ(ret, expectRet);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtDeviceReset(1);
}

TEST_F(DeviceTestDavid, AddAddrKernelNameMapTableTest)
{
    RawDevice dev(0);
    dev.Init();
    dev.chipType_ = static_cast<rtChipType_t>(PLAT_GET_CHIP(static_cast<uint64_t>(0x500)));
    rtAddrKernelName_t mapInfo;
    mapInfo.addr = 0;
    mapInfo.kernelName = "testKernel";
    auto error = dev.AddAddrKernelNameMapTable(mapInfo);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(DeviceTestDavid, SkipSimtStackAllocThreshold)
{
    RawDevice device(0);
    device.properties_.cvArchType = DeviceCvArchType::CV_ARCH_INTERGRATION;
    device.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_DEVICE_SIMT)] = true;
    for (const uint64_t thresholdPerDie : {10485760ULL, 20971520ULL}) {
        device.properties_.simtStackShareThreshold = thresholdPerDie;
        for (const uint8_t dieNum : {1U, 2U}) {
            device.davidDieNum_ = dieNum;
            const uint64_t threshold = thresholdPerDie * dieNum;
            EXPECT_TRUE(device.SkipSimtStackAlloc(threshold - 1U));
            EXPECT_FALSE(device.SkipSimtStackAlloc(threshold));
            EXPECT_FALSE(device.SkipSimtStackAlloc(threshold + 1U));
        }
    }
    device.davidDieNum_ = 0U;
    EXPECT_FALSE(device.SkipSimtStackAlloc(0U));
}

TEST_F(DeviceTestDavid, SkipSimtStackAllocUnsupported)
{
    RawDevice device(0);
    device.properties_.cvArchType = DeviceCvArchType::CV_ARCH_INTERGRATION;
    device.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_DEVICE_SIMT)] = false;
    EXPECT_FALSE(device.SkipSimtStackAlloc(0U));
    EXPECT_FALSE(device.SkipSimtStackAlloc(device.GetDevProperties().simtStackShareThreshold - 1U));
}

TEST_F(DeviceTestDavid, SkipSimtStackAllocRejectsNonIntegratedArchitecture)
{
    RawDevice device(0);
    device.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_DEVICE_SIMT)] = true;
    for (const DeviceCvArchType archType : {DeviceCvArchType::CV_ARCH_SEPARATION, DeviceCvArchType::CV_ARCH_INVALID}) {
        device.properties_.cvArchType = archType;
        EXPECT_FALSE(device.SkipSimtStackAlloc(0U));
        EXPECT_FALSE(device.SkipSimtStackAlloc(device.GetDevProperties().simtStackShareThreshold - 1U));
    }
}

class DeviceStackBufferTestDavid : public DeviceTestDavid {
protected:
    void SetUp() override
    {
        DeviceTestDavid::SetUp();
        stackDevice_.properties_.cvArchType = DeviceCvArchType::CV_ARCH_INTERGRATION;
        stackDevice_.properties_.aicNum = 2U;
        stackDevice_.properties_.aivNum = 4U;
        stackDevice_.properties_.aicNumPerDie = 1U;
        stackDevice_.properties_.aivNumPerDie = 2U;
        stackDevice_.tsId_ = static_cast<uint32_t>(RT_TSC_ID);
        stackDevice_.simtWarpStkSize_ = 128U;
        stackDevice_.simtDvgWarpStkSize_ = 32U;
        MOCKER_CPP(&Context::Device_).stubs().will(returnValue(static_cast<Device*>(&stackDevice_)));
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        DeviceTestDavid::TearDown();
    }

    RawDevice stackDevice_{0};
    const void* stack_ = nullptr;
    uint32_t stackSize_ = 0U;
};

TEST_F(DeviceStackBufferTestDavid, GetStackBufferSimtUsesAllocatedStack)
{
    stackDevice_.simtStackPhyBaseAlign_ = ValueToPtr(0x100000ULL);
    MOCKER(halTsdrvCtl).expects(never());
    EXPECT_EQ(
        GetStackBuffer(nullptr, 0U, RT_STACK_TYPE_SIMT, RT_CORE_TYPE_AIV, 1U, &stack_, &stackSize_), RT_ERROR_NONE);
    EXPECT_EQ(stackSize_, 64U * (128U + 32U));
    EXPECT_EQ(PtrToValue(stack_), 0x100000ULL + stackSize_);
}

TEST_F(DeviceStackBufferTestDavid, GetStackBufferSimtQueriesSharedStack)
{
    ts_ctrl_msg_body_t ack = {};
    ack.u.simt_stack_snapshot_info.snapshot_user_va = 0x200000ULL;
    size_t ackSize = sizeof(ts_simt_stack_snapshot_info_t);
    MOCKER_CPP_VIRTUAL(static_cast<Device*>(&stackDevice_), &Device::CheckFeatureSupport)
        .stubs()
        .with(TS_FEATURE_SIMT_STK_SHARE)
        .will(returnValue(true));
    MOCKER(halTsdrvCtl)
        .expects(once())
        .with(
            eq(stackDevice_.Id_()), eq(TSDRV_CTL_CMD_CTRL_MSG), mockcpp::any(), eq(sizeof(tsdrv_ctrl_msg)),
            outBoundP(static_cast<void*>(&ack), sizeof(ack)), outBoundP(&ackSize, sizeof(ackSize)))
        .will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(
        GetStackBuffer(nullptr, 0U, RT_STACK_TYPE_SIMT, RT_CORE_TYPE_AIC, 1U, &stack_, &stackSize_), RT_ERROR_NONE);
    EXPECT_EQ(stackSize_, 64U * (128U + 32U));
    EXPECT_EQ(PtrToValue(stack_), 0x200000ULL + stackSize_);
}

TEST_F(DeviceStackBufferTestDavid, GetStackBufferSimtSharedStackDriverFailure)
{
    MOCKER_CPP_VIRTUAL(static_cast<Device*>(&stackDevice_), &Device::CheckFeatureSupport)
        .stubs()
        .with(TS_FEATURE_SIMT_STK_SHARE)
        .will(returnValue(true));
    MOCKER(halTsdrvCtl).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(
        GetStackBuffer(nullptr, 0U, RT_STACK_TYPE_SIMT, RT_CORE_TYPE_AIV, 0U, &stack_, &stackSize_),
        RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(stack_, nullptr);
}

TEST_F(DeviceStackBufferTestDavid, GetStackBufferSimtSharedStackSnapshotFailure)
{
    ts_ctrl_msg_body_t ack = {};
    ack.u.simt_stack_snapshot_info.snapshot_errcode = RT_ERROR_FEATURE_NOT_SUPPORT;
    size_t ackSize = sizeof(ts_simt_stack_snapshot_info_t);
    MOCKER_CPP_VIRTUAL(static_cast<Device*>(&stackDevice_), &Device::CheckFeatureSupport)
        .stubs()
        .with(TS_FEATURE_SIMT_STK_SHARE)
        .will(returnValue(true));
    MOCKER(halTsdrvCtl)
        .expects(once())
        .with(
            eq(stackDevice_.Id_()), eq(TSDRV_CTL_CMD_CTRL_MSG), mockcpp::any(), eq(sizeof(tsdrv_ctrl_msg)),
            outBoundP(static_cast<void*>(&ack), sizeof(ack)), outBoundP(&ackSize, sizeof(ackSize)))
        .will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(
        GetStackBuffer(nullptr, 0U, RT_STACK_TYPE_SIMT, RT_CORE_TYPE_AIV, 0U, &stack_, &stackSize_),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(stack_, nullptr);
}

TEST_F(DeviceStackBufferTestDavid, GetStackBufferSimtRejectsNonIntegratedAic)
{
    MOCKER(halTsdrvCtl).expects(never());
    for (const DeviceCvArchType archType : {DeviceCvArchType::CV_ARCH_SEPARATION, DeviceCvArchType::CV_ARCH_INVALID}) {
        stackDevice_.properties_.cvArchType = archType;
        EXPECT_EQ(
            GetStackBuffer(nullptr, 0U, RT_STACK_TYPE_SIMT, RT_CORE_TYPE_AIC, 0U, &stack_, &stackSize_),
            RT_ERROR_FEATURE_NOT_SUPPORT);
    }
}

TEST_F(DeviceStackBufferTestDavid, GetStackBufferNormalStackAllowsFDie)
{
    stackDevice_.tsId_ = static_cast<uint32_t>(RT_TSC_ID) + 1U;
    PlainProgram program;
    const void* base = ValueToPtr(0x300000ULL);
    MOCKER_CPP(&Program::GetMaxMinStackSize).stubs().will(returnValue(KERNEL_STACK_SIZE_32K));
    MOCKER_CPP_VIRTUAL(static_cast<Device*>(&stackDevice_), &Device::GetStackPhyBase32k)
        .stubs()
        .will(returnValue(base));
    MOCKER(halTsdrvCtl).expects(never());
    for (const uint32_t coreType : {RT_CORE_TYPE_AIC, RT_CORE_TYPE_AIV}) {
        EXPECT_EQ(GetStackBuffer(&program, 0U, 0U, coreType, 0U, &stack_, &stackSize_), RT_ERROR_NONE);
        EXPECT_EQ(stackSize_, KERNEL_STACK_SIZE_32K);
        EXPECT_EQ(PtrToValue(stack_), PtrToValue(base) + KERNEL_STACK_SIZE_32K * coreType);
    }
}

class DavidDeviceLimitTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        oldChipType = rtInstance->GetChipType();
        rtInstance->SetChipType(CHIP_DAVID);
        GlobalContainer::SetRtChipType(CHIP_DAVID);
        int64_t hardwareVersion = CHIP_DAVID << 8;
        Driver* driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL(driver_, &Driver::GetDevInfo)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hardwareVersion, sizeof(hardwareVersion)))
            .will(returnValue(RT_ERROR_NONE));
        char* socVer = "Ascend950PR_9599";
        MOCKER(halGetSocVersion)
            .stubs()
            .with(mockcpp::any(), outBoundP(socVer, strlen("Ascend950PR_9599")), mockcpp::any())
            .will(returnValue(DRV_ERROR_NONE));
        oldDeviceCustomerStackSize = rtInstance->deviceCustomerStackSize_;
        oldSimtWarpStkSize = rtInstance->simtWarpStkSize_;
        oldSimtDvgWarpStkSize = rtInstance->simtDvgWarpStkSize_;
        oldPrintblockLen = rtInstance->printblockLen_;
        oldSimtPrintLen = rtInstance->simtPrintLen_;
        rtInstance->deviceCustomerStackSize_ = KERNEL_STACK_SIZE_32K;
        isCfgOpWaitTaskTimeout = rtInstance->timeoutConfig_.isCfgOpWaitTaskTimeout;
        isCfgOpExcTaskTimeout = rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout;
        rtInstance->timeoutConfig_.isCfgOpWaitTaskTimeout = false;
        rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = false;
        rtSetDevice(0);
    }

    virtual void TearDown()
    {
        rtDeviceReset(0);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->timeoutConfig_.isCfgOpWaitTaskTimeout = isCfgOpWaitTaskTimeout;
        rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = isCfgOpExcTaskTimeout;
        rtInstance->SetChipType(oldChipType);
        GlobalContainer::SetRtChipType(oldChipType);
        rtInstance->deviceCustomerStackSize_ = oldDeviceCustomerStackSize;
        rtInstance->simtWarpStkSize_ = oldSimtWarpStkSize;
        rtInstance->simtDvgWarpStkSize_ = oldSimtDvgWarpStkSize;
        rtInstance->printblockLen_ = oldPrintblockLen;
        rtInstance->simtPrintLen_ = oldSimtPrintLen;
        GlobalMockObject::verify();
    }

private:
    rtChipType_t oldChipType;
    uint32_t oldDeviceCustomerStackSize{KERNEL_STACK_SIZE_32K};
    uint64_t oldSimtWarpStkSize{0};
    uint32_t oldSimtDvgWarpStkSize{0};
    uint32_t oldPrintblockLen{0};
    uint32_t oldSimtPrintLen{0};
    bool isCfgOpWaitTaskTimeout{false};
    bool isCfgOpExcTaskTimeout{false};
};

TEST_F(DavidDeviceLimitTest, SkipSimtAllocationPreservesStackSizes)
{
    RawDevice device(0);
    Runtime* runtime = static_cast<Runtime*>(Runtime::Instance());
    runtime->simtWarpStkSize_ = 4096U;
    runtime->simtDvgWarpStkSize_ = 256U;
    device.properties_.cvArchType = DeviceCvArchType::CV_ARCH_INTERGRATION;
    device.davidDieNum_ = 1U;
    device.properties_.aivNumPerDie = RT_DAVID_AIVECTOR_NUM_PER_DIE;
    device.driver_ = runtime->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER(IsNeedAllocSimtStack).stubs().will(returnValue(true));
    device.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_DEVICE_SIMT)] = true;
    MOCKER_CPP_VIRTUAL(device.driver_, &Driver::DevMemAllocWithBackupFlag).expects(never());
    EXPECT_EQ(device.AllocSimtStackPhyBase(CHIP_MC32DM11A), RT_ERROR_NONE);
    EXPECT_EQ(device.GetSimtStackPhyBase(), nullptr);
    EXPECT_EQ(device.GetSimtWarpStkSize(), 4096U);
    EXPECT_EQ(device.GetSimtDvgWarpStkSize(), 256U);
    EXPECT_EQ(device.FreeSimtStackPhyBase(), RT_ERROR_NONE);
    device.driver_ = nullptr;
}

TEST_F(DavidDeviceLimitTest, SetAndGetLimit_StackSize_Success)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_STACK_SIZE, 65536U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, 65536U);
}

TEST_F(DavidDeviceLimitTest, SetAndGetLimit_SimtStackSize_Success)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 256U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, 256U * RT_MAX_THREAD_NUM_PER_WARP);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimtStackSize_AlignTo128B)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 200U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, 256U * RT_MAX_THREAD_NUM_PER_WARP);
}

TEST_F(DavidDeviceLimitTest, SetAndGetLimit_SimtDvgWarpStackSize_Success)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, 512U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, 512U);
}

TEST_F(DavidDeviceLimitTest, SetAndGetLimit_SimtPrintfFifo_Success)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, 2097152U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, 2097152U);
}

TEST_F(DavidDeviceLimitTest, SetAndGetLimit_SimdPrintfFifo_Success)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMD_PRINTF_FIFO_SIZE_PER_CORE, 65536U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMD_PRINTF_FIFO_SIZE_PER_CORE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, 65536U);
}

TEST_F(DavidDeviceLimitTest, SetLimit_Concurrent_SimtStackSize_NoCrash)
{
    const int32_t threadNum = 4;
    std::vector<std::thread> threads;
    for (int32_t i = 0; i < threadNum; i++) {
        threads.emplace_back([i]() {
            uint32_t val = 256U + static_cast<uint32_t>(i) * 128U;
            rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, val);
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    uint32_t val = 0U;
    rtError_t ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_GE(val, 256U * RT_MAX_THREAD_NUM_PER_WARP);
}

TEST_F(DavidDeviceLimitTest, SetLimit_Concurrent_SimtDvgStackSize_NoCrash)
{
    const int32_t threadNum = 4;
    std::vector<std::thread> threads;
    for (int32_t i = 0; i < threadNum; i++) {
        threads.emplace_back([i]() {
            uint32_t val = 512U + static_cast<uint32_t>(i) * 128U;
            rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, val);
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    uint32_t val = 0U;
    rtError_t ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_GE(val, 512U);
}

TEST_F(DavidDeviceLimitTest, SetLimit_Concurrent_SimtStack_SetAndGet_NoCrash)
{
    const int32_t writerNum = 2;
    const int32_t readerNum = 2;
    std::vector<std::thread> threads;

    for (int32_t i = 0; i < writerNum; i++) {
        threads.emplace_back([i]() {
            for (int32_t j = 0; j < 100; j++) {
                uint32_t val = 256U + static_cast<uint32_t>(i) * 128U;
                rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, val);
            }
        });
    }
    for (int32_t i = 0; i < readerNum; i++) {
        threads.emplace_back([]() {
            for (int32_t j = 0; j < 100; j++) {
                uint32_t val = 0U;
                rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
            }
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    uint32_t val = 0U;
    rtError_t ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_GE(val, 256U * RT_MAX_THREAD_NUM_PER_WARP);
}

TEST_F(DavidDeviceLimitTest, SetLimit_Concurrent_BothSimtStacks_NoCrash)
{
    const int32_t threadNum = 4;
    std::vector<std::thread> threads;
    for (int32_t i = 0; i < threadNum; i++) {
        threads.emplace_back([i]() {
            if (i % 2 == 0) {
                rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 256U + static_cast<uint32_t>(i) * 128U);
            } else {
                rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, 512U + static_cast<uint32_t>(i) * 128U);
            }
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    uint32_t val = 0U;
    rtError_t ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_GE(val, 256U * RT_MAX_THREAD_NUM_PER_WARP);

    val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_GE(val, 512U);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimtFifo_NegativeOne_ReturnsError)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, static_cast<uint32_t>(-1));
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimdFifo_NegativeOne_ReturnsError)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMD_PRINTF_FIFO_SIZE_PER_CORE, static_cast<uint32_t>(-1));
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimtFifo_BelowMin_ReturnsError)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, 512U * 1024U);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, SetAndGetLimit_LowPowerTimeout_Placeholder)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_LOW_POWER_TIMEOUT, 1000U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 999U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_LOW_POWER_TIMEOUT, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, 0U);
}

TEST_F(DavidDeviceLimitTest, GetLimit_NullValue_ReturnsError)
{
    rtError_t ret = rtDeviceGetLimit(RT_LIMIT_TYPE_STACK_SIZE, nullptr);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, SetLimit_InvalidDevId_ReturnsError)
{
    rtError_t ret = rtDeviceSetLimit(-1, RT_LIMIT_TYPE_STACK_SIZE, 65536U);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, GetLimit_NullValue_ErrMsg_ReturnsInvalidValue)
{
    rtError_t ret = rtDeviceGetLimit(RT_LIMIT_TYPE_STACK_SIZE, nullptr);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, GetLimit_UnsupportedType_ErrMsg_ReturnsError)
{
    uint32_t val = 999U;
    rtError_t ret = rtDeviceGetLimit(static_cast<rtLimitType_t>(99), &val);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, GetLimit_AllTypes_DefaultValues)
{
    uint32_t val = 0U;

    rtError_t ret = rtDeviceGetLimit(RT_LIMIT_TYPE_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, KERNEL_STACK_SIZE_32K);

    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, GetLimit_UnsupportedType_ReturnsNotSupport)
{
    uint32_t val = 999U;
    rtError_t ret = rtDeviceGetLimit(static_cast<rtLimitType_t>(99), &val);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, SetLimit_BothSimtStacksZero_ReturnsError)
{
    constexpr uint32_t simtStackSize = 256U;
    constexpr uint32_t dvgWarpStackSize = 512U;
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, simtStackSize);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, dvgWarpStackSize);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 0U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, 0U);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, dvgWarpStackSize);
}

TEST_F(DavidDeviceLimitTest, SetLimit_BothSimtStacksZeroInReverseOrder_ReturnsError)
{
    constexpr uint32_t simtStackSize = 256U;
    constexpr uint32_t dvgWarpStackSize = 512U;
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, simtStackSize);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, dvgWarpStackSize);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_DVG_WARP_STACK_SIZE, 0U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 0U);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, simtStackSize * RT_MAX_THREAD_NUM_PER_WARP);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimtStackSize_LargeValue)
{
    const uint32_t largeVal = 256U * 1024U * 1024U;
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_STACK_SIZE, largeVal);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_STACK_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimtFifo_Zero_ReturnsError)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, 0U);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimtFifo_MinValue_Success)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, 1U * 1024U * 1024U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t val = 0U;
    ret = rtDeviceGetLimit(RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, &val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_GE(val, 1U * 1024U * 1024U);
}

TEST_F(DavidDeviceLimitTest, SetLimit_SimtFifo_MaxValue_Success)
{
    rtError_t ret = rtDeviceSetLimit(0, RT_LIMIT_TYPE_SIMT_PRINTF_FIFO_SIZE, 64U * 1024U * 1024U);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

class PersistingL2CacheTest : public DavidDeviceLimitTest {
protected:
    void SetUp() override
    {
        DavidDeviceLimitTest::SetUp();
        for (uint32_t deviceId = 0U; deviceId < 2U; ++deviceId) {
            oldPersistingL2CacheSet_[deviceId] = Runtime::Instance()->persistingL2CacheSet_[deviceId].load();
            Runtime::Instance()->persistingL2CacheSet_[deviceId].store(false);
            driverInfo_[deviceId] = {};
        }
        capacity_ = "1024";
        MOCKER_CPP(
            &fe::PlatFormInfos::GetPlatformResWithLock,
            bool(fe::PlatFormInfos::*)(const std::string&, const std::string&, std::string&))
            .stubs()
            .will(invoke(GetL2CapacityStub));
    }

    void TearDown() override
    {
        for (uint32_t deviceId = 0U; deviceId < 2U; ++deviceId) {
            Runtime::Instance()->persistingL2CacheSet_[deviceId].store(oldPersistingL2CacheSet_[deviceId]);
        }
        capacity_ = "1024";
        DavidDeviceLimitTest::TearDown();
    }

    static bool GetL2CapacityStub(
        fe::PlatFormInfos*, const std::string& label, const std::string& key, std::string& value)
    {
        EXPECT_EQ(label, "SoCInfo");
        EXPECT_EQ(key, "l2_size");
        value = capacity_;
        return !value.empty();
    }

    static drvError_t SetPersistingL2CacheStub(
        uint32_t deviceId, int32_t moduleType, int32_t infoType, void* buf, int32_t size)
    {
        EXPECT_LT(deviceId, 2U);
        if (deviceId >= 2U) {
            return DRV_ERROR_INVALID_VALUE;
        }
        EXPECT_EQ(moduleType, MODULE_TYPE_QOS);
        EXPECT_EQ(infoType, INFO_TYPE_L2_PERSIST_CAP);
        EXPECT_EQ(size, static_cast<int32_t>(sizeof(L2CachePersistConfig)));
        const auto* info = static_cast<const L2CachePersistConfig*>(buf);
        // An all-zero config resets persistence; ordinary sets carry the total capacity.
        if (info->total_capacity == 0U) {
            EXPECT_EQ(info->persist_capacity, 0U);
        } else {
            EXPECT_EQ(info->total_capacity, 1024U);
        }
        EXPECT_LE(info->persist_capacity, info->total_capacity);
        for (const int32_t reserved : info->reserved) {
            EXPECT_EQ(reserved, 0);
        }
        driverInfo_[deviceId] = *info;
        return DRV_ERROR_NONE;
    }

    static drvError_t GetPersistingL2CacheStub(
        uint32_t deviceId, int32_t moduleType, int32_t infoType, void* buf, int32_t* size)
    {
        EXPECT_LT(deviceId, 2U);
        if (deviceId >= 2U) {
            return DRV_ERROR_INVALID_VALUE;
        }
        EXPECT_EQ(moduleType, MODULE_TYPE_QOS);
        EXPECT_EQ(infoType, INFO_TYPE_L2_PERSIST_CAP);
        EXPECT_EQ(*size, static_cast<int32_t>(sizeof(L2CachePersistConfig)));
        *static_cast<L2CachePersistConfig*>(buf) = driverInfo_[deviceId];
        *size = static_cast<int32_t>(sizeof(L2CachePersistConfig));
        return DRV_ERROR_NONE;
    }

    static L2CachePersistConfig driverInfo_[2];
    static std::string capacity_;
    bool oldPersistingL2CacheSet_[2]{};
};

L2CachePersistConfig PersistingL2CacheTest::driverInfo_[2]{};
std::string PersistingL2CacheTest::capacity_{"1024"};

TEST_F(PersistingL2CacheTest, SetThenGetReturnsConfiguredValue)
{
    static_assert(sizeof(L2CachePersistConfig) == 40U, "Invalid L2 cache persistence driver ABI size");
    MOCKER(halSetDeviceInfoByBuff).expects(exactly(3)).will(invoke(SetPersistingL2CacheStub));
    MOCKER(halGetDeviceInfoByBuff).expects(exactly(3)).will(invoke(GetPersistingL2CacheStub));
    // The current context is bound to device 0; the fixed API devId must not select the driver device.
    for (const uint32_t configuredValue : {0U, 512U, 1024U}) {
        SCOPED_TRACE(configuredValue);
        EXPECT_EQ(rtDeviceSetLimit(1, RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, configuredValue), RT_ERROR_NONE);
        EXPECT_EQ(driverInfo_[0].persist_capacity, configuredValue);
        EXPECT_TRUE(Runtime::Instance()->persistingL2CacheSet_[0].load());
        uint32_t value = UINT32_MAX;
        EXPECT_EQ(rtDeviceGetLimit(RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, &value), RT_ERROR_NONE);
        EXPECT_EQ(value, configuredValue);
    }
}

TEST_F(PersistingL2CacheTest, SetInvalidValueDoesNotCallHal)
{
    MOCKER(halSetDeviceInfoByBuff).expects(never());
    const bool wasSet = Runtime::Instance()->persistingL2CacheSet_[0].load();
    for (const uint32_t value : {1025U, static_cast<uint32_t>(-1)}) {
        SCOPED_TRACE(value);
        EXPECT_EQ(rtDeviceSetLimit(0, RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, value), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(Runtime::Instance()->persistingL2CacheSet_[0].load(), wasSet);
    }
}

TEST_F(PersistingL2CacheTest, SetHalFailurePreservesSuccessFlag)
{
    MOCKER(halSetDeviceInfoByBuff).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    const bool wasSet = Runtime::Instance()->persistingL2CacheSet_[0].load();
    EXPECT_EQ(rtDeviceSetLimit(0, RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, 512U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(Runtime::Instance()->persistingL2CacheSet_[0].load(), wasSet);
    EXPECT_EQ(rtDeviceReset(0), RT_ERROR_NONE);
}

TEST_F(PersistingL2CacheTest, GetHalFailurePreservesOutput)
{
    MOCKER(halGetDeviceInfoByBuff).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    uint32_t value = 123U;
    EXPECT_EQ(rtDeviceGetLimit(RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, &value), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(value, 123U);
}

TEST_F(PersistingL2CacheTest, GetInvalidBufferSizePreservesOutput)
{
    int32_t size = static_cast<int32_t>(sizeof(L2CachePersistConfig)) - 1;
    MOCKER(halGetDeviceInfoByBuff)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&size, sizeof(size)))
        .will(returnValue(DRV_ERROR_NONE));
    uint32_t value = 123U;
    EXPECT_NE(rtDeviceGetLimit(RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, 123U);
}

TEST_F(PersistingL2CacheTest, GetNullOutputDoesNotCallHal)
{
    MOCKER(halGetDeviceInfoByBuff).expects(never());
    EXPECT_EQ(rtDeviceGetLimit(RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(PersistingL2CacheTest, SetInvalidCapacityDoesNotCallHal)
{
    MOCKER(halSetDeviceInfoByBuff).expects(never());
    for (const char* capacity : {"", "-1", "4294967296"}) {
        SCOPED_TRACE(capacity);
        capacity_ = capacity;
        EXPECT_EQ(rtDeviceSetLimit(0, RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, 0U), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_FALSE(Runtime::Instance()->persistingL2CacheSet_[0].load());
    }
}

TEST_F(PersistingL2CacheTest, DifferentDevicesKeepIndependentValues)
{
    MOCKER(halSetDeviceInfoByBuff).expects(exactly(3)).will(invoke(SetPersistingL2CacheStub));
    MOCKER(halGetDeviceInfoByBuff).expects(exactly(2)).will(invoke(GetPersistingL2CacheStub));
    EXPECT_EQ(rtDeviceSetLimit(0, RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, 256U), RT_ERROR_NONE);
    EXPECT_TRUE(Runtime::Instance()->persistingL2CacheSet_[0].load());
    EXPECT_FALSE(Runtime::Instance()->persistingL2CacheSet_[1].load());
    rtContext_t originalContext = nullptr;
    EXPECT_EQ(rtCtxGetCurrent(&originalContext), RT_ERROR_NONE);
    EXPECT_EQ(rtSetDevice(1), RT_ERROR_NONE);
    EXPECT_EQ(rtDeviceSetLimit(0, RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, 768U), RT_ERROR_NONE);
    EXPECT_TRUE(Runtime::Instance()->persistingL2CacheSet_[1].load());
    uint32_t value = 0U;
    EXPECT_EQ(rtDeviceGetLimit(RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, 768U);
    EXPECT_EQ(rtDeviceReset(1), RT_ERROR_NONE);
    EXPECT_EQ(driverInfo_[1].persist_capacity, 0U);
    EXPECT_FALSE(Runtime::Instance()->persistingL2CacheSet_[1].load());
    EXPECT_TRUE(Runtime::Instance()->persistingL2CacheSet_[0].load());
    EXPECT_EQ(rtCtxSetCurrent(originalContext), RT_ERROR_NONE);
    EXPECT_EQ(rtDeviceGetLimit(RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, &value), RT_ERROR_NONE);
    EXPECT_EQ(value, 256U);
}

TEST_F(PersistingL2CacheTest, ProcessExitResetsOnlyConfiguredDeviceWithoutPlatformInfo)
{
    const std::string originalStyle = ::testing::GTEST_FLAG(death_test_style);
    ::testing::GTEST_FLAG(death_test_style) = "threadsafe";
    EXPECT_EXIT(
        {
            MOCKER(halSetDeviceInfoByBuff).expects(exactly(2)).will(invoke(SetPersistingL2CacheStub));
            EXPECT_EQ(rtDeviceSetLimit(0, RT_LIMIT_TYPE_PERSISTING_L2CACHE_SIZE, 512U), RT_ERROR_NONE);
            capacity_.clear(); // Any platform query during exit would now fail.
            Runtime::Instance()->PrepareProcessExitNoThrow();
            EXPECT_EQ(driverInfo_[0].persist_capacity, 0U);
            EXPECT_FALSE(Runtime::Instance()->persistingL2CacheSet_[0].load());
            EXPECT_FALSE(Runtime::Instance()->persistingL2CacheSet_[1].load());
            GlobalMockObject::verify();
            std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
        },
        ::testing::ExitedWithCode(0), "");
    ::testing::GTEST_FLAG(death_test_style) = originalStyle;
}
