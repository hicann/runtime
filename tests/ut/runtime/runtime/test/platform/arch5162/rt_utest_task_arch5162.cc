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
#include <cstddef>
#include <string>
#include <cstring>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#define protected public
#define private public
#include "base.hpp"
#include "task.hpp"
#include "stars.hpp"
#include "hwts.hpp"
#include "rt_unwrap.h"
#include "runtime.hpp"
#include "raw_device.hpp"
#include "notify.hpp"
#undef protected
#undef private
#include "runtime/rt.h"
#include "event_task.h"
#include "memcpy_c.hpp"
#include "memory_c.hpp"
#include "memory_task.h"
#include "memset_common.h"
#include "model_execute_task.h"
#include "task_info_v100.h"
#include "task_info.hpp"
#include "npu_driver.hpp"
#include "model.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "thread_local_container.hpp"
#include "log_types.h"
#include "task_execute_time.h"
#include "device_error_proc.hpp"
#include "cond_op_label_task.h"
#include "cond_op_stream_task.h"
#include "stream_task.h"
#include "task_res.hpp"
#include "davinci_kernel_task.h"
#include "profiling_task.h"
#include "event.hpp"
#include "reduce_task.h"
#include "kernel_fusion_task.h"
#include "model_to_aicpu_task.h"
#include "model_update_task.h"
#include "barrier_task.h"
#include "cmo_task.h"
#include "model_graph_task.h"
#include "random_num_task.h"
#include "runtime_dump_task.h"
#include "runtime_thread_aicpu.hpp"

using namespace cce::runtime;

namespace {
constexpr uint32_t DUMP_ARGS_SIZE = 256U;
constexpr uint64_t DUMP_ARGS_BASE = 0x1000ULL;
constexpr uint32_t MEMCPY_MODULE_ID = 7U;
uint8_t g_dumpArgsBuf[DUMP_ARGS_SIZE] = {};
bool g_memCopySyncFail = false;
uint16_t g_callbackCqId = 0U;
uint16_t g_callbackGroupId = 0U;

rtError_t StartRuntimeThreadAicpuWorkerStub(
    Api* const api, const uint32_t deviceId, const uint32_t tsId, RuntimeThreadAicpuCallbackChannel& callbackChannel)
{
    UNUSED(api);
    UNUSED(deviceId);
    UNUSED(tsId);
    callbackChannel = {g_callbackCqId, g_callbackGroupId};
    return RT_ERROR_NONE;
}

rtError_t StartRuntimeThreadAicpuWorkerFailureStub(
    Api* const api, const uint32_t deviceId, const uint32_t tsId, RuntimeThreadAicpuCallbackChannel& callbackChannel)
{
    UNUSED(api);
    UNUSED(deviceId);
    UNUSED(tsId);
    UNUSED(callbackChannel);
    return RT_ERROR_DRV_ERR;
}

class MemcpyModuleNpuDriver final : public NpuDriver {
public:
    rtError_t GetAddrModuleId(void* memcpyAddr, uint32_t* moduleId) const override
    {
        (void)memcpyAddr;
        *moduleId = MEMCPY_MODULE_ID;
        return RT_ERROR_NONE;
    }
};

rtError_t DumpAicpuArgsMemCopyStub(
    Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    if (g_memCopySyncFail) {
        return RT_ERROR_INVALID_VALUE;
    }
    (void)memcpy_s(dst, static_cast<size_t>(destMax), g_dumpArgsBuf, static_cast<size_t>(size));
    return RT_ERROR_NONE;
}

void InitAicpuTaskInfoForDump(
    TaskInfo& taskInfo, Stream* stream, uint32_t argsSize, void* args, void* soName, void* funcName)
{
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.errorCode = 0x2A;
    taskInfo.id = 42;
    taskInfo.u.aicpuTaskInfo.kernel = nullptr;
    taskInfo.u.aicpuTaskInfo.aicpuKernelType = TS_AICPU_KERNEL_AICPU;
    taskInfo.u.aicpuTaskInfo.kernelInnerHandle = nullptr;
    taskInfo.u.aicpuTaskInfo.comm.argsSize = argsSize;
    taskInfo.u.aicpuTaskInfo.comm.args = args;
    taskInfo.u.aicpuTaskInfo.soName = soName;
    taskInfo.u.aicpuTaskInfo.funcName = funcName;
    taskInfo.u.aicpuTaskInfo.headParamOffset = 0;
    taskInfo.u.aicpuTaskInfo.aicpuFlags = 0;
    taskInfo.u.aicpuTaskInfo.timeout = 0;
}
} // namespace

class Arch5162TaskTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "Arch5162TaskTest test start" << std::endl; }

    static void TearDownTestCase() { std::cout << "Arch5162TaskTest test start end" << std::endl; }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(Arch5162TaskTest, StubTask)
{
    rtStarsSqe_t sqe = {};
    uint16_t eventId = GetSqeEventId(&sqe);
    EXPECT_EQ(eventId, 0U);

    int32_t countNum = 5;
    PrintAsyncPtrProc(nullptr, nullptr, nullptr, countNum);
    EXPECT_EQ(countNum, 5);

    uint32_t sqeNum = GetSendSqeNum(nullptr);
    EXPECT_EQ(sqeNum, 1U);

    rtError_t ret = MixKernelUpdatePrepare(nullptr, nullptr, 0U);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = NormalKernelUpdatePrepare(nullptr, nullptr, 0U);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = ConvertAsyncDma(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = ConvertAsyncDma2D(nullptr, nullptr, 0, nullptr, 0, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = SqeUpdateH2DTaskInit(nullptr, nullptr, nullptr, 0, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = UpdateD2HTaskInit(nullptr, nullptr, 0, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = MemcpyAsyncD2HTaskInit(nullptr, nullptr, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = MemWriteValueTaskInit(nullptr, nullptr, 0U);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    MemWaitTaskUnInit(nullptr);

    ret = MemWaitValueTaskInit(nullptr, nullptr, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = UpdateTaskD2HSubmit(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = UpdateTaskH2DSubmit(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    IpcEventDestroy(nullptr, 0, 0);

    ret = GetCaptureRecordTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = GetCaptureExternalRecordTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = GetCaptureWaitTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = GetCaptureResetTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = GetWriteValueTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = GetWaitValueTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = UpdateWriteValueTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = UpdateWaitValueTaskParams(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = CreateL2AddrTaskInit(nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162TaskTest, CaptureModelUpdateStubs)
{
    CaptureModel model(RT_MODEL_CAPTURE_MODEL);
    TaskInfo taskInfo = {};
    const rtCqReport_t logicCq = {};
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;

    model.InsertGraphUpdateTask(&taskInfo);
    model.ClearGraphUpdateTask();
    EXPECT_FALSE(model.IsCaptureModelRunningAfterPoll());
    model.ProcessExternalRecordNormalCqe(&taskInfo, logicCq);
    EXPECT_EQ(model.PrepareGraphUpdateProc(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    model.SwapUpdateTask();
    EXPECT_EQ(model.CheckUpdateTask(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(model.PrepareTaskUpdate(&taskInfo, dsts, srcs, sizes), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(model.PrepareExternalRecordTaskUpdate(&taskInfo, dsts, srcs, sizes), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(model.PrepareHostFuncTaskUpdateInfo(&taskInfo, dsts, srcs, sizes), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(model.PrepareExternalRecordReplayInfo(), RT_ERROR_FEATURE_NOT_SUPPORT);
    TaskClearForUpdate(&taskInfo);
    PopCompletedUpdateItems(&taskInfo, 1U);
}

TEST_F(Arch5162TaskTest, UpdateAddressTaskInitAndConstructSqe)
{
    constexpr uint64_t devAddr = 0x123456789ABCDEF0ULL;
    constexpr uint64_t len = 0x1000200030004000ULL;
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    TaskInfo task = {};
    task.stream = stream;
    task.id = 0x34U;
    MOCKER(SetTaskTag).stubs();

    const rtError_t error = UpdateAddressTaskInit(&task, devAddr, len);

    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(task.type, TS_TASK_TYPE_UPDATE_ADDRESS);
    EXPECT_STREQ(task.typeName, "UPDATE_ADDRESS");
    EXPECT_EQ(task.u.updateAddrTask.devAddr, devAddr);
    EXPECT_EQ(task.u.updateAddrTask.len, len);

    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[task.type];
    ASSERT_NE(toSqeFunc, nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[task.type], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[task.type], nullptr);
    rtStarsSqe_t sqe = {};
    toSqeFunc(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.wrCqe, stream->GetStarsWrCqeFlag());
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_UPDATE_ADDRESS);
    EXPECT_EQ(sqe.phSqe.header.rtStreamId, static_cast<uint16_t>(stream->Id_()));
    EXPECT_EQ(sqe.phSqe.header.taskId, task.id);
    EXPECT_EQ(sqe.phSqe.u.updateAddressInfo.devAddr, devAddr);
    EXPECT_EQ(sqe.phSqe.u.updateAddressInfo.len, len);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, MemoryLaunchStub)
{
    uint64_t realSize = 0U;
    EXPECT_EQ(
        MemcopyAsync(nullptr, 0U, nullptr, 0U, RT_MEMCPY_DEVICE_TO_DEVICE, nullptr, &realSize), RT_ERROR_STREAM_NULL);
    EXPECT_EQ(DevMemSetAsyncByMemset(nullptr, nullptr, 0U, 0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162TaskTest, MemcopyAsyncSuccess)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    uint64_t realSize = 0U;
    TaskInfo task = {};
    task.stream = stream;
    task.u.memcpyAsyncTaskInfo.size = sizeof(src);
    task.u.memcpyAsyncTaskInfo.guardMemVec = new std::vector<std::shared_ptr<void>>();
    std::shared_ptr<void> guardMem = std::make_shared<uint32_t>(src);
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER(MemcpyAsyncTaskInitV3).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));

    const rtError_t error =
        MemcopyAsync(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_DEVICE_TO_DEVICE, stream, &realSize, guardMem);

    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(realSize, sizeof(src));
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.guardMemVec->size(), 1U);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.guardMemVec->front(), guardMem);
    delete task.u.memcpyAsyncTaskInfo.guardMemVec;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, MemcopyAsyncRecycleOnInitFailure)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    TaskFactory taskFactory(device);
    device->taskFactory_ = &taskFactory;
    uint64_t realSize = 0U;
    TaskInfo task = {};
    task.stream = stream;
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER(MemcpyAsyncTaskInitV3).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));

    const rtError_t error =
        MemcopyAsync(nullptr, 0U, nullptr, 0U, RT_MEMCPY_DEVICE_TO_DEVICE, stream, &realSize, std::shared_ptr<void>());

    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    device->taskFactory_ = nullptr;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, MemcopyAsyncRecycleOnSubmitFailure)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    TaskFactory taskFactory(device);
    device->taskFactory_ = &taskFactory;
    uint64_t realSize = 0U;
    TaskInfo task = {};
    task.stream = stream;
    task.u.memcpyAsyncTaskInfo.size = sizeof(uint32_t);
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER(MemcpyAsyncTaskInitV3).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(device, &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));

    const rtError_t error =
        MemcopyAsync(nullptr, 0U, nullptr, 0U, RT_MEMCPY_DEVICE_TO_DEVICE, stream, &realSize, std::shared_ptr<void>());

    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(realSize, sizeof(uint32_t));
    device->taskFactory_ = nullptr;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructAICoreSqeForDavinciTask)
{
    MOCKER(GetAicoreKernelCredit).stubs().will(returnValue((uint16_t)0));
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.u.aicTaskInfo.kernel = nullptr;
    taskInfo.u.aicTaskInfo.comm.dim = 13U;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructAICoreSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.aicAivKernelSqe.header.type, TS_TASK_TYPE_KERNEL_AICORE);
    EXPECT_EQ(sqe.aicAivKernelSqe.header.u.blockDim, 13U);
    EXPECT_EQ(sqe.aicAivKernelSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.aicAivKernelSqe.res7[1U], 0U);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructAICoreSqeEnablesDataDumpWithoutChangingBlockDim)
{
    constexpr uint16_t callbackCqId = 21U;
    constexpr uint16_t callbackGroupId = 9U;
    MOCKER(GetAicoreKernelCredit).stubs().will(returnValue((uint16_t)0));
    MOCKER(SetTaskTag).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    g_callbackCqId = callbackCqId;
    g_callbackGroupId = callbackGroupId;
    MOCKER(StartRuntimeThreadAicpuWorker).stubs().will(invoke(StartRuntimeThreadAicpuWorkerStub));
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    TaskCfg taskCfg = {};
    taskCfg.isBaseValid = 1U;
    taskCfg.base.dumpflag = RT_KERNEL_DUMPFLAG;
    AicTaskInit(&taskInfo, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 17U, &taskCfg);
    rtStarsSqe_t sqe = {};

    ConstructAICoreSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.aicAivKernelSqe.header.u.blockDim, 17U);
    EXPECT_EQ(sqe.aicAivKernelSqe.header.postP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.aicAivKernelSqe.dataDumpInfo.cbCqId, callbackCqId);
    EXPECT_EQ(sqe.aicAivKernelSqe.dataDumpInfo.cbGroupId, callbackGroupId);
    EXPECT_EQ(sizeof(RtStarsAicAivKernelSqe), 64U);
    constexpr size_t dumpInfoOffset = offsetof(RtStarsAicAivKernelSqe, dataDumpInfo);
    EXPECT_EQ(dumpInfoOffset + offsetof(RtStarsAicAivDataDumpInfo, cbCqId), 48U);
    EXPECT_EQ(dumpInfoOffset + offsetof(RtStarsAicAivDataDumpInfo, cbGroupId), 50U);
    EXPECT_EQ(dumpInfoOffset + offsetof(RtStarsAicAivDataDumpInfo, flags), 52U);
    EXPECT_EQ(sqe.aicAivKernelSqe.dataDumpInfo.flags & SQE_BIZ_FLAG_DATADUMP, SQE_BIZ_FLAG_DATADUMP);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructAICoreSqeSkipsDataDumpWhenStartWorkerFails)
{
    MOCKER(GetAicoreKernelCredit).stubs().will(returnValue((uint16_t)0));
    MOCKER(SetTaskTag).stubs();
    MOCKER(StartRuntimeThreadAicpuWorker).stubs().will(invoke(StartRuntimeThreadAicpuWorkerFailureStub));
    RawDevice device(0U);
    Stream stream(&device, 0U);
    TaskInfo taskInfo = {};
    taskInfo.stream = &stream;
    TaskCfg taskCfg = {};
    taskCfg.isBaseValid = 1U;
    taskCfg.base.dumpflag = RT_KERNEL_DUMPFLAG;
    AicTaskInit(&taskInfo, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 17U, &taskCfg);
    rtStarsSqe_t sqe = {};

    ConstructAICoreSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_NE(taskInfo.u.aicTaskInfo.comm.kernelFlag & RT_KERNEL_DUMPFLAG, 0U);
    EXPECT_EQ(sqe.aicAivKernelSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.aicAivKernelSqe.dataDumpInfo.cbCqId, 0U);
    EXPECT_EQ(sqe.aicAivKernelSqe.dataDumpInfo.cbGroupId, 0U);
    EXPECT_EQ(sqe.aicAivKernelSqe.dataDumpInfo.flags, 0U);
}

TEST_F(Arch5162TaskTest, ConstructAICpuSqeForDavinciTask)
{
    constexpr uint64_t executeFunction = 0x1122334455667788ULL;
    constexpr uint64_t taskCookie = 0x8877665544332211ULL;
    constexpr uint32_t callbackCqId = 21U;
    constexpr uint32_t callbackGroupId = 9U;
    constexpr uint32_t eventId = 17U;
    RawDevice device(0);
    Stream stream(&device, 0);
    TaskInfo taskInfo = {};
    taskInfo.stream = &stream;
    taskInfo.id = 37U;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].packageReportNum = 3U;
    taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 4U;
    taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].receivePackage = 2U;
    taskInfo.isCqeNeedConcern = 1U;
    taskInfo.u.aicpuTaskInfo.extraInfo.runtimeThread = {
        executeFunction, taskCookie, callbackCqId, callbackGroupId, eventId,
    };
    rtStarsSqe_t sqe = {};

    ConstructAICpuSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.wrCqe, 1U);
    EXPECT_EQ(sqe.phSqe.header.rtStreamId, static_cast<uint16_t>(stream.Id_()));
    EXPECT_EQ(sqe.phSqe.header.taskId, taskInfo.id);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_AICPU);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.cbCqId, callbackCqId);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.cbGroupId, callbackGroupId);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.devId, device.Id_());
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.streamId, static_cast<uint16_t>(stream.Id_()));
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.eventId, eventId);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.isBlock, 1U);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.taskId, taskInfo.id);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.sqeSubType, RT_SQE_SUBTYPE_AICPU);
    const uint64_t actualFunction =
        (static_cast<uint64_t>(sqe.phSqe.u.callBackInfo.hostfuncAddrHigh) << UINT32_BIT_NUM) |
        sqe.phSqe.u.callBackInfo.hostfuncAddrLow;
    const uint64_t actualTaskCookie = (static_cast<uint64_t>(sqe.phSqe.u.callBackInfo.fndataHigh) << UINT32_BIT_NUM) |
                                      sqe.phSqe.u.callBackInfo.fndataLow;
    EXPECT_EQ(actualFunction, executeFunction);
    EXPECT_EQ(actualTaskCookie, taskCookie);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.groupId, 11U);
    EXPECT_EQ(sqe.phSqe.u.callBackInfo.destPid, 0U);
    EXPECT_EQ(taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].packageReportNum, 3U);
    EXPECT_EQ(taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 4U);
    EXPECT_EQ(taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].receivePackage, 2U);
    EXPECT_EQ(taskInfo.isCqeNeedConcern, 1U);
}

TEST_F(Arch5162TaskTest, SetExpectedTaskReportNumUsesSingleReport)
{
    TaskInfo taskInfo = {};
    taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage = 4U;

    SetExpectedTaskReportNum(&taskInfo, 3U);

    EXPECT_EQ(taskInfo.pkgStat[RT_PACKAGE_TYPE_TASK_REPORT].expectPackage, 1U);
}

TEST_F(Arch5162TaskTest, SetStarsResultForDavinciTask_aicpu)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo task = {};
    task.stream = stream;
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    task.errorCode = 0;
    rtCqReport_t logicCq;
    logicCq.errorType = RT_STARS_EXIST_ERROR;
    logicCq.errorCode = AE_STATUS_TASK_ABORT;
    SetStarsResultForDavinciTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, 0);
    logicCq.errorCode = AICPU_HCCL_OP_RETRY_FAILED;
    SetStarsResultForDavinciTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_AICPU_HCCL_OP_RETRY_FAILED);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, SetStarsResultForDavinciTask_aicore)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo task = {};
    task.stream = stream;
    task.type = TS_TASK_TYPE_KERNEL_AIVEC;
    task.errorCode = 0;
    rtCqReport_t logicCq;
    logicCq.errorType = RT_STARS_EXIST_ERROR;
    logicCq.errorCode = AE_STATUS_TASK_ABORT;
    SetStarsResultForDavinciTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_VECTOR_CORE_EXCEPTION);
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    SetStarsResultForDavinciTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_AICORE_EXCEPTION);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DoCompleteSuccessForDavinciTask)
{
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    MOCKER_CPP(&Stream::SetArgHandle).stubs();
    uint32_t descBuf = 1;
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo task = {};
    task.stream = stream;
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    task.errorCode = 0;
    task.u.aicTaskInfo.mixOpt = 1;
    task.u.aicTaskInfo.descBuf = &descBuf;
    DoCompleteSuccessForDavinciTask(&task, 10);
    EXPECT_EQ(task.u.aicTaskInfo.descBuf, nullptr);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DoCompleteSuccessForDavinciTaskWithModel)
{
    MOCKER_CPP(&Stream::IsSeparateSendAndRecycle).stubs().will(returnValue(true));
    uint32_t descBuf = 1;
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    Model model;
    stream->SetModel(&model);
    TaskInfo task = {};
    task.stream = stream;
    task.type = TS_TASK_TYPE_KERNEL_AICPU;
    task.errorCode = 0;
    task.id = 1U;
    task.u.aicTaskInfo.mixOpt = 1U;
    task.u.aicTaskInfo.descBuf = &descBuf;
    Handle argHdl = {};
    argHdl.freeArgs = true;
    task.u.aicTaskInfo.comm.argHandle = static_cast<void*>(&argHdl);
    DoCompleteSuccessForDavinciTask(&task, 10);
    EXPECT_EQ(task.u.aicTaskInfo.descBuf, nullptr);
    void* retrieved = model.GetArgHandle(static_cast<uint16_t>(stream->Id_()), task.id);
    EXPECT_NE(retrieved, nullptr);
    EXPECT_EQ(task.u.aicTaskInfo.comm.argHandle, nullptr);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, SetResultForDavinciTask)
{
    MOCKER_CPP(&H2DCopyMgr::H2DMemCopyWaitFinish).stubs().will(returnValue(RT_ERROR_NONE));
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo task = {};
    task.stream = stream;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    uint32_t data[3] = {0x10000001, 0x00000002, 0x00000003};
    uint32_t errorcode = 10;
    PfnTaskSetResult setResultFunc = g_taskFuncArrays[CHIP_5162A].setResultFunc[task.type];
    setResultFunc(&task, (const uint32_t*)&errorcode, 1);
    EXPECT_EQ(task.errorCode, 10);

    Handle argHdl = {};
    argHdl.freeArgs = true;
    task.u.aicTaskInfo.comm.argHandle = static_cast<void*>(&argHdl);
    PfnWaitAsyncCpCompleteFunc waitFunc = g_taskFuncArrays[CHIP_5162A].waitAsyncCpCompleteFunc[task.type];
    waitFunc(&task);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DavinciTaskUnInit_aicore)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.comm.argHandle = nullptr;
    taskInfo.u.aicTaskInfo.descBuf = nullptr;
    taskInfo.u.aicTaskInfo.sqeDevBuf = nullptr;
    DavinciTaskUnInit(&taskInfo);
    EXPECT_EQ(taskInfo.u.aicTaskInfo.comm.argHandle, nullptr);
    EXPECT_EQ(taskInfo.u.aicTaskInfo.descBuf, nullptr);
    EXPECT_EQ(taskInfo.u.aicTaskInfo.sqeDevBuf, nullptr);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DavinciTaskUnInit_aicpu)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.u.aicpuTaskInfo.comm.argHandle = nullptr;
    DavinciTaskUnInit(&taskInfo);
    EXPECT_EQ(taskInfo.u.aicpuTaskInfo.comm.argHandle, nullptr);
    EXPECT_EQ(taskInfo.u.aicpuTaskInfo.funcName, nullptr);
    EXPECT_EQ(taskInfo.u.aicpuTaskInfo.soName, nullptr);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DavinciKernelTaskRegister)
{
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].waitAsyncCpCompleteFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_KERNEL_AICORE], nullptr);

    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_KERNEL_AIVEC], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_KERNEL_AICPU], nullptr);
}

TEST_F(Arch5162TaskTest, ConstructSqeForMemcpyAsyncTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForMemcpyAsyncTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, IndirectD2DUsesSlotAddressesAndUint32Size)
{
    static_assert(sizeof(RtMemCpyAsyncSqe) == 48U, "Memcpy SQE payload must occupy 48 bytes");
    static_assert(sizeof(RtStarsPhSqe) == 64U, "Placeholder SQE must occupy 64 bytes");
    static_assert(sizeof(rtStarsSqe_t) == 64U, "STARS SQE must occupy 64 bytes");
    static_assert(offsetof(RtMemCpyAsyncSqe, size) == 16U, "Unexpected memcpy size offset");
    static_assert(offsetof(RtMemCpyAsyncSqe, pid) == 20U, "Unexpected memcpy PID offset");
    static_assert(offsetof(RtMemCpyAsyncSqe, res2) == 24U, "Unexpected memcpy reserved field offset");
    RawDevice device(0);
    TaskFactory taskFactory(&device);
    device.taskFactory_ = &taskFactory;
    Model model;
    Stream stream(&device, 0);
    stream.SetModel(&model);
    alignas(8) uint64_t slots[] = {0x8000U, 0x9000U};
    TaskInfo task = {};
    task.stream = &stream;
    MOCKER(SetTaskTag).stubs();
    MOCKER(PrintSqe).stubs();
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER_CPP(&TaskFactory::Recycle).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(&device, &RawDevice::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));
    uint64_t realSize = 0U;
    rtStarsSqe_t sqe = {};
    constexpr uint64_t maxCopySize = static_cast<uint64_t>(UINT32_MAX) - 1U;
    constexpr uint64_t counts[] = {maxCopySize};
    for (const uint64_t count : counts) {
        ASSERT_EQ(
            MemcopyAsync(&slots[1], count, &slots[0], count, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, &stream, &realSize),
            RT_ERROR_NONE);
        EXPECT_EQ(realSize, count);
        EXPECT_EQ(task.u.memcpyAsyncTaskInfo.copyKind, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE);
        EXPECT_EQ(task.u.memcpyAsyncTaskInfo.copyType, RT_MEMCPY_ADDR_D2D_SDMA);
        ConstructSqeForMemcpyAsyncTask(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MEMORY_COPY_ADDR);
        const auto& payload = sqe.phSqe.u.memcpyAsyncWithoutSdmaInfo;
        EXPECT_EQ(payload.src, RtPtrToValue(&slots[0]));
        EXPECT_EQ(payload.dest, RtPtrToValue(&slots[1]));
        EXPECT_EQ(payload.size, count);
        for (const auto word : payload.res2) {
            EXPECT_EQ(word, 0U);
        }
    }

    constexpr uint64_t directCounts[] = {maxCopySize, 8U};
    for (const uint64_t count : directCounts) {
        ASSERT_EQ(
            MemcpyAsyncTaskInitV3(&task, RT_MEMCPY_DEVICE_TO_DEVICE, slots, slots + 1, count, nullptr, nullptr),
            RT_ERROR_NONE);
        ConstructSqeForMemcpyAsyncTask(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
        EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MEMORY_COPY);
        EXPECT_EQ(sqe.phSqe.u.memcpyAsyncWithoutSdmaInfo.src, RtPtrToValue(&slots[0]));
        EXPECT_EQ(sqe.phSqe.u.memcpyAsyncWithoutSdmaInfo.dest, RtPtrToValue(&slots[1]));
        EXPECT_EQ(sqe.phSqe.u.memcpyAsyncWithoutSdmaInfo.size, count);
        EXPECT_EQ(sqe.phSqe.u.memcpyAsyncWithoutSdmaInfo.res2[0], 0U);
    }
    constexpr uint64_t rejectedCounts[] = {UINT32_MAX, static_cast<uint64_t>(UINT32_MAX) + 1U};
    for (const uint64_t count : rejectedCounts) {
        EXPECT_EQ(
            MemcopyAsync(&slots[1], count, &slots[0], count, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, &stream, &realSize),
            RT_ERROR_INVALID_VALUE);
    }
    ASSERT_EQ(task.type, TS_TASK_TYPE_MEMCPY);
    PfnTaskUnInit taskUnInitFunc = g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[task.type];
    ASSERT_NE(taskUnInitFunc, nullptr);
    taskUnInitFunc(&task);
    device.taskFactory_ = nullptr;
}

TEST_F(Arch5162TaskTest, NeedUpdateMemcpyTaskInfoForSnapshot)
{
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_MEMCPY;
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_H2D;
    task.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);

    EXPECT_FALSE(NeedUpdateMemcpyTaskInfoForSnapshot(&task));
    EXPECT_FALSE(NeedUpdateMemcpyTaskInfoForSnapshot(nullptr));
}

TEST_F(Arch5162TaskTest, MemcpyAsyncTaskUnInitAndDoComplete)
{
    MOCKER(TaskFailCallBack).stubs();
    MOCKER(PrintErrorInfoForMemcpyAsyncTask).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo task = {};
    task.stream = stream;
    task.type = TS_TASK_TYPE_MEMCPY;
    task.u.memcpyAsyncTaskInfo.src = nullptr;
    task.u.memcpyAsyncTaskInfo.guardMemVec = nullptr;
    PfnTaskUnInit taskUnInitFunc = g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[task.type];
    taskUnInitFunc(&task);

    task.errorCode = TS_ERROR_TASK_TIMEOUT;
    PfnDoCompleteSucc doCompleteSuccFunc = g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[task.type];
    doCompleteSuccFunc(&task, 0);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, MemcpyAsyncTaskInitV3D2D)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    uint32_t src = 1U;
    uint32_t dst = 0U;
    TaskInfo task = {};
    task.stream = stream;
    rtTaskCfgInfo_t cfgInfo = {};
    cfgInfo.qos = 2U;
    cfgInfo.partId = 3U;
    cfgInfo.d2dCrossFlag = true;
    rtD2DAddrCfgInfo_t addrCfg = {};
    addrCfg.srcOffset = 4U;
    addrCfg.dstOffset = 8U;
    MOCKER(SetTaskTag).stubs();

    const rtError_t error =
        MemcpyAsyncTaskInitV3(&task, RT_MEMCPY_DEVICE_TO_DEVICE, &src, &dst, sizeof(src), &cfgInfo, &addrCfg);

    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(task.type, TS_TASK_TYPE_MEMCPY);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.copyKind, RT_MEMCPY_DEVICE_TO_DEVICE);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.copyType, RT_MEMCPY_DIR_D2D_SDMA);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.src, &src);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.destPtr, &dst);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.size, sizeof(src));
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.qos, cfgInfo.qos);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.partId, cfgInfo.partId);
    EXPECT_TRUE(task.u.memcpyAsyncTaskInfo.isD2dCross);
    EXPECT_TRUE(task.u.memcpyAsyncTaskInfo.d2dOffsetFlag);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.srcOffset, addrCfg.srcOffset);
    EXPECT_EQ(task.u.memcpyAsyncTaskInfo.dstOffset, addrCfg.dstOffset);
    EXPECT_TRUE(task.u.memcpyAsyncTaskInfo.dmaKernelConvertFlag);
    PfnTaskUnInit taskUnInitFunc = g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[task.type];
    ASSERT_NE(taskUnInitFunc, nullptr);
    taskUnInitFunc(&task);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, SetStarsResultForMemcpyAsyncTask)
{
    TaskInfo task = {};
    rtCqReport_t logicCq = {};
    logicCq.errorType = CQE_ERROR_MAP_TIMEOUT;
    SetStarsResultForMemcpyAsyncTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_SDMA_TIMEOUT);

    task.errorCode = RT_ERROR_NONE;
    logicCq.errorType = 1U;
    logicCq.errorCode = TS_ERROR_SDMA_OVERFLOW;
    SetStarsResultForMemcpyAsyncTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_SDMA_OVERFLOW);

    task.errorCode = RT_ERROR_NONE;
    logicCq.errorCode = TS_ERROR_SDMA_LINK_ERROR;
    SetStarsResultForMemcpyAsyncTask(&task, logicCq);
    EXPECT_EQ(task.errorCode, TS_ERROR_SDMA_ERROR);
}

TEST_F(Arch5162TaskTest, PrintMemcpyErrorInfo)
{
    uint32_t moduleId = SVM_INVALID_MODULE_ID;
    EXPECT_FALSE(GetModuleIdByMemcpyAddr(nullptr, nullptr, &moduleId));

    MemcpyModuleNpuDriver driver;
    RawDevice* device = new RawDevice(0);
    device->driver_ = &driver;
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    uint32_t src = 1U;
    uint32_t dst = 0U;

    EXPECT_TRUE(GetModuleIdByMemcpyAddr(&driver, &src, &moduleId));
    EXPECT_EQ(moduleId, MEMCPY_MODULE_ID);
    char_t errMsg[MSG_LENGTH] = {};
    int32_t countNum = 0;
    PrintModuleIdProc(&driver, errMsg, &src, &dst, countNum);
    EXPECT_NE(std::string(errMsg).find("src_module_id=7"), std::string::npos);
    EXPECT_NE(std::string(errMsg).find("dst_module_id=7"), std::string::npos);

    TaskInfo task = {};
    task.stream = stream;
    task.id = 1U;
    task.u.memcpyAsyncTaskInfo.src = &src;
    task.u.memcpyAsyncTaskInfo.destPtr = &dst;
    task.u.memcpyAsyncTaskInfo.size = sizeof(src);
    task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
    task.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY_2D);
    task.u.memcpyAsyncTaskInfo.isD2dCross8P = true;
    PrintErrorInfoForMemcpyAsyncTask(&task, 0U);
    ASSERT_FALSE(stream->errorMsg_.empty());
    EXPECT_EQ(stream->errorMsg_.back().first, ERR_MODULE_RTS);
    EXPECT_NE(stream->errorMsg_.back().second.find("MEMCPY_DIR_D2D_SDMA"), std::string::npos);
    EXPECT_NE(stream->errorMsg_.back().second.find("copy_method=RT_ASYNC_CPY_2D(1)"), std::string::npos);
    EXPECT_NE(stream->errorMsg_.back().second.find("is_d2d_cross_8p=1"), std::string::npos);

    device->driver_ = nullptr;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructLabelSetSqe)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.u.labelSetTask.labelId = 0;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForLabelSetTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructLabelSwitchSqe)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.u.stmLabelSwitchIdxTask.indexPtr = 0;
    taskInfo.u.stmLabelSwitchIdxTask.labelInfoPtr = 0;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForStreamLabelSwitchByIndexTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructStreamSwitchSqe)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.u.streamswitchTask.trueStreamId = 0;
    taskInfo.u.streamswitchTask.condition = RT_EQUAL;
    taskInfo.u.streamswitchTask.dataType = RT_SWITCH_INT32;
    taskInfo.u.streamswitchTask.ptr = 0;
    taskInfo.u.streamswitchTask.valuePtr = 0;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForStreamSwitchTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructStreamActiveSqe)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.u.streamactiveTask.activeStreamId = 0;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForStreamActiveTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, LabelSetTaskInit)
{
    rtError_t error;
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskResManage taskResMng;
    stream->taskResMang_ = &taskResMng;
    TaskInfo task = {};
    uint32_t devDestSize = 4;
    void* const devDestAddr = &devDestSize;
    task.stream = stream;
    error = LabelSetTaskInit(&task, 1, devDestAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream->taskResMang_ = nullptr;
    delete stream;
    delete device;
}

struct UnsupportedTaskInitParam {
    const char* name;
    rtError_t (*init)(TaskInfo*);
};

class Arch5162UnsupportedTaskInitTest : public Arch5162TaskTest,
                                        public testing::WithParamInterface<UnsupportedTaskInitParam> {};

TEST_P(Arch5162UnsupportedTaskInitTest, ReturnsNotSupportWithoutChangingTask)
{
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_RESERVED;
    task.id = 29U;
    task.u.streamSwitchNTask.phyPtr = 0x12345678ULL;
    uint8_t original[sizeof(task)] = {};
    ASSERT_EQ(memcpy_s(original, sizeof(original), &task, sizeof(task)), EOK);

    EXPECT_EQ(GetParam().init(&task), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(std::memcmp(&task, original, sizeof(task)), 0);
}

INSTANTIATE_TEST_SUITE_P(
    UnsupportedTasks, Arch5162UnsupportedTaskInitTest,
    testing::Values(
        UnsupportedTaskInitParam{"Barrier", [](TaskInfo* task) { return BarrierTaskInit(task, nullptr, nullptr, 0U); }},
        UnsupportedTaskInitParam{"Cmo", [](TaskInfo* task) { return CmoTaskInit(task, nullptr, nullptr, 0U); }},
        UnsupportedTaskInitParam{
            "CmoAddr", [](TaskInfo* task) { return CmoAddrTaskInit(task, nullptr, RT_CMO_PREFETCH); }},
        UnsupportedTaskInitParam{"LabelGoto", [](TaskInfo* task) { return LabelGotoTaskInit(task, 1U); }},
        UnsupportedTaskInitParam{
            "StreamSwitchN",
            [](TaskInfo* task) {
                return StreamSwitchNTaskInit(task, nullptr, 0U, nullptr, nullptr, 4U, RT_SWITCH_INT32);
            }},
        UnsupportedTaskInitParam{"StreamLabelGoto", [](TaskInfo* task) { return StreamLabelGotoTaskInit(task, 1U); }},
        UnsupportedTaskInitParam{
            "DebugRegister", [](TaskInfo* task) { return DebugRegisterTaskInit(task, 1U, nullptr, 0U); }},
        UnsupportedTaskInitParam{"DebugUnRegister", [](TaskInfo* task) { return DebugUnRegisterTaskInit(task, 1U); }},
        UnsupportedTaskInitParam{
            "DebugRegisterForStream",
            [](TaskInfo* task) { return DebugRegisterForStreamTaskInit(task, 1U, nullptr, 0U); }},
        UnsupportedTaskInitParam{
            "DebugUnRegisterForStream", [](TaskInfo* task) { return DebugUnRegisterForStreamTaskInit(task, 1U); }},
        UnsupportedTaskInitParam{"AddModelExit", [](TaskInfo* task) { return AddModelExitTaskInit(task, 1U); }}),
    [](const testing::TestParamInfo<UnsupportedTaskInitParam>& info) { return info.param.name; });

TEST_F(Arch5162TaskTest, UnsupportedRandomNumTask_DoesNotChangeTaskOrSqe)
{
    rtRandomNumTaskInfo_t randomInfo = {};
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_RESERVED;
    task.id = 29U;
    rtStarsDsaSqe_t sqe = {};
    ASSERT_EQ(memset_s(&sqe, sizeof(sqe), 0xA5, sizeof(sqe)), EOK);
    uint8_t originalTask[sizeof(task)] = {};
    uint8_t originalSqe[sizeof(sqe)] = {};
    ASSERT_EQ(memcpy_s(originalTask, sizeof(originalTask), &task, sizeof(task)), EOK);
    ASSERT_EQ(memcpy_s(originalSqe, sizeof(originalSqe), &sqe, sizeof(sqe)), EOK);

    EXPECT_EQ(CheckRandomNumTaskInfo(&randomInfo), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(GetDsaSqeByRandomNumTask(&randomInfo, &task, sqe), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(std::memcmp(&task, originalTask, sizeof(task)), 0);
    EXPECT_EQ(std::memcmp(&sqe, originalSqe, sizeof(sqe)), 0);
}

TEST_F(Arch5162TaskTest, UnsupportedTaskToCommandCallbacks_AreNotRegistered)
{
    const auto& callbacks = g_taskFuncArrays[CHIP_5162A].toCommandFunc;
    static_assert(
        sizeof(callbacks) / sizeof(callbacks[0]) == TS_TASK_TYPE_RESERVED,
        "Task callback array must match the task type range");
    const tsTaskType_t unsupportedTypes[] = {
        TS_TASK_TYPE_LABEL_GOTO,
        TS_TASK_TYPE_STREAM_SWITCH_N,
        TS_TASK_TYPE_STREAM_LABEL_GOTO,
        TS_TASK_TYPE_DEBUG_REGISTER,
        TS_TASK_TYPE_DEBUG_UNREGISTER,
        TS_TASK_TYPE_DEBUG_REGISTER_FOR_STREAM,
        TS_TASK_TYPE_DEBUG_UNREGISTER_FOR_STREAM,
        TS_TASK_TYPE_MODEL_EXIT_GRAPH,
    };
    for (const auto type : unsupportedTypes) {
        SCOPED_TRACE(static_cast<uint32_t>(type));
        ASSERT_LT(static_cast<size_t>(type), sizeof(callbacks) / sizeof(callbacks[0]));
        EXPECT_EQ(callbacks[type], nullptr);
    }
}

TEST_F(Arch5162TaskTest, StreamLabelSwitchByIndexTaskInit)
{
    rtError_t error;
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskResManage taskResMng;
    stream->taskResMang_ = &taskResMng;
    TaskInfo task = {};
    uint64_t ptr = 0;
    uint32_t max = 1;
    uint32_t labelInfoPtr[16] = {};
    rtStarsSqe_t sqe[2];
    task.stream = stream;
    error = StreamLabelSwitchByIndexTaskInit(&task, (void*)&ptr, max, (void*)labelInfoPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream->taskResMang_ = nullptr;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, StreamActiveTaskInit)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskResManage taskResMng;
    stream->taskResMang_ = &taskResMng;
    TaskInfo task = {};
    task.stream = stream;
    rtError_t error = StreamActiveTaskInit(&task, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    stream->taskResMang_ = nullptr;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForNotifyRecordTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1;
    taskInfo.u.notifyrecordTask.notifyId = 100;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForNotifyRecordTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqe.writeValueSqe.notifyId, 100);
    EXPECT_EQ(sqe.writeValueSqe.subType, RT_SQE_SUBTYPE_NOTIFY_ID);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForNotifyWaitTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1;
    taskInfo.u.notifywaitTask.notifyId = 100;
    taskInfo.u.notifywaitTask.timeout = 0;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_NOTIFY_WAIT];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.notifySqe.header.type, RT_STARS_SQE_TYPE_NOTIFY_WAIT);
    EXPECT_EQ(sqe.notifySqe.notify_id, 100);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForEndGraphNotifyWaitTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.type = TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT;
    taskInfo.stream = stream;
    taskInfo.id = 1;
    taskInfo.u.endGraphNotifyWaitTask.notifyId = 101;
    taskInfo.u.endGraphNotifyWaitTask.timeout = 1;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_ENDGRAPH_NOTIFY_WAIT];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.notifySqe.header.type, RT_STARS_SQE_TYPE_NOTIFY_WAIT);
    EXPECT_EQ(sqe.notifySqe.notify_id, 101);
    EXPECT_EQ(sqe.notifySqe.timeoutEn, 1);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForEventRecordTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    Event event(device, RT_EVENT_DEFAULT, nullptr, false, true);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1;
    taskInfo.u.eventRecordTaskInfo.event = &event;
    taskInfo.u.eventRecordTaskInfo.eventid = 5;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_EVENT_RECORD];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqe.writeValueSqe.notifyId, 5);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForEventRecordTaskWithoutWaitTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    Event event(device, RT_EVENT_TIME_LINE, nullptr, false, true);
    EXPECT_TRUE(event.IsEventWithoutWaitTask());
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1;
    taskInfo.u.eventRecordTaskInfo.event = &event;
    taskInfo.u.eventRecordTaskInfo.eventid = 5;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_EVENT_RECORD];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.writeValueSqe.header.taskId, 1);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForEventResetTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1;
    taskInfo.u.eventResetTaskInfo.eventid = 10;
    taskInfo.u.eventResetTaskInfo.event = nullptr;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_EVENT_RESET];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqe.writeValueSqe.notifyId, 10);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForEventWaitTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1;
    taskInfo.u.eventWaitTaskInfo.eventId = 7;
    taskInfo.u.eventWaitTaskInfo.timeout = 0;
    taskInfo.u.eventWaitTaskInfo.event = nullptr;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_STREAM_WAIT_EVENT];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.notifySqe.header.type, RT_STARS_SQE_TYPE_NOTIFY_WAIT);
    EXPECT_EQ(sqe.notifySqe.notify_id, 7);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, CaptureStubs)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Event event(device, RT_EVENT_DEFAULT, nullptr, false, true);

    rtError_t ret = event.CaptureWaitProcess(stream);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    bool result = event.IsCapturing();
    EXPECT_EQ(result, false);

    result = event.ToBeCaptured(stream);
    EXPECT_EQ(result, false);

    result = event.IsRecordOrigCaptureStream(stream);
    EXPECT_EQ(result, false);

    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, EventTaskRegister)
{
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_EVENT_RECORD], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_EVENT_RECORD], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_EVENT_RECORD], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_EVENT_RECORD], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_EVENT_RECORD], nullptr);

    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_EVENT_RESET], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_EVENT_RESET], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_EVENT_RESET], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_EVENT_RESET], nullptr);

    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_REMOTE_EVENT_WAIT], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_REMOTE_EVENT_WAIT], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_REMOTE_EVENT_WAIT], nullptr);

    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_NOTIFY_WAIT], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_NOTIFY_WAIT], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_NOTIFY_WAIT], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_NOTIFY_WAIT], nullptr);

    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_STREAM_WAIT_EVENT], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_STREAM_WAIT_EVENT], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_STREAM_WAIT_EVENT], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_STREAM_WAIT_EVENT], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_STREAM_WAIT_EVENT], nullptr);

    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_NOTIFY_RECORD], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_NOTIFY_RECORD], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_NOTIFY_RECORD], nullptr);
}

TEST_F(Arch5162TaskTest, ConstructSqeForMaintenanceTask)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 10;
    taskInfo.u.maintenanceTaskInfo.mtType = MT_STREAM_DESTROY;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MAINTENANCE];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.wrCqe, 1U);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.header.rtStreamId, static_cast<uint16_t>(stream->Id_()));
    EXPECT_EQ(sqe.phSqe.header.taskId, taskInfo.id);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForMaintenanceTask_RecycleTask)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 20;
    taskInfo.u.maintenanceTaskInfo.mtType = MT_STREAM_RECYCLE_TASK;
    taskInfo.u.maintenanceTaskInfo.flag = true;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MAINTENANCE];
    ASSERT_NE(toSqeFunc, nullptr);
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.wrCqe, 1U);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.header.rtStreamId, static_cast<uint16_t>(stream->Id_()));
    EXPECT_EQ(sqe.phSqe.header.taskId, taskInfo.id);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, MaintenanceTaskRegister)
{
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].waitAsyncCpCompleteFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_MAINTENANCE], nullptr);
}

TEST_F(Arch5162TaskTest, ConstructSqeForCallbackLaunchTask)
{
    MOCKER_CPP(&Stream::GetCbRptCqid).stubs().will(returnValue(1U));
    MOCKER_CPP(&Stream::GetCbGrpId).stubs().will(returnValue(1U));
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.u.callbackLaunchTask.eventId = 0;
    taskInfo.u.callbackLaunchTask.isBlock = false;
    taskInfo.u.callbackLaunchTask.callBackFunc = nullptr;
    taskInfo.u.callbackLaunchTask.fnData = nullptr;
    taskInfo.type = TS_TASK_TYPE_HOSTFUNC_CALLBACK;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForCallbackLaunchTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ProfilingTaskRegister)
{
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].waitAsyncCpCompleteFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_PROFILING_ENABLE], nullptr);

    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].waitAsyncCpCompleteFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_PROFILING_DISABLE], nullptr);

    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].waitAsyncCpCompleteFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_PROFILER_TRACE_EX], nullptr);
}

TEST_F(Arch5162TaskTest, ConstructSqeForProfilingEnableTask)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 100U;
    taskInfo.type = TS_TASK_TYPE_PROFILING_ENABLE;
    taskInfo.u.profilingEnableTaskInfo.pid = 1234U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForProfilingEnableTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_PROFILER_DYNAMIC_ENABLE);
    EXPECT_EQ(sqe.phSqe.header.ie, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.l1Lock, 0U);
    EXPECT_EQ(sqe.phSqe.header.l1UnLock, 0U);
    EXPECT_EQ(sqe.phSqe.header.taskId, 100U);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForProfilingDisableTask)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 100U;
    taskInfo.type = TS_TASK_TYPE_PROFILING_DISABLE;
    taskInfo.u.profilingDisableTaskInfo.pid = 4321U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    ConstructSqeForProfilingDisableTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_PROFILER_DYNAMIC_DISABLE);
    EXPECT_EQ(sqe.phSqe.header.ie, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.l1Lock, 0U);
    EXPECT_EQ(sqe.phSqe.header.l1UnLock, 0U);
    EXPECT_EQ(sqe.phSqe.header.taskId, 100U);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DumpAicpuArgsForDfx_ArgsNull)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.errorCode = 0x2A;
    taskInfo.id = 42;
    taskInfo.u.aicpuTaskInfo.kernel = nullptr;
    taskInfo.u.aicpuTaskInfo.aicpuKernelType = TS_AICPU_KERNEL_AICPU;
    taskInfo.u.aicpuTaskInfo.kernelInnerHandle = nullptr;
    taskInfo.u.aicpuTaskInfo.comm.argsSize = 0;
    taskInfo.u.aicpuTaskInfo.comm.args = nullptr;
    taskInfo.u.aicpuTaskInfo.soName = nullptr;
    taskInfo.u.aicpuTaskInfo.funcName = nullptr;
    taskInfo.u.aicpuTaskInfo.headParamOffset = 0;
    taskInfo.u.aicpuTaskInfo.aicpuFlags = 0;
    taskInfo.u.aicpuTaskInfo.timeout = 0;

    PrintErrorInfoForDavinciTask(&taskInfo, 0);

    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ModelExecuteTaskInit_nullptr)
{
    rtError_t ret = ModelExecuteTaskInit(nullptr, nullptr, 0U, 0U);
    EXPECT_EQ(ret, RT_ERROR_MODEL_NULL);
}

TEST_F(Arch5162TaskTest, ModelExecuteTaskInit_normal)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    Model* model = nullptr;
    rtError_t ret = ModelExecuteTaskInit(&taskInfo, model, 1U, 2U);
    EXPECT_EQ(ret, RT_ERROR_MODEL_NULL);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DumpAicpuArgsForDfx_ArgsSizeZero)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    char dummyBuf[8] = {};
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICPU;
    taskInfo.errorCode = 0x2A;
    taskInfo.id = 42;
    taskInfo.u.aicpuTaskInfo.kernel = nullptr;
    taskInfo.u.aicpuTaskInfo.aicpuKernelType = TS_AICPU_KERNEL_AICPU;
    taskInfo.u.aicpuTaskInfo.kernelInnerHandle = nullptr;
    taskInfo.u.aicpuTaskInfo.comm.argsSize = 0;
    taskInfo.u.aicpuTaskInfo.comm.args = static_cast<void*>(dummyBuf);
    taskInfo.u.aicpuTaskInfo.soName = nullptr;
    taskInfo.u.aicpuTaskInfo.funcName = nullptr;
    taskInfo.u.aicpuTaskInfo.headParamOffset = 0;
    taskInfo.u.aicpuTaskInfo.aicpuFlags = 0;
    taskInfo.u.aicpuTaskInfo.timeout = 0;

    // argsSize==0 triggers early return in DumpAicpuArgsForDfx before MemCopySync
    PrintErrorInfoForDavinciTask(&taskInfo, 0);

    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ModelExecuteTaskUnInit)
{
    TaskInfo taskInfo = {};
    ModelExecuteTaskUnInit(&taskInfo);
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelExecuteTask)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1U;
    taskInfo.u.modelExecuteTaskInfo.modelId = 10U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_EXECUTE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_CONDS_MODEL_EXEC);
    EXPECT_EQ(sqe.phSqe.u.modelExecuteInfo.modelId, 10U);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DumpAicpuArgsForDfx_MemCopyFail)
{
    NpuDriver drv;
    RawDevice* device = new RawDevice(0);
    device->driver_ = &drv;
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    g_memCopySyncFail = true;
    TaskInfo taskInfo = {};
    InitAicpuTaskInfoForDump(taskInfo, stream, 64U, reinterpret_cast<void*>(DUMP_ARGS_BASE), nullptr, nullptr);

    MOCKER_CPP_VIRTUAL(device->driver_, &Driver::MemCopySync).stubs().will(invoke(DumpAicpuArgsMemCopyStub));
    PrintErrorInfoForDavinciTask(&taskInfo, 0);

    g_memCopySyncFail = false;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, SetResultForModelExecuteTask)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    uint32_t data[3] = {0x00400001, 0x00000002, 0x00000003};
    PfnTaskSetResult setResultFunc = g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_MODEL_EXECUTE];
    setResultFunc(&taskInfo, data, sizeof(data));
    EXPECT_EQ(taskInfo.errorCode, 1U);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DumpAicpuArgsForDfx_SoNameInRange)
{
    NpuDriver drv;
    RawDevice* device = new RawDevice(0);
    device->driver_ = &drv;
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    const char* soNameStr = "test_so.so";
    memset(g_dumpArgsBuf, 0, sizeof(g_dumpArgsBuf));
    memcpy_s(g_dumpArgsBuf + 64U, sizeof(g_dumpArgsBuf) - 64U, soNameStr, strlen(soNameStr) + 1U);
    g_memCopySyncFail = false;

    TaskInfo taskInfo = {};
    InitAicpuTaskInfoForDump(
        taskInfo, stream, DUMP_ARGS_SIZE, reinterpret_cast<void*>(DUMP_ARGS_BASE),
        reinterpret_cast<void*>(DUMP_ARGS_BASE + 64U), nullptr);

    MOCKER_CPP_VIRTUAL(device->driver_, &Driver::MemCopySync).stubs().will(invoke(DumpAicpuArgsMemCopyStub));
    PrintErrorInfoForDavinciTask(&taskInfo, 0);

    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, DumpAicpuArgsForDfx_KernelNameInRange)
{
    NpuDriver drv;
    RawDevice* device = new RawDevice(0);
    device->driver_ = &drv;
    Stream* stream = new Stream(device, 0);
    ASSERT_NE(stream, nullptr);

    const char* kernelNameStr = "TestKernel";
    memset(g_dumpArgsBuf, 0, sizeof(g_dumpArgsBuf));
    memcpy_s(g_dumpArgsBuf + 128U, sizeof(g_dumpArgsBuf) - 128U, kernelNameStr, strlen(kernelNameStr) + 1U);
    g_memCopySyncFail = false;

    TaskInfo taskInfo = {};
    InitAicpuTaskInfoForDump(
        taskInfo, stream, DUMP_ARGS_SIZE, reinterpret_cast<void*>(DUMP_ARGS_BASE), nullptr,
        reinterpret_cast<void*>(DUMP_ARGS_BASE + 128U));

    MOCKER_CPP_VIRTUAL(device->driver_, &Driver::MemCopySync).stubs().will(invoke(DumpAicpuArgsMemCopyStub));
    PrintErrorInfoForDavinciTask(&taskInfo, 0);

    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ModelExecuteTaskRegister)
{
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_EXECUTE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_MODEL_EXECUTE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_MODEL_EXECUTE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_MODEL_EXECUTE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_MODEL_EXECUTE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_MODEL_EXECUTE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_MODEL_EXECUTE], nullptr);
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_Bind)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 1U;
    Model model;
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_STREAM_ADD;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 0U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_STREAM_ADD);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ModelMaintainceTaskRegister)
{
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
}

TEST_F(Arch5162TaskTest, PrepareSqeInfoForModelExecuteTask)
{
    rtError_t ret = PrepareSqeInfoForModelExecuteTask(nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(Arch5162TaskTest, PrintErrorModelExecuteTaskFuncCall) { PrintErrorModelExecuteTaskFuncCall(nullptr); }

TEST_F(Arch5162TaskTest, ConstructSqeForModelExecuteTask_AllFields)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 42U;
    taskInfo.u.modelExecuteTaskInfo.modelId = 10U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_EXECUTE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.wrCqe, stream->GetStarsWrCqeFlag());
    EXPECT_EQ(sqe.phSqe.header.l1Lock, 0U);
    EXPECT_EQ(sqe.phSqe.header.l1UnLock, 0U);
    EXPECT_EQ(sqe.phSqe.header.ie, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.header.postP, RT_STARS_SQE_INT_DIR_NO);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_CONDS_MODEL_EXEC);
    EXPECT_EQ(sqe.phSqe.header.rtStreamId, static_cast<uint16_t>(stream->Id_()));
    EXPECT_EQ(sqe.phSqe.header.taskId, 42U);
    EXPECT_EQ(sqe.phSqe.u.modelExecuteInfo.modelId, 10U);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, SetResultForModelExecuteTask_AllFields)
{
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    uint32_t data[3] = {0xFFFFFABC, 0x0000001F, 0x00000003};
    PfnTaskSetResult setResultFunc = g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_MODEL_EXECUTE];
    setResultFunc(&taskInfo, data, sizeof(data));
    EXPECT_EQ(taskInfo.errorCode, 0xABCU);
    EXPECT_EQ(taskInfo.u.modelExecuteTaskInfo.errorTaskId, 0x7FFFU);
    EXPECT_EQ(taskInfo.u.modelExecuteTaskInfo.errorStreamId, 0xFFFU);
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_Unbind)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 2U;
    Model model;
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_STREAM_DEL;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 0U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_STREAM_DEL);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_LoadComplete)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 3U;
    Model model;
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_MODEL_LOAD_COMPLETE;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 0U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_MODEL_LOAD_COMPLETE);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_NO);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_PreProc_Aicpu)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 4U;
    Model model;
    model.SetModelExecutorType(EXECUTOR_AICPU);
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_MODEL_PRE_PROC;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 0U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_MODEL_PRE_PROC);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.executorFlag, MODEL_EXECUTOR_AICPU);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.endgraphNotifyId, 0U);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_PreProc_NonAicpu)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 5U;
    Model model;
    Notify notify(0U, 0U);
    notify.notifyid_ = 100U;
    model.SetEndGraphNotify(&notify);
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_MODEL_PRE_PROC;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 0U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_MODEL_PRE_PROC);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.executorFlag, MODEL_EXECUTOR_RESERVED);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.endgraphNotifyId, 100U);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_Abort)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 6U;
    Model model;
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_MODEL_ABORT;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 0U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_MODEL_ABORT);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_DefaultCase)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 7U;
    Model model;
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_MODEL_DESTROY;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 0U;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_MODEL_DESTROY);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_NO);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ConstructSqeForModelMaintainceTask_Bind_AllFields)
{
    MOCKER(PrintSqe).stubs();
    RawDevice* device = new RawDevice(0);
    Stream* stream = new Stream(device, 0);
    Stream* opStream = new Stream(device, 1);
    TaskInfo taskInfo = {};
    taskInfo.stream = stream;
    taskInfo.id = 8U;
    Model model;
    taskInfo.u.modelMaintainceTaskInfo.type = MMT_STREAM_ADD;
    taskInfo.u.modelMaintainceTaskInfo.model = &model;
    taskInfo.u.modelMaintainceTaskInfo.opStream = opStream;
    taskInfo.u.modelMaintainceTaskInfo.streamType = RT_MODEL_HEAD_STREAM;
    taskInfo.u.modelMaintainceTaskInfo.firstTaskId = 5U;
    taskInfo.u.modelMaintainceTaskInfo.execTimesSvmOffset = 0x1000ULL;
    rtStarsSqe_t sqe = {};
    memset_s(&sqe, sizeof(sqe), 0, sizeof(sqe));
    PfnTaskToSqe toSqeFunc = g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE];
    toSqeFunc(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.header.wrCqe, stream->GetStarsWrCqeFlag());
    EXPECT_EQ(sqe.phSqe.header.u.sqeSubType, RT_SQE_SUBTYPE_MODEL_MAINTENANCE);
    EXPECT_EQ(sqe.phSqe.header.rtStreamId, static_cast<uint16_t>(stream->Id_()));
    EXPECT_EQ(sqe.phSqe.header.taskId, 8U);
    EXPECT_EQ(sqe.phSqe.header.preP, RT_STARS_SQE_INT_DIR_TO_TSCPU);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.modelId, static_cast<uint16_t>(model.Id_()));
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.streamId, static_cast<uint16_t>(opStream->Id_()));
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.operation, MMT_STREAM_ADD);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.streamType, static_cast<uint16_t>(RT_MODEL_HEAD_STREAM));
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.firstTaskId, 5U);
    EXPECT_EQ(sqe.phSqe.u.modelMaintainceInfo.streamExecTimesAddr, 0x1000ULL);
    delete opStream;
    delete stream;
    delete device;
}

TEST_F(Arch5162TaskTest, ModelMaintainceTaskRegister_AllFields)
{
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].toSqeFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].toCommandFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].doCompleteSuccFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].taskUnInitFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_5162A].waitAsyncCpCompleteFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].printErrorInfoFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setResultFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
    EXPECT_NE(g_taskFuncArrays[CHIP_5162A].setStarsResultFunc[TS_TASK_TYPE_MODEL_MAINTAINCE], nullptr);
}

TEST_F(Arch5162TaskTest, ReduceAsyncV2TaskInit_NotSupport)
{
    rtError_t ret = ReduceAsyncV2TaskInit(nullptr, 0U, nullptr, nullptr, 0ULL, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162TaskTest, KernelFusionTaskInit_NotSupport)
{
    rtError_t ret = KernelFusionTaskInit(nullptr, FUSION_START);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162TaskTest, ModelToAicpuTaskInit_NotSupport)
{
    rtError_t ret = ModelToAicpuTaskInit(nullptr, 0U, 0U, 0U, 0ULL);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(Arch5162TaskTest, ModelTaskUpdateInit_NotSupport)
{
    rtMdlTaskUpdateInfo_t para = {};
    rtError_t ret = ModelTaskUpdateInit(nullptr, 0U, 0U, 0U, nullptr, 0U, &para);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

struct UnsupportedProfilingTaskInitParam {
    const char* name;
    rtError_t (*init)(TaskInfo*);
};

class Arch5162UnsupportedProfilingTaskInitTest : public Arch5162TaskTest,
                                                 public testing::WithParamInterface<UnsupportedProfilingTaskInitParam> {
};

TEST_P(Arch5162UnsupportedProfilingTaskInitTest, ReturnsNotSupportWithoutChangingTask)
{
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_RESERVED;
    task.id = 29U;
    task.u.streamSwitchNTask.phyPtr = 0x12345678ULL;
    uint8_t original[sizeof(task)] = {};
    ASSERT_EQ(memcpy_s(original, sizeof(original), &task, sizeof(task)), EOK);

    EXPECT_EQ(GetParam().init(&task), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(std::memcmp(&task, original, sizeof(task)), 0);
}

INSTANTIATE_TEST_SUITE_P(
    UnsupportedProfilingTasks, Arch5162UnsupportedProfilingTaskInitTest,
    testing::Values(

        UnsupportedProfilingTaskInitParam{
            "OnlineProfEnable", [](TaskInfo* task) { return OnlineProfEnableTaskInit(task, 0x1000ULL); }},
        UnsupportedProfilingTaskInitParam{
            "OnlineProfDisable", [](TaskInfo* task) { return OnlineProfDisableTaskInit(task, 0x1000ULL); }},
        UnsupportedProfilingTaskInitParam{
            "ProfilerTrace", [](TaskInfo* task) { return ProfilerTraceTaskInit(task, 1ULL, true, 0U); }},
        UnsupportedProfilingTaskInitParam{
            "ProfilerTraceEx", [](TaskInfo* task) { return ProfilerTraceExTaskInit(task, 1ULL, 2ULL, 3U); }}),
    [](const testing::TestParamInfo<UnsupportedProfilingTaskInitParam>& info) { return info.param.name; });
